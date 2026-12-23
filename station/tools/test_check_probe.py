"""Tests du déroulé guidé de check_probe.py, sans Sonde ni clavier.

  station/.venv/Scripts/python.exe -m unittest station/tools/test_check_probe.py -v
"""

import contextlib
import csv
import io
import itertools
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

TOOLS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))

import check_probe as cp  # noqa: E402  (ajoute aussi station/ au chemin d'import)
from alert_frame import (  # noqa: E402
    AlertClass,
    AlertFrameType,
    AlertFrameV2,
    AlertState,
    encode_alert_frame,
)


def frame(seq: int, piezo: int = 100, flags: int = cp.FLAG_IMU_STABLE, **kw) -> AlertFrameV2:
    return AlertFrameV2(seq=seq, piezo_shock=piezo, flags=flags, **kw)


class ProbeCheckTests(unittest.TestCase):
    def test_pause_frames_only_count_for_usb_flow(self) -> None:
        c = cp.ProbeCheck()
        self.assertEqual(c.phase, cp.PHASE_PAUSE)
        c.feed(frame(1, piezo=3000, flags=cp.FLAG_PIEZO_SHOCK), 0.0)  # opérateur qui s'installe
        self.assertEqual((c.frames, c.clip_frames, c.shock_seen, c.test_piezo_max), (1, 0, False, 0))
        c.phase = cp.PHASE_REST
        c.feed(frame(2, piezo=120), 0.6)
        c.phase = cp.PHASE_PAUSE
        c.feed(frame(3, piezo=2500, flags=cp.FLAG_PIEZO_SHOCK), 1.2)  # lecture des consignes
        self.assertFalse(c.shock_seen)
        c.phase = cp.PHASE_TEST
        c.feed(frame(4, piezo=600, flags=cp.FLAG_IMU_STABLE | cp.FLAG_PIEZO_SHOCK), 1.8)
        self.assertEqual(c.frames, 4)
        self.assertEqual(c.seq_gaps, 0)
        self.assertEqual(c.rest_piezo, [120])
        self.assertEqual(c.imu_rest_total, 1)
        self.assertEqual(c.test_piezo_max, 600)
        self.assertEqual(c.clip_frames, 0)
        self.assertTrue(c.shock_seen)

    def test_missing_lists_unobserved_checks_until_all_seen(self) -> None:
        c = cp.ProbeCheck(phase=cp.PHASE_TEST)
        self.assertEqual(c.missing(), ["choc piézo", "frappe CONFIRMED", "radar", "IMU", "BLE"])
        c.feed(frame(1, radar_state=1, dist_cm=80, ble_count=2), 0.0)
        c.feed(frame(2, flags=cp.FLAG_IMU_STABLE | cp.FLAG_PIEZO_SHOCK, type=AlertFrameType.ALERT,
                     tinyml_class=AlertClass.STRUCTURAL_KNOCK, tinyml_state=AlertState.CONFIRMED,
                     confidence_pct=90), 0.6)
        self.assertEqual(c.missing(), ["IMU"])
        c.feed(frame(3, flags=0), 1.2)  # Sonde soulevée
        self.assertEqual(c.missing(), [])


class GuidedRunTests(unittest.TestCase):
    def make(self, wait_keys: bool = True, rest_s: float = 10.0, countdown_s: float = 5.0,
             test_s: float = 0.0) -> cp.GuidedRun:
        self.lines: list[str] = []
        self.flushes = 0
        self.check = cp.ProbeCheck()

        def flush() -> None:
            self.flushes += 1

        return cp.GuidedRun(self.check, rest_s, countdown_s, test_s, wait_keys,
                            self.lines.append, flush)

    def countdown_numbers(self) -> list[str]:
        return [line.strip() for line in self.lines if line.strip().endswith("...")]

    def test_waits_for_enter_without_time_limit_then_counts_down(self) -> None:
        run = self.make()
        run.tick(0.0)
        self.assertEqual(run.stage, "connexion")  # aucune trame : pas encore d'invitation
        self.check.feed(frame(1), 0.5)
        run.tick(0.5)
        self.assertTrue(run.waiting)
        self.assertEqual(self.flushes, 1)
        self.assertIn("Entrée", self.lines[-1])
        run.tick(600.0)  # 10 min de lecture : toujours en attente, rien n'est mesuré
        self.assertTrue(run.waiting)
        self.assertEqual(self.check.phase, cp.PHASE_PAUSE)
        run.tick(601.0, enter=True)
        self.assertEqual(run.stage, "decompte")
        for t in (601.25 + 0.25 * i for i in range(19)):  # jusqu'à 605.75
            run.tick(t)
            self.assertEqual(self.check.phase, cp.PHASE_PAUSE)
        self.assertEqual(self.countdown_numbers(), ["5...", "4...", "3...", "2...", "1..."])
        run.tick(606.0)
        self.assertEqual(self.check.phase, cp.PHASE_REST)
        self.assertTrue(run.reached_rest)
        self.assertEqual(run.prefix(606.0), "[repos, encore 10 s] ")

    def test_rest_summary_then_second_wait_then_test_with_reminders(self) -> None:
        run = self.make(countdown_s=0.0)
        self.check.feed(frame(1), 0.0)
        run.tick(0.0)
        run.tick(1.0, enter=True)  # décompte nul : REPOS immédiat
        self.assertEqual(self.check.phase, cp.PHASE_REST)
        self.check.feed(frame(2, piezo=150), 2.0)
        run.tick(10.9)
        self.assertEqual(self.check.phase, cp.PHASE_REST)
        run.tick(11.0)
        self.assertTrue(run.waiting)
        self.assertEqual(self.check.phase, cp.PHASE_PAUSE)
        self.assertEqual(self.flushes, 2)  # Entrée tapé pendant le repos : oublié
        text = "\n".join(self.lines)
        self.assertIn("--- Bilan du REPOS ---", text)
        self.assertIn("max=150", text)
        self.assertIn("-> OK", text)
        self.assertIn(cp.TEST_STEPS[0], text)
        run.tick(900.0)
        self.assertTrue(run.waiting)
        run.tick(901.0, enter=True)
        self.assertEqual(self.check.phase, cp.PHASE_TEST)
        run.tick(920.9)
        self.assertFalse(any("Reste à observer" in line for line in self.lines))
        run.tick(921.0)
        self.assertIn("Reste à observer : choc piézo, frappe CONFIRMED, radar, IMU, BLE",
                      self.lines[-1])
        run.tick(5000.0)
        self.assertFalse(run.done)  # --duration 0 : seul Ctrl+C arrête la phase 2

    def test_no_pause_chains_phases_and_stops_after_duration(self) -> None:
        run = self.make(wait_keys=False, rest_s=2.0, countdown_s=0.0, test_s=3.0)
        self.check.feed(frame(1), 0.0)
        run.tick(0.0)
        self.assertEqual(self.check.phase, cp.PHASE_REST)
        run.tick(2.0)
        self.assertEqual(self.check.phase, cp.PHASE_TEST)
        run.tick(4.9)
        self.assertFalse(run.done)
        run.tick(5.0)
        self.assertTrue(run.done)
        self.assertEqual(self.flushes, 0)  # clavier jamais lu
        self.assertFalse(any("Entrée" in line for line in self.lines))


class FakeSerial:
    """Sonde simulée : une trame valide toutes les 20 ms, puis Ctrl+C si demandé."""

    interrupt_after: int | None = None

    def __init__(self, *_args, **_kwargs) -> None:
        self.seq = 0

    def __enter__(self) -> "FakeSerial":
        return self

    def __exit__(self, *_exc) -> bool:
        return False

    def read(self, _size: int) -> bytes:
        if self.interrupt_after is not None and self.seq >= self.interrupt_after:
            raise KeyboardInterrupt
        time.sleep(0.02)
        self.seq += 1
        return encode_alert_frame(frame(self.seq))


class MainTests(unittest.TestCase):
    def run_main(self, argv: list[str], interactive: bool, enter: bool = True,
                 interrupt_after: int | None = None) -> tuple[int, str, list[str]]:
        with tempfile.TemporaryDirectory() as tmp:
            out_csv = Path(tmp) / "run.csv"
            out = io.StringIO()
            with mock.patch("serial.Serial", FakeSerial), \
                    mock.patch.object(FakeSerial, "interrupt_after", interrupt_after), \
                    mock.patch.object(cp, "stdin_interactive", return_value=interactive), \
                    mock.patch.object(cp, "enter_pressed", return_value=enter), \
                    mock.patch.object(cp, "flush_keys"), \
                    contextlib.redirect_stdout(out):
                code = cp.main(["COM99", "--csv", str(out_csv), *argv])
            with out_csv.open(encoding="utf-8") as fh:
                phases = [row["phase"] for row in csv.DictReader(fh)]
        return code, out.getvalue(), [p for p, _ in itertools.groupby(phases)]

    def test_interactive_run_pauses_before_each_phase(self) -> None:
        code, text, phases = self.run_main(
            ["--countdown", "0", "--rest", "0.3", "--duration", "0.3"], interactive=True)
        self.assertEqual(code, 0)
        self.assertEqual(phases, ["pause", "repos", "pause", "test"])
        self.assertEqual(text.count("Appuie sur Entrée"), 2)
        self.assertIn("--- Bilan du REPOS ---", text)
        self.assertIn("BILAN SONDE", text)

    def test_no_pause_run_chains_rest_and_test(self) -> None:
        code, text, phases = self.run_main(
            ["--no-pause", "--countdown", "0", "--rest", "0.3", "--duration", "0.3"],
            interactive=True)
        self.assertEqual(code, 0)
        self.assertEqual(phases, ["pause", "repos", "test"])
        self.assertNotIn("Appuie sur Entrée", text)

    def test_ctrl_c_before_rest_gives_no_report(self) -> None:
        code, text, phases = self.run_main([], interactive=True, enter=False, interrupt_after=5)
        self.assertEqual(code, 1)
        self.assertEqual(phases, ["pause"])
        self.assertIn("Test arrêté avant la phase REPOS", text)
        self.assertNotIn("BILAN SONDE", text)


if __name__ == "__main__":
    unittest.main()
