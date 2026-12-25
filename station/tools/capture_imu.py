"""Capture de l'IMU à 100 Hz par l'USB, pour concevoir le critère « Sonde en main ».

La Sonde doit tourner avec le firmware `probe_diag`. Nous envoyons « DIAG:IMU=1 » : elle
répond par une ligne « #IMU100 … », puis par une ligne CSV pour chaque relevé de l'IMU.
« DIAG:IMU=0 » part toujours à la fin, même après Ctrl+C ou une erreur. Si le terminal est
fermé brutalement, la Sonde reste en capture : relancer l'outil ou la rebrancher.

Colonnes ajoutées par l'outil : `scenario`, puis `consigne` (ce que l'opérateur doit faire à cet
instant ; compter son temps de réaction après chaque bip). Colonnes de la Sonde :
  n          compteur d'échantillons : un trou = une ligne perdue, donc un écart L1 inconnu
  t_ms       horodatage donné au moteur
  ax,ay,az   accélération en mg entiers, telle que le moteur la reçoit
  gx,gy,gz   gyroscope brut, 131 par °/s
  pz,clip    crête et écrêtage de la fenêtre piézo de 32 ms terminée depuis la ligne
             précédente, sinon vides
  imu        verdict du moteur : 0 indisponible, 1 mouvement, 2 stable

Exemples :
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\capture_imu.py COM7 --scenario repos_table
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\capture_imu.py COM7 --scenario doubles_coups
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\capture_imu.py COM7 --scenario en_main_immobile --note "coudes posés"
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\capture_imu.py --bilan
"""

from __future__ import annotations

import argparse
import csv
import glob
import math
import re
import statistics
import sys
import threading
import time
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from check_probe import BAUD, beep  # noqa: E402  (ajoute aussi station/ au chemin d'import)
from alert_frame import AlertFrameStream  # noqa: E402

DEFAULT_OUT_DIR = Path(__file__).resolve().parents[2] / "data" / "sessions"  # ignoré par Git
COLUMNS = ("n", "t_ms", "ax", "ay", "az", "gx", "gy", "gz", "pz", "clip", "imu")
CSV_HEADER = ("scenario", "consigne", *COLUMNS)
HEADER = "#IMU100 " + ",".join(COLUMNS)  # kImuCsvHeader (src/diag_text.h)
ROW_RE = re.compile(r"\d+,\d+(?:,-?\d+){6},(?:\d+,[01]|,),[012]")
START = b"\nDIAG:IMU=1\n"  # LF initial : termine une éventuelle ligne commencée
STOP = b"\nDIAG:IMU=0\n"

MOTION_MG = 80       # ProbeEngineConfig::imu_motion_threshold_mg (src/core/probe_engine.h)
IMU_STALE_MS = 1000  # ProbeEngineConfig::imu_stale_ms
GYRO_LSB_PER_DPS = 131.0
MEAN_SAMPLES = 50    # moyenne glissante de l'écart L1 : ~500 ms à 100 Hz

HEADER_TIMEOUT_S = 4.0  # plus de 2 s : `probe` émet au moins une Trame d'alerte toutes les 2 s
RETRY_S = 1.0
SILENCE_S = 2.0


@dataclass(frozen=True)
class Phase:
    label: str            # colonne `consigne`
    duration_ms: int = 0  # 0 : jusqu'à la fin de la capture
    order: str = ""       # affiché avec un bip à chaque entrée dans la phase, sauf au départ
    cue: str = "go"       # « long » : la consigne change, regarder l'écran


# Les phases se répètent en boucle jusqu'à la fin de la capture.
SCENARIOS: dict[str, tuple[str, tuple[Phase, ...]]] = {
    "repos_table": (
        "Sonde posée. Personne ne la touche, ni la table.",
        (Phase("repos"),)),
    "frappes_table": (
        "Sonde posée. À chaque bip : UN coup sur la table à 20-25 cm, puis mains levées.",
        (Phase("calme", 1500), Phase("frappe", 1500, "UN coup sur la table"))),
    "doubles_coups": (  # 60 s : 9 doubles coups, et 8 s en main avec des chocs
        "Sonde posée. À chaque bip : DEUX coups, comme en démonstration. Bip long : nouvelle consigne.",
        (Phase("calme", 1000),
         *[Phase("double", 5000, "DEUX coups sur la table")] * 4,
         Phase("double_appui", 5000, "DEUX coups, l'autre main appuyée sur la table", "long"),
         *[Phase("double_appui", 5000, "DEUX coups, l'autre main appuyée sur la table")] * 3,
         Phase("en_main", 8000, "prends la Sonde en main, donne-lui 3 ou 4 petits chocs", "long"),
         Phase("reposee", 5000, "repose la Sonde et lâche-la", "long"),
         Phase("double", 6000, "DEUX derniers coups sur la table", "long"))),
    "en_main_immobile": (
        "Sonde en main, aussi immobile que possible jusqu'au double bip.",
        (Phase("en_main"),)),
    "soulevement_repose": (
        "Sonde posée au départ. Au bip : soulève-la. Au bip suivant : repose-la et lâche-la.",
        (Phase("posee", 5000, "repose la Sonde et lâche-la"),
         Phase("soulevee", 5000, "soulève la Sonde et garde-la en l'air"))),
}


class NoCapture(Exception):
    """La Sonde n'est pas entrée en mode capture ; le message dit pourquoi."""


class LineReader:
    """Découpe le flux USB en lignes complètes."""

    def __init__(self) -> None:
        self._rest = b""

    def feed(self, chunk: bytes) -> list[str]:
        *lines, self._rest = (self._rest + chunk).split(b"\n")
        return [line.decode("ascii", "replace").strip() for line in lines]


def phase_at(phases: tuple[Phase, ...], elapsed_ms: int) -> tuple[int, Phase]:
    """Phase en cours et son rang depuis le départ."""
    cycle_ms = sum(p.duration_ms for p in phases)
    if not cycle_ms:
        return 0, phases[0]
    turns, left = divmod(elapsed_ms, cycle_ms)
    rank = turns * len(phases)
    for phase in phases[:-1]:
        if left < phase.duration_ms:
            return rank, phase
        left -= phase.duration_ms
        rank += 1
    return rank, phases[-1]


def make_row(scenario: str, label: str, fields: list[str]) -> dict:
    return {"scenario": scenario, "consigne": label,
            **{name: int(v) if v else None for name, v in zip(COLUMNS, fields, strict=True)}}


# --- Liaison avec la Sonde -----------------------------------------------------------


def explain_missing_header(seen: bytes, port: str) -> str:
    """Pourquoi aucune ligne #IMU100 n'est arrivée, d'après ce que le port envoie."""
    text = "aucune ligne #IMU100 reçue après DIAG:IMU=1.\n"
    flash = f"pio run -e probe_diag -t upload --upload-port {port}"
    if AlertFrameStream().feed(seen):
        return (text + f"{port} envoie des Trames d'alerte binaires : la Sonde tourne encore sous "
                f"`probe` au lieu de `probe_diag` (ou c'est le port de la Passerelle).\n"
                f"Flasher d'abord : {flash}")
    if b"[DIAG t=" in seen:
        return (text + "La Sonde tourne sous `probe_diag`, mais dans une version sans capture IMU.\n"
                f"Reflasher la version actuelle : {flash}")
    if seen:
        return text + f"{port} envoie des données inconnues : vérifier le port et le firmware."
    return text + (f"{port} n'envoie rien : mauvais port, Sonde bloquée au démarrage, ou "
                   "`probe_rawradar` avec un radar muet.")


def start_stream(ser, port: str) -> LineReader:
    """Active la capture et attend l'en-tête ; lève NoCapture sinon."""
    reader = LineReader()
    seen = bytearray()
    ser.reset_input_buffer()
    now = time.monotonic()
    deadline, next_try = now + HEADER_TIMEOUT_S, now
    while now < deadline:
        if now >= next_try:
            ser.write(START)
            next_try = now + RETRY_S
        chunk = ser.read(256)
        seen += chunk
        if HEADER in reader.feed(chunk):
            return reader
        now = time.monotonic()
    raise NoCapture(explain_missing_header(bytes(seen), port))


def stop_stream(ser) -> None:
    """Rend la Sonde à ses lignes [DIAG], quoi qu'il soit arrivé avant."""
    try:
        ser.write(STOP)
        ser.flush()
    except OSError:  # serial.SerialException en hérite : Sonde débranchée, donc redémarrée
        print("DIAG:IMU=0 non envoyé : port série perdu.")


def countdown(ser, reader: LineReader, seconds: int) -> None:
    """Laisse l'opérateur se placer ; les lignes reçues pendant ce temps sont jetées."""
    for left in range(seconds, 0, -1):
        print(f"  départ dans {left}...")
        end = time.monotonic() + 1.0
        while time.monotonic() < end:
            reader.feed(ser.read(4096))


def cue(kind: str) -> None:
    """Bip dans un fil séparé : la lecture du port ne s'arrête pas."""
    threading.Thread(target=beep, args=(kind,), daemon=True).start()


def record(ser, reader: LineReader, scenario: str, duration_ms: int, rows: list[dict]) -> str:
    """Remplit `rows` (conservée après Ctrl+C). Renvoie "" ou la raison d'un arrêt anticipé.

    La durée et les consignes suivent l'horloge de la Sonde (t_ms), pas celle du PC.
    """
    phases = SCENARIOS[scenario][1]
    start_ms, rank, next_report = None, 0, 10
    last_rx = time.monotonic()
    while True:
        for line in reader.feed(ser.read(ser.in_waiting or 1)):
            if not ROW_RE.fullmatch(line):
                continue
            last_rx = time.monotonic()
            fields = line.split(",")
            t_ms = int(fields[1])
            start_ms = t_ms if start_ms is None else start_ms
            elapsed = t_ms - start_ms
            if elapsed >= duration_ms:
                return ""
            new_rank, phase = phase_at(phases, elapsed)
            if new_rank != rank and phase.order:
                cue(phase.cue)
                print(f"  {elapsed / 1000:5.1f} s  BIP{' LONG' * (phase.cue == 'long')} : {phase.order}")
            rank = new_rank
            rows.append(make_row(scenario, phase.label, fields))
            if elapsed >= next_report * 1000:
                print(f"  {next_report} s sur {duration_ms / 1000:g}")
                next_report += 10
        if time.monotonic() - last_rx > SILENCE_S:
            return ("plus aucun échantillon" if rows else
                    "aucun échantillon : MPU-6050 muet ?") + f" depuis {SILENCE_S:g} s"


# --- Fichiers et mesures ---------------------------------------------------------------


def write_capture(path: Path, metadata: dict[str, object], rows: list[dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("x", encoding="utf-8", newline="") as sink:  # « x » : n'écrase jamais
        for key, value in metadata.items():
            sink.write(f"# {key}={' '.join(str(value).split())}\n")
        writer = csv.DictWriter(sink, CSV_HEADER, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def read_capture(path: Path) -> list[dict]:
    with path.open(encoding="utf-8", newline="") as source:
        reader = csv.DictReader(line for line in source if not line.startswith("#"))
        return [make_row(r["scenario"], r["consigne"], [r[c] for c in COLUMNS]) for r in reader]


def lost_between(prev: dict, cur: dict) -> int:
    return ((cur["n"] - prev["n"]) & 0xFFFF) - 1  # n est un compteur de 16 bits


def l1_deltas(rows: list[dict]) -> list[int]:
    """Écarts calculés comme ProbeEngine::feedImuAccel : |Δax| + |Δay| + |Δaz| en mg.

    Entre deux échantillons consécutifs, sans division par le temps écoulé. Aucun écart
    après une ligne perdue, ni après plus de IMU_STALE_MS de silence (le moteur repart de
    zéro). Le moteur voit un mouvement si l'écart est strictement supérieur à MOTION_MG.
    """
    return [sum(abs(cur[axis] - prev[axis]) for axis in ("ax", "ay", "az"))
            for prev, cur in zip(rows, rows[1:])
            if lost_between(prev, cur) == 0 and cur["t_ms"] - prev["t_ms"] <= IMU_STALE_MS]


def rotation_dps(rows: list[dict]) -> list[float]:
    """Vitesse de rotation en °/s, sans le décalage propre à chaque axe (médiane de la capture)."""
    centered = []
    for axis in ("gx", "gy", "gz"):
        values = [r[axis] for r in rows]
        offset = statistics.median(values)
        centered.append([v - offset for v in values])
    return [math.hypot(*xyz) / GYRO_LSB_PER_DPS for xyz in zip(*centered)]


def sliding_mean(values: list[int], size: int = MEAN_SAMPLES) -> list[float]:
    if len(values) < size:
        return [statistics.fmean(values)] if values else []
    total = sum(values[:size])
    means = [total / size]
    for old, new in zip(values, values[size:]):
        total += new - old
        means.append(total / size)
    return means


def p95(values: list) -> float:
    return sorted(values)[int(0.95 * (len(values) - 1))]


def quality(rows: list[dict]) -> dict[str, float]:
    pairs = list(zip(rows, rows[1:]))
    seconds = (rows[-1]["t_ms"] - rows[0]["t_ms"]) / 1000 or 0.01
    return {
        "samples": len(rows),
        "seconds": seconds,
        "lost": sum(lost_between(a, b) for a, b in pairs),
        "rate_hz": len(pairs) / seconds,
        "gap_max_ms": max((b["t_ms"] - a["t_ms"] for a, b in pairs), default=0),
        # Six valeurs identiques : le même échantillon du MPU-6050 lu deux fois.
        "repeats": sum(all(a[c] == b[c] for c in COLUMNS[2:8]) for a, b in pairs),
        "piezo_hz": sum(r["pz"] is not None for r in rows) / seconds,
    }


def quality_line(rows: list[dict]) -> str:
    q = quality(rows)
    return (f"Contrôle : {q['samples']} échantillons en {q['seconds']:.1f} s ({q['rate_hz']:.1f} Hz), "
            f"{q['lost']} ligne(s) perdue(s), intervalle max {q['gap_max_ms']} ms, "
            f"{q['repeats']} lecture(s) en double, {q['piezo_hz']:.1f} fenêtres piézo/s (attendu : 31)")


REPORT_HEADER = (f"{'scénario':<19}{'durée':>6}{'perdues':>9} |{'L1 méd.':>8}{'p95':>5}{'max':>6}"
                 f"{'> ' + str(MOTION_MG) + ' mg':>9} |{'moy. 500 ms':>13} |{'rotation méd.':>14}{'p95':>6}"
                 f" | {'jugée stable':>12} | fichier")


def report_line(rows: list[dict], name: str) -> str:
    q, deltas, turn = quality(rows), l1_deltas(rows) or [0], rotation_dps(rows)
    means = sliding_mean(deltas)
    over = sum(d > MOTION_MG for d in deltas) / len(deltas)
    stable = sum(r["imu"] == 2 for r in rows) / len(rows)
    return (f"{rows[0]['scenario']:<19}{q['seconds']:>4.0f} s{q['lost']:>9.0f} |"
            f"{statistics.median(deltas):>8.0f}{p95(deltas):>5.0f}{max(deltas):>6}{over:>9.1%} |"
            f"{f'{min(means):.0f} à {max(means):.0f}':>13} |"
            f"{statistics.median(turn):>9.1f} °/s{p95(turn):>6.1f} | {stable:>12.0%} | {name}")


def print_report(patterns: list[str], out_dir: Path) -> int:
    """Une ligne par capture. PowerShell ne développe pas « * » : nous le faisons ici."""
    patterns = patterns or [str(out_dir / "imu_*.csv")]
    paths = sorted({Path(p) for pattern in patterns for p in glob.glob(pattern)})
    captures = [(path, rows) for path in paths if (rows := read_capture(path))]
    if not captures:
        print(f"Aucune capture trouvée : {', '.join(patterns)}")
        return 1
    order = list(SCENARIOS)
    captures.sort(key=lambda c: (order.index(c[1][0]["scenario"]), c[0].name))
    print("Écart L1 en mg entre deux échantillons, comme le moteur ; rotation sans le décalage du gyroscope.")
    print(REPORT_HEADER)
    for path, rows in captures:
        print(report_line(rows, path.name))
    return 0


# --- Programme -------------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    for stream in (sys.stdout, sys.stderr):  # sortie redirigée sous Windows : cp1252 sinon
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description="Capture de l'IMU à 100 Hz (Sonde sous probe_diag).")
    ap.add_argument("port", nargs="?", help="port série de la Sonde, ex. COM7")
    ap.add_argument("--scenario", choices=SCENARIOS)
    ap.add_argument("--duree", type=float, default=60.0, help="durée de la capture (s)")
    ap.add_argument("--decompte", type=int, default=5, help="délai pour se placer avant le départ (s)")
    ap.add_argument("--note", default="", help='conditions, ex. "main droite, coudes posés"')
    ap.add_argument("--dossier", type=Path, default=DEFAULT_OUT_DIR, help="dossier des captures")
    ap.add_argument("--bilan", nargs="*", metavar="CSV",
                    help="comparer des captures, sans Sonde (toutes celles du dossier par défaut)")
    args = ap.parse_args(argv)
    if args.bilan is not None:
        return print_report(args.bilan, args.dossier)
    if not args.port or not args.scenario or args.duree <= 0:
        ap.error("indiquer le port, --scenario et une durée positive (ou --bilan)")

    import serial  # import tardif : --bilan fonctionne sans pyserial

    rows: list[dict] = []
    started = datetime.now()
    problem = ""
    print(f"Connexion à la Sonde sur {args.port}...")
    try:
        with serial.Serial(args.port, BAUD, timeout=0.05, write_timeout=1) as ser:
            try:
                reader = start_stream(ser, args.port)
                print(f"Capture IMU active.\n{args.scenario}, {args.duree:g} s : "
                      f"{SCENARIOS[args.scenario][0]}")
                countdown(ser, reader, args.decompte)
                started = datetime.now()
                cue("long")
                print("  C'EST PARTI")
                problem = record(ser, reader, args.scenario, round(args.duree * 1000), rows)
            finally:
                stop_stream(ser)
    except NoCapture as exc:
        print(f"ÉCHEC : {exc}")
        return 2
    except KeyboardInterrupt:
        problem = "arrêt manuel (Ctrl+C)"
    except OSError as exc:  # serial.SerialException en hérite
        problem = f"port série : {exc} (déjà ouvert ailleurs, ou Sonde débranchée ?)"

    if not rows:
        print(f"ÉCHEC : rien d'enregistré, {problem}")
        return 2
    beep("stop")
    path = args.dossier / f"imu_{args.scenario}_{started:%Y%m%d-%H%M%S}.csv"
    write_capture(path, {"scenario": args.scenario, "debut": started.isoformat(timespec="seconds"),
                         "duree_s": f"{args.duree:g}", "note": args.note,
                         "arret": problem or "complet"}, rows)
    print(quality_line(rows))
    print(f"{REPORT_HEADER}\n{report_line(rows, path.name)}")
    print(f"Enregistré : {path}")
    if problem:
        print(f"[!] Capture incomplète : {problem}")
    if quality(rows)["lost"]:
        print("[!] Des lignes manquent : capture à refaire (fermer les programmes lourds du PC).")
    return 1 if problem or quality(rows)["lost"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
