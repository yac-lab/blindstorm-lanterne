"""Vérifions l'analyse temporelle isolée des Trames d'alerte de la Station."""

import asyncio
import errno
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import MagicMock, patch

import serial
from websockets.asyncio.client import connect
from websockets.asyncio.server import serve

from alert_frame import DIST_UNKNOWN, AlertClass, AlertFrameV2, AlertState, encode_alert_frame
from analysis import SessionAnalyzer, describe, replay_journal, replay_simulated_csv
from main import Station, read_serial
from rf_scan import RfScanResult
from tactical_msg import TacticalMessage


def frame(seq: int, uptime_ms: int, *, flags: int = 0x01, dist: int = DIST_UNKNOWN,
          state: AlertState = AlertState.IDLE, node: int = 1, ble: int = 0) -> AlertFrameV2:
    return AlertFrameV2(seq=seq, uptime_ms=uptime_ms, dist_cm=dist, flags=flags,
                        tinyml_state=state, node_id=node, ble_count=ble,
                        tinyml_class=AlertClass.PRESENCE if state != AlertState.IDLE else AlertClass.NONE)


SIMULATED = Path(__file__).resolve().parents[1] / "data" / "simulated"


class FillingDisk(io.RawIOBase):
    """Disque qui se remplit : après `room` lignes, toute écriture échoue, y compris
    celle que retente la fermeture du fichier."""

    def __init__(self, room: int) -> None:
        super().__init__()
        self.room = room
        self.lines: list[bytes] = []

    def writable(self) -> bool:
        return True

    def write(self, line: bytes) -> int:
        if len(self.lines) == self.room:
            raise OSError(errno.ENOSPC, "No space left on device")
        self.lines.append(bytes(line))
        return len(line)


def station_recording_on(disk: FillingDisk) -> Station:
    station = Station("serial", None)
    file = io.TextIOWrapper(io.BufferedWriter(disk), encoding="utf-8", line_buffering=True)
    with tempfile.TemporaryDirectory() as directory, patch("analysis.Path.open", return_value=file):
        station.enable_analysis(Path(directory))
    return station


class AnalyzerTests(unittest.TestCase):
    def setUp(self):
        self.now = 100.0
        self.analyzer = SessionAnalyzer(clock=lambda: self.now)

    def only(self) -> dict:
        snapshots = self.analyzer.snapshot()
        self.assertEqual(len(snapshots), 1)
        return snapshots[0]

    def test_simulated_presence_knocks_and_rf(self):
        snap, = replay_simulated_csv(SIMULATED / "presence_immobile_frappes_rf.csv").snapshot()
        self.assertEqual(snap["dist_trend"], "stable")
        self.assertEqual(snap["knock_episodes"], 3)
        self.assertTrue(snap["knock_regular"])
        self.assertEqual(snap["knock_period_s"], 3.0)
        self.assertEqual((snap["ble_count"], snap["ble_peak"]), (2, 4))

    def test_simulated_imu_filter_and_piezo_rest_noise(self):
        snap, = replay_simulated_csv(SIMULATED / "mouvement_sonde_filtre_imu.csv").snapshot()
        self.assertGreater(snap["imu_moving_pct"], 0)
        self.assertEqual(snap["confirmed_pct"], 0)
        self.assertEqual(snap["knock_episodes"], 0)
        self.assertFalse(snap["knock_regular"])
        self.assertEqual((snap["ble_count"], snap["ble_peak"]), (0, 0))

    def test_silence_and_recovery_after_probe_restart(self):
        self.analyzer.observe(frame(65000, 500_000))
        self.now += 7
        self.assertIn("silence 7 s", describe(self.only()))

        # La reprise à 4 ressemble à un bouclage de seq. L’uptime confirme le redémarrage.
        self.analyzer.observe(frame(4, 50))
        snap = self.only()
        self.assertEqual((snap["frames"], snap["reboots"], snap["last_age_s"]), (2, 1, 0))
        self.assertEqual((snap["missing"], snap["loss_pct"]), (0, 0.0))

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

    def test_rf_peak_is_per_node_and_expires(self):
        for seq, ms, ble in ((0, 0, 7), (1, 29_000, 2), (1, 29_000, 9)):
            self.analyzer.observe(frame(seq, ms, ble=ble))
        self.assertEqual((self.only()["ble_count"], self.only()["ble_peak"]), (2, 7))
        self.analyzer.observe(frame(0, 0, node=2, ble=15))
        self.analyzer.observe(frame(2, 31_000, ble=0))
        self.assertEqual([(s["ble_count"], s["ble_peak"]) for s in self.analyzer.snapshot()],
                         [(0, 2), (15, 15)])

    def test_window_drops_old_samples(self):
        self.analyzer.observe(frame(0, 0, state=AlertState.CONFIRMED))
        self.analyzer.observe(frame(1, 40_000))
        self.assertEqual(self.only()["confirmed_pct"], 0)


class StationAnalysisTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.enterContext(patch("builtins.print"))  # lignes de console de la Station

    async def test_serial_frames_feed_journal_and_report_replays(self):
        frames = [frame(seq, seq * 500, flags=0x09 if seq % 4 == 0 else 0x01, dist=250,
                        state=AlertState.CONFIRMED, ble=seq % 5) for seq in range(14) if seq not in (6, 7)]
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
            for key in ("frames", "missing", "confirmed_pct", "knock_episodes", "dist_trend", "ble_count", "ble_peak"):
                self.assertEqual(replayed[key], live[key], key)
            self.assertEqual((live["frames"], live["missing"], live["reboots"]), (12, 2, 0))

    async def test_analysis_failure_never_breaks_live_path(self):
        station = Station("serial", None)
        with patch("builtins.print"):
            station.enable_analysis(None)
        station.journal = MagicMock()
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
        self.assertEqual([call.args[0] for call in station.journal.write.call_args_list], ["frame"] * 2)

    async def test_full_disk_stops_only_the_journal(self):
        """Le disque se remplit à la troisième Trame : direct et analyse continuent, le
        client présent puis le suivant apprennent l'arrêt du journal."""
        disk = FillingDisk(room=2)
        station = station_recording_on(disk)
        frames = [frame(seq, seq * 500) for seq in range(6)]
        async with serve(station.handle, "127.0.0.1", 0) as server:
            url = f"ws://127.0.0.1:{server.sockets[0].getsockname()[1]}"
            with serial.serial_for_url("loop://", timeout=0.2) as connection, \
                    patch("main.serial.Serial", return_value=connection):
                connection.write(b"".join(encode_alert_frame(f) for f in frames))
                async with connect(url) as client, asyncio.timeout(5):
                    self.assertNotIn("journal_error", json.loads(await client.recv())["data"])
                    task = asyncio.create_task(read_serial(station, "COM5", 115200))
                    try:
                        events = [json.loads(await client.recv()) for _ in range(8)]
                    finally:
                        task.cancel()
                        await asyncio.gather(task, return_exceptions=True)
                    async with connect(url) as late:
                        resumed = json.loads(await late.recv())
        self.assertEqual([event["type"] for event in events],
                         ["status", *["telemetry"] * 3, "status", *["telemetry"] * 3])
        self.assertEqual([event["data"]["seq"] for event in events if event["type"] == "telemetry"],
                         [0, 1, 2, 3, 4, 5])
        stopped = {"scenario": None, "serial_connected": True, "journal_error": "Disque plein"}
        self.assertEqual((events[4]["data"], resumed["data"]), (stopped, stopped))
        self.assertEqual(station.analyzer.snapshot()[0]["frames"], len(frames))
        self.assertEqual([json.loads(line)["data"]["seq"] for line in disk.lines], [0, 1])
        self.assertTrue(disk.closed)

    async def test_no_journal_line_can_interrupt_the_station(self):
        async def report(station: Station) -> None:
            station.serial_connected = True
            station.analyzer.observe(frame(0, 0))
            with patch("main.ASSESSMENT_PUBLISH_SECONDS", 0.01), patch("main.ANALYSIS_REPORT_SECONDS", 0.01):
                task = asyncio.create_task(station.report_analysis())
                try:
                    async with asyncio.timeout(3):
                        while station.journal is not None and not task.done():
                            await asyncio.sleep(0.005)
                    self.assertFalse(task.done())
                finally:
                    task.cancel()
                    await asyncio.gather(task, return_exceptions=True)

        async def observe(station: Station) -> None:
            station.observe(frame(0, 0), {})

        async def receive_message(station: Station) -> None:
            self.assertTrue(station.operator_message(TacticalMessage(7, 1, "Victime localisée"), 0.0))

        async def receive_rf_scan(station: Station) -> None:
            self.assertTrue(station.rf_scan_result(RfScanResult(1, 3, 0x06, 12, 0, 0, -127, 0, 0, -127, 0, 3), 0.0))

        for step in (observe, report, receive_message, receive_rf_scan):
            with self.subTest(step.__name__):
                station = station_recording_on(FillingDisk(room=0))
                await step(station)
                self.assertIsNone(station.journal)
                self.assertIsNotNone(station.analyzer)
                self.assertEqual(station.status()["journal_error"], "Disque plein")

    def test_journal_that_cannot_open_is_reported(self):
        station = Station("serial", None)
        with patch("main.SessionJournal", side_effect=PermissionError(errno.EACCES, "Accès refusé")):
            station.enable_analysis(Path("dossier-protege"))
        self.assertIsNotNone(station.analyzer)
        self.assertEqual(station.status()["journal_error"], "Écriture impossible")
        # `--no-journal` : un choix de l'opérateur, pas une panne.
        station = Station("serial", None)
        station.enable_analysis(None)
        self.assertNotIn("journal_error", station.status())


if __name__ == "__main__":
    unittest.main()


class AssessmentPublishTests(unittest.IsolatedAsyncioTestCase):
    async def test_assessment_is_published_often_and_reported_less_often(self):
        station = Station("serial", None)
        station.serial_connected = True
        with patch("builtins.print") as printed:
            station.enable_analysis(None)
        station.observe(frame(1, 500, dist=250, state=AlertState.CONFIRMED), {})
        published = []
        with patch.object(station, "publish", side_effect=lambda kind, data: published.append((kind, data))), \
                patch("main.ASSESSMENT_PUBLISH_SECONDS", 0.01), \
                patch("main.ANALYSIS_REPORT_SECONDS", 0.02), \
                patch("builtins.print") as printed:
            task = asyncio.create_task(station.report_analysis())
            try:
                async with asyncio.timeout(3):
                    while len(published) < 4:
                        await asyncio.sleep(0.005)
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)
        self.assertEqual({kind for kind, _ in published}, {"assessment"})
        snapshot = published[0][1]
        self.assertEqual(snapshot["node_id"], frame(1, 500).node_id)
        for key in ("confirmed_pct", "dist_trend", "dist_slope_cm_s", "knock_episodes",
                    "knock_regular", "knock_period_s", "loss_pct", "window_s"):
            self.assertIn(key, snapshot)
        # Console : une synthèse toutes les deux publications.
        self.assertLessEqual(printed.call_count, len(published) // 2 + 1)
        self.assertGreaterEqual(printed.call_count, 1)

    async def test_no_assessment_while_the_gateway_is_missing(self):
        station = Station("serial", None)
        station.enable_analysis(None)
        station.observe(frame(1, 500), {})
        published = []
        with patch.object(station, "publish", side_effect=lambda kind, data: published.append(kind)), \
                patch("main.ASSESSMENT_PUBLISH_SECONDS", 0.005), patch("builtins.print"):
            task = asyncio.create_task(station.report_analysis())
            try:
                await asyncio.sleep(0.1)
                self.assertEqual((published, station.resume_messages()), ([], []))
                station.serial_connected = True
                async with asyncio.timeout(3):
                    while not published:
                        await asyncio.sleep(0.005)
                self.assertEqual(json.loads(station.resume_messages()[0])["type"], "assessment")
            finally:
                task.cancel()
                await asyncio.gather(task, return_exceptions=True)

    async def test_websocket_client_receives_assessment_message(self):
        station = Station("serial", None)
        station.serial_connected = True
        with patch("builtins.print"):
            station.enable_analysis(None)
        station.observe(frame(1, 500, dist=250, state=AlertState.CONFIRMED), {})
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            async with connect(f"ws://127.0.0.1:{port}") as client:
                status = json.loads(await client.recv())
                self.assertEqual(status["type"], "status")
                with patch("main.ASSESSMENT_PUBLISH_SECONDS", 0.01), patch("builtins.print"):
                    task = asyncio.create_task(station.report_analysis())
                    try:
                        async with asyncio.timeout(3):
                            message = json.loads(await client.recv())
                    finally:
                        task.cancel()
                        await asyncio.gather(task, return_exceptions=True)
        self.assertEqual((message["version"], message["type"], message["mode"]), (1, "assessment", "serial"))
        self.assertEqual(message["data"]["frames"], 1)
        self.assertEqual(message["data"]["confirmed_pct"], 100)
