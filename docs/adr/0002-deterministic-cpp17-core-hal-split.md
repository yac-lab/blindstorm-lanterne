# Socle C++17 déterministe avec isolation stricte Core / HAL

- **Statut** · Accepté

Afin de garantir une exécution déterministe sur alimentation portable `USB-OTG` pendant les 48 heures de développement et de démonstration du hackathon sans dépendre systématiquement du flashage matériel, le firmware sépare une logique métier pure C++17 (`src/core/`) d'une couche d'abstraction matérielle bornée (`src/hal/`), pilotée par des feature flags compilés dans `src/config.h`.

## Options étudiées

- **ESP-IDF pur** : offre un contrôle bas niveau fin mais alourdit fortement le temps d'intégration des drivers `SX1262` et capteurs dans un délai de 48 h.
- **Arduino monolithique couplé dans un unique `.ino`/`.cpp`** : rapide au démarrage mais impossible à tester sur hôte avec `g++`, vulnérable à la fragmentation mémoire (`String`) et bloquant lorsque des capteurs (`-i`) sont absents.

## Conséquences

- Le socle embarqué retient **PlatformIO + framework Arduino (`espressif32`, C++17)** avec `-Wall -Wextra -Werror` sur tout le code projet.
- `src/core/` n'inclut aucun en-tête matériel (`<Arduino.h>`, `Wire.h`, `driver/*`, `RadioLib.h`), compile avec `-fno-exceptions -fno-rtti` et s'exécute directement sur PC via `g++` (MSYS2 UCRT64) ; `-fno-rtti` reste actif sur le build firmware tandis que l'interdiction de `throw`/`try`/`catch` évite tout conflit avec les bibliothèques précompilées `espressif32`.
- Toute acquisition ou émission dans `src/hal/` impose un timeout explicite et retourne un statut typé (`HalStatus`), permettant aux extensions v2 désactivées par défaut (`BS_FEAT_TOF_VL53L1X = 0`, `BS_FEAT_OPAMP_LMC6482 = 0`) de rester isolées sans affecter la boucle d'acquisition.

## Mise à jour du 24 décembre 2026

Le [montage de la Sonde](../hw/assemblage.md) intègre désormais l’étage actif externe LMC6482AIN. Le signal reste acquis via `GPIO4 / ADC1`. La valeur `BS_FEAT_OPAMP_LMC6482 = 0` est un repère de configuration historique et ne commande pas cet ampli analogique.
