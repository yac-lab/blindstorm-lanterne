"""Vérifions la règle d'alerte sur les scénarios et les journaux réels partagés avec l'app."""

import gzip
import json
import time
import unittest
from unittest.mock import MagicMock, patch

import serial

from alert_episodes import AlertEpisodes
from alert_frame import FRAME_SIZE, AlertFrameV2, AlertState, encode_alert_frame
from captures import STATION_DIR
from main import SERIAL_CLASS, Station, read_serial, serial_data


SESSIONS = STATION_DIR.parent / "app" / "test" / "fixtures" / "sessions.csv.gz"
SHARED = json.loads((STATION_DIR.parent / "contract" / "alert_episodes.json").read_text(encoding="utf-8"))
CLASSES = {label: value for value, label in SERIAL_CLASS.items()}


def load_sessions() -> dict[str, list[tuple[int, str, str]]]:
    """Journaux réels : instant en ms, état et classe (format décrit dans `app/test/support/sessions.dart`)."""
    states = {"i": "idle", "s": "suspect", "c": "confirmed"}
    classes = {"a": "absent", "d": "dynamic", "s": "static", "k": "structural_knock", "u": "unknown"}
    sessions = {}
    with gzip.open(SESSIONS, "rt", encoding="ascii") as lines:
        for line in lines:
            if line.startswith("#"):
                frames = sessions[line[1:].strip()] = []
                now = 0
                continue
            gap, state, classification, *_ = line.split(",")
            now += int(gap)
            frames.append((now, states[state], classes[classification]))
    return sessions


class EndOfScenario(Exception):
    """Arrête `read_serial()` après la dernière Trame."""


class AlertEpisodesTests(unittest.IsolatedAsyncioTestCase):
    def test_shared_scenarios(self):
        for scenario in SHARED["scenarios"]:
            episodes = AlertEpisodes()
            for step in scenario["steps"]:
                if "link" in step:
                    continue
                with self.subTest(scenario["name"], t_ms=step["t_ms"]):
                    self.assertEqual(
                        episodes.update(step["node_id"], step["state"], step["classification"], step["t_ms"],
                                        audible=step.get("audible", True)),
                        (step.get("alert"), step.get("voice")))

    def test_real_sessions_give_the_shared_counts(self):
        counts = {}
        for name, frames in load_sessions().items():
            episodes = AlertEpisodes()
            results = [episodes.update(1, state, classification, now) for now, state, classification in frames]
            counts[name] = {"alerts": sum(alert is not None for alert, _ in results),
                            "voices": sum(voice is not None for _, voice in results)}
        self.assertEqual(counts, SHARED["sessions"])

    async def test_station_follows_shared_scenarios_across_usb_loss(self):
        """Des octets de la Passerelle aux alertes et annonces, coupures USB comprises."""
        for scenario in SHARED["scenarios"]:
            with self.subTest(scenario["name"]):
                expected, events = [], []
                station = Station("serial", None)
                steps = iter(scenario["steps"])

                def read(_size: int) -> bytes:
                    step = next(steps, None)
                    if step is None:
                        raise EndOfScenario
                    if "link" in step:
                        expected.append(("error", {"code": "serial_lost"}))
                        raise serial.SerialException("USB retiré")
                    station.clients = {MagicMock()} if step.get("audible", True) else set()
                    clock.monotonic_ns.return_value = step["t_ms"] * 1_000_000
                    frame = AlertFrameV2(
                        node_id=step["node_id"], tinyml_class=CLASSES[step["classification"]],
                        tinyml_state=AlertState[step["state"].upper()])
                    data = serial_data(frame)
                    expected.append(("telemetry", data))
                    if "alert" in step:
                        expected.append(("alert", {**data, "alert_id": step["alert"]}))
                    if "voice" in step:
                        expected.append(("voice", (step["voice"], step["classification"])))
                    return encode_alert_frame(frame)

                connection = MagicMock()
                connection.__enter__.return_value.in_waiting = FRAME_SIZE
                connection.__enter__.return_value.read.side_effect = read
                with patch("main.serial.Serial", return_value=connection), \
                        patch("main.SERIAL_RETRY_SECONDS", 0), \
                        patch("builtins.print"), \
                        patch("main.time", wraps=time) as clock, \
                        patch.object(station.voice_jobs, "put_nowait",
                                     side_effect=lambda job: events.append(("voice", job))), \
                        patch.object(station, "publish",
                                     side_effect=lambda kind, data: events.append((kind, data))), \
                        self.assertRaises(EndOfScenario):
                    await read_serial(station, "COM5", 115200)
                self.assertEqual([event for event in events if event[0] != "status"], expected)


if __name__ == "__main__":
    unittest.main()
