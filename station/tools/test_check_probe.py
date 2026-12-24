"""Tests du protocole cadencé de check_probe.py, sans Sonde, sans clavier ni son.

  station/.venv/Scripts/python.exe -m unittest station/tools/test_check_probe.py -v
"""

import contextlib
import csv
import io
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

STABLE = cp.FLAG_IMU_STABLE
CHOC = cp.FLAG_IMU_STABLE | cp.FLAG_PIEZO_SHOCK


def frame(seq: int = 1, piezo: int = 100, flags: int = STABLE, **kw) -> AlertFrameV2:
    return AlertFrameV2(seq=seq, piezo_shock=piezo, flags=flags, **kw)


def knock_confirmed(seq: int, piezo: int = 900) -> AlertFrameV2:
    return frame(seq, piezo, CHOC, type=AlertFrameType.ALERT, confidence_pct=90,
                 tinyml_class=AlertClass.STRUCTURAL_KNOCK, tinyml_state=AlertState.CONFIRMED)


class ProbeCheckTests(unittest.TestCase):
    def test_pause_frames_only_count_for_usb_flow(self) -> None:
        c = cp.ProbeCheck()
        c.feed(frame(1, piezo=3000, flags=cp.FLAG_PIEZO_SHOCK), 0.0)  # opérateur qui s'installe
        self.assertEqual((c.frames, c.clip_frames, c.shock_seen), (1, 0, False))
        c.phase = cp.PHASE_REST
        c.feed(frame(2, piezo=120, radar_state=1, dist_cm=58), 0.6)
        c.phase = cp.PHASE_TEST
        c.feed(frame(3, piezo=600, flags=CHOC), 1.2)
        self.assertEqual((c.frames, c.seq_gaps), (3, 0))
        self.assertEqual((c.rest_piezo, c.rest_radar_close, c.test_piezo_max), ([120], 1, 600))
        self.assertTrue(c.shock_seen)

    def test_rest_verdict_flags_noise_and_operator_presence(self) -> None:
        c = cp.ProbeCheck(phase=cp.PHASE_REST)
        for i in range(4):
            c.feed(frame(i, piezo=110), i * 0.6)
        self.assertEqual(cp.rest_verdict(c), (True, "valide"))
        c.reset_rest()
        for i in range(4):  # cas de la session v2 : bruit ~300, présence radar à 58 cm
            c.feed(frame(i, piezo=300, radar_state=1, dist_cm=58), i * 0.6)
        valid, text = cp.rest_verdict(c)
        self.assertFalse(valid)
        self.assertIn("bruit max 300", text)
        self.assertIn("4/4 trames", text)


class EvaluateStepTests(unittest.TestCase):
    TAP = cp.Step("tap", "Tapotement léger 1/5")
    DOUBLE = cp.Step("double", "Double frappe 1/3")

    def judge(self, step: cp.Step, frames: list[AlertFrameV2], baseline: int = 120) -> cp.StepResult:
        return cp.evaluate_step(step, 1, [(10.0 + 0.6 * i, f) for i, f in enumerate(frames)],
                                10.0, baseline)

    def test_tap_detected_missed_or_absent(self) -> None:
        ok = self.judge(self.TAP, [frame(1, 130), frame(2, 520, CHOC)])
        self.assertEqual((ok.outcome, ok.peak, ok.clipped), (cp.OK, 520, False))
        self.assertAlmostEqual(ok.delay_s, 0.6)
        missed = self.judge(self.TAP, [frame(1, 380)])  # perçu (>= 150) mais sous le seuil
        self.assertEqual(missed.outcome, cp.MISSED)
        self.assertIn("sous le seuil 450", missed.note)
        absent = self.judge(self.TAP, [frame(1, 140)])  # rien au-dessus du bruit : erreur humaine
        self.assertEqual(absent.outcome, cp.ABSENT)

    def test_clipped_knock_is_detected_with_advice(self) -> None:
        res = self.judge(cp.Step("knock", "Coup net 1/5"), [frame(1, 2506, CHOC)])
        self.assertEqual((res.outcome, res.clipped), (cp.OK, True))
        self.assertIn("plus doucement", res.note)

    def test_double_needs_confirmed_knock(self) -> None:
        self.assertEqual(self.judge(self.DOUBLE, [frame(1, 800, CHOC), knock_confirmed(2)]).outcome,
                         cp.OK)
        single = self.judge(self.DOUBLE, [frame(1, 2300, CHOC)])
        self.assertEqual(single.outcome, cp.MISSED)
        self.assertIn("coup écrêté exclu", single.note)

    def test_radar_and_imu_steps(self) -> None:
        radar = self.judge(cp.Step("radar", "Radar"), [frame(1, radar_state=1, dist_cm=80)])
        self.assertEqual((radar.outcome, radar.note), (cp.OK, "mouvement 80..80 cm"))
        lost = self.judge(cp.Step("radar", "Radar"), [frame(1, flags=STABLE | cp.FLAG_RADAR_LOST)])
        self.assertEqual((lost.outcome, lost.note), (cp.ABSENT, "radar sans signal"))
        lift = cp.Step("imu_lift", "IMU soulevée")
        self.assertEqual(self.judge(lift, [frame(1), frame(2, flags=0)]).outcome, cp.OK)
        self.assertEqual(self.judge(lift, [frame(1)]).outcome, cp.ABSENT)
        put = cp.Step("imu_rest", "IMU reposée")
        self.assertEqual(self.judge(put, [frame(1, flags=0), frame(2)]).outcome, cp.OK)
        self.assertEqual(self.judge(put, [frame(1), frame(2, flags=0)]).outcome, cp.ABSENT)


class CadencedRunTests(unittest.TestCase):
    CFG = cp.RunConfig(rest_s=10.0, countdown_s=3.0, act_s=4.0, grace_s=1.0, calm_s=5.0,
                       block_prep_s=10.0)

    def make(self, plan: list[cp.Step], wait_keys: bool = True) -> cp.CadencedRun:
        self.lines: list[str] = []
        self.beeps: list[str] = []
        self.flushes = 0
        self.check = cp.ProbeCheck()
        self.seq = 0

        def flush() -> None:
            self.flushes += 1

        return cp.CadencedRun(self.check, plan, self.CFG, wait_keys, self.lines.append,
                              self.beeps.append, flush)

    def feed(self, run: cp.CadencedRun, t: float, piezo: int = 110, flags: int = STABLE,
             **kw) -> tuple:
        self.seq += 1
        return run.on_frame(frame(self.seq, piezo, flags, **kw), t)

    def until(self, run: cp.CadencedRun, t: float, stage: str, key: str | None = None) -> float:
        """Avance l'horloge par pas de 0,25 s (une trame calme par pas) jusqu'à `stage`."""
        while run.stage != stage:
            self.feed(run, t)
            run.tick(t, key)
            t += 0.25
            self.assertLess(t, 10_000, f"bloqué en {run.stage}")
        return t

    def test_full_run_rest_then_gestures_with_retry_and_skip(self) -> None:
        plan = [cp.Step("tap", "Tapotement léger 1/1", "UN tapotement", "TAPOTEMENTS LÉGERS", "aide")]
        run = self.make(plan)
        t = self.until(run, 0.0, "attente")
        self.assertIn("Entrée = démarrer", self.lines[-1])
        t = self.until(run, t + 600.0, "decompte", key="enter")  # 10 min de lecture : rien ne bouge
        t = self.until(run, t, cp.PHASE_REST)
        self.assertEqual(self.beeps, ["long"])
        t = self.until(run, t, "decision")
        self.assertEqual(self.beeps, ["long", "stop"])
        self.assertIn("Repos valide", "\n".join(self.lines))
        self.assertEqual(self.flushes, 2)
        t = self.until(run, t + 300.0, "prep", key="enter")
        self.assertEqual(self.check.phase, cp.PHASE_TEST)
        self.assertIn("\n=== TAPOTEMENTS LÉGERS ===", self.lines)
        t = self.until(run, t, "action")  # 10 s de lecture du bloc avant le premier bip
        self.assertEqual(self.beeps[-1], "go")
        row = self.feed(run, t, 520, CHOC)  # geste dans la fenêtre
        self.assertEqual(row[1:6], (1, "tap", "Tapotement léger 1/1", 1, "action"))
        self.assertEqual(row[6], run.cue_t)
        t = self.until(run, t, "fini")
        self.assertTrue(run.done)
        self.assertEqual([(r.outcome, r.peak) for r in run.results], [(cp.OK, 520)])
        self.assertEqual(self.beeps[-2:], ["stop", "end"])

    def test_absent_gesture_is_replayed_then_skipped(self) -> None:
        plan = [cp.Step("knock", "Coup net 1/1", "UN coup", "COUPS NETS", "aide")]
        run = self.make(plan, wait_keys=False)
        t = self.until(run, 0.0, "fini")
        self.assertEqual([(r.attempt, r.outcome) for r in run.results],
                         [(1, cp.ABSENT), (2, cp.ABSENT), (3, cp.SKIPPED)])
        self.assertIn("Prochain : Coup net 1/1 (essai 2/3)", "\n".join(self.lines))
        self.assertEqual(self.flushes, 0)  # mode automatique : clavier jamais lu
        self.assertGreater(t, 0)

    def test_redo_rest_and_choc_before_start_warning(self) -> None:
        plan = [cp.Step("radar", "Radar", "main devant", "RADAR", "aide")]
        run = self.make(plan)
        t = self.until(run, 0.0, "attente")
        self.feed(run, t, 900, CHOC)  # geste fait avant Entrée : signalé, pas mesuré
        self.assertIn("rien n'est lancé", self.lines[-1])
        self.assertEqual(self.check.test_piezo_max, 0)
        t = self.until(run, t, "decompte", key="enter")
        t = self.until(run, t, cp.PHASE_REST)
        for _ in range(4):  # opérateur resté à 58 cm : repos douteux
            self.feed(run, t, 300, radar_state=1, dist_cm=58)
        t = self.until(run, t, "decision")
        self.assertIn("douteux", "\n".join(self.lines))
        t = self.until(run, t, "decompte", key="r")  # R : le repos est refait, mesures remises à zéro
        self.assertEqual(self.check.rest_piezo, [])
        t = self.until(run, t, "decision")
        self.assertTrue(cp.rest_verdict(self.check)[0])


class FakeSerial:
    """Sonde simulée : une trame calme et valide toutes les 10 ms."""

    def __init__(self, *_args, **_kwargs) -> None:
        self.seq = 0

    def __enter__(self) -> "FakeSerial":
        return self

    def __exit__(self, *_exc) -> bool:
        return False

    def read(self, _size: int) -> bytes:
        time.sleep(0.01)
        self.seq += 1
        return encode_alert_frame(frame(self.seq, piezo=100 + self.seq % 20))


class MainAndReplayTests(unittest.TestCase):
    def test_live_run_writes_steps_and_replay_gives_same_results(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            out_csv = Path(tmp) / "cadence.csv"
            live = io.StringIO()
            with mock.patch("serial.Serial", FakeSerial), \
                    mock.patch.object(cp, "stdin_interactive", return_value=False), \
                    contextlib.redirect_stdout(live):
                code = cp.main(["COM99", "--csv", str(out_csv), "--no-beep", "--rest", "0.2",
                                "--countdown", "0", "--act", "0.06", "--grace", "0.03",
                                "--calm", "0.03", "--block-prep", "0.03",
                                "--taps", "1", "--knocks", "1", "--doubles", "1"])
            self.assertEqual(code, 0)
            with out_csv.open(encoding="utf-8") as fh:
                rows = list(csv.DictReader(fh))
            replayed = io.StringIO()
            with contextlib.redirect_stdout(replayed):
                self.assertEqual(cp.main(["--replay", str(out_csv)]), 0)

        self.assertEqual(list(rows[0]), cp.CSV_HEADER)
        windows = {r["fenetre"] for r in rows}
        self.assertTrue({"repos", "prep", "action", "grace"} <= windows)
        self.assertTrue(all(r["t_bip"] for r in rows if r["fenetre"] in ("action", "grace")))

        def outcomes(text: str) -> list[str]:  # résultat, libellé et essai, sans pic ni délai
            return [" ".join(line.split("| pic")[0].split()) for line in text.splitlines()
                    if line.startswith("  ") and "| pic" in line]

        self.assertIn("NON RÉALISÉ Tapotement léger 1/1 essai 3", outcomes(live.getvalue()))
        self.assertIn("IMU reposée", live.getvalue())
        self.assertEqual(outcomes(replayed.getvalue())[-12:], outcomes(live.getvalue())[-12:])
        self.assertIn("protocole cadencé", replayed.getvalue())

    def test_replay_legacy_csv_counts_gestures_made_during_pause(self) -> None:
        header = cp.CSV_HEADER[:12]
        lines = [header,
                 ["0.6", "repos", "1", "1", "110", "1", "0", "65535", "0", "0", "0", "0"],
                 ["1.2", "pause", "2", "1", "900", "9", "1", "80", "2", "3", "2", "90"],
                 ["1.8", "test", "3", "1", "120", "0", "1", "80", "2", "0", "0", "0"]]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ancien.csv"
            with path.open("w", newline="", encoding="utf-8") as fh:
                csv.writer(fh).writerows(lines)
            out: list[str] = []
            self.assertEqual(cp.replay(path, out.append), 0)
        text = "\n".join(out)
        self.assertIn("ancien format", text)
        self.assertIn("choc=oui, frappe CONFIRMED=oui", text)
        self.assertIn("mouvement détecté après repos = oui", text)


if __name__ == "__main__":
    unittest.main()
