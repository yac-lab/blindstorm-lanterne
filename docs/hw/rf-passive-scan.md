# Repérage RF passif (BLE) — état actuel et Phase 2 Wi-Fi

## Aujourd'hui : BLE passif uniquement (`src/hal/hal_ble.*`, pile NimBLE)

- La Sonde lance un scan BLE **passif** non bloquant, borné à `1,5 s`. Le premier scan est éligible après `5 s` et l’échéance suivante est fixée `10 s` après la fin du scan. Le scan démarre uniquement quand la LoRa est libre (pas de TX en cours ni de Trame d'alerte en attente). Un scan déjà lancé va jusqu'à son terme.
- Seuls les appareils **proches** sont comptés (`RSSI >= -85 dBm`, soit environ 5 à 15 m en champ libre pour un téléphone). Le compte est dédupliqué par adresse dans un tableau statique et plafonné à `32`.
- `ble_count` (1 octet de l'`AlertFrameV2`) publie le **maximum des deux derniers scans**. Un appareil qui émet par intermittence et manque une fenêtre de 1,5 s ne fait donc pas retomber le compte à 0 (constaté sur la Sonde le 06/12 : 1 → 0 → 1 sans lissage). En contrepartie, un appareil parti reste compté jusqu’à la fin des deux fenêtres suivantes, selon leur démarrage. La valeur n'est pas remise à 0 pendant les rafales LoRa.
- Un `ble_count = 0` ne prouve pas l'absence de téléphone : un téléphone dont le Bluetooth est activé n'émet pas forcément d'annonces BLE.
- Vie privée : aucune adresse MAC ni aucun nom ne sort du module. Les adresses sont effacées de la RAM après chaque scan, en même temps que les résultats de la pile (`clearResults()`, appelé au minimum `100 ms` après l’arrêt, une fois la pile au repos).
- Pourquoi le BLE seul : un seul octet dans la trame, aucune émission, et des fenêtres d’écoute bornées. L’autonomie sur USB-OTG reste à mesurer.

## Phase 2 (non implémentée) : Wi-Fi passif par *time-slicing*

Le bouton lancerait un créneau de repérage Wi-Fi de 12 s. Le filtre viserait les *Probe Requests* émises par les appareils à la recherche de réseaux. Les balises des routeurs fixes seraient hors du filtre.

1. Il ne s'active qu'au repos : aucune Trame d'alerte en attente, aucun TX LoRa, et au moins `N s` depuis la dernière alerte.
2. Il alterne avec le BLE, sans jamais les faire tourner en même temps : la radio 2,4 GHz et l'antenne de l'ESP32-S3 sont partagées.
3. Il utilise le mode *promiscuous* en réception seule (`WIFI_MODE_NULL`), filtre les trames de gestion de sous-type `0x04`, applique un seuil RSSI et un saut de canaux 1/6/11 d'environ `300 ms` chacun.
4. Les adresses MAC des *probe requests* sont souvent aléatoires. Elles sont dédupliquées par hachage tronqué en RAM, effacées après chaque créneau, et ne sont jamais transmises.
5. Le contrat ne change pas : le compte Wi-Fi s'additionne au compte BLE dans `ble_count` (saturé à 255), ou utilise un bit libre de `flags` (bits 4 à 7). Les 24 octets ne bougent pas, mais un nouveau bit impose de mettre à jour ensemble `kAlertFlagMask`, `station/` et `feed.dart` (skill `contract-sync`).
6. Prérequis : mesurer le courant de crête au banc (Wi-Fi RX et LoRa à 14 dBm) sur la sortie OTG avant toute activation. C'est le risque de redémarrage identifié en décembre 2026.
