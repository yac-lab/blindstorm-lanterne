# Lanterne

**Ayiti AI Hackathon 2026** · Du 4 au 6 décembre 2026

**Défi** · Hors ligne, Edge et monde physique

**Thème** · L’IA au-delà des conditions idéales

## BlindStorm — « Sentir l’espace, percer la nuit »

Nous développons une plateforme de détection de présence et d’Écoute structurelle destinée aux interventions sans secteur ni réseau mobile. La **Sonde** analyse ses capteurs et transmet des **Trames d’alerte** à la **Passerelle**. La **Station** les restitue dans l’application Flutter Web.

[Démo interactive BlindStorm sur Cloudflare Pages](https://blindstorm-lanterne.pages.dev)

## Statut

- **Sonde et Passerelle**. La Trame d’alerte binaire `AlertFrameV2` (24 octets, CRC-16), le classifieur TinyML et la chaîne série sont implémentés. Nous avons validé au banc la coexistence de LoRa 915 MHz (`KCT8103L`, 14 dBm), du radar `HLK-LD2420`, de l’IMU `MPU-6050` et du piézo 35 mm.
- **Station**. En Rejeu, nous utilisons le RandomForest sur une fenêtre de trois secondes. En Série, nous lisons la Passerelle USB et affichons les mesures de la Sonde. La Station réessaie le port toutes les secondes après débranchement. Les annonces vocales en Série sont espacées d’au moins huit secondes.
- **Application Web**. Le Mode Démo Autonome démarre sur Cloudflare Pages. En local, la connexion à la Station se rétablit automatiquement après une coupure. Les captures, les polices et la lecture des annonces locales sont prévues pour une utilisation sans Internet.

| Métrique vérifiée | Résultat | Vérification |
| --- | --- | --- |
| Corpus radar | **571 trames** | 191 sans présence, 190 immobiles, 190 en mouvement |
| RandomForest Station | **93,87 %** | Exactitude en validation croisée, cinq blocs chronologiques |
| TinyML Sonde | **93,17 %** | Exactitude en validation croisée, cinq blocs chronologiques |
| TinyML Sonde en rejeu | **94,75 %** | 541/571 sur le corpus d’entraînement, via le test natif de rejeu |
| Tests natifs C++17 | **45/45 Sonde et 45/45 Passerelle** | `test/native/`, deux rôles compilés et exécutés |
| Tests Python Station | **16/16** | Codec, WebSocket, reconnexion Série, distance inconnue et annonces |

Ces mesures portent sur des captures de banc. La portée radio et la détection à travers des décombres restent à quantifier sur le terrain.

## Utilisateur en Haïti et problème traité

Pour le secourisme d’urgence, nous prenons le cas de Jean-Marc, chef d’équipe volontaire de la Protection civile haïtienne à Delmas. Lors d’un effondrement, il doit repérer des signes de présence et coordonner les recherches pendant les premières heures, même en cas de coupure électrique et cellulaire. BlindStorm associe un radar de présence, l’Écoute structurelle pour relever des coups sur une paroi, et le Repérage RF passif à la demande. Une Trame d’alerte peut être relayée par LoRa vers la Station.

Au quotidien, un vigile peut aussi vérifier la présence derrière un mur d’enceinte ou un portail pendant une coupure de courant.

## Déclaration de code préexistant (Règle 03)

- **Avant le coup d’envoi**. Nous avions préparé les spécifications matérielles et le brochage, validé la coexistence des capteurs au banc, collecté les 571 trames radar et écrit le socle PlatformIO, la configuration, le parseur LD2420 initial et ses tests natifs.
- **Pendant le hackathon**. Nous avons ajouté `AlertFrameV2`, le classifieur TinyML, la couche HAL des firmwares Sonde et Passerelle, la Station Python en modes Série et Rejeu, et l’interface Flutter Web avec Mode Démo Autonome.

[Guide des équipes et règles de soumission](https://hackathon.ayiti.ai/en/guidelines)

## Architecture et lancement hors ligne

```text
Capteurs → Sonde (TinyML C++17) → LoRa 915 MHz → Passerelle → USB → Station Python
Captures radar → Station Python (RandomForest en Rejeu) → WebSocket local → Flutter Web
Captures embarquées → Flutter Web en Mode Démo Autonome
```

**Préparation, avec Internet.** Depuis la racine du dépôt, avec Python 3.14 et Flutter installés, préparons les dépendances pour ce système.

```powershell
python -m pip download -r .\station\requirements.txt -d .\station\.venv\wheelhouse
Push-Location .\app
flutter precache --web
flutter pub get
Pop-Location
```

**Hors ligne, terminal 1.** Depuis la racine, installons les roues locales, vérifions la Station puis choisissons Rejeu ou Série. En Série, remplaçons `COM5` par le port de la Passerelle.

```powershell
python -m venv .\station\.venv
.\station\.venv\Scripts\python.exe -m pip install --no-index --find-links .\station\.venv\wheelhouse -r .\station\requirements.txt
.\station\.venv\Scripts\python.exe -X utf8 -m unittest discover -s .\station -v

# Rejeu
.\station\.venv\Scripts\python.exe -X utf8 .\station\main.py --mode replay --scenario auto
# Ou Série, dans ce même terminal après Ctrl+C
.\station\.venv\Scripts\python.exe -X utf8 .\station\main.py --mode serial --port COM5 --baud 115200
```

Pour rester entièrement hors ligne, laissons `ELEVENLABS_API_KEY` vide dans l’environnement et dans `station/.env`. La Station écoute sur `127.0.0.1:8765` par défaut.

**Hors ligne, terminal 2.** Depuis la racine, compilons et servons l’application.

```powershell
Set-Location .\app
flutter analyze --no-pub
flutter build web --release --no-web-resources-cdn --no-pub
python -m http.server 8080 --bind 127.0.0.1 --directory .\build\web
```

Ouvrons [BlindStorm en local](http://127.0.0.1:8080), puis cliquons sur **Activer le son**. Le bouton **Démo autonome** permet de rejouer les captures intégrées sans lancer la Station.

## Modèles IA, données, licences et outils (Règles 04 et 05)

| Catégorie | Composant et usage | Licence ou conditions |
| --- | --- | --- |
| IA locale | `RandomForestClassifier` pour le Rejeu Station, `DecisionTreeClassifier` exporté en TinyML C++17 dans la Sonde | scikit-learn, BSD-3-Clause |
| Données | **BlindStorm-LD2420-Bench-571**, 571 trames annotées par l’Équipe Lanterne dans `data/radar_bench/` | [CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/), attribution Équipe Lanterne |
| Voix créole | Fatiman-TTS-v1, export ONNX, de Jean Sauvenel Beaudry, issu de Pocket TTS de Kyutai | [CC-BY-4.0, fiche de l’auteur](https://thetrio.space/fatiman/) |
| Synthèse de secours | ElevenLabs `eleven_multilingual_v2`, repli cloud optionnel de la Station, activé par clé | Conditions commerciales ElevenLabs |
| Police embarquée | Noto Sans, The Noto Project Authors | [SIL OFL 1.1](app/assets/fonts/OFL.txt) |
| Dépendances Python | `numpy`, `joblib`, `pyserial`, `websockets`, `python-dotenv` et `requests` | BSD-3-Clause pour les cinq premières, Apache-2.0 pour `requests` |
| Flutter Web | Flutter et `flutter_localizations`, `web`, `web_socket_channel`, `cupertino_icons` et `flutter_lints` | BSD-3-Clause |
| Firmware | RadioLib, U8g2 et Arduino-ESP32, compilés avec PlatformIO | MIT, BSD-2-Clause et LGPL-2.1, respectivement |
| Construction et diffusion | Python, g++, Flutter et Cloudflare Pages | Licences et conditions de leurs éditeurs |
| Assistance au développement | Claude Code, Codex et Gemini utilisés pour le code et sa revue | Conditions des services Anthropic, OpenAI et Google |

Nous avons généré les quatre annonces créoles avec la voix `man3`, puis converti les WAV en MP3 avec FFmpeg. Les fichiers sont identiques dans `station/audio/` et `app/assets/audio/`. [Démo de génération The Trio Serie](https://huggingface.co/spaces/jsbeaudry/The-Trio-Serie)

## Évolutions futures

- Synthèse tactique avec `Qwen2.5-0.5B-Instruct` via Ollama.
- APK Android `armeabi-v7a` et connexion USB-OTG au Motorola Moto G Pure.
- Synthèse vocale par le système d’exploitation en dernier repli.
- Relevé spatial 3D avec capteur ToF `VL53L1X`, préamplification active `LMC6482AIN` et alimentation LiPo dédiée.
