"""Diffusons les événements de la Station sur un WebSocket local."""

import argparse
import asyncio
from collections import deque
from contextlib import suppress
import errno
from http import HTTPStatus
from itertools import count
import json
import math
from pathlib import Path
import re
import threading
import time

from dotenv import load_dotenv
from joblib import load
import numpy as np
import serial
from websockets.asyncio.server import ServerConnection, broadcast, serve
from websockets.exceptions import ConnectionClosed
from websockets.http11 import Request, Response

from analysis import SessionAnalyzer, SessionJournal, describe
from rf_scan import RfScanDeduplicator, RfScanResult, scan_command
from alert_episodes import AlertEpisodes
from alert_frame import DIST_UNKNOWN, AlertClass, AlertFrameV2
from tactical_msg import (
    BROADCAST_NODE, GatewayStream, MessageDeduplicator, TacticalMessage, operator_command,
)
from train_model import CLASSES, DATA_DIR, FEATURE_NAMES, MODEL_PATH, STATION_DIR, load_capture_rows
from voice_service import VoiceService, text_message


HOST = "127.0.0.1"
# Seules les pages servies par ce PC se connectent : un navigateur annonce toujours
# l'origine de la page. `None` laisse passer les outils locaux, qui n'en ont pas.
LOCAL_ORIGINS = (re.compile(r"https?://(localhost|127\.0\.0\.1|\[::1\])(:\d+)?"), None)
SCENARIOS = (*CLASSES, "auto")
WINDOW_MS = 3000
SERIAL_RETRY_SECONDS = 1
# Une Passerelle qui ne lit plus son USB ne bloque jamais un envoi QG -> Sonde.
SERIAL_WRITE_TIMEOUT_S = 1
ANALYSIS_REPORT_SECONDS = 10
ASSESSMENT_PUBLISH_SECONDS = 2
# Reprise d'état d'un nouveau client : au-delà, la dernière télémétrie n'est plus
# rejouée (même seuil que la liaison muette de l'interface, `LinkMonitor.staleAfter`).
RESUME_TELEMETRY_MAX_AGE_S = 6
RESUME_ALERTS = 30            # capacité du journal d'alertes de l'interface
RESUME_OPERATOR_MESSAGES = 20  # messages terrain (LoRa) rejoués à un nouveau client
OPERATOR_DEDUP_SECONDS = 5     # absorbe la double émission LoRa d'un message
OPERATOR_COOLDOWN_SECONDS = 3  # même délai anti-rafale que l'interface (`operatorCooldown`)
RESUME_RF_SCANS = 10           # bilans de balayage RF rejoués à un nouveau client
RF_SCAN_DEDUP_SECONDS = 5      # absorbe la double émission LoRa d'un bilan FE 4F
RF_SCAN_COOLDOWN_SECONDS = 10  # même délai anti-rafale que la Sonde (kRfScanCooldownMs)
JOURNAL_DIR = STATION_DIR.parent / "data" / "sessions"
SERIAL_CLASS = {
    AlertClass.NONE: "absent",
    AlertClass.PRESENCE: "dynamic",
    AlertClass.VITAL_SIGN: "static",
    AlertClass.STRUCTURAL_KNOCK: "structural_knock",
    AlertClass.UNKNOWN: "unknown",
}


class Station:
    def __init__(self, mode: str, scenario: str | None) -> None:
        self.mode = mode
        self.scenario = scenario
        self.serial_connected = False
        self.revision = 0
        self.clients: set[ServerConnection] = set()
        self.voice = VoiceService(STATION_DIR / "audio")
        self.voice_jobs: asyncio.Queue[tuple[int, str]] = asyncio.Queue(maxsize=16)
        self.analyzer: SessionAnalyzer | None = None
        self.journal: SessionJournal | None = None
        self.journal_error: str | None = None  # raison de l'arrêt du journal, jointe à `status`
        # Derniers messages diffusés, rejoués tels quels (horodatage d'origine compris)
        # à chaque nouveau client : un rechargement en pleine alerte retrouve son état.
        self.recent_alerts: deque[str] = deque(maxlen=RESUME_ALERTS)
        self.last_voice: str | None = None
        self.last_telemetry: tuple[float, str] | None = None
        self.recent_operator_messages: deque[str] = deque(maxlen=RESUME_OPERATOR_MESSAGES)
        self.operator_dedup = MessageDeduplicator(OPERATOR_DEDUP_SECONDS)
        self.recent_rf_scans: deque[str] = deque(maxlen=RESUME_RF_SCANS)
        self.rf_scan_dedup = RfScanDeduplicator(RF_SCAN_DEDUP_SECONDS)
        self.last_rf_trigger = float("-inf")
        self.last_operator_send = float("-inf")
        self.refused_origin: str | None = None
        # Port Série de la Passerelle ouvert par read_serial() ; les écritures QG -> Sonde
        # (fils de travail) sont sérialisées, la lecture continue en parallèle.
        self.serial_connection: serial.Serial | None = None
        self.serial_write_lock = threading.Lock()

    def enable_analysis(self, journal_dir: Path | None) -> None:
        """Activons l'analyse temporelle, copie isolée du flux Série."""
        self.analyzer = SessionAnalyzer()
        if journal_dir is not None:
            try:
                self.journal = SessionJournal(journal_dir)
                print(f"Journal de session — {self.journal.path}", flush=True)
            except OSError as error:
                self.stop_journal(error)

    def observe(self, frame: AlertFrameV2, data: dict) -> None:
        """Copie isolée : une panne d'analyse n'affecte ni le direct ni le journal."""
        if self.analyzer is not None:
            try:
                self.analyzer.observe(frame)
            except Exception as error:  # noqa: BLE001 — l'analyse ne doit jamais interrompre le direct
                print(f"Analyse désactivée — {error!r}", flush=True)
                self.analyzer = None
        self.record("frame", data)

    def record(self, kind: str, data: dict) -> None:
        """Ajoutons une ligne au journal de session, s'il est ouvert. Un disque plein
        n'arrête que lui : l'analyse et le direct continuent."""
        if self.journal is None:
            return
        try:
            self.journal.write(kind, data)
        except Exception as error:  # noqa: BLE001 — le journal ne doit jamais interrompre le direct
            self.stop_journal(error)

    def stop_journal(self, error: Exception) -> None:
        """Arrêtons le journal jusqu'au prochain lancement ; `status` en avertit les
        clients présents, puis chaque nouveau client."""
        print(f"Journal de session arrêté — {error}", flush=True)
        self.close_journal()
        full = getattr(error, "errno", None) == errno.ENOSPC
        self.journal_error = "Disque plein" if full else "Écriture impossible"
        self.publish("status", self.status())

    def close_journal(self) -> None:
        journal, self.journal = self.journal, None
        if journal is not None:
            # La fermeture retente la ligne en attente : elle échoue aussi sur un disque plein.
            with suppress(OSError):
                journal.close()

    async def report_analysis(self) -> None:
        """Publions l'évaluation temporelle aux clients (message optionnel
        `assessment`, ignoré par un client plus ancien) et résumons-la
        périodiquement dans la console et le journal. Rien pendant une coupure de la
        Passerelle : ces chiffres ne sont plus actuels."""
        report_every = max(1, round(ANALYSIS_REPORT_SECONDS / ASSESSMENT_PUBLISH_SECONDS))
        tick = 0
        while True:
            await asyncio.sleep(ASSESSMENT_PUBLISH_SECONDS)
            if self.analyzer is None or not self.serial_connected:
                continue
            tick += 1
            report = tick % report_every == 0
            try:
                for snapshot in self.analyzer.snapshot():
                    self.publish("assessment", snapshot)
                    if report:
                        print(describe(snapshot), flush=True)
                        self.record("assessment", snapshot)
            except Exception as error:  # noqa: BLE001
                print(f"Analyse désactivée — {error!r}", flush=True)
                self.analyzer = None

    def message(self, kind: str, data: dict) -> str:
        return json.dumps({
            "version": 1, "type": kind, "mode": self.mode,
            "timestamp_ms": time.time_ns() // 1_000_000, "data": data,
        }, ensure_ascii=False)

    def publish(self, kind: str, data: dict) -> None:
        raw = self.message(kind, data)
        if kind == "telemetry":
            self.last_telemetry = (time.monotonic(), raw)
        elif kind == "alert":
            self.recent_alerts.append(raw)
        elif kind == "voice":
            self.last_voice = raw
        elif kind == "operator_message":
            self.recent_operator_messages.append(raw)
        elif kind == "rf_scan_result":
            self.recent_rf_scans.append(raw)
        elif kind == "error" and data.get("code") == "serial_lost":
            self.last_telemetry = None
        broadcast(self.clients, raw)

    def resume_messages(self) -> list[str]:
        """Dernier état connu pour un nouveau client, dans l'ordre où l'interface
        l'attend : alertes (chronologiques), messages terrain, bilans RF, annonce,
        télémétrie récente, analyse."""
        messages = list(self.recent_alerts)
        messages.extend(self.recent_operator_messages)
        messages.extend(self.recent_rf_scans)
        if self.last_voice is not None:
            messages.append(self.last_voice)
        if self.last_telemetry is not None:
            stamp, raw = self.last_telemetry
            if time.monotonic() - stamp <= RESUME_TELEMETRY_MAX_AGE_S:
                messages.append(raw)
        if self.analyzer is not None and self.serial_connected:
            try:
                messages.extend(self.message("assessment", snapshot)
                                for snapshot in self.analyzer.snapshot())
            except Exception as error:  # noqa: BLE001 — l'analyse ne bloque jamais une connexion
                print(f"Analyse non rejouée — {error!r}", flush=True)
        return messages

    def status(self) -> dict:
        data = {"scenario": self.scenario}
        if self.mode == "serial":
            data["serial_connected"] = self.serial_connected
            if self.journal_error is not None:
                data["journal_error"] = self.journal_error
        return data

    def report_refusal(self, _socket: ServerConnection, request: Request, response: Response) -> None:
        """Le navigateur cache à la page la raison du refus : disons-la en console, une
        seule fois malgré ses reconnexions."""
        if response.status_code != HTTPStatus.FORBIDDEN:
            return
        origin = request.headers.get("Origin")
        if origin != self.refused_origin:
            self.refused_origin = origin
            print(f"Connexion refusée — page {origin!r}, non servie par ce PC", flush=True)

    async def handle(self, socket: ServerConnection) -> None:
        try:
            # État, reprise puis abonnement sans `await` intermédiaire : aucun message
            # diffusé entre-temps (une coupure n'est signalée qu'une fois) ne peut être
            # perdu ni doublé.
            for raw in (self.message("status", self.status()), *self.resume_messages()):
                broadcast({socket}, raw)
            self.clients.add(socket)
            async for raw in socket:
                command = None
                if isinstance(raw, str):
                    try:
                        command = json.loads(raw)
                    except ValueError:
                        command = None
                kind = command.get("type") if isinstance(command, dict) else None
                if kind == "send_operator_message":
                    error = await self.send_operator_message(command.get("text"))
                    if error is not None:
                        await socket.send(self.message("error", error))
                    continue
                if kind == "trigger_rf_scan":
                    error = await self.trigger_rf_scan(command.get("mode"))
                    if error is not None:
                        await socket.send(self.message("error", error))
                    continue
                scenario = command.get("scenario") if kind == "set_scenario" else None
                if self.mode == "replay" and isinstance(scenario, str) and scenario in SCENARIOS:
                    if scenario != self.scenario:
                        self.scenario = scenario
                        self.revision += 1
                    self.publish("status", self.status())
                else:
                    await socket.send(self.message("error", {"code": "invalid_command"}))
        except ConnectionClosed:
            pass
        finally:
            self.clients.discard(socket)

    def operator_message(self, message: TacticalMessage, now: float) -> bool:
        """Diffusons un message terrain relayé par LoRa, une seule fois malgré
        sa double émission. Vrai s'il a été publié."""
        if not self.operator_dedup.accept(message, now):
            return False
        self.publish_operator_message({
            "direction": "probe_to_qg",
            "node_id": message.node_id, "msg_seq": message.msg_seq, "text": message.text,
            "timestamp_ms": time.time_ns() // 1_000_000,
            "rssi": message.rssi_dbm, "snr": message.snr_db,
        })
        return True

    def publish_operator_message(self, data: dict) -> None:
        """Diffusion, historique de reprise (20 derniers, deux sens) et journal."""
        self.publish("operator_message", data)
        self.record("operator_message", data)

    def write_serial(self, payload: bytes) -> None:
        """Écriture sur l'USB de la Passerelle depuis un fil de travail : les écritures
        sont sérialisées, la lecture de read_serial() continue en parallèle."""
        with self.serial_write_lock:
            connection = self.serial_connection
            if connection is None:
                raise serial.SerialException("Passerelle non connectée")
            connection.write(payload)

    async def send_operator_message(self, text: object) -> dict | None:
        """QG -> Sonde : écrivons `MSG:<texte>` sur l'USB de la Passerelle, qui l'émet
        deux fois en LoRa (trame FE 4E, sans accusé de réception radio). Délai anti-rafale
        de 3 s, commun à tous les clients. Retourne l'erreur destinée au seul demandeur,
        ou None si la ligne a été écrite."""
        try:
            line = operator_command(text)
        except ValueError as error:
            return {"code": "operator_message_invalid", "reason": str(error)}
        if self.mode != "serial" or self.serial_connection is None:
            return {"code": "operator_message_failed", "reason": "Passerelle non connectée"}
        now = time.monotonic()
        wait = self.last_operator_send + OPERATOR_COOLDOWN_SECONDS - now
        if wait > 0:
            return {"code": "operator_message_failed",
                    "reason": f"Un message vient de partir, réessayez dans {math.ceil(wait)} s"}
        self.last_operator_send = now
        try:
            await asyncio.to_thread(self.write_serial, line)
        except (serial.SerialException, OSError) as error:
            self.last_operator_send = float("-inf")
            print(f"Message QG non transmis — {error}", flush=True)
            return {"code": "operator_message_failed", "reason": "Écriture USB impossible"}
        self.publish_operator_message({
            "direction": "qg_to_probe",
            "node_id": BROADCAST_NODE, "msg_seq": None,
            "text": line[len(b"MSG:"):-1].decode("utf-8"),
            "timestamp_ms": time.time_ns() // 1_000_000,
            "rssi": None, "snr": None,
        })
        return None

    def rf_scan_result(self, result: RfScanResult, now: float) -> bool:
        """Diffusons un bilan de balayage RF relayé par LoRa (FE 53), une seule fois
        malgré sa double émission ; il rejoint la reprise d'état (10 derniers) et le
        journal. Vrai s'il a été publié."""
        if not self.rf_scan_dedup.accept(result, now):
            return False
        data = result.to_data(time.time_ns() // 1_000_000)
        self.publish("rf_scan_result", data)
        self.record("rf_scan_result", data)
        return True

    async def trigger_rf_scan(self, mode: object) -> dict | None:
        """QG -> Sonde : écrivons `SCAN_RF:FAST|FULL` sur l'USB de la Passerelle, qui
        émet la commande FE 50 deux fois en LoRa (sans accusé de réception radio).
        Délai anti-rafale de 10 s. Retourne l'erreur destinée au seul demandeur."""
        try:
            line = scan_command(mode)
        except ValueError as error:
            return {"code": "rf_scan_invalid", "reason": str(error)}
        if self.mode != "serial" or self.serial_connection is None:
            return {"code": "rf_scan_failed", "reason": "Passerelle non connectée"}
        now = time.monotonic()
        if now - self.last_rf_trigger < RF_SCAN_COOLDOWN_SECONDS:
            wait = RF_SCAN_COOLDOWN_SECONDS - (now - self.last_rf_trigger)
            return {"code": "rf_scan_cooldown", "reason": f"Balayage déjà demandé, réessayez dans {wait:.0f} s"}
        self.last_rf_trigger = now
        try:
            await asyncio.to_thread(self.write_serial, line)
        except (serial.SerialException, OSError) as error:
            self.last_rf_trigger = float("-inf")
            print(f"Balayage RF non transmis — {error}", flush=True)
            return {"code": "rf_scan_failed", "reason": "Écriture USB impossible"}
        self.publish("rf_scan_status", {
            "state": "requested", "mode": mode,
            "timestamp_ms": time.time_ns() // 1_000_000,
        })
        return None

    def sample(self, data: dict, *, alert: int | None, voice: int | None) -> None:
        """Diffusons une mesure, puis l'alerte à créer et l'annonce due, par leur numéro."""
        self.publish("telemetry", data)
        if alert is not None:
            self.publish("alert", {**data, "alert_id": alert})
        if voice is not None and self.clients:
            label = data["classification"]
            try:
                self.voice_jobs.put_nowait((voice, label))
            except asyncio.QueueFull:
                self.publish("voice", {"alert_id": voice, **text_message(label)})

    async def announce(self) -> None:
        while True:
            alert_id, label = await self.voice_jobs.get()
            try:
                message = await asyncio.to_thread(self.voice.prepare, label)
            except Exception:
                message = text_message(label)
            self.publish("voice", {"alert_id": alert_id, **message})


def serial_data(frame: AlertFrameV2) -> dict:
    return {
        "classification": SERIAL_CLASS[frame.tinyml_class],
        "state": frame.tinyml_state.name.lower(),
        "confidence_pct": frame.confidence_pct,
        "dist_cm": None if frame.dist_cm == DIST_UNKNOWN else frame.dist_cm,
        "gates": None, "capture": None, "capture_ms": None, "window_ms": None,
        "frame_type": frame.type.name.lower(), "seq": frame.seq,
        "uptime_ms": frame.uptime_ms, "node_id": frame.node_id, "flags": frame.flags,
        "radar_state": frame.radar_state, "piezo_shock": frame.piezo_shock,
        "ble_count": frame.ble_count,
    }


async def read_serial(station: Station, port: str, baud: int) -> None:
    """Lisons la Passerelle et rouvrons son port chaque seconde s'il manque. Un seul
    message par changement : port absent (`status`), perdu (`serial_lost`), retrouvé
    (`status`)."""
    # Hors de la boucle : une coupure USB de moins de 6 s ne répète aucune alerte.
    episodes = AlertEpisodes()
    missing = False  # absence ou perte déjà signalée
    while True:
        try:
            with serial.Serial(port, baudrate=baud, timeout=0.2,
                               write_timeout=SERIAL_WRITE_TIMEOUT_S) as connection:
                stream = GatewayStream()
                station.serial_connection = connection
                station.serial_connected = True
                missing = False
                print(f"Passerelle connectée — {port}", flush=True)
                station.publish("status", station.status())
                try:
                    while True:
                        size = min(connection.in_waiting or 1, 4096)
                        chunk = await asyncio.to_thread(connection.read, size)
                        for frame in stream.feed(chunk):
                            if isinstance(frame, TacticalMessage):
                                station.operator_message(frame, time.monotonic())
                                continue
                            if isinstance(frame, RfScanResult):
                                station.rf_scan_result(frame, time.monotonic())
                                continue
                            data = serial_data(frame)
                            alert, voice = episodes.update(
                                data["node_id"], data["state"], data["classification"],
                                time.monotonic_ns() // 1_000_000, audible=bool(station.clients))
                            station.sample(data, alert=alert, voice=voice)
                            station.observe(frame, data)
                finally:
                    station.serial_connection = None
        except OSError as error:  # dont serial.SerialException
            if not missing:
                missing = True
                lost = station.serial_connected
                station.serial_connected = False
                print(f"Passerelle {'perdue' if lost else 'absente'}, la Station réessaie — {error}", flush=True)
                if lost:
                    station.publish("error", {"code": "serial_lost"})
                else:
                    station.publish("status", station.status())
            await asyncio.sleep(SERIAL_RETRY_SECONDS)


class Replay:
    def __init__(self) -> None:
        self.alert_ids = count(1)
        self.model = load(MODEL_PATH)
        if self.model.n_features_in_ != len(FEATURE_NAMES) or set(self.model.classes_) != set(CLASSES):
            raise ValueError("Le modèle Station ne correspond pas aux captures radar")
        self.captures = {label: load_capture_rows(DATA_DIR / f"{label}.csv") for label in CLASSES}
        if any(len(rows) < 2 or rows[-1][0] <= rows[0][0] for rows in self.captures.values()):
            raise ValueError("Chaque capture doit contenir au moins deux instants distincts")

    async def run(self, station: Station) -> None:
        while True:
            revision = station.revision
            labels = CLASSES if station.scenario == "auto" else (station.scenario,)
            for label in labels:
                await self.play_capture(station, label, revision)
                if revision != station.revision:
                    break

    async def play_capture(self, station: Station, label: str, revision: int) -> None:
        window = deque()
        active_alert = None
        loop = asyncio.get_running_loop()
        started_at = loop.time()
        capture = self.captures[label]
        first_ms = capture[0][0]
        for capture_ms, values in capture:
            elapsed_ms = capture_ms - first_ms
            await asyncio.sleep(max(0, started_at + elapsed_ms / 1000 - loop.time()))
            if revision != station.revision:
                return
            scores, = await asyncio.to_thread(self.model.predict_proba, [values])
            if revision != station.revision:
                return
            window.append((capture_ms, scores))
            while window[0][0] < capture_ms - WINDOW_MS:
                window.popleft()
            average = np.mean([scores for _, scores in window], axis=0)
            best = int(average.argmax())
            classification = str(self.model.classes_[best])
            state = "idle"
            if classification != "absent":
                state = "confirmed" if elapsed_ms >= WINDOW_MS else "suspect"
            confirmed = classification if state == "confirmed" else None
            alert = None if confirmed in (None, active_alert) else next(self.alert_ids)
            station.sample({
                "classification": classification, "state": state,
                "confidence_pct": round(float(average[best]) * 100),
                "dist_cm": None if values[0] == DIST_UNKNOWN else values[0],
                "gates": values[1:], "capture": label, "capture_ms": capture_ms,
                "window_ms": WINDOW_MS, "frame_type": None, "seq": None,
                "uptime_ms": None, "node_id": None, "flags": None, "radar_state": None,
                "piezo_shock": None, "ble_count": None,
            }, alert=alert, voice=alert)
            active_alert = confirmed
        # Nous conservons un intervalle radar au raccord entre deux captures.
        await asyncio.sleep((capture[-1][0] - first_ms) / (len(capture) - 1) / 1000)


async def run(args: argparse.Namespace) -> None:
    load_dotenv(STATION_DIR / ".env")
    station = Station(args.mode, args.scenario if args.mode == "replay" else None)
    replay = Replay() if args.mode == "replay" else None
    if args.mode == "serial":
        station.enable_analysis(None if args.no_journal else args.journal_dir)
    async with serve(station.handle, args.host, args.ws_port, max_size=4096, origins=LOCAL_ORIGINS,
                     process_response=station.report_refusal) as server:
        port = server.sockets[0].getsockname()[1]
        host = f"[{args.host}]" if ":" in args.host else args.host
        print(f"Station {args.mode} — ws://{host}:{port}", flush=True)
        tasks = [asyncio.create_task(station.announce())]
        if station.analyzer is not None:
            tasks.append(asyncio.create_task(station.report_analysis()))
        try:
            if replay is not None:
                await replay.run(station)
            else:
                await read_serial(station, args.port, args.baud)
        finally:
            for task in tasks:
                task.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
            station.close_journal()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("replay", "serial"), required=True)
    parser.add_argument("--scenario", choices=SCENARIOS, default="auto")
    parser.add_argument("--host", default=HOST, help="adresse d’écoute WebSocket")
    parser.add_argument("--ws-port", type=int, default=8765, help="port WebSocket local")
    parser.add_argument("--port", help="port Série de la Passerelle (ex. COM5)")
    parser.add_argument("--baud", type=int, default=115200, help="débit Série")
    parser.add_argument("--journal-dir", type=Path, default=JOURNAL_DIR,
                        help="dossier du journal de session Série (JSONL)")
    parser.add_argument("--no-journal", action="store_true",
                        help="analyse en console uniquement, sans journal sur disque")
    args = parser.parse_args()
    if not 0 <= args.ws_port <= 65535:
        parser.error("--ws-port doit être compris entre 0 et 65535")
    if args.mode == "serial" and (not args.port or args.baud <= 0):
        parser.error("le mode serial exige --port et un débit positif")
    try:
        asyncio.run(run(args))
    except KeyboardInterrupt:
        pass
    except (OSError, ValueError) as error:
        parser.exit(1, f"Station — {error}\n")


if __name__ == "__main__":
    main()
