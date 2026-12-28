# Repérage RF passif — BLE périodique et balayage BLE + Wi-Fi à la demande

Nous, Équipe Lanterne, comptons les appareils 2,4 GHz proches de la Sonde **sans jamais émettre**. Nous n'utilisons que l'écoute passive, et le résultat est un **indicateur probabiliste**, jamais une preuve de présence humaine. Un téléphone peut changer d'adresse (il est alors compté plusieurs fois) ou rester muet (il n'est pas compté du tout).

## 1. Scan BLE périodique (`src/hal/hal_ble.*`, pile NimBLE)

- **Rythme :** la Sonde lance un scan BLE **passif** non bloquant, borné à `1,5 s`. Le premier scan est éligible après `5 s`. L'échéance suivante tombe `10 s` après la fin du scan. Le scan ne démarre que si la LoRa est libre : pas de TX en cours, aucune Trame d'alerte, aucun message ni bilan RF en attente.
- **Ce qui est compté :** seuls les appareils au-dessus de `−85 dBm` (environ 5 à 15 m en champ libre). Ils sont dédupliqués par **hachage FNV-1a 32 bits** de l'adresse (`BleScanTally`, 128 entrées statiques), et le compte publié est plafonné à `32`.
- **Valeur publiée :** `ble_count` (1 octet de l'`AlertFrameV2`) vaut le **maximum des deux derniers scans**. Un appareil intermittent ne fait donc pas retomber le compte à 0 (constaté le 06/12 : 1 → 0 → 1 sans lissage).
- **Limite :** un `ble_count = 0` ne prouve pas l'absence de téléphone.

## 2. Balayage RF à la demande (BLE puis Wi-Fi) — implémenté

### Déclenchement

Le balayage se lance seulement depuis le téléphone branché à la Sonde (Vue Sonde, USB-OTG). L'application écrit `SCAN_RF:FAST\n` (rapide) ou `SCAN_RF:FULL\n` (complet) sur le port de la Sonde ; `SCAN_RF\n` seul vaut le mode rapide. Le QG reçoit le bilan, sans pouvoir lancer le balayage.

La Sonde **ignore toute demande** pendant un balayage, puis pendant `10 s` d'anti-rafale.

### Séquence (`RfScanSession`, `src/core/rf_scan_core.*`)

1. **Attente radio (≤ 1 s).**
   - La LoRa termine sa TX en cours, puis passe en veille (`LoraLink::suspend()` : STDBY, PA coupé).
   - Le radar LD2420, le piézo et le scan BLE périodique sont mis en pause.
   - Le moteur continue de produire ses heartbeats, recopiés **sur l'USB seulement**. Le radar n'est pas interprété : « radar sans signal » peut apparaître au bout de 3 s.
2. **BLE dédié.** Fenêtre de `3,5 s` (rapide) ou `4 s` (complet), seuil « proche » `−68 dBm`, puis 150 ms de drainage et effacement de la pile.
3. **Wi-Fi *promiscuous*, réception seule** (`src/hal/hal_wifi_scan.*`).
   - Initialisation tolérante (`esp_netif` / boucle d'événements déjà présents), stockage RAM, mode STA sans association, `WIFI_PS_NONE`, filtre `MGMT | DATA`.
   - Plans de canaux :
     - rapide : canaux 1/6/11, `2,6 s` chacun ;
     - complet : canaux 1/6/11 à `2,2 s`, puis 2, 3, 4, 5, 7, 8, 9, 10 à `1,1 s`.
   - Arrêt dans cet ordre : `promiscuous(false)` → `esp_wifi_stop` → `esp_wifi_deinit`.
4. **Fin.**
   - Le Wi-Fi est coupé, puis tout est réactivé : LoRa en écoute, radar, piézo, BLE périodique.
   - Le bilan `FE 4F` est écrit sur l'USB (relance toutes les 2 s si le port est saturé) et émis **2 fois en LoRa** (400 ms d'écart).
   - Un garde-fou interrompt tout balayage au-delà de 30 s (bilan marqué « partiel »).
   - Si l'initialisation Wi-Fi échoue, le bilan part quand même avec `wifi_ok = 0` et les compteurs BLE.

**Durées mesurées par construction :** ~12 s (rapide) et ~20 s (complet), init du pilote Wi-Fi comprise.

**Effet sur le QG :** la Sonde n'émet ni n'écoute la LoRa pendant ces 12 à 20 s. Le QG voit donc `SILENCE`, puis reçoit le bilan. Le téléphone bloque ses envois jusqu'au bilan, mais rien n'avertit le QG : une consigne envoyée à ce moment est perdue (voir la section 4).

**OLED :** l'écran s'allume uniquement pendant le balayage (`SCAN RF · BLE`, `SCAN RF · WIFI 6/11`, `SCAN RF · ENVOI`) puis s'éteint (`0xAE`). Vext reste alimenté (`GPIO36 = LOW`).

### Filtrage Wi-Fi (`RfScanCore::ingest`)

Toute trame sous `−85 dBm` ou plus courte que 24 octets est ignorée. Seules les trames 802.11 version 0 sont lues.

| Trame | Lecture |
| :--- | :--- |
| *Probe Request* (gestion `0x04`) | `addr2` = client |
| *Beacon* (`0x08`) / *Probe Response* (`0x05`) | `addr2` (+ `addr3` si différent) = point d'accès |
| Données `ToDS = 1`, `FromDS = 0` | `addr2` = client, `addr1` = point d'accès |
| Autres (`FromDS`, WDS, IBSS, contrôle, adresses de groupe) | Ignorées |

Les tables sont statiques (64 points d'accès, 96 clients). Chaque entrée garde le **meilleur RSSI** observé. Une adresse vue comme point d'accès n'est **jamais** comptée comme client, quel que soit l'ordre d'arrivée. Un hotspot de téléphone apparaît donc dans « Points d'accès / Hotspots », pas dans les clients. Une table pleine compte des rejets sans allouer de mémoire.

### Vie privée (invariant)

- Aucune adresse MAC ni aucun SSID n'est stocké en clair, journalisé ou transmis. Seuls des hachages FNV-1a 32 bits vivent en RAM.
- Les tables sont effacées par `memset` dès la fin du balayage, Wi-Fi comme BLE.
- Le *callback promiscuous* n'alloue rien. Il prend un verrou `portMUX` et rejette les trames faibles avant même de le prendre.

## 3. Contrats binaires (ajoutés, sans toucher `AlertFrameV2`, `FE 4D` ni `FE 4E`)

CRC-16/CCITT-FALSE (identique à l'`AlertFrameV2`), entiers en little-endian. Sources : `src/core/rf_scan_frame.h`, `station/rf_scan.py`, `app/lib/rf_scan.dart`.

**`FE 4F` — bilan Sonde → téléphone (USB) et QG (LoRa), 16 octets**

| Octets | Champ |
| :--- | :--- |
| 0–1 | `FE 4F` |
| 2 | `node_id` |
| 3 | `scan_seq` (initialisé au hasard au démarrage) |
| 4 | `flags` : bit0 complet, bit1 BLE OK, bit2 Wi-Fi OK, bit3 déclenché par le QG (ancienne commande), bit4 partiel (bits 5–7 réservés à 0) |
| 5 | `duration_s` |
| 6–8 | `ble_count`, `ble_close_count`, `ble_max_rssi` (int8, `−127` = aucun) |
| 9–11 | `wifi_clients`, `wifi_close_clients`, `wifi_max_rssi` (int8, `−127` = aucun) |
| 12 | `wifi_aps` |
| 13 | `channels_scanned` (≤ 14) |
| 14–15 | CRC-16 |

**`FE 50` — ancienne commande QG → Sonde (LoRa), 7 octets**

`FE 50`, `target_node_id` (0 = toutes), `cmd_seq` (initialisé au hasard), `mode` (0 rapide, 1 complet), CRC-16. La Station et l'application ne l'envoient plus depuis le 27 décembre 2026. Les firmwares actuels la comprennent encore ; son retrait est prévu au prochain flash.

**`FE 53` — relais Passerelle → Station (USB), 21 octets**

`FE 53`, RSSI LoRa (int16), SNR en quarts de dB (int8), puis les 16 octets `FE 4F`. La Passerelle reconnaît `FE 4F` **avant** de tenter un décodage `AlertFrameV2`. Elle ignore `FE 50` en réception.

Un décodeur rejette `proches > total`, `canaux > 14` et tout bit réservé. Les octets de référence figurent dans `contract/protocol.json`, auquel se comparent les tests des trois couches.

**Station.**
- Déduplication `(node_id, scan_seq)` sur 20 s : la seconde copie LoRa peut attendre jusqu'à 15 s derrière des alertes et des messages.
- Diffusion WebSocket `rf_scan_result` (RSSI `−127` → `null`, origine `probe`/`qg`, mode `fast`/`full`).
- Les 10 derniers bilans sont rejoués à la connexion et journalisés en JSONL.

## 4. Énergie et limites (à mesurer)

- **Mémoire :** le pilote Wi-Fi ESP-IDF ajoute ~20 ko de RAM statique et ~430 ko de Flash à la Sonde (`probe`). La Passerelle ne prend que ~0,2 ko de RAM et ~1 ko de Flash. L'allocation interne du pilote, entre `esp_wifi_init` et `deinit`, est la seule exception à l'interdiction d'allouer, et elle est **hors** `src/core/`.
- **Courant de crête :** il reste à **mesurer au banc** sur la sortie USB-OTG du Moto G Pure (Wi-Fi RX, puis LoRa à 14 dBm juste après). La LoRa est en veille pendant toute la phase Wi-Fi, donc les deux ne tirent jamais en même temps.
- **Consigne du QG perdue :** pendant le balayage, la Sonde n'écoute pas la LoRa. Sur PC, avec les programmes réels des deux cartes, aucune des 40 consignes envoyées pendant un balayage n'est arrivée ; toutes passaient dès sa fin. Attendre le bilan avant d'envoyer.
- **Adresses aléatoires :** les *Probe Requests* utilisent souvent des adresses aléatoires. Un même téléphone peut donc être compté plusieurs fois dans un balayage.
- **Appareils absents :** un téléphone en veille profonde ou associé hors des canaux balayés peut n'apparaître ni en BLE ni en Wi-Fi.
