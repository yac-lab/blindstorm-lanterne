# Heltec WiFi LoRa 32 V4 (`HTIT-WB32LAF V4.3`) — Unité #1 (`Sonde`)

- **Référence Unité #2** : fiche dédiée [heltec-wifi-lora-32-v4-2.md](heltec-wifi-lora-32-v4-2.md) (diagnostiquée au banc `USB-C`/RF le `2026-11-30`).
- **Statut de disponibilité & validation** :
  - **Unité 1 (`heltec-wifi-lora-32-v4`)** : **En main — validée au banc `USB-C`/RF (`MAC XX:XX:XX:XX:XX:XX`)** pour le rôle **Sonde** (`BS_NODE_ROLE = BS_ROLE_PROBE`), alimentation `USB-OTG` (`Motorola Moto G Pure`) sans batterie LiPo.
  - **Unité 2 (`heltec-wifi-lora-32-v4-2`)** : **Validée au banc `USB-C`/RF (`MAC XX:XX:XX:XX:XX:XX`)** pour le rôle **Passerelle** (voir [heltec-wifi-lora-32-v4-2.md](heltec-wifi-lora-32-v4-2.md)).

---

## 1. Identité & Identification matérielle exacte (photos + mesures `esptool v5.4.0` / runtime)

- **Nom commercial du kit** : `WiFi LoRa 32 V4` (`LoRa Dev-kits`) (source: `20261128_122253.jpg`).
- **Fabricant / Concepteur** : `HelTec AutoMation` (`HELTEC AUTOMATION`, `www.heltec.cn`, `Designed & Produced by HelTec AutoMation`) (source: `20261128_122412.jpg`, `20261128_122503.jpg`) ; vendu sous étiquette logistique `MESHYEAOFAH` code `X0051EKH95` (source: `20261128_123049.jpg`) avec pigtail en sachet `POBADY` (source: `20261128_122741.jpg`).
- **Référence modèle et révision PCB** : `HTIT-WB32LAF V4.3` (face inférieure) et marquage `V4` (face supérieure) ; étiquette interne `FIRMWARE UPDATE V4.3` (source: `20261128_122314.jpg`, `20261128_122412.jpg`, `20261128_122423.jpg`). Sous le capot d'écran figure également le marquage interne `Vae-Wifi-V01` (partiellement masqué) (source: `20261128_122600.jpg`).
- **Interface USB détectée sur l'Unité #1** :
  - Contrôleur natif intégré **`USB-Serial/JTAG`** de l'`ESP32-S3` (`GPIO19`/`GPIO20`) — aucun pont UART externe sur le chemin USB de flash/série.
  - **Identifiants USB** : `VID = 0x303A` (Espressif Systems), `PID = 0x1001` (`USB Serial Device`), `SER = XX:XX:XX:XX:XX:XX`.
  - **Adresse MAC eFuse** : **`XX:XX:XX:XX:XX:XX`** (`xx:xx:xx:xx:xx:xx`).
  - **Port COM lors du diagnostic** : `COM7` (`115200` bauds, `ARDUINO_USB_CDC_ON_BOOT=1`).
- **Microcontrôleur principal (MCU)** :
  - **Modèle exact confirmé** : `ESP32-S3 (QFN56)` — variante **`ESP32-S3R2`** (marquage laser sur boîtier `QFN` : logo Espressif, `ESP32-S3`, `502025`, `P4HMWC231000`, `JCD0MCM101`, source: `20261128_122412.jpg`).
  - **Révision silicium** : **`v0.2`** (`ESP.getChipRevision() == 2`).
  - **Cœurs & horloge** : `Dual Core + LP Core` à **`240 MHz`**, quartz externe **`40 MHz`** confirmé par `esptool`.
- **Mémoire (mesures `esptool` & runtime `qio_qspi`)** :
  - **Flash externe** : **`16 MB`** (`16 777 216` octets via `ESP.getFlashChipSize()`), ID JEDEC `Manufacturer = 0x68` (BoyaMicro), `Device = 0x4018` (`128 Mbit`), mode **Quad SPI (`qio`, `mode = 0`, 4 lignes de données)** à **`80 MHz`**, tension eFuse **`3.3 V`**.
  - **PSRAM intégrée** : **`2 MB`** (`2 097 152` octets via `ESP.getPsramSize()`, `2 095 104` octets libres au boot, `AP_3v3` intégrée au boîtier `ESP32-S3R2`). Lève définitivement le marquage partiellement effacé `SX126. . .AM 16MB Flash` de `20261128_123049.jpg`.
- **Transceiver radio LoRa & Front-End RF** :
  - **Transceiver** : **Semtech `SX1262`** confirmé au runtime via `RadioLib 7.8.1` (`TCXO 1.8 V` sur `DIO3`, switch RF interne sur `DIO2` via `setDio2AsRfSwitch(true)`).
  - **PA / LNA externe** : **`KCT8103L`** piloté par `GPIO2` (`CSD`), `GPIO5` (`CTX`/`CPS`) et `GPIO7` (`VFEM`), validé en émission/réception à **`915.0 MHz`** (`14 dBm`).
- **Connectivité sans fil validée** : `Wi-Fi 2.4 GHz` (scan actif validé), `Bluetooth 5 (LE)`, `LoRa` (`SX1262` + `KCT8103L`).
- **Bande de fréquence radio LoRa** :
  - **Validation terrain** : émission/réception **`915.0 MHz`** (`125 kHz`, `SF9`, `14 dBm`) validée avec antenne `915 MHz` vissée sur le port `IPEX` supérieur.
  - Marquages boîtier/sachet d'origine : boîtier `LoRa Band : ☐ HP 863-928 MH[z]` (source: `20261128_122253.jpg`), languette RF du PCB marquée `868` et `915` de part et d'autre de l'`IPEX` supérieur (source: `20261128_122423.jpg`), sachet étiqueté `868MHz Antenna` (source: `20261128_123049.jpg`).
- **Écran intégré** : **OLED monochrome `0.96"` `128×64` (`SSD1306`/`SSD1315`)** sous capot protecteur fumé vissé, confirmé sur le bus `I2C` interne à l'adresse **`0x3C`** (`SDA = GPIO17`, `SCL = GPIO18`, `RST = GPIO21`), alimenté par `Vext` (`GPIO36` actif `LOW`).
- **Certifications visibles** : `CE`, `FC` (sur PCB et boîtier), `RoHS` (sur sachet du pigtail) (source: `20261128_122253.jpg`, `20261128_122412.jpg`, `20261128_122741.jpg`).
- **Quantité & Batterie** : `2` kits complets validés (`Unité #1` = **Sonde**, `Unité #2` = **Passerelle**). **Aucune batterie n'est fournie dans les deux kits Heltec V4** (une batterie `LiPo 3.7 V / 3000 mAh` est à acheter ultérieurement).

---

## 2. Résultats du diagnostic embarqué — Unité #1 (`USB-C` seul, zéro soudure)

| Sous-système testé | Broches / Configuration | Mesure réelle relevée sur l'Unité #1 (`COM7`) | Verdict |
| :--- | :--- | :--- | :---: |
| **Flash & PSRAM (`qio_qspi`)** | `ESP32-S3R2` (`rev v0.2`, `240 MHz`) | Flash = **`16 777 216` octets (`16 MB`)** @ **`80 MHz`** (`mode=0` QIO) ; PSRAM = **`2 097 152` octets (`2 MB`)** (`2 095 104` octets libres) | **OK** |
| **Rail `Vext` (`GPIO36` vs `GPIO40`)** | Scan `I2C` (`0x08..0x77`) sur `SDA=17`, `SCL=18` (`400 kHz`), `RST=21` | • `GPIO36=HIGH` & `GPIO40=HIGH` → bus `I2C` muet (`NONE`)<br>• `GPIO36=HIGH` & **`GPIO40=LOW`** → bus `I2C` muet (`NONE`)<br>• **`GPIO36=LOW`** & `GPIO40=HIGH` → réponse **`0x3C`** (`found=1`) | **`GPIO36` confirmé (actif `LOW`)** |
| **Écran OLED interne** | `U8g2 2.36.18` (`SSD1306/SSD1315 128×64`), `I2C` `0x3C`, `SDA=17`, `SCL=18`, `RST=21` | `u8g2.begin() == 1` après `100 ms` de stabilisation `Vext=LOW` + impulsion `RST` ; affichage **`"BLINDSTORM #1 OK"`** validé | **OK** |
| **Wi-Fi `2.4 GHz`** | Scan actif `WiFi.scanNetworks()` | **`1` point d'accès** détecté (`RSSI = -50 dBm`) | **OK** |
| **LoRa `SX1262` (`SPI`)** | `CS=8`, `SCK=9`, `MOSI=10`, `MISO=11`, `RST=12`, `BUSY=13`, `DIO1=14`, `TCXO=1.8 V` (`RadioLib 7.8.1`) | `radio.begin(915.0, 125.0, 9, 7, 0x12, 14, 8, 1.8, false)` retourne **`0` (`RADIOLIB_ERR_NONE`)** ; `setDio2AsRfSwitch(true)` retourne **`0`** | **OK** |
| **PA / FEM `KCT8103L` (`915 MHz`, `14 dBm`)** | Antenne `915 MHz` vissée ; `GPIO7 (VFEM)=HIGH`, `GPIO2 (CSD)=HIGH`, `GPIO5 (CTX)` piloté (`HIGH` en TX, `LOW` en RX) | `radio.transmit("BS#1", 4)` retourne **`0` (`RADIOLIB_ERR_NONE`)** ; `radio.startReceive()` retourne **`0`** ; remise en veille (`standby`) + extinction PA après test | **OK** |
| **Ping-Pong inter-cartes (`#1 ↔ #2`)** | Lien bidirectionnel vs Unité #2 (`COM5`), `915.0 MHz`, `BW 125.0 kHz`, `SF9`, `CR 4/7`, `sync 0x12`, `10 dBm`, `KCT8103L` (`GPIO7/2=HIGH`, `GPIO5=HIGH` en TX / `LOW` en RX) | Test du `2026-12-01` : **`10/10`** succès (`RTT` `319–320 ms`, moy `319.90 ms`) ; `#1 → #2` (`RX_PING` #2) : `RSSI` min/moy/max **`0.00 dBm`** (saturation proche table), `SNR` min **`+10.75`**, moy **`+11.28`**, max **`+12.50 dB`** ; `#2 → #1` (`PONG` #1) : `RSSI` min/moy/max **`0.00 dBm`**, `SNR` min **`+10.25`**, moy **`+10.85`**, max **`+12.00 dB`** | **OK** |
| **Mesure batterie (`VBAT`)** | `GPIO1` / `GPIO37` | **Ignoré volontairement** : alimentation `USB-C` uniquement, aucune batterie LiPo connectée | *N/A (sans LiPo)* |

---

## 3. Spécifications électriques

- **Broches de rails d'alimentation sérigraphiées sur le PCB** :
  - `5V` (`1` pastille traversante) (source: `20261128_122412.jpg`).
  - `3V3` (`2` pastilles traversantes côte à côte, tension logique `GPIO` et Flash eFuse `3.3 V`) (source: `20261128_122412.jpg`).
  - `Ve` (`2` pastilles traversantes côte à côte) : rail `Vext` commuté par **`GPIO36` actif `LOW`** (confirmé au runtime sur les Unités #1 et #2) (source: `20261128_122412.jpg`).
  - `GND` (`2` pastilles carrées traversantes aux extrémités droites des deux rangées) (source: `20261128_122412.jpg`).
- **Entrées d'alimentation par connecteurs dédiés** :
  - Port `USB Type-C` (face supérieure) — alimentation principale actuelle des deux cartes (source: `20261128_122423.jpg`).
  - Connecteur `2` broches `Bat` avec polarité `+` sérigraphiée (face inférieure) ; aucune batterie incluse dans le kit (`LiPo 3.7 V / 3000 mAh` à acheter ultérieurement ; plage exacte non sérigraphiée sur le PCB) (source: `20261128_122412.jpg`).
  - Connecteur `2` broches `Sol` (`Solar`) avec polarité `+` sérigraphiée (face inférieure, mention `Supports GPS & Solar` sur l'étiquette ; plage exacte non sérigraphiée sur le PCB) (source: `20261128_122412.jpg`, `20261128_123049.jpg`).
- **Composants de gestion d'alimentation / protection visibles** :
  - Circuit intégré QFN/DFN marqué `THY` entre les connecteurs `Bat` et `Sol`, accompagné de composants marqués `J3`, `N2VSK`, `SJ` (face inférieure) et composant marqué `PY` + deux CI `6` broches marqués `9A23` et un `.1FkF` près du `USB Type-C` (face supérieure) (source: `20261128_122412.jpg`, `20261128_122423.jpg`, `20261128_122503.jpg`).

---

## 4. Interfaces & Brochage (Pinout)

- **Bus internes validés au runtime sur l'Unité #1 (et l'Unité #2)** :
  - **USB natif (`USB-Serial/JTAG`)** : `GPIO19` (`D-`), `GPIO20` (`D+`).
  - **LoRa `SX1262` (`SPI`)** : `CS = GPIO8`, `SCK = GPIO9`, `MOSI = GPIO10`, `MISO = GPIO11`, `RST = GPIO12`, `BUSY = GPIO13`, `DIO1 = GPIO14` (`DIO2` = switch RF interne, `DIO3` = `TCXO 1.8 V`).
  - **PA / FEM `KCT8103L`** : `CSD = GPIO2`, `CTX = GPIO5`, `VFEM = GPIO7`.
  - **OLED interne (`Wire` @ `0x3C`)** : `SDA = GPIO17`, `SCL = GPIO18`, `RST = GPIO21`, rail `Vext = GPIO36` (actif `LOW` ; `GPIO40` n'alimente pas `Vext`).
- **Connecteurs principaux traversants (`2 × 18` pastilles, non soudées)** — lecture face inférieure du PCB de gauche à droite (`USB Type-C` à droite) (source: `20261128_122412.jpg`, `20261128_122521.jpg`) :

| Position (gauche → droite) | Rangée haute (côté `Bat`) | Rangée basse (côté `Sol`) | Forme pastille |
| :---: | :--- | :--- | :--- |
| 1 | `7` | `19` | Ronde |
| 2 | `6` | `20` | Ronde |
| 3 | `5` | `21` | Ronde |
| 4 | `4` | `26` | Ronde |
| 5 | `3` | `48` | Ronde |
| 6 | `2` | `47` | Ronde |
| 7 | `1` | `33` | Ronde |
| 8 | `38` | `34` | Ronde |
| 9 | `39` | `35` | Ronde |
| 10 | `40` | `36` | Ronde |
| 11 | `41` | `0` | Ronde |
| 12 | `42` | `RST` | Ronde |
| 13 | `45` | `43` | Ronde |
| 14 | `46` *(1er chiffre chevauché par un via)* | `44` | Ronde |
| 15 | `37` | `Ve` | Ronde |
| 16 | `3V3` | `Ve` | Ronde |
| 17 | `3V3` | `5V` | Ronde |
| 18 | `GND` | `GND` | Carrée |

- **Pastilles traversantes auxiliaires sur la languette gauche (`4` pastilles rondes, vue de dessous)** (source: `20261128_122412.jpg`, `20261128_122521.jpg`) :
  - Groupe supérieur (`2` pastilles) : `15` (haut), `16` (bas).
  - Groupe inférieur (`2` pastilles) : `17` (haut), `18` (bas).
- **Connecteur d'extension SMD `8` broches (face inférieure, près du logo `HELTEC`)** : Connecteur femelle beige `8` fentes (`Supports GPS & Solar` sur `20261128_123049.jpg` ; pistes partagées avec `GPIO34`/`38`/`39`/`42` selon référence V4.3, non utilisé).

---

## 5. Connectique & Physique

- **État des broches (`Pin Headers`)** : Pastilles traversantes **non soudées** sur le PCB (`2 × 18` pastilles latérales + `4` pastilles auxiliaires sur la languette gauche) ; `2` barrettes mâles droites noires de `1 × 18` broches fournies séparément non soudées en sachet zip (source: `20261128_122412.jpg`, `20261128_122600.jpg`).
- **Écran intégré** : Dalle OLED `128×64` montée face supérieure sous capot plastique translucide fumé fixé par `4` vis cruciformes noires sur `4` entretoises dorées (source: `20261128_122423.jpg`, `20261128_122503.jpg`).
- **Connecteurs présents sur la carte** :
  - `1 × USB Type-C` femelle SMD (source: `20261128_122423.jpg`).
  - `2 ×` embases coaxiales miniatures SMD `IPEX` / `U.FL` mâles : `1 ×` face supérieure sur languette RF entre `868` et `915` (**port LoRa confirmé**), et `1 ×` face inférieure près de `ESP32-S3` (antenne externe `2.4 GHz` optionnelle) (source: `20261128_122412.jpg`, `20261128_122423.jpg`).
  - `2 ×` connecteurs SMD beiges `2` broches face inférieure : `1 × Bat` (avec `+`) et `1 × Sol` (avec `+`) (source: `20261128_122412.jpg`, `20261128_122521.jpg`).
  - `1 ×` connecteur SMD beige `8` broches face inférieure près de `HELTEC AUTOMATION` (source: `20261128_122412.jpg`).
- **Boutons et indicateurs lumineux (face supérieure)** : `2 ×` boutons-poussoirs SMD `RST` et `PRG` (`GPIO0`) de part et d'autre du `USB Type-C` et `2 ×` LEDs SMD près de `RST` (dont `GPIO35`) (source: `20261128_122423.jpg`, `20261128_122503.jpg`).
- **Accessoires inclus dans le kit (sans batterie)** :
  - `2 ×` câbles souples `2` fils (rouge et noir) à connecteur femelle blanc `2` broches d'un côté et fils dénudés/étamés de l'autre — **aucune batterie LiPo incluse** (source: `20261128_122600.jpg`).
  - `1 ×` antenne souple noire terminée directement par un connecteur `IPEX` / `U.FL` femelle (source: `20261128_122600.jpg`).
  - `1 ×` câble adaptateur pigtail coaxial noir en sachet `POBADY` (`IPEX` / `U.FL` femelle vers connecteur fileté doré de châssis avec écrou/rondelles) (source: `20261128_122741.jpg`).

---

## 6. Zones d'ombre levées vs points restant à vérifier physiquement

### Confirmé au banc sur l'Unité #1 (et identique sur l'Unité #2)
- **`[CONFIRMÉ]` Modèle exact du SoC & mémoire** : `ESP32-S3R2` (`QFN56`, révision `v0.2`, quartz `40 MHz`) avec **`16 MB` de Flash** Quad SPI (`0x68:0x4018`, `80 MHz`) et **`2 MB` de PSRAM** (`AP_3v3`) — lève définitivement le marquage effacé `SX126. . .AM 16MB Flash`.
- **`[CONFIRMÉ]` Interface USB** : contrôleur natif `USB-Serial/JTAG` (`0x303A:0x1001`, `MAC XX:XX:XX:XX:XX:XX` sur l'Unité #1).
- **`[CONFIRMÉ]` Transceiver LoRa & PA `915 MHz`** : Semtech **`SX1262`** (`TCXO 1.8 V`, `DIO2` switch RF) + PA **`KCT8103L`** (`GPIO2`/`GPIO5`/`GPIO7`) pleinement opérationnels à **`915.0 MHz`** (`14 dBm`, émission `"BS#1"` + entrée RX sans erreur sur le port `IPEX` supérieur).
- **`[CONFIRMÉ]` Liaison radio LoRa `915 MHz` bidirectionnelle (`#1 ↔ #2`)** : validée le `2026-12-01` par test Ping-Pong `10/10` à **`10 dBm`** (`SF9`, `BW 125 kHz`, `CR 4/7`, `sync 0x12`) entre l'Unité #1 (`COM7`) et l'Unité #2 (`COM5`) : `RTT` moy `319.90 ms`, `RSSI = 0.00 dBm` (saturation proche table), `SNR` moy **`+11.28 dB`** (`#1 → #2`) et **`+10.85 dB`** (`#2 → #1`).
- **`[CONFIRMÉ]` Écran OLED & rail `Vext`** : OLED `128×64` répondant sur **`0x3C`** (`SDA=17`, `SCL=18`, `RST=21`), commandé par **`Vext = GPIO36` actif `LOW`** (`GPIO40` sans effet sur `Vext`).

### Restant à vérifier au multimètre / physiquement avant soudure ou branchement LiPo
- **`[À CONFIRMER AU MULTIMÈTRE]` Couplage éventuel `Vext` (`GPIO36`) ↔ rail PA `KCT8103L`** : conserver `BS_VEXT_CUT_ALLOWED = 0` dans `src/config.h` tant qu'une mesure au multimètre n'a pas confirmé que `GPIO36 = HIGH` ne coupe pas l'alimentation du FEM.
- **`[ACHAT ULTÉRIEUR & CONTRÔLE POLARITÉ]` Batterie `LiPo 3.7 V / 3000 mAh` et pont `VBAT`** : aucune batterie n'étant incluse dans les kits V4, vérifier impérativement au multimètre la correspondance des fils rouge/noir du câble `Bat` avec le `+` sérigraphié avant tout branchement LiPo, puis valider la lecture `VBAT` (`GPIO1`/`GPIO37`).
- **`[À CONFIRMER SI UTILISÉ]` Pastille position 14 (`GPIO46` chevauché par un via)** : non utilisée dans `docs/hw/pinmap.md` (broche de strapping).
- **`[À VÉRIFIER VISUELLEMENT]` Accord de l'antenne souple d'origine (`868MHz Antenna` sur sachet)** : privilégier les antennes bâton accordées `915 MHz` (`Slinkdsco`) via pigtail `U.FL → SMA` validé au banc.

---

## 7. État laissé sur l'Unité #1 à la clôture du diagnostic

- **Firmware flashé** : firmware d'accueil minimal sécurisé (`"Probe #1 Ready"`) :
  - Affiche **`Probe #1 Ready`**, **`MAC XX:XX:XX:XX:XX:XX`** et **`PA OFF | USB-C Safe`** sur l'écran OLED (`128×64`) dès la mise sous tension.
  - Émet sur le port série USB CDC (`115200` bauds) au démarrage puis toutes les `3 s` :
    `Probe #1 Ready | MAC: XX:XX:XX:XX:XX:XX`
  - **Sécurité RF** : le PA `KCT8103L` est maintenu éteint en permanence (`GPIO2 = LOW`, `GPIO5 = LOW`, `GPIO7 = LOW`) et le `SX1262` désélectionné (`GPIO8 = HIGH`).
