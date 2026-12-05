# Heltec WiFi LoRa 32 V4 — Unité #2 (**Passerelle**)

- **Rôle assigné dans BlindStorm** : **Passerelle** (`BS_NODE_ROLE = BS_ROLE_GATEWAY`) au sein de l'**Équipe Lanterne**.
- **Statut de disponibilité & validation** : **Validée au banc logiciel (`USB` + `esptool` + runtime `ESP32-S3` + `OLED` + `Wi-Fi` + `LoRa 915 MHz`)** et flashée avec un firmware d'accueil sécurisé (`"Gateway #2 Ready"`).

---

## 1. Identification matérielle exacte (mesures `esptool v5.4.0` & `PnP USB`)

- **Interface USB détectée** :
  - Contrôleur natif intégré **`USB-Serial/JTAG`** de l'`ESP32-S3` (`GPIO19`/`GPIO20`) — aucun pont UART externe (`CP2102` / `CH343`) sur le chemin USB de flash/série.
  - **Identifiants USB** : `VID = 0x303A` (Espressif Systems), `PID = 0x1001` (`USB Composite Device` : interface `MI_00` = port série CDC, interface `MI_02` = `USB JTAG/serial debug unit`).
  - **Numéro de série USB / Adresse MAC eFuse** : **`XX:XX:XX:XX:XX:XX`** (`xx:xx:xx:xx:xx:xx`).
  - **Port COM lors du test** : `COM5` (`115200` bauds, `ARDUINO_USB_CDC_ON_BOOT=1`).
- **Microcontrôleur (MCU)** :
  - **Modèle exact** : `ESP32-S3 (QFN56)` — variante **`ESP32-S3R2`** (avec `2 MB` de PSRAM `AP_3v3` intégrée au boîtier).
  - **Révision silicium** : **`v0.2`** (`ESP.getChipRevision() == 2`).
  - **Cœurs & horloge** : `Dual Core + LP Core`, `240 MHz`, quartz externe **`40 MHz`** confirmé par `esptool`.
  - **Connectivité SoC** : `Wi-Fi 2.4 GHz`, `Bluetooth 5 (LE)`.
- **Mémoire Flash externe** :
  - **ID JEDEC lu par `esptool`** : `Manufacturer = 0x68` (BoyaMicro), `Device = 0x4018` (`128 Mbit` / `16 MB`).
  - **Capacité réelle confirmée** : **`16 MB`** (`16 777 216` octets au runtime via `ESP.getFlashChipSize()`), bus **Quad SPI (`qio`, 4 lignes de données)** à **`80 MHz`**, tension eFuse **`3.3 V`**.
- **Mémoire PSRAM intégrée** :
  - **Capacité réelle confirmée** : **`2 MB`** (`2 097 152` octets via `ESP.getPsramSize()`, `2 095 104` octets libres au démarrage en mode `board_build.arduino.memory_type = qio_qspi`).
  - Lève définitivement la zone `[ILLISIBLE]` (`SX126. . .AM 16MB Flash`) : il s'agit bien de **`2MB PSRAM`** (`ESP32-S3R2`) + **`16MB Flash`**.

---

## 2. Résultats du diagnostic embarqué (mesures réelles sur carte #2)

| Sous-système testé | Broches / Configuration | Mesure réelle relevée sur l'Unité #2 | Verdict |
| :--- | :--- | :--- | :---: |
| **Rail `Vext` (`GPIO36` vs `GPIO40`)** | Scan `I2C` (`0x08..0x77`) sur `SDA=17`, `SCL=18` (`400 kHz`), `RST=21` | • `GPIO36=HIGH` & `GPIO40=HIGH` → bus `I2C` muet (`NONE`)<br>• **`GPIO36=LOW`** & `GPIO40=HIGH` → réponse **`0x3C`**<br>• `GPIO36=HIGH` & **`GPIO40=LOW`** → bus `I2C` muet (`NONE`) | **`GPIO36` confirmé (actif `LOW`)** |
| **Écran OLED interne** | `U8g2` (`SSD1306/SSD1315 128×64`), `I2C` `0x3C`, `SDA=17`, `SCL=18`, `RST=21` | Initialisation `u8g2.begin() == 1` ; affichage `"BLINDSTORM #2 OK"` validé (prévoir `~80–100 ms` après `Vext=LOW` + impulsion `RST` avant le 1er ping `I2C`) | **OK** |
| **Wi-Fi `2.4 GHz`** | Scan actif `WiFi.scanNetworks()` | **`3` points d'accès** détectés (`RSSI` compris entre **`-33 dBm`** et **`-92 dBm`**) | **OK** |
| **LoRa `SX1262` (`SPI`)** | `CS=8`, `SCK=9`, `MOSI=10`, `MISO=11`, `RST=12`, `BUSY=13`, `DIO1=14`, `TCXO=1.8 V` (`RadioLib 7.8.1`) | `radio.begin(915.0, 125.0, 9, 7, 0x12, 14, 8, 1.8, false)` retourne **`0` (`RADIOLIB_ERR_NONE`)** ; `setDio2AsRfSwitch(true)` retourne **`0`** | **OK** |
| **PA / FEM `KCT8103L` (`915 MHz`, `14 dBm`)** | Antenne `915 MHz` vissée ; `GPIO7 (VFEM)=HIGH`, `GPIO2 (CSD)=HIGH`, `GPIO5 (CTX/CPS)` piloté (`HIGH` en TX, `LOW` en RX LNA) | `radio.transmit("BS#2", 4)` à `14 dBm` retourne **`0` (`RADIOLIB_ERR_NONE`, `TX_DONE` reçu sur `DIO1`)** ; `radio.startReceive()` retourne **`0`** | **OK** |
| **Ping-Pong inter-cartes (`#1 ↔ #2`)** | Lien bidirectionnel vs Unité #1 (`COM7`), `915.0 MHz`, `BW 125.0 kHz`, `SF9`, `CR 4/7`, `sync 0x12`, `10 dBm`, `KCT8103L` (`GPIO7/2=HIGH`, `GPIO5=HIGH` en TX / `LOW` en RX) | Test du `2026-12-01` : **`10/10`** succès (`RTT` `319–320 ms`, moy `319.90 ms`) ; `#1 → #2` (`RX_PING`) : `RSSI` min/moy/max **`0.00 dBm`** (saturation proche table), `SNR` min **`+10.75`**, moy **`+11.28`**, max **`+12.50 dB`** ; `#2 → #1` (`PONG` #1) : `RSSI` min/moy/max **`0.00 dBm`**, `SNR` min **`+10.25`**, moy **`+10.85`**, max **`+12.00 dB`** | **OK** |

---

## 3. Zones d'ombre levées vs points restant à vérifier

### Confirmé sur l'Unité #2
- **`[CONFIRMÉ]` Modèle exact du SoC & PSRAM** : `ESP32-S3R2` (`QFN56`, révision `v0.2`) avec **`2 MB` de PSRAM** (`AP_3v3`) et **`16 MB` de Flash** Quad SPI `80 MHz`.
- **`[CONFIRMÉ]` Transceiver LoRa** : Semtech **`SX1262`** piloté par `TCXO 1.8 V` (`DIO3`) et switch RF interne sur `DIO2`, opérationnel à **`915.0 MHz`** (`14 dBm`).
- **`[CONFIRMÉ]` Liaison radio LoRa `915 MHz` bidirectionnelle (`#1 ↔ #2`)** : validée le `2026-12-01` par test Ping-Pong sur table face à l'Unité #1 (`COM7`) à **`10 dBm`** (`SF9`, `BW 125 kHz`, `CR 4/7`, `sync 0x12`, `KCT8103L` actif) : **`10/10`** succès (`RTT` moy `319.90 ms`), `RSSI = 0.00 dBm` (plafond proche table), `SNR` moy **`+11.28 dB`** (`#1 → #2`) et **`+10.85 dB`** (`#2 → #1`).
- **`[CONFIRMÉ]` Écran intégré** : OLED monochrome `128×64` répondant à l'adresse `I2C` **`0x3C`** sur `GPIO17` (`SDA`), `GPIO18` (`SCL`), `GPIO21` (`RST`).
- **`[CONFIRMÉ]` Commande `Vext` de l'OLED** : **`GPIO36` actif `LOW`** (`GPIO36 = LOW` alimente `0x3C` ; `GPIO40 = LOW` seul laisse le bus `I2C` éteint).

### Restant à vérifier physiquement (hors diagnostic logiciel)
- **`[À CONFIRMER AU MULTIMÈTRE]` Couplage éventuel `Vext` (`GPIO36`) ↔ rail PA** : maintenir `BS_VEXT_CUT_ALLOWED = 0` dans `src/config.h` tant qu'une mesure de tension sur le rail `VFEM` n'a pas confirmé l'indépendance complète vis-à-vis de `GPIO36` (sans impact pour le rôle **Passerelle** alimenté en USB).
- **`[NON INSPECTÉ VISUELLEMENT]` Accessoires du coffret #2** : câbles `Bat`/`Sol`, barrettes `1×18` et marquage sérigraphié du PCB non photographiés (aucun câblage externe requis pour le rôle **Passerelle**).

---

## 4. Firmware d'accueil sécurisé pré-flashé

- **Firmware flashé** : firmware d'accueil minimal sécurisé :
  - Affiche **`Gateway #2 Ready`** et **`MAC XX:XX:XX:XX:XX:XX`** sur l'écran OLED (`128×64`) dès la mise sous tension.
  - Émet sur le port série USB CDC (`115200` bauds) au démarrage puis toutes les `3 s` :
    `Gateway #2 Ready | MAC: XX:XX:XX:XX:XX:XX`
  - **Sécurité RF au transport** : le PA `KCT8103L` est maintenu éteint (`GPIO7 = LOW`, `GPIO2 = LOW`, `GPIO5 = LOW`) et `SX1262` désélectionné (`GPIO8 = HIGH`), permettant de valider le port COM en toute sécurité même si l'antenne est temporairement dévissée pour le transport.
