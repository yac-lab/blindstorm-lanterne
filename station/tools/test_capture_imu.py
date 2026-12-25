"""Tests de capture_imu.py, sans Sonde ni son.

  station/.venv/Scripts/python.exe -m unittest station/tools/test_capture_imu.py -v
"""

import contextlib
import io
import os
import random
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import serial

TOOLS_DIR = Path(__file__).resolve().parent
REPO_DIR = TOOLS_DIR.parents[1]
sys.path.insert(0, str(TOOLS_DIR))

import capture_imu as ci  # noqa: E402  (ajoute aussi station/ au chemin d'import)
from alert_frame import AlertFrameV2, encode_alert_frame  # noqa: E402


class FakeProbe:
    """Port série relié à une Sonde simulée : une ligne (10 ms) par lecture.

    `fault` est levée à la lecture `fault_at`, puis à chaque appel (Sonde débranchée) sauf
    pour Ctrl+C, qui ne survient qu'une fois. `skip` : échantillons perdus sur l'USB.
    """

    def __init__(self, firmware: str = "probe_diag", fault: BaseException | None = None,
                 fault_at: int = 0, first_n: int = 0, skip: tuple[int, ...] = ()) -> None:
        self.firmware, self.fault, self.fault_at, self.skip = firmware, fault, fault_at, skip
        self.first_n = first_n
        self.commands: list[bytes] = []
        self.pending: list[bytes] = []
        self.streaming = self.closed = False
        self.reads = self.sample = 0
        self.in_waiting = 0

    def __enter__(self) -> "FakeProbe":
        return self

    def __exit__(self, *_exc) -> None:
        self.closed = True

    def reset_input_buffer(self) -> None:
        pass

    def flush(self) -> None:
        pass

    def unplugged(self) -> bool:
        return self.fault is not None and self.reads >= self.fault_at

    def write(self, data: bytes) -> None:
        if self.unplugged() and not isinstance(self.fault, KeyboardInterrupt):
            raise self.fault
        self.commands.append(data)
        if self.firmware in ("probe_diag", "imu_muet"):
            self.streaming = data == ci.START
            if self.streaming:
                # Une fin de ligne [DIAG] restée dans le tampon précède l'en-tête.
                self.pending = [b"NG=Idle\r\n#IMU100 n,t_ms,ax,ay", b",az,gx,gy,gz,pz,clip,imu\n"]

    def read(self, _size: int) -> bytes:
        self.reads += 1
        if self.unplugged() and (self.reads == self.fault_at
                                 or not isinstance(self.fault, KeyboardInterrupt)):
            raise self.fault
        if self.firmware == "probe":
            return encode_alert_frame(AlertFrameV2(seq=self.reads & 0xFFFF, piezo_shock=120))
        if self.firmware == "ancien_probe_diag":
            return b"[DIAG t=1500] SX1262=0 pret ok=1 to=0 | MPU6050 ax=1 ay=2 az=1000 mg stable\r\n"
        if self.pending:
            return self.pending.pop(0)
        if self.firmware == "imu_muet" or not self.streaming:
            return b""
        i = self.sample
        self.sample += 1
        if i in self.skip:
            return b""
        window = f"{100 + i % 40},0" if i % 3 == 0 else ","
        return (f"{(self.first_n + i) & 0xFFFF},{500_000 + 10 * i},{i % 5},-3,{1000 + i % 7},"
                f"{-200 + i % 9},45,{i % 11},{window},2\n").encode()


class LiveCaptureTests(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name) / "sessions"

    def capture(self, probe: FakeProbe, *argv: str) -> tuple[int, str]:
        out = io.StringIO()
        with mock.patch("serial.Serial", lambda *_a, **_k: probe), \
                mock.patch.object(ci, "beep") as self.beep, \
                mock.patch.object(ci, "HEADER_TIMEOUT_S", 0.05), \
                mock.patch.object(ci, "SILENCE_S", 0.05), \
                contextlib.redirect_stdout(out):
            code = ci.main(["COM99", "--decompte", "0", "--dossier", str(self.dir), *argv])
        return code, out.getvalue()

    def saved(self) -> list[Path]:
        return list(self.dir.glob("*.csv")) if self.dir.exists() else []

    def assert_stopped(self, probe: FakeProbe) -> None:
        self.assertEqual(probe.commands[-1], b"\nDIAG:IMU=0\n")
        self.assertFalse(probe.streaming)

    def test_complete_capture_is_saved_with_instructions(self) -> None:
        probe = FakeProbe()
        code, text = self.capture(probe, "--scenario", "soulevement_repose", "--duree", "12",
                                  "--note", "coudes posés, à côté\ndu mur")
        self.assertEqual(code, 0, text)
        self.assertEqual(probe.commands, [ci.START, ci.STOP])
        self.assertTrue(probe.closed)
        [path] = self.saved()
        self.assertRegex(path.name, r"^imu_soulevement_repose_\d{8}-\d{6}\.csv$")
        lines = path.read_bytes().decode("utf-8").splitlines()
        self.assertIn("# note=coudes posés, à côté du mur", lines)
        self.assertIn("# arret=complet", lines)
        self.assertIn(",".join(ci.CSV_HEADER), lines)
        rows = ci.read_capture(path)
        self.assertEqual(len(rows), 1200)  # 12 s d'horloge Sonde, quelle que soit celle du PC
        self.assertEqual((rows[0]["pz"], rows[1]["pz"], rows[1]["clip"]), (100, None, None))
        changes = [(r["t_ms"] - 500_000, r["consigne"]) for prev, r in zip([None, *rows], rows)
                   if prev is None or prev["consigne"] != r["consigne"]]
        self.assertEqual(changes, [(0, "posee"), (5000, "soulevee"), (10_000, "posee")])
        self.assertEqual(sorted(c.args[0] for c in self.beep.call_args_list),
                         ["go", "go", "long", "stop"])
        self.assertIn("0 ligne(s) perdue(s)", text)

    def test_probe_firmware_is_reported_and_nothing_is_saved(self) -> None:
        probe = FakeProbe("probe")
        code, text = self.capture(probe, "--scenario", "repos_table")
        self.assertEqual(code, 2)
        self.assertIn("aucune ligne #IMU100", text)
        self.assertIn("tourne encore sous `probe` au lieu de `probe_diag`", text)
        self.assertIn("pio run -e probe_diag -t upload --upload-port COM99", text)
        self.assert_stopped(probe)
        self.assertEqual(self.saved(), [])

    def test_other_reasons_for_a_missing_header(self) -> None:
        for firmware, reason in (("ancien_probe_diag", "version sans capture IMU"),
                                 ("muet", "COM99 n'envoie rien")):
            with self.subTest(firmware):
                probe = FakeProbe(firmware)
                code, text = self.capture(probe, "--scenario", "repos_table")
                self.assertEqual(code, 2)
                self.assertIn(reason, text)
                self.assert_stopped(probe)

    def test_silent_imu_is_named(self) -> None:
        probe = FakeProbe("imu_muet")
        code, text = self.capture(probe, "--scenario", "repos_table")
        self.assertEqual(code, 2)
        self.assertIn("MPU-6050 muet", text)
        self.assert_stopped(probe)

    def test_ctrl_c_stops_the_probe_and_keeps_the_samples(self) -> None:
        probe = FakeProbe(fault=KeyboardInterrupt(), fault_at=300)
        code, text = self.capture(probe, "--scenario", "en_main_immobile")
        self.assertEqual(code, 1)
        self.assert_stopped(probe)
        self.assertIn("Capture incomplète : arrêt manuel (Ctrl+C)", text)
        [path] = self.saved()
        self.assertGreater(len(ci.read_capture(path)), 250)

    def test_ctrl_c_before_the_header_also_stops_the_probe(self) -> None:
        probe = FakeProbe(fault=KeyboardInterrupt(), fault_at=1)
        code, _ = self.capture(probe, "--scenario", "en_main_immobile")
        self.assertEqual(code, 2)
        self.assert_stopped(probe)
        self.assertEqual(self.saved(), [])

    def test_unplugged_probe_keeps_the_samples(self) -> None:
        probe = FakeProbe(fault=serial.SerialException("périphérique retiré"), fault_at=300)
        code, text = self.capture(probe, "--scenario", "repos_table")
        self.assertEqual(code, 1)
        self.assertIn("DIAG:IMU=0 non envoyé", text)
        self.assertIn("périphérique retiré", text)
        self.assertEqual(len(self.saved()), 1)

    def test_lost_lines_are_counted_across_counter_wrap(self) -> None:
        probe = FakeProbe(first_n=65_500, skip=(20, 35, 36))  # 35 et 36 : passage de 65535 à 0
        code, text = self.capture(probe, "--scenario", "repos_table", "--duree", "1")
        self.assertEqual(code, 1)
        self.assertEqual(ci.quality(ci.read_capture(self.saved()[0]))["lost"], 3)
        self.assertIn(" 3 ligne(s) perdue(s)", text)
        self.assertIn("capture à refaire", text)


class MeasureTests(unittest.TestCase):
    @staticmethod
    def rows(*samples: tuple) -> list[dict]:
        """(n, t_ms, ax, ay, az) puis, au besoin, (gx, gy, gz)."""
        return [ci.make_row("repos_table", "repos",
                            [str(v) for v in (*s[:5], *(s[5:] or (0, 0, 0)))] + ["", "", "2"])
                for s in samples]

    def test_l1_skips_lost_lines_and_long_silences(self) -> None:
        rows = self.rows((0, 0, 0, 0, 1000), (1, 10, 27, -27, 1027),  # 81
                         (3, 30, 500, 0, 0),                          # n = 2 perdu : inconnu
                         (4, 1030, 500, 0, 10),                       # 1000 ms : le moteur compare
                         (5, 2031, 900, 0, 10))                       # 1001 ms : il repart de zéro
        self.assertEqual(ci.l1_deltas(rows), [81, 10])

    def test_repeated_reads_and_gyro_offset(self) -> None:
        rows = self.rows((0, 0, 1, 2, 3, 400, -90, 7), (1, 10, 1, 2, 3, 400, -90, 7),
                         (2, 35, 1, 2, 4, 400, -90, 138))
        q = ci.quality(rows)
        self.assertEqual((q["repeats"], q["gap_max_ms"], q["lost"]), (1, 25, 0))
        self.assertEqual(ci.rotation_dps(rows), [0.0, 0.0, 1.0])  # décalage du gyroscope retiré

    def test_sliding_mean(self) -> None:
        self.assertEqual(ci.sliding_mean([1, 2, 3, 8], 3), [2.0, 13 / 3])
        self.assertEqual(ci.sliding_mean([4, 6], 3), [5.0])

    def test_knock_scenario_gives_twenty_beeps_per_minute(self) -> None:
        phases = ci.SCENARIOS["frappes_table"][1]
        entered = {ci.phase_at(phases, t)[0] for t in range(0, 60_000, 10)
                   if ci.phase_at(phases, t)[1].order}
        self.assertEqual(len(entered), 20)
        self.assertEqual([ci.phase_at(phases, t)[1].label for t in (0, 1499, 1500, 2999, 3000)],
                         ["calme", "calme", "frappe", "frappe", "calme"])

    def test_double_knock_scenario_lasts_one_minute(self) -> None:
        phases = ci.SCENARIOS["doubles_coups"][1]
        self.assertEqual(sum(p.duration_ms for p in phases), 60_000)  # durée par défaut
        entered = {rank: (t, phase) for t in range(59_990, -10, -10)
                   for rank, phase in [ci.phase_at(phases, t)]}
        orders = [(t, p.label, p.cue) for t, p in (entered[r] for r in sorted(entered)) if p.order]
        self.assertEqual(orders, [
            *((t, "double", "go") for t in (1000, 6000, 11_000, 16_000)),
            (21_000, "double_appui", "long"),
            *((t, "double_appui", "go") for t in (26_000, 31_000, 36_000)),
            (41_000, "en_main", "long"), (49_000, "reposee", "long"), (54_000, "double", "long")])


class FirmwareContractTests(unittest.TestCase):
    ENGINE_CHECK = """
        #include <cstdio>
        #include "core/probe_engine.h"
        // Calme de 1 s, saut (dx, dy, dz), puis nouveau niveau tenu 60 ms : la secousse n'est
        // plus explicable par un coup. Affiche 1 si le moteur conclut à un mouvement.
        int main() {
            int dx, dy, dz;
            while (std::scanf("%d %d %d", &dx, &dy, &dz) == 3) {
                bs::core::ProbeEngine e(1U);
                e.reset(0U);
                for (uint32_t t = 0U; t < 1000U; t += 10U) {
                    e.feedImuAccel(0, 0, 1000, t);
                    e.feedImuGyro(0, 0, 0, t); // Sonde posée : seul l'accéléromètre décide
                }
                for (uint32_t t = 1000U; t <= 1060U; t += 10U) {
                    e.feedImuAccel(static_cast<int16_t>(dx), static_cast<int16_t>(dy),
                                   static_cast<int16_t>(1000 + dz), t);
                    e.feedImuGyro(0, 0, 0, t);
                }
                std::putchar(e.imuState(1060U) == bs::core::ImuState::Moving ? '1' : '0');
            }
        }
    """

    def test_header_is_the_one_sent_by_the_firmware(self) -> None:
        source = (REPO_DIR / "src" / "diag_text.h").read_text(encoding="utf-8")
        self.assertIn(f'kImuCsvHeader[] = "{ci.HEADER}\\n";', source)

    @unittest.skipUnless(shutil.which("g++"), "g++ absent")
    def test_l1_and_threshold_match_the_real_engine(self) -> None:
        rng = random.Random(100)
        jumps = [(80, 0, 0), (81, 0, 0), (27, -27, 26), (-27, 27, -27), (0, 0, 0)]
        jumps += [tuple(rng.randint(-45, 45) for _ in range(3)) for _ in range(500)]
        with tempfile.TemporaryDirectory() as tmp:
            source, exe = Path(tmp) / "check.cpp", Path(tmp) / "check.exe"
            source.write_text(self.ENGINE_CHECK, encoding="utf-8")
            core = [str(p) for p in (REPO_DIR / "src" / "core").glob("*.cpp")]
            build = subprocess.run(["g++", "-std=c++17", "-fno-exceptions", "-fno-rtti",
                                    "-DBS_NODE_ROLE=1", f"-I{REPO_DIR / 'src'}", *core, str(source),
                                    "-o", str(exe)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            engine = subprocess.run([str(exe)], input="\n".join("%d %d %d" % j for j in jumps),
                                    capture_output=True, text=True, check=True).stdout
        ours = ""
        for dx, dy, dz in jumps:
            [delta] = ci.l1_deltas(MeasureTests.rows((0, 990, 0, 0, 1000),
                                                     (1, 1000, dx, dy, 1000 + dz)))
            ours += "1" if delta > ci.MOTION_MG else "0"
        self.assertEqual(ours, engine)
        self.assertTrue(100 < ours.count("1") < 400, ours.count("1"))  # les deux verdicts sont couverts


class ReportTests(unittest.TestCase):
    def test_report_on_a_cp1252_output(self) -> None:
        """Sortie redirigée sous Windows : « Δ » n'existe pas en cp1252, l'outil passe en UTF-8."""
        with tempfile.TemporaryDirectory() as tmp:
            for scenario in ("en_main_immobile", "repos_table"):
                rows = [ci.make_row(scenario, "x", [str(i), str(10 * i), str(i % 3), "0", "1000",
                                                    "0", "0", str(i % 5), "", "", "2"])
                        for i in range(120)]
                ci.write_capture(Path(tmp) / f"imu_{scenario}_Δ.csv", {"note": "posée"}, rows)
            env = {**os.environ, "PYTHONIOENCODING": "cp1252", "PYTHONUTF8": "0"}
            proc = subprocess.run([sys.executable, str(TOOLS_DIR / "capture_imu.py"), "--bilan",
                                   str(Path(tmp) / "imu_*.csv")], env=env, capture_output=True)
        text = proc.stdout.decode("utf-8")
        self.assertEqual(proc.returncode, 0, proc.stderr.decode("utf-8", "replace"))
        self.assertIn("jugée stable", text)
        lines = [line.split()[0] for line in text.splitlines() if "Δ" in line]
        self.assertEqual(lines, ["repos_table", "en_main_immobile"])  # ordre des scénarios

    def test_report_without_capture(self) -> None:
        with tempfile.TemporaryDirectory() as tmp, contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(ci.main(["--bilan", "--dossier", tmp]), 1)
        self.assertIn("Aucune capture trouvée", out.getvalue())

    def test_existing_capture_is_never_overwritten(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "imu.csv"
            path.write_text("original", encoding="utf-8")
            with self.assertRaises(FileExistsError):
                ci.write_capture(path, {}, [])
            self.assertEqual(path.read_text(encoding="utf-8"), "original")


if __name__ == "__main__":
    unittest.main()
