# Essai APK Sonde USB — Équipe Lanterne

## APK 2.0.0 : validé sur le Moto G Pure (27 décembre 2026)

| APK | |
| --- | --- |
| Code source | `main` à `6ed5a9c` |
| Version | `2.0.0` (code 2) |
| Taille | 16 865 832 octets |
| SHA-256 | `3f151307148126cbdf85cf53b1bf7750a9ded59166c17b29a1b5dfe7c4ba0a24` |
| Audit | `armeabi-v7a` seule, minSdk 24, targetSdk 36, aucune permission Internet, 4 MP3 non compressés |
| Signature | clé de débogage du PC qui compile |

**Contrôlé avec cet APK, le 27 décembre :**

- une consigne du QG ouvre le bandeau et fait vibrer le téléphone, en Vue
  Opérateur comme en Vue Diagnostic ;
- l’écran reste allumé après 45 s sans toucher, veille du téléphone à 30 s ;
- le bilan d’un balayage RF s’affiche sur le Moto et arrive une seule fois au QG.

**Contrôlé avec la compilation précédente de la version 2.0.0, les 26 et 27 décembre :**

- Trames d’alerte lues en direct ; la lecture reprend seule après un débranchement ;
- double frappe : 7 alertes confirmées sur 7 ;
- présence au radar, confirmée jusqu’à 1,5 m environ ;
- annonces créoles entendues ;
- messages dans les deux sens, y compris pendant une alerte continue.

**Couvert par les tests sur PC, mais pas joué sur le téléphone :** démonstration
sans Sonde, « Posez la Sonde », « Fermer le port » puis « Rechercher USB »,
bouton Retour d’Android.

**À mesurer :** autonomie avec l’écran allumé et courant de crête pendant un
balayage RF.

Installer depuis la racine du dépôt, Moto relié au PC et débogage USB activé.
Attendu : `Success`, puis `versionName=2.0.0`.

```powershell
.\scripts\verify.ps1 -Scope app -BuildApk
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
& $adb install -r .\app\build\app\outputs\flutter-apk\app-release.apk
& $adb shell dumpsys package ht.lanterne.blindstorm | Select-String 'versionName|lastUpdateTime'
```

Si Android refuse la mise à jour, la clé diffère : désinstaller l’ancienne version,
puis recommencer. Sans vibration, activer la vibration au toucher dans les réglages
du téléphone et couper l’économiseur de batterie.

## Mise à jour : APK unifié (`feat/unified-polish`)

Le prototype ci-dessous est intégré à l’application principale : plus
d’entrée `probe_usb_main.dart`, plus de `--target`. Le même `lib/main.dart`
compile pour la Station Web et pour l’APK (imports conditionnels de
`lib/platform/`). L’APK montre la console BlindStorm complète : source
« Sonde USB-OTG » ouverte automatiquement au branchement, badge LIVE/SILENCE,
statut IMU, carte de décision, scope 1D, diagnostic USB en Vue Diagnostic
et lecture locale des 4 MP3 créoles (`MediaPlayer`, canal
`blindstorm/voice`) commandée par « Activer / Couper le son ». La Station
WebSocket n’est pas proposée sur Android (aucune permission Internet).
Libellé Android : « BlindStorm ». Essai de l’APK unifié sur le Moto :
**fait** (section précédente).

Commande : `.\scripts\verify.ps1 -Scope app -BuildApk` (build + audit aapt).

## Historique du prototype

Toute la suite de ce document date du 5 décembre 2026, avant l’essai sur le Moto.

Branche : `codex/apk-probe-usb`, issue de `main` (`7fad920`).
Essai commencé le 5 décembre 2026 à 16 h 46 (America/New_York), plafond 2 h.

## Résultat et limites

Nous avons compilé un APK de test signé avec la clé de débogage :
`app/build/app/outputs/flutter-apk/app-release.apk` (~13,7 Mo).
Contrôle `aapt` : ABI **armeabi-v7a** uniquement, minSdk **24**, targetSdk **36**,
fonction USB Host requise et **aucune permission Internet**.

Le Moto G Pure est indisponible (confirmation de l’utilisateur). Nous ne pouvons
pas valider l’installation, la réception OTG réelle, la progression de `seq`,
l’alimentation de la Sonde ou l’absence de redémarrage. Le critère de réussite
terrain **n’est pas atteint**. Ne pas confondre tests de canaux simulés et mesure
sur matériel. Nous arrêtons au résultat logiciel vérifiable, sans attendre 2 h
pour un téléphone indisponible.

## Java et plugin USB

`flutter doctor -v` : Flutter 3.44.1 / Dart 3.12.1. Le PATH contient JDK 26,
mais Flutter sélectionne le **JBR 25 d’Android Studio**. Le squelette génère
AGP 9.0.1 / Gradle 9.1.0 ; le journal du daemon confirme Java 25. Le build APK
réussit avec cet outillage. Aucun changement global Java/Flutter n’a été fait.
L’état des licences est « inconnu » dans doctor, mais la compilation réussit
avec les composants installés ; aucune nouvelle acceptation n’a été effectuée.

Un seul plugin série : **usb_serial: 0.6.0** (version exacte). Le pilote CDC de
0.5.2 activait DTR/RTS dans `open()` ; cette version n’est pas retenue.
La 0.6.0 utilise les pilotes mik3y et mémorise DTR/RTS avant ouverture.
Nous appelons `setDTR(false)`, `setRTS(false)`, contrôle de flux OFF, 115200/8N1,
puis `open()`. L’absence de reset reste à mesurer sur la Sonde.

Sources : [versions du plugin](https://pub.dev/packages/usb_serial/changelog),
[compatibilité Gradle](https://docs.gradle.org/current/userguide/compatibility.html).
Un JDK 17 ou 21 portable reste une option en cas de futur blocage confirmé,
uniquement après accord ; aucun téléchargement de JDK n’a été effectué.

## Audit contract-sync

Le décodeur Dart n’importe ni Flutter ni `feed.dart`. Les tests sont exécutés
dans la VM ; les tests de l’écran utilisent des canaux Android simulés.

| Octets | Contrat C++ / Python / Dart vérifié |
| --- | --- |
| 0 | version = 2 |
| 1 | type : alerte = 1, heartbeat = 2 |
| 2–3 | seq, uint16 little-endian |
| 4–7 | uptime_ms, uint32 little-endian |
| 8–9 | dist_cm, uint16 LE ; 0xFFFF → null dans Dart et le JSON Station |
| 10–11 | piezo_shock, uint16 LE |
| 12 | classe : none=0, presence=1, vitalSign=2, structuralKnock=3, unknown=4 |
| 13 | état : idle=0, suspect=1, confirmed=2 |
| 14 | confiance : 0..100 |
| 15 | flags : IMU stable=0x01, BLE=0x02, radar perdu=0x04, piézo=0x08 ; masque 0x0F |
| 16 | radar_state : 0..3 |
| 17 | ble_count : uint8 |
| 18 | node_id : uint8 |
| 19–21 | réservés ignorés au décodage, inclus dans le CRC |
| 22–23 | CRC-16/CCITT-FALSE LE sur 0..21 : poly 0x1021, init 0xFFFF, sans réflexion, xorout 0 |

Taille exacte : **24 octets**. GOLDEN identique à `station/test_alert_frame.py` :
`02013412efcdab89670478560302630b03ff2a00000023b6` (CRC 0xB623).
La Station conserve la sentinelle dans son objet binaire puis la convertit en
`null` dans son JSON ; `feed.dart` lit ce nullable et le masque radar 0x04.
Les noms JSON de classes sont absent/dynamic/static/structural_knock/unknown ;
les enums Dart gardent les valeurs binaires et l’écran utilise des libellés
probabilistes. Aucune divergence de disposition ou de flags relevée.

Le flux est traité sans séparateur texte : validation complète + CRC, décalage
d’un octet après candidat invalide, tampon inférieur à 24 octets entre appels.
Les compteurs exposent les octets écartés et les candidats invalides.

## Reproduire depuis PowerShell

```powershell
Set-Location -LiteralPath '<racine-du-depot>'
.\scripts\verify.ps1 -Scope app -BuildWeb
Push-Location app
flutter test test/alert_frame_test.dart --reporter expanded
flutter build apk --release --target-platform android-arm
Pop-Location
$apkAdb = Join-Path $env:LOCALAPPDATA 'Android\Sdk\platform-tools\adb.exe'
& $apkAdb devices -l
# Seulement lorsque le Moto est raccordé au PC et autorisé :
& $apkAdb install -r '.\app\build\app\outputs\flutter-apk\app-release.apk'
& $apkAdb shell am start -n ht.lanterne.blindstorm/.MainActivity
```

(Prototype : il fallait `--target lib/probe_usb_main.dart` ; inutile depuis l’APK unifié.) Le squelette a été créé
avec `flutter create --platforms=android` dans un répertoire temporaire sous
`app/android/`, puis seul son dossier Android a été conservé. Les fichiers
interdits du client Web n’ont pas été modifiés.

La résolution Flutter régénère automatiquement `pubspec.lock`. Ce fichier
n’étant pas autorisé dans la mission, nous restaurons son contenu initial en
fin de vérification ; la dépendance USB reste figée dans `pubspec.yaml`.
`SYNC_GEMINI.md` et `MON_GUIDE.md` sont également hors de la liste autorisée ;
les commandes et ce rapport restent dans `app/android/`.

## Essai sur le Moto lorsqu’il sera disponible

1. Installer l’APK depuis le PC, débrancher le téléphone du PC et brancher la
   Sonde via un adaptateur OTG avec câble de données. Ouvrir l’application,
   rechercher USB, sélectionner la Sonde et accepter l’autorisation Android.
2. Observer au moins trois Trames d’alerte valides : `seq` doit progresser et
   l’âge doit retomber périodiquement. Ne pas conclure avec les seuls octets reçus.
3. Laisser la Sonde alimentée, relever seq/uptime, fermer puis rouvrir le port
   **sans débrancher l’OTG**. Comparer première seq, seq courante et uptime.
   Le compteur de reculs doit rester à zéro. Les débordements uint16 de seq et
   uint32 d’uptime sont pris en compte. La première ouverture sans référence
   ne permet pas de prouver l’absence de reset.
4. Débrancher la Sonde : l’état de liaison doit cesser d’être en direct et les
   dernières valeurs doivent être signalées comme anciennes. Après 6 s sans
   trame valide, le témoin cesse aussi d’être en direct.

## Hypothèses et repli

À vérifier : le câble/adaptateur transporte les données, le Moto autorise USB
Host, son alimentation OTG suffit et le périphérique est reconnu. Même avec
DTR/RTS bas, le comportement matériel exact de la Sonde n’est pas mesuré.
Si des octets arrivent sans trame valide, examiner les compteurs de corruption
et le débit ; aucun changement firmware n’est autorisé dans cet essai.

Repli proposé, non implémenté : conserver Sonde → LoRa → Passerelle → Station,
puis afficher le client Web existant sur le téléphone via un réseau Wi-Fi local
sans Internet. Le téléphone devra atteindre l’adresse LAN de la Station
(`127.0.0.1` pointerait vers le téléphone), et la Station devra accepter ces
connexions. Vérifier l’écoute réseau, le pare-feu et le chargement des ressources
locales lors d’une mission séparée, sans modifier `station/` ou `feed.dart` ici.

## Vérifications finales sur PC

- 13 tests VM réussis : GOLDEN/CRC, champs, flags, réservés, resynchronisation,
  toutes les coupures USB, tampon borné et continuité avec débordements.
  Deux tests de l’écran couvrent aussi DTR/RTS false avant open, réception,
  fermeture/réouverture et refus de permission (canaux natifs simulés).
- APK release ARM 32 bits compilé et signature vérifiée avec `apksigner verify`.
- `ui-polish` : aperçu séparé à 375×812 et 1440×900, zéro erreur console,
  ressources exclusivement sur 127.0.0.1, réseau externe bloqué. Haut et bas
  de l’écran mobile lisibles. Pas de lecture USB réelle dans le navigateur.
  `docs/DESIGN_SYSTEM.md` est absent : aucune conformité complète revendiquée.
- Les symboles ●/○ ont été retirés du statut car ils déclenchaient des fontes
  de repli absentes ; la version finale utilise NotoSans local sans ces requêtes.
- SHA-256 de l’APK final :
  `5B03BF63479C2E2A283B3148F8FF4EBD5E466D9B644491F907824DE3E8209D43`.

Aucun commit, push ou changement firmware. Installation et mesure DTR/RTS
sur le Moto : **non effectuées**, faute de téléphone disponible.

Vérification finale : .\scripts\verify.ps1 -Scope app -BuildWeb réussie (analyse, 13 tests, build et audit hors ligne). Essai terminé en moins d’une heure. Serveur temporaire arrêté, pubspec.lock restauré, aucun commit ni push.
