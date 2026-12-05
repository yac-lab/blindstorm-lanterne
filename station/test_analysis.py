"""Vérifions l'analyse temporelle isolée des Trames d'alerte de la Station."""

import asyncio
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import serial

from alert_frame import DIST_UNKNOWN, AlertClass, AlertFrameV2, AlertState, encode_alert_frame
from analysis import SessionAnalyzer, describe, replay_journal
from main import Station, read_serial


def frame(seq: int, uptime_ms: int, *, flags: int = 0x01, dist: int = DIST_UNKNOWN,
          state: AlertState = AlertState.IDLE, node: int = 1) -> AlertFrameV2:
    return AlertFrameV2(seq=seq, uptime_ms=uptime_ms, dist_cm=dist, flags=flags,
                        tinyml_state=state, node_id=node,
                        tinyml_class=AlertClass.PRESENCE if state != AlertState.IDLE else AlertClass.NONE)


class AnalyzerTests(unittest.TestCase):
    def setUp(self):
        self.now = 100.0
        self.analyzer = SessionAnalyzer(clock=lambda: self.now)

    def only(self) -> dict:
        snapshots = self.analyzer.snapshot()
        self.assertEqual(len(snapshots), 1)
        return snapshots[0]

    def test_sequence_gaps_wrap_duplicates_and_reboot(self):
        for seq, uptime in ((65534, 1000), (65535, 3000), (1, 7000), (1, 7000), (2, 9000)):
            self.analyzer.observe(frame(seq, uptime))
        snap = self.only()
        self.assertEqual((snap["frames"], snap["missing"], snap["duplicates"]), (4, 1, 1))
        self.assertEqual(snap["loss_pct"], 20.0)
        self.analyzer.observe(frame(0, 500))  # uptime qui recule : Sonde redémarrée
        snap = self.only()
        self.assertEqual((snap["reboots"], snap["missing"]), (1, 1))

    def test_large_gap_restarts_without_inflating_losses(self):
        self.analyzer.observe(frame(10, 1000))
        self.analyzer.observe(frame(30000, 3000))
        self.assertEqual(self.only()["missing"], 0)

    def test_regular_knocks_are_detected(self):
        seq = 0
        for t in range(0, 12_000, 500):  # trames d'alerte toutes les 500 ms
            knock = t % 2000 in (0, 500)   # chaque frappe marque deux trames consécutives
            self.analyzer.observe(frame(seq, t, flags=0x09 if knock else 0x01))
            seq += 1
        snap = self.only()
        self.assertEqual(snap["knock_episodes"], 6)
        self.assertTrue(snap["knock_regular"])
        self.assertEqual(snap["knock_period_s"], 2.0)
        self.assertIn("frappes régulières ~2,0 s", describe(snap))

    def test_irregular_knocks_are_not_regular(self):
        for seq, t in enumerate((0, 1000, 5500, 6500, 14000)):
            self.analyzer.observe(frame(seq, t, flags=0x09))
        snap = self.only()
        self.assertEqual(snap["knock_episodes"], 5)
        self.assertFalse(snap["knock_regular"])

    def test_distance_trend_and_ratios(self):
        for seq in range(10):
            state = AlertState.CONFIRMED if seq >= 5 else AlertState.SUSPECT
            flags = 0x00 if seq < 2 else 0x01
            self.analyzer.observe(frame(seq, seq * 1000, dist=300 - 20 * seq, state=state, flags=flags))
        snap = self.only()
        self.assertEqual(snap["dist_trend"], "rapprochement")
        self.assertEqual(snap["dist_slope_cm_s"], -20.0)
        self.assertEqual((snap["confirmed_pct"], snap["imu_moving_pct"]), (50, 20))

    def test_unknown_distance_gives_unknown_trend_and_silence(self):
        for seq in range(6):
            self.analyzer.observe(frame(seq, seq * 2000))
        self.now += 9
        snap = self.only()
        self.assertEqual(snap["dist_trend"], "inconnue")
        self.assertIn("silence 9 s", describe(snap))

    def test_window_drops_old_samples(self):
        self.analyzer.observe(frame(0, 0, state=AlertState.CONFIRMED))
        self.analyzer.observe(frame(1, 40_000))
        self.assertEqual(self.only()["confirmed_pct"], 0)


class StationAnalysisTests(unittest.IsolatedAsyncioTestCase):
    async def test_serial_frames_feed_journal_and_report_replays(self):
        frames = [frame(seq, seq * 500, flags=0x09 if seq % 4 == 0 else 0x01, dist=250,
                        state=AlertState.CONFIRMED) for seq in range(14) if seq not in (6, 7)]
        with tempfile.TemporaryDirectory() as directory:
            station = Station("serial", None)
            with patch("builtins.print"):
                station.enable_analysis(Path(directory))
            journal_path = station.journal.path
            with serial.serial_for_url("loop://", timeout=0.2) as connection, \
                    patch("main.serial.Serial", return_value=connection):
                connection.write(b"".join(encode_alert_frame(f) for f in frames))
                task = asyncio.create_task(read_serial(station, "COM5", 115200))
                try:
                    async with asyncio.timeout(3):
                        while station.analyzer.snapshot() == [] or \
                                station.analyzer.snapshot()[0]["frames"] < len(frames):
                            await asyncio.sleep(0.05)
                finally:
                    task.cancel()
                    await asyncio.gather(task, return_exceptions=True)
            live = station.analyzer.snapshot()[0]
            station.close_journal()
            lines = [json.loads(raw) for raw in journal_path.read_text(encoding="utf-8").splitlines()]
            self.assertEqual({line["kind"] for line in lines}, {"frame"})
            self.assertEqual(len(lines), len(frames))
            replayed = replay_journal(journal_path).snapshot()[0]
            for key in ("frames", "missing", "confirmed_pct", "knock_episodes", "dist_trend"):
                self.assertEqual(replayed[key], live[key], key)
            self.assertEqual((live["frames"], live["missing"], live["reboots"]), (12, 2, 0))

    async def test_analysis_failure_never_breaks_live_path(self):
        station = Station("serial", None)
        with patch("builtins.print"):
            station.enable_analysis(None)
        published = []
        with patch.object(station.analyzer, "observe", side_effect=RuntimeError("panne")), \
                patch.object(station, "publish", side_effect=lambda kind, data: published.append(kind)), \
                patch("builtins.print"), \
                serial.serial_for_url("loop://", timeout=0.2) as connection, \
                patch("main.serial.Serial", return_value=connection):
            connection.write(encode_alert_frame(frame(0, 0)) + encode_alert_frame(frame(1, 2000)))
            task = asyncio.create_task(read_serial(station, "COM5", 115200))
            try:
                async with asyncio.timeout(3):
                    while published.count("telemetry") < 2:
                        await asyncio.sleep(0.05)
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)
        self.assertIsNone(station.analyzer)
        self.assertEqual(published.count("telemetry"), 2)


if __name__ == "__main__":
    unittest.main()
