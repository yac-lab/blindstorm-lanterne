# BlindStorm — Présentation technique

BlindStorm est un prototype de l’Équipe Lanterne pour orienter la recherche de victimes sous décombres lorsque l’accès à Internet et aux infrastructures de communication est limité. La Sonde combine des observations radar et des vibrations de la structure, avec un contrôle inertiel de ses propres mouvements. Elle transmet des indices à interpréter par l’opérateur.

## Architecture de bout en bout

```mermaid
flowchart LR
    s["Sonde<br/>Acquisition et fusion"] <-->|"LoRa 915 MHz"| p["Passerelle<br/>ESP32 QG"]
    p <-->|"Série sur USB"| st["Station locale<br/>Python"]
    st <-->|"WebSocket local · JSON"| w["Console Opérateur<br/>Flutter Web"]
    s <-->|"Série sur USB-OTG"| a["Console terrain<br/>Flutter Android"]
    d["Captures et annonces embarquées"] --> w
    d --> a
```

La Sonde décide localement quand produire une Trame d’alerte et expose les mêmes octets sur LoRa et en USB-OTG. La Passerelle relaie les trames radio à la Station, qui publie les lectures et les alertes vers la Console Opérateur. Le trajet retour transporte des messages tactiques et des demandes de balayage RF. L’application Android peut fonctionner au contact de la Sonde, sans Station. Le mode Démo autonome lit ses ressources embarquées.

## Table des matières

1. [Architecture matérielle de la Sonde et de la Passerelle](01-architecture-generale-materielle.md)
2. [Architecture logicielle et protocoles](02-architecture-logicielle-et-protocoles.md)
3. [Déploiement, tests et démonstration](03-deploiement-tests-et-demo.md)

## État du prototype

| Périmètre | Éléments établis |
| --- | --- |
| Acquisition et fusion | Initialisation et lecture du radar HLK-LD2420, contrôle du mouvement par le MPU-6050, Écoute structurelle par piézo, classification embarquée et Trames d’alerte v2. |
| Transmission et restitution | Relais LoRa et Série, WebSocket local, lecture USB-OTG sous Android, messages tactiques bidirectionnels, balayage RF sur demande, rejeu local et annonces en créole haïtien. |
| Contrôles physiques consignés | Le document d’assemblage relève des contrôles avant et après mise sous tension du montage de la Sonde, dont la continuité, le rail d’alimentation, la polarisation du piézo et la détection du port USB sous Windows. |
| Contrôles logiciels disponibles | Les suites natives C++, Python et Flutter vérifient notamment les codecs, des scénarios de fusion, les flux fragmentés, la reprise WebSocket et les commandes. Le script couvre aussi les compilations et l’audit des ressources Web. |

[Document d’assemblage](../../DOC%20ASSEMBLAGE.md) · [tests natifs](../../test/native/) · [tests de la Station](../../station/test_station.py) · [tests de l’application](../../app/test/) · [script de vérification](../../scripts/verify.ps1).

Pour ce dossier, nous avons exécuté la vérification dans une copie temporaire des sources. Les deux suites natives, les trois compilations PlatformIO (`probe`, `probe_diag`, `gateway`), les 56 tests Python, les 91 tests Flutter VM, l’analyse Flutter et le build Web avec audit hors ligne ont réussi. Les contrôles physiques cités proviennent du document d’assemblage.

## Limites

- Les états de présence et les scores sont des sorties du classifieur et des règles de fusion. Une alerte indique un signal à vérifier. Un état calme ne permet pas d’écarter la présence d’une personne.
- La distance est la mesure rapportée par le radar quand le firmware la juge exploitable. Elle peut être inconnue. Les signaux BLE et Wi-Fi donnent des comptages radio. Ils ne localisent ni n’identifient une victime.
- Le canal LoRa est semi-duplex. Les messages et demandes envoyés deux fois restent sans accusé de réception radio. Le balayage RF suspend temporairement la LoRa sur la Sonde.
- Les contrôles électriques et les suites logicielles couvrent le montage décrit et des comportements reproductibles. Les sources ne donnent pas de portée garantie sous décombres, de taux de détection généralisable ni de validation médicale.
