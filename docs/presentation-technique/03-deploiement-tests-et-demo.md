# 03 — Déploiement, tests et démonstration

[Index](README.md)

Les commandes ci-dessous s’exécutent dans PowerShell à la racine du dépôt, sauf indication contraire. Les ports donnés en exemple dépendent de l’affectation USB de Windows.

## Pile et préparation

| Périmètre | Prérequis |
| --- | --- |
| Firmware | `g++` compatible C++17 pour les tests hôtes. PlatformIO et la cible `heltec_wifi_lora_32_V4` sous Arduino pour la compilation ESP32-S3. La configuration fixe la plateforme `platformio/espressif32 @ 8.0.0` et déclare RadioLib et U8g2. |
| Station | Python avec les deux dépendances figées dans `station/requirements.txt` (pySerial et websockets). Le rejeu Station utilise les CSV fournis. Les outils d’entraînement et de stress de `station/tools/` demandent en plus `station/requirements-ml.txt` (scikit-learn et NumPy) ; sans lui, leurs tests sont sautés. |
| Console | SDK Flutter comprenant un Dart compatible avec `^3.9.0`. Un navigateur sert à la Console Web. Le SDK Android et ses outils de build sont requis pour construire et auditer l’APK. |
| Exécution avec matériel | Sonde et Passerelle pour le trajet LoRa. Port Série libre pour la Station. Téléphone Android compatible USB-OTG pour la liaison terrain directe. |

Installation des dépendances logicielles avec les manifestes du dépôt. Le script de vérification et le lanceur privilégient l’interpréteur de `station\.venv` lorsqu’il existe.

```powershell
python -m venv .\station\.venv
& .\station\.venv\Scripts\python.exe -m pip install -r .\station\requirements.txt

Push-Location .\app
flutter pub get
Pop-Location
```

[platformio.ini](../../platformio.ini) · [station/requirements.txt](../../station/requirements.txt) · [app/pubspec.yaml](../../app/pubspec.yaml) · [scripts/verify.ps1](../../scripts/verify.ps1).

## Compilation et vérification

```powershell
.\scripts\verify.ps1 -Scope all
```

Le script exécute les contrôles suivants. Le premier échec arrête la suite.

| Commande par périmètre | Contrôles exécutés |
| --- | --- |
| `.\scripts\verify.ps1 -Scope firmware` | Compile et exécute les suites natives avec `BS_NODE_ROLE=1` et `BS_NODE_ROLE=2`, puis lance `pio run -e probe_diag -e probe -e gateway`. |
| `.\scripts\verify.ps1 -Scope station` | Lance `python -m unittest discover -s station -p "test_*.py"` avec l’interpréteur sélectionné, puis `python -X utf8 -m unittest discover -s station/tools -p "test_*.py"`, car la première découverte ne descend pas dans ce dossier. |
| `.\scripts\verify.ps1 -Scope app -BuildWeb` | Lance `flutter analyze`, vérifie l’isolation des imports Web et Android et exécute les tests Flutter VM. Compile ensuite via `flutter build web --release --no-web-resources-cdn` et contrôle l’absence de références CDN ciblées ainsi que la présence de CanvasKit local. `-Scope all` inclut ce build. |
| `.\scripts\verify.ps1 -Scope app -BuildApk` | Ajoute `flutter build apk --release --target-platform android-arm`. L’audit `aapt` vérifie l’ABI `armeabi-v7a`, l’absence de permission Internet et la présence de quatre MP3 stockés sans compression. |

Pour relancer uniquement les tests des outils de la Station, utiliser la découverte dédiée depuis la racine.

```powershell
& .\station\.venv\Scripts\python.exe -X utf8 -m unittest discover -s station/tools -p 'test_*.py'
```

Les suites natives exercent le moteur de fusion, les codecs, les files radio et l’analyse des observations RF avec des entrées de test. La Station couvre notamment le rejeu WebSocket, le multiplexage Série, les retraits de doublons et le journal. Les tests Dart vérifient les contrats, les transitions de source, les commandes et des états d’interface. Le script exclut explicitement les tests annotés `@TestOn('browser')` de la passe VM. Une vérification de l’ensemble câblé et de la radio reste une opération distincte. [Script de vérification](../../scripts/verify.ps1) · [tests natifs](../../test/native/) · [tests Station](../../station/test_station.py) · [tests Dart](../../app/test/).

## Exécution avec matériel

Une fois les firmwares `probe` et `gateway` chargés sur leurs cartes respectives, la Station ouvre le port USB de la Passerelle. Pour l’exemple du lanceur, elle utilise `COM5` à 115 200 bauds. Le serveur HTTP local sert le build Web sur le port 8080.

```powershell
.\scripts\verify.ps1 -Scope app -BuildWeb
.\scripts\preflight_jury.ps1
.\scripts\start_demo.ps1 -Port COM5 -Baud 115200 -HttpPort 8080
```

Le précontrôle inspecte le build Web et les ports TCP 8080 et 8765. Il vérifie aussi `COM5` et l’environnement Android via ADB lorsque ces contrôles sont possibles. L’option `-SkipHardware` limite le contrôle au build Web et aux ports TCP. Les codes de sortie sont 0 pour succès, 1 pour échec et 2 en présence d’avertissements.

Le lanceur exige un build Web existant et teste la disponibilité du port Série et du port HTTP. Il démarre la Station en mode `serial` et sert le site sur `http://127.0.0.1:8080`. Sur cette adresse, la console essaie automatiquement `ws://127.0.0.1:8765`. `Ctrl+C` arrête les deux processus. Pour démarrer la Station seule, la commande suivante expose les mêmes données WebSocket. Le journal Série est écrit par défaut dans `data/sessions/`. L’option `--no-journal` maintient l’analyse sans enregistrer le journal.

```powershell
& .\station\.venv\Scripts\python.exe .\station\main.py --mode serial --port COM5 --baud 115200
```

Le téléphone se relie directement à la Sonde en USB-OTG avec l’APK ([installation et essais](../../app/android/ESSAI_APK.md)). Pour contrôler la Sonde depuis le PC, suivre le [diagnostic cadencé](../hw/diagnostic-sonde.md) avec le profil `probe` et le port détecté pour la Sonde (`COM7` au banc). [Lanceur local](../../scripts/start_demo.ps1) · [précontrôle](../../scripts/preflight_jury.ps1) · [arguments de la Station](../../station/main.py) · [document d’assemblage](../hw/assemblage.md).

## Démonstration sans matériel

Pour le mode autonome, servir le build Web statique puis toucher **Lancer la démonstration**, même si la console locale tente de se connecter à la Station. Les trois scénarios et les annonces proviennent des ressources embarquées.

```powershell
.\scripts\verify.ps1 -Scope app -BuildWeb
& .\station\.venv\Scripts\python.exe -m http.server 8080 --bind 127.0.0.1 --directory app/build/web
```

Pour exercer la chaîne WebSocket en simulation, exécuter aussi la Station en mode `replay` dans un second terminal. Elle lit les captures CSV du banc et les publie avec leur confiance enregistrée. Le navigateur sur `http://127.0.0.1:8080` peut alors utiliser la Station locale.

```powershell
& .\station\.venv\Scripts\python.exe .\station\main.py --mode replay --scenario auto
```

[app/lib/feed.dart](../../app/lib/feed.dart) · [capture embarquée](../../app/assets/radar_replay.json) · [station/main.py](../../station/main.py) · [captures CSV](../../data/radar_bench/).

## Cloudflare Pages et fonctionnement hors ligne

La cible publiable sur Cloudflare Pages est le dossier statique `app/build/web` produit par la commande de build. Cette cible contient le code Flutter Web et ses ressources. Les firmwares sont exécutés sur les cartes et la Station Python sur le PC. Le mode terrain peut servir le même artefact sur `127.0.0.1` et ouvrir le WebSocket de la Station sur cette machine.

L’option `--no-web-resources-cdn` et le fichier d’amorçage placent CanvasKit et les chemins de repli des polices sous des URL relatives. Les polices NotoSans, les captures et les quatre MP3 de l’application sont embarqués. L’accès initial à une URL hébergée dépend de la connexion à cet hébergeur. Le lancement hors ligne depuis un poste neuf repose sur une copie du build servie localement. La Station fonctionne hors ligne avec ses clips locaux et n’appelle aucun service distant.

| Cible de livraison | Rôle et niveau de preuve |
| --- | --- |
| `main` | Branche de référence du dépôt pour les parcours avec matériel, la Station et la Démo autonome. |
| Aperçu public | Démo autonome hébergée, accessible depuis le [README du projet](../../README.md). |

Les scripts du dépôt construisent, vérifient et servent l’artefact en local. Le commit, les réglages et la commande utilisés pour la publication de l’aperçu ne sont pas établis dans le dépôt. [Script de build](../../scripts/verify.ps1) · [amorçage Flutter Web](../../app/web/flutter_bootstrap.js) · [ressources embarquées](../../app/pubspec.yaml) · [choix de la source](../../app/lib/feed.dart) · [voix côté Station](../../station/voice_service.py).
