"""Collectons des trames radar terrain depuis la Sonde (USB) au format data/radar_bench/.

Sources acceptées sur le port Série (détection automatique) :
  * trames binaires LD2420 en mode énergie (45 octets : F4F3F2F1 … F8F7F6F5) ;
  * lignes texte `[DIAG t=…]` de l'env `probe_diag` (sans énergies → has_gates=0).

Exemple :
  python station/tools/collect_field.py --port COM5 --label static --duration 30 \
      --env mur_beton --obstacle "mur béton 20 cm" --distance-cm 150
"""

from __future__ import annotations

import argparse
import csv
import re
import sys
import time
from datetime import datetime
from pathlib import Path
from typing import Callable, Iterable

REPO_DIR = Path(__file__).resolve().parents[2]
DEFAULT_OUT_DIR = REPO_DIR / "data" / "field_captures"
LABELS = ("absent", "static", "dynamic", "knock", "imu_shake")
GATE_COUNT = 16
CSV_COLUMNS = ("ms", "has_gates", "state", "dist_cm", "ot2", *(f"g{i}" for i in range(GATE_COUNT)))
MAX_RANGE_CM = 1200  # = bs::hw::kRadarMaxRangeCm (src/config.h).

DATA_HEADER = bytes((0xF4, 0xF3, 0xF2, 0xF1))
DATA_TAIL = bytes((0xF8, 0xF7, 0xF6, 0xF5))
ENERGY_PAYLOAD_BYTES = 1 + 2 + 2 * GATE_COUNT  # état + distance + 16 portes
MAX_PAYLOAD_BYTES = 64

DIAG_RE = re.compile(r"\[DIAG t=(\d+)\].*?LD2420 \S+ rx=\d+ o trame=\d+ o d=(\d+) cm (\w+)")
DIAG_STATES = {"absent": 0, "attente": 0, "mouvement": 1, "statique": 2, "presence": 3}


class FrameDecoder:
    """Décodeur incrémental tolérant (resynchronisation sur l'en-tête)."""

    def __init__(self, clock_ms: Callable[[], int]) -> None:
        self._buf = bytearray()
        self._clock_ms = clock_ms
        self.invalid = 0

    def feed(self, chunk: bytes) -> list[dict]:
        self._buf.extend(chunk)
        records: list[dict] = []
        while True:
            record, progressed = self._step()
            if record is not None:
                records.append(record)
            if not progressed:
                break
        # Bornons le tampon : aucune trame utile ne dépasse quelques centaines d'octets.
        if len(self._buf) > 4096:
            del self._buf[:-512]
        return records

    def _step(self) -> tuple[dict | None, bool]:
        bin_at = self._buf.find(DATA_HEADER)
        line_at = self._buf.find(b"\n")
        if line_at != -1 and (bin_at == -1 or line_at < bin_at):
            line = bytes(self._buf[: line_at + 1])
            del self._buf[: line_at + 1]
            return self._parse_diag(line.decode("utf-8", errors="replace")), True
        if bin_at == -1:
            return None, False
        if bin_at:
            del self._buf[:bin_at]
        if len(self._buf) < 6:
            return None, False
        payload_len = self._buf[4] | (self._buf[5] << 8)
        if payload_len < 3 or payload_len > MAX_PAYLOAD_BYTES:
            self.invalid += 1
            del self._buf[:1]
            return None, True
        total = 6 + payload_len + 4
        if len(self._buf) < total:
            return None, False
        frame = bytes(self._buf[:total])
        if frame[-4:] != DATA_TAIL:
            self.invalid += 1
            del self._buf[:1]
            return None, True
        del self._buf[:total]
        return self._parse_binary(frame[6:-4]), True

    def _parse_binary(self, payload: bytes) -> dict | None:
        state = payload[0]
        dist = payload[1] | (payload[2] << 8)
        if state > 2 or dist > MAX_RANGE_CM:
            self.invalid += 1
            return None
        has_gates = len(payload) == ENERGY_PAYLOAD_BYTES
        gates = [0] * GATE_COUNT
        if has_gates:
            gates = [payload[3 + 2 * i] | (payload[4 + 2 * i] << 8) for i in range(GATE_COUNT)]
        return {"ms": self._clock_ms(), "has_gates": int(has_gates), "state": state,
                "dist_cm": dist if state else 0, "ot2": 0, "gates": gates}

    @staticmethod
    def _parse_diag(line: str) -> dict | None:
        match = DIAG_RE.search(line)
        if not match:
            return None
        return {"ms": int(match.group(1)), "has_gates": 0,
                "state": DIAG_STATES.get(match.group(3), 0), "dist_cm": int(match.group(2)),
                "ot2": 0, "gates": [0] * GATE_COUNT}


def record_to_row(record: dict) -> list[int]:
    return [record["ms"], record["has_gates"], record["state"], record["dist_cm"],
            record["ot2"], *record["gates"]]


def write_capture(path: Path, metadata: dict, records: Iterable[dict]) -> int:
    """Écrivons l'en-tête de métadonnées (`# clé=valeur`) puis le CSV du banc."""
    path.parent.mkdir(parents=True, exist_ok=True)
    count = 0
    with path.open("w", encoding="utf-8", newline="") as sink:
        for key, value in metadata.items():
            sink.write(f"# {key}={value}\n")
        writer = csv.writer(sink, lineterminator="\n")
        writer.writerow(CSV_COLUMNS)
        for record in records:
            writer.writerow(record_to_row(record))
            count += 1
    return count


def capture(open_port: Callable[[], object], duration_s: float, *,
            clock: Callable[[], float] = time.monotonic,
            on_progress: Callable[[dict, int, int], None] | None = None,
            reconnect_delay_s: float = 1.0, sleep: Callable[[float], None] = time.sleep,
            records: list[dict] | None = None) -> tuple[list[dict], int]:
    """Lisons le port pendant `duration_s` en rouvrant le port après toute coupure USB."""
    start = clock()
    decoder = FrameDecoder(lambda: int((clock() - start) * 1000))
    records = [] if records is None else records  # Liste partagée : survit à Ctrl+C.
    reconnects = 0
    port = None
    while clock() - start < duration_s:
        try:
            if port is None:
                port = open_port()
            chunk = port.read(256)
        except (OSError, IOError) as error:  # serial.SerialException hérite d'IOError
            if port is not None:
                try:
                    port.close()
                except (OSError, IOError):
                    pass
            port = None
            reconnects += 1
            print(f"\n[!] port perdu ({error}) — reconnexion…", file=sys.stderr)
            sleep(reconnect_delay_s)
            continue
        for record in decoder.feed(chunk or b""):
            records.append(record)
            if on_progress:
                on_progress(record, len(records), reconnects)
    if port is not None:
        port.close()
    return records, reconnects


def print_progress(record: dict, total: int, reconnects: int) -> None:
    gates = "énergie" if record["has_gates"] else "sans portes"
    sys.stdout.write(f"\r  trames={total:5d}  d={record['dist_cm']:4d} cm  état={record['state']}  "
                     f"({gates})  reconnexions={reconnects}   ")
    sys.stdout.flush()


def ask(value: str | None, prompt: str) -> str:
    if value:
        return value
    try:
        return input(f"{prompt} : ").strip() or "non_renseigne"
    except EOFError:
        return "non_renseigne"


def main(argv: list[str] | None = None) -> int:
    for stream in (sys.stdout, sys.stderr):  # Console Windows cp1252 → UTF-8.
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(description="Collecte terrain BlindStorm (Sonde en USB).")
    parser.add_argument("--port", required=True, help="ex. COM5")
    parser.add_argument("--label", required=True, choices=LABELS)
    parser.add_argument("--duration", type=float, default=30.0, help="secondes")
    parser.add_argument("--env", required=True, help="lieu court, ex. mur_beton")
    parser.add_argument("--obstacle", help="description de l'obstacle")
    parser.add_argument("--distance-cm", help="distance approximative Sonde–cible")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR)
    parser.add_argument("--note", default="")
    args = parser.parse_args(argv)

    import serial  # Import tardif : les tests n'ont pas besoin de pyserial.

    metadata = {
        "label": args.label,
        "env": args.env,
        "obstacle": ask(args.obstacle, "Obstacle (ex. mur béton 20 cm)"),
        "distance_cm": ask(args.distance_cm, "Distance approximative (cm)"),
        "duration_s": args.duration,
        "port": args.port,
        "started": datetime.now().isoformat(timespec="seconds"),
        "note": args.note,
    }
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    out_path = args.out_dir / f"{args.label}_{args.env}_{stamp}.csv"

    print(f"Collecte « {args.label} » {args.duration:.0f} s sur {args.port} — Ctrl+C pour arrêter.")
    records: list[dict] = []
    try:
        records, reconnects = capture(
            lambda: serial.Serial(args.port, args.baud, timeout=0.1), args.duration,
            on_progress=print_progress, records=records)
    except KeyboardInterrupt:
        print("\nArrêt manuel.")
        reconnects = -1
    metadata["reconnects"] = reconnects
    with_gates = sum(r["has_gates"] for r in records)
    count = write_capture(out_path, metadata, records)
    print(f"\n{count} trames ({with_gates} avec énergies) → {out_path}")
    if count and not with_gates:
        print("[!] Aucune énergie de porte : capture inutilisable pour l'entraînement "
              "(source probe_diag ou LD2420 hors mode énergie).")
    return 0 if count else 1


if __name__ == "__main__":
    sys.exit(main())
