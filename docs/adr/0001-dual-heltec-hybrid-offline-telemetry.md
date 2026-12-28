# Architecture hybride à deux nœuds Heltec V4 et double transport hors ligne

- **Statut** · Accepté

Nous utilisons une **Sonde** portable et une **Passerelle** USB dédiée depuis un même dépôt firmware (`BS_ROLE_PROBE` / `BS_ROLE_GATEWAY`). L’application Flutter unifiée restitue les Trames d’alerte sur Android en USB-OTG et sur le Web local de la **Station** PC via LoRa.

## Options étudiées

- **Un seul ESP32-S3 et un seul transport radio**. Le débit brut LoRa contraint la restitution locale et le Wi-Fi 2,4 GHz peut être atténué par les parois en béton.
- **Serveur HTTP/WebSocket et SoftAP sur la Sonde**. Cette option complexifie l’acquisition temps réel et augmente la consommation sur USB-OTG.

## Conséquences

- La **Sonde** (OLED éteint via `0xAE`, `GPIO36 = LOW`) peut être alimentée en USB-OTG. Elle publie ses Trames d’alerte `AlertFrameV2` de 24 octets avec CRC-16 en Série USB à 115200 bauds vers l’APK `armeabi-v7a` et en LoRa 915 MHz vers la **Passerelle** USB. Le chemin Android est validé sur le Moto G Pure depuis le 27 décembre 2026. [Essai APK](../../app/android/ESSAI_APK.md)
- Le **Repérage RF passif** écoute le BLE en arrière-plan pendant au plus 1,5 s. L’échéance suivante est fixée 10 s après la fin du scan. Un nouveau scan démarre si `!g_lora.txBusy() && !g_has_pending`. Le radar, l’IMU, l’ADC piézo et la gestion LoRa continuent pendant la fenêtre. Le compteur retient les adresses uniques à RSSI ≥ −85 dBm et publie le maximum des deux derniers scans. `clearResults()` s’exécute après au moins 100 ms, une fois la pile au repos. [Spécification RF](../hw/rf-passive-scan.md)
- La **Station** Python relaie le direct par WebSocket local et alimente l’analyse temporelle et le journal JSONL. En Rejeu, elle relit les captures du banc. Les annonces créoles locales sont disponibles hors ligne. En Série, les annonces automatiques sont espacées d’au moins 4 s, sauf pour une frappe, annoncée aussitôt. Le Web est compilé avec `--no-web-resources-cdn`.
- Pour la collecte, l’environnement `probe_rawradar` transmet les trames radar brutes sur l’USB de la **Sonde** à environ 9,5 Hz pendant que la détection et LoRa continuent. [Rapport v2](../ML_V2_CANDIDATE_REPORT.md)

## Mise à jour du 24 décembre 2026

Un [balayage passif à la demande](../hw/rf-passive-scan.md) écoute le BLE puis le Wi-Fi. Pendant cette séquence, la Sonde suspend temporairement le radar, le piézo et le BLE périodique, ainsi que les transmissions LoRa avant l’envoi du bilan. La liaison de télémétrie reste organisée autour du double transport LoRa et USB-OTG.

## Mise à jour du 27 décembre 2026

Le balayage à la demande se lance seulement depuis le téléphone branché à la Sonde. Le QG en reçoit le bilan. Une consigne du QG envoyée pendant le balayage est perdue, car la Sonde n’écoute alors pas la LoRa.
