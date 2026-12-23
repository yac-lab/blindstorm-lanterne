"""Contrôle de santé de la Sonde par l'USB, sans reflasher.

Nous lisons les Trames d'alerte AlertFrameV2 (24 octets, 115 200 bauds) que le
firmware `probe` recopie sur l'USB, puis nous cochons chaque capteur au fil du
test : flux, IMU, radar, Écoute structurelle (piézo) et Repérage RF passif (BLE).

Déroulé guidé, au rythme de l'opérateur :
  1. Le protocole complet s'affiche, puis l'outil attend Entrée aussi longtemps
     qu'il le faut : rien n'est mesuré avant.
  2. Décompte (--countdown s, défaut 5) pour éloigner les mains, puis phase REPOS
     (--rest s, défaut 10) : ne pas toucher la Sonde -> bruit de fond piézo, IMU stable.
  3. Bilan du repos, consignes de la phase 2, nouvelle attente d'Entrée et décompte.
  4. Phase 2 : tests manuels guidés, jusqu'à Ctrl+C ou --duration (durée de la phase 2),
     avec un rappel des contrôles restants toutes les 20 s.
Pendant les attentes et les décomptes, les trames reçues ne comptent que pour le flux
USB (phase « pause » dans le CSV). --no-pause enchaîne les phases sans attendre Entrée.

Exemples :
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py COM7 --csv piezo_seuil_450.csv
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py COM7 --no-pause --duration 60
"""

from __future__ import annotations

import argparse
import csv
import math
import os
import statistics
import sys
import time
from collections.abc import Callable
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
PHASE_PAUSE = "pause"      # attente d'Entrée ou décompte : seul le flux USB est suivi
PHASE_REST = "repos"
PHASE_TEST = "test"
REMINDER_S = 20.0          # rappel des contrôles restants pendant la phase 2
SILENCE_WARN_S = 5.0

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
TEST_STEPS = (
    "  1. Piézo  : tapoter le disque, puis 2 coups nets (sans ECRETE?) en moins de 3 s"
    " -> CHOC! puis frappe/CONFIRMED",
    "  2. Radar  : main ou corps devant le LD2420 entre 50 et 150 cm -> mouvement/statique + distance",
    "  3. IMU    : soulever ou incliner la Sonde -> MOUV/indispo, puis stable une fois reposée",
    "  4. BLE    : téléphone Bluetooth allumé à côté -> BLE >= 1 (patienter 10-15 s)",
)


@dataclass
class ProbeCheck:
    """Accumulateur indépendant du port série (testable avec des trames synthétiques).

    `phase` est piloté par le déroulé guidé (GuidedRun) : en pause, seul le flux USB compte.
    """

    phase: str = PHASE_PAUSE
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

    def feed(self, f: AlertFrameV2, now: float) -> None:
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
        if self.phase == PHASE_PAUSE:
            return  # opérateur en préparation : aucune mesure capteur

        stable = bool(f.flags & FLAG_IMU_STABLE)
        if self.phase == PHASE_REST:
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

    def piezo_noise(self) -> tuple[str, bool]:
        """Bruit de fond piézo du REPOS, et vrai s'il reste sous le seuil de choc."""
        rest = self.rest_piezo
        if not rest:
            return "repos non mesuré", False
        p95 = sorted(rest)[max(0, int(len(rest) * 0.95) - 1)]
        margin = PIEZO_THRESHOLD / max(1, max(rest))
        text = (f"repos moy={statistics.mean(rest):.0f} p95={p95} max={max(rest)} "
                f"({len(rest)} trames), marge seuil/bruit x{margin:.1f}"
                f"{'' if margin >= PIEZO_NOISE_MARGIN else ' (FAIBLE)'}")
        return text, max(rest) < PIEZO_THRESHOLD

    def imu_rest_ratio(self) -> float:
        return self.imu_rest_stable / self.imu_rest_total if self.imu_rest_total else 0.0

    def missing(self) -> list[str]:
        """Contrôles de la phase 2 pas encore observés (rappel affiché pendant le test)."""
        todo = []
        if not self.shock_seen:
            todo.append("choc piézo")
        if not self.knock_confirmed:
            todo.append("frappe CONFIRMED")
        if not self.radar_states & {1, 2, 3}:
            todo.append("radar")
        if not self.imu_moved_after_stable:
            todo.append("IMU")
        if self.ble_max < 1:
            todo.append("BLE")
        return todo

    def report(self) -> list[tuple[bool, str]]:
        lines: list[tuple[bool, str]] = []
        lines.append((self.frames > 0 and self.max_gap_s < 5.0,
                      f"Flux USB : {self.frames} trames (dont {self.alerts} alertes), "
                      f"{self.seq_gaps} trou(s) de séquence, silence max {self.max_gap_s:.1f} s, "
                      f"node_id={sorted(self.node_ids)}"))
        ratio = self.imu_rest_ratio()
        lines.append((ratio >= 0.8 and self.imu_moved_after_stable,
                      f"IMU MPU-6050 : stable au repos {ratio:.0%}, "
                      f"mouvement détecté après repos = {'oui' if self.imu_moved_after_stable else 'non'}"))
        moving = bool(self.radar_states & {1, 2, 3})
        dist = (f"{min(self.radar_dists)}..{max(self.radar_dists)} cm"
                if self.radar_dists else "aucune")
        lines.append((self.radar_lost_frames == 0 and moving,
                      f"Radar LD2420 : {self.radar_lost_frames} trame(s) sans signal, états vus "
                      f"{[RADAR_NAMES.get(s, s) for s in sorted(self.radar_states)]}, distances {dist}"))
        noise, quiet = self.piezo_noise()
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


class GuidedRun:
    """Déroulé guidé, indépendant du port série, du clavier et de l'horloge réelle.

    connexion -> [Entrée] -> décompte -> REPOS -> bilan -> [Entrée] -> décompte -> TEST.
    Hors REPOS et TEST, `check.phase` vaut PHASE_PAUSE : la Sonde continue d'émettre,
    mais ses trames n'entrent dans aucune mesure capteur. L'attente d'Entrée n'a pas
    de limite de durée : l'opérateur lit les consignes et se prépare à son rythme.
    """

    def __init__(self, check: ProbeCheck, rest_s: float, countdown_s: float, test_s: float,
                 wait_keys: bool, out: Callable[[str], None] = print,
                 flush_keys: Callable[[], None] = lambda: None) -> None:
        self.check = check
        self.rest_s, self.countdown_s, self.test_s = rest_s, countdown_s, test_s
        self.wait_keys, self.out, self.flush_keys = wait_keys, out, flush_keys
        self.stage = "connexion"
        self.next_phase = PHASE_REST   # phase lancée par la prochaine attente / le prochain décompte
        self.deadline = 0.0
        self.next_tick = 0.0
        self.reached_rest = False
        self.done = False

    @property
    def waiting(self) -> bool:
        """Vrai pendant une attente d'Entrée : seul moment où le clavier est lu."""
        return self.stage == "attente"

    def prefix(self, now: float) -> str:
        if self.stage == PHASE_REST:
            return f"[repos, encore {math.ceil(max(0.0, self.deadline - now))} s] "
        return ""

    def tick(self, now: float, enter: bool = False) -> None:
        if self.stage == "connexion":
            if self.check.frames:
                self.out(f"Sonde détectée : trames reçues, node_id={sorted(self.check.node_ids)}.")
                self._wait(now)
        elif self.stage == "attente":
            if enter:
                self._countdown(now)
        elif self.stage == "decompte":
            if now >= self.deadline:
                self._start(now)
            elif now >= self.next_tick:
                self.out(f"  {math.ceil(self.deadline - now)}...")
                self.next_tick += 1.0
        elif self.stage == PHASE_REST:
            if now >= self.deadline:
                self.check.phase = PHASE_PAUSE
                self._rest_summary()
                self.next_phase = PHASE_TEST
                self._wait(now)
        elif self.stage == PHASE_TEST:
            if self.test_s > 0 and now >= self.deadline:
                self.done = True
            elif now >= self.next_tick:
                self._reminder()
                self.next_tick = now + REMINDER_S

    def _wait(self, now: float) -> None:
        if not self.wait_keys:
            self._countdown(now)
            return
        self.stage = "attente"
        self.flush_keys()  # une touche tapée pendant la phase précédente ne saute pas l'attente
        label = ("la phase 1 - REPOS" if self.next_phase == PHASE_REST
                 else "la phase 2 - TESTS MANUELS")
        self.out(f"\n>>> Prends ton temps. Appuie sur Entrée pour lancer {label} "
                 f"(Ctrl+C pour arrêter).")

    def _countdown(self, now: float) -> None:
        if self.countdown_s <= 0:
            self._start(now)
            return
        self.stage = "decompte"
        self.deadline = now + self.countdown_s
        self.next_tick = now + 1.0
        self.out("Éloigne les mains de la Sonde et de la table, REPOS dans :"
                 if self.next_phase == PHASE_REST else "Mets-toi en place, TESTS MANUELS dans :")
        self.out(f"  {math.ceil(self.countdown_s)}...")

    def _start(self, now: float) -> None:
        self.stage = self.next_phase
        self.check.phase = self.next_phase
        if self.next_phase == PHASE_REST:
            self.reached_rest = True
            self.deadline = now + self.rest_s
            self.out(f"\n=== Phase 1 - REPOS ({self.rest_s:.0f} s) : ne touche plus à rien ===")
        else:
            self.deadline = now + self.test_s
            self.next_tick = now + REMINDER_S
            limit = (f"{self.test_s:.0f} s" if self.test_s > 0
                     else "Ctrl+C pour terminer et afficher le bilan")
            self.out(f"\n=== Phase 2 - TESTS MANUELS ({limit}) ===")

    def _rest_summary(self) -> None:
        noise, quiet = self.check.piezo_noise()
        if not self.check.rest_piezo:
            verdict = "à refaire : aucune trame reçue pendant le repos (allonger --rest)"
        elif quiet:
            verdict = "OK"
        else:
            verdict = "ATTENTION : bruit >= seuil, vérifier la table, le câblage et l'étage LMC6482AIN"
        self.out("\n--- Bilan du REPOS ---")
        self.out(f"Piézo : {noise} -> {verdict}")
        self.out(f"IMU   : stable au repos {self.check.imu_rest_ratio():.0%}")
        self.out("\nPhase 2 - tests manuels, dans l'ordre de ton choix :")
        for line in TEST_STEPS:
            self.out(line)

    def _reminder(self) -> None:
        todo = self.check.missing()
        self.out(f"--- Reste à observer : {', '.join(todo)} | Ctrl+C = bilan ---" if todo
                 else "--- Tous les contrôles ont été observés : Ctrl+C pour afficher le bilan ---")


def intro_lines(rest_s: float, countdown_s: float, test_s: float, wait_keys: bool) -> list[str]:
    phase2 = f"{test_s:.0f} s" if test_s > 0 else "jusqu'à Ctrl+C"
    lines = [
        "",
        "================ CONTRÔLE DE LA SONDE ================",
        f"Phase 1 - REPOS ({rest_s:.0f} s) : Sonde posée, ne toucher ni la Sonde ni la table.",
        f"          Mesure le bruit de fond piézo (seuil de choc {PIEZO_THRESHOLD}) et la stabilité IMU.",
        f"Phase 2 - TESTS MANUELS ({phase2}) :",
        *TEST_STEPS,
        "",
        ("Chaque phase démarre quand tu appuies sur Entrée : prends le temps de lire et de "
         "te préparer, rien n'est mesuré avant."
         if wait_keys else "Enchaînement automatique, sans attendre Entrée."),
    ]
    if countdown_s > 0:
        lines.append(f"Avant chaque phase, un décompte de {countdown_s:.0f} s te laisse éloigner les mains.")
    lines += ["Ctrl+C à tout moment : arrêt, puis bilan des mesures déjà faites.",
              "======================================================"]
    return lines


def stdin_interactive() -> bool:
    return sys.stdin is not None and sys.stdin.isatty()


def enter_pressed() -> bool:
    """Lecture non bloquante du clavier : vrai si Entrée a été pressée depuis le dernier appel."""
    if os.name == "nt":
        import msvcrt

        hit = False
        while msvcrt.kbhit():
            hit = msvcrt.getwch() in ("\r", "\n") or hit
        return hit
    import select

    if select.select([sys.stdin], [], [], 0)[0]:
        sys.stdin.readline()
        return True
    return False


def flush_keys() -> None:
    """Oublie les touches tapées avant l'attente (un Entrée pressé trop tôt ne la saute pas)."""
    if os.name == "nt":
        import msvcrt

        while msvcrt.kbhit():
            msvcrt.getwch()
    else:
        import termios

        termios.tcflush(sys.stdin, termios.TCIFLUSH)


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


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Contrôle de santé de la Sonde par l'USB.")
    ap.add_argument("port", nargs="?", help="port série (détection auto si absent)")
    ap.add_argument("--rest", type=float, default=10.0, help="durée de la phase REPOS (s)")
    ap.add_argument("--countdown", type=float, default=5.0,
                    help="décompte avant chaque phase, pour éloigner les mains (s)")
    ap.add_argument("--duration", type=float, default=0.0,
                    help="durée de la phase 2 (s) ; 0 = jusqu'à Ctrl+C")
    ap.add_argument("--no-pause", action="store_true",
                    help="enchaîner les phases sans attendre Entrée")
    ap.add_argument("--csv", type=Path, help="enregistrer chaque trame (comparaison avant/après LMC6482AIN)")
    args = ap.parse_args(argv)

    import serial

    port = find_port(args.port)
    wait_keys = not args.no_pause and stdin_interactive()
    for line in intro_lines(args.rest, args.countdown, args.duration, wait_keys):
        print(line)
    if not args.no_pause and not wait_keys:
        print("Terminal non interactif : Entrée indisponible, seul le décompte s'applique "
              "(--countdown 30 pour plus de temps).")
    print(f"\nConnexion à la Sonde sur {port} ({BAUD} bauds)...")
    check = ProbeCheck()
    run = GuidedRun(check, args.rest, args.countdown, args.duration, wait_keys, print, flush_keys)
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
    try:
        with serial.Serial(port, BAUD, timeout=0.2) as ser:
            while not run.done:
                now = time.monotonic()
                run.tick(now, run.waiting and enter_pressed())
                chunk = ser.read(256)
                for f in stream.feed(chunk) if chunk else []:
                    now = time.monotonic()
                    last_rx = now
                    phase = check.phase
                    check.feed(f, now)
                    if phase != PHASE_PAUSE:
                        print(run.prefix(now) + format_frame(f))
                    if writer:
                        writer.writerow([f"{now - start:.2f}", phase, f.seq,
                                         int(f.type), f.piezo_shock, f.flags, f.radar_state,
                                         f.dist_cm, f.ble_count, int(f.tinyml_class),
                                         int(f.tinyml_state), f.confidence_pct])
                if now - last_rx > SILENCE_WARN_S:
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

    if not run.reached_rest:
        print("\nTest arrêté avant la phase REPOS : aucune mesure capteur, pas de bilan.")
        return 1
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
