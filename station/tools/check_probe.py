"""Contrôle de santé de la Sonde par l'USB, sans reflasher.

Nous lisons les Trames d'alerte AlertFrameV2 (24 octets, 115 200 bauds) que le
firmware `probe` recopie sur l'USB, puis nous cochons chaque capteur au fil du
test : flux, IMU, radar, Écoute structurelle (piézo) et Repérage RF passif (BLE).

Phase 1 (--rest s, défaut 10) : ne pas toucher la Sonde -> bruit de fond piézo.
Phase 2 : tests manuels guidés, jusqu'à Ctrl+C ou --duration.

Exemples :
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py COM7 --csv avant_lmc.csv
"""

from __future__ import annotations

import argparse
import csv
import statistics
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from alert_frame import (  # noqa: E402  (import après sys.path)
    DIST_UNKNOWN,
    AlertClass,
    AlertFrameStream,
    AlertFrameType,
    AlertFrameV2,
    AlertState,
)

BAUD = 115200
FLAG_IMU_STABLE = 0x01
FLAG_BLE = 0x02
FLAG_RADAR_LOST = 0x04
FLAG_PIEZO_SHOCK = 0x08
PIEZO_THRESHOLD = 450      # ProbeEngineConfig::piezo_threshold (src/core/probe_engine.h)
# Étage LMC6482AIN : repos 1,59 V (~2100 comptes ADC), donc ~1750-1850 comptes de marge
# avant les rails. Au-delà, la fenêtre est probablement écrêtée et le moteur l'exclut de la
# confirmation (avertissement seulement : le firmware n'expose pas l'écrêtage dans la trame).
PIEZO_CLIP_WARN = 1750
PIEZO_NOISE_MARGIN = 2.0   # seuil / bruit max au repos : en dessous, marge jugée faible
ESPRESSIF_VID = 0x303A

RADAR_NAMES = {0: "absent", 1: "mouvement", 2: "statique", 3: "presence"}
CLASS_NAMES = {
    AlertClass.NONE: "aucune",
    AlertClass.PRESENCE: "presence",
    AlertClass.VITAL_SIGN: "signe_vital",
    AlertClass.STRUCTURAL_KNOCK: "frappe",
    AlertClass.UNKNOWN: "inconnue",
}
STATE_NAMES = {AlertState.IDLE: "Idle", AlertState.SUSPECT: "Suspect",
               AlertState.CONFIRMED: "CONFIRMED"}


@dataclass
class ProbeCheck:
    """Accumulateur indépendant du port série (testable avec des trames synthétiques)."""

    rest_s: float
    t0: float | None = None
    frames: int = 0
    alerts: int = 0
    seq_gaps: int = 0
    last_seq: int | None = None
    max_gap_s: float = 0.0
    last_t: float | None = None
    rest_piezo: list[int] = field(default_factory=list)
    test_piezo_max: int = 0
    clip_frames: int = 0
    shock_seen: bool = False
    knock_confirmed: bool = False
    imu_stable_seen: bool = False
    imu_moved_after_stable: bool = False
    imu_rest_stable: int = 0
    imu_rest_total: int = 0
    radar_lost_frames: int = 0
    radar_states: set[int] = field(default_factory=set)
    radar_dists: list[int] = field(default_factory=list)
    ble_max: int = 0
    node_ids: set[int] = field(default_factory=set)

    def in_rest(self, now: float) -> bool:
        return self.t0 is not None and (now - self.t0) < self.rest_s

    def feed(self, f: AlertFrameV2, now: float) -> None:
        if self.t0 is None:
            self.t0 = now
        if self.last_t is not None:
            self.max_gap_s = max(self.max_gap_s, now - self.last_t)
        self.last_t = now
        if self.last_seq is not None and f.seq != ((self.last_seq + 1) & 0xFFFF):
            self.seq_gaps += 1
        self.last_seq = f.seq
        self.frames += 1
        self.node_ids.add(f.node_id)
        if f.type == AlertFrameType.ALERT:
            self.alerts += 1

        stable = bool(f.flags & FLAG_IMU_STABLE)
        if self.in_rest(now):
            self.rest_piezo.append(f.piezo_shock)
            self.imu_rest_total += 1
            self.imu_rest_stable += int(stable)
        else:
            self.test_piezo_max = max(self.test_piezo_max, f.piezo_shock)
        if stable:
            self.imu_stable_seen = True
        elif self.imu_stable_seen:
            self.imu_moved_after_stable = True

        if f.piezo_shock >= PIEZO_CLIP_WARN:
            self.clip_frames += 1
        if f.flags & FLAG_PIEZO_SHOCK:
            self.shock_seen = True
        if (f.tinyml_class == AlertClass.STRUCTURAL_KNOCK
                and f.tinyml_state == AlertState.CONFIRMED):
            self.knock_confirmed = True

        if f.flags & FLAG_RADAR_LOST:
            self.radar_lost_frames += 1
        else:
            self.radar_states.add(f.radar_state)
            if f.dist_cm != DIST_UNKNOWN:
                self.radar_dists.append(f.dist_cm)
        self.ble_max = max(self.ble_max, f.ble_count)

    def report(self) -> list[tuple[bool, str]]:
        rest = self.rest_piezo
        lines: list[tuple[bool, str]] = []
        lines.append((self.frames > 0 and self.max_gap_s < 5.0,
                      f"Flux USB : {self.frames} trames (dont {self.alerts} alertes), "
                      f"{self.seq_gaps} trou(s) de séquence, silence max {self.max_gap_s:.1f} s, "
                      f"node_id={sorted(self.node_ids)}"))
        ratio = self.imu_rest_stable / self.imu_rest_total if self.imu_rest_total else 0.0
        lines.append((ratio >= 0.8 and self.imu_moved_after_stable,
                      f"IMU MPU-6050 : stable au repos {ratio:.0%}, "
                      f"mouvement détecté après repos = {'oui' if self.imu_moved_after_stable else 'non'}"))
        moving = bool(self.radar_states & {1, 2, 3})
        dist = (f"{min(self.radar_dists)}..{max(self.radar_dists)} cm"
                if self.radar_dists else "aucune")
        lines.append((self.radar_lost_frames == 0 and moving,
                      f"Radar LD2420 : {self.radar_lost_frames} trame(s) sans signal, états vus "
                      f"{[RADAR_NAMES.get(s, s) for s in sorted(self.radar_states)]}, distances {dist}"))
        if rest:
            p95 = sorted(rest)[max(0, int(len(rest) * 0.95) - 1)]
            margin = PIEZO_THRESHOLD / max(1, max(rest))
            noise = (f"repos moy={statistics.mean(rest):.0f} p95={p95} max={max(rest)} "
                     f"({len(rest)} trames), marge seuil/bruit x{margin:.1f}"
                     f"{'' if margin >= PIEZO_NOISE_MARGIN else ' (FAIBLE)'}")
            quiet = max(rest) < PIEZO_THRESHOLD
        else:
            noise, quiet = "repos non mesuré", False
        clip = (f"trames probablement écrêtées (>= {PIEZO_CLIP_WARN}) = {self.clip_frames}"
                + (" [avertissement : coups exclus de la confirmation, frapper moins fort]"
                   if self.clip_frames else ""))
        lines.append((quiet and self.shock_seen and self.knock_confirmed,
                      f"Piézo : {noise} | tapotement max={self.test_piezo_max} "
                      f"(seuil {PIEZO_THRESHOLD}) | choc={'oui' if self.shock_seen else 'non'}, "
                      f"frappe CONFIRMED={'oui' if self.knock_confirmed else 'non'}, {clip}"))
        lines.append((self.ble_max >= 1,
                      f"BLE passif : jusqu'à {self.ble_max} appareil(s) vu(s)"))
        return lines


def find_port(explicit: str | None) -> str:
    if explicit:
        return explicit
    from serial.tools import list_ports

    ports = list(list_ports.comports())
    esp = [p for p in ports if p.vid == ESPRESSIF_VID]
    if len(esp) == 1:
        return esp[0].device
    print("Port non détecté automatiquement. Ports disponibles :")
    for p in ports:
        print(f"  {p.device:<8} {p.description}")
    sys.exit("Relance avec le port en argument, par exemple : check_probe.py COM7")


def format_frame(f: AlertFrameV2) -> str:
    radar = "SANS_SIGNAL" if f.flags & FLAG_RADAR_LOST else RADAR_NAMES.get(f.radar_state, "?")
    dist = "  ---" if f.dist_cm == DIST_UNKNOWN else f"{f.dist_cm:4d}cm"
    shock = "CHOC!" if f.flags & FLAG_PIEZO_SHOCK else ""
    clip = "ECRETE?" if f.piezo_shock >= PIEZO_CLIP_WARN else ""
    imu = "stable" if f.flags & FLAG_IMU_STABLE else "MOUV/indispo"
    kind = "ALERTE" if f.type == AlertFrameType.ALERT else "hb    "
    return (f"#{f.seq:05d} {kind} | Radar {radar:<11}{dist} | Piezo {f.piezo_shock:4d} "
            f"{shock:<5}{clip:<7} | IMU {imu:<12} | BLE {f.ble_count:3d} | "
            f"{CLASS_NAMES.get(f.tinyml_class, '?')}/{STATE_NAMES.get(f.tinyml_state, '?')} "
            f"{f.confidence_pct:3d}%")


def print_instructions() -> None:
    print("\nPhase 2 - tests manuels (Ctrl+C pour terminer et afficher le bilan) :")
    print("  1. Piézo  : tapoter le disque, puis 2 coups nets (sans ECRETE?) en moins de 3 s"
          " -> CHOC! puis frappe/CONFIRMED")
    print("  2. Radar  : main ou corps devant le LD2420 entre 50 et 150 cm -> mouvement/statique + distance")
    print("  3. IMU    : soulever ou incliner la Sonde -> MOUV/indispo, puis stable une fois reposée")
    print("  4. BLE    : téléphone Bluetooth allumé à côté -> BLE >= 1 (patienter 10-15 s)\n")


def main() -> int:
    ap = argparse.ArgumentParser(description="Contrôle de santé de la Sonde par l'USB.")
    ap.add_argument("port", nargs="?", help="port série (détection auto si absent)")
    ap.add_argument("--rest", type=float, default=10.0, help="durée de la phase repos (s)")
    ap.add_argument("--duration", type=float, default=0.0, help="arrêt auto après N s (0 = Ctrl+C)")
    ap.add_argument("--csv", type=Path, help="enregistrer chaque trame (comparaison avant/après LMC6482AIN)")
    args = ap.parse_args()

    import serial

    port = find_port(args.port)
    print(f"Sonde sur {port} ({BAUD} bauds).")
    print(f"Phase 1 - REPOS : ne touche pas la Sonde ni la table pendant {args.rest:.0f} s.\n")
    check = ProbeCheck(rest_s=args.rest)
    stream = AlertFrameStream()
    writer = None
    csv_file = None
    if args.csv:
        csv_file = args.csv.open("w", newline="", encoding="utf-8")
        writer = csv.writer(csv_file)
        writer.writerow(["t_s", "phase", "seq", "type", "piezo", "flags", "radar_state",
                         "dist_cm", "ble", "class", "state", "confidence"])

    start = time.monotonic()
    last_rx = start
    phase2_announced = False
    try:
        with serial.Serial(port, BAUD, timeout=0.2) as ser:
            while True:
                now = time.monotonic()
                if args.duration and now - start >= args.duration:
                    break
                chunk = ser.read(256)
                for f in stream.feed(chunk) if chunk else []:
                    now = time.monotonic()
                    last_rx = now
                    resting = check.t0 is None or check.in_rest(now)
                    check.feed(f, now)
                    if not resting and not phase2_announced:
                        phase2_announced = True
                        print_instructions()
                    print(("[repos] " if resting else "") + format_frame(f))
                    if writer:
                        writer.writerow([f"{now - start:.2f}", "repos" if resting else "test", f.seq,
                                         int(f.type), f.piezo_shock, f.flags, f.radar_state,
                                         f.dist_cm, f.ble_count, int(f.tinyml_class),
                                         int(f.tinyml_state), f.confidence_pct])
                if now - last_rx > 5.0:
                    print("Aucune trame valide depuis 5 s : mauvais port, firmware probe_diag/"
                          "probe_rawradar flashé, ou Sonde bloquée au démarrage.")
                    last_rx = now
    except serial.SerialException as exc:
        print(f"Erreur série : {exc} (port déjà ouvert par la Station ou PlatformIO ?)")
        return 2
    except KeyboardInterrupt:
        pass
    finally:
        if csv_file:
            csv_file.close()

    print("\n================ BILAN SONDE ================")
    for ok, text in check.report():
        print(f"[{'OK' if ok else '??'}] {text}")
    print("=============================================")
    print("[??] = non observé pendant le test ou valeur anormale : refaire le geste ou vérifier le câblage.")
    if args.csv:
        print(f"Trames enregistrées dans {args.csv}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
