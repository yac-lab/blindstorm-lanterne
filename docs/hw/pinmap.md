# Affectation des broches — BlindStorm (`Heltec WiFi LoRa 32 V4`)

- **Carte cible** : [Heltec WiFi LoRa 32 V4 (`HTIT-WB32LAF V4.3`)](components/heltec-wifi-lora-32-v4.md) — `ESP32-S3R2` (`16 MB` Flash, `2 MB` PSRAM) + `SX1262` + PA/FEM `KCT8103L`.
- **Statut** : **Validé au banc de coexistence** (`LoRa 915 MHz @ 14 dBm` + `HLK-LD2420` + `MPU-6050` + `Piézo 35 mm` sur la **Sonde**). Alimentation `USB-OTG` (`Motorola Moto G Pure`) sans batterie LiPo.

---

## 1. Checklist de sécurité matérielle obligatoire (avant toute mise sous tension / soudure)

- [ ] **Antenne RF `915 MHz` connectée en permanence** : visser/clipser impérativement une antenne accordée (antenne souple `IPEX` ou antenne [Slinkdsco 915 MHz](components/antenna-lora-915mhz-sma.md) via le [pigtail U.FL → SMA](components/pigtail-ufl-sma-female-10cm.md)) sur le port `IPEX` LoRa **avant** tout branchement `USB Type-C` ou batterie. L'étage PA/FEM `KCT8103L` de la V4.3 peut émettre jusqu'à `~28 dBm` ; émettre à vide peut endommager le PA.
- [ ] **Polarité `JST SH1.25` (`Bat` / `Sol`) vérifiée à l'œil et au multimètre** : confirmer avant tout branchement LiPo (`3000 mAh`) ou solaire que le fil rouge du câble `2` broches correspond bien au repère `+` sérigraphié sous le PCB (des inversions existent parfois sur les câbles génériques).
- [ ] **Alimentation externe stricte sur `3V3` (jamais `5V`)** : alimenter le radar [HLK-LD2420](components/hlk-ld2420-radar-24ghz.md) (`3.0V–3.6V` max strict) et le [MPU-6050](components/mpu6050-gy521.md) exclusivement depuis le rail `3V3` régulé. Ne jamais injecter `5V` sur une `GPIO` de l'`ESP32-S3`.
- [ ] **Étage actif obligatoire de l'entrée piézo (`GPIO4`) — ampli op `LMC6482AIN` (standard BlindStorm depuis le 2026-12-23)** : ne jamais relier un disque [piezo-disc-35mm.md](components/piezo-disc-35mm.md) nu sur `ADC1`. Câbler obligatoirement :
  - **Ampli B — masse virtuelle active `Vref` (~`1,65 V`)** : le **fil noir du piézo est relié à `Vref`** (et non à `GND`), donc `0 V DC` aux bornes du disque ;
  - **Ampli A — non-inverseur gain `5,7x`** (`Rf = 47 kΩ`, `Rg = 10 kΩ`), résistance de charge `1 MΩ` ; gain conservé volontairement pour les vibrations faibles ou lointaines à travers des décombres ;
  - Double diode [1N4148](components/diode-1n4148-do35.md) de clamp (anode vers `GND` et cathode vers signal ; anode vers signal et cathode vers `3V3`) + résistance série `1 kΩ` vers `GPIO4` ;
  - **Tension de repos mesurée en sortie (point `a13`) : `1,59 V DC` stable** (≈ `2100` comptes ADC). Mesures `check_probe.py` : bruit de fond ≤ `198`, frappe légère ≥ ~`500`, coup franc `1150`–`3200` comptes → seuil firmware `piezo_threshold = 450`. Au-delà de ~`1750` comptes, la fenêtre est probablement écrêtée et exclue de la confirmation (avertissement `check_probe.py`, non bloquant).
- [ ] **Antenne `915 MHz` et pigtail tenus à l'écart de l'étage piézo (règle RF, 2026-12-23)** : toujours placer l'antenne et le [pigtail U.FL → SMA](components/pigtail-ufl-sma-female-10cm.md) du côté opposé à l'étage `LMC6482AIN` (zone `13`–`22` de la breadboard) et aux fils du piézo, au banc, sur la plaque perforée comme pendant les démos. L'entrée haute impédance (`1 MΩ`) et les diodes `1N4148` redressent les salves LoRa en faux pics de ~`900`–`1000` comptes : chaque faux choc déclenche une nouvelle Trame d'alerte, donc une nouvelle émission, et la boucle s'entretient seule quel que soit le seuil (`800` ou `450`). Symptôme `check_probe.py` : repos vers `900` comptes avec `CHOC` sur la plupart des trames. Antenne éloignée : médiane `118`, max `152`, aucun choc (lecture de 20 s au seuil `450`).

---

## 2. Affectation des broches — Sonde (`BS_NODE_ROLE = BS_ROLE_PROBE`)

### Signaux externes à câbler

| Constante `src/config.h` | `GPIO` | Emplacement PCB V4.3 (vue dessous, USB à droite) | Périphérique / Broche cible | Statut & Notes |
| :--- | :---: | :--- | :--- | :--- |
| `bs::hw::kPinPiezoAdc` | `4` | Rangée `Bat`, pos. 4 | Piézo `35 mm` (`ADC1_CH3`, étage actif `LMC6482AIN` gain `5,7x` + `1N4148`, repos `1,59 V`) | **Actif par défaut** — `ADC1` sûr en `BLE` (évite `GPIO5` réservé PA) |
| `bs::hw::kPinPiezoAuxAdc` | `6` | Rangée `Bat`, pos. 2 | Réserve `ADC1_CH5` | **Réserve** — non câblé |
| `bs::hw::kPinSensSda` | `47` | Rangée `Sol`, pos. 6 | `Wire1 SDA` (`400 kHz`) → `MPU-6050 SDA` | **Actif par défaut** — bus `I2C` externe isolé de l'OLED |
| `bs::hw::kPinSensScl` | `48` | Rangée `Sol`, pos. 5 | `Wire1 SCL` (`400 kHz`) → `MPU-6050 SCL` | **Actif par défaut** — pull-ups `2.2 kΩ` sur `MPU-6050` |
| `bs::hw::kPinRadarRx` | `41` | Rangée `Bat`, pos. 11 | `UART1 RX` (`ESP32` ← `HLK-LD2420 OT1` / `TX`) | **Actif par défaut** — `115200` bauds (`V2.1`) |
| `bs::hw::kPinRadarTx` | `42` | Rangée `Bat`, pos. 12 | `UART1 TX` (`ESP32` → `HLK-LD2420 RX`) | **Actif par défaut** — attention piste partagée header GNSS vide |
| `bs::hw::kPinRadarOut` | `38` | Rangée `Bat`, pos. 8 | Entrée `GPIO` (`ESP32` ← `HLK-LD2420 OT2` présence) | **Actif par défaut** — attention piste partagée header GNSS vide |
| `bs::hw::kPinTofXshut` | `39` | Rangée `Bat`, pos. 9 | Réserve `GPIO39` (Roadmap v2) | **Désactivé** (`BS_FEAT_TOF_VL53L1X == 0`) |
| `bs::hw::kPinMpuInt` | `-1` | *(Réserve : `15` ou `16` sur languette)* | `MPU-6050 INT` | **Optionnel désactivé** (`kPinUnassigned`) — polling `I2C` à `100 Hz` par défaut |
| `bs::hw::kPinTofInt` | `-1` | *(Réserve)* | Réserve (Roadmap v2) | **Désactivé** (`kPinUnassigned`) |

### Alimentation des capteurs externes

- `MPU-6050` (`VCC`/`GND`) et `HLK-LD2420` (`3V3`/`GND`) : raccordés sur **`3V3`** et **`GND`**.
- `MPU-6050 AD0` : laissée libre ou tirée à `GND` (adresse `I2C` `0x68`).
- `OLED` interne : alimenter via `bs::hw::kPinVextCtrl` (`GPIO36 = LOW`), attendre `80–100 ms` (`bs::hw::kOledVextSettleMs`), pulser `RST_OLED` (`GPIO21`), puis éteindre la dalle par commande logicielle `0xAE` (`SSD1306_DISPLAYOFF`, `BS_FEAT_OLED == 0`) sans jamais couper `Vext` (`BS_VEXT_CUT_ALLOWED == 0`) afin de préserver l'alimentation du FEM/PA `KCT8103L`.

---

## 3. Affectation — Passerelle (`BS_NODE_ROLE = BS_ROLE_GATEWAY`)

- **Aucun câblage externe sur les rangées `2×18`**.
- Utilise exclusivement : `USB Type-C` (`UART`/CDC vers la **Station** Python), radio interne `SX1262` + `KCT8103L` (`915 MHz`), antenne externe vissée/clipsée, bouton `PRG` (`GPIO0`) et écran OLED interne (optionnel via `BS_FEAT_OLED`).

---

## 4. Broches internes réservées / interdites (`Heltec WiFi LoRa 32 V4.3`)

Ne **jamais** réaffecter les `GPIO` suivants aux capteurs externes :

| Sous-système interne | `GPIO` réservés | Fonction / Précaution |
| :--- | :--- | :--- |
| **LoRa `SX1262` (`SPI`)** | `8` (`NSS`), `9` (`SCK`), `10` (`MOSI`), `11` (`MISO`), `12` (`RST`), `13` (`BUSY`), `14` (`DIO1`) | Bus radio critique (`kPinLoraCs`..`kPinLoraDio1`) — `DIO2` interne au `SX1262` pilote le switch RF du FEM (`setDio2AsRfSwitch(true)`) |
| **PA / LNA `KCT8103L` (`kPinPaCsd`/`Ctx`/`Vfem`)** | **`2` (`CSD`), `5` (`CTX`), `7` (`VFEM_Ctrl`)** | Amplificateur RF `28 dBm` — `GPIO5` strictement proscrit pour l'`ADC` |
| **OLED interne (`Wire`)** | `17` (`SDA`), `18` (`SCL`), `21` (`RST_OLED`) | Bus `I2C` réservé à l'affichage interne (`kOledI2cAddr = 0x3C`, délai `80–100 ms` + `RST` après `Vext = LOW`) |
| **Batterie & Rail `Vext`** | `1` (`VBAT_ADC`), `37` (`ADC_CTRL`), **`36` (`Vext` actif `LOW` confirmé)** / `40` (réserve), `35` (`LED`) | `kPinVextCtrl` (`36`, actif `LOW`) confirmé sur unité #2 (`ESP32-S3R2`) ; `kPinVextAlt` (`40`) gardé réservé — ne pas câbler en externe |
| **Connecteur GNSS `SH1.25-8P`** | `34` (`kPinGnssEn`) | Laisser libre ; noter que `38`, `39`, `42` partagent des pistes vers ce connecteur non peuplé |
| **Système, `USB`, Flash/PSRAM, `UART0`** | `0` (`PRG` boot), `3`, `45`, `46` (strapping), `19`, `20` (`USB D-/D+`), `26–32` (`SPI` Flash/PSRAM, + prudence `33`), `43`, `44` (`UART0`) | Toute contrainte externe sur `0`/`3`/`45`/`46` peut bloquer le boot |

> **Pilotage manuel `KCT8103L` dans `src/hal/`** : `RadioLib` ignore les macros du SDK LoRaWAN Heltec (`USE_KCT8103L_PA`, `REGION_US915`), qui ne sont donc pas injectées dans `platformio.ini`. Le pilote LoRa de `src/hal/` devra configurer et piloter explicitement `bs::hw::kPinPaCsd` (`GPIO2`), `bs::hw::kPinPaCtx` (`GPIO5`) et `bs::hw::kPinPaVfem` (`GPIO7`) en plus du contrôle du switch RF via `DIO2` interne au `SX1262` (`setDio2AsRfSwitch(true)`).

---

## 5. Points à vérifier au multimètre / pied à coulisse avant soudure

- [ ] **Couplage éventuel `Vext` (`GPIO36`) ↔ rail FEM `KCT8103L`** : le contrôle logiciel de `Vext` pour l'OLED (`0x3C`) est **confirmé sur `GPIO36` (actif `LOW`, délai de réveil `I2C` `~80–100 ms`)** sur l'[unité #2 (`ESP32-S3R2`)](components/heltec-wifi-lora-32-v4-2.md) (`GPIO40` n'alimente pas `Vext` sur cette révision). Vérifier au multimètre sur l'unité #1 (**Sonde**) si la coupure de `GPIO36` (`HIGH`) coupe ou non la tension du FEM `KCT8103L` avant d'autoriser `BS_VEXT_CUT_ALLOWED = 1`.
- [ ] **Continuité / absence de pull-up sur `GPIO38`, `GPIO39`, `GPIO42`** : avec le connecteur `SH1.25-8P` GNSS laissé vide, mesurer qu'aucune résistance de tirage sur carte ne perturbe `UART1` (`41`/`42`) ou `OT2` (`38`) au repos.
- [ ] **Pas mécanique du connecteur `J2` (`HLK-LD2420 V2.1`)** : mesurer au pied à coulisse l'entraxe des `5` broches déjà soudées (probablement `1.27 mm` et non `2.54 mm`) avant de préparer le faisceau de liaison vers `3V3`/`GND`/`38`/`41`/`42`.
- [ ] **Vérification électrique du `MPU-6050` réel** : mesurer au multimètre la tension régulée en sortie du boîtier `SOT-23-5` (marquage `[ILLISIBLE]`) et vérifier que les résistances `222` (`2.2 kΩ`) tirent bien `SDA`/`SCL` vers `3.3V` (alimentation exclusivement sur `3V3`).
- [ ] **Pastille n°14 (`GPIO46` vs `16`)** : vérifier au banc de test (`INPUT_PULLUP`) en cas d'utilisation future de cette broche de strapping (non utilisée dans le pinmap ci-dessus).

