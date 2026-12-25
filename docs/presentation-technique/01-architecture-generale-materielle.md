# 01 — Architecture matérielle de la Sonde et de la Passerelle

[Index](README.md)

Le guide d’assemblage décrit le montage physique de la Sonde avec l’étage actif LMC6482AIN. L’ESP32 QG correspond au rôle Passerelle du firmware. Son montage physique propre est absent du document d’assemblage. Les blocs de la Passerelle ci-dessous sont établis à partir de l’environnement `gateway` et de sa boucle d’exécution. [Guide d’assemblage](../hw/assemblage.md) · [platformio.ini](../../platformio.ini) · [src/main.cpp](../../src/main.cpp).

## Sonde

| Bloc | Fonction et interface |
| --- | --- |
| Heltec WiFi LoRa 32 V4.3, ESP32-S3 | Pilote l’acquisition, exécute la fusion, forme les Trames d’alerte et gère les transports. |
| Radar HLK-LD2420, 24 GHz | Fournit un signal de présence avec une sortie logique et une liaison UART pour les commandes et observations. Le firmware de fusion décode le flux UART. Il exploite la distance et les énergies radar lorsqu’elles sont disponibles. |
| Piézo de 35 mm | Convertit les vibrations mécaniques en signal électrique pour l’Écoute structurelle. L’étage actif LMC6482AIN polarise et amplifie le signal avant l’entrée ADC protégée. |
| IMU MPU-6050 | Fournit les accélérations et les vitesses de rotation sur trois axes via I²C. Le firmware s’en sert pour qualifier la stabilité de la Sonde, invalider les observations radar pendant son mouvement et ignorer les chocs quand elle est en main. |
| LoRa SX1262 et étage RF KCT8103L | Transmet les Trames d’alerte, messages et bilans RF via l’antenne 915 MHz. Reçoit les commandes et messages du QG. |
| BLE et Wi-Fi de l’ESP32-S3 | Écoute BLE périodique et balayage dédié BLE puis Wi-Fi 2,4 GHz. La fonction SoftAP/UDP est désactivée dans la configuration livrée. |
| Alimentation et console terrain | L’USB-C alimente la carte. La Sonde distribue le 3,3 V au radar et à l’IMU. En USB-OTG, le téléphone Android est l’hôte de la liaison Série bidirectionnelle. |

```mermaid
flowchart LR
    r["Radar HLK-LD2420"] <-->|"UART"| m["ESP32-S3<br/>Acquisition et fusion"]
    i["IMU MPU-6050"] -->|"I²C · accélérations et rotations"| m
    p["Piézo 35 mm"] --> c["Conditionnement analogique"] -->|"ADC"| m
    b["Signaux radio ambiants"] -->|"Écoute BLE et Wi-Fi"| m
    m <-->|"SPI"| l["SX1262 et étage RF"] <-->|"Antenne · LoRa"| q["Passerelle"]
    a["Téléphone Android"] <-->|"Série · USB-OTG"| m
    u["Alimentation USB"] -.-> m
    m -.->|"Rail 3,3 V"| r
    m -.->|"Rail 3,3 V"| i
```

[Assemblage physique](../hw/assemblage.md) · [configuration du firmware](../../src/config.h) · [pilote radar](../../src/hal/hal_radar.cpp) · [pilote IMU](../../src/hal/hal_imu.cpp) · [pilote piézo](../../src/hal/hal_piezo.cpp) · [pilote LoRa](../../src/hal/hal_lora.cpp) · [liaison Android](../../app/lib/platform/probe_link_usb.dart).

## ESP32 QG — Passerelle

La Passerelle utilise la même cible Heltec ESP32-S3 et le même couple SX1262 / étage RF. Elle écoute le canal LoRa au repos. Elle relaye les Trames d’alerte à l’identique et ajoute les mesures radio aux enveloppes des messages tactiques et des bilans RF. Dans l’autre sens, elle traduit les lignes reçues en Série en trames radio. Le profil `gateway` désactive par défaut les capteurs de la Sonde et le balayage RF local.

La liaison USB de la Passerelle fournit au PC le port Série utilisé par la Station. Le PC héberge également la restitution Web, qui dialogue avec la Station par WebSocket. Le firmware `gateway` n’achemine pas la télémétrie via Wi-Fi. Le document d’assemblage ne précise pas le montage d’alimentation propre à l’ESP32 QG.

L’initialisation commune maintient le rail Vext alimenté sur les deux cartes, y compris quand l’écran embarqué est éteint par le firmware. [Initialisation de la carte](../../src/hal/hal_board.cpp).

```mermaid
flowchart LR
    s["Sonde"] <-->|"LoRa · antenne"| l["SX1262 et étage RF"]
    l <-->|"SPI"| q["ESP32-S3 QG<br/>Relais bidirectionnel"]
    q <-->|"USB · Série"| st["Station locale sur PC"]
    st <-->|"WebSocket local"| w["Console Opérateur"]
```

[Rôle et configuration](../../src/config.h) · [boucle de la Passerelle](../../src/main.cpp) · [radio](../../src/hal/hal_lora.cpp) · [lecture Série de la Station](../../station/main.py).
