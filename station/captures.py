"""Chargeons les captures radar du banc, que la Station rejoue sans matériel."""

import csv
import json
from pathlib import Path


STATION_DIR = Path(__file__).resolve().parent
DATA_DIR = STATION_DIR.parent / "data" / "radar_bench"
# Confiance (%) affichée au rejeu, moyennée sur 3 s : dernier relevé du RandomForest que la
# Station chargeait jusqu'à `a9d7807`. Sur ces 571 mesures, celles de son apprentissage, il
# donnait toujours la classe de la capture : seule sa confiance est conservée.
CONFIDENCE_PATH = STATION_DIR / "replay_confidence.json"
CLASSES = ("absent", "static", "dynamic")
FEATURE_NAMES = ("dist_cm", *(f"g{index}" for index in range(16)))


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


def load_captures() -> dict[str, list[tuple[int, tuple[int, ...], int]]]:
    """Pour chaque classe : instant (ms), mesures radar et confiance (%)."""
    confidences = json.loads(CONFIDENCE_PATH.read_text(encoding="utf-8"))
    captures = {}
    for label in CLASSES:
        rows = load_capture_rows(DATA_DIR / f"{label}.csv")
        if len(rows) < 2 or rows[-1][0] <= rows[0][0]:
            raise ValueError("Chaque capture doit contenir au moins deux instants distincts")
        if len(confidences.get(label, ())) != len(rows):
            raise ValueError(f"{CONFIDENCE_PATH.name} — une confiance par mesure est attendue pour {label}")
        captures[label] = [(ms, values, confidence)
                           for (ms, values), confidence in zip(rows, confidences[label])]
    return captures
