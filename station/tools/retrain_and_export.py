"""Fusionnons banc + terrain, ré-entraînons RandomForest et arbre TinyML, exportons le C++17.

  python station/tools/retrain_and_export.py
  python station/tools/retrain_and_export.py --field-dir data/field_captures --install-rf

Validation : chaque capture est découpée en N blocs chronologiques contigus ; le bloc k
de chaque capture forme le pli k (PredefinedSplit) → aucune trame future d'une même
capture n'est mélangée aléatoirement avec son passé (pas de fuite temporelle par shuffle).
Les captures `knock` et `imu_shake` ne sont pas apprises : elles servent à mesurer ce que
le radar voit pendant ces perturbations (rejet assuré par le piézo / l'IMU côté Sonde).
"""

from __future__ import annotations

import argparse
import csv
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np

REPO_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_DIR / "station"))
from train_model import (  # noqa: E402  — réutilisons les constantes de référence
    CLASSES, FEATURE_NAMES, N_FOLDS, RANDOM_SEED, TINYML_MAX_DEPTH)

BENCH_DIR = REPO_DIR / "data" / "radar_bench"
FIELD_DIR = REPO_DIR / "data" / "field_captures"
OUT_CPP = REPO_DIR / "build" / "generated_tinyml_classifier.cpp"
OUT_RF = REPO_DIR / "build" / "rf_station_field.joblib"
INSTALLED_RF = REPO_DIR / "station" / "models" / "rf_station.joblib"
EVAL_ONLY = ("knock", "imu_shake")
CPP_CLASS = {"absent": "RadarClass::Absent", "static": "RadarClass::Static",
             "dynamic": "RadarClass::Dynamic"}


@dataclass
class Capture:
    path: Path
    label: str
    features: np.ndarray  # (n, 17) uint16, ordre chronologique
    skipped: int


def read_capture(path: Path, default_label: str | None = None) -> Capture:
    """Lisons un CSV (métadonnées `# clé=valeur` optionnelles) ; ignorons has_gates=0."""
    meta: dict[str, str] = {}
    body: list[str] = []
    with path.open(encoding="utf-8-sig", newline="") as source:
        for line in source:
            if line.startswith("#"):
                key, _, value = line[1:].strip().partition("=")
                meta[key.strip()] = value.strip()
            elif line.strip():
                body.append(line)
    label = meta.get("label") or default_label or path.stem.split("_")[0]
    reader = csv.DictReader(body)
    missing = {"ms", "has_gates", *FEATURE_NAMES}.difference(reader.fieldnames or ())
    if missing:
        raise ValueError(f"{path.name} — colonnes manquantes {sorted(missing)}")
    frames, skipped = [], 0
    for row in reader:
        values = tuple(int(row[name]) for name in FEATURE_NAMES)
        if row["has_gates"] != "1" or any(not 0 <= v <= 65535 for v in values):
            skipped += 1
            continue
        frames.append((int(row["ms"]), values))
    frames.sort(key=lambda frame: frame[0])
    feats = np.asarray([v for _, v in frames], dtype=np.uint16).reshape(-1, len(FEATURE_NAMES))
    return Capture(path, label, feats, skipped)


def load_all(bench_dir: Path, field_dir: Path) -> list[Capture]:
    captures = [read_capture(bench_dir / f"{label}.csv", label) for label in CLASSES
                if (bench_dir / f"{label}.csv").exists()]
    if field_dir.exists():
        captures += [read_capture(path) for path in sorted(field_dir.glob("*.csv"))]
    return captures


def build_dataset(captures: list[Capture]):
    """Bloc k de chaque capture d'entraînement → pli k."""
    feats, labels, folds = [], [], []
    for cap in captures:
        if cap.label not in CLASSES:
            continue
        if len(cap.features) < N_FOLDS:
            print(f"[!] {cap.path.name} ignorée ({len(cap.features)} trames < {N_FOLDS})")
            continue
        for fold, block in enumerate(np.array_split(cap.features, N_FOLDS)):
            feats.append(block)
            labels += [cap.label] * len(block)
            folds += [fold] * len(block)
    return np.concatenate(feats), np.asarray(labels), np.asarray(folds)


def report(name: str, labels: np.ndarray, predictions: np.ndarray) -> dict:
    from sklearn.metrics import accuracy_score, confusion_matrix, f1_score
    f1 = f1_score(labels, predictions, labels=CLASSES, average=None, zero_division=0)
    absent = labels == "absent"
    fp_rate = float(np.mean(predictions[absent] != "absent")) if absent.any() else float("nan")
    print(f"\n=== {name} — exactitude {accuracy_score(labels, predictions):.2%} ===")
    print("Matrice de confusion (lignes = réel, colonnes = prédit) :")
    print("            " + "".join(f"{c:>9}" for c in CLASSES))
    for label, row in zip(CLASSES, confusion_matrix(labels, predictions, labels=CLASSES)):
        print(f"  {label:>9} " + "".join(f"{v:9d}" for v in row))
    for label, score in zip(CLASSES, f1):
        print(f"  F1 {label:<8} = {score:.4f}")
    print(f"  Faux positifs sur absent (absent prédit présent) = {fp_rate:.2%}")
    return {"f1": dict(zip(CLASSES, f1)), "fp_absent": fp_rate,
            "accuracy": float(accuracy_score(labels, predictions))}


def _cpp_node(tree, classes, node: int, depth: int, lines: list[str]) -> None:
    pad = "    " * depth
    t = tree.tree_
    if t.children_left[node] == -1:
        counts = t.value[node][0] * t.n_node_samples[node] / max(t.value[node][0].sum(), 1e-12)
        best = int(np.argmax(counts))
        pct = int(round(100.0 * counts[best] / max(counts.sum(), 1e-12)))
        lines.append(f"{pad}return makeResult({CPP_CLASS[classes[best]]}, {pct}U);"
                     f"  // nœud {node} : {int(round(counts[best]))}/{t.n_node_samples[node]}")
        return
    feature = int(t.feature[node])
    # Entrées entières : x <= s (s = k,5) ⇔ x <= floor(s) ; seuil borné à la plage uint16_t.
    threshold = int(min(max(np.floor(t.threshold[node]), 0), 65535))
    operand = "dist_cm" if feature == 0 else f"gates[{feature - 1}U]"
    lines.append(f"{pad}if ({operand} <= {threshold}U) {{")
    _cpp_node(tree, classes, int(t.children_left[node]), depth + 1, lines)
    lines.append(f"{pad}}}")
    _cpp_node(tree, classes, int(t.children_right[node]), depth, lines)


def generate_cpp(tree, n_frames: int, cv_accuracy: float) -> str:
    classes = [str(c) for c in tree.classes_]
    body: list[str] = []
    _cpp_node(tree, classes, 0, 1, body)
    return f"""// GÉNÉRÉ par station/tools/retrain_and_export.py — à comparer avec src/core/tinyml_classifier.cpp.
// Arbre profondeur {tree.get_depth()}, {tree.tree_.node_count} nœuds, {tree.get_n_leaves()} feuilles,
// {n_frames} trames, exactitude CV par blocs chronologiques {cv_accuracy:.2%}.
#include "core/tinyml_classifier.h"

namespace bs::core {{

namespace {{

constexpr TinyMlResult makeResult(RadarClass cls, uint8_t pct) noexcept {{
    return TinyMlResult{{cls, pct, true}};
}}

}} // namespace

TinyMlResult classifyRadarFeatures(uint16_t dist_cm,
                                   const std::array<uint16_t, kLd2420GateCount>& gates) noexcept {{
    (void)dist_cm;
    (void)gates;
{chr(10).join(body)}
}}

TinyMlResult classifyRadarReading(const RadarReading& reading) noexcept {{
    if (!reading.has_gate_energies) {{
        return TinyMlResult{{}};
    }}
    return classifyRadarFeatures(reading.distance_cm, reading.gate_energies);
}}

}} // namespace bs::core
"""


def run(bench_dir: Path, field_dir: Path, out_cpp: Path, out_rf: Path | None) -> dict:
    from sklearn.ensemble import RandomForestClassifier
    from sklearn.model_selection import PredefinedSplit, cross_val_predict
    from sklearn.tree import DecisionTreeClassifier

    captures = load_all(bench_dir, field_dir)
    print("Captures :")
    for cap in captures:
        tag = "" if cap.label in CLASSES else " (évaluation seule)"
        print(f"  {cap.path.name:<48} {cap.label:<9} {len(cap.features):5d} trames"
              f" (+{cap.skipped} sans portes){tag}")
    features, labels, fold_ids = build_dataset(captures)
    folds = PredefinedSplit(fold_ids)
    print(f"\n{len(labels)} trames — " + ", ".join(
        f"{c}={np.count_nonzero(labels == c)}" for c in CLASSES))

    forest = RandomForestClassifier(n_estimators=32, max_depth=6, random_state=RANDOM_SEED)
    tree = DecisionTreeClassifier(max_depth=TINYML_MAX_DEPTH, random_state=RANDOM_SEED)
    results = {
        "rf": report("RandomForest Station", labels, cross_val_predict(forest, features, labels, cv=folds)),
        "tree": report("Arbre TinyML Sonde", labels, cross_val_predict(tree, features, labels, cv=folds)),
    }
    tree_cv_acc = results["tree"]["accuracy"]

    forest.fit(features, labels)
    tree.fit(features, labels)
    for cap in captures:
        if cap.label in EVAL_ONLY and len(cap.features):
            pred = tree.predict(cap.features)
            dist = ", ".join(f"{c}={np.mean(pred == c):.0%}" for c in CLASSES)
            print(f"\n[{cap.label}] {cap.path.name} → arbre : {dist}")

    out_cpp.parent.mkdir(parents=True, exist_ok=True)
    out_cpp.write_text(generate_cpp(tree, len(labels), tree_cv_acc), encoding="utf-8")
    print(f"\nC++ TinyML généré → {out_cpp}")
    if out_rf is not None:
        from joblib import dump
        out_rf.parent.mkdir(parents=True, exist_ok=True)
        dump(forest, out_rf, compress=3)
        print(f"RandomForest → {out_rf}")
    results["cpp_path"] = out_cpp
    return results


def main(argv: list[str] | None = None) -> int:
    for stream in (sys.stdout, sys.stderr):  # Console Windows cp1252 → UTF-8.
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(description="Ré-entraînement banc + terrain BlindStorm.")
    parser.add_argument("--bench-dir", type=Path, default=BENCH_DIR)
    parser.add_argument("--field-dir", type=Path, default=FIELD_DIR)
    parser.add_argument("--out-cpp", type=Path, default=OUT_CPP)
    parser.add_argument("--install-rf", action="store_true",
                        help=f"écrase {INSTALLED_RF} (sinon {OUT_RF})")
    args = parser.parse_args(argv)
    run(args.bench_dir, args.field_dir, args.out_cpp, INSTALLED_RF if args.install_rf else OUT_RF)
    return 0


if __name__ == "__main__":
    sys.exit(main())
