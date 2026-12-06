"""Analysons le biais de distance du classifieur radar (banc 05/12 + campagne terrain 05/12).

  python -X utf8 station/tools/analyze_field_bias.py

Ne modifie ni `src/` ni le modèle embarqué : lecture des CSV, réplique Python de l'arbre
embarqué (`src/core/tinyml_classifier.cpp`), validations croisées, tableaux Markdown sur
la sortie standard et résultats bruts dans `build/ml_bias_results.json`.

Protocole d'évaluation (identique pour tous les jeux de variables) :
  * seules les trames que la Sonde passe réellement au classifieur sont évaluées
    (état LD2420 ≠ 0, cf. `ProbeEngine` : l'absence explicite est traitée avant TinyML) ;
  * les 30 % initiaux de chaque capture `absent` servent de calibration « pièce vide »
    (ligne de base) et sont exclus de l'évaluation pour tous les modèles ;
  * groupes : `banc` (3 captures), `terrain_proche` (≈60 cm + 1re moitié absent),
    `terrain_loin` (≈150 cm + 2de moitié absent).
"""

from __future__ import annotations

import csv
import json
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np

REPO_DIR = Path(__file__).resolve().parents[2]
BENCH_DIR = REPO_DIR / "data" / "radar_bench"
FIELD_DIR = REPO_DIR / "data" / "field_captures"
FIELD_TAG = "campagne_jury"
OUT_JSON = REPO_DIR / "build" / "ml_bias_results.json"
CLASSES = ("absent", "static", "dynamic")
GATES = 16
CALIB_FRACTION = 0.30
SEED = 42
TINYML_DEPTH = 3


@dataclass
class Capture:
    name: str
    session: str          # banc | terrain
    label: str
    distance: str         # consigne de distance (métadonnée)
    state: np.ndarray
    dist: np.ndarray
    gates: np.ndarray     # (n, 16)


def read_capture(path: Path, session: str, label: str | None = None) -> Capture:
    meta, body = {}, []
    with path.open(encoding="utf-8-sig", newline="") as source:
        for line in source:
            if line.startswith("#"):
                key, _, value = line[1:].strip().partition("=")
                meta[key.strip()] = value.strip()
            elif line.strip():
                body.append(line)
    rows = [r for r in csv.DictReader(body) if r["has_gates"] == "1"]
    rows.sort(key=lambda r: int(r["ms"]))
    return Capture(
        name=path.name, session=session, label=meta.get("label", label or path.stem),
        distance=meta.get("distance_cm", "?"),
        state=np.array([int(r["state"]) for r in rows]),
        dist=np.array([int(r["dist_cm"]) for r in rows]),
        gates=np.array([[int(r[f"g{i}"]) for i in range(GATES)] for r in rows], dtype=float))


def load() -> list[Capture]:
    caps = [read_capture(BENCH_DIR / f"{c}.csv", "banc", c) for c in CLASSES]
    caps += [read_capture(p, "terrain") for p in sorted(FIELD_DIR.glob(f"*_{FIELD_TAG}_*.csv"))]
    return caps


# --- Réplique exacte de src/core/tinyml_classifier.cpp (arbre embarqué actuel) ---------
def embedded_tree(dist: int, g: np.ndarray) -> str:
    if dist <= 104:
        if g[3] <= 292:
            return "static" if dist <= 88 else "dynamic"
        return "dynamic"
    return "absent" if g[2] <= 6752 else "dynamic"


def db(x: float) -> float:
    return 10.0 * np.log10(max(x, 1.0))


def near_field_table(caps: list[Capture]) -> list[dict]:
    """Énergie médiane des portes 0-1 vs portes 2-15, et contraste présence/absence par porte."""
    out = []
    for cap in caps:
        med = np.median(cap.gates, axis=0)
        rest = float(np.median(med[2:]))
        cv = np.std(cap.gates, axis=0) / np.maximum(np.mean(cap.gates, axis=0), 1.0)
        out.append({"capture": cap.name, "session": cap.session, "label": cap.label,
                    "distance": cap.distance, "frames": len(cap.dist),
                    "dist_p50": int(np.median(cap.dist[cap.state != 0])) if np.any(cap.state) else None,
                    "g0": float(med[0]), "g1": float(med[1]), "g2_15": rest,
                    "g0_over_rest_db": db(med[0]) - db(rest), "g1_over_rest_db": db(med[1]) - db(rest),
                    "cv_g0": float(cv[0]), "cv_g1": float(cv[1]),
                    "median_gates": med.tolist()})
    return out


def contrast_table(caps: list[Capture]) -> dict:
    """Contraste (dB) médiane présence / médiane pièce vide, par porte, même session."""
    res = {}
    for session in ("banc", "terrain"):
        absent = next(c for c in caps if c.session == session and c.label == "absent")
        base = np.median(absent.gates, axis=0)
        for cap in caps:
            if cap.session != session or cap.label == "absent":
                continue
            med = np.median(cap.gates, axis=0)
            res[cap.name] = [db(m) - db(b) for m, b in zip(med, base)]
    return res


@dataclass
class Frames:
    X_dist: np.ndarray
    X_gates: np.ndarray
    X_rel: np.ndarray
    y: np.ndarray
    group: np.ndarray
    capture: np.ndarray


def build_frames(caps: list[Capture]) -> Frames:
    """Trames évaluables (état ≠ 0, hors calibration) + ligne de base par session."""
    baselines, eval_from = {}, {}
    for cap in caps:
        if cap.label == "absent":
            n_cal = int(round(len(cap.dist) * CALIB_FRACTION))
            baselines[cap.session] = np.median(cap.gates[:n_cal], axis=0)
            eval_from[cap.name] = n_cal
    cols = {k: [] for k in ("dist", "gates", "rel", "y", "group", "capture")}
    for cap in caps:
        start = eval_from.get(cap.name, 0)
        idx = np.arange(start, len(cap.dist))
        idx = idx[cap.state[idx] != 0]
        if cap.session == "banc":
            groups = np.full(len(idx), "banc", dtype=object)
        elif cap.label == "absent":
            half = len(idx) // 2
            groups = np.array(["terrain_proche"] * half + ["terrain_loin"] * (len(idx) - half), dtype=object)
        else:
            groups = np.full(len(idx), "terrain_proche" if int(cap.distance) < 100 else "terrain_loin",
                             dtype=object)
        base = baselines[cap.session]
        cols["dist"].append(cap.dist[idx, None].astype(float))
        cols["gates"].append(cap.gates[idx])
        cols["rel"].append(np.log2((cap.gates[idx] + 1.0) / (base + 1.0)))
        cols["y"].append(np.full(len(idx), cap.label, dtype=object))
        cols["group"].append(groups)
        cols["capture"].append(np.full(len(idx), cap.name, dtype=object))
    cat = {k: np.concatenate(v) for k, v in cols.items()}
    return Frames(cat["dist"], cat["gates"], cat["rel"], cat["y"].astype(str),
                  cat["group"].astype(str), cat["capture"].astype(str))


def feature_sets(f: Frames) -> dict[str, np.ndarray]:
    return {
        "A · dist_cm + 16 portes (modèle actuel)": np.hstack([f.X_dist, f.X_gates]),
        "B · dist_cm seul": f.X_dist,
        "C · 16 portes brutes": f.X_gates,
        "D · 16 portes − ligne de base absent": f.X_rel,
        "E · portes 2-15 − ligne de base (sans champ proche)": f.X_rel[:, 2:],
    }


def chrono_folds(f: Frames, k: int = 5) -> np.ndarray:
    """Protocole historique : bloc chronologique k de chaque capture = pli k."""
    folds = np.zeros(len(f.y), dtype=int)
    for name in np.unique(f.capture):
        idx = np.where(f.capture == name)[0]
        for fold, block in enumerate(np.array_split(idx, k)):
            folds[block] = fold
    return folds


def scores(y: np.ndarray, pred: np.ndarray) -> dict:
    from sklearn.metrics import confusion_matrix, f1_score
    present = y != "absent"
    return {
        "n": int(len(y)),
        "accuracy": float(np.mean(y == pred)),
        "macro_f1": float(f1_score(y, pred, labels=list(CLASSES), average="macro", zero_division=0)),
        "presence_recall": float(np.mean(pred[present] != "absent")),   # victimes non manquées
        "absent_specificity": float(np.mean(pred[~present] == "absent")),
        "confusion": confusion_matrix(y, pred, labels=list(CLASSES)).tolist(),
    }


def run_cv(X: np.ndarray, f: Frames, scheme: str, model: str) -> dict:
    from sklearn.ensemble import RandomForestClassifier
    from sklearn.tree import DecisionTreeClassifier

    def make():
        if model == "tree":
            return DecisionTreeClassifier(max_depth=TINYML_DEPTH, random_state=SEED)
        return RandomForestClassifier(n_estimators=64, max_depth=6, random_state=SEED)

    if scheme == "chrono":
        folds = chrono_folds(f)
        splits = [(folds != k, folds == k) for k in np.unique(folds)]
    elif scheme == "banc_vers_terrain":
        splits = [(f.group == "banc", f.group != "banc")]
    elif scheme == "distance_croisee":
        field = f.group != "banc"
        splits = [(f.group == "terrain_proche", f.group == "terrain_loin"),
                  (f.group == "terrain_loin", f.group == "terrain_proche")]
        splits = [(tr & field, te & field) for tr, te in splits]
    elif scheme == "logo":
        splits = [(f.group != g, f.group == g) for g in np.unique(f.group)]
    else:
        raise ValueError(scheme)
    pred = np.full(len(f.y), "", dtype=object)
    test_mask = np.zeros(len(f.y), dtype=bool)
    for train, test in splits:
        clf = make().fit(X[train], f.y[train])
        pred[test] = clf.predict(X[test])
        test_mask |= test
    return scores(f.y[test_mask], pred[test_mask].astype(str))


def md_confusion(conf: list[list[int]]) -> str:
    lines = ["| réel ↓ / prédit → | absent | static | dynamic |", "|---|---:|---:|---:|"]
    for label, row in zip(CLASSES, conf):
        lines.append(f"| **{label}** | " + " | ".join(str(v) for v in row) + " |")
    return "\n".join(lines)


def main() -> int:
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    caps = load()
    results: dict = {"captures": [], "near_field": near_field_table(caps),
                     "contrast_db": contrast_table(caps)}

    print("## 1. Champ proche\n")
    print("| capture | session | classe | consigne | trames | dist p50 | g0 | g1 | méd. g2-15 | g0/reste dB | g1/reste dB |")
    print("|---|---|---|---|---:|---:|---:|---:|---:|---:|---:|")
    for r in results["near_field"]:
        print(f"| {r['capture']} | {r['session']} | {r['label']} | {r['distance']} | {r['frames']} | "
              f"{r['dist_p50']} | {r['g0']:.0f} | {r['g1']:.0f} | {r['g2_15']:.0f} | "
              f"{r['g0_over_rest_db']:+.1f} | {r['g1_over_rest_db']:+.1f} |")
    print("\n### Contraste présence / pièce vide par porte (dB, même session)\n")
    print("| capture | " + " | ".join(f"g{i}" for i in range(8)) + " |")
    print("|---|" + "---:|" * 8)
    for name, row in results["contrast_db"].items():
        print(f"| {name} | " + " | ".join(f"{v:+.1f}" for v in row[:8]) + " |")

    # Arbre embarqué, trame par trame, avec le filtrage d'état du firmware.
    print("\n## 2. Arbre embarqué actuel (réplique) — trames état ≠ 0\n")
    emb = {}
    for session in ("banc", "terrain"):
        ys, ps = [], []
        for cap in caps:
            if cap.session != session:
                continue
            m = cap.state != 0
            preds = [embedded_tree(int(d), g) for d, g in zip(cap.dist[m], cap.gates[m])]
            ys += [cap.label] * int(m.sum())
            ps += preds
            per = {c: preds.count(c) for c in CLASSES}
            results["captures"].append({"capture": cap.name, "session": session, "label": cap.label,
                                        "distance": cap.distance, "frames_state0": int((~m).sum()),
                                        "embedded_pred": per})
            print(f"- {session} {cap.label:<8} consigne={cap.distance:>4} → {per}  (état 0 ignorées : {int((~m).sum())})")
        emb[session] = scores(np.array(ys), np.array(ps))
        print(f"\n**{session}** — exactitude {emb[session]['accuracy']:.1%}, macro-F1 {emb[session]['macro_f1']:.2f}, "
              f"rappel présence {emb[session]['presence_recall']:.1%}\n")
        print(md_confusion(emb[session]["confusion"]) + "\n")
    results["embedded"] = emb

    frames = build_frames(caps)
    print(f"## 3. Validations croisées ({len(frames.y)} trames évaluables)\n")
    schemes = ("chrono", "banc_vers_terrain", "distance_croisee", "logo")
    results["cv"] = {}
    for model in ("tree", "rf"):
        print(f"### Modèle : {'arbre profondeur 3 (TinyML)' if model == 'tree' else 'RandomForest 64 arbres (Station)'}\n")
        print("| variables | " + " | ".join(schemes) + " |")
        print("|---|" + "---|" * len(schemes))
        for name, X in feature_sets(frames).items():
            cells = []
            for scheme in schemes:
                s = run_cv(X, frames, scheme, model)
                results["cv"][f"{model}|{name}|{scheme}"] = s
                cells.append(f"F1 {s['macro_f1']:.2f} · prés. {s['presence_recall']:.0%} · abs. {s['absent_specificity']:.0%}")
            print(f"| {name} | " + " | ".join(cells) + " |")
        print()

    for key in ("tree|A · dist_cm + 16 portes (modèle actuel)|logo",
                "tree|D · 16 portes − ligne de base absent|logo",
                "tree|E · portes 2-15 − ligne de base (sans champ proche)|logo"):
        print(f"### Matrice — {key}\n")
        print(md_confusion(results["cv"][key]["confusion"]) + "\n")

    OUT_JSON.parent.mkdir(parents=True, exist_ok=True)
    OUT_JSON.write_text(json.dumps(results, ensure_ascii=False, indent=1), encoding="utf-8")
    print(f"Résultats bruts → {OUT_JSON}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
