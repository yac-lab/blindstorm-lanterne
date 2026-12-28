# Banc de stress BlindStorm

Base étudiée : main à a5cc835. Le tour de parole de la Sonde suit le firmware du 27 décembre 2026 (`f888d1b`) : seules les lignes « rafale, FE 4D » ont changé depuis la campagne. Les mesures logicielles ci-dessous sont reproductibles avec la graine 2026. Les temps radio sont simulés et les votes radar sont comptés par trame.

## Décodage du flux de la Passerelle

100000 flux. 10000/10000 trames nominales initiales décodées. 0 sortie supplémentaire. 0 exception non gérée. Resynchronisation après perturbation : 49.644 octets en moyenne, 120 au maximum.

Dans un flux sur dix de chaque lot, nous insérons une première trame propre fragmentée. Puis viennent une perturbation selon le lot et un témoin valide (de l'autre type si la première est présente). Nous comparons les objets à l'oracle (y compris séquence, texte et métadonnées). GatewayStream et les codecs proviennent de station/alert_frame.py et station/tactical_msg.py. Le dernier octet du témoin est livré isolément ; si nécessaire, nous prolongeons par des zéros un à un, jusqu'à la taille maximale d'un relais. La latence part du premier octet perturbé et inclut le témoin complet. La colonne « après » mesure uniquement le dépassement au-delà du témoin.

| Lot | Flux | Témoins retrouvés | Sorties en trop | CRC fortuits / corps altérés | Reprise moy. / max (o) | Après (max, o) |
|---|---:|---:|---:|---:|---:|---:|
| alerte | 10000 | 10000 | 0 | — | — | — |
| relais | 10000 | 10000 | 0 | — | — | — |
| ambigu | 10000 | 10000 | 0 | — | — | — |
| bruit | 10000 | 10000 | 0 | — | 43.904 / 89 | 6 |
| tronqué | 10000 | 10000 | 0 | — | 42.505 / 119 | 26 |
| marqueurs | 10000 | 10000 | 0 | — | 34.395 / 66 | 5 |
| bit1 | 10000 | 10000 | 0 | 0/10000 | 56.631 / 120 | 18 |
| bit2 | 10000 | 10000 | 0 | 0/10000 | 56.910 / 120 | 19 |
| bit3 | 10000 | 10000 | 0 | 0/10000 | 56.576 / 120 | 18 |
| crc aléatoire | 10000 | 10000 | 0 | 0/10000 | 56.589 / 120 | 8 |

Ambiguïté résolue : 10000/10000 textes de 17 octets donnant FE 4D de 24 octets (29 avec FE 52). Le codec d'alerte refuse la version, le codec tactique restitue le texte et le flux USB restitue le message. La Passerelle C++ n'est pas exécutée ici. Les marqueurs embarqués sont aussi présents dans uptime_ms des alertes valides.

CRC fortuits : 0/40000 (0.00 %). Le CRC-16/CCITT-FALSE couvre le corps intérieur. Le RSSI et le SNR de l'enveloppe USB sont hors CRC. Les inversions portent sur des positions distinctes du corps ou du CRC. Le lot CRC aléatoire remplace les octets à partir de l'offset 5, CRC compris. Un CRC fortuit et une trame acceptée sont deux événements distincts. Ces effectifs décrivent ce corpus fini.

## Tour de parole LoRa à 915 MHz

Nous lisons les délais dans src/config.h et les paramètres PHY dans src/hal/hal_lora.cpp. SF10, BW 125 kHz, CR 4/5, préambule de 8 symboles, en-tête explicite, CRC radio activé. Un symbole dure 2^SF/BW. Le paquet utilise (8 + 4,25) symboles de préambule, puis 8 + 5 × max(0, plafond((8L − 4SF + 28 + 16)/(4SF))) symboles de charge pour L octets (optimisation bas débit inactive ici).

**24 o** · 370.688 ms | **25 o** · 411.648 ms | **55 o** · 657.408 ms

Un essai injecte une seule commande à phase uniforme dans une période déjà établie. La télémétrie part toutes les 2 000 ms au calme. En rafale continue, le départ attend à la fois le cooldown de 500 ms et la fin TX + 250 ms. FE 4E attend la fin d'une télémétrie décodée (créneau de 40 ms, repli après 2 500 ms). La répétition est due 700 ms après le premier départ. FE 4D part derrière la télémétrie au calme. En rafale, il part juste après une Trame d'alerte, puis une autre Trame passe avant sa répétition. Il redevient éligible après 400 ms, sous réserve de la fenêtre RX après émission. Une file bloquée expire après 15 s. La simulation traite les événements aux frontières de paquets, avec HEADER_VALID à 170 ms et garde de réception de 900 ms. Une émission avant acquisition de l'en-tête provoque une collision. Un en-tête acquis peut protéger un paquet même si le CRC final échoue.

10 000 commandes par ligne. PER indépendant, appliqué aussi aux télémétries de synchronisation. P1 et P2 seule sont rapportés à toutes les commandes. La livraison est leur somme. Dédup. = commandes dont les deux copies sont reçues dans les 5 s / commandes livrées. Moyenne et P95 (quantile empirique supérieur) vont du dépôt de la commande à la fin de la première réception réussie. Un tiret indique un dénominateur nul.

| Régime | Sens | Octets | PER % | P1 % | P2 seule % | Livraison % | Moy. ms | P95 ms | Dédup. % |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| calme | FE 4E | 25 | 0 | 100.00 | 0.00 | 100.00 | 1374.776 | 2272.909 | 100.00 |
| calme | FE 4E | 25 | 10 | 88.19 | 10.47 | 98.66 | 1602.583 | 2911.648 | 78.75 |
| calme | FE 4E | 25 | 25 | 70.96 | 21.09 | 92.05 | 1912.062 | 3611.648 | 54.76 |
| calme | FE 4E | 25 | 40 | 55.57 | 24.76 | 80.33 | 2175.11 | 3611.648 | 38.39 |
| calme | FE 4D | 25 | 0 | 100.00 | 0.00 | 100.00 | 504.415 | 917.396 | 100.00 |
| calme | FE 4D | 25 | 10 | 90.20 | 8.75 | 98.95 | 580.011 | 1236.318 | 81.77 |
| calme | FE 4D | 25 | 25 | 75.27 | 18.21 | 93.48 | 672.727 | 1693.984 | 59.69 |
| calme | FE 4D | 25 | 40 | 59.50 | 24.08 | 83.58 | 753.874 | 1693.984 | 42.04 |
| calme | FE 4E | 55 | 0 | 100.00 | 0.00 | 100.00 | 1620.536 | 2518.669 | 100.00 |
| calme | FE 4E | 55 | 10 | 88.19 | 10.33 | 98.52 | 1845.341 | 3157.408 | 77.30 |
| calme | FE 4E | 55 | 25 | 70.96 | 20.18 | 91.14 | 2139.865 | 3857.408 | 52.57 |
| calme | FE 4E | 55 | 40 | 55.57 | 23.03 | 78.60 | 2386.988 | 3857.408 | 36.01 |
| calme | FE 4D | 55 | 0 | 100.00 | 0.00 | 100.00 | 750.175 | 1163.156 | 100.00 |
| calme | FE 4D | 55 | 10 | 90.20 | 8.75 | 98.95 | 854.592 | 1943.665 | 81.77 |
| calme | FE 4D | 55 | 25 | 75.27 | 18.21 | 93.48 | 980.836 | 2185.504 | 59.69 |
| calme | FE 4D | 55 | 40 | 59.50 | 24.08 | 83.58 | 1092.867 | 2185.504 | 42.04 |
| rafale | FE 4E | 25 | 0 | 100.00 | 0.00 | 100.00 | 683.373 | 961.975 | 100.00 |
| rafale | FE 4E | 25 | 10 | 89.76 | 9.18 | 98.94 | 827.016 | 1586.405 | 81.35 |
| rafale | FE 4E | 25 | 25 | 74.24 | 19.26 | 93.50 | 1050.351 | 2134.768 | 58.84 |
| rafale | FE 4E | 25 | 40 | 58.49 | 24.39 | 82.88 | 1295.514 | 2665.184 | 42.21 |
| rafale | FE 4D | 25 | 0 | 100.00 | 0.00 | 100.00 | 718.658 | 996.665 | 100.00 |
| rafale | FE 4D | 25 | 10 | 90.20 | 8.75 | 98.95 | 831.983 | 1971.327 | 81.77 |
| rafale | FE 4D | 25 | 25 | 75.27 | 18.21 | 93.48 | 967.976 | 2167.092 | 59.69 |
| rafale | FE 4D | 25 | 40 | 59.50 | 24.08 | 83.58 | 1087.625 | 2206.12 | 42.04 |
| rafale | FE 4E | 55 | 0 | 100.00 | 0.00 | 100.00 | 929.133 | 1207.735 | 0.00 |
| rafale | FE 4E | 55 | 10 | 89.76 | 0.00 | 89.76 | 999.299 | 1595.985 | 0.00 |
| rafale | FE 4E | 55 | 25 | 74.24 | 0.06 | 74.30 | 1135.363 | 2053.488 | 0.00 |
| rafale | FE 4E | 55 | 40 | 58.49 | 0.19 | 58.68 | 1312.393 | 2555.047 | 0.00 |
| rafale | FE 4D | 55 | 0 | 100.00 | 0.00 | 100.00 | 964.418 | 1242.425 | 100.00 |
| rafale | FE 4D | 55 | 10 | 90.20 | 8.75 | 98.95 | 1099.475 | 2462.847 | 81.77 |
| rafale | FE 4D | 55 | 25 | 75.27 | 18.21 | 93.48 | 1261.61 | 2658.612 | 59.69 |
| rafale | FE 4D | 55 | 40 | 59.50 | 24.08 | 83.58 | 1404.19 | 2697.64 | 42.04 |

En rafale indéfinie, une alerte est déjà en attente à chaque réouverture de la Sonde. Pendant la campagne, la priorité stricte des alertes privait donc FE 4D de ses deux émissions : 0 % de livraison sur ces huit lignes. Depuis `f888d1b`, la Sonde alterne Trames d'alerte et messages. Essai réel du 27 décembre 2026, pendant une alerte continue : 14 messages sur 14 sont arrivés au QG. Le modèle suppose une Passerelle disponible pour la montée, des paquets isolés, une acquisition idéale hors collision et des commutations instantanées. Il exclut files concurrentes, pertes corrélées, interférences proches/lointaines et latences USB. Ni portée en décombres ni acquittement radio mesuré.

## Classifieurs radar v1 et v2

Nous chargeons les cinq CSV de data/field_captures avec read_capture, qui retient les trames avec énergies. V2 applique les branches entières et l'ordre des feuilles de tinyml_v2_candidate.h directement. Les captures à 60 cm, utilisées pour apprendre cet arbre lors de la campagne v2, sont exclues du test. V1 utilise embedded_tree du même outil analyze_field_bias.py, le miroir du classifieur livré. Le banc historique data/radar_bench a servi à apprendre v1. Les CSV de démonstration data/simulated sont synthétiques.

absent_campagne_jury_20261205-222213.csv (142), dynamic_campagne_jury_20261205-223005.csv (143), dynamic_campagne_jury_20261205-223118.csv (142), static_campagne_jury_20261205-222733.csv (142), static_campagne_jury_20261205-222849.csv (143).

Après exclusion des 39 lignes hors classifieur : 285 trames réservées à l'apprentissage historique, 388 trames de test. Nous gelons les distances et les modèles. Le bruit gaussien multiplicatif est indépendant par porte et par ligne (écart-type indiqué, arrondi au compte et saturation uint16). Les deux modèles partagent les mêmes tirages. Les pertes Bernoulli sont indépendantes des classes. Une ligne perdue ne produit aucun vote. Stabilité = classe nominale retrouvée / lignes reçues ; couverture stable = même numérateur / toutes les lignes éligibles. Les perturbations sont appliquées séparément, à niveaux appariés.

| Perturbation | Modèle | Reçues | FP / vides (%) | Présence / présentes | Stabilité % | Couverture stable % | Matrice 3 × 3 |
|---|---|---:|---:|---:|---:|---:|---|
| nominal 0 % | v1 | 388 | 0/103 (0.00) | 114/285 | 100.00 | 100.00 | 103, 0, 0 / 128, 0, 15 / 43, 0, 99 |
| nominal 0 % | v2 | 388 | 11/103 (10.68) | 273/285 | 100.00 | 100.00 | 92, 11, 0 / 12, 29, 102 / 0, 0, 142 |
| bruit 5 % | v1 | 388 | 0/103 (0.00) | 113/285 | 99.74 | 99.74 | 103, 0, 0 / 128, 0, 15 / 44, 0, 98 |
| bruit 5 % | v2 | 388 | 11/103 (10.68) | 273/285 | 99.48 | 99.48 | 92, 11, 0 / 12, 27, 104 / 0, 0, 142 |
| bruit 10 % | v1 | 388 | 0/103 (0.00) | 111/285 | 99.23 | 99.23 | 103, 0, 0 / 128, 0, 15 / 46, 0, 96 |
| bruit 10 % | v2 | 388 | 11/103 (10.68) | 272/285 | 98.71 | 98.71 | 92, 11, 0 / 13, 28, 102 / 0, 0, 142 |
| bruit 20 % | v1 | 388 | 0/103 (0.00) | 106/285 | 96.91 | 96.91 | 103, 0, 0 / 128, 0, 15 / 51, 0, 91 |
| bruit 20 % | v2 | 388 | 11/103 (10.68) | 272/285 | 97.42 | 97.42 | 92, 11, 0 / 13, 27, 103 / 0, 0, 142 |
| perte 10 % | v1 | 346 | 0/92 (0.00) | 99/254 | 100.00 | 89.18 | 92, 0, 0 / 117, 0, 12 / 38, 0, 87 |
| perte 10 % | v2 | 346 | 10/92 (10.87) | 242/254 | 100.00 | 89.18 | 82, 10, 0 / 12, 26, 91 / 0, 0, 125 |
| perte 25 % | v1 | 280 | 0/73 (0.00) | 76/207 | 100.00 | 72.16 | 73, 0, 0 / 101, 0, 10 / 30, 0, 66 |
| perte 25 % | v2 | 280 | 7/73 (9.59) | 196/207 | 100.00 | 72.16 | 66, 7, 0 / 11, 21, 79 / 0, 0, 96 |
| perte 40 % | v1 | 226 | 0/53 (0.00) | 64/173 | 100.00 | 58.25 | 53, 0, 0 / 82, 0, 7 / 27, 0, 57 |
| perte 40 % | v2 | 226 | 7/53 (13.21) | 162/173 | 100.00 | 58.25 | 46, 7, 0 / 11, 18, 60 / 0, 0, 84 |

Matrice : lignes réelles et colonnes prédites dans l'ordre absent, immobile, mobile. Chaque barre oblique sépare deux lignes. L'écho à 105 cm apparaît dans la pièce vide. Une seule pièce, un sujet, des trames corrélées et un tirage par niveau limitent l'interprétation. La stabilité sur les trames reçues après perte est attendue pour un classifieur sans mémoire. Les votes temporels de ProbeEngine, le silence prolongé et la confirmation opérateur sortent de cette mesure.

## Reproduire

Depuis la racine du dépôt, utiliser l’environnement Python local de la Station, avec les dépendances de `station/requirements-ml.txt`. Le banc écrit `results.json`, `tableaux.md`, `radio.svg` et `tinyml.svg` dans un nouveau répertoire temporaire dont il affiche le chemin. L’option `--out` permet de choisir la destination. `tableaux.md` est ce rapport.

```powershell
& .\station\.venv\Scripts\python.exe -X utf8 .\station\tools\stress_bench.py
```

Références : [briefing jury](JURY_BRIEFING.md), [campagne v2 et parité C++](ML_V2_CANDIDATE_REPORT.md), [ordonnancement](../src/main.cpp), [tour de parole](../src/core/tactical_msg.cpp).
