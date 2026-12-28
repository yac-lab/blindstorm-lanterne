"""Comparons la Station au contrat commun du firmware, de la Station et de l'app :
`contract/protocol.json`."""

from collections.abc import Iterator
import errno
import filecmp
import json
from pathlib import Path
import re
import tempfile
import time
import unittest
from unittest.mock import AsyncMock, MagicMock, patch

import serial

import alert_episodes
import alert_frame
from alert_frame import (
    DIST_UNKNOWN, AlertClass, AlertFrameType, AlertFrameV2, AlertState, decode_alert_frame,
    encode_alert_frame,
)
from analysis import SessionAnalyzer
from captures import STATION_DIR
import main
from main import SERIAL_CLASS, Replay, Station, read_serial, serial_data
import rf_scan
import tactical_msg
from voice_service import ALERT_TEXT, VoiceService


PROTOCOL = json.loads((STATION_DIR.parent / "contract" / "protocol.json").read_text(encoding="utf-8"))
NOW_MS = 1764950000000  # `timestamp_ms` de tous les messages du contrat


class EndOfScenario(Exception):
    """Arrête une boucle sans fin de la Station."""


class ContractTestCase(unittest.IsolatedAsyncioTestCase):
    maxDiff = None

    def assertSameJson(self, actual: dict, expected: dict) -> None:
        """Mêmes clés, valeurs et types : l'app lit `5` et `5.0` différemment."""
        def text(value: dict) -> str:
            return json.dumps(value, ensure_ascii=False, indent=1, sort_keys=True)
        self.assertEqual(text(actual), text(expected))


class ConstantsTests(ContractTestCase):
    def test_codes(self):
        codes = PROTOCOL["codes"]
        self.assertEqual({kind.name.lower(): kind for kind in AlertFrameType}, codes["frame_type"])
        self.assertEqual({label: value for value, label in SERIAL_CLASS.items()}, codes["classification"])
        self.assertEqual(set(SERIAL_CLASS), set(AlertClass))
        self.assertEqual({state.name.lower(): state for state in AlertState}, codes["state"])
        self.assertEqual(list(main.SCENARIOS), codes["scenario"])
        for module, flags in ((alert_frame, codes["flags"]), (rf_scan, codes["rf_scan_flags"])):
            self.assertEqual({name: getattr(module, f"FLAG_{name.upper()}") for name in flags}, flags)
            self.assertEqual(module.FLAG_MASK, sum(flags.values()))

    def test_limits(self):
        for name, value in {
            "alert_frame_bytes": alert_frame.FRAME_SIZE,
            "message_text_bytes": tactical_msg.TEXT_MAX,
            "rf_rssi_none": rf_scan.RSSI_NONE,
            "rf_wifi_channel_max": rf_scan.MAX_CHANNEL,
            "silence_ms": alert_episodes.EPISODE_SILENCE_MS,
            "voice_interval_ms": alert_episodes.VOICE_INTERVAL_MS,
            "message_dedup_ms": main.OPERATOR_DEDUP_SECONDS * 1000,
            "message_cooldown_ms": main.OPERATOR_COOLDOWN_SECONDS * 1000,
            "rf_scan_result_dedup_ms": main.RF_SCAN_DEDUP_SECONDS * 1000,
            "alerts_kept": main.RESUME_ALERTS,
            "messages_kept": main.RESUME_OPERATOR_MESSAGES,
            "rf_scans_kept": main.RESUME_RF_SCANS,
        }.items():
            with self.subTest(name):
                self.assertEqual(value, PROTOCOL["limits"][name])
        self.assertEqual(main.RESUME_TELEMETRY_MAX_AGE_S * 1000, PROTOCOL["limits"]["silence_ms"])

    def test_distance_trends(self):
        trends = []
        for speed in (0, -20, 20, None):  # cm/s ; None : distance inconnue
            analyzer = SessionAnalyzer()
            for seq in range(5):
                distance = DIST_UNKNOWN if speed is None else 300 + speed * seq
                analyzer.observe(AlertFrameV2(seq=seq, uptime_ms=1000 * seq, dist_cm=distance))
            trends.append(analyzer.snapshot()[0]["dist_trend"])
        self.assertEqual(trends, PROTOCOL["codes"]["dist_trend"])

    def test_voices_match_the_app(self):
        assets = STATION_DIR.parent / "app" / "assets"
        replay = json.loads((assets / "radar_replay.json").read_text(encoding="utf-8"))
        self.assertEqual(ALERT_TEXT, replay["alert_text"])
        self.assertEqual({"absent", *ALERT_TEXT}, set(PROTOCOL["codes"]["classification"]))
        for label in ALERT_TEXT:
            with self.subTest(label):
                self.assertTrue(filecmp.cmp(STATION_DIR / "audio" / f"{label}.mp3",
                                            assets / "audio" / f"{label}.mp3", shallow=False))


class AlertFrameContractTests(ContractTestCase):
    def test_valid_frames(self):
        for name, case in PROTOCOL["alert_frames"].items():
            with self.subTest(name):
                frame = decode_alert_frame(bytes.fromhex(case["hex"]))
                self.assertSameJson(serial_data(frame), case["data"])
                self.assertEqual(encode_alert_frame(frame).hex(), case["hex"])

    def test_tolerated_frames(self):
        for name, case in PROTOCOL["tolerated_alert_frames"].items():
            with self.subTest(name):
                self.assertSameJson(serial_data(decode_alert_frame(bytes.fromhex(case["hex"]))),
                                    PROTOCOL["alert_frames"][case["reads_as"]]["data"])

    def test_rejected_frames(self):
        reasons = {"BadLength": "24 octets", "BadCrc": "CRC", "BadVersion": "Version",
                   "BadType": "Champ type", "BadField": "Champ (?!type)"}
        for name, case in PROTOCOL["rejected_alert_frames"].items():
            with self.subTest(name), self.assertRaisesRegex(ValueError, reasons[case["status"]]):
                decode_alert_frame(bytes.fromhex(case["hex"]))


def rescue_session() -> Iterator[AlertFrameV2]:
    """La Sonde 7 redémarre ; deux trames se perdent, la dernière arrive deux fois. Une
    cible approche de 12 cm/s et des frappes reviennent toutes les 3 s."""
    yield AlertFrameV2(node_id=7, seq=500, uptime_ms=900_000)
    for seq in range(40):
        if seq in (10, 25):
            continue
        frame = AlertFrameV2(
            node_id=7, seq=seq, uptime_ms=1000 + 500 * seq, dist_cm=500 - 6 * seq,
            tinyml_class=AlertClass.PRESENCE,
            tinyml_state=AlertState.CONFIRMED if seq >= 8 else AlertState.SUSPECT,
            flags=(0 if seq < 4 else alert_frame.FLAG_IMU_STABLE)
            | (alert_frame.FLAG_PIEZO_SHOCK if seq % 6 == 0 else 0),
            ble_count=4 if seq == 20 else 2)
        yield frame
    yield frame


class StationMessagesTests(ContractTestCase):
    """La Station produit ici elle-même chaque message, avant sa comparaison au contrat."""

    def setUp(self):
        self.sent: list[dict] = []
        self.enterContext(patch("builtins.print"))
        self.enterContext(patch("main.broadcast", side_effect=lambda _clients, raw: self.receive(raw)))
        clock = self.enterContext(patch("main.time", wraps=time))
        clock.time_ns.return_value = NOW_MS * 1_000_000
        clock.monotonic.return_value = 100.0

    def receive(self, raw: str) -> None:
        self.sent.append(json.loads(raw))

    async def from_app(self, station: Station, command: dict) -> dict:
        """Dernier message reçu par une page qui se connecte et envoie cette commande."""
        page = MagicMock()
        page.send = AsyncMock(side_effect=self.receive)
        page.__aiter__.return_value = [json.dumps(command)]
        await station.handle(page)
        return self.sent[-1]

    async def from_gateway(self, wire: str) -> list[dict]:
        """Messages publiés quand la Passerelle envoie ces octets, puis se débranche."""
        self.sent = []
        gateway = MagicMock()
        gateway.__enter__.return_value.in_waiting = len(wire) // 2
        gateway.__enter__.return_value.read.side_effect = [
            bytes.fromhex(wire), serial.SerialException("USB retiré")]
        with patch("main.serial.Serial", side_effect=[gateway, EndOfScenario]), \
                patch("main.SERIAL_RETRY_SECONDS", 0), self.assertRaises(EndOfScenario):
            await read_serial(Station("serial", None), "COM5", 115200)
        return self.sent

    async def test_station_messages(self):
        frames, commands = PROTOCOL["alert_frames"], PROTOCOL["app_commands"]
        produced = {}

        produced["status_serial"], _, produced["alert"], produced["error_serial_lost"] = \
            await self.from_gateway(frames["knock"]["hex"])

        replay = Station("replay", "auto")
        produced["status_replay"] = await self.from_app(replay, commands["set_scenario"]["json"])
        values = (240, *range(1600, 0, -100))
        capture = {"static": [(15884204, values, 89), (15884309, values, 90)]}
        with patch("main.load_captures", return_value=capture), patch("main.asyncio.sleep", AsyncMock()):
            self.sent = []
            await Replay().play_capture(replay, "static", replay.revision)
        produced["telemetry_replay"] = self.sent[0]

        station = Station("serial", None)
        for name, command in {
            "invalid_command": commands["set_scenario"]["json"],
            "operator_message_invalid": {"type": "send_operator_message", "text": ""},
            "operator_message_failed": commands["operator_message"]["json"],
        }.items():
            produced[f"error_{name}"] = await self.from_app(station, command)
        station.serial_connection = MagicMock()
        produced["operator_message_sent"] = await self.from_app(station, commands["operator_message"]["json"])
        station.stop_journal(OSError(errno.ENOSPC, "Disque plein"))
        produced["status_journal_stopped"] = self.sent[-1]

        now = 100.0
        station.serial_connected = True
        for name, session in (
            ("assessment_first_frame", [decode_alert_frame(bytes.fromhex(frames["idle_heartbeat"]["hex"]))]),
            ("assessment", rescue_session()),
        ):
            station.analyzer = SessionAnalyzer(clock=lambda: now)
            for frame in session:
                station.analyzer.observe(frame)
            now += 0.4 if name == "assessment" else 0
            produced[name] = json.loads(station.resume_messages()[-1])

        station.voice_jobs = MagicMock(
            get=AsyncMock(side_effect=[(1, "structural_knock"), (2, "static"), EndOfScenario]))
        with tempfile.TemporaryDirectory() as clips, self.assertRaises(EndOfScenario):
            (Path(clips) / "static.mp3").write_bytes(b"MP3 d'essai")  # aucun clip pour la frappe
            station.voice = VoiceService(Path(clips))
            await station.announce()
        produced["voice_text"], produced["voice_clip"] = self.sent[-2:]

        self.assertEqual(set(produced), set(PROTOCOL["station_messages"]))
        for name, message in PROTOCOL["station_messages"].items():
            with self.subTest(name):
                self.assertSameJson(produced[name], message)

    async def test_gateway_bytes_become_messages(self):
        cases = {name: ("telemetry", case["hex"], case["data"])
                 for name, case in PROTOCOL["alert_frames"].items()}
        cases |= {name: (case["type"], case["usb"], case["data"])
                  for name, case in PROTOCOL["uplink"].items()}
        for name, (kind, wire, data) in cases.items():
            with self.subTest(name):
                self.assertSameJson((await self.from_gateway(wire))[1], {
                    "version": 1, "type": kind, "mode": "serial", "timestamp_ms": NOW_MS, "data": data})

    async def test_app_commands_become_usb_lines(self):
        for name, command in PROTOCOL["app_commands"].items():
            if "usb_line" not in command:
                continue
            with self.subTest(name):
                station = Station("serial", None)
                station.serial_connection = MagicMock()
                await self.from_app(station, command["json"])
                station.serial_connection.write.assert_called_once_with(command["usb_line"].encode("utf-8"))

    async def test_retired_commands_are_refused(self):
        """Une page restée ouverte peut encore les envoyer : rien ne part vers la Sonde."""
        for name, command in PROTOCOL["retired_commands"].items():
            with self.subTest(name):
                station = Station("serial", None)
                station.serial_connection = MagicMock()
                self.assertSameJson(await self.from_app(station, command["json"]),
                                    PROTOCOL["station_messages"]["error_invalid_command"])
                station.serial_connection.write.assert_not_called()

    def test_no_message_outside_the_contract(self):
        """Un type ou un code d'erreur ajouté à la Station doit d'abord entrer au contrat."""
        source = Path(main.__file__).read_text(encoding="utf-8")
        messages = [*PROTOCOL["station_messages"].values(), *PROTOCOL["uplink"].values()]
        self.assertEqual(set(re.findall(r'\.(?:publish|message)\(\s*"(\w+)"', source)),
                         {message["type"] for message in messages})
        self.assertEqual(set(re.findall(r'"code": "(\w+)"', source)),
                         {message["data"]["code"] for message in messages if message["type"] == "error"})


if __name__ == "__main__":
    unittest.main()
