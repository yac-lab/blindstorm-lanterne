# Affectation des broches — BlindStorm (`Heltec WiFi LoRa 32 V4`)

- **Carte cible** : [Heltec WiFi LoRa 32 V4 (`HTIT-WB32LAF V4.3`)](components/heltec-wifi-lora-32-v4.md) — `ESP32-S3R2` (`16 MB` Flash, `2 MB` PSRAM) + `SX1262` + PA/FEM `KCT8103L`.
- **Guides** : [assemblage de la Sonde](assemblage.md) · [inventaire](inventory.md) · [diagnostic au banc](diagnostic-sonde.md).
- **Statut** : **Validé au banc de coexistence** (`LoRa 915 MHz @ 14 dBm` + `HLK-LD2420` + `MPU-6050` + `Piézo 35 mm` sur la **Sonde**). Alimentation `USB-OTG` (`Motorola Moto G Pure`) sans batterie LiPo.

---

## 1. Checklist de sécurité matérielle obligatoire (avant toute mise sous tension / soudure)

- [ ] **Antenne LoRa `915 MHz` branchée avant la mise sous tension** : utiliser une antenne accordée, par exemple une [antenne SMA](components/antenna-lora-915mhz-sma.md) via le [pigtail U.FL → SMA](components/pigtail-ufl-sma-female-10cm.md). Réglages du projet : `915 MHz`, `SF10`, `SyncWord 0x12`, `14 dBm` maximum. Une émission à vide peut endommager le PA.
- [ ] **Alimentation externe stricte sur `3V3`** : alimenter le radar [HLK-LD2420](components/hlk-ld2420-radar-24ghz.md) (`3,0–3,6 V` au maximum) et le [MPU-6050](components/mpu6050-gy521.md) sur le rail `3V3` régulé. Ne jamais injecter `5 V` dans les capteurs ou sur une `GPIO`.
- [ ] **Maintenir `Vext` alimenté** : `GPIO36 = LOW` en permanence, même écran éteint. Garder `BS_VEXT_CUT_ALLOWED = 0` sur la Sonde et la Passerelle.
- [ ] **Étage actif obligatoire sur `GPIO4`** : raccorder le [disque 35 mm](components/piezo-disc-35mm.md) via le `LMC6482AIN` et la protection décrite dans l’[assemblage](assemblage.md). Le fil noir rejoint `Vref` (~`1,65 V`). L’ampli A a un gain de `5,7×` et la sortie en `a13` a été mesurée à `1,59 V` au repos.
- [ ] **Antenne et pigtail à l’opposé de la zone `13–22` et des fils du piézo** : l’entrée haute impédance peut redresser les salves LoRa en faux chocs de `900–1000` comptes, qui déclenchent à leur tour des émissions. Si le diagnostic montre des `CHOC!` répétés au repos autour de `900` comptes, vérifier d’abord le placement RF.

### Seuils et stabilité de la Sonde

- **Seuil firmware `450` comptes** : crête au-dessus de la ligne de base à partir de laquelle le moteur peut compter un choc, sous réserve de ses règles de stabilité et de temporisation.
- **Avertissement PC `ECRETE?` à `≥ 1750` comptes** : indice calculé par `check_probe.py` sur la crête transmise.
- **Écrêtage ADC dans le firmware** : détecté sur les échantillons bruts proches des rails ADC. Le coup écrêté est exclu de la confirmation. La Trame d’alerte de `24` octets ne transmet pas ce verdict.
- **Mesures au repos** : `182` comptes au maximum dans [piezo_apres_lmc.csv](../../piezo_apres_lmc.csv). Pour la validation finale `piezo_seuil_450_v5.csv`, moyenne `140,4`, maximum `158`, marge `450 / 158 ≈ ×2,85`. Voir le [diagnostic](diagnostic-sonde.md) pour le rejeu et ses limites.
- **Limite IMU** : la Sonde doit être posée sur une surface stable (idéalement rigide). Tenue immobile en main, des contacts sur le boîtier peuvent déclencher une frappe.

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
| **PA / LNA `KCT8103L` (`kPinPaCsd`/`Ctx`/`Vfem`)** | **`2` (`CSD`), `5` (`CTX`), `7` (`VFEM_Ctrl`)** | PA `KCT8103L` — `14 dBm` maximum dans BlindStorm. `GPIO5` réservé au PA. |
| **OLED interne (`Wire`)** | `17` (`SDA`), `18` (`SCL`), `21` (`RST_OLED`) | Bus `I2C` réservé à l'affichage interne (`kOledI2cAddr = 0x3C`, délai `80–100 ms` + `RST` après `Vext = LOW`) |
| **Batterie & Rail `Vext`** | `1` (`VBAT_ADC`), `37` (`ADC_CTRL`), **`36` (`Vext` actif `LOW` confirmé)** / `40` (réserve), `35` (`LED`) | `kPinVextCtrl` (`36`, actif `LOW`) confirmé sur unité #2 (`ESP32-S3R2`) ; `kPinVextAlt` (`40`) gardé réservé — ne pas câbler en externe |
| **Connecteur GNSS `SH1.25-8P`** | `34` (`kPinGnssEn`) | Laisser libre ; noter que `38`, `39`, `42` partagent des pistes vers ce connecteur non peuplé |
| **Système, `USB`, Flash/PSRAM, `UART0`** | `0` (`PRG` boot), `3`, `45`, `46` (strapping), `19`, `20` (`USB D-/D+`), `26–32` (`SPI` Flash/PSRAM, + prudence `33`), `43`, `44` (`UART0`) | Toute contrainte externe sur `0`/`3`/`45`/`46` peut bloquer le boot |

> Le [pilote LoRa](../../src/hal/hal_lora.cpp) commande `GPIO2`, `GPIO5` et `GPIO7` pour le PA et configure `DIO2` du `SX1262` pour le commutateur RF.

---

## 5. Points à vérifier au multimètre / pied à coulisse avant soudure

- [ ] **Continuité / absence de pull-up sur `GPIO38`, `GPIO39`, `GPIO42`** : avec le connecteur `SH1.25-8P` GNSS laissé vide, mesurer qu'aucune résistance de tirage sur carte ne perturbe `UART1` (`41`/`42`) ou `OT2` (`38`) au repos.
- [ ] **Pas mécanique du connecteur `J2` (`HLK-LD2420 V2.1`)** : mesurer au pied à coulisse l'entraxe des `5` broches déjà soudées (probablement `1.27 mm` et non `2.54 mm`) avant de préparer le faisceau de liaison vers `3V3`/`GND`/`38`/`41`/`42`.
- [ ] **Vérification électrique du `MPU-6050` réel** : mesurer au multimètre la tension régulée en sortie du boîtier `SOT-23-5` (marquage `[ILLISIBLE]`) et vérifier que les résistances `222` (`2.2 kΩ`) tirent bien `SDA`/`SCL` vers `3.3V` (alimentation exclusivement sur `3V3`).
- [ ] **Pastille n°14 (`GPIO46` vs `16`)** : vérifier au banc de test (`INPUT_PULLUP`) en cas d'utilisation future de cette broche de strapping (non utilisée dans le pinmap ci-dessus).

