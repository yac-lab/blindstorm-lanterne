"""Banc hors ligne BlindStorm. Exports dans un dossier temporaire ou via --out."""
import argparse
import json
import math
import random
import re
import sys
import tempfile
from collections import Counter
from html import escape
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "station"))

import numpy as np
import alert_frame as alert
import tactical_msg as tactical
from analyze_field_bias import CLASSES, embedded_tree, read_capture

SEED = 2026
STREAMS = 100_000
TRIALS = 10_000


def protocol():
    rng = random.Random(SEED)
    fixtures = []
    for seq in range(128):
        # Champs binaires libres contenant les deux marqueurs dans une alerte valide.
        frame = alert.AlertFrameV2(seq=seq, uptime_ms=0x52FE4DFE,
                                   type=alert.AlertFrameType.ALERT, node_id=7)
        wire = alert.encode_alert_frame(frame)
        size = 17 if seq < 64 else 1 + seq % tactical.TEXT_MAX
        text = (b"Zone " + str(seq).encode()).ljust(size, b".")[:size]
        inner = tactical.encode_tactical_msg(7, seq, text)
        relay = tactical.encode_tactical_relay(inner, -97, -22)
        rejected_as_alert = False
        if len(inner) == alert.FRAME_SIZE:
            try:
                alert.decode_alert_frame(inner)
            except ValueError:
                rejected_as_alert = True
        fixtures.append((wire, frame, relay, tactical.decode_tactical_relay(relay),
                         inner, rejected_as_alert))
    counts = Counter()
    cases = ("alerte", "relais", "ambigu", "bruit", "tronqué", "marqueurs",
             "bit1", "bit2", "bit3", "crc aléatoire")
    by_case = {name: Counter() for name in cases}
    for trial in range(STREAMS):
        name = cases[trial % len(cases)]
        c = by_case[name]
        c["n"] += 1
        index = rng.randrange(64 if name == "ambigu" else len(fixtures))
        wire, frame, relay, message, inner, rejected_as_alert = fixtures[index]
        target, expected = (wire, frame) if rng.randrange(2) else (relay, message)
        prefix = b""
        if name == "alerte":
            target, expected = wire, frame
        elif name in ("relais", "ambigu"):
            target, expected = relay, message
        elif name == "bruit":
            prefix = rng.randbytes(rng.randint(1, 30))
        elif name == "tronqué":
            source = relay if rng.randrange(2) else wire
            prefix = source[:rng.randrange(1, len(source))]
        elif name == "marqueurs":
            prefix = tactical.MSG_MAGIC + rng.randbytes(2) + tactical.RELAY_MAGIC
        else:
            raw = bytearray(wire if rng.randrange(2) else inner)
            is_relay = raw.startswith(tactical.MSG_MAGIC)
            if name == "crc aléatoire":
                # Corps et CRC indépendants, avec même taille/format de tête.
                raw[5:] = rng.randbytes(len(raw) - 5)
            else:
                for bit in rng.sample(range(len(raw) * 8), int(name[-1])):
                    raw[bit // 8] ^= 1 << (bit % 8)
            c["crc_matches"] += (alert.crc16_ccitt_false(raw[:-2])
                                 == int.from_bytes(raw[-2:], "little"))
            c["crc_trials"] += 1
            prefix = (relay[:tactical.RELAY_HEADER] if is_relay else b"") + raw

        decoder = tactical.GatewayStream()
        # Un flux peut contenir les deux espèces, le préfixe nominal sert d'oracle.
        lead, lead_item = (relay, message) if target == wire else (wire, frame)
        if (trial // len(cases)) % 10 == 0:
            split = rng.randrange(1, len(lead))
            leading = decoder.feed(lead[:split]) + decoder.feed(lead[split:])
            counts["lead_trials"] += 1
            counts["nominal_lead"] += leading == [lead_item]
        if name == "ambigu":
            c["alert_reject"] += rejected_as_alert
        cut = rng.randrange(1, len(target))
        seen = decoder.feed(prefix + target[:cut]) + decoder.feed(target[cut:-1])
        seen += decoder.feed(target[-1:])
        consumed = len(prefix) + len(target)
        # Le dernier octet est isolé ; si un candidat chevauche la fin du témoin,
        # mesurer exactement le premier octet supplémentaire nécessaire.
        for _ in range(tactical.RELAY_MAX):
            if expected in seen:
                break
            seen += decoder.feed(b"\0")
            consumed += 1
        recovered = expected in seen
        c["recovered"] += recovered
        c["extra_outputs"] += len(seen) - int(recovered)
        if name == "ambigu":
            c["resolved"] += seen == [message] and rejected_as_alert
        if prefix and recovered:
            c["recovery_bytes"] += consumed
            c["max_bytes"] = max(c["max_bytes"], consumed)
            c["max_after_target"] = max(c["max_after_target"], consumed - len(prefix) - len(target))
    # Toute exception inattendue remonte et fait échouer la commande.
    return dict(streams=STREAMS, unhandled=0, nominal_lead=counts["nominal_lead"], lead_trials=counts["lead_trials"], cases=by_case)


def constant(source, name):
    match = re.search(r"\b" + name + r"\s*=\s*(\d+(?:\.\d+)?)[FU]*\s*;", source)
    if not match:
        raise ValueError(f"Constante introuvable : {name}")
    return float(match[1])


def air_ms(size, sf, bw, coding, preamble):
    symbol = 2 ** sf / bw  # BW en kHz, résultat en ms
    low_rate = int(symbol >= 16)
    groups = math.ceil((8 * size - 4 * sf + 28 + 16) / (4 * (sf - 2 * low_rate)))
    return (preamble + 4.25 + 8 + max(groups, 0) * coding) * symbol


def down_attempt(start, beacon, period, air, payload, header, guard):
    """Tentative à start ; beacon est un départ télémétrique antérieur ou futur."""
    last = beacon + np.floor((start - beacon) / period) * period
    # Après un report de télémétrie, il n'y a aucune émission avant beacon.
    active = (last >= beacon) & (start < last + air)
    header_seen = active & (start >= last + header)
    start = np.where(header_seen, np.minimum(last + air, start + guard), start)
    overlap = active & (start < last + air)
    next_tx = np.maximum(beacon, last + period)
    # Si la Sonde a acquis l'en-tête, la télémétrie attend la fin du message.
    protected = (~overlap) & (next_tx >= start + header)
    end = start + payload
    postponed = np.where(protected, np.minimum(end, next_tx + guard), next_tx)
    next_tx = np.maximum(next_tx, postponed)
    complete = (~overlap) & (next_tx >= end)
    # Prochaine télémétrie après le début du message, même en cas de collision.
    return start, complete, next_tx


def radio():
    cfg = (ROOT / "src/config.h").read_text(encoding="utf-8")
    hal = (ROOT / "src/hal/hal_lora.cpp").read_text(encoding="utf-8")
    sf, bw, cr, preamble = [constant(hal, key) for key in
                            ("kSpreadingFactor", "kBandwidthKhz", "kCodingRate", "kPreambleSymbols")]
    sizes = (alert.FRAME_SIZE, 25, tactical.MSG_MAX)
    times = {size: round(air_ms(size, sf, bw, cr, preamble), 6) for size in sizes}
    air = times[sizes[0]]
    listen, header, guard, sync, wait, repeat_up, repeat_down, ttl, dedup = [
        constant(cfg, key) for key in ("kLoraListenAfterTxMs", "kLoraHeaderAirtimeMs",
        "kLoraRxGuardMaxMs", "kLoraDownSyncWindowMs", "kLoraDownSyncMaxWaitMs",
        "kTacticalRepeatMs", "kTacticalDownRepeatMs", "kTacticalTtlMs", "kTacticalDedupMs")]
    rows = []
    for mode, cadence in (("calme", "kLoraHeartbeatMs"), ("rafale", "kLoraAlertCooldownMs")):
        period = max(constant(cfg, cadence), air + listen)
        for size in sizes[1:]:
            duration = times[size]
            for direction in ("FE 4E", "FE 4D"):
                for per in (0, 10, 25, 40):
                    # Tirages appariés entre PER, tailles et sens.
                    rng = np.random.default_rng(SEED)
                    arrival = rng.uniform(0, period, TRIALS)
                    loss = per / 100
                    if direction == "FE 4E":
                        deadline = arrival + wait
                        first = deadline.copy()
                        for index in range(math.ceil((period + wait) / period) + 1):
                            finish = index * period + air
                            heard = rng.random(TRIALS) >= loss
                            use = heard & (arrival <= finish + sync)
                            first = np.where(use, np.minimum(first, np.maximum(arrival, finish)), first)
                        first, ok1, next_tx = down_attempt(first, 0, period, air, duration, header, guard)
                        second, ok2, _ = down_attempt(first + max(repeat_down, duration), next_tx,
                                                     period, air, duration, header, guard)
                    else:
                        # En rafale, le message part juste après une Trame d'alerte, puis une
                        # autre Trame passe avant sa répétition (LoraTxArbiter, tactical_msg.h).
                        first = np.maximum(arrival, air + listen)
                        free = first + duration + listen
                        second = np.maximum(first + repeat_up, free)
                        telemetry_due = second >= period
                        second = np.where(telemetry_due, np.maximum(period, free) + air + listen, second)
                        ok1 = np.ones(TRIALS, dtype=bool)
                        ok2 = second <= arrival + ttl
                    hit1 = ok1 & (rng.random(TRIALS) >= loss)
                    hit2 = ok2 & (rng.random(TRIALS) >= loss)
                    delivered = hit1 | hit2
                    delays = (np.where(hit1, first, second) + duration - arrival)[delivered]
                    duplicates = hit1 & hit2 & (second - first < dedup)
                    rows.append(dict(mode=mode, direction=direction, size=size, per=per, trials=TRIALS,
                        first=int(hit1.sum()), second_only=int((hit2 & ~hit1).sum()),
                        delivered=int(delivered.sum()), duplicates=int(duplicates.sum()),
                        mean_ms=round(float(delays.mean()), 3) if len(delays) else None,
                        p95_ms=round(float(np.quantile(delays, .95, method="higher")), 3) if len(delays) else None))
    return dict(sf=sf, bw_khz=bw, coding=cr, preamble=preamble, airtime_ms=times, rows=rows)


def candidate_rules():
    """Lire les branches entières et les classes de l'arbre C++ livré."""
    source = (ROOT / "src/core/tinyml_v2_candidate.h").read_text(encoding="utf-8")
    body = re.search(r"static_assert\(kLd2420GateCount == 16U\);(.*?)\n}\n} // namespace bs::core",
                     source, re.S)
    if not body:
        raise ValueError("Fonction v2 introuvable.")
    path, rules = [], []
    for raw in body[1].splitlines():
        line = raw.strip()
        branch = re.fullmatch(r"if \(gates\[(\d+)U\] (<|<=) (\d+)U\) \{", line)
        leaf = re.fullmatch(r"return \{RadarClass::(Absent|Static|Dynamic), \d+U, true\};", line)
        if branch:
            gate, op, limit = branch.groups()
            path.append((int(gate), int(limit), op == "<="))
        elif leaf:
            rules.append((tuple(path), CLASSES.index(leaf[1].lower())))
        elif line == "}":
            path.pop()
        elif line:
            raise ValueError(f"Instruction v2 non reconnue : {line}")
    if path or not rules or rules[-1][0]:
        raise ValueError("Arbre v2 incomplet.")
    return rules


def tinyml():
    captures = [read_capture(path, "terrain")
                for path in sorted((ROOT / "data/field_captures").glob("*.csv"))]
    training = [c for c in captures if c.label != "absent" and c.distance == "60"]
    testing = [c for c in captures if c.label == "absent" or c.distance == "150"]
    if len(training) + len(testing) != len(captures) or not training or not testing:
        raise ValueError("Captures manquantes ou hors protocole de distance.")
    y = np.concatenate([np.full(np.count_nonzero(c.state), CLASSES.index(c.label)) for c in testing])
    d = np.concatenate([c.dist[c.state != 0] for c in testing])
    g = np.concatenate([c.gates[c.state != 0] for c in testing]).astype(int)
    rules = candidate_rules()

    def predictions(values):
        v1 = [CLASSES.index(embedded_tree(cm, energies)) for cm, energies in zip(d, values)]
        v2 = np.full(len(values), -1)
        for predicates, prediction in rules:
            select = v2 == -1
            for gate, limit, inclusive in predicates:
                select &= values[:, gate] <= limit if inclusive else values[:, gate] < limit
            v2[select] = prediction
        return {"v1": np.array(v1), "v2": v2}

    base = predictions(g)
    rng = np.random.default_rng(SEED)
    z = rng.standard_normal(g.shape)
    arrival = rng.random(len(y))
    rows = []
    for kind, levels in (("nominal", (0,)), ("bruit", (5, 10, 20)), ("perte", (10, 25, 40))):
        for level in levels:
            keep = arrival >= (level / 100 if kind == "perte" else 0)
            values = np.rint(g * (1 + z * level / 100)).clip(0, 65535) if kind == "bruit" else g
            for model, pred in predictions(values.astype(int)).items():
                matrix = np.bincount(3 * y[keep] + pred[keep], minlength=9).reshape(3, 3)
                rows.append(dict(kind=kind, level=level, model=model, total=len(y), received=int(keep.sum()),
                    stable=int(((base[model] == pred) & keep).sum()), matrix=matrix.tolist(),
                    false_positive=int(matrix[0, 1:].sum()), empty=int(matrix[0].sum()),
                    presence=int(matrix[1:, 1:].sum()), present_received=int(matrix[1:].sum())))
    return dict(captures={c.name: len(c.state) for c in captures},
                fit=int(sum(np.count_nonzero(c.state) for c in training)),
                bypass=int(sum(np.count_nonzero(c.state == 0) for c in captures)),
                test=len(y), rows=rows)


def pct(n, d):
    return f"{100*n/d:.2f}" if d else "—"


def chart(title, xlabel, ticks, series):
    # Coordonnées physiques identiques pour les versions SVG autonome et embarquée.
    x = lambda t: 70 + 490 * t / ticks[-1]
    y = lambda v: 183 - 138 * v / 100
    parts = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 600 278" role="img" '
             f'aria-label="{escape(title)}"><title>{escape(title)}</title>',
             '<rect width="600" height="278" rx="8" fill="#11151E"/>',
             '<g font-family="inherit" font-size="14" fill="#E2E8F0">',
             f'<text x="24" y="26" font-weight="bold">{escape(title)}</text>']
    for val in (0, 25, 50, 75, 100):
        parts += [f'<path d="M70 {y(val)} H560" stroke="#1F2736"/>',
                  f'<text x="57" y="{y(val)+5}" text-anchor="end">{val}</text>']
    for val in ticks:
        parts.append(f'<text x="{x(val)}" y="205" text-anchor="middle">{val}</text>')
    parts.append(f'<text x="315" y="228" text-anchor="middle">{escape(xlabel)}</text>')
    for i, (label, values) in enumerate(series.items()):
        color = ("#38BDF8", "#10B981")[i]
        points = " ".join(f"{x(t):.2f},{y(v):.2f}" for t, v in zip(ticks, values, strict=True))
        dash = ' stroke-dasharray="8 4"' if i else ""
        parts.append(f'<polyline points="{points}" fill="none" stroke="{color}" stroke-width="3"{dash}/>')
        for t, val in zip(ticks, values):
            parts.append(f'<circle cx="{x(t)}" cy="{y(val)}" r="4" fill="{color}">'
                         f'<title>{escape(label)} · {t} % : {val:.2f} %</title></circle>')
        xx = 65 + i * 255
        parts.append(f'<path d="M{xx} 254 h28" stroke="{color}" stroke-width="3"{dash}/>'
                     f'<text x="{xx+36}" y="259">{escape(label)}</text>')
    return "\n".join(parts + ["</g></svg>"])


def charts(data):
    rows = data["radio"]["rows"]
    lines = {name: [100 * r["delivered"] / r["trials"] for r in rows
                    if r["size"] == 25 and r["direction"] == "FE 4E" and r["mode"] == mode]
             for name, mode in (("Calme", "calme"), ("Rafale continue", "rafale"))}
    radio_svg = chart("Consignes reçues (%) · FE 4E, 25 octets", "Perte radio par paquet (%)",
                      (0, 10, 25, 40), lines)
    lines = {v: [100 * r["presence"] / r["present_received"] for r in data["tinyml"]["rows"]
                 if r["model"] == v and r["kind"] != "perte"] for v in ("v1", "v2")}
    ml_svg = chart("Votes de présence à ≈150 cm (%)", "Bruit relatif des portes · écart-type (%)",
                   (0, 5, 10, 20), lines)
    return {"radio.svg": radio_svg, "tinyml.svg": ml_svg}


def markdown(data):
    p = data["protocol"]
    c = p["cases"]
    dirty = [v for v in c.values() if "recovery_bytes" in v]
    resync = sum(v["recovery_bytes"] for v in dirty) / sum(v["recovered"] for v in dirty)
    out = ["# Banc de stress BlindStorm",
        "Base étudiée : main à a5cc835. Le tour de parole de la Sonde suit le firmware du "
        "27 décembre 2026 (`f888d1b`) : seules les lignes « rafale, FE 4D » ont changé depuis la "
        "campagne. Les mesures logicielles ci-dessous sont reproductibles avec la graine 2026. "
        "Les temps radio sont simulés et les votes radar sont comptés par trame.",
        "## Décodage du flux de la Passerelle",
        f"{p['streams']} flux. {p['nominal_lead']}/{p['lead_trials']} trames nominales initiales décodées. "
        f"{sum(v['extra_outputs'] for v in c.values())} sortie supplémentaire. "
        f"{p['unhandled']} exception non gérée. Resynchronisation après perturbation : "
        f"{resync:.3f} octets en moyenne, {max(v['max_bytes'] for v in dirty)} au maximum.",
        "Dans un flux sur dix de chaque lot, nous insérons une première trame propre fragmentée. Puis viennent une perturbation selon "
        "le lot et un témoin valide (de l'autre type si la première est présente). Nous comparons les objets à l'oracle "
        "(y compris séquence, texte et métadonnées). GatewayStream et les codecs proviennent "
        "de station/alert_frame.py et station/tactical_msg.py. Le dernier octet du témoin est livré "
        "isolément ; si nécessaire, nous prolongeons par des zéros un à un, jusqu'à la taille maximale "
        "d'un relais. La latence part du premier octet perturbé et inclut le témoin complet. "
        "La colonne « après » mesure uniquement le dépassement au-delà du témoin.",
        "| Lot | Flux | Témoins retrouvés | Sorties en trop | CRC fortuits / corps altérés | Reprise moy. / max (o) | Après (max, o) |\n"
        "|---|---:|---:|---:|---:|---:|---:|"]
    for name, v in c.items():
        crc = f"{v['crc_matches']}/{v['crc_trials']}" if v["crc_trials"] else "—"
        latency = f"{v['recovery_bytes']/v['recovered']:.3f} / {v['max_bytes']}" if "max_bytes" in v else "—"
        out[-1] += f"\n| {name} | {v['n']} | {v['recovered']} | {v['extra_outputs']} | {crc} | {latency} | {v.get('max_after_target','—')} |"
    out.extend([f"Ambiguïté résolue : {c['ambigu']['resolved']}/{c['ambigu']['n']} "
        "textes de 17 octets donnant FE 4D de 24 octets (29 avec FE 52). Le codec d'alerte "
        "refuse la version, le codec tactique restitue le texte et le flux USB restitue le message. "
        "La Passerelle C++ n'est pas exécutée ici. Les marqueurs embarqués sont aussi présents "
        "dans uptime_ms des alertes valides.",
        f"CRC fortuits : {sum(v['crc_matches'] for v in c.values())}/{sum(v['crc_trials'] for v in c.values())} "
        f"({pct(sum(v['crc_matches'] for v in c.values()),sum(v['crc_trials'] for v in c.values()))} %). "
        "Le CRC-16/CCITT-FALSE couvre le corps intérieur. Le RSSI et le SNR de l'enveloppe USB "
        "sont hors CRC. Les inversions portent sur des positions distinctes du corps ou du CRC. "
        "Le lot CRC aléatoire remplace les octets à partir de l'offset 5, CRC compris. "
        "Un CRC fortuit et une trame acceptée sont deux événements distincts. "
        "Ces effectifs décrivent ce corpus fini.",
        "## Tour de parole LoRa à 915 MHz",
        "Nous lisons les délais dans src/config.h et les paramètres PHY dans src/hal/hal_lora.cpp. "
        "SF10, BW 125 kHz, CR 4/5, préambule de 8 symboles, en-tête explicite, CRC radio activé. "
        "Un symbole dure 2^SF/BW. Le paquet utilise (8 + 4,25) symboles de préambule, "
        "puis 8 + 5 × max(0, plafond((8L − 4SF + 28 + 16)/(4SF))) symboles de charge "
        "pour L octets (optimisation bas débit inactive ici).",
        " | ".join(f"**{s} o** · {v:.3f} ms" for s,v in data['radio']['airtime_ms'].items()),
        "Un essai injecte une seule commande à phase uniforme dans une période déjà établie. "
        "La télémétrie part toutes les 2 000 ms au calme. En rafale continue, le départ attend "
        "à la fois le cooldown de 500 ms et la fin TX + 250 ms. FE 4E attend la fin d'une "
        "télémétrie décodée (créneau de 40 ms, repli après 2 500 ms). La répétition est due "
        "700 ms après le premier départ. FE 4D part derrière la télémétrie au calme. En rafale, il "
        "part juste après une Trame d'alerte, puis une autre Trame passe avant sa répétition. Il "
        "redevient éligible après 400 ms, sous réserve de la fenêtre RX après émission. "
        "Une file bloquée expire après 15 s. La simulation traite les événements aux frontières "
        "de paquets, avec HEADER_VALID à 170 ms et garde de réception de 900 ms. "
        "Une émission avant acquisition de l'en-tête provoque une collision. Un en-tête acquis "
        "peut protéger un paquet même si le CRC final échoue.",
        "10 000 commandes par ligne. PER indépendant, appliqué aussi aux télémétries de synchronisation. "
        "P1 et P2 seule sont rapportés à toutes les commandes. La livraison est leur somme. "
        "Dédup. = commandes dont les deux copies sont reçues dans les 5 s / commandes livrées. "
        "Moyenne et P95 (quantile empirique supérieur) vont du dépôt de la commande à la fin de "
        "la première réception réussie. Un tiret indique un dénominateur nul.",
        "| Régime | Sens | Octets | PER % | P1 % | P2 seule % | Livraison % | Moy. ms | P95 ms | Dédup. % |\n"
        "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|"])
    for r in data["radio"]["rows"]:
        out[-1] += "\n| " + " | ".join(str(v) for v in (r["mode"], r["direction"], r["size"], r["per"],
            pct(r["first"],TRIALS), pct(r["second_only"],TRIALS), pct(r["delivered"],TRIALS),
            r["mean_ms"] if r["delivered"] else "—", r["p95_ms"] if r["delivered"] else "—",
            pct(r["duplicates"], r["delivered"]))) + " |"
    out.extend(["En rafale indéfinie, une alerte est déjà en attente à chaque réouverture de la "
        "Sonde. Pendant la campagne, la priorité stricte des alertes privait donc FE 4D de ses deux "
        "émissions : 0 % de livraison sur ces huit lignes. Depuis `f888d1b`, la Sonde alterne Trames "
        "d'alerte et messages. Essai réel du 27 décembre 2026, pendant une alerte continue : "
        "14 messages sur 14 sont arrivés au QG. "
        "Le modèle suppose une Passerelle disponible pour la montée, des paquets isolés, "
        "une acquisition idéale hors collision et des commutations instantanées. "
        "Il exclut files concurrentes, pertes corrélées, interférences proches/lointaines et "
        "latences USB. Ni portée en décombres ni acquittement radio mesuré.",
        "## Classifieurs radar v1 et v2",
        "Nous chargeons les cinq CSV de data/field_captures avec read_capture, qui retient "
        "les trames avec énergies. V2 applique les branches entières et l'ordre des feuilles de "
        "tinyml_v2_candidate.h directement. Les captures à 60 cm, utilisées pour apprendre cet arbre "
        "lors de la campagne v2, sont exclues du test. V1 utilise embedded_tree du même outil "
        "analyze_field_bias.py, le miroir du classifieur livré. Le banc historique data/radar_bench "
        "a servi à apprendre v1. Les CSV de démonstration data/simulated sont synthétiques.",
        ", ".join(f"{f} ({n})" for f,n in data["tinyml"]["captures"].items()) + ".",
        f"Après exclusion des {data['tinyml']['bypass']} lignes hors classifieur : "
        f"{data['tinyml']['fit']} trames réservées à l'apprentissage historique, {data['tinyml']['test']} trames de test. "
        "Nous gelons les distances et les modèles. Le bruit gaussien multiplicatif est indépendant "
        "par porte et par ligne (écart-type indiqué, arrondi au compte et saturation uint16). "
        "Les deux modèles partagent les mêmes tirages. Les pertes Bernoulli sont indépendantes des classes. "
        "Une ligne perdue ne produit aucun vote. Stabilité = classe nominale retrouvée / lignes reçues ; "
        "couverture stable = même numérateur / toutes les lignes éligibles. Les perturbations sont "
        "appliquées séparément, à niveaux appariés.",
        "| Perturbation | Modèle | Reçues | FP / vides (%) | Présence / présentes | Stabilité % | Couverture stable % | Matrice 3 × 3 |\n"
        "|---|---|---:|---:|---:|---:|---:|---|"])
    for r in data["tinyml"]["rows"]:
        matrix = " / ".join(", ".join(map(str,row)) for row in r["matrix"])
        out[-1] += (f"\n| {r['kind']} {r['level']} % | {r['model']} | {r['received']} | "
            f"{r['false_positive']}/{r['empty']} ({pct(r['false_positive'],r['empty'])}) | "
            f"{r['presence']}/{r['present_received']} | {pct(r['stable'],r['received'])} | "
            f"{pct(r['stable'],r['total'])} | {matrix} |")
    out.extend(["Matrice : lignes réelles et colonnes prédites dans l'ordre absent, immobile, mobile. "
        "Chaque barre oblique sépare deux lignes. L'écho à 105 cm apparaît dans la pièce vide. "
        "Une seule pièce, un sujet, des trames corrélées et un tirage par niveau limitent "
        "l'interprétation. La stabilité sur les trames reçues après perte est attendue pour "
        "un classifieur sans mémoire. Les votes temporels de ProbeEngine, le silence prolongé "
        "et la confirmation opérateur sortent de cette mesure.",
        "## Reproduire",
        "Depuis la racine du dépôt, utiliser l’environnement Python local de la Station, avec les "
        "dépendances de `station/requirements-ml.txt`. Le banc écrit `results.json`, `tableaux.md`, "
        "`radio.svg` et `tinyml.svg` dans un nouveau répertoire temporaire dont il affiche le chemin. "
        "L’option `--out` permet de choisir la destination. `tableaux.md` est ce rapport.",
        chr(96)*3 + "powershell\n& .\\station\\.venv\\Scripts\\python.exe -X utf8 "
        ".\\station\\tools\\stress_bench.py\n" + chr(96)*3,
        "Références : [briefing jury](JURY_BRIEFING.md), [campagne v2 et parité C++](ML_V2_CANDIDATE_REPORT.md), "
        "[ordonnancement](../src/main.cpp), [tour de parole](../src/core/tactical_msg.cpp)."])
    return "\n\n".join(out) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, help="répertoire des quatre exports")
    args = parser.parse_args()
    data = dict(seed=SEED, protocol=protocol(), radio=radio(), tinyml=tinyml())
    dest = args.out or Path(tempfile.mkdtemp(prefix="blindstorm-bench-"))
    dest.mkdir(parents=True, exist_ok=True)
    for name, content in {"results.json": json.dumps(data, ensure_ascii=False, indent=2),
                          "tableaux.md": markdown(data), **charts(data)}.items():
        (dest / name).write_text(content, encoding="utf-8", newline="\n")
    print(dest.resolve())


if __name__ == "__main__":
    main()
