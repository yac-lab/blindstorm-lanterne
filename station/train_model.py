"""Évaluons et entraînons les classifieurs radar de la Station et de la Sonde."""

import csv
from pathlib import Path

from joblib import dump
import numpy as np
from sklearn.ensemble import RandomForestClassifier
from sklearn.metrics import accuracy_score, confusion_matrix, f1_score
from sklearn.model_selection import PredefinedSplit, cross_val_predict
from sklearn.tree import DecisionTreeClassifier


STATION_DIR = Path(__file__).resolve().parent
DATA_DIR = STATION_DIR.parent / "data" / "radar_bench"
MODEL_PATH = STATION_DIR / "models" / "rf_station.joblib"
CLASSES = ("absent", "static", "dynamic")
FEATURE_NAMES = ("dist_cm", *(f"g{index}" for index in range(16)))
N_FOLDS = 5
RANDOM_SEED = 42
TINYML_MAX_DEPTH = 3


def load_capture_rows(path: Path) -> list[tuple[int, tuple[int, ...]]]:
    """Lisons une capture et conservons ses mesures en ordre chronologique."""
    frames = []
    required_columns = {"ms", "has_gates", *FEATURE_NAMES}
    with path.open(encoding="utf-8-sig", newline="") as source:
        reader = csv.DictReader(source)
        missing_columns = required_columns.difference(reader.fieldnames or ())
        if missing_columns:
            raise ValueError(f"{path.name} — colonnes manquantes {sorted(missing_columns)}")

        for row in reader:
            try:
                timestamp = int(row["ms"])
                values = tuple(int(row[name]) for name in FEATURE_NAMES)
                if row["has_gates"] != "1":
                    raise ValueError("énergies des portes radar indisponibles")
                if any(not 0 <= value <= 65535 for value in values):
                    raise ValueError("mesure hors de la plage uint16_t")
            except (TypeError, ValueError) as error:
                raise ValueError(f"{path.name}, ligne {reader.line_num} — {error}") from error
            frames.append((timestamp, values))

    frames.sort(key=lambda frame: frame[0])
    return frames


def load_capture(path: Path) -> np.ndarray:
    frames = load_capture_rows(path)
    if len(frames) < N_FOLDS:
        raise ValueError(f"{path.name} — il faut au moins {N_FOLDS} trames")
    return np.asarray([values for _, values in frames], dtype=np.uint16)


def load_dataset(data_dir: Path) -> tuple[np.ndarray, np.ndarray, PredefinedSplit]:
    """Attribuons un bloc chronologique de chaque capture à chaque pli."""
    captures = []
    labels = []
    fold_ids = []
    for label in CLASSES:
        capture = load_capture(data_dir / f"{label}.csv")
        captures.append(capture)
        labels.extend([label] * len(capture))
        for fold, block in enumerate(np.array_split(capture, N_FOLDS)):
            fold_ids.extend([fold] * len(block))

    return np.concatenate(captures), np.asarray(labels), PredefinedSplit(fold_ids)


def main() -> None:
    features, labels, folds = load_dataset(DATA_DIR)
    print(f"{len(labels)} trames radar — validation par {N_FOLDS} blocs chronologiques")
    print(", ".join(f"{label}={np.count_nonzero(labels == label)}" for label in CLASSES))

    forest = RandomForestClassifier(n_estimators=32, max_depth=6, random_state=RANDOM_SEED)
    tree = DecisionTreeClassifier(max_depth=TINYML_MAX_DEPTH, random_state=RANDOM_SEED)

    forest_predictions = cross_val_predict(forest, features, labels, cv=folds)
    print(f"\nRandomForest — exactitude {accuracy_score(labels, forest_predictions):.2%}")
    print(f"Matrice de confusion (lignes réelles, colonnes prédites) — {', '.join(CLASSES)}")
    print(confusion_matrix(labels, forest_predictions, labels=CLASSES))
    for label, score in zip(CLASSES, f1_score(labels, forest_predictions, labels=CLASSES, average=None)):
        print(f"F1 {label} = {score:.4f}")

    tree_predictions = cross_val_predict(tree, features, labels, cv=folds)
    print(f"\nDecisionTree TinyML — exactitude {accuracy_score(labels, tree_predictions):.2%}")

    # Nous réentraînons les modèles sur toutes les trames après l'évaluation.
    tree.fit(features, labels)
    print(f"Arbre final — profondeur {tree.get_depth()}, "
          f"{tree.tree_.node_count} nœuds, {tree.get_n_leaves()} feuilles")
    forest.fit(features, labels)
    MODEL_PATH.parent.mkdir(parents=True, exist_ok=True)
    dump(forest, MODEL_PATH, compress=3)
    print(f"\nModèle Station enregistré dans {MODEL_PATH} ({MODEL_PATH.stat().st_size} octets)")


if __name__ == "__main__":
    main()
