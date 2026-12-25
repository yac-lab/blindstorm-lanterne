# Brief projet — BlindStorm (Équipe Lanterne)

Ce brief présente le contexte du hackathon et résume l’architecture du prototype. Les guides de montage, d’essai et de démonstration sont accessibles depuis l’[index documentaire](README.md).

## Contexte du hackathon Ayiti AI 2026
- **Équipe & Projet :** **Équipe Lanterne** — Projet **BlindStorm** (*« Sentir l'espace, percer la nuit »*).
- **Catégorie (Frontière) :** *Hors ligne, Edge AI et monde physique*.
- **Doctrine d'autonomie (Offline-First) :**
  - **100 % fonctionnel sans courant secteur ni réseau :** toute l'acquisition, l'Edge AI, la liaison radio `LoRa 915 MHz` et la restitution locale tournent hors ligne sur alimentation `USB-OTG` (`Motorola Moto G Pure`) et PC **Station**. En présence d'Internet, la cascade vocale créole utilise optionnellement l'API **ElevenLabs** pour des phrases dynamiques, avec bascule instantanée (`< 50 ms`) sur un pack créole local pré-généré.
  - **Edge AI frugale & explicable :** architecture hiérarchique combinant un classifieur `TinyML` déterministe sur la **Sonde**, un modèle temporel `RandomForest` (`3 s`) et une analyse temporelle isolée des **Trames d'alerte** sur la **Station**. La synthèse tactique via `Qwen2.5-0.5B` (`Ollama` local) relève de la feuille de route.
  - **Ancrage local (Haïti) :**
    - **Utilisateur principal (Secourisme d'urgence) :** **Jean-Marc**, chef d'équipe volontaire de la **Protection Civile (DGPC)** à Delmas face à un bâtiment effondré sans courant EDH ni réseau mobile (`< 95 $` de composants sur smartphone d'entrée de gamme `Moto G Pure`, contre `15 000 $–25 000 $` pour un radar USAR importé).
    - **Usage quotidien 365 j/an :** **Le vigile de nuit** contrôlant derrière un mur d'enceinte ou un portail en tôle durant les blackouts nocturnes sans s'exposer.

---

## Architecture globale retenue (Sonde → Passerelle → Station)
- **Sonde (`Heltec WiFi LoRa 32 V4.3 #1` — `ESP32-S3R2` + `SX1262` + PA/FEM `KCT8103L`, OLED éteint `0xAE`, `GPIO36 = LOW`) :**
  - Alimentée en **`USB-OTG`** (`115200` bauds) par le smartphone **`Motorola Moto G Pure`** (cible Android **`armeabi-v7a`**).
  - Échantillonne le radar `HLK-LD2420` (`UART1` + `OT2`), l'IMU `MPU-6050` (`Wire1`), le disque piézoélectrique `35 mm` (`ADC1`).
  - Le **Repérage RF passif** écoute périodiquement les annonces BLE. Un balayage distinct écoute le BLE puis le Wi-Fi à la demande en mode rapide ou complet. [Spécification RF](hw/rf-passive-scan.md)
  - Exécute le classifieur `TinyML` embarqué et émet les **Trames d'alerte** binaires `AlertFrameV2` (`24` octets, `CRC-16`) en `LoRa 915 MHz` (`14 dBm`).
  - L’APK Android unifié lit les **Trames d’alerte** de la **Sonde** en Série à 115200 bauds via USB-OTG. Le parcours a été testé sur des canaux simulés et l’essai sur le Moto G Pure reste à valider. [Essai APK](../app/android/ESSAI_APK.md)
- **Passerelle (`Heltec WiFi LoRa 32 V4.3 #2`):**
  - Reliée en `USB-C` au PC **Station**, reçoit les **Trames d'alerte** `LoRa 915 MHz` et les transmet en Série USB. La portée sur le terrain reste à mesurer.
- **Station PC (`station/` Python + interface Flutter unifiée `app/`) :**
  - Unifie le modèle temporel `RandomForest` (`3 s`), l'analyse temporelle des **Trames d'alerte** avec journal de session JSONL, et les quatre annonces embarquées en **créole haïtien**. ElevenLabs est optionnel et reste désactivé pour la démo hors ligne. En Série, les annonces vocales sont espacées d'au moins `4 s` (`VOICE_INTERVAL_MS`), sauf pour une frappe.
  - L'application Flutter couvre la **Station** Web locale (`--no-web-resources-cdn`) et la démo Web publique en mode rejeu interactif.

## Matériel du prototype
- `2 ×` Heltec WiFi LoRa 32 V4 (`HTIT-WB32LAF V4.3`) : **Sonde** (`#1`) + **Passerelle** (`#2`) avec pigtails `U.FL → SMA` et antennes `915 MHz`.
- Radar 24 GHz `HLK-LD2420` (`UART1`, alimentation `3.3 V` stricte).
- Centrale inertielle `MPU-6050` (`Wire1`, `I2C` 6 axes) — garde-fou anti-faux positifs (« Posez la Sonde » dans l'application).
- Disque piézoélectrique `35 mm` et étage actif `LMC6482AIN` pour l’**Écoute structurelle** sur `GPIO4 / ADC1`. Pour le montage et les précautions RF, suivre l’[assemblage](hw/assemblage.md) et l’[inventaire](hw/inventory.md).

## Feuille de route (hors périmètre hackathon)
- Synthèse tactique asynchrone hors ligne via `Qwen2.5-0.5B` (`Ollama` local).
- Flux télémétrique USB-OTG continu à 10 Hz. Le direct actuel utilise la cadence des Trames d’alerte.
- Mesurer au banc le courant de crête du balayage BLE puis Wi-Fi sur l’alimentation USB-OTG du Moto G Pure. [Spécification RF](hw/rf-passive-scan.md)
- Synthèse vocale par le système d'exploitation en dernier repli.
- Élargissement des captures avec `probe_rawradar` pour éprouver le candidat TinyML v2, déjà évalué sur les premières captures terrain. Nous conservons v1 en démonstration. [Rapport v2](ML_V2_CANDIDATE_REPORT.md)
- **Relevé spatial** 3D manuel via `VL53L1X` (`BS_FEAT_TOF_VL53L1X = 0`) et batterie `LiPo 3000 mAh` (`BS_FEAT_VBAT_ADC = 0`) en boîtier IP65.
