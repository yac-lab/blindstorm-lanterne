## Contexte : Ayiti AI Hackathon 2026
- **Équipe & Projet :** **Équipe Lanterne** — Projet **BlindStorm** (*« Sentir l'espace, percer la nuit »*).
- **Catégorie (Frontière) :** *Hors ligne, Edge AI et monde physique*.
- **Doctrine d'autonomie (Offline-First) :**
  - **100 % fonctionnel sans courant secteur ni réseau :** toute l'acquisition, l'Edge AI, la liaison radio `LoRa 915 MHz` et la restitution locale tournent hors ligne sur alimentation `USB-OTG` (`Motorola Moto G Pure`) et PC **Station**. En présence d'Internet, la cascade vocale créole utilise optionnellement l'API **ElevenLabs** pour des phrases dynamiques, avec bascule instantanée (`< 50 ms`) sur un pack créole local pré-généré.
  - **Edge AI frugale & explicable :** architecture hiérarchique combinant un classifieur `TinyML` déterministe sur la **Sonde**, un modèle temporel `RandomForest` (`3 s`) et une analyse temporelle isolée des **Trames d'alerte** sur la **Station**. La synthèse tactique via `Qwen2.5-0.5B` (`Ollama` local) relève de la feuille de route.
  - **Ancrage local (Haïti) :**
    - **Utilisateur principal (Secourisme d'urgence) :** **Jean-Marc**, chef d'équipe volontaire de la **Protection Civile (DGPC)** à Delmas face à un bâtiment effondré sans courant EDH ni réseau mobile (`< 95 $` de composants sur smartphone d'entrée de gamme `Moto G Pure`, contre `15 000 $–25 000 $` pour un radar USAR importé).
    - **Usage quotidien 365 j/an :** **Le vigile de nuit** contrôlant derrière un mur d'enceinte ou un portail en tôle durant les blackouts nocturnes sans s'exposer.

---

# Brief Projet : BlindStorm (Équipe Lanterne)

## Architecture globale retenue (Sonde → Passerelle → Station)
- **Sonde (`Heltec WiFi LoRa 32 V4.3 #1` — `ESP32-S3R2` + `SX1262` + PA/FEM `KCT8103L`, OLED éteint `0xAE`, `GPIO36 = LOW`) :**
  - Alimentée en **`USB-OTG`** (`115200` bauds) par le smartphone **`Motorola Moto G Pure`** (cible Android **`armeabi-v7a`**).
  - Échantillonne le radar `HLK-LD2420` (`UART1` + `OT2`), l'IMU `MPU-6050` (`Wire1`), le disque piézoélectrique `35 mm` (`ADC1`) et exécute un **Repérage RF passif** (`BLE` uniquement, `1,5 s` à la demande sous sas de protection radio).
  - Exécute le classifieur `TinyML` embarqué (`< 1 ms`) et émet les **Trames d'alerte** binaires `AlertFrameV2` (`24` octets, `CRC-16`) en `LoRa 915 MHz` (`14 dBm`).
  - Prototype APK `USB-OTG` validé sur `Moto G Pure` (branche `codex/apk-probe-usb`, non intégrée) : lecture des **Trames d'alerte** de la **Sonde** en Série `115200` bauds.
- **Passerelle (`Heltec WiFi LoRa 32 V4.3 #2`):**
  - Reliée en `USB-C` au PC **Station**, reçoit les **Trames d'alerte** `LoRa 915 MHz` en longue portée (`2–3 km`) et les transmet en Série USB (`LORA_RX`).
- **Station PC (`station/` Python + interface Flutter unifiée `app/`) :**
  - Unifie le modèle temporel `RandomForest` (`3 s`), l'analyse temporelle des **Trames d'alerte** avec journal de session JSONL, et la cascade vocale en **créole haïtien** (`ElevenLabs` → pack local `< 50 ms`). En Série, les annonces vocales sont espacées d'au moins `4 s` (`SERIAL_VOICE_INTERVAL`).
  - L'application Flutter couvre la **Station** Web locale (`--no-web-resources-cdn`) et la démo Web publique en mode rejeu interactif.

## Matériel actif (validé au banc de coexistence `LoRa 915 MHz @ 14 dBm + 3 capteurs`)
- `2 ×` Heltec WiFi LoRa 32 V4 (`HTIT-WB32LAF V4.3`) : **Sonde** (`#1`) + **Passerelle** (`#2`) avec pigtails `U.FL → SMA` et antennes `915 MHz`.
- Radar 24 GHz `HLK-LD2420` (`UART1`, alimentation `3.3 V` stricte).
- Centrale inertielle `MPU-6050` (`Wire1`, `I2C` 6 axes) — garde-fou anti-faux positifs `STABILISER_SONDE`.
- Disques piézoélectriques `35 mm` (**Écoute structurelle** sur `ADC1_CH3` avec pont `1 MΩ` / `100 kΩ` + clamp `1N4148`).

## Feuille de route (hors périmètre hackathon)
- Synthèse tactique asynchrone hors ligne via `Qwen2.5-0.5B` (`Ollama` local).
- **Flux télémétrique** `USB-OTG` à `10 Hz` de la **Sonde** vers le téléphone, et intégration de l'APK `armeabi-v7a` (`Vue Sonde`) dans l'application principale.
- Synthèse vocale par le système d'exploitation en dernier repli.
- Corpus terrain via l'environnement firmware `probe_rawradar` (branche `feat/probe-rawradar`, prêt, non intégré) : trames brutes `LD2420` en mode énergie (`~9,5 Hz`) recopiées sur l'USB de la **Sonde** pour corriger le biais de champ proche du corpus de banc (absence capturée seulement entre `105` et `157 cm`), puis ré-entraînement.
- **Relevé spatial** 3D manuel via `VL53L1X` (`BS_FEAT_TOF_VL53L1X = 0`), préamplification analogique active via `LMC6482AIN` (`BS_FEAT_OPAMP_LMC6482 = 0`), et batterie `LiPo 3000 mAh` (`BS_FEAT_VBAT_ADC = 0`) en boîtier IP65.
