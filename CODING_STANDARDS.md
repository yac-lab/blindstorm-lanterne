# Standards de code — BlindStorm

Ce document fixe les règles non négociables pour tout code embarqué (`C++17`) et poste **Station** (`Python`) dans le dépôt BlindStorm.

---

## 1. Organisation du dépôt

- `src/core/` : logique métier pure en `C++17` (protocoles binaires, ring-buffers, classifieur `TinyML`, machines d'états **Sonde** / **Passerelle**). **Aucun** en-tête matériel autorisé.
- `src/hal/` : pilotes matériels (`I2C`, `UART`, `ADC`, `SX1262`, `OLED 0xAE`, `BLE`) enveloppant Arduino / ESP-IDF avec timeouts explicites.
- `src/main.cpp` : boucle d'orchestration non bloquante reliant `src/hal/` à `src/core/` selon `src/config.h`.
- `test/native/` : tests unitaires hôtes de `src/core/` exécutables sur PC via `g++`.
- `station/` : moteur **Station** PC en `Python` (ingestion série USB `Passerelle` / `Sonde`, analyse temporelle, journal JSONL, Rejeu des captures du banc, WebSocket local et annonces créoles disponibles hors ligne). `pyserial` et `websockets` lui suffisent ; `scikit-learn` et `numpy` (`station/requirements-ml.txt`) sont réservés aux outils de `station/tools/`.
- `app/` : application unifiée Flutter (`Vue Sonde` en APK Android `armeabi-v7a` `USB-OTG` pour `Moto G Pure` + `Vue Station` en Web statique `--no-web-resources-cdn` + mode rejeu jury).
- `contract/` : contrat commun du firmware, de la Station et de l'application (`protocol.json`, `alert_episodes.json`). Les tests de chaque couche s'y comparent ; aucun programme ne le lit à l'exécution.

---

## 2. Les 6 invariants du firmware C++17

1. **Zéro allocation dynamique après `setup()`**
   - Interdiction absolue de `malloc`, `calloc`, `realloc`, `free`, `new`, `delete`, Arduino `String`, `std::string`, `std::vector`, `std::map` ou `std::function` dans toute boucle d'acquisition, tâche ou callback.
   - Tous les buffers (`uint8_t`, trames, fenêtres d'échantillons `256` points) sont alloués statiquement (`std::array` ou tableaux fixes).
   - *Exception contrôlée (`src/hal/`)* : la pile `BLE` ESP32 utilisée pour le **Repérage RF passif** à la demande (`1,5 s`) est initialisée puis immédiatement libérée (`BLEDevice::deinit(false)`) exclusivement hors boucle d'acquisition temps réel, sous sas de protection radio.
   - *Exception contrôlée (`src/hal/hal_wifi_scan.cpp`)* : le pilote Wi-Fi ESP-IDF alloue en interne entre `esp_wifi_init` et `esp_wifi_deinit`, uniquement pendant le balayage RF à la demande (LoRa en veille, radar et piézo en pause). Notre code n'alloue rien : tables de hachage statiques dans `src/core/rf_scan_core.*`, callback *promiscuous* sans allocation sous `portMUX`.

2. **Flags de compilation & portée `-fno-exceptions -fno-rtti`**
   - Tout le code du projet compile sans aucun avertissement sous `-Wall -Wextra -Werror` en `C++17`.
   - `src/core/` et `test/native/` compilent avec `-fno-exceptions -fno-rtti -pedantic`.
   - Sur le build `espressif32`, `-fno-rtti` est activé globalement et l'usage de `throw` / `try` / `catch` est interdit dans `src/` (tout en préservant la compatibilité de linkage avec les archives précompilées Arduino/Wi-Fi).

3. **Étanchéité stricte `src/core/` vs `src/hal/`**
   - `src/core/` ne doit jamais inclure `<Arduino.h>`, `Wire.h`, `SPI.h`, `WiFi.h`, `driver/*`, `freertos/*` ni `RadioLib.h`.
   - Le temps est injecté explicitement dans `src/core/` par paramètres (`uint32_t now_ms` ou `uint64_t now_us`) ; `src/core/` n'appelle jamais `millis()` ou `micros()`.

4. **Discipline `ISR` & concurrence**
   - Les routines d'interruption portent `IRAM_ATTR` et s'exécutent en `< 10 µs` (aucun appel `I2C`, `UART`, `Serial`, `WiFi`, ni calcul flottant).
   - Toute donnée partagée entre `ISR` et tâche principale est déclarée `volatile` (ou protégée par section critique `portENTER_CRITICAL_ISR` / atomique) et échangée via des ring-buffers `SPSC` statiques de taille puissance de 2.

5. **Timeouts explicites & dégradation gracieuse dans `src/hal/`**
   - Interdiction de toute boucle d'attente non bornée (`while (!Wire.available())`, `while (!Serial1.available())`).
   - Chaque opération `src/hal/` reçoit un timeout explicite (`kI2cTimeoutMs`, `kUartTimeoutMs`, `kLoraTxTimeoutMs`) et retourne un statut typé `HalStatus` (`OK`, `TIMEOUT`, `BUS_ERR`, `DISABLED`).
   - Si un capteur échoue ou répond hors délai, il passe en état dégradé avec backoff sans bloquer les autres capteurs ni l'émission LoRa/UDP.

6. **Protocole binaire borné & zéro `delay()`**
   - Toute structure de **Trame d'alerte** LoRa doit inclure une version, un type, un `CRC` (`CRC-8`/`CRC-16`) et être vérifiée à la compilation par `static_assert(sizeof(Frame) <= bs::hw::kLoraMaxPayloadBytes)`.
   - Zéro `delay()` dans la boucle temps réel : utiliser des échéances non bloquantes basées sur `now_ms` / `now_us`.

---

## 3. Règles pour la Station PC (`station/`) & l'application unifiée (`app/`)

- **Offline-First** : l'application Web locale (`flutter build web --no-web-resources-cdn`) et tous ses assets sont servis localement sans requête CDN externe ; la Station n'appelle aucun service distant.
- **Contrat unique** : `contract/protocol.json` fait foi pour les octets (`AlertFrameV2`, `24` octets, `CRC-16`), les lignes USB et les messages JSON. Le modifier d'abord, puis le firmware, la Station et l'application.
- **Découplage I/O vs IA** : la lecture série USB (**Passerelle** `LORA_RX` ou **Sonde** `TELEM`) ne doit jamais être bloquée par l’analyse, le calcul d’une prédiction, la synthèse vocale ou le rendu de l’interface.

---

## 4. Commandes officielles de build & vérification

```powershell
# Vérification syntaxique et compilation des tests hôtes (src/core/ + test/native/, rôles Sonde & Passerelle)
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti -DBS_NODE_ROLE=1 -Isrc src/core/*.cpp test/native/*.cpp -o build/native_tests_probe.exe
./build/native_tests_probe.exe
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti -DBS_NODE_ROLE=2 -Isrc src/core/*.cpp test/native/*.cpp -o build/native_tests_gateway.exe
./build/native_tests_gateway.exe

# Vérification via PlatformIO (si pio est dans le PATH)
pio test -e native
pio run -e probe
pio run -e gateway
```
