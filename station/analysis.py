"""Analysons dans le temps les Trames d'alerte reçues par la Station.

Les trames LoRa ne transportent ni les énergies des portes radar ni les instants exacts
des coups : nous travaillons donc sur la suite des trames elle-même. L'analyse est une
copie isolée du flux Série : elle n'influence jamais la télémétrie, les alertes ni la voix.

Indicateurs par Sonde (`node_id`), sur une fenêtre glissante de l'horloge de la Sonde :
  * trames manquantes déduites des trous de `seq` (radio ou file LoRa de la Sonde) ;
  * part du temps en état confirmé et part du temps où la Sonde bougeait (IMU) ;
  * tendance de la distance radar (régression linéaire, cm/s) ;
  * épisodes de frappe (`flags & 0x08`) et leur régularité.

Usage hors ligne : python station/analysis.py data/sessions/<journal>.jsonl
"""

from __future__ import annotations

import argparse
from collections import deque
import csv
from dataclasses import dataclass, field
from datetime import datetime
import json
from pathlib import Path
from statistics import fmean, pstdev
import sys
import time
from typing import IO

from alert_frame import (
    DIST_UNKNOWN, AlertClass, AlertFrameType, AlertFrameV2, AlertState, validate_alert_frame,
)


WINDOW_MS = 30_000
TREND_WINDOW_MS = 10_000
SEQ_MODULO = 0x10000
SEQ_MAX_GAP = 1000            # au-delà : redémarrage de la Sonde ou trame étrangère
KNOCK_MERGE_MS = 700          # trames marquées consécutives = un seul épisode de frappe
KNOCK_MIN_EPISODES = 3
KNOCK_MIN_PERIOD_MS = 800
KNOCK_MAX_PERIOD_MS = 10_000
KNOCK_MAX_CV = 0.35           # coefficient de variation maximal des intervalles réguliers
TREND_MIN_POINTS = 4
TREND_STABLE_CM_S = 5.0
FLAG_IMU_STABLE = 0x01
FLAG_PIEZO_SHOCK = 0x08


@dataclass
class _Sample:
    uptime_ms: int
    confirmed: bool
    imu_stable: bool
    dist_cm: int | None
    ble_count: int | None


@dataclass
class _NodeState:
    last_seq: int | None = None
    last_uptime_ms: int | None = None
    last_seen_s: float = 0.0
    received: int = 0
    missing: int = 0
    duplicates: int = 0
    reboots: int = 0
    samples: deque[_Sample] = field(default_factory=deque)
    knock_episodes: deque[int] = field(default_factory=deque)
    last_knock_ms: int | None = None

    def restart(self) -> None:
        self.samples.clear()
        self.knock_episodes.clear()
        self.last_knock_ms = None
        self.last_seq = None


class SessionAnalyzer:
    """Indicateurs temporels par Sonde, calculés à partir des trames décodées."""

    def __init__(self, clock=time.monotonic) -> None:
        self.clock = clock
        self.nodes: dict[int, _NodeState] = {}

    def observe(self, frame: AlertFrameV2, *, rf_available: bool = True) -> None:
        node = self.nodes.setdefault(frame.node_id, _NodeState())
        now_ms = frame.uptime_ms
        if node.last_uptime_ms is not None and now_ms < node.last_uptime_ms:
            node.reboots += 1
            node.restart()
        node.last_uptime_ms = now_ms
        node.last_seen_s = self.clock()

        if node.last_seq is not None:
            gap = (frame.seq - node.last_seq) % SEQ_MODULO
            if gap == 0:
                node.duplicates += 1
                return
            if gap <= SEQ_MAX_GAP:
                node.missing += gap - 1
            else:
                node.restart()
        node.last_seq = frame.seq
        node.received += 1

        dist = None if frame.dist_cm == DIST_UNKNOWN else frame.dist_cm
        node.samples.append(_Sample(
            now_ms, frame.tinyml_state == AlertState.CONFIRMED,
            bool(frame.flags & FLAG_IMU_STABLE), dist, frame.ble_count if rf_available else None,
        ))
        if frame.flags & FLAG_PIEZO_SHOCK:
            if node.last_knock_ms is None or now_ms - node.last_knock_ms > KNOCK_MERGE_MS:
                node.knock_episodes.append(now_ms)
            node.last_knock_ms = now_ms

        horizon = now_ms - WINDOW_MS
        while node.samples and node.samples[0].uptime_ms < horizon:
            node.samples.popleft()
        while node.knock_episodes and node.knock_episodes[0] < horizon:
            node.knock_episodes.popleft()

    def snapshot(self) -> list[dict]:
        now_s = self.clock()
        return [self._node_snapshot(node_id, node, now_s)
                for node_id, node in sorted(self.nodes.items())]

    @staticmethod
    def _node_snapshot(node_id: int, node: _NodeState, now_s: float) -> dict:
        samples = list(node.samples)
        expected = node.received + node.missing
        count = len(samples)
        slope = _distance_slope(samples)
        trend = "inconnue"
        if slope is not None:
            trend = ("stable" if abs(slope) < TREND_STABLE_CM_S
                     else "rapprochement" if slope < 0 else "éloignement")
        period_s, regular = _knock_rhythm(list(node.knock_episodes))
        return {
            "node_id": node_id,
            "frames": node.received,
            "missing": node.missing,
            "loss_pct": round(100 * node.missing / expected, 1) if expected else 0.0,
            "duplicates": node.duplicates,
            "reboots": node.reboots,
            "last_age_s": round(now_s - node.last_seen_s, 1),
            "window_s": WINDOW_MS // 1000,
            "ble_count": samples[-1].ble_count if samples else None,
            "ble_peak": max((s.ble_count for s in samples if s.ble_count is not None), default=None),
            "confirmed_pct": round(100 * sum(s.confirmed for s in samples) / count) if count else 0,
            "imu_moving_pct": round(100 * sum(not s.imu_stable for s in samples) / count) if count else 0,
            "dist_trend": trend,
            "dist_slope_cm_s": None if slope is None else round(slope, 1),
            "knock_episodes": len(node.knock_episodes),
            "knock_regular": regular,
            "knock_period_s": period_s,
        }


def _distance_slope(samples: list[_Sample]) -> float | None:
    if not samples:
        return None
    horizon = samples[-1].uptime_ms - TREND_WINDOW_MS
    points = [(s.uptime_ms / 1000, s.dist_cm) for s in samples
              if s.dist_cm is not None and s.uptime_ms >= horizon]
    if len(points) < TREND_MIN_POINTS:
        return None
    mean_t = fmean(t for t, _ in points)
    mean_d = fmean(d for _, d in points)
    spread = sum((t - mean_t) ** 2 for t, _ in points)
    if spread == 0:
        return None
    return sum((t - mean_t) * (d - mean_d) for t, d in points) / spread


def _knock_rhythm(episodes: list[int]) -> tuple[float | None, bool]:
    if len(episodes) < KNOCK_MIN_EPISODES:
        return None, False
    intervals = [b - a for a, b in zip(episodes, episodes[1:])]
    mean = fmean(intervals)
    regular = (KNOCK_MIN_PERIOD_MS <= mean <= KNOCK_MAX_PERIOD_MS
               and pstdev(intervals) / mean <= KNOCK_MAX_CV)
    return round(mean / 1000, 1), regular


def describe(snapshot: dict) -> str:
    """Résumé d'une ligne, en français, pour la console de la Station."""
    parts = [
        f"Sonde {snapshot['node_id']}",
        f"{snapshot['frames']} trames",
        f"manquantes {snapshot['loss_pct']:.1f} %".replace(".", ","),
        f"confirmé {snapshot['confirmed_pct']} %",
        f"Sonde en mouvement {snapshot['imu_moving_pct']} %",
        f"distance {snapshot['dist_trend']}",
    ]
    if snapshot["knock_regular"]:
        period = f"{snapshot['knock_period_s']:.1f}".replace(".", ",")
        parts.append(f"frappes régulières ~{period} s")
    elif snapshot["knock_episodes"]:
        parts.append(f"{snapshot['knock_episodes']} épisodes de frappe")
    if snapshot["last_age_s"] > 6:
        parts.append(f"silence {snapshot['last_age_s']:.0f} s")
    return "Analyse · " + " · ".join(parts)


class SessionJournal:
    """Journal JSONL d'une session Série : une ligne par trame et par synthèse."""

    def __init__(self, directory: Path, started: datetime | None = None) -> None:
        stamp = (started or datetime.now()).strftime("%Y%m%d-%H%M%S")
        directory.mkdir(parents=True, exist_ok=True)
        self.path = directory / f"session_{stamp}.jsonl"
        self._file: IO[str] = self.path.open("a", encoding="utf-8", buffering=1)

    def write(self, kind: str, data: dict) -> None:
        line = {"t_ms": time.time_ns() // 1_000_000, "kind": kind, "data": data}
        self._file.write(json.dumps(line, ensure_ascii=False) + "\n")

    def close(self) -> None:
        self._file.close()


def replay_journal(path: Path) -> SessionAnalyzer:
    """Recalculons les indicateurs d'un journal, sans horloge temps réel."""
    last_t = 0.0
    analyzer = SessionAnalyzer(clock=lambda: last_t)
    with path.open(encoding="utf-8") as source:
        for number, raw in enumerate(source, 1):
            try:
                line = json.loads(raw)
                if line.get("kind") != "frame":
                    continue
                data = line["data"]
                last_t = line["t_ms"] / 1000
                analyzer.observe(AlertFrameV2(
                    seq=data["seq"], uptime_ms=data["uptime_ms"],
                    dist_cm=DIST_UNKNOWN if data["dist_cm"] is None else data["dist_cm"],
                    tinyml_state=AlertState[data["state"].upper()],
                    flags=data["flags"], node_id=data["node_id"], ble_count=data.get("ble_count") or 0,
                ), rf_available=data.get("ble_count") is not None)
            except (ValueError, KeyError, TypeError) as error:
                raise ValueError(f"{path.name}, ligne {number} — {error}") from error
    return analyzer


def replay_simulated_csv(path: Path) -> SessionAnalyzer:
    """Rejouons des Trames d'alerte simulées, avec leurs instants de réception."""
    last_ms = 0
    analyzer = SessionAnalyzer(clock=lambda: last_ms / 1000)
    with path.open(encoding="utf-8", newline="") as source:
        rows = csv.DictReader(source, strict=True)
        for row in rows:
            try:
                received_ms = int(row["t_ms"])
                if received_ms < last_ms:
                    raise ValueError("t_ms doit être croissant")
                frame = AlertFrameV2(
                    type=AlertFrameType[row["type"].upper()],
                    seq=int(row["seq"]), uptime_ms=int(row["uptime_ms"]),
                    dist_cm=int(row["dist_cm"]) if row["dist_cm"] else DIST_UNKNOWN,
                    piezo_shock=int(row["piezo_shock"]),
                    tinyml_class=AlertClass[row["tinyml_class"].upper()],
                    tinyml_state=AlertState[row["tinyml_state"].upper()],
                    confidence_pct=int(row["confidence_pct"]), flags=int(row["flags"], 0),
                    radar_state=int(row["radar_state"]), ble_count=int(row["ble_count"]),
                    node_id=int(row["node_id"]),
                )
                validate_alert_frame(frame)
                last_ms = received_ms
                analyzer.observe(frame)
            except (ValueError, KeyError, TypeError, AttributeError) as error:
                raise ValueError(f"{path.name}, ligne {rows.line_num} — {error}") from error
    return analyzer


def main() -> None:
    parser = argparse.ArgumentParser(description="Rapport d'une session Série de la Station")
    parser.add_argument("source", type=Path, help="journal JSONL ou scénario CSV simulé")
    parser.add_argument("--simulated-csv", action="store_true",
                        help="rejoue un scénario logiciel de data/simulated")
    args = parser.parse_args()
    replay = replay_simulated_csv if args.simulated_csv else replay_journal
    try:
        analyzer = replay(args.source)
    except (OSError, ValueError, csv.Error) as error:
        parser.exit(1, f"Analyse — {error}\n")
    snapshots = analyzer.snapshot()
    if not snapshots:
        print("Aucune Trame d'alerte dans ce journal.")
    for snapshot in snapshots:
        print(describe(snapshot))
        print(json.dumps(snapshot, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    main()
