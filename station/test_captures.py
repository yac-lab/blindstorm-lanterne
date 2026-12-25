"""Vérifions les captures du rejeu et ce que la Station en diffuse."""

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import AsyncMock, patch

from captures import CLASSES, STATION_DIR
from main import Replay, Station


DEMO = STATION_DIR.parent / "app" / "assets" / "radar_replay.json"
ALERT_IDS = {"absent": [], "static": [1], "dynamic": [2]}  # une par présence, numéros continus


class ReplayTests(unittest.IsolatedAsyncioTestCase):
    async def test_replay_matches_the_demo_embedded_in_the_app(self):
        """Démo enregistrée avec le RandomForest d'origine : mêmes mesures, même confiance."""
        demo = json.loads(DEMO.read_text(encoding="utf-8"))
        replay = Replay()
        for label in CLASSES:
            with self.subTest(label=label), patch("main.asyncio.sleep", AsyncMock()):
                events = []
                station = Station("replay", label)
                station.publish = lambda kind, data: events.append((kind, data))
                await replay.play_capture(station, label, station.revision)
                telemetry = [json.loads(json.dumps(data)) for kind, data in events if kind == "telemetry"]
                self.assertEqual(len(telemetry), len(replay.captures[label]))
                self.assertEqual(telemetry[:len(demo[label])], [event["data"] for event in demo[label]])

                alerts = [data for kind, data in events if kind == "alert"]
                confirmed = [data for data in telemetry if data["state"] == "confirmed"]
                self.assertEqual([alert["alert_id"] for alert in alerts], ALERT_IDS[label])
                self.assertEqual([alert["capture_ms"] for alert in alerts],
                                 [data["capture_ms"] for data in confirmed[:1]])

    def test_incomplete_confidence_file_stops_the_replay(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "replay_confidence.json"
            path.write_text('{"absent": [97]}', encoding="utf-8")
            with patch("captures.CONFIDENCE_PATH", path), self.assertRaisesRegex(ValueError, "absent"):
                Replay()


if __name__ == "__main__":
    unittest.main()
