# Assemblage de la Sonde — BlindStorm

Repères de la breadboard de la Sonde avec l’étage actif LMC6482AIN. Voir le [brochage et les règles électriques](pinmap.md), l’[inventaire](inventory.md) et le [diagnostic au banc](diagnostic-sonde.md).

> **Règles de sécurité absolues avant toute manipulation :**
> 1. **Toujours débrancher le câble USB-C** avant de déplacer, retirer ou replanter un fil ou un composant.
> 2. **Antenne `915 MHz` obligatoire :** ne jamais alimenter la Heltec V4.3 sans son antenne vissée sur le connecteur SMA (risque de destruction de l'étage RF).
> 3. **Broche `j62` (`5V`) strictement vide :** le radar `HLK-LD2420` et le `MPU-6050` fonctionnent en **`3.3 V` strict** (max `3.6 V` pour le radar).
> 4. **Antenne `915 MHz` et pigtail :** les garder du côté opposé à la zone `13–22` (LMC6482AIN et fils du piézo). Le redressement des salves LoRa à l’entrée haute impédance peut produire de faux chocs de `900–1000` comptes. Chaque faux choc peut relancer une émission et entretenir la boucle.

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
* **Port série observé au banc (Windows) :** **`COM7`** sur ce poste. Vérifier le port attribué à la Sonde.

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
* **`a49`** → Fil **violet** (sortie protégée `a13` → `GPIO4`)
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

## 5. Écoute structurelle — étage actif LMC6482AIN (`GPIO4` / `ADC1`)

L’ampli B du LMC6482AIN (DIP-8) tamponne le point milieu du diviseur `3V3`–`GND`. Le point milieu va sur `IN+ B` et la sortie `OUT B` est rebouclée sur `IN− B` pour former un suiveur. Le circuit est alimenté entre `3V3` et `GND`. La sortie du suiveur fournit `Vref` (~`1,65 V`) à la rangée 20.

L’ampli A fonctionne en non-inverseur autour de `Vref`. `Rg` revient à `Vref` et le gain vaut `1 + 47 kΩ / 10 kΩ = 5,7×`. Le fil noir du disque va sur `Vref`. La résistance de `1 MΩ` ramène le fil rouge au même potentiel continu, soit environ `0 V DC` aux bornes du disque au repos.

### Repères confirmés (zone 13–22)

| Fonction | Trous confirmés | Rôle |
| --- | --- | --- |
| Broches ampli A | `e15` = broche 1 (`OUT A`), `e16` = broche 2 (`IN− A`), `e17` = broche 3 (`IN+ A`) | Sortie, contre-réaction, entrée signal |
| Alimentation `V+` (broche 8) | Résistance de `0 Ω` entre la rangée 15, côté `f–j`, et le rail rouge `+` (`3V3`) | Sert de pont, à la place d’un fil : relie directement `V+` au `3V3`. |
| Sortie du suiveur B | Fil M-M jaune `a20–h16` | Ramène `OUT B` à `Vref` sur la rangée 20. Mesure sur `e20` de `1,64–1,69 V`. |
| Disque piézo 35 mm | Rouge `e22`, noir `e20` ou `b20` | Le fil noir rejoint `Vref` sur la rangée 20. |
| Polarisation du disque | `1 MΩ` entre `c20` et `c22` | Ramène le signal à `Vref` au repos. |
| Entrée ampli A | `10 kΩ` entre `b22` et `b17` | Relie le signal du disque à `IN+ A`. |
| Diode de protection d’entrée | `1N4148`, cathode (anneau noir) en `d17`, anode au rail bleu `−` | Protège l’entrée `IN+ A` des excursions négatives. |
| Contre-réaction `Rf` | `47 kΩ` entre `c16` et `c15` | Relie `IN− A` à `OUT A`. |
| Gain `Rg` | `10 kΩ` entre `d20` et `d16` | Relie `IN− A` à `Vref`. |
| Sortie protégée | `1 kΩ` entre `a15` et `a13`, puis fil `a13 → a49` | Liaison vers `GPIO4 / ADC1`. Mesure au repos en `a13` de `1,59 V`, piézo branché. |

### Coordonnées à relever sur le montage

Dans la moitié `f–j`, rangées `15–18`, relever les trous exacts des deux résistances du diviseur (y compris leurs départs vers `3V3` et `GND`) et du raccord du point milieu à `IN+ B`. Relever aussi les deux extrémités du retour `OUT B → IN− B` et les trous de la liaison `V− → GND`. Pour la sortie du suiveur, le départ du fil vers `a20` est déjà confirmé en `h16`. Relever ces raccordements sur le montage avant de le reproduire ou de replanter un fil de cette zone.

## 6. Contrôles et remise en service

1. Débrancher l’USB-C. Vérifier l’orientation du circuit et de la diode, le câblage confirmé ci-dessus et l’absence de court-circuit entre les rails `3V3` et `GND`. Vérifier que `j62` (`5V`) est vide.
2. Brancher l’antenne LoRa et éloigner l’antenne et le pigtail de la zone piézo. Avant de remettre l’USB-C, vérifier les liaisons débranchées à l’aide des repères confirmés.
3. Sous tension, mesurer par rapport au rail bleu `−`. La broche 8 (`V+`) du LMC6482AIN, rangée 15 côté `f–j`, doit être à environ `3,3 V`. Les relevés du montage actif sont `1,64–1,69 V` sur `e20` (`Vref`) et `1,59 V` sur `a13` au repos, piézo branché. La tension continue entre `e22` et la rangée 20 doit être proche de `0 V`.
4. Poser la Sonde sur une surface stable et vérifier les Trames d’alerte avec le [diagnostic cadencé](diagnostic-sonde.md).

Pour la Passerelle, suivre le [brochage](pinmap.md). Elle se branche à la Station par USB et utilise une antenne LoRa `915 MHz`.
