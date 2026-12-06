# Architecture hybride à deux nœuds Heltec V4 et double transport hors ligne

- **Status** : accepted

Pour répondre à la contrainte hors ligne tout en couvrant à la fois la longue portée à travers obstacles et le retour temps réel en main, nous utilisons une **Sonde** portable et une **Passerelle** USB dédiée depuis un même dépôt firmware (`BS_ROLE_PROBE` / `BS_ROLE_GATEWAY`), complétées par une **Station** PC Python et une application Flutter unifiée.

## Considered Options

- **Un seul ESP32-S3 relié par Wi-Fi ou LoRa seul** : insuffisant — le LoRa plafonne en débit brut, tandis que le Wi-Fi 2,4 GHz est fortement atténué par les parois en béton en secourisme.
- **Serveur HTTP/WebSocket embarqué sur la Sonde + SoftAP Wi-Fi** : écarté — complexifie le code temps réel, consomme sur l'USB-OTG et entre en conflit avec l'isolement radio nécessaire à l'ADC piézoélectrique.

## Consequences

- La **Sonde** (OLED éteint via `0xAE`, `GPIO36 = LOW`) est alimentée directement en `USB-OTG` par le smartphone terrain (`Motorola Moto G Pure`, APK `armeabi-v7a`), tout en émettant ses **Trames d'alerte** (`AlertFrameV2`, `24` octets `<= 32` octets, `CRC-16`) en `LoRa 915 MHz` (Région 2 / Haïti) vers la **Passerelle** USB-série.
- Le **Repérage RF passif** (`BLE` uniquement, `WIFI_OFF`) est isolé dans une fenêtre ponctuelle à la demande de `1,5 s` sous sas de protection radio (pause LoRa + `setPaOff()` + suspension `ADC1` piézo + purge `Serial1`).
- La **Station** Python absorbe l'interface Web locale (`flutter build web --no-web-resources-cdn`), le modèle temporel `RandomForest` (`3 s`), l'analyse temporelle des **Trames d'alerte** et la cascade vocale créole *Offline-First* (annonces Série espacées d'au moins `4 s`).
- Un prototype APK `USB-OTG` (branche `codex/apk-probe-usb`) lit les **Trames d'alerte** de la **Sonde** en Série `115200` bauds ; il est validé sur `Moto G Pure` mais pas encore intégré.
- Collecte terrain : l'environnement firmware `probe_rawradar` (branche `feat/probe-rawradar`, non intégrée) recopie sur l'USB de la **Sonde** les trames brutes `LD2420` (`~9,5 Hz`) pour corriger le biais de champ proche du corpus de banc ; LoRa et la détection continuent de tourner pendant la collecte.
- Feuille de route : **Flux télémétrique** `USB-OTG` à `10 Hz` vers le smartphone et synthèse tactique `Qwen2.5-0.5B` (`Ollama`).
