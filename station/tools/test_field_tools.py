"""Tests sur données simulées : collecte terrain + export C++ TinyML.

  station/.venv/Scripts/python.exe -m unittest station/tools/test_field_tools.py -v

Les tests du ré-entraînement exigent `station/requirements-ml.txt`, sinon ils sont sautés.
"""

import importlib.util
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))

import collect_field as cf  # noqa: E402

ML_INSTALLED = importlib.util.find_spec("sklearn") is not None
if ML_INSTALLED:
    import retrain_and_export as rx  # noqa: E402
REPO_DIR = TOOLS_DIR.parents[1]


def energy_frame(state: int, dist: int, gates: list[int]) -> bytes:
    payload = struct.pack("<BH16H", state, dist, *gates)
    return cf.DATA_HEADER + struct.pack("<H", len(payload)) + payload + cf.DATA_TAIL


class FakePort:
    """Port Série simulé : renvoie des morceaux, puis lève une coupure USB une fois."""

    def __init__(self, chunks: list[bytes], fail_at: int | None = None) -> None:
        self.chunks, self.fail_at, self.reads = list(chunks), fail_at, 0

    def read(self, _size: int) -> bytes:
        self.reads += 1
        if self.fail_at is not None and self.reads == self.fail_at:
            self.fail_at = None
            raise OSError("USB débranché")
        return self.chunks.pop(0) if self.chunks else b""

    def close(self) -> None:
        pass


class FakeClock:
    def __init__(self) -> None:
        self.t = 0.0

    def __call__(self) -> float:
        self.t += 0.01
        return self.t


def synth_frames(label: str, n: int, rng: random.Random) -> list[dict]:
    rows = []
    for i in range(n):
        if label == "absent":
            dist, gates = 105, [rng.randint(12000, 16000), 4000] + [rng.randint(5, 30)] * 14
        elif label == "static":
            dist, gates = rng.randint(40, 80), [30000, 20000, 3000, rng.randint(100, 250)] + [50] * 12
        else:
            dist, gates = rng.randint(40, 100), [40000, 30000, 40000, rng.randint(800, 4000)] + [80] * 12
        rows.append({"ms": 1000 + 100 * i, "has_gates": 1, "state": 1, "dist_cm": dist,
                     "ot2": 1, "gates": gates})
    return rows


class CollectTests(unittest.TestCase):
    def test_decoder_binary_diag_and_garbage(self) -> None:
        dec = cf.FrameDecoder(lambda: 42)
        gates = list(range(100, 116))
        frame = energy_frame(1, 150, gates)
        diag = (b"[DIAG t=1234] SX1262=0 pret ok=1 to=0 | MPU6050 ax=1 ay=2 az=1000 mg stable | "
                b"LD2420 energie rx=900 o trame=45 o d=87 cm statique ML=statique | "
                b"PIEZO max=10/800 ADC perdu=0 | BLE=0 | ENG=Idle\r\n")
        stream = b"\x00\xF4garbage" + frame[:10] + frame[10:] + diag + frame
        recs = []
        for i in range(0, len(stream), 7):  # Découpage arbitraire comme un vrai port.
            recs += dec.feed(stream[i:i + 7])
        self.assertEqual(len(recs), 3)
        self.assertEqual(recs[0]["gates"], gates)
        self.assertEqual((recs[0]["has_gates"], recs[0]["dist_cm"]), (1, 150))
        self.assertEqual((recs[1]["ms"], recs[1]["has_gates"], recs[1]["dist_cm"], recs[1]["state"]),
                         (1234, 0, 87, 2))

    def test_capture_reconnects_and_writes_bench_csv(self) -> None:
        frames = [energy_frame(1, 60 + i, [i] * 16) for i in range(20)]
        opened = []

        def open_port():
            port = FakePort(frames[len(opened) * 10:(len(opened) + 1) * 10], fail_at=11 if not opened else None)
            opened.append(port)
            return port

        records, reconnects = cf.capture(open_port, 0.5, clock=FakeClock(), sleep=lambda _s: None)
        self.assertEqual(reconnects, 1)
        self.assertEqual(len(records), 20)

        tmp = Path(tempfile.mkdtemp())
        try:
            path = tmp / "static_test.csv"
            meta = {"label": "static", "env": "test", "obstacle": "aucun", "distance_cm": "60"}
            self.assertEqual(cf.write_capture(path, meta, records), 20)
            lines = path.read_text(encoding="utf-8").splitlines()
            bench = REPO_DIR / "data" / "radar_bench" / "absent.csv"
            bench_header = bench.read_text(encoding="utf-8").splitlines()[0]
            self.assertEqual(lines[4], bench_header)  # Format exact du banc après 4 lignes `#`.
            self.assertEqual(len(lines), 4 + 1 + 20)
        finally:
            shutil.rmtree(tmp)


@unittest.skipUnless(ML_INSTALLED, "scikit-learn absent (station/requirements-ml.txt)")
class RetrainExportTests(unittest.TestCase):
    def test_retraining_reads_a_collected_capture(self) -> None:
        tmp = Path(tempfile.mkdtemp())
        try:
            path = tmp / "static_test.csv"
            cf.write_capture(path, {"label": "static"}, synth_frames("static", 20, random.Random(7)))
            cap = rx.read_capture(path)
            self.assertEqual((cap.label, len(cap.features), cap.skipped), ("static", 20, 0))
        finally:
            shutil.rmtree(tmp)

    def test_pipeline_generates_compilable_cpp(self) -> None:
        rng = random.Random(7)
        tmp = Path(tempfile.mkdtemp())
        try:
            bench, field = tmp / "bench", tmp / "field"
            for label in rx.CLASSES:
                cf.write_capture(bench / f"{label}.csv", {}, synth_frames(label, 60, rng))
            cf.write_capture(field / "absent_terrain_x.csv", {"label": "absent"},
                             synth_frames("absent", 30, rng))
            cf.write_capture(field / "knock_terrain_x.csv", {"label": "knock"},
                             synth_frames("absent", 10, rng))
            out_cpp = tmp / "generated_tinyml_classifier.cpp"
            results = rx.run(bench, field, out_cpp)
            self.assertGreater(results["accuracy"], 0.9)
            self.assertLess(results["fp_absent"], 0.1)
            code = out_cpp.read_text(encoding="utf-8")
            self.assertIn("classifyRadarFeatures", code)
            self.assertIn("RadarClass::Absent", code)

            gxx = shutil.which("g++")
            if gxx:
                proc = subprocess.run(
                    [gxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-fno-exceptions",
                     "-fno-rtti", "-DBS_NODE_ROLE=1", f"-I{REPO_DIR / 'src'}", "-fsyntax-only", str(out_cpp)],
                    capture_output=True, text=True)
                self.assertEqual(proc.returncode, 0, proc.stderr)
        finally:
            shutil.rmtree(tmp)


if __name__ == "__main__":
    unittest.main()
