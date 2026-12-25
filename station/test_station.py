"""Vérifions le WebSocket du rejeu, le flux Série et la cascade vocale."""

from argparse import Namespace
import asyncio
from dataclasses import replace
import json
import os
import subprocess
import sys
import time
import unittest
from unittest.mock import MagicMock, patch

import requests
import serial
from websockets.asyncio.client import connect
from websockets.asyncio.server import serve
from websockets.exceptions import InvalidStatus

from analysis import SessionAnalyzer
from alert_frame import AlertFrameV2, AlertState, decode_alert_frame, encode_alert_frame
from main import RESUME_OPERATOR_MESSAGES, Station, read_serial, run, serial_data
from tactical_msg import (
    DOWN_MAGIC, GatewayStream, MessageDeduplicator, TacticalMessage, clean_operator_text,
    decode_tactical_msg, decode_tactical_relay, encode_tactical_msg, encode_tactical_relay,
    operator_command,
)
from test_alert_frame import FRAME, GOLDEN
from train_model import STATION_DIR
from voice_service import VoiceService


EXPECTED_ALERT_TEXT = {
    "dynamic": "Atansyon! Siyal yon mouvman fò detekte nan zòn nan. Verifye kote a touswit.",
    "static": "Atansyon! Sanble gen yon moun imobil detekte nan zòn nan. Verifye ak prekosyon.",
    "structural_knock": "Alèt! Siyal plizyè frap detekte nan estrikti a. Verifye zòn nan touswit.",
    "unknown": "Atansyon! Nou resevwa yon siyal alèt sou stasyon an. Verifye ekran w.",
}


# Vecteur de référence partagé avec test/native/test_tactical_msg.cpp :
# « Victime localisée », Sonde 7, msg_seq 42.
TACTICAL_GOLDEN = bytes.fromhex(
    "fe4d072a12" + "Victime localisée".encode().hex() + "298b")

# Sens QG -> Sonde, partagé avec test/native/test_tactical_msg.cpp et app/test :
# « Évacuez la zone », toutes les Sondes (0x00), msg_seq 42.
DOWN_GOLDEN = bytes.fromhex(
    "fe4e002a10" + "Évacuez la zone".encode().hex() + "4d6d")


def relay(text: str, *, node: int = 7, seq: int = 42, rssi: int = -97, snr_qdb: int = -22) -> bytes:
    return encode_tactical_relay(encode_tactical_msg(node, seq, text.encode()), rssi, snr_qdb)


class TacticalMessageTests(unittest.TestCase):
    def test_golden_frame_matches_firmware(self):
        self.assertEqual(encode_tactical_msg(7, 42, "Victime localisée".encode()), TACTICAL_GOLDEN)
        message = decode_tactical_msg(TACTICAL_GOLDEN)
        self.assertEqual(message, TacticalMessage(7, 42, "Victime localisée"))
        self.assertEqual(len(TACTICAL_GOLDEN), 25)

    def test_relay_carries_rssi_and_snr(self):
        raw = relay("Besoin médical")
        self.assertEqual(raw[:5], bytes.fromhex("fe529fffea"))
        self.assertEqual(decode_tactical_relay(raw),
                         TacticalMessage(7, 42, "Besoin médical", rssi_dbm=-97, snr_db=-5.5))

    def test_invalid_crc_magic_and_text_are_rejected(self):
        for index in (3, 6, len(TACTICAL_GOLDEN) - 1):
            with self.subTest(index=index):
                corrupted = bytearray(TACTICAL_GOLDEN)
                corrupted[index] ^= 0x01
                with self.assertRaises(ValueError):
                    decode_tactical_msg(corrupted)
        with self.assertRaises(ValueError):
            decode_tactical_relay(b"\xfe\x4d" + relay("Zone sécurisée")[2:])
        for text in (b"", b"x" * 49, b"\xfe", b"a\nb", b"\xc3"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                encode_tactical_msg(7, 1, text)

    def test_gateway_stream_mixes_alert_frames_and_messages(self):
        alert = encode_alert_frame(FRAME)
        # 17 octets de texte : trame LoRa de 24 octets, comme une Trame d'alerte.
        seventeen = relay("Accès bloqué N2", seq=43)
        self.assertEqual(len(seventeen) - 5, 24)
        corrupted = bytearray(relay("Zone sécurisée", seq=44))
        corrupted[-3] ^= 0x01
        payload = (b"\x00\xfe" + alert + relay("Victime localisée") + bytes(corrupted)
                   + alert + seventeen + b"\x02\x01" + alert)
        expected = [FRAME, TacticalMessage(7, 42, "Victime localisée", -97, -5.5), FRAME,
                    TacticalMessage(7, 43, "Accès bloqué N2", -97, -5.5), FRAME]
        for size in (1, 7, len(payload)):
            with self.subTest(chunk=size):
                stream = GatewayStream()
                items = []
                for start in range(0, len(payload), size):
                    items.extend(stream.feed(payload[start:start + size]))
                self.assertEqual(items, expected)

    def test_down_golden_frame_matches_firmware(self):
        self.assertEqual(encode_tactical_msg(0, 42, "Évacuez la zone".encode(), magic=DOWN_MAGIC),
                         DOWN_GOLDEN)
        self.assertEqual(decode_tactical_msg(DOWN_GOLDEN, magic=DOWN_MAGIC),
                         TacticalMessage(0, 42, "Évacuez la zone"))
        # Chaque sens n'accepte que son magic ; une FE 4E n'est jamais relayée.
        with self.assertRaises(ValueError):
            decode_tactical_msg(DOWN_GOLDEN)
        with self.assertRaises(ValueError):
            decode_tactical_msg(TACTICAL_GOLDEN, magic=DOWN_MAGIC)
        with self.assertRaises(ValueError):
            encode_tactical_relay(DOWN_GOLDEN, -90, 0)
        with self.assertRaises(ValueError):
            encode_tactical_msg(0, 1, b"ok", magic=b"\xfe\x52")
        # Une FE 4E égarée sur l'USB de la Passerelle n'est jamais prise pour un message.
        stream = GatewayStream()
        alert = encode_alert_frame(FRAME)
        self.assertEqual(stream.feed(DOWN_GOLDEN + alert), [FRAME])

    def test_operator_text_validation_and_cleaning(self):
        self.assertEqual(clean_operator_text("  Restez en position "), "Restez en position")
        self.assertEqual(clean_operator_text("Zone\tnord"), "Zone nord")
        self.assertEqual(clean_operator_text("é" * 24), "é" * 24)          # 48 octets
        self.assertEqual(operator_command("Évacuez la zone"), "MSG:Évacuez la zone\n".encode())
        for text, reason in (("", "vide"), ("   \t", "vide"), ("a\nb", "Saut de ligne"),
                             ("a\rb", "Saut de ligne"), ("x" * 49, "trop long"),
                             ("é" * 25, "trop long"), (None, "absent"), (42, "absent"),
                             ("\ud800", "UTF-8")):
            with self.subTest(text=text), self.assertRaisesRegex(ValueError, reason):
                clean_operator_text(text)

    def test_deduplicates_lora_repetition_within_five_seconds(self):
        dedup = MessageDeduplicator(5)
        message = TacticalMessage(7, 42, "Victime localisée")
        self.assertTrue(dedup.accept(message, 100.0))
        self.assertFalse(dedup.accept(message, 100.4))      # répétition LoRa
        self.assertFalse(dedup.accept(message, 104.9))
        self.assertTrue(dedup.accept(TacticalMessage(7, 43, "Besoin médical"), 101.0))
        self.assertTrue(dedup.accept(TacticalMessage(8, 42, "Victime localisée"), 101.0))
        self.assertTrue(dedup.accept(message, 105.0))       # fenêtre écoulée


class EndOfPort(Exception):
    """Arrête `read_serial()` après le dernier essai prévu."""


class StationTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.enterContext(patch("builtins.print"))  # lignes de console de la Station

    async def test_only_pages_served_by_this_pc_may_connect(self):
        """Serveur ouvert par `run()`, comme au lancement réel de la Station."""
        args = Namespace(mode="serial", host="127.0.0.1", ws_port=0, port="COM5", baud=115200, no_journal=True)
        console = asyncio.Queue()
        with patch("main.load_dotenv"), \
                patch("main.serial.Serial", side_effect=serial.SerialException("Port absent")), \
                patch("builtins.print", side_effect=lambda line, **_: console.put_nowait(line)):
            task = asyncio.create_task(run(args))
            try:
                async with asyncio.timeout(5):
                    url = (await console.get()).split()[-1]
                    self.assertIn("Passerelle absente", await console.get())
                for origin in ("https://tiers.example", "null", "http://localhost.tiers.example",
                               "http://127.0.0.1.tiers.example:8080", "http://192.168.1.20:8080"):
                    with self.subTest(origin=origin):
                        async with asyncio.timeout(5):
                            for _ in range(2):  # la page réessaie : une seule ligne en console
                                with self.assertRaises(InvalidStatus) as refused:
                                    await connect(url, origin=origin)
                                self.assertEqual(refused.exception.response.status_code, 403)
                            self.assertIn(repr(origin), await console.get())
                for origin in ("http://127.0.0.1:8080", "http://localhost:8080", "http://[::1]:8080",
                               None):  # outil local, sans navigateur
                    with self.subTest(origin=origin):
                        async with asyncio.timeout(5), connect(url, origin=origin) as socket:
                            status = json.loads(await socket.recv())
                            self.assertEqual(status["data"], {"scenario": None, "serial_connected": False})
                self.assertTrue(console.empty())
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)

    async def test_replay_cli_websocket(self):
        process = subprocess.Popen(
            [sys.executable, "-X", "utf8", str(STATION_DIR / "main.py"),
             "--mode", "replay", "--ws-port", "0"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            env={**os.environ, "ELEVENLABS_API_KEY": ""}, text=True, encoding="utf-8",
        )
        try:
            line = await asyncio.wait_for(asyncio.to_thread(process.stdout.readline), timeout=20)
            self.assertIn("ws://127.0.0.1:", line)
            url = line.split()[-1]
            async with connect(url) as socket, asyncio.timeout(10):
                status = json.loads(await socket.recv())
                self.assertEqual(status["data"], {"scenario": "auto"})
                captures = []
                while len(captures) < 3:
                    event = json.loads(await socket.recv())
                    if event["type"] != "telemetry":
                        continue
                    self.assertEqual(event["version"], 1)
                    self.assertEqual(event["mode"], "replay")
                    self.assertIsInstance(event["timestamp_ms"], int)
                    data = event["data"]
                    self.assertEqual(data["capture"], "absent")
                    self.assertEqual(data["window_ms"], 3000)
                    self.assertEqual(len(data["gates"]), 16)
                    self.assertIn(data["classification"], ("absent", "static", "dynamic"))
                    captures.append(data["capture_ms"])
                self.assertEqual(captures, sorted(set(captures)))
                await socket.send('{"type":"set_scenario","scenario":"dynamic"}')
                alert_id = None
                switched = False
                while True:
                    event = json.loads(await socket.recv())
                    if event["type"] == "status":
                        switched = event["data"] == {"scenario": "dynamic"}
                    if event["type"] == "alert" and event["data"]["capture"] == "dynamic":
                        self.assertTrue(switched)
                        self.assertEqual(event["data"]["state"], "confirmed")
                        alert_id = event["data"]["alert_id"]
                    if event["type"] == "voice" and event["data"]["alert_id"] == alert_id:
                        self.assertIn(event["data"]["source"], ("local", "text"))
                        self.assertEqual(event["data"]["language"], "ht")
                        self.assertEqual(event["data"]["text"], EXPECTED_ALERT_TEXT["dynamic"])
                        break
        finally:
            if process.poll() is None:
                process.terminate()
            await asyncio.to_thread(process.wait, timeout=5)
            process.stdout.close()

    async def test_serial_loopback_websocket(self):
        station = Station("serial", None)
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                status = json.loads(await socket.recv())
                self.assertEqual(status["data"], {"scenario": None, "serial_connected": False})
                with serial.serial_for_url("loop://", timeout=0.2) as connection:
                    connection.write(b"\xff" + GOLDEN + encode_alert_frame(AlertFrameV2()))
                    with patch("main.serial.Serial", return_value=connection):
                        task = asyncio.create_task(read_serial(station, "COM5", 115200))
                        try:
                            ready, telemetry, alert, heartbeat = [
                                json.loads(await socket.recv()) for _ in range(4)
                            ]
                            self.assertEqual(ready["type"], "status")
                            self.assertTrue(ready["data"]["serial_connected"])
                            self.assertEqual([event["type"] for event in (telemetry, alert, heartbeat)],
                                             ["telemetry", "alert", "telemetry"])
                            self.assertEqual(alert["data"]["classification"], "structural_knock")
                            self.assertEqual(alert["data"]["seq"], 0x1234)
                            self.assertEqual(heartbeat["data"]["frame_type"], "heartbeat")
                            self.assertIsNone(heartbeat["data"]["dist_cm"])
                        finally:
                            task.cancel()
                            await asyncio.gather(task, return_exceptions=True)

    async def test_serial_reopens_after_usb_disconnect(self):
        station = Station("serial", None)
        disconnected = MagicMock()
        failed_connection = disconnected.__enter__.return_value
        failed_connection.in_waiting = len(GOLDEN)
        failed_connection.read.side_effect = [GOLDEN[:12], serial.SerialException("USB retiré")]
        with serial.serial_for_url("loop://", timeout=0.2) as recovered:
            recovered.write(encode_alert_frame(AlertFrameV2(seq=7)))
            async with serve(station.handle, "127.0.0.1", 0) as server:
                port = server.sockets[0].getsockname()[1]
                async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                    await socket.recv()
                    with patch("main.serial.Serial", side_effect=[
                        disconnected, serial.SerialException("Port absent"), recovered,
                    ]) as open_serial:
                        task = asyncio.create_task(read_serial(station, "COM5", 115200))
                        try:
                            initial, lost = [json.loads(await socket.recv()) for _ in range(2)]
                            self.assertTrue(initial["data"]["serial_connected"])
                            self.assertEqual((lost["type"], lost["data"]), ("error", {"code": "serial_lost"}))
                            async with connect(f"ws://127.0.0.1:{port}") as late:  # pendant la coupure
                                self.assertFalse(json.loads(await late.recv())["data"]["serial_connected"])
                            ready, sample = [json.loads(await socket.recv()) for _ in range(2)]
                            self.assertEqual(ready["type"], "status")
                            self.assertTrue(ready["data"]["serial_connected"])
                            self.assertGreaterEqual(ready["timestamp_ms"] - lost["timestamp_ms"], 1900)
                            self.assertEqual(sample["type"], "telemetry")
                            self.assertEqual(sample["data"]["seq"], 7)
                            self.assertEqual(open_serial.call_count, 3)
                            disconnected.__exit__.assert_called_once()
                        finally:
                            task.cancel()
                            await asyncio.gather(task, return_exceptions=True)

    async def test_serial_port_reports_each_change_once(self):
        """Absent, trouvé, perdu, retrouvé : un message et une ligne de console chacun,
        quel que soit le nombre d'essais entre deux."""
        def port(error: OSError) -> MagicMock:
            connection = MagicMock()
            connection.__enter__.return_value.in_waiting = len(GOLDEN)
            connection.__enter__.return_value.read.side_effect = [encode_alert_frame(AlertFrameV2()), error]
            return connection

        absent = [serial.SerialException("Port absent")] * 30
        attempts = [*absent, port(serial.SerialException("USB retiré")),
                    *absent, port(OSError(5, "Erreur d'entrée-sortie")),  # `in_waiting` sous Linux
                    *absent, EndOfPort]
        station = Station("serial", None)
        events = []
        with patch("main.serial.Serial", side_effect=attempts) as open_serial, \
                patch("main.SERIAL_RETRY_SECONDS", 0), \
                patch("builtins.print") as printed, \
                patch.object(station, "publish", side_effect=lambda kind, data: events.append((kind, data))), \
                self.assertRaises(EndOfPort):
            await read_serial(station, "COM5", 115200)
        self.assertEqual(open_serial.call_count, len(attempts))
        missing = ("status", {"scenario": None, "serial_connected": False})
        ready = ("status", {"scenario": None, "serial_connected": True})
        telemetry = ("telemetry", serial_data(AlertFrameV2()))
        lost = ("error", {"code": "serial_lost"})
        self.assertEqual(events, [missing, ready, telemetry, lost, ready, telemetry, lost])
        self.assertEqual([call.args[0].split()[1].strip(",") for call in printed.call_args_list],
                         ["absente", "connectée", "perdue", "connectée", "perdue"])

    async def test_new_client_resumes_last_known_state(self):
        station = Station("serial", None)
        station.serial_connected = True
        station.analyzer = SessionAnalyzer()
        station.analyzer.observe(FRAME)
        older = serial_data(replace(FRAME, seq=FRAME.seq - 1))
        data = serial_data(FRAME)
        with patch("main.time", wraps=time) as clock:
            # Télémétrie à t=100, client à t=105 (5 s) ; nouvelle télémétrie à t=106, client à t=113 (7 s).
            clock.monotonic.side_effect = [100, 100, 105, 106, 113]
            station.publish("telemetry", older)
            station.sample(data, alert=1, voice=1)    # sans client : aucune annonce en file
            station.publish("voice", {"alert_id": 1, "language": "ht", "source": "text",
                                      "text": EXPECTED_ALERT_TEXT["structural_knock"]})
            original_alert = station.recent_alerts[-1]
            async with serve(station.handle, "127.0.0.1", 0) as server:
                port = server.sockets[0].getsockname()[1]
                async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                    events = [json.loads(await socket.recv()) for _ in range(5)]
                    self.assertEqual([event["type"] for event in events],
                                     ["status", "alert", "voice", "telemetry", "assessment"])
                    status, alert, voice, telemetry, assessment = events
                    self.assertEqual(status["data"], {"scenario": None, "serial_connected": True})
                    # L'alerte est rejouée telle quelle, horodatage d'origine compris.
                    self.assertEqual(alert, json.loads(original_alert))
                    self.assertEqual(alert["data"]["alert_id"], 1)
                    self.assertEqual(voice["data"]["alert_id"], 1)
                    self.assertEqual(telemetry["data"], data)
                    self.assertEqual(assessment["data"]["node_id"], FRAME.node_id)
                    self.assertEqual(assessment["data"]["frames"], 1)
                    # Le client est ensuite abonné au direct, sans doublon.
                    station.serial_connected = False
                    station.publish("error", {"code": "serial_lost"})
                    live = json.loads(await socket.recv())
                    self.assertEqual((live["type"], live["data"]), ("error", {"code": "serial_lost"}))

                # Après la perte de la Passerelle, ni télémétrie ni analyse ne sont rejouées.
                async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                    events = [json.loads(await socket.recv()) for _ in range(3)]
                    self.assertEqual([event["type"] for event in events], ["status", "alert", "voice"])
                    station.publish("status", {"repère": True})  # rien d'autre avant le direct
                    self.assertEqual(json.loads(await socket.recv())["data"], {"repère": True})

                # Une télémétrie de plus de 6 s n'est plus présentée comme actuelle.
                station.serial_connected = True
                station.publish("telemetry", data)        # t=106
                async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                    events = [json.loads(await socket.recv()) for _ in range(4)]
                    self.assertEqual([event["type"] for event in events],
                                     ["status", "alert", "voice", "assessment"])

    async def test_serial_operator_message_deduplicated_and_broadcast(self):
        station = Station("serial", None)
        alert = encode_alert_frame(replace(FRAME, tinyml_state=AlertState.IDLE))
        payload = alert + relay("Victime localisée") + relay("Victime localisée") + alert
        events = asyncio.Queue()
        with serial.serial_for_url("loop://", timeout=0.2) as connection, \
                patch("main.serial.Serial", return_value=connection), \
                patch.object(station, "publish", side_effect=lambda kind, data: events.put_nowait((kind, data))):
            connection.write(payload)
            task = asyncio.create_task(read_serial(station, "COM5", 115200))
            try:
                async with asyncio.timeout(3):
                    received = [await events.get() for _ in range(4)]
                self.assertEqual([kind for kind, _ in received],
                                 ["status", "telemetry", "operator_message", "telemetry"])
                data = received[2][1]
                self.assertEqual({key: data[key] for key in ("direction", "node_id", "msg_seq", "text",
                                                             "rssi", "snr")},
                                 {"direction": "probe_to_qg", "node_id": 7, "msg_seq": 42,
                                  "text": "Victime localisée", "rssi": -97, "snr": -5.5})
                self.assertIsInstance(data["timestamp_ms"], int)
                with self.assertRaises(TimeoutError):
                    async with asyncio.timeout(0.3):
                        await events.get()
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)

    async def test_new_client_resumes_last_operator_messages(self):
        station = Station("serial", None)
        for seq in range(RESUME_OPERATOR_MESSAGES + 5):
            self.assertTrue(station.operator_message(TacticalMessage(7, seq, f"Message {seq}", -90, 6.25),
                                                     now=float(seq)))
        self.assertFalse(station.operator_message(TacticalMessage(7, 24, "Message 24"), now=24.5))
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                events = [json.loads(await socket.recv()) for _ in range(1 + RESUME_OPERATOR_MESSAGES)]
                self.assertEqual(events[0]["type"], "status")
                self.assertEqual({event["type"] for event in events[1:]}, {"operator_message"})
                self.assertEqual([event["data"]["msg_seq"] for event in events[1:]], list(range(5, 25)))
                self.assertEqual(events[-1]["data"]["text"], "Message 24")
                self.assertEqual((events[-1]["data"]["rssi"], events[-1]["data"]["snr"]), (-90, 6.25))
                # Abonné au direct ensuite, sans doublon.
                station.operator_message(TacticalMessage(7, 99, "Zone sécurisée"), now=40.0)
                live = json.loads(await socket.recv())
                self.assertEqual((live["type"], live["data"]["text"]), ("operator_message", "Zone sécurisée"))

    async def test_qg_message_written_to_gateway_and_broadcast(self):
        station = Station("serial", None)
        station.journal = MagicMock()
        with serial.serial_for_url("loop://", timeout=0.2) as connection, \
                patch("main.serial.Serial", return_value=connection), \
                patch.object(connection, "write", wraps=connection.write) as write:
            async with serve(station.handle, "127.0.0.1", 0) as server:
                port = server.sockets[0].getsockname()[1]
                url = f"ws://127.0.0.1:{port}"
                async with connect(url) as sender, connect(url) as watcher, asyncio.timeout(5):
                    for socket in (sender, watcher):
                        self.assertEqual(json.loads(await socket.recv())["type"], "status")
                    task = asyncio.create_task(read_serial(station, "COM5", 115200))
                    try:
                        for socket in (sender, watcher):
                            ready = json.loads(await socket.recv())
                            self.assertTrue(ready["data"]["serial_connected"])
                        await sender.send(json.dumps(
                            {"type": "send_operator_message", "text": "  Restez\ten position "}))
                        events = [json.loads(await socket.recv()) for socket in (sender, watcher)]
                        for event in events:
                            self.assertEqual(event["type"], "operator_message")
                            data = event["data"]
                            self.assertEqual({key: data[key] for key in
                                              ("direction", "node_id", "msg_seq", "text", "rssi", "snr")},
                                             {"direction": "qg_to_probe", "node_id": 0, "msg_seq": None,
                                              "text": "Restez en position", "rssi": None, "snr": None})
                            self.assertIsInstance(data["timestamp_ms"], int)
                        # Une seule ligne, sur l'USB de la Passerelle (COM5).
                        self.assertEqual([call.args[0] for call in write.call_args_list],
                                         [b"MSG:Restez en position\n"])
                        station.journal.write.assert_called_once_with("operator_message", events[0]["data"])
                        # Un nouveau client retrouve le message (reprise d'état).
                        async with connect(url) as late:
                            resumed = [json.loads(await late.recv()) for _ in range(2)]
                            self.assertEqual([event["type"] for event in resumed],
                                             ["status", "operator_message"])
                            self.assertEqual(resumed[1], events[0])
                    finally:
                        task.cancel()
                        await asyncio.gather(task, return_exceptions=True)
        self.assertIsNone(station.serial_connection)

    async def test_qg_message_rejections_reach_only_the_sender(self):
        station = Station("serial", None)
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            url = f"ws://127.0.0.1:{port}"
            async with connect(url) as sender, connect(url) as watcher, asyncio.timeout(5):
                for socket in (sender, watcher):
                    await socket.recv()

                async def rejected(command: dict) -> dict:
                    await sender.send(json.dumps(command))
                    event = json.loads(await sender.recv())
                    self.assertEqual(event["type"], "error")
                    return event["data"]

                # Texte invalide : refusé avant tout accès série.
                for text in ("", "a\nb", "x" * 49, None):
                    with self.subTest(text=text):
                        error = await rejected({"type": "send_operator_message", "text": text})
                        self.assertEqual(error["code"], "operator_message_invalid")
                # Passerelle absente.
                error = await rejected({"type": "send_operator_message", "text": "Reçu"})
                self.assertEqual(error, {"code": "operator_message_failed",
                                         "reason": "Passerelle non connectée"})
                # Écriture USB en échec (délai dépassé) : rien n'est diffusé.
                station.serial_connection = MagicMock()
                station.serial_connection.write.side_effect = serial.SerialTimeoutException("Write timeout")
                error = await rejected({"type": "send_operator_message", "text": "Reçu"})
                self.assertEqual(error["code"], "operator_message_failed")
                self.assertEqual(list(station.recent_operator_messages), [])
                with self.assertRaises(TimeoutError):
                    async with asyncio.timeout(0.3):
                        await watcher.recv()

        # Rejeu (aucune Passerelle) : jamais d'envoi.
        replay = Station("replay", "auto")
        self.assertEqual((await replay.send_operator_message("Reçu"))["code"], "operator_message_failed")

    async def test_qg_messages_closer_than_three_seconds_are_refused(self):
        station = Station("serial", None)
        station.serial_connection = MagicMock()
        write = station.serial_connection.write
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            url = f"ws://127.0.0.1:{port}"
            async with connect(url) as first, connect(url) as second, asyncio.timeout(5):
                for socket in (first, second):
                    await socket.recv()
                await first.send(json.dumps({"type": "send_operator_message", "text": "Restez en position"}))
                for socket in (first, second):
                    self.assertEqual(json.loads(await socket.recv())["type"], "operator_message")
                # Délai commun à tous les clients : refus au seul demandeur, rien sur l'USB.
                await second.send(json.dumps({"type": "send_operator_message", "text": "Évacuez la zone"}))
                error = json.loads(await second.recv())
                self.assertEqual((error["type"], error["data"]), ("error", {
                    "code": "operator_message_failed",
                    "reason": "Un message vient de partir, réessayez dans 3 s"}))
                write.assert_called_once_with(b"MSG:Restez en position\n")
                self.assertEqual(len(station.recent_operator_messages), 1)
                with self.assertRaises(TimeoutError):
                    async with asyncio.timeout(0.3):
                        await first.recv()

        with patch("main.time", wraps=time) as clock:
            async def send(now: float, text: str = "Reçu") -> str | None:
                clock.monotonic.return_value = now
                error = await station.send_operator_message(text)
                return None if error is None else error["reason"]

            start = station.last_operator_send = 1000.0
            self.assertEqual(await send(start + 1.5), "Un message vient de partir, réessayez dans 2 s")
            self.assertEqual(await send(start + 2.9), "Un message vient de partir, réessayez dans 1 s")
            self.assertIsNone(await send(start + 3))
            # Texte invalide, Passerelle absente ou écriture en échec : le délai n'est pas consommé.
            self.assertEqual(await send(start + 10, ""), "Message vide")
            station.serial_connection = None
            self.assertEqual(await send(start + 10), "Passerelle non connectée")
            station.serial_connection = MagicMock()
            station.serial_connection.write.side_effect = serial.SerialTimeoutException("Write timeout")
            self.assertEqual(await send(start + 10), "Écriture USB impossible")
            station.serial_connection.write.side_effect = None
            self.assertIsNone(await send(start + 10))

    async def test_resume_keeps_both_directions_in_order(self):
        station = Station("serial", None)
        station.serial_connection = MagicMock()
        self.assertTrue(station.operator_message(TacticalMessage(7, 1, "Victime localisée", -90, 6.0), 1.0))
        self.assertIsNone(await station.send_operator_message("Reçu, renforts en route"))
        self.assertTrue(station.operator_message(TacticalMessage(7, 2, "Besoin médical", -91, 5.0), 2.0))
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                events = [json.loads(await socket.recv()) for _ in range(4)]
        self.assertEqual([(event["data"]["direction"], event["data"]["text"]) for event in events[1:]],
                         [("probe_to_qg", "Victime localisée"), ("qg_to_probe", "Reçu, renforts en route"),
                          ("probe_to_qg", "Besoin médical")])
        # Plafond commun de 20 messages, deux sens confondus.
        with patch("main.OPERATOR_COOLDOWN_SECONDS", 0):
            for index in range(RESUME_OPERATOR_MESSAGES):
                await station.send_operator_message(f"Ordre {index}")
        self.assertEqual(len(station.recent_operator_messages), RESUME_OPERATOR_MESSAGES)
        self.assertEqual(json.loads(station.recent_operator_messages[0])["data"]["text"], "Ordre 0")

    async def test_first_client_without_history_receives_status_only(self):
        station = Station("serial", None)
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                self.assertEqual(json.loads(await socket.recv())["type"], "status")
                with self.assertRaises(TimeoutError):
                    async with asyncio.timeout(0.3):
                        await socket.recv()

    def test_serial_unknown_distance_is_null(self):
        for distance, expected in ((0xFFFF, None), (0, 0), (42, 42)):
            with self.subTest(distance=distance):
                frame = decode_alert_frame(encode_alert_frame(AlertFrameV2(dist_cm=distance)))
                self.assertEqual(serial_data(frame)["dist_cm"], expected)

    async def test_voice_exception_falls_back_to_text(self):
        station = Station("serial", None)
        messages = asyncio.Queue()
        jobs = ((1, "dynamic"), (2, "structural_knock"), (3, "unknown"))
        for job in jobs:
            station.voice_jobs.put_nowait(job)
        with patch.object(station.voice, "prepare", side_effect=RuntimeError("MP3 illisible")), \
                patch.object(station, "publish", side_effect=lambda kind, data: messages.put_nowait((kind, data))):
            task = asyncio.create_task(station.announce())
            try:
                async with asyncio.timeout(3):
                    for expected_id, label in jobs:
                        kind, data = await messages.get()
                        self.assertEqual(kind, "voice")
                        self.assertEqual(data["alert_id"], expected_id)
                        self.assertEqual(data["source"], "text")
                        self.assertEqual(data["text"], EXPECTED_ALERT_TEXT[label])
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)

    def test_full_voice_queue_still_publishes_text(self):
        station = Station("serial", None)
        station.clients.add(MagicMock())
        while not station.voice_jobs.full():
            station.voice_jobs.put_nowait((0, "dynamic"))
        with patch.object(station, "publish") as publish:
            station.sample(serial_data(FRAME), alert=1, voice=1)
        self.assertEqual([call.args[0] for call in publish.call_args_list], ["telemetry", "alert", "voice"])
        voice = publish.call_args.args[1]
        self.assertEqual((voice["alert_id"], voice["text"]), (1, EXPECTED_ALERT_TEXT["structural_knock"]))


class VoiceTests(unittest.TestCase):
    def setUp(self):
        self.audio_dir = STATION_DIR / "models"

    def test_local_clip_precedes_api(self):
        file = MagicMock()
        file.__enter__.return_value.read.return_value = b"MP3"
        with patch("voice_service.Path.open", return_value=file) as open_file, \
                patch("voice_service.requests.post") as post, \
                patch.dict(os.environ, ELEVENLABS_API_KEY="test"):
            voice = VoiceService(self.audio_dir)
            for label in (*EXPECTED_ALERT_TEXT, "unrecognized"):
                with self.subTest(label=label):
                    clip = label if label in EXPECTED_ALERT_TEXT else "unknown"
                    message = voice.prepare(label)
                    self.assertEqual(open_file.call_args.args[0], "rb")
                    self.assertEqual(message["text"], EXPECTED_ALERT_TEXT[clip])
                    self.assertEqual(message["source"], "local")
                    self.assertEqual(message["audio_base64"], "TVAz")
        post.assert_not_called()

    def test_api_failure_falls_back_to_text(self):
        with patch("voice_service.requests.post", side_effect=requests.ConnectionError) as post, \
                patch.dict(os.environ, ELEVENLABS_API_KEY="test"):
            message = VoiceService(self.audio_dir).prepare("dynamic")
        post.assert_called_once()
        self.assertEqual(message["source"], "text")
        self.assertIsNone(message["audio_base64"])

    def test_successful_api_audio_is_cached(self):
        with patch("voice_service.requests.post") as post, patch.dict(os.environ, ELEVENLABS_API_KEY="test"):
            response = post.return_value.__enter__.return_value
            response.headers = {"Content-Type": "audio/mpeg"}
            response.iter_content.return_value = [b"MP3"]
            voice = VoiceService(self.audio_dir)
            first = voice.prepare("dynamic")
            self.assertEqual(voice.prepare("dynamic"), first)
        post.assert_called_once()
        self.assertEqual(first["source"], "elevenlabs")
        self.assertEqual(first["audio_base64"], "TVAz")


# -----------------------------------------------------------------------------
# Balayage RF passif à la demande (FE 4F / FE 50 / FE 53)
# -----------------------------------------------------------------------------

from main import RESUME_RF_SCANS  # noqa: E402
from rf_scan import (  # noqa: E402
    RfScanDeduplicator, RfScanResult, decode_rf_scan, decode_rf_scan_cmd, decode_rf_scan_relay,
    encode_rf_scan, encode_rf_scan_cmd, encode_rf_scan_relay, scan_command,
)

# Copies exactes de test/native/test_rf_scan.cpp (kRfGolden, kCmdGolden, kRelayHeader).
RF_GOLDEN = bytes.fromhex("fe4f012a0f140702c60501c2030be9aa")
RF_CMD_GOLDEN = bytes.fromhex("fe50002a01c56d")
RF_RELAY_GOLDEN = bytes.fromhex("fe539fffe2") + RF_GOLDEN


def rf_result(seq: int = 42, *, node: int = 1, flags: int = 0x0F, ble: int = 7) -> RfScanResult:
    return RfScanResult(node, seq, flags, 20, ble, 2, -58, 5, 1, -62, 3, 11)


class RfScanFrameTests(unittest.TestCase):
    def test_golden_frames_match_firmware(self):
        self.assertEqual(encode_rf_scan(rf_result()), RF_GOLDEN)
        result = decode_rf_scan(RF_GOLDEN)
        self.assertEqual((result.ble_max_rssi, result.wifi_max_rssi), (-58, -62))
        self.assertEqual((result.mode, result.triggered_by), ("full", "qg"))
        self.assertEqual(encode_rf_scan_cmd(0, 42, "full"), RF_CMD_GOLDEN)
        self.assertEqual(decode_rf_scan_cmd(RF_CMD_GOLDEN), (0, 42, "full"))
        self.assertEqual(encode_rf_scan_relay(RF_GOLDEN, -97, -30), RF_RELAY_GOLDEN)
        relayed = decode_rf_scan_relay(RF_RELAY_GOLDEN)
        self.assertEqual((relayed.rssi_dbm, relayed.snr_db, relayed.scan_seq), (-97, -7.5, 42))

    def test_negative_rssi_and_none_sentinel(self):
        quiet = RfScanResult(1, 3, 0x06, 12, 0, 0, -127, 0, 0, -127, 0, 3)
        data = decode_rf_scan(encode_rf_scan(quiet)).to_data(1)
        self.assertEqual((data["ble_max_rssi"], data["wifi_max_rssi"]), (None, None))
        self.assertEqual((data["mode"], data["triggered_by"], data["ble_ok"], data["wifi_ok"],
                          data["partial"]), ("fast", "probe", True, True, False))
        loud = decode_rf_scan(encode_rf_scan(replace(quiet, ble_count=1, ble_max_rssi=-1)))
        self.assertEqual(loud.ble_max_rssi, -1)

    def test_corrupted_and_inconsistent_frames_are_rejected(self):
        for index in (2, 8, 15):
            corrupted = bytearray(RF_GOLDEN)
            corrupted[index] ^= 0x01
            with self.subTest(index=index), self.assertRaises(ValueError):
                decode_rf_scan(corrupted)
        for bad in (replace(rf_result(), flags=0x20), replace(rf_result(), ble_close_count=8),
                    replace(rf_result(), channels_scanned=15)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                encode_rf_scan(bad)
        with self.assertRaises(ValueError):
            decode_rf_scan(RF_GOLDEN[:15])
        bad_mode = bytearray(RF_CMD_GOLDEN)
        bad_mode[4] = 2
        with self.assertRaises(ValueError):
            decode_rf_scan_cmd(bad_mode)
        with self.assertRaises(ValueError):
            decode_rf_scan(RF_CMD_GOLDEN)

    def test_never_confused_with_other_contracts(self):
        with self.assertRaises(ValueError):
            decode_tactical_msg(RF_GOLDEN)
        with self.assertRaises(ValueError):
            decode_alert_frame(RF_GOLDEN + bytes(8))
        with self.assertRaises(ValueError):
            decode_rf_scan(encode_tactical_msg(1, 42, b"Zone sure"))  # FE 4D de 16 octets

    def test_gateway_stream_mixes_all_frame_kinds(self):
        alert = encode_alert_frame(FRAME)
        stream = GatewayStream()
        payload = alert + RF_RELAY_GOLDEN + relay("Victime localisée") + b"\xfe\x53\x00" + alert
        items = []
        for index in range(0, len(payload), 5):  # flux découpé arbitrairement
            items.extend(stream.feed(payload[index:index + 5]))
        self.assertEqual([type(item).__name__ for item in items],
                         ["AlertFrameV2", "RfScanResult", "TacticalMessage", "AlertFrameV2"])
        self.assertEqual(items[1].rssi_dbm, -97)
        corrupted = bytearray(RF_RELAY_GOLDEN)
        corrupted[-1] ^= 0xFF
        self.assertEqual(GatewayStream().feed(bytes(corrupted) + alert), [FRAME])

    def test_scan_command_and_deduplicator(self):
        self.assertEqual(scan_command("fast"), b"SCAN_RF:FAST\n")
        self.assertEqual(scan_command("full"), b"SCAN_RF:FULL\n")
        for mode in ("FAST", "", None, 1):
            with self.subTest(mode=mode), self.assertRaises(ValueError):
                scan_command(mode)
        dedup = RfScanDeduplicator(5.0)
        self.assertTrue(dedup.accept(rf_result(), 0.0))
        self.assertFalse(dedup.accept(rf_result(), 0.4))
        self.assertTrue(dedup.accept(rf_result(node=2), 0.5))
        self.assertTrue(dedup.accept(rf_result(), 5.0))


class RfScanStationTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.enterContext(patch("builtins.print"))

    async def test_serial_rf_scan_deduplicated_broadcast_and_journaled(self):
        station = Station("serial", None)
        station.journal = MagicMock()
        alert = encode_alert_frame(replace(FRAME, tinyml_state=AlertState.IDLE))
        payload = alert + RF_RELAY_GOLDEN + RF_RELAY_GOLDEN + alert
        events = asyncio.Queue()
        with serial.serial_for_url("loop://", timeout=0.2) as connection, \
                patch("main.serial.Serial", return_value=connection), \
                patch.object(station, "publish", side_effect=lambda kind, data: events.put_nowait((kind, data))):
            connection.write(payload)
            task = asyncio.create_task(read_serial(station, "COM5", 115200))
            try:
                async with asyncio.timeout(3):
                    received = [await events.get() for _ in range(4)]
                self.assertEqual([kind for kind, _ in received],
                                 ["status", "telemetry", "rf_scan_result", "telemetry"])
                data = received[2][1]
                expected = {
                    "node_id": 1, "scan_seq": 42, "mode": "full", "triggered_by": "qg",
                    "ble_ok": True, "wifi_ok": True, "partial": False, "duration_s": 20,
                    "channels_scanned": 11, "ble_count": 7, "ble_close_count": 2,
                    "ble_max_rssi": -58, "wifi_clients": 5, "wifi_close_clients": 1,
                    "wifi_max_rssi": -62, "wifi_aps": 3, "rssi": -97, "snr": -7.5,
                }
                self.assertEqual({key: data[key] for key in expected}, expected)
                self.assertIsInstance(data["timestamp_ms"], int)
                self.assertEqual([call.args for call in station.journal.write.call_args_list
                                  if call.args[0] != "frame"], [("rf_scan_result", data)])
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)

    async def test_new_client_resumes_last_ten_rf_scans(self):
        station = Station("serial", None)
        for seq in range(RESUME_RF_SCANS + 3):
            self.assertTrue(station.rf_scan_result(rf_result(seq), now=float(seq * 10)))
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                events = [json.loads(await socket.recv()) for _ in range(1 + RESUME_RF_SCANS)]
        self.assertEqual(events[0]["type"], "status")
        self.assertEqual({event["type"] for event in events[1:]}, {"rf_scan_result"})
        self.assertEqual([event["data"]["scan_seq"] for event in events[1:]], list(range(3, 13)))

    async def test_trigger_rf_scan_written_to_gateway_with_cooldown(self):
        station = Station("serial", None)
        station.serial_connection = MagicMock()
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            url = f"ws://127.0.0.1:{port}"
            async with connect(url) as sender, connect(url) as watcher, asyncio.timeout(5):
                for socket in (sender, watcher):
                    await socket.recv()
                await sender.send(json.dumps({"type": "trigger_rf_scan", "mode": "full"}))
                for socket in (sender, watcher):
                    event = json.loads(await socket.recv())
                    self.assertEqual(event["type"], "rf_scan_status")
                    self.assertEqual((event["data"]["state"], event["data"]["mode"]),
                                     ("requested", "full"))
                    self.assertIsInstance(event["data"]["timestamp_ms"], int)
                station.serial_connection.write.assert_called_once_with(b"SCAN_RF:FULL\n")
                # Anti-rafale 10 s : refus au seul demandeur, aucune écriture.
                await sender.send(json.dumps({"type": "trigger_rf_scan", "mode": "fast"}))
                error = json.loads(await sender.recv())
                self.assertEqual((error["type"], error["data"]["code"]), ("error", "rf_scan_cooldown"))
                self.assertEqual(station.serial_connection.write.call_count, 1)
                # Mode invalide.
                await sender.send(json.dumps({"type": "trigger_rf_scan", "mode": "deep"}))
                error = json.loads(await sender.recv())
                self.assertEqual(error["data"]["code"], "rf_scan_invalid")
                with self.assertRaises(TimeoutError):
                    async with asyncio.timeout(0.3):
                        await watcher.recv()
        # Délai écoulé : nouvelle demande acceptée.
        station.last_rf_trigger -= 10
        self.assertIsNone(await station.trigger_rf_scan("fast"))
        station.serial_connection.write.assert_called_with(b"SCAN_RF:FAST\n")
        # Passerelle absente ou écriture en échec : refus, délai non consommé.
        station.serial_connection = None
        self.assertEqual((await station.trigger_rf_scan("fast"))["code"], "rf_scan_failed")
        station.serial_connection = MagicMock()
        station.serial_connection.write.side_effect = serial.SerialTimeoutException("Write timeout")
        station.last_rf_trigger = float("-inf")
        self.assertEqual((await station.trigger_rf_scan("fast"))["code"], "rf_scan_failed")
        self.assertEqual(station.last_rf_trigger, float("-inf"))
        self.assertEqual((await Station("replay", "auto").trigger_rf_scan("fast"))["code"],
                         "rf_scan_failed")
