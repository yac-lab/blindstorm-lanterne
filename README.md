# Lanterne

**Ayiti AI Hackathon 2026** · December 4 – 6, 2026

**Frontier:** Offline, edge, physical world / Hors ligne, Edge et monde physique

Theme: *AI beyond ideal conditions.* / *L’IA au-delà des conditions idéales.*

---

## BlindStorm — *« Sentir l'espace, percer la nuit »*

Plateforme embarquée multi-capteurs **Offline-First** (Sonde + Passerelle LoRa `915 MHz` + Station IA + Interface Flutter unifiée) conçue par l'**Équipe Lanterne** pour détecter la présence humaine derrière des parois ou des décombres sans courant secteur ni réseau mobile.

🔗 **Démo interactive en ligne (Jury)** : `[À compléter samedi 5 décembre — Déploiement Vercel / Cloudflare Pages (Mode Rejeu Interactif Jury)]`

---

## 📍 Statut

- **Ce qui fonctionne** :
  - Validation matérielle et test de coexistence au banc : **LoRa 915 MHz (`KCT8103L @ 14 dBm`) + Radar 24 GHz (`HLK-LD2420`) + IMU (`MPU-6050`) + Écoute structurelle (`Piézo 35 mm`)**.
  - Parseur déterministe `C++17` (`src/core/ld2420_parser.cpp`) et invariants matériels (`src/config.h`) validés sur hôte (`g++ -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti`).
  - Jeu de données réel de `574` trames radar labellisées (`data/radar_bench/`).
- **Ce qui bloque** :
  - Aucun blocage matériel ou logiciel critique sur le périmètre retenu.
- **La suite** :
  - Implémentation de la **Trame d'alerte** binaire `AlertFrameV2` (`24` octets, `CRC-16`) et du classifieur `TinyML` dans `src/core/`.
  - Finalisation des firmwares `Sonde` (`BS_ROLE_PROBE`) et `Passerelle` (`BS_ROLE_GATEWAY`), du moteur **Station** Python (`RandomForest` + `Qwen2.5-0.5B` + cascade vocale créole) et déploiement de l'application Web publique dès samedi.

---

## 🎯 Utilisateur en Haïti & Problème résolu

- **Utilisateur principal (Secourisme d'urgence)** : **Jean-Marc**, chef d'équipe volontaire d'un comité communal de la **Protection Civile haïtienne (DGPC)** à Delmas. Après l'effondrement d'un bâtiment en béton (séisme ou glissement de terrain cyclonique), il intervient dans les 6 premières heures critiques sans électricité EDH ni réseau cellulaire, et sans radar de sauvetage USAR importé (`15 000 $–25 000 $`). En branchant la **Sonde** BlindStorm (**< 95 $** de composants) en `USB-OTG` sur son propre smartphone d'entrée de gamme (**Motorola Moto G Pure**), nous lui permettons de détecter une présence immobile derrière une paroi, capter les coups frappés sur le mur, repérer un téléphone à proximité en Bluetooth passif et relayer une **Trame d'alerte** en **LoRa 915 MHz** (`2–3 km` sans opérateur) vers le poste de coordination (**Station**).
- **Usage quotidien 365 jours/an en Haïti** : **Le vigile de nuit** (dépôt, clinique, école) contrôle derrière un mur d'enceinte ou un portail en tôle durant les blackouts nocturnes sans ouvrir ni s'exposer.

---

## 📜 Déclaration de code préexistant (Conformité Règle 03)

Conformément à la **Règle 03** du Guide des équipes, nous distinguons clairement les travaux antérieurs au coup d'envoi du **vendredi 4 décembre 2026 à 18 h** de ce qui est développé durant le hackathon :

- **Réalisé avant le vendredi 4 décembre 2026 à 18 h** :
  - Spécifications matérielles, brochage (`docs/hw/pinmap.md`, `docs/hw/inventory.md`), standards d'ingénierie (`CODING_STANDARDS.md`), glossaire (`GLOSSARY.md`) et validation au banc de la coexistence `LoRa 915 MHz + 3 capteurs`.
  - Socle initial `platformio.ini`, `src/config.h`, `src/core/hal_status.h`, parseur déterministe `src/core/ld2420_parser.{h,cpp}` et tests natifs `test/native/`.
  - Collecte au banc du jeu de données réel `574` trames radar (`data/radar_bench/{absent,static,dynamic}.csv`).
- **Développé pendant le hackathon (du vendredi 4 déc. 18 h au dimanche 6 déc. 16 h)** :
  - Protocole binaire `AlertFrameV2` (`24` octets, `CRC-16`) et classifieur `TinyML` embarqué dans `src/core/`.
  - Couche `src/hal/` complète et firmwares `Sonde` (`BS_ROLE_PROBE`, scan `BLE 1,5 s` sous sas radio, extinction OLED `0xAE`) et `Passerelle` (`BS_ROLE_GATEWAY`).
  - Application unifiée Flutter (`app/`) : `Vue Sonde` (APK Android `armeabi-v7a` `USB-OTG` pour `Moto G Pure`), `Vue Station` et mode `Rejeu Interactif Jury` déployé en ligne.
  - Moteur **Station** Python (`station/`) : modèle temporel `RandomForest` (`3 s`), synthèse tactique hors ligne `Qwen2.5-0.5B` (`Ollama`) et génération du pack vocal créole **ElevenLabs** *Offline-First*.

---

## 🏗️ Architecture & Installation / Utilisation

```text
[ Capteurs : HLK-LD2420 24GHz + MPU-6050 + Piézo 35mm + BLE 1.5s à la demande ]
                                       │
                                       ▼
        [ SONDE — Heltec V4.3 #1 (ESP32-S3, TinyML C++17, OLED OFF 0xAE) ]
          │                                                    │
          │ Câble USB-OTG (115200 bauds)                       │ LoRa 915 MHz (AlertFrameV2 = 24 o, CRC-16)
          ▼                                                    ▼
[ Motorola Moto G Pure (APK Flutter) ]             [ PASSERELLE — Heltec V4.3 #2 ]
  Vue Sonde · Portée Scène · Scan RF                           │ USB-C (LORA_RX)
                                                               ▼
                                                   [ STATION PC (Python + Flutter Web) ]
                                                     ├─ RandomForest (fenêtre 3 s multi-capteurs)
                                                     ├─ Qwen2.5-0.5B (Ollama hors ligne, asynchrone)
                                                     └─ Cascade vocale Créole (ElevenLabs → Pack local < 50 ms → OS TTS)
```

### Commandes de vérification et d'exécution
```powershell
# 1. Tests unitaires hôtes C++17 (rôles Sonde et Passerelle, sans matériel)
mkdir -p build
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti -DBS_NODE_ROLE=1 -Isrc src/core/*.cpp test/native/*.cpp -o build/native_tests_probe.exe && ./build/native_tests_probe.exe
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti -DBS_NODE_ROLE=2 -Isrc src/core/*.cpp test/native/*.cpp -o build/native_tests_gateway.exe && ./build/native_tests_gateway.exe

# 2. Compilation et flash PlatformIO (Heltec WiFi LoRa 32 V4.3)
pio run -e probe -t upload
pio run -e gateway -t upload

# 3. Station PC (à partir de samedi après intégration de station/ et app/)
python station/train_model.py
python station/main.py
```

---

## 🤖 Modèles IA, API, Jeux de données & Outils (Règles 04–05)

| Catégorie | Nom | Rôle dans BlindStorm | Licence / Conditions |
| :--- | :--- | :--- | :--- |
| **Modèle SLM local** | `Qwen/Qwen2.5-0.5B-Instruct` (`Ollama`) | Synthèse tactique hors ligne sur **Station** (`~390 Mo`) | Apache-2.0 |
| **Modèles ML / TinyML** | `scikit-learn` (`RandomForestClassifier`, `DecisionTreeClassifier`) | Fusion temporelle `3 s` (**Station**) & export `TinyML` `C++17` (**Sonde**) | BSD-3-Clause |
| **API / Synthèse vocale** | **ElevenLabs** Text-to-Speech API (`eleven_multilingual_v2`) | Génération du pack créole haïtien local & synthèse dynamique N1 | Commerciale / Crédits Hackathon |
| **Jeu de données** | `BlindStorm-LD2420-Bench-574` (`data/radar_bench/*.csv`) | `574` trames réelles 16 portes capturées au banc par l'**Équipe Lanterne** | MIT / CC-BY-4.0 |
| **Bibliothèques C++17** | `jgromes/RadioLib` (`^7.1.0`), `olikraus/U8g2` (`^2.35.0`), `arduino-esp32` | Pilotage `SX1262`, extinction OLED `0xAE`, pile `BLE` ESP32-S3 | MIT / BSD-2-Clause / LGPL-2.1 |
| **Python & Flutter** | `pyserial`, `websockets`, `numpy`, `Flutter`, `usb_serial`, `web_socket_channel` | Ingestion Série USB/LoRa, WebSocket local, UI unifiée Web & APK (`armeabi-v7a`) | BSD-3-Clause / MIT |

---

## 🗺️ Évolution future (Roadmap post-hackathon)
- **Relevé spatial** 3D manuel par ajout du capteur ToF `VL53L1X` (`BS_FEAT_TOF_VL53L1X`), préamplification active `LMC6482AIN` (`BS_FEAT_OPAMP_LMC6482`) et batterie `LiPo 3000 mAh` dédiée (`BS_FEAT_VBAT_ADC`) en boîtier IP65.

---

[ayiti.ai](https://www.ayiti.ai)

