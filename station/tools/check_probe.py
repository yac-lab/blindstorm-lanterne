"""Contrôle de santé de la Sonde par l'USB, sans reflasher : protocole cadencé.

Nous lisons les Trames d'alerte AlertFrameV2 (24 octets, 115 200 bauds) que le
firmware `probe` recopie sur l'USB et nous guidons l'opérateur geste par geste, au
bip, pour mesurer l'Écoute structurelle (piézo), l'IMU, le radar et le BLE.

Pensé pour l'erreur humaine (temps de réaction, rythme, force du geste) :
  - rien n'est mesuré avant Entrée ; ensuite, un seul geste par bip, dans une fenêtre
    de --act s (défaut 4) suivie d'une marge --grace s (défaut 1) pour le retard des trames ;
  - entre deux gestes, --calm s mains levées (défaut 5) : un choc à ce moment-là est
    compté « hors consigne » (faux positif ou geste mal placé) ;
  - un geste non perçu est rejoué (3 essais) ; un geste perçu sans choc est un vrai raté
    (signal sous le seuil) et n'est pas rejoué ;
  - le résultat s'affiche après chaque geste (pic, délai, écrêtage) pour ajuster sa force ;
  - le repos est vérifié : bruit < seuil/2 et pas de présence radar à moins de 150 cm,
    sinon il est déclaré douteux et peut être refait (touche R).
Chaque trame est enregistrée avec son étape (--csv). --replay recalcule le bilan d'un CSV
sans Sonde, y compris l'ancien format (les trames « pause » après le repos y comptent
comme test : aucune donnée n'est jetée).

Exemples :
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py COM7 --csv piezo_cadence.csv
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py COM7 --quick
    .\\station\\.venv\\Scripts\\python.exe .\\station\\tools\\check_probe.py --replay data/piezo_bench/piezo_seuil_450_v5.csv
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
PHASE_PAUSE = "pause"      # attente, décompte ou décision : seul le flux USB est suivi
PHASE_REST = "repos"
PHASE_TEST = "test"
SILENCE_WARN_S = 5.0
MAX_ATTEMPTS = 3           # essais par geste quand rien n'est perçu
GESTURE_RATIO = 1.25       # geste « perçu » : pic >= 1,25 x bruit des mains levées...
GESTURE_MIN_DELTA = 40     # ... et au moins 40 comptes au-dessus
RADAR_CLOSE_CM = 150       # présence radar plus proche pendant le repos : repos douteux

OK, MISSED, ABSENT, SKIPPED = "OK", "RATÉ", "ABSENT", "NON RÉALISÉ"
STEP_WINDOWS = ("prep", "action", "grace")
CSV_HEADER = ["t_s", "phase", "seq", "type", "piezo", "flags", "radar_state", "dist_cm", "ble",
              "class", "state", "confidence", "etape", "geste", "libelle", "essai", "fenetre", "t_bip"]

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
BEEPS = {  # (fréquence Hz, durée ms)
    "go": ((1000, 200),),
    "stop": ((600, 100), (600, 100)),
    "long": ((800, 600),),
    "end": ((1000, 150), (800, 150), (600, 250)),
}


@dataclass
class ProbeCheck:
    """Accumulateur indépendant du port série (testable avec des trames synthétiques).

    `phase` est piloté par le protocole cadencé : en pause, seul le flux USB compte.
    """

    phase: str = PHASE_PAUSE
    frames: int = 0
    alerts: int = 0
    seq_gaps: int = 0
    last_seq: int | None = None
    max_gap_s: float = 0.0
    last_t: float | None = None
    rest_piezo: list[int] = field(default_factory=list)
    rest_radar_close: int = 0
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
        radar_ok = not f.flags & FLAG_RADAR_LOST
        if self.phase == PHASE_REST:
            self.rest_piezo.append(f.piezo_shock)
            self.imu_rest_total += 1
            self.imu_rest_stable += int(stable)
            if (radar_ok and f.radar_state in (1, 2, 3) and f.dist_cm != DIST_UNKNOWN
                    and f.dist_cm <= RADAR_CLOSE_CM):
                self.rest_radar_close += 1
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

        if not radar_ok:
            self.radar_lost_frames += 1
        else:
            self.radar_states.add(f.radar_state)
            if f.dist_cm != DIST_UNKNOWN:
                self.radar_dists.append(f.dist_cm)
        self.ble_max = max(self.ble_max, f.ble_count)

    def reset_rest(self) -> None:
        self.rest_piezo = []
        self.rest_radar_close = self.imu_rest_stable = self.imu_rest_total = 0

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


def rest_verdict(check: ProbeCheck) -> tuple[bool, str]:
    """Repos valide si le bruit reste sous la moitié du seuil et que personne n'est tout près."""
    rest = check.rest_piezo
    if not rest:
        return False, "à refaire : aucune trame reçue pendant le repos"
    problems = []
    if max(rest) >= PIEZO_THRESHOLD // 2:
        problems.append(f"bruit max {max(rest)} >= {PIEZO_THRESHOLD // 2} (moitié du seuil)")
    if check.rest_radar_close * 2 > len(rest):
        problems.append(f"présence radar à moins de {RADAR_CLOSE_CM} cm sur "
                        f"{check.rest_radar_close}/{len(rest)} trames (opérateur trop près ?)")
    return not problems, "valide" if not problems else "douteux : " + " ; ".join(problems)


@dataclass(frozen=True)
class Step:
    kind: str                 # tap | knock | double | radar | imu_lift | imu_rest
    label: str
    action: str = ""
    block: str = ""
    block_help: str = ""
    wait: str = "mains levées"  # consigne pendant l'attente du bip


@dataclass
class StepResult:
    step: Step
    attempt: int
    outcome: str
    peak: int
    delay_s: float | None
    clipped: bool
    note: str = ""

    def line(self) -> str:
        delay = "-" if self.delay_s is None else f"{self.delay_s:.1f} s"
        return (f"  {self.outcome:<11} {self.step.label:<20} essai {self.attempt} | pic {self.peak:4d} "
                f"| délai {delay:>6} | {self.note}")


@dataclass
class RunConfig:
    rest_s: float = 30.0
    countdown_s: float = 10.0
    act_s: float = 4.0
    grace_s: float = 1.0
    calm_s: float = 5.0
    block_prep_s: float = 10.0


def build_plan(taps: int, knocks: int, doubles: int) -> list[Step]:
    plan: list[Step] = []

    def block(kind: str, n: int, label: str, action: str, title: str, help_: str) -> None:
        plan.extend(Step(kind, f"{label} {i + 1}/{n}", action, title, help_) for i in range(n))

    block("tap", taps, "Tapotement léger", "UN tapotement léger du bout du doigt",
          "TAPOTEMENTS LÉGERS",
          "Au bip : UN tapotement léger du bout du doigt sur le disque, puis mains levées.")
    block("knock", knocks, "Coup net", "UN coup net de l'articulation", "COUPS NETS",
          "Au bip : UN coup net de l'articulation, sans forcer (évite ECRETE?), puis mains levées.")
    block("double", doubles, "Double frappe", "DEUX coups nets, à ~1 s d'écart", "DOUBLES FRAPPES",
          "Au bip : DEUX coups nets espacés d'environ 1 s (compter « un, deux »), puis mains levées.")
    plan.append(Step("radar", "Radar", "main entre 50 et 150 cm devant le radar, bouge-la doucement",
                     "RADAR", "Au bip : main entre 50 et 150 cm devant le LD2420, bouge-la doucement."))
    imu_help = "Au premier bip : soulève la Sonde et garde-la en l'air. Au bip suivant : repose-la et lâche-la."
    plan.append(Step("imu_lift", "IMU soulevée", "soulève la Sonde et garde-la en l'air", "IMU", imu_help))
    plan.append(Step("imu_rest", "IMU reposée", "repose la Sonde et lâche-la", "IMU", imu_help,
                     wait="garde la Sonde en l'air"))
    return plan


def gesture_level(baseline: int) -> int:
    return max(int(baseline * GESTURE_RATIO), baseline + GESTURE_MIN_DELTA)


def calm_baseline(prep: list[tuple[float, AlertFrameV2]], fallback: int) -> int:
    """Bruit des mains levées juste avant le bip (sans les trames marquées choc)."""
    values = [f.piezo_shock for _, f in prep if not f.flags & FLAG_PIEZO_SHOCK]
    return max(values) if values else fallback


def evaluate_step(step: Step, attempt: int, frames: list[tuple[float, AlertFrameV2]],
                  cue_t: float, baseline: int) -> StepResult:
    """Juge un geste sur les trames de sa fenêtre (action + marge), bip à `cue_t`."""
    peak = max((f.piezo_shock for _, f in frames), default=0)
    clipped = peak >= PIEZO_CLIP_WARN

    def result(outcome: str, first_t: float | None = None, note: str = "") -> StepResult:
        delay = None if first_t is None else max(0.0, first_t - cue_t)
        return StepResult(step, attempt, outcome, peak, delay, clipped, note)

    if step.kind in ("tap", "knock", "double"):
        chocs = [t for t, f in frames if f.flags & FLAG_PIEZO_SHOCK]
        soften = "écrêté : frappe plus doucement" if clipped else ""
        if step.kind == "double":
            confirmed = [t for t, f in frames if f.tinyml_class == AlertClass.STRUCTURAL_KNOCK
                         and f.tinyml_state == AlertState.CONFIRMED]
            if confirmed:
                return result(OK, confirmed[0], "frappe CONFIRMED" + (f" ; {soften}" if soften else ""))
            if chocs:
                return result(MISSED, chocs[0], "1 seul coup compté : " + (
                    "coup écrêté exclu, frappe plus doucement" if clipped
                    else "2 coups nets à ~1 s d'écart"))
        elif chocs:
            return result(OK, chocs[0], soften)
        level = gesture_level(baseline)
        if peak >= level:
            return result(MISSED, None, f"geste perçu sans choc : pic sous le seuil {PIEZO_THRESHOLD}")
        return result(ABSENT, None, f"aucun geste perçu (pic < {level})")
    if step.kind == "radar":
        seen = [(t, f) for t, f in frames
                if not f.flags & FLAG_RADAR_LOST and f.radar_state in (1, 2, 3)]
        if seen:
            dists = [f.dist_cm for _, f in seen if f.dist_cm != DIST_UNKNOWN]
            where = f"{min(dists)}..{max(dists)} cm" if dists else "distance inconnue"
            return result(OK, seen[0][0], f"{RADAR_NAMES[seen[0][1].radar_state]} {where}")
        lost = any(f.flags & FLAG_RADAR_LOST for _, f in frames)
        return result(ABSENT, None, "radar sans signal" if lost else "rien vu par le radar")
    if step.kind == "imu_lift":
        moved = [t for t, f in frames if not f.flags & FLAG_IMU_STABLE]
        return result(OK, moved[0], "mouvement détecté") if moved else result(
            ABSENT, None, "Sonde toujours stable")
    if frames and frames[-1][1].flags & FLAG_IMU_STABLE:
        return result(OK, None, "de nouveau stable")
    return result(ABSENT, None, "Sonde encore en mouvement")


class CadencedRun:
    """Protocole cadencé, indépendant du port série, du clavier, du son et de l'horloge.

    connexion -> [Entrée] -> décompte -> REPOS -> bilan -> [Entrée, ou R = refaire]
    -> pour chaque geste : prep (mains levées) -> bip -> action -> double bip -> marge
    -> jugement (rejoué si rien n'est perçu) -> ... -> fin.
    """

    def __init__(self, check: ProbeCheck, plan: list[Step], cfg: RunConfig, wait_keys: bool,
                 out: Callable[[str], None] = print, beep: Callable[[str], None] = lambda _k: None,
                 flush_keys: Callable[[], None] = lambda: None, verbose: bool = False) -> None:
        self.check, self.plan, self.cfg = check, plan, cfg
        self.wait_keys, self.out, self.beep, self.flush_keys = wait_keys, out, beep, flush_keys
        self.verbose = verbose
        self.stage = "connexion"
        self.deadline = 0.0
        self.next_tick = 0.0
        self.idx = 0
        self.attempt = 1
        self.cue_t = 0.0
        self.prep: list[tuple[float, AlertFrameV2]] = []
        self.win: list[tuple[float, AlertFrameV2]] = []
        self.results: list[StepResult] = []
        self.calm_frames = 0
        self.calm_chocs: list[tuple[float, int, str]] = []
        self.warned_early = False
        self.reached_rest = False
        self.done = False

    @property
    def reading_keys(self) -> bool:
        """Vrai pendant une attente de touche : seuls moments où le clavier est lu."""
        return self.stage in ("attente", "decision")

    @property
    def step(self) -> Step:
        return self.plan[self.idx]

    def on_frame(self, f: AlertFrameV2, now: float) -> tuple:
        """Mesure une trame ; renvoie (phase, etape, geste, libelle, essai, fenetre, t_bip)."""
        phase = self.check.phase
        self.check.feed(f, now)
        if self.stage == "prep":
            self.prep.append((now, f))
            self.calm_frames += 1
            if f.flags & FLAG_PIEZO_SHOCK:
                self.calm_chocs.append((now, f.piezo_shock, self.step.label))
        elif self.stage in ("action", "grace"):
            self.win.append((now, f))
        elif self.reading_keys and f.flags & FLAG_PIEZO_SHOCK and not self.warned_early:
            self.warned_early = True
            self.out("!!! Choc détecté alors que rien n'est lancé : il n'est pas mesuré. "
                     "Appuie d'abord sur Entrée, puis attends le bip pour chaque geste.")
        if self.verbose and phase != PHASE_PAUSE:
            self.out(f"[{self.stage}] {format_frame(f)}")
        if self.stage not in STEP_WINDOWS:
            return (phase, "", "", "", "", self.stage, None)
        return (phase, self.idx + 1, self.step.kind, self.step.label, self.attempt, self.stage,
                None if self.stage == "prep" else self.cue_t)

    def tick(self, now: float, key: str | None = None) -> None:
        stage = self.stage
        if stage == "connexion":
            if self.check.frames:
                self.out(f"Sonde détectée : trames reçues, node_id={sorted(self.check.node_ids)}.")
                self._wait(now, "attente")
        elif stage == "attente":
            if key == "enter":
                self._countdown(now)
        elif stage == "decompte":
            if now >= self.deadline:
                self._start_rest(now)
            elif now >= self.next_tick:
                self.out(f"  {math.ceil(self.deadline - now)}...")
                self.next_tick += 1.0
        elif stage == "repos":
            if now >= self.deadline:
                self._end_rest(now)
            elif now >= self.next_tick:
                rest = self.check.rest_piezo
                self.out(f"  repos : encore {math.ceil(self.deadline - now)} s, "
                         f"bruit max {max(rest) if rest else '-'}")
                self.next_tick += 5.0
        elif stage == "decision":
            if key == "r":
                self.check.reset_rest()
                self._countdown(now)
            elif key == "enter":
                self._start_sequence(now)
        elif stage == "prep":
            if now >= self.deadline:
                self._cue(now)
        elif stage == "action":
            if now >= self.deadline:
                self.stage = "grace"
                self.deadline = now + self.cfg.grace_s
                self.beep("stop")
                self.out("  -- stop --")
        elif stage == "grace":
            if now >= self.deadline:
                self._judge(now)

    def _wait(self, now: float, stage: str) -> None:
        self.warned_early = False
        if not self.wait_keys:
            (self._countdown if stage == "attente" else self._start_sequence)(now)
            return
        self.stage = stage
        self.flush_keys()  # une touche tapée plus tôt ne doit pas déclencher l'étape suivante
        if stage == "attente":
            self.out(f"\n>>> Lis le protocole ci-dessus. Entrée = démarrer ({self.cfg.countdown_s:.0f} s "
                     f"pour t'éloigner, puis REPOS de {self.cfg.rest_s:.0f} s).")
        else:
            self.out(f"\n>>> Reviens devant la Sonde. Rien n'est mesuré avant Entrée. Entrée = démarrer "
                     f"les gestes (bloc {self.plan[0].block}, premier bip {self.cfg.block_prep_s:.0f} s "
                     f"après) | R = refaire le repos.")

    def _countdown(self, now: float) -> None:
        if self.cfg.countdown_s <= 0:
            self._start_rest(now)
            return
        self.stage = "decompte"
        self.deadline = now + self.cfg.countdown_s
        self.next_tick = now + 1.0
        self.out("Éloigne-toi d'au moins 1,5 m de la table et reste immobile. REPOS dans :")
        self.out(f"  {math.ceil(self.cfg.countdown_s)}...")

    def _start_rest(self, now: float) -> None:
        self.stage = PHASE_REST
        self.check.phase = PHASE_REST
        self.reached_rest = True
        self.deadline = now + self.cfg.rest_s
        self.next_tick = now + 5.0
        self.beep("long")
        self.out(f"\n=== REPOS ({self.cfg.rest_s:.0f} s) : ne bouge plus jusqu'au double bip ===")

    def _end_rest(self, now: float) -> None:
        self.check.phase = PHASE_PAUSE
        self.beep("stop")
        valid, verdict = rest_verdict(self.check)
        noise, _ = self.check.piezo_noise()
        self.out("\n--- Bilan du REPOS ---")
        self.out(f"Piézo : {noise}")
        self.out(f"IMU   : stable au repos {self.check.imu_rest_ratio():.0%}")
        self.out(f"Repos {verdict}" + ("" if valid or not self.wait_keys else " -> R conseillé"))
        self._wait(now, "decision")

    def _start_sequence(self, now: float) -> None:
        self.check.phase = PHASE_TEST
        self.idx, self.attempt = 0, 1
        self._prep(now, new_block=True)

    def _prep(self, now: float, new_block: bool) -> None:
        self.stage = "prep"
        self.prep = []
        self.deadline = now + (self.cfg.block_prep_s if new_block else self.cfg.calm_s)
        step = self.step
        if new_block:
            self.out(f"\n=== {step.block} ===")
            self.out(f"    {step.block_help}")
        retry = f" (essai {self.attempt}/{MAX_ATTEMPTS})" if self.attempt > 1 else ""
        self.out(f"Prochain : {step.label}{retry} - {step.wait}, au bip : {step.action}")

    def _cue(self, now: float) -> None:
        self.stage = "action"
        self.win = []
        self.cue_t = now
        self.deadline = now + self.cfg.act_s
        self.beep("go")
        self.out(f">>> MAINTENANT : {self.step.action}")

    def _judge(self, now: float) -> None:
        baseline = calm_baseline(self.prep, max(self.check.rest_piezo, default=0))
        res = evaluate_step(self.step, self.attempt, self.win, self.cue_t, baseline)
        if res.outcome == ABSENT and self.attempt < MAX_ATTEMPTS:
            self.results.append(res)
            self.out(res.line() + " -> on refait")
            self.attempt += 1
            self._prep(now, new_block=False)
            return
        if res.outcome == ABSENT:
            res.outcome = SKIPPED
        self.results.append(res)
        self.out(res.line())
        self.idx += 1
        self.attempt = 1
        if self.idx >= len(self.plan):
            self.stage = "fini"
            self.check.phase = PHASE_PAUSE
            self.done = True
            self.beep("end")
            self.out("\n=== Séquence terminée ===")
        else:
            self._prep(now, new_block=self.plan[self.idx].block != self.plan[self.idx - 1].block)


def _peaks(values: list[int]) -> str:
    if not values:
        return "-"
    values = sorted(values)
    return ", ".join(map(str, values)) if len(values) <= 6 else f"{values[0]}..{values[-1]}"


def summary_lines(check: ProbeCheck, results: list[StepResult], calm_frames: int,
                  calm_chocs: list[tuple[float, int, str]]) -> list[str]:
    lines = ["", "================ BILAN SONDE ================",
             f"Repos {rest_verdict(check)[1]}"]
    if results:
        lines.append("--- Gestes, essai par essai ---")
        lines += [r.line() for r in results]
        final = [r for r in results if r.outcome != ABSENT]
        lines.append("--- Synthèse Écoute structurelle ---")
        for kind, name, what in (("tap", "Tapotements légers", "détectés"),
                                 ("knock", "Coups nets", "détectés"),
                                 ("double", "Doubles frappes", "CONFIRMED")):
            rs = [r for r in final if r.step.kind == kind]
            if not rs:
                continue
            done = [r for r in rs if r.outcome != SKIPPED]
            ok = [r for r in done if r.outcome == OK]
            skipped = len(rs) - len(done)
            lines.append(f"{name} : {len(ok)}/{len(done)} {what}"
                         + (f" ({skipped} non réalisé(s))" if skipped else "")
                         + f" | pics réussis {_peaks([r.peak for r in ok])}"
                         + f" | pics ratés {_peaks([r.peak for r in done if r.outcome == MISSED])}"
                         + f" | écrêtés {sum(r.clipped for r in done)}")
        detail = ", ".join(f"{peak} avant « {label} »" for _, peak, label in calm_chocs[:5])
        lines.append(f"Chocs hors consigne (mains levées) : {len(calm_chocs)} trame(s) sur {calm_frames}"
                     + (f" : {detail}" if detail else ""))
    lines.append("--- Capteurs ---")
    lines += [f"[{'OK' if ok else '??'}] {text}" for ok, text in check.report()]
    lines.append("=============================================")
    return lines


def intro_lines(cfg: RunConfig, plan: list[Step], wait_keys: bool) -> list[str]:
    count = {k: sum(s.kind == k for s in plan) for k in ("tap", "knock", "double")}
    blocks = len({s.block for s in plan})
    total = (cfg.countdown_s + cfg.rest_s + len(plan) * (cfg.calm_s + cfg.act_s + cfg.grace_s)
             + blocks * max(0.0, cfg.block_prep_s - cfg.calm_s))
    gestures = [(count["tap"], "tapotements légers du bout du doigt"),
                (count["knock"], "coups nets de l'articulation (sans ECRETE?)"),
                (count["double"], "doubles frappes : 2 coups nets à ~1 s d'écart")]
    lines = [
        "",
        "=========== CONTRÔLE CADENCÉ DE LA SONDE ===========",
        f"Durée : ~{math.ceil(total / 60)} min. Chaque geste se fait AU BIP, jamais avant ; "
        "mains levées entre deux bips.",
        f" 1. REPOS {cfg.rest_s:.0f} s : {cfg.countdown_s:.0f} s pour t'éloigner à 1,5 m, "
        "puis immobile jusqu'au double bip.",
        " 2. GESTES, un par bip :",
        *[f"    - {n} {text}" for n, text in gestures if n],
        "    - radar : main entre 50 et 150 cm devant le LD2420",
        "    - IMU : soulever la Sonde au bip, la reposer au bip suivant",
        f" Bip simple = agis (fenêtre de {cfg.act_s:.0f} s) | double bip = stop.",
        f" Geste non perçu : rejoué automatiquement ({MAX_ATTEMPTS} essais max). "
        "Résultat affiché après chaque geste.",
        " Rien n'est mesuré avant Entrée." if wait_keys else " Enchaînement automatique, sans Entrée.",
        " Ctrl+C à tout moment : arrêt, puis bilan des mesures déjà faites.",
        "====================================================",
    ]
    return lines


def stdin_interactive() -> bool:
    return sys.stdin is not None and sys.stdin.isatty()


def read_key() -> str | None:
    """Lecture non bloquante du clavier : 'enter', 'r' ou None."""
    if os.name == "nt":
        import msvcrt

        key = None
        while msvcrt.kbhit():
            ch = msvcrt.getwch()
            if ch in ("\r", "\n"):
                key = "enter"
            elif ch in ("r", "R"):
                key = "r"
        return key
    import select

    if select.select([sys.stdin], [], [], 0)[0]:
        return "r" if sys.stdin.readline().strip().lower() == "r" else "enter"
    return None


def flush_keys() -> None:
    """Oublie les touches tapées avant l'attente (un Entrée pressé trop tôt ne la saute pas)."""
    if os.name == "nt":
        import msvcrt

        while msvcrt.kbhit():
            msvcrt.getwch()
    else:
        import termios

        termios.tcflush(sys.stdin, termios.TCIFLUSH)


def beep(kind: str) -> None:
    """Signal sonore hors ligne : winsound sous Windows, cloche du terminal ailleurs."""
    if os.name == "nt":
        try:
            import winsound

            for i, (freq, ms) in enumerate(BEEPS[kind]):
                if i:
                    time.sleep(0.08)
                winsound.Beep(freq, ms)
            return
        except (ImportError, RuntimeError):
            pass
    print("\a", end="", flush=True)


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


def frame_from_row(r: dict[str, str]) -> AlertFrameV2:
    return AlertFrameV2(
        type=AlertFrameType(int(r["type"])), seq=int(r["seq"]), dist_cm=int(r["dist_cm"]),
        piezo_shock=int(r["piezo"]), tinyml_class=AlertClass(int(r["class"])),
        tinyml_state=AlertState(int(r["state"])), confidence_pct=int(r["confidence"]),
        flags=int(r["flags"]), radar_state=int(r["radar_state"]), ble_count=int(r["ble"]))


def replay(path: Path, out: Callable[[str], None] = print) -> int:
    """Recalcule le bilan d'un CSV enregistré, sans Sonde (aucune trame n'est jetée)."""
    with path.open(encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    if not rows:
        out(f"{path} : aucune trame.")
        return 1
    stepped = "fenetre" in rows[0]
    check = ProbeCheck()
    groups: dict[tuple[int, int], dict] = {}
    calm_frames = 0
    calm_chocs: list[tuple[float, int, str]] = []
    rest_seen = False
    for r in rows:
        t, f, phase = float(r["t_s"]), frame_from_row(r), r["phase"]
        rest_seen = rest_seen or phase == PHASE_REST
        if not stepped and phase == PHASE_PAUSE and rest_seen:
            phase = PHASE_TEST  # ancien format : gestes faits avant Entrée, comptés quand même
        check.phase = phase if phase in (PHASE_REST, PHASE_TEST) else PHASE_PAUSE
        check.feed(f, t)
        if stepped and r["fenetre"] in STEP_WINDOWS:
            g = groups.setdefault((int(r["etape"]), int(r["essai"])), {
                "step": Step(r["geste"], r["libelle"]), "prep": [], "win": [], "cue": 0.0})
            if r["fenetre"] == "prep":
                g["prep"].append((t, f))
                calm_frames += 1
                if f.flags & FLAG_PIEZO_SHOCK:
                    calm_chocs.append((t, f.piezo_shock, r["libelle"]))
            else:
                g["win"].append((t, f))
                g["cue"] = float(r["t_bip"])
    rest_max = max(check.rest_piezo, default=0)
    results = []
    for key in sorted(groups):
        g = groups[key]
        if not g["win"]:
            continue  # arrêt avant le bip de cet essai
        res = evaluate_step(g["step"], key[1], g["win"], g["cue"], calm_baseline(g["prep"], rest_max))
        if res.outcome == ABSENT and key[1] >= MAX_ATTEMPTS:
            res.outcome = SKIPPED
        results.append(res)
    out(f"Rejeu de {path} ({len(rows)} trames, "
        + ("protocole cadencé)" if stepped else "ancien format : trames « pause » après le repos "
                                                "comptées comme test)"))
    for line in summary_lines(check, results, calm_frames, calm_chocs):
        out(line)
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Contrôle cadencé de la Sonde par l'USB.")
    ap.add_argument("port", nargs="?", help="port série (détection auto si absent)")
    ap.add_argument("--rest", type=float, default=30.0, help="durée du REPOS (s)")
    ap.add_argument("--countdown", type=float, default=10.0, help="délai pour s'éloigner avant le REPOS (s)")
    ap.add_argument("--act", type=float, default=4.0, help="fenêtre d'action après chaque bip (s)")
    ap.add_argument("--grace", type=float, default=1.0, help="marge pour le retard des trames (s)")
    ap.add_argument("--calm", type=float, default=5.0, help="mains levées entre deux gestes (s)")
    ap.add_argument("--block-prep", type=float, default=10.0,
                    help="lecture des consignes au début de chaque bloc (s)")
    ap.add_argument("--taps", type=int, default=5, help="nombre de tapotements légers")
    ap.add_argument("--knocks", type=int, default=5, help="nombre de coups nets")
    ap.add_argument("--doubles", type=int, default=3, help="nombre de doubles frappes")
    ap.add_argument("--quick", action="store_true",
                    help="version courte : repos 20 s, 3 tapotements, 3 coups, 2 doubles frappes")
    ap.add_argument("--no-beep", action="store_true", help="sans signal sonore")
    ap.add_argument("--no-pause", action="store_true", help="enchaîner sans attendre Entrée")
    ap.add_argument("--verbose", action="store_true", help="afficher chaque trame reçue")
    ap.add_argument("--csv", type=Path, help="enregistrer chaque trame avec son étape")
    ap.add_argument("--replay", type=Path, help="recalculer le bilan d'un CSV, sans Sonde")
    args = ap.parse_args(argv)
    if args.replay:
        return replay(args.replay)
    if args.quick:
        args.rest, args.taps, args.knocks, args.doubles = min(args.rest, 20.0), 3, 3, 2

    import serial

    port = find_port(args.port)
    cfg = RunConfig(args.rest, args.countdown, args.act, args.grace, args.calm, args.block_prep)
    plan = build_plan(args.taps, args.knocks, args.doubles)
    wait_keys = not args.no_pause and stdin_interactive()
    for line in intro_lines(cfg, plan, wait_keys):
        print(line)
    if not args.no_pause and not wait_keys:
        print("Terminal non interactif : enchaînement automatique, sans attendre Entrée.")
    print(f"\nConnexion à la Sonde sur {port} ({BAUD} bauds)...")
    check = ProbeCheck()
    run = CadencedRun(check, plan, cfg, wait_keys, print,
                      (lambda _kind: None) if args.no_beep else beep, flush_keys, args.verbose)
    stream = AlertFrameStream()
    writer = None
    csv_file = None
    if args.csv:
        csv_file = args.csv.open("w", newline="", encoding="utf-8")
        writer = csv.writer(csv_file)
        writer.writerow(CSV_HEADER)

    start = time.monotonic()
    last_rx = start
    try:
        with serial.Serial(port, BAUD, timeout=0.2) as ser:
            while not run.done:
                now = time.monotonic()
                run.tick(now, read_key() if run.reading_keys else None)
                chunk = ser.read(256)
                for f in stream.feed(chunk) if chunk else []:
                    now = time.monotonic()
                    last_rx = now
                    phase, etape, geste, libelle, essai, fenetre, cue = run.on_frame(f, now)
                    if writer:
                        writer.writerow([f"{now - start:.2f}", phase, f.seq, int(f.type), f.piezo_shock,
                                         f.flags, f.radar_state, f.dist_cm, f.ble_count,
                                         int(f.tinyml_class), int(f.tinyml_state), f.confidence_pct,
                                         etape, geste, libelle, essai, fenetre,
                                         "" if cue is None else f"{cue - start:.2f}"])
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
        print("\nTest arrêté avant le REPOS : aucune mesure capteur, pas de bilan.")
        return 1
    for line in summary_lines(check, run.results, run.calm_frames, run.calm_chocs):
        print(line)
    print("[??] = non observé pendant le test ou valeur anormale : refaire le geste ou vérifier le câblage.")
    if args.csv:
        print(f"Trames enregistrées dans {args.csv} (rejouables avec --replay)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
