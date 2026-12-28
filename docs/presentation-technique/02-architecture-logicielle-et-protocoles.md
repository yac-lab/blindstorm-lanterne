# 02 — Architecture logicielle et protocoles

[Index](README.md)

## Découpage du logiciel

| Couche | Responsabilités | Points d’entrée |
| --- | --- | --- |
| Firmware C++17 | Deux rôles compilés à partir du même programme. La couche `hal/` pilote les périphériques. `core/` contient les codecs, le moteur de fusion et le classifieur sans dépendance Arduino ni allocation dynamique. La boucle principale orchestre l’acquisition, les commandes USB et la radio. | [platformio.ini](../../platformio.ini) · [src/main.cpp](../../src/main.cpp) · [src/hal/](../../src/hal/) · [src/core/](../../src/core/) |
| Station Python | En Série, lecture asynchrone de la Passerelle, décodage, diffusion WebSocket et analyse temporelle par Sonde. Le journal JSONL enregistre les trames, synthèses, messages et bilans RF. En rejeu, la Station relit les captures radar du banc, sans exécuter de modèle. | [station/main.py](../../station/main.py) · [station/analysis.py](../../station/analysis.py) · [station/captures.py](../../station/captures.py) |
| Console Flutter | Interface commune, trois sources de données et gestion des transitions dans `BlindStormFeed`. Le navigateur propose la Station et le mode Démo. L’APK Android propose l’USB-OTG et le mode Démo. | [app/lib/main.dart](../../app/lib/main.dart) · [app/lib/feed.dart](../../app/lib/feed.dart) · [app/lib/platform/probe_link.dart](../../app/lib/platform/probe_link.dart) |

Le radar LD2420 est initialisé en mode énergie, puis relancé si les trames d’énergie cessent pendant 2 s. En présence d’énergies, le profil `probe` utilise un arbre de décision à seuils entiers sur la distance et les portes radar. En l’absence d’énergies, la fusion peut exploiter l’état de présence décodé, sans jamais dépasser l’état suspect. Trois observations radar concordantes confirment une classe et cinq observations d’absence ramènent au repos. Lorsque la somme des variations absolues sur les trois axes dépasse 80 mg entre deux échantillons sans qu’un coup l’explique, le moteur invalide les décisions radar en cours et exige 500 ms de calme avant de repasser à l’état stable. L’IMU indisponible laisse un mode radar dégradé, sans piézo ; une IMU figée compte comme indisponible et le firmware la relance.

Pour l’Écoute structurelle, deux coups espacés de 3 s au plus, ou un coup corroborant un radar suspect en mode énergie, peuvent confirmer une alerte. Un coup est retenu 1,2 s après l’impact si la Sonde est toujours posée, même s’il est écrêté. Un rebond, soit moins de la moitié du coup précédent à moins de 500 ms, ne compte pas. Le gyroscope distingue la Sonde posée de la Sonde en main : au-delà de 1° de rotation, les chocs sont ignorés jusqu’à 1 s de calme. Le piézo est aussi ignoré quand son ampli n’est plus alimenté. Le repérage BLE enrichit la télémétrie. Les scores décrivent les décisions embarquées. [Initialisation radar](../../src/core/ld2420_bootstrap.cpp) · [moteur de fusion](../../src/core/probe_engine.cpp) · [seuils du moteur](../../src/core/probe_engine.h) · [Sonde en main](../../src/core/hand_detector.h) · [classifieur](../../src/core/tinyml_classifier.cpp).

Les cadences nominales d’acquisition sont de 100 Hz pour l’IMU et de 8 kHz pour le piézo. Le firmware résume le piézo par fenêtres de 256 échantillons, soit 32 ms à la cadence nominale. Le flux radar est lu en UART à 115 200 bauds. Ces cadences sont indépendantes du rythme de production des Trames d’alerte. [Configuration matérielle](../../src/config.h) · [échantillonnage piézo](../../src/hal/hal_piezo.cpp).

## Chemin nominal et trajet retour

```mermaid
sequenceDiagram
    participant A as Console Android
    participant S as Sonde
    participant P as Passerelle
    participant T as Station
    participant W as Console Web
    S-->>A: USB-OTG · AlertFrameV2
    S->>P: LoRa · AlertFrameV2
    P->>T: Série USB · mêmes 24 octets
    T-->>W: WebSocket · telemetry, puis alert à chaque nouvel épisode
    A->>S: USB-OTG · ligne MSG
    S->>P: LoRa · FE 4D
    P->>T: Série USB · FE 52
    T-->>W: WebSocket · operator_message
    W->>T: WebSocket · send_operator_message
    T->>P: Série USB · ligne MSG
    P->>S: LoRa · FE 4E
    S-->>A: USB-OTG · FE 4E
```

## Trame d’alerte v2 et multiplexage Série

La Trame d’alerte occupe exactement **24 octets**. Les entiers multioctets sont en little-endian. Sur LoRa, une trame occupe un paquet. Sur Série, les trames s’enchaînent sans séparateur. Le premier octet `02` est la version, suivi du type. Le CRC-16/CCITT-FALSE (polynôme `0x1021`, initialisation `0xFFFF`) couvre les octets 0 à 21. Le [contrat commun](../../contract/protocol.json) fait foi pour ces octets, pour les lignes USB et pour les messages JSON : les tests du firmware, de la Station et de l’application s’y comparent.

| Offset | Taille | Champ et interprétation |
| --- | ---: | --- |
| 0 | 1 | `version` vaut 2. |
| 1 | 1 | `type` vaut 1 pour une alerte, 2 pour un battement de vie. |
| 2 | 2 | `seq` est le compteur de trames sur 16 bits. |
| 4 | 4 | `uptime_ms` donne le temps depuis le démarrage, en millisecondes. |
| 8 | 2 | `dist_cm` donne la distance en centimètres. `0xFFFF` devient `null` côté Station et Flutter. |
| 10 | 2 | `piezo_shock` donne la crête piézo en unités ADC depuis la trame précédente. |
| 12 | 1 | `tinyml_class` prend les valeurs 0 à 4, exposées comme `absent`, `dynamic`, `static`, `structural_knock`, `unknown`. |
| 13 | 1 | `tinyml_state` prend les valeurs 0 à 2, exposées comme `idle`, `suspect`, `confirmed`. |
| 14 | 1 | `confidence_pct` va de 0 à 100. |
| 15 | 1 | `flags` indique IMU stable (`0x01`), appareils BLE (`0x02`), radar sans signal (`0x04`) et choc piézo (`0x08`). |
| 16 | 1 | `radar_state` code absence (0), mouvement (1), cible statique (2) ou présence simple (3). |
| 17 | 1 | `ble_count` compte les appareils issus de l’écoute BLE périodique. |
| 18 | 1 | `node_id` identifie la Sonde. Le firmware `probe` le fixe à 1. |
| 19–21 | 3 | Octets réservés, émis à zéro. |
| 22–23 | 2 | CRC-16/CCITT-FALSE. |

Le moteur vise un battement toutes les **2 s** au repos et une trame d’alerte toutes les **500 ms** en état suspect ou confirmé. La première confirmation d’une classe peut déclencher une émission immédiate. Les délais radio, les messages intercalés et la saturation de l’USB peuvent allonger les intervalles observés. La production pour l’USB continue en cas d’indisponibilité de LoRa. Le port est configuré à **115 200 bauds**, avec **8N1** côté Android. Les commandes montantes sont des lignes texte terminées par LF. Les profils `probe_diag` et `probe_rawradar` remplacent le miroir des Trames d’alerte par le diagnostic texte ou le flux radar brut.

| Préfixe | Taille sur le fil | Trajet et rôle |
| --- | ---: | --- |
| `02` | 24 octets | `AlertFrameV2`, sur LoRa et sur les deux sorties Série. |
| `FE 4D` | 8–55 octets | Message tactique Sonde → Passerelle, sur LoRa. |
| `FE 4E` | 8–55 octets | Message tactique Passerelle → Sonde sur LoRa, puis Sonde → Android sur USB-OTG. |
| `FE 4F` | 16 octets | Bilan RF de la Sonde vers la Passerelle sur LoRa et vers Android sur USB-OTG. |
| `FE 50` | 7 octets | Ancienne demande de balayage RF Passerelle → Sonde, sur LoRa. La Station et l’application ne l’envoient plus. |
| `FE 52` | 13–60 octets | Relais du message `FE 4D` de la Passerelle vers la Station, sur Série USB. |
| `FE 53` | 21 octets | Relais du bilan `FE 4F` de la Passerelle vers la Station, sur Série USB. |

Les enveloppes `FE 52` et `FE 53` ajoutent cinq octets à la trame radio complète, dont deux octets de préfixe, un RSSI LoRa en `int16` little-endian et un SNR signé en quarts de dB. La Station et l’APK tamponnent les morceaux de flux, reconnaissent le préfixe et la taille, valident la trame interne et se resynchronisent après des octets invalides. [Codec C++](../../src/core/alert_frame.cpp) · [codec Python](../../station/alert_frame.py) · [flux Série de la Passerelle](../../station/tactical_msg.py) · [codec Dart](../../app/lib/alert_frame.dart) · [orchestration Flutter](../../app/lib/feed.dart) · [cadences et profils](../../src/config.h).

## LoRa et messagerie tactique

Les deux rôles utilisent **915 MHz**, **SF10**, une bande de **125 kHz**, un codage **4/5**, le mot de synchronisation **`0x12`**, huit symboles de préambule et une puissance configurée à **14 dBm**. Le CRC du SX1262 s’ajoute au CRC des trames applicatives. La radio travaille en semi-duplex et reçoit au repos. La Sonde réserve 250 ms d’écoute après une émission. La Passerelle tente de placer l’envoi initial juste après une trame de la Sonde, avec un délai d’attente borné.

L’hôte écrit `MSG:<texte>` suivi de LF. Pour `FE 4D` et `FE 4E`, les deux octets fixes sont suivis de `node_id`, `msg_seq` et `text_len` (un octet chacun), puis du texte et de deux octets de CRC. Le texte utile va de **1 à 48 octets UTF-8**, avec nettoyage des caractères de contrôle et troncature en respectant les caractères multioctets. Dans le sens retour, `node_id = 0` s’adresse à toutes les Sondes. Chaque file tactique peut retenir deux messages. L’envoi est tenté deux fois avec le même numéro de séquence, après un délai de répétition nominal de 400 ms côté Sonde ou 700 ms côté Passerelle. L’expiration de file est de 15 s. La réception déduplique sur 5 s.

Une écriture Série réussie confirme le passage à l’interface USB. La réception radio reste sans accusé. Au repos, la Trame d’alerte part avant le message. En alerte continue, la Sonde les alterne : un message part juste après une Trame, puis une Trame repasse avant le message suivant. Une nouvelle alerte ou une frappe passe devant le message, pendant trois Trames de suite au plus. Sur le téléphone, une consigne du QG s’affiche en bandeau, avec une vibration. Le CRC vérifie l’intégrité des données, et le protocole ne prévoit ni authentification ni chiffrement de la charge utile. [Pilote LoRa](../../src/hal/hal_lora.cpp) · [contrat et files tactiques](../../src/core/tactical_msg.h) · [codec tactique](../../src/core/tactical_msg.cpp) · [validation Flutter](../../app/lib/operator_message.dart).

## Masquage logiciel des capteurs

La Vue Sonde dans l’APK envoie une ligne `MUTE:PIEZO=1`, `MUTE:RADAR=1` ou `MUTE:IMU=1` suivie de LF. La valeur `0` réactive la contribution du capteur. Les capteurs restent alimentés et lus. Le firmware change les données soumises à la fusion.

- **Piézo.** Les nouvelles fenêtres sont présentées avec une crête nulle. Leur niveau moyen réel reste suivi, pour surveiller l’alimentation de l’ampli.
- **Radar.** Chaque observation décodée devient une observation d’absence avec distance inconnue. Le rythme des observations est conservé. Le drapeau `0x04` indique une absence de signal exploitable, même lorsque le masquage est actif.
- **IMU.** Une lecture reçue est remplacée par le dernier relevé retenu, accélération et rotation, ou par le premier si aucune référence n’existe. Le moteur voit alors une Sonde immobile, posée au bout d’une seconde. L’absence de lectures conserve le mode indisponible.

Les trois contributions sont actives au démarrage. La console met à jour l’état de ses interrupteurs après écriture USB et tente de réactiver les trois capteurs après réouverture si un masquage a pu subsister. Le firmware n’envoie pas d’accusé. [Branchement dans la fusion](../../src/main.cpp) · [commande Dart](../../app/lib/sensor_mute.dart) · [suivi côté console](../../app/lib/feed.dart).

## Repérage RF passif

En fonctionnement courant, la Sonde peut lancer une écoute BLE de 1,5 s, espacée d’environ 10 s, quand la radio et les files le permettent. Le moteur reçoit le maximum des deux derniers comptages. Le Wi-Fi dédié intervient sur demande : le téléphone envoie `SCAN_RF:FAST` ou `SCAN_RF:FULL` suivi de LF. Le QG reçoit le bilan sans pouvoir lancer le balayage.

La Sonde suspend la LoRa après une attente bornée de fin d’émission. Le BLE passif dédié (3,5 s en rapide, 4 s en complet) précède l’écoute Wi-Fi 2,4 GHz, sur les canaux 1, 6 et 11 en rapide et 1 à 11 en complet. Le firmware analyse les annonces BLE et les en-têtes 802.11 pertinents en réception, sans association Wi-Fi. Les comptages retiennent les signaux à partir de −85 dBm, avec un sous-total BLE et clients Wi-Fi à partir de −68 dBm. Le balayage dédié déduplique à l’aide de hachages en RAM, effacés en fin de collecte. Le bilan agrège les comptages BLE, clients Wi-Fi et points d’accès, les RSSI maximaux, la durée et l’état des phases. Il ne transporte ni adresses ni SSID.

Après le préfixe `FE 4F`, le bilan contient l’identifiant de la Sonde, la séquence du balayage, les indicateurs de phase et d’origine, la durée, les comptages et RSSI, le nombre de points d’accès et de canaux écoutés, puis le CRC. Un RSSI d’observation à −127 devient `null` dans le bilan JSON. [Définition binaire](../../src/core/rf_scan_frame.h) · [projection JSON](../../station/rf_scan.py).

Pendant le balayage (12 à 20 s), la Sonde n’écoute pas la LoRa. Une consigne du QG envoyée à ce moment est perdue, sans que le QG en soit averti. Le téléphone bloque ses propres envois jusqu’au bilan. La Sonde continue à sonder l’IMU et à produire les Trames d’alerte sur USB. Le flux radar est vidé sans interprétation et les fenêtres piézo ne sont pas alimentées au moteur. Le radar peut passer à l’état sans signal après 3 s. À la fin, la Sonde reprend la boucle normale, écrit le bilan `FE 4F` sur USB et le programme pour deux émissions LoRa. La Passerelle le transmet en `FE 53`. Au-delà de 30 s, le firmware interrompt le balayage et rapporte un bilan partiel. Il impose un délai de 10 s entre la fin d’un balayage et l’acceptation d’une nouvelle demande. [Séquenceur](../../src/main.cpp) · [plans et agrégation RF](../../src/core/rf_scan_core.cpp) · [BLE](../../src/hal/hal_ble.cpp) · [Wi-Fi](../../src/hal/hal_wifi_scan.cpp) · [trames RF](../../src/core/rf_scan_frame.h) · [décodeur Python](../../station/rf_scan.py).

## WebSocket local et messages JSON

La Station écoute par défaut sur `ws://127.0.0.1:8765`. Elle refuse les pages qui ne sont pas servies par ce PC (`localhost`, `127.0.0.1` ou `[::1]`) ; un outil local sans en-tête `Origin` reste accepté. Elle publie des messages texte JSON de la forme `{"version":1,"type":"…","mode":"serial","timestamp_ms":0,"data":{}}`. Le mode vaut `serial` ou `replay`. L’horodatage d’enveloppe est en millisecondes depuis l’époque Unix. Il est distinct de `uptime_ms`, fourni par la Sonde.

| Station → console | Contenu |
| --- | --- |
| `status` | Scénario courant ou `null`. En mode Série, expose aussi `serial_connected`, et `journal_error` si le journal de session s’est arrêté. |
| `telemetry` | Classification, état, score et distance. Le mode Série expose notamment `seq`, `node_id`, `flags`, `piezo_shock` et `ble_count`. Le rejeu fournit les portes radar et l’horodatage de capture. Les champs indisponibles sont à `null`. |
| `alert`, `voice` | Lecture avec `alert_id`, puis annonce liée à cet identifiant. En Série, une seule alerte et une seule annonce par épisode (frappe ou présence), clos après 6 s sans Trame d’alerte confirmée. Les annonces sont espacées d’au moins 4 s, sauf pour une frappe. L’annonce fournit le texte, la langue `ht`, la source, le type MIME et l’audio en base64 lorsqu’il est disponible. |
| `assessment` | Analyse par Sonde en Série, dont pertes ou doublons estimés, tendance de distance et rythme des frappes. Aucune pendant une coupure de la Passerelle. |
| `operator_message` | Direction, identifiant de la Sonde ou cible de diffusion, texte, séquence et métriques radio lorsqu’elles existent. |
| `rf_scan_result` | Bilan agrégé d’un balayage, avec l’origine, la durée, les canaux, les comptages et les métriques radio. Une seconde copie reçue dans les 20 s est ignorée. |
| `error` | Code d’erreur, et motif lorsqu’il est disponible. Inclut notamment la perte Série (`serial_lost`, une fois par coupure) et les refus de commande. |

La console envoie deux commandes, sous forme d’objets à plat : `{"type":"set_scenario","scenario":"auto"}` pour le rejeu Station et `{"type":"send_operator_message","text":"…"}` pour le mode Série. À la connexion, la Station envoie le statut, puis jusqu’à 30 alertes, 20 messages et 10 bilans RF, la dernière annonce, la télémétrie si elle date de 6 s au plus et, si la Passerelle est connectée, les synthèses disponibles. La Station refuse un `send_operator_message` reçu moins de 3 s après le précédent. Flutter tente une reconnexion à 3 s d’intervalle après perte de la Station. [Station](../../station/main.py) · [analyse](../../station/analysis.py) · [consommateur Flutter](../../app/lib/feed.dart).

## Mode Démo autonome et voix créole

Le rejeu autonome lit `app/assets/radar_replay.json` et suit les intervalles de la capture. Il propose les scénarios absence, présence immobile, présence en mouvement et un cycle automatique. Il fonctionne sans matériel ni processus Python. Il démarre uniquement sur un geste (**Lancer la démonstration**), jamais à l’ouverture ni après une perte du WebSocket. Sur une page hébergée hors de l’adresse locale, la console s’ouvre sur « Aucune source », sans tentative automatique de joindre la Station. Le mode `replay` de la Station est un autre chemin d’exécution. Il rejoue les CSV du banc radar avec une confiance enregistrée, moyennée sur 3 s, et confirme une présence au bout de 3 s.

Quatre clips créoles sont embarqués dans l’application pour `dynamic`, `static`, `structural_knock` et `unknown`. Dans le navigateur, un geste déverrouille le lecteur audio. Android lit les clips via `MediaPlayer`. Pour une annonce envoyée par WebSocket, la Station lit ses MP3 locaux. Si un clip manque, elle envoie le texte seul. [Capture embarquée](../../app/assets/radar_replay.json) · [ressources Flutter](../../app/pubspec.yaml) · [lecteur Web](../../app/lib/platform/voice_player_web.dart) · [lecteur Android](../../app/lib/platform/voice_player_native.dart) · [service vocal de la Station](../../station/voice_service.py).
