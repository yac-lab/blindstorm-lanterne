# BlindStorm

Plateforme embarquée multi-capteurs Offline-First dédiée à la détection de présence, l'écoute structurelle et le repérage RF passif en environnement dégradé. Elle relie une acquisition embarquée alimentée en USB-OTG à une chaîne de fusion et de restitution locale sur PC.

## Langage du domaine

**Sonde**:
Unité d'acquisition portable alimentée en `USB-OTG` (smartphone ou source USB portable) qui échantillonne les capteurs physiques et émet les **Trames d’alerte** par LoRa et en Série USB.
_À éviter_: Boîtier, capteur maître, module terrain

**Passerelle**:
Relais radio fixe raccordé en USB au poste opérateur pour recevoir les **Trames d'alerte** en longue portée et les transmettre à la **Station**.
_À éviter_: Dongle, récepteur LoRa, second ESP32

**Station**:
Poste PC local et autonome qui agrège les données de la **Sonde** et de la **Passerelle**, exécute le traitement DSP/IA hors ligne et restitue les alertes et vues spatiales à l'opérateur.
_À éviter_: Serveur, backend, cloud, dashboard

**Trame d'alerte**:
Message binaire de 24 octets émis par la **Sonde** pour transmettre un indice de détection ou un battement de vie. Il est accessible en USB-OTG et relayé par LoRa via la **Passerelle** vers la **Station**.
_À éviter_: Message LoRa, paquet brut, notification

**Flux télémétrique** *(prévu)*:
Diffusion continue à `10 Hz` envisagée pour l’interface de terrain. Le direct Android actuel suit la cadence des **Trames d’alerte** sur la liaison Série USB-OTG à `115200` bauds.
_À éviter_: Dump capteur, log continu

**Relevé spatial** *(Évolution future — Roadmap v2)*:
Acquisition manuelle d'une scène par balayage continu combinant l'orientation de la **Sonde** et des mesures de distance afin de reconstruire un nuage ou une géométrie locale sur la **Station**.
_À éviter_: Cartographie LiDAR, SLAM automatique

**Écoute structurelle**:
Capture des vibrations et micro-chocs transmis par une paroi ou un support solide afin d'en extraire des événements acoustiques ou mécaniques sur la **Station**.
_À éviter_: Enregistrement audio, microphone

**Repérage RF passif**:
Balayage en écoute seule du spectre radio local par la **Sonde** pour détecter la présence d'appareils actifs à proximité sans émission ni intrusion réseau.
_À éviter_: Sniffing réseau, piratage Wi-Fi
