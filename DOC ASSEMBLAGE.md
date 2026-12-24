# Documentation Matérielle de Référence — BlindStorm

Document de référence complet du montage breadboard validé avant et après mise sous tension. À utiliser pour toute vérification rapide, maintenance ou reconnexion en cas de débranchement accidentel pendant le hackathon.

> **Règles de sécurité absolues avant toute manipulation :**
> 1. **Toujours débrancher le câble USB-C** avant de déplacer, retirer ou replanter un fil ou un composant.
> 2. **Antenne `915 MHz` obligatoire :** ne jamais alimenter la Heltec V4.3 sans son antenne vissée sur le connecteur SMA (risque de destruction de l'étage RF).
> 3. **Broche `j62` (`5V`) strictement vide :** le radar `HLK-LD2420` et le `MPU-6050` fonctionnent en **`3.3 V` strict** (max `3.6 V` pour le radar).
> 4. **Antenne `915 MHz` et pigtail loin du piézo :** toujours les placer du côté opposé à l'étage `LMC6482AIN` (zone `13`–`22`) et aux fils du piézo, sur breadboard, plaque perforée et en démo. Sinon les salves LoRa sont redressées en faux chocs (~`900`–`1000` comptes) qui relancent eux-mêmes l'émission : boucle auto-entretenue, quel que soit le seuil.

---

## 1. Convention d'orientation de la breadboard

* **Orientation :** Breadboard posée à l'horizontale, **port USB-C de la Heltec V4.3 à droite**, numérotation des rangées de **`1` (à gauche)** à **`63` (à droite)**.
* **Moitié haute (côté MPU-6050) :** colonnes **`f` à `j`** (de bas en haut).
  * Rail supérieur : ligne **rouge `+` (`3.3 V`)** côté intérieur (près de `j`), ligne **bleue `-` (`GND`)** sur le bord extérieur.
* **Moitié basse (côté piézo, devant vous) :** colonnes **`e` à `a`** (de haut en bas).
  * Rail inférieur : ligne **bleue `-` (`GND`)** côté intérieur (près de `a`), ligne **rouge `+` (`3.3 V`)** sur le bord extérieur.
* **Continuité des rails :** Les deux rails rouges (`+`) sont reliés par un fil pont noir (`3.3 V` commun). Les deux rails bleus (`-`) sont reliés en interne par les deux broches `GND` de la Heltec (`a63` et `j63`).

---

## 2. Heltec WiFi LoRa 32 V4.3 (ESP32-S3) — Placement et Alimentation

* **Emplacement :** Rangées **`46` (gauche)** à **`63` (droite, côté USB-C)**.
* **Colonnes accessibles :** **`a`** (en bas) et **`j`** (en haut).
* **Port série validé (Windows) :** **`COM7`**.

### Connexions d'alimentation des rails

| Broche Heltec | Coordonnée | Couleur de fil | Destination | Rôle |
| :--- | :---: | :--- | :--- | :--- |
| **`3V3`** | **`a62`** | Orange | Rail rouge **`+`** (bas) | Alimentation `3.3 V` |
| **`GND`** | **`a63`** | Bleu | Rail bleu **`-`** (bas) | Masse commune (`GND`) |
| **`GND`** | **`j63`** | Rouge | Rail bleu **`-`** (haut) | Masse commune (`GND`) |
| **`5V`** | **`j62`** | *Aucun* | **Vide (non connecté)** | Ne jamais relier au rail `3.3 V` |
| *Pont `3.3 V`* | Rail `+` bas (~`58`) | Noir | Rail `+` haut (~`57`) | Relie les deux rails rouges `3.3 V` |

### Repérage rapide par comptage des trous (colonne `a`, de gauche `46` à droite `63`)

En cas de fil arraché côté Heltec (colonne `a`), compter simplement les trous vides depuis le bord gauche de la carte (`a46`) :

* `a46`, `a47`, `a48` → **3 trous vides**
* **`a49`** → Fil **violet** (Piézo → `GPIO4`)
* `a50`, `a51`, `a52` → **3 trous vides**
* **`a53`** → Fil **jaune** (Radar `OT2` → `GPIO38`)
* `a54`, `a55` → **2 trous vides**
* **`a56`** → Fil **rouge** (Radar `OT1` → `GPIO41`)
* **`a57`** → Fil **vert** (Radar `RX` → `GPIO42`)
* `a58` à `a61` → **4 trous vides**
* **`a62`** → Fil **orange** (`3V3` → rail rouge `+`)
* **`a63`** → Fil **bleu** (`GND` → rail bleu `-`)

---

## 3. Capteur IMU — MPU-6050 (Bus I2C `Wire1`)

* **Emplacement :** Planté dans la **colonne `i`**, de **`i42` (`VCC`, à droite)** à **`i35` (`INT`, à gauche)**, laissant la **colonne `j`** libre pour les fils.
* **Adresse I2C :** **`0x68`** (`AD0` non connecté).

| Broche MPU-6050 | Trou libre | Couleur de fil | Destination | Broche ESP32 |
| :--- | :---: | :--- | :---: | :--- |
| **`VCC`** | `j42` | Rouge | Rail rouge **`+`** (haut) | `3.3 V` |
| **`GND`** | `j41` | Vert | Rail bleu **`-`** (haut) | `GND` |
| **`SCL`** | `j40` | Orange | **`j50`** | `GPIO48` (`Wire1 SCL`) |
| **`SDA`** | `j39` | Bleu | **`j51`** | `GPIO47` (`Wire1 SDA`) |
| `XDA`, `XCL`, `AD0`, `INT` | `j38`–`j35` | *Aucun* | *Non connectées* | — |

---

## 4. Radar 24 GHz — HLK-LD2420 (`UART1` + Présence)

* **Emplacement :** Posé **hors de la breadboard**, face antennes dégagée, loin des pattes métalliques du montage piézo.
* **Vérification visuelle :** Toujours lire la sérigraphie **`3V3` / `GND` / `OT1` / `RX` / `OT2`** directement sur la **face antennes** en cas de débranchement du connecteur 5 broches.

| Broche Radar | Couleur de fil | Destination | Broche ESP32 | Fonction |
| :--- | :--- | :---: | :--- | :--- |
| **`3V3`** | Marron foncé / noir | Rail rouge **`+`** | `3.3 V` | Alimentation **`3.3 V` strict** |
| **`GND`** | Marron clair | Rail bleu **`-`** | `GND` | Masse commune |
| **`OT1`** *(TX radar)* | Rouge | **`a56`** | `GPIO41` (`UART1 RX`) | Réception données série |
| **`RX`** *(RX radar)* | Vert | **`a57`** | `GPIO42` (`UART1 TX`) | Envoi commandes série |
| **`OT2`** *(Sortie logique)* | Jaune | **`a53`** | `GPIO38` (`kPinRadarOut`) | Détection présence (`0`/`1`) |

---

## 5. Capteur Piézo `35 mm` et Étage de Protection (`ADC1` / `GPIO4`)

* **Zone breadboard :** Rangées **`31` à `25`**, colonnes **`a` à `e`** (moitié basse).
* **Rôle électrique :** Polarise le piézo à mi-tension (**`~1.65 V`**, mesuré **`1.69 V`**) et écrête toute surtension au-delà de `3.3 V` ou sous `0 V` avant d'entrer sur **`GPIO4`**.
* **Liberté sur les rails :** Toutes les pattes allant vers un rail (`+` rouge ou `-` bleu) peuvent être décalées librement le long du **même rail de couleur** pour espacer les composants, à condition que l'autre patte reste sur sa **rangée numérotée exacte** (`31`, `30`, `28` ou `25`) et que le **sens des diodes** soit conservé.

| Composant | Repère / Code couleur (`±1 %`) | Broche 1 (zone `a`–`e`) | Broche 2 (rangée ou rail) | Rôle |
| :--- | :--- | :---: | :---: | :--- |
| **Piézo `35 mm`** | Fil **rouge** (centre céramique) | **`e30`** | — | Signal brut du piézo |
| **Piézo `35 mm`** | Fil **noir** (bord doré laiton) | **`e31`** | — | Masse du disque piézo |
| **Strap `0 Ω` #1** | 1 anneau noir | **`a31`** | **Rail bleu `-`** | Relie la masse du piézo à `GND` |
| **Résistance `1 MΩ`** | Marron–Noir–Noir–Jaune–Marron | **`d30`** | **`d31`** | Résistance de charge/décharge parallèle |
| **Résistance `100 kΩ` #1** | Marron–Noir–Noir–Orange–Marron | **`b30`** | **Rail rouge `+`** | Demi-pont supérieur (`3.3 V`) |
| **Résistance `100 kΩ` #2** | Marron–Noir–Noir–Orange–Marron | **`a30`** | **Rail bleu `-`** | Demi-pont inférieur (`GND`) |
| **Strap `0 Ω` #2** | 1 anneau noir | **`c30`** | **`c28`** | Liaison vers le nœud d'écrêtage |
| **Diode `1N4148` #1** | Verre, **anneau noir = Cathode** | **`b25`** *(ou `b28`)* — **sans anneau** | **Rail rouge `+`** — **AVEC anneau noir** | Écrêtage des pics au-dessus de `3.3 V` |
| **Diode `1N4148` #2** | Verre, **anneau noir = Cathode** | **`a28`/`b28`** — **AVEC anneau noir** | **Rail bleu `-`** — **sans anneau** | Écrêtage des pics sous `0 V` |
| **Résistance `10 kΩ`** | Marron–Noir–Noir–Rouge–Marron | **`e28`** | **`e25`** | Limitation de courant vers l'ESP32 |
| **Liaison ADC** | Fil orange (`a25`) + raccord `0 Ω` isolé + fil violet (`a49`) *(ou 1 fil M-M `< 2 Ω`)* | **`a25`** | **`a49`** | Entrée **`GPIO4`** (`ADC1`) |

> **Point de vigilance :** Le raccord `0 Ω` entre le fil orange (`a25`) et le fil violet (`a49`) doit toujours rester **isolé** (ruban adhésif) et éloigné du connecteur métallique doré SMA de l'antenne (`GND`).

---

## 6. Synthèse du mappage GPIO (Référence Firmware)

| Fonction BlindStorm | Capteur / Périphérique | Broche ESP32-S3 | Coordonnée Breadboard | Interface / Notes |
| :--- | :--- | :---: | :---: | :--- |
| **Signal Piézo** | Piézo `35 mm` + protection | **`GPIO4`** | `a49` | `ADC1`, atténuation `11 dB`, repos `~1690 mV` |
| **Présence Radar** | `HLK-LD2420` (`OT2`) | **`GPIO38`** | `a53` | Entrée numérique (`INPUT`) |
| **Radar RX (ESP)** | `HLK-LD2420` (`OT1`) | **`GPIO41`** | `a56` | `Serial1` RX (`115200` bauds) |
| **Radar TX (ESP)** | `HLK-LD2420` (`RX`) | **`GPIO42`** | `a57` | `Serial1` TX (`115200` bauds) |
| **IMU I2C SDA** | `MPU-6050` (`SDA`) | **`GPIO47`** | `j51` | `Wire1` (séparé de l'OLED Heltec), addr `0x68` |
| **IMU I2C SCL** | `MPU-6050` (`SCL`) | **`GPIO48`** | `j50` | `Wire1` (`400 kHz`) |

---

## 7. Valeurs de contrôle validées au multimètre (`XL830L`)

Cordons du multimètre : **noir dans `COM`**, **rouge dans `VΩmA`**.

### A. Contrôles hors tension (USB-C débranché — Obligatoires après toute modification)

| Test | Calibre `XL830L` | Points de mesure | Plage attendue | Valeur validée |
| :--- | :---: | :--- | :--- | :--- |
| **1. Absence de court-circuit** | Continuité `•)))/►|` (ou `200 Ω`) | Rail rouge `+` ↔ Rail bleu `-` *(dans les deux sens)* | **Aucun bip** *(valeurs variables `400`–`800` normales)* | **Validé (aucun bip, `~400`/`800`)** |
| **2. Masse du piézo** | Continuité `•)))/►|` (ou `200 Ω`) | Bord doré laiton du piézo ↔ Rail bleu `-` côté Heltec | **Bip franc (`< 5 Ω`)** | **Validé (bip franc)** |
| **3. Sens Diode #1 (`+`)** | Mode diode `•)))/►|` | Pointe rouge sur `25`/`28`, pointe noire sur rail `+` | **`550` à `750`** *(et `1` en inversant)* | **Validé** |
| **4. Sens Diode #2 (`-`)** | Mode diode `•)))/►|` | Pointe rouge sur rail `-`, pointe noire sur `28` | **`550` à `750`** *(et `1` en inversant)* | **Validé** |
| **5. Chaîne piézo complète** | **`200k`** (zone jaune `Ω`) | Pointe rouge sur **`a49`**, pointe noire sur rail bleu `-` | **`55 kΩ` à `105 kΩ`** *(jamais `0` ni `1`)* | **Validé (`~80 kΩ`)** |

### B. Contrôles sous tension (USB-C branché au PC)

| Test | Calibre `XL830L` | Points de mesure | Plage attendue | Valeur validée |
| :--- | :---: | :--- | :--- | :--- |
| **1. Rail `3.3 V`** | **`20`** (zone blanche `V⎓`) | Pointe rouge sur rail `+`, pointe noire sur rail `-` | **`3.20 V` à `3.38 V`** | **`3.34 V`** |
| **2. Polarisation piézo** | **`20`** (zone blanche `V⎓`) | Pointe rouge sur **`a49`** (ou `a25`), pointe noire sur rail `-` | **`1.55 V` à `1.70 V`** | **`1.69 V`** |
| **3. État thermique** | Toucher bref (15 s) | Heltec, MPU-6050, Radar `HLK-LD2420` | Aucune brûlure ni odeur | **Radar tiède/légèrement chaud (normal), MPU tiède, aucune odeur** |
| **4. Port USB Windows** | Gestionnaire de périphériques | Ports (COM et LPT) | Port série détecté sans erreur | **`COM7`** |

### C. Repère rapide des résistances hors circuit (en cas de remplacement)

Mesurer **hors breadboard** sur surface isolante, sans toucher les pattes avec les doigts :

| Valeur | Calibre `XL830L` (zone jaune `Ω`) | Lecture attendue (`±1 %`) |
| :--- | :---: | :--- |
| **`0 Ω`** *(strap)* | **`200`** | `00.3` à `01.5` *(cordons)* |
| **`10 kΩ`** | **`20k`** | `9.9` à `10.1` |
| **`100 kΩ`** | **`200k`** | `99.0` à `101.0` |
| **`1 MΩ`** | **`2M`** | `0.99` à `1.01` |

---

## 8. Procédure de secours en cas de déconnexion accidentelle

1. **Débrancher l'USB-C immédiatement.**
2. Replanter le fil ou le composant d'après les tableaux ci-dessus (attention au sens des diodes `1N4148` et à bien garder une `100 kΩ` sur `+` et l'autre sur `-`).
3. Vérifier visuellement : antenne `915 MHz` vissée et, avec son pigtail, du côté opposé à la zone `13`–`22` et aux fils du piézo, `j62` (`5V`) vide, raccord `0 Ω` isolé, face antennes du radar (`3V3` sur `+`, `GND` sur `-`).
4. Refaire les **2 tests express hors tension** : **aucun bip** entre `+` et `-`, puis **`~80 kΩ`** (entre `55` et `105 kΩ`) sur **`a49`** en calibre `200k Ω`.
5. Rebrancher l'USB-C et confirmer **`~3.34 V`** sur le rail `+` et **`~1.69 V`** sur **`a49`** en calibre `20 V⎓`.