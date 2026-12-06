"""Entraîner à 60 cm, exporter et vérifier le candidat sur les CSV terrain."""
import argparse
import csv
import json
from dataclasses import dataclass
from pathlib import Path
import subprocess

import numpy as np
from sklearn.metrics import confusion_matrix, f1_score
from sklearn.tree import DecisionTreeClassifier

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
HEADER = ROOT / "src/core/tinyml_v2_candidate.h"
CLASSES = ("absent", "static", "dynamic")
CPP_CLASSES = ("Absent", "Static", "Dynamic")


def load_field():
    records = []
    for path in sorted((ROOT / "data/field_captures").glob("*.csv")):
        with path.open(encoding="utf-8-sig", newline="") as source:
            metadata, body = {}, []
            for line in source:
                if line.startswith("#"):
                    key, _, value = line[1:].strip().partition("=")
                    metadata[key] = value
                elif line.strip():
                    body.append(line)
        label = CLASSES.index(metadata["label"])
        distance = int(metadata["distance_cm"]) if label else 0
        if label and distance not in (60, 150):
            raise ValueError(f"Distance hors protocole : {path.name}")
        for row in csv.DictReader(body):
            gates = [int(row[f"g{i}"]) for i in range(16)]
            dist = int(row["dist_cm"])
            valid = int(row["has_gates"])
            if valid not in (0, 1) or not all(0 <= v <= 65535 for v in [dist, *gates]):
                raise ValueError(f"Lecture radar invalide : {path.name}")
            records.append((path.name, label, distance, int(row["state"]), dist, valid, gates))
    return tuple(np.asarray(column) for column in zip(*records, strict=True))


def features(gates, family):
    raw = gates[:, 2:16].astype(np.int64)
    if family == "raw":
        return raw
    total = raw.sum(axis=1)
    peak = raw.max(axis=1)
    return np.column_stack((peak, total, 1000 * raw[:, :6].sum(axis=1) // np.maximum(total, 1),
                            peak - raw.min(axis=1)))


def rejection_limit(x, family):
    # Demi-énergie (-3 dB) au-dessous du 5e percentile positif, fixé avant le test.
    low = np.quantile(x, 0.05, axis=0, method="lower")
    gate = int(np.argmax(low)) if family == "raw" else 0
    return gate, int(low[gate]) // 2


@dataclass
class Candidate:
    family: str
    gate: int
    floor: int
    tree: DecisionTreeClassifier

    def predict(self, gates):
        x = features(gates, self.family)
        keep = x[:, self.gate] >= self.floor
        pred = np.zeros(len(x), dtype=int)
        pct = np.zeros(len(x), dtype=int)
        if np.any(keep):
            pred[keep] = self.tree.predict(x[keep])
            pct[keep] = np.rint(100 * self.tree.predict_proba(x[keep]).max(axis=1)).astype(int)
        return pred, pct


def train(gates, labels, files, family):
    x = features(gates, family)
    gate, floor = rejection_limit(x, family)
    keep = x[:, gate] >= floor
    tree = DecisionTreeClassifier(max_depth=3, min_samples_leaf=8, random_state=42)
    tree.fit(x[keep], labels[keep])
    if list(tree.classes_) != [1, 2]:
        raise ValueError("Le pli doit conserver les deux classes de présence")
    candidate = Candidate(family, gate, floor, tree)
    # Sélection interne : rappel de présence sur captures omises, puis erreurs
    # des trois classes en ajustement, puis taille. Égalité complète : portes brutes.
    missed = 0
    for name in np.unique(files):
        hold = files == name
        col, limit = rejection_limit(x[~hold], family)
        missed += int(np.sum(x[hold, col] < limit))
    errors = int(np.sum(candidate.predict(gates)[0] != labels))
    return candidate, (missed, errors, int(tree.get_n_leaves()), int(family != "raw"))


def render(model):
    compact = model.family == "compact"
    names = ["peak", "total", "near_permille", "spread"] if compact else [
        f"gates[{i}U]" for i in range(2, 16)]
    lines = ['// Généré par station/tools/train_ml_v2_candidate.py.',
             '#pragma once', '#include "core/tinyml_classifier.h"', '',
             'namespace bs::core {',
             'inline TinyMlResult classifyRadarV2(const std::array<uint16_t, kLd2420GateCount>& gates) noexcept {',
             '    static_assert(kLd2420GateCount == 16U);']
    if compact:
        lines += ['    uint32_t peak = 0U, minimum = UINT16_MAX, total = 0U, near = 0U;',
                  '    for (size_t i = 2U; i < gates.size(); ++i) {',
                  '        const uint32_t e = gates[i];', '        total += e;',
                  '        if (i < 8U) { near += e; }',
                  '        if (e > peak) { peak = e; }',
                  '        if (e < minimum) { minimum = e; }', '    }',
                  '    [[maybe_unused]] const uint32_t near_permille = total ? 1000U * near / total : 0U;',
                  '    [[maybe_unused]] const uint32_t spread = peak - minimum;']
    lines += [f'    if ({names[model.gate]} < {model.floor}U) {{',
              '        return {RadarClass::Absent, 0U, true};', '    }']
    tree = model.tree.tree_

    def emit(node, indent):
        pad = "    " * indent
        if tree.children_left[node] < 0:
            weights = tree.value[node][0]
            index = int(weights.argmax())
            cls = CPP_CLASSES[model.tree.classes_[index]]
            pct = round(100 * weights[index] / weights.sum())
            lines.append(f'{pad}return {{RadarClass::{cls}, {pct}U, true}};')
        else:
            lines.append(f'{pad}if ({names[tree.feature[node]]} <= {int(tree.threshold[node])}U) {{')
            emit(tree.children_left[node], indent + 1)
            lines.append(pad + '}')
            emit(tree.children_right[node], indent)

    emit(0, 1)
    return "\n".join(lines + ['}', '} // namespace bs::core', ''])


def replay(version, payload, include_dir=None):
    exe = BUILD / f"ml_replay_{version}.exe"
    flag = ["-DBLINDSTORM_ML_V2"] if version != "v1" else []
    if version == "compact":
        flag = ["-DBLINDSTORM_ML_V2=2"]
    elif include_dir is not None:
        flag.append(f"-I{include_dir}")
    subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
                    "-fno-exceptions", "-fno-rtti", *flag, "-Isrc", "src/core/tinyml_classifier.cpp",
                    "station/tools/ml_v2_replay.cpp", "-o", str(exe)], cwd=ROOT, check=True)
    run = subprocess.run([str(exe)], input=payload, text=True, capture_output=True, check=True)
    return np.array([list(map(int, row.split())) for row in run.stdout.splitlines()]), json.loads(run.stderr)


def score(y, pred, distance):
    present = y != 0
    def counts(mask):
        return [int(np.sum(pred[mask] != 0)), int(np.sum(mask))]
    return dict(f1=float(f1_score(y, pred, labels=[0, 1, 2], average="macro", zero_division=0)),
                presence=counts(present), far=counts(distance == 150), fp=counts(~present),
                matrix=confusion_matrix(y, pred, labels=[0, 1, 2]).tolist())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write-header", action="store_true", help="régénérer le candidat suivi par Git")
    args = parser.parse_args()
    files, y, distance, state, dist, valid, gates = load_field()
    eligible = (state != 0) & (valid == 1)
    forecasts = {name: np.full(len(y), -1) for name in ("raw", "compact", "selected")}
    results = {"folds": {}, "captures": {f: int(np.sum(files == f)) for f in np.unique(files)}}
    BUILD.mkdir(exist_ok=True)
    for training_distance in (60, 150):
        training = eligible & (distance == training_distance)
        testing = eligible & (distance != training_distance)
        if training_distance == 150:
            testing &= y != 0  # La pièce vide est testée une fois, avec le modèle livré.
        if set(files[training]).intersection(files[testing]):
            raise ValueError("Capture partagée entre apprentissage et test")
        models = {}
        keys = {}
        for family in ("raw", "compact"):
            models[family], keys[family] = train(gates[training], y[training], files[training], family)
            forecasts[family][testing] = models[family].predict(gates[testing])[0]
        winner = min(keys, key=keys.get)
        forecasts["selected"][testing] = forecasts[winner][testing]
        results["folds"][training_distance] = dict(train=sorted(set(files[training])),
            test=sorted(set(files[testing])), selection=keys, winner=winner)
        if training_distance == 60:
            shipped = models[winner]
            alternatives = models
            for family, model in alternatives.items():
                path = BUILD / "ml_v2" / family / "core/tinyml_v2_candidate.h"
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(render(model), encoding="utf-8", newline="\n")
    if any(np.any(p[eligible] < 0) for p in forecasts.values()):
        raise ValueError("Validation incomplète")
    # Conserver aussi la comparaison compacte pour la prochaine campagne indépendante.
    compact_header = HEADER.with_name("tinyml_v2_compact.h")
    compact_source = render(alternatives["compact"])
    if args.write_header:
        compact_header.write_text(compact_source, encoding="utf-8", newline="\n")
    if compact_header.read_text(encoding="utf-8") != compact_source:
        raise ValueError("La variante compacte suivie diffère de son export")
    header = render(shipped)
    if args.write_header:
        HEADER.write_text(header, encoding="utf-8", newline="\n")
    if HEADER.read_text(encoding="utf-8") != header:
        raise ValueError("Le candidat suivi diffère de l'export déterministe")
    payload = "".join(" ".join(map(str, (d, v, *g))) + "\n" for d, v, g in zip(dist, valid, gates))
    v1, bench1 = replay("v1", payload)
    v2, bench2 = replay("v2", payload)
    cls, pct = shipped.predict(gates)
    expected = np.column_stack((cls * valid, pct * valid, valid))
    np.testing.assert_array_equal(v2, expected)
    other = next(family for family in alternatives if family != shipped.family)
    comparison, _ = replay(other, payload, BUILD / "ml_v2" / other)
    other_cls, other_pct = alternatives[other].predict(gates)
    np.testing.assert_array_equal(comparison, np.column_stack((other_cls * valid, other_pct * valid, valid)))
    results["alternative_parity"] = dict(family=other, rows=len(y))
    forecasts["v1"] = v1[:, 0]
    results["cross_distance"] = {k: score(y[eligible], p[eligible], distance[eligible])
                                 for k, p in forecasts.items()}
    hold = eligible & (distance != 60)
    results["shipped_holdout"] = {k: score(y[hold], p[hold, 0], distance[hold])
                                  for k, p in (("v1", v1), ("v2", v2))}
    ghost = eligible & (y == 0) & (dist == 105)
    results["ghost_fp"] = [int(np.sum(v2[ghost, 0] != 0)), int(ghost.sum())]
    results.update(parity_rows=len(y), max_confidence_error=int(abs(expected[:, 1] - v2[:, 1]).max()),
                   timing_us={"v1": bench1, "v2": bench2})
    output = json.dumps(results, indent=2, ensure_ascii=False)
    (BUILD / "ml_v2_results.json").write_text(output + "\n", encoding="utf-8")
    print(output)


if __name__ == "__main__":
    main()
