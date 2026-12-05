"""Diffusons les événements de la Station sur un WebSocket local."""

import argparse
import asyncio
from collections import deque
from itertools import count
import json
import time

from dotenv import load_dotenv
from joblib import load
import numpy as np
import serial
from websockets.asyncio.server import ServerConnection, broadcast, serve
from websockets.exceptions import ConnectionClosed

from alert_frame import DIST_UNKNOWN, AlertClass, AlertFrameStream, AlertFrameV2, AlertState
from train_model import CLASSES, DATA_DIR, FEATURE_NAMES, MODEL_PATH, STATION_DIR, load_capture_rows
from voice_service import VoiceService, text_message


HOST = "127.0.0.1"
SCENARIOS = (*CLASSES, "auto")
WINDOW_MS = 3000
SERIAL_RETRY_SECONDS = 1
SERIAL_VOICE_INTERVAL = 8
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
        self.alert_ids = count(1)
        self.voice = VoiceService(STATION_DIR / "audio")
        self.voice_jobs: asyncio.Queue[tuple[int, str]] = asyncio.Queue(maxsize=16)

    def message(self, kind: str, data: dict) -> str:
        return json.dumps({
            "version": 1, "type": kind, "mode": self.mode,
            "timestamp_ms": time.time_ns() // 1_000_000, "data": data,
        }, ensure_ascii=False)

    def publish(self, kind: str, data: dict) -> None:
        broadcast(self.clients, self.message(kind, data))

    def status(self) -> dict:
        data = {"scenario": self.scenario}
        if self.mode == "serial":
            data["serial_connected"] = self.serial_connected
        return data

    async def handle(self, socket: ServerConnection) -> None:
        try:
            await socket.send(self.message("status", self.status()))
            self.clients.add(socket)
            async for raw in socket:
                scenario = None
                if isinstance(raw, str):
                    try:
                        command = json.loads(raw)
                    except ValueError:
                        command = None
                    if isinstance(command, dict) and command.get("type") == "set_scenario":
                        scenario = command.get("scenario")
                if self.mode == "replay" and scenario in SCENARIOS:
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

    def sample(self, data: dict, *, alert: bool) -> None:
        self.publish("telemetry", data)
        if alert:
            alert_id = next(self.alert_ids)
            self.publish("alert", {**data, "alert_id": alert_id})
            label = data["classification"]
            if self.clients:
                try:
                    self.voice_jobs.put_nowait((alert_id, label))
                except asyncio.QueueFull:
                    if self.mode != "serial":
                        self.publish("voice", {"alert_id": alert_id, **text_message(label)})

    async def announce(self) -> None:
        last_announcement = float("-inf")
        while True:
            alert_id, label = await self.voice_jobs.get()
            if self.mode == "serial" and time.monotonic() - last_announcement < SERIAL_VOICE_INTERVAL:
                continue
            try:
                message = await asyncio.to_thread(self.voice.prepare, label)
            except Exception:
                message = text_message(label)
            self.publish("voice", {"alert_id": alert_id, **message})
            last_announcement = time.monotonic()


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
    confirmed_classes: dict[int, AlertClass] = {}
    while True:
        try:
            with serial.Serial(port, baudrate=baud, timeout=0.2) as connection:
                stream = AlertFrameStream()
                station.serial_connected = True
                station.publish("status", station.status())
                while True:
                    size = min(connection.in_waiting or 1, 4096)
                    chunk = await asyncio.to_thread(connection.read, size)
                    for frame in stream.feed(chunk):
                        alert = False
                        if frame.tinyml_state == AlertState.IDLE:
                            confirmed_classes.pop(frame.node_id, None)
                        elif frame.tinyml_state == AlertState.CONFIRMED:
                            alert = confirmed_classes.get(frame.node_id) != frame.tinyml_class
                            confirmed_classes[frame.node_id] = frame.tinyml_class
                        station.sample(serial_data(frame), alert=alert)
        except serial.SerialException:
            station.serial_connected = False
            station.publish("error", {"code": "serial_lost"})
            await asyncio.sleep(SERIAL_RETRY_SECONDS)


class Replay:
    def __init__(self) -> None:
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
            station.sample({
                "classification": classification, "state": state,
                "confidence_pct": round(float(average[best]) * 100),
                "dist_cm": None if values[0] == DIST_UNKNOWN else values[0],
                "gates": values[1:], "capture": label, "capture_ms": capture_ms,
                "window_ms": WINDOW_MS, "frame_type": None, "seq": None,
                "uptime_ms": None, "node_id": None, "flags": None, "radar_state": None,
                "piezo_shock": None, "ble_count": None,
            }, alert=confirmed is not None and confirmed != active_alert)
            active_alert = confirmed
        # Nous conservons un intervalle radar au raccord entre deux captures.
        await asyncio.sleep((capture[-1][0] - first_ms) / (len(capture) - 1) / 1000)


async def run(args: argparse.Namespace) -> None:
    load_dotenv(STATION_DIR / ".env")
    station = Station(args.mode, args.scenario if args.mode == "replay" else None)
    replay = Replay() if args.mode == "replay" else None
    async with serve(station.handle, args.host, args.ws_port, max_size=4096) as server:
        port = server.sockets[0].getsockname()[1]
        host = f"[{args.host}]" if ":" in args.host else args.host
        print(f"Station {args.mode} — ws://{host}:{port}", flush=True)
        voice_task = asyncio.create_task(station.announce())
        try:
            if replay is not None:
                await replay.run(station)
            else:
                await read_serial(station, args.port, args.baud)
        finally:
            voice_task.cancel()
            await asyncio.gather(voice_task, return_exceptions=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("replay", "serial"), required=True)
    parser.add_argument("--scenario", choices=SCENARIOS, default="auto")
    parser.add_argument("--host", default=HOST, help="adresse d’écoute WebSocket")
    parser.add_argument("--ws-port", type=int, default=8765, help="port WebSocket local")
    parser.add_argument("--port", help="port Série de la Passerelle (ex. COM5)")
    parser.add_argument("--baud", type=int, default=115200, help="débit Série")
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
