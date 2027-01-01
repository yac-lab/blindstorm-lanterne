# BlindStorm

**Détection de présence hors ligne pour les équipes de secours.**

[Essayer la démo](https://blindstorm-lanterne.pages.dev) · [Documentation](docs/README.md) · [English](#english)

[![Poste de commandement BlindStorm : alerte confirmée, scope radar et annonce en créole haïtien](docs/images/demo-alerte.png)](https://blindstorm-lanterne.pages.dev)

*La démo en ligne rejoue des captures radar enregistrées au banc.*

Après un effondrement, BlindStorm aide les secouristes à repérer des indices de présence, même sans électricité, Internet ni réseau mobile. Un boîtier de terrain, la **Sonde**, analyse ses capteurs avec un modèle d’IA embarqué. Elle envoie ses alertes par radio au poste de commandement, ou par USB à un téléphone Android, avec des annonces vocales en créole haïtien.

BlindStorm est un prototype. Une alerte signifie « vérifiez cette zone », et une zone calme ne garantit pas l’absence de personnes.

## English

BlindStorm helps rescue teams find signs of presence after a building collapse, even without power, Internet or mobile coverage.

- **Probe:** a field device that combines a radar, a motion sensor and a vibration sensor, and runs a TinyML model on an ESP32-S3.
- **Link:** alerts travel over LoRa radio to the command post, or over USB to an Android phone.
- **Console:** a Flutter app shows the readings and plays voice alerts in Haitian Creole.

On bench recordings, the on-device model reaches 93.17% accuracy in cross-validation. These recordings come from a single environment. LoRa range and detection through rubble have not been measured yet, so BlindStorm remains a prototype and every alert must be checked by people.

[Live demo](https://blindstorm-lanterne.pages.dev) · [Technical overview in English](docs/presentation-technique/en/README.md)

## Le projet

Réalisé par l’Équipe Lanterne pour l’**Ayiti AI Hackathon 2026**, du 4 au 6 décembre 2026, dans le défi « Hors ligne, Edge et monde physique ».

### Utilisateur en Haïti et problème traité

Pour le secourisme d’urgence, nous prenons le cas de Jean-Marc, chef d’équipe volontaire de la Protection civile haïtienne à Delmas. Lors d’un effondrement, il doit repérer des signes de présence et coordonner les recherches pendant les premières heures, même en cas de coupure électrique et cellulaire. BlindStorm associe un radar de présence, l’Écoute structurelle pour relever des coups sur une paroi, et le Repérage RF passif BLE. Une Trame d’alerte peut être relayée par LoRa vers la Station.

Au quotidien, un vigile peut aussi vérifier la présence derrière un mur d’enceinte ou un portail pendant une coupure de courant.

## Statut

- **Sonde et Passerelle**. Deux Heltec V4.3 assurent l’acquisition et le relais LoRa à 915 MHz (14 dBm maximum). La Sonde associe radar, IMU et piézo 35 mm avec étage actif LMC6482AIN. Elle transmet les mêmes Trames d’alerte de 24 octets avec CRC-16 par USB-OTG vers Android et par LoRa vers la Passerelle, reliée en USB à la Station PC. [Assemblage](docs/hw/assemblage.md) · [Diagnostic de la Sonde](docs/hw/diagnostic-sonde.md)
- **Station**. En Série, elle décode les Trames d’alerte, réessaie le port chaque seconde après débranchement et publie le direct sur le WebSocket local. L’analyse par Sonde suit les pertes, la distance et les frappes. Le journal JSONL se relit avec `station/analysis.py`. En Rejeu, elle relit les captures radar du banc. Elle n’appelle aucun service distant.
- **Application**. Le Web local utilise CanvasKit, Noto Sans et quatre annonces créoles embarqués, sans CDN. L’APK USB-OTG unifié (version 2.0.0) est construit sans permission Internet. Nous l’avons validé sur le Moto G Pure les 26 et 27 décembre 2026. Une consigne du QG s’y affiche en bandeau avec une vibration, et l’écran reste allumé. Si la Station décroche, le Web affiche « Station injoignable », garde les dernières alertes et tente la reconnexion. La Démo ne démarre que sur un geste. [Essai APK](app/android/ESSAI_APK.md)
- **Repérage RF passif**. La Sonde écoute les annonces BLE par fenêtres de 1,5 s, avec 10 s entre la fin d’un scan et l’échéance du suivant. Un balayage passif BLE puis Wi-Fi se lance aussi depuis le téléphone, en mode rapide (~12 s) ou complet (~20 s) ; le QG en reçoit le bilan. [Spécification RF](docs/hw/rf-passive-scan.md)
- **TinyML**. Nous utilisons v1 en direct. Le candidat v2 sans distance a été évalué sur les captures terrain, avec une parité Python ↔ C++ de 712/712 trames. [Rapport v2](docs/ML_V2_CANDIDATE_REPORT.md)

| Métrique vérifiée | Résultat | Périmètre |
| --- | --- | --- |
| Corpus radar | **571 trames** | 191 sans présence, 190 immobiles, 190 en mouvement |
| RandomForest, modèle de comparaison | **93,87 %** | Exactitude au banc, validation croisée sur cinq blocs chronologiques. La Station ne l’exécute plus |
| TinyML Sonde v1 | **93,17 %** | Exactitude au banc, même protocole de validation |
| TinyML Sonde v1 en rejeu | **94,75 %** | 541/571 sur le corpus d’entraînement |
| Tests automatisés | **137 natifs par rôle, 109 Station, 225 Flutter** | Vérification du 27 décembre 2026 à `6ed5a9c`. [Vérifications](docs/presentation-technique/README.md) |

Les exactitudes au banc proviennent d’un seul environnement. La portée LoRa et la détection à travers des décombres restent à mesurer.

## Déclaration de code préexistant (Règle 03)

- **Avant le coup d’envoi**. Nous avions préparé les spécifications matérielles et le brochage, validé la coexistence des capteurs au banc, collecté les 571 trames radar et écrit le socle PlatformIO, la configuration, le parseur LD2420 initial et ses tests natifs.
- **Pendant le hackathon**. Nous avons ajouté `AlertFrameV2`, le classifieur TinyML, la couche HAL des firmwares Sonde et Passerelle, la Station Python en modes Série et Rejeu avec son analyse temporelle et son journal de session, et l’interface Flutter Web avec Mode Démo Autonome.

[Guide des équipes et règles de soumission](https://hackathon.ayiti.ai/en/guidelines)

## Architecture et lancement hors ligne

```text
Capteurs → Sonde (TinyML C++17) ┬→ USB-OTG → application Android
                               └→ LoRa 915 MHz → Passerelle → USB → Station Python → WebSocket local → Flutter Web
Station Python (Série) → analyse temporelle → console et data/sessions/*.jsonl
Captures radar → Station Python (Rejeu) → WebSocket local → Flutter Web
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

La Station fonctionne entièrement hors ligne et écoute sur `127.0.0.1:8765` par défaut.

**Hors ligne, terminal 2.** Depuis la racine, compilons et servons l’application.

```powershell
Set-Location .\app
flutter analyze --no-pub
flutter build web --release --no-web-resources-cdn --no-pub
python -m http.server 8080 --bind 127.0.0.1 --directory .\build\web
```

Ouvrons [BlindStorm en local](http://127.0.0.1:8080), puis cliquons sur **Activer le son**. Le bouton **Lancer la démonstration** permet de rejouer les captures intégrées sans lancer la Station.

## Modèles IA, données, licences et outils (Règles 04 et 05)

| Catégorie | Composant et usage | Licence ou conditions |
| --- | --- | --- |
| IA locale | `DecisionTreeClassifier` exporté en TinyML C++17 dans la Sonde. En Rejeu, la confiance affichée vient d’un relevé unique d’un `RandomForestClassifier`, enregistré dans `station/replay_confidence.json` | scikit-learn, BSD-3-Clause |
| Données | **BlindStorm-LD2420-Bench-571**, 571 trames annotées par l’Équipe Lanterne dans `data/radar_bench/` | [CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/), attribution Équipe Lanterne |
| Voix créole | Fatiman-TTS-v1, export ONNX, de Jean Sauvenel Beaudry, issu de Pocket TTS de Kyutai | [CC-BY-4.0, fiche de l’auteur](https://thetrio.space/fatiman/) |
| Police embarquée | Noto Sans, The Noto Project Authors | [SIL OFL 1.1](app/assets/fonts/OFL.txt) |
| Dépendances Python | `pyserial` et `websockets` pour la Station, `scikit-learn` et `numpy` pour les seuls outils de laboratoire | BSD-3-Clause |
| Application Flutter | Flutter et `flutter_localizations`, `web`, `web_socket_channel`, `usb_serial`, `cupertino_icons`, `flutter_test` et `flutter_lints` | BSD-3-Clause, sauf `cupertino_icons` (MIT) |
| Firmware | RadioLib, U8g2 et Arduino-ESP32, compilés avec PlatformIO | MIT, BSD-2-Clause et LGPL-2.1, respectivement |
| Construction et diffusion | Python, g++, Flutter et Cloudflare Pages | Licences et conditions de leurs éditeurs |
| Assistance au développement | Claude Code, Codex et Gemini utilisés pour le code et sa revue | Conditions des services Anthropic, OpenAI et Google |

Nous avons généré les quatre annonces créoles avec la voix `man3`, puis converti les WAV en MP3 avec FFmpeg. Les fichiers sont identiques dans `station/audio/` et `app/assets/audio/`. [Démo de génération The Trio Serie](https://huggingface.co/spaces/jsbeaudry/The-Trio-Serie)

## Équipe Lanterne

- Yves Angello Cesar ([@yac-lab](https://github.com/yac-lab))
- Adan Igor Bazile

## Licence

Le code est publié sous [licence MIT](LICENSE). Les données radar, la voix créole et la police gardent leurs propres licences, indiquées dans le tableau ci-dessus.

## Feuille de route

Nous voulons élargir la collecte à d’autres sujets, pièces et obstacles avec `probe_rawradar`, puis mesurer les faux positifs et les alertes confirmées avant d’envisager le passage à TinyML v2. Restent à mesurer la portée LoRa, l’autonomie USB-OTG et le courant de crête du balayage à la demande sur le Moto G Pure. [Protocole terrain](docs/FIELD_TEST_PROTOCOL.md)
