# BlindStorm — Présentation technique

[Index de la documentation](../README.md) · [Version anglaise](en/README.md)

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

La Sonde décide localement quand produire une Trame d’alerte et expose les mêmes octets sur LoRa et en USB-OTG. La Passerelle relaie les trames radio à la Station, qui publie les lectures et les alertes vers la Console Opérateur. Le trajet retour transporte des messages tactiques. L’application Android peut fonctionner au contact de la Sonde, sans Station. Le mode Démo autonome lit ses ressources embarquées.

## Table des matières

1. [Architecture matérielle de la Sonde et de la Passerelle](01-architecture-generale-materielle.md)
2. [Architecture logicielle et protocoles](02-architecture-logicielle-et-protocoles.md)
3. [Déploiement, tests et démonstration](03-deploiement-tests-et-demo.md)

## État du prototype

| Périmètre | Éléments établis |
| --- | --- |
| Acquisition et fusion | Initialisation et lecture du radar HLK-LD2420, contrôle du mouvement par le MPU-6050, Écoute structurelle par piézo, classification embarquée et Trames d’alerte v2. |
| Transmission et restitution | Relais LoRa et Série, WebSocket local, lecture USB-OTG sous Android, messages tactiques bidirectionnels, balayage RF lancé depuis le téléphone, rejeu local et annonces en créole haïtien. |
| Contrôles physiques consignés | Le guide d’assemblage donne les repères confirmés et les tensions relevées sur le montage actif de la Sonde. L’APK 2.0.0 est [validé sur le Moto G Pure](../../app/android/ESSAI_APK.md) (26 et 27 décembre 2026). |
| Contrôles logiciels disponibles | Les suites natives C++, Python et Flutter vérifient notamment les codecs, des scénarios de fusion, les flux fragmentés, la reprise WebSocket et les commandes. Chacune se compare au même [contrat commun](../../contract/protocol.json). Le script couvre aussi les compilations et l’audit des ressources Web. |

[Document d’assemblage](../hw/assemblage.md) · [tests natifs](../../test/native/) · [tests de la Station](../../station/test_station.py) · [tests de l’application](../../app/test/) · [script de vérification](../../scripts/verify.ps1).

Le 27 décembre 2026 à `6ed5a9c`, la vérification a réussi pour les deux suites natives (137 tests par rôle), les trois profils PlatformIO (`probe`, `probe_diag`, `gateway`), les 109 tests Station (dont 33 pour ses outils), les 225 tests Flutter VM, l’analyse Flutter et les builds Web et APK avec leurs audits. Voir les [commandes de vérification](03-deploiement-tests-et-demo.md#compilation-et-vérification) et les [mesures au banc de la Sonde](../hw/diagnostic-sonde.md).

## Limites

- Les états de présence et les scores sont des sorties du classifieur et des règles de fusion. Une alerte indique un signal à vérifier. Un état calme ne permet pas d’écarter la présence d’une personne.
- La distance est la mesure rapportée par le radar quand le firmware la juge exploitable. Elle peut être inconnue. Les signaux BLE et Wi-Fi donnent des comptages radio. Ils ne localisent ni n’identifient une victime.
- Le canal LoRa est semi-duplex. Les messages, envoyés deux fois, restent sans accusé de réception radio. Pendant un balayage RF (12 à 20 s), la Sonde suspend la LoRa : une consigne du QG envoyée à ce moment est perdue.
- Les contrôles électriques et les suites logicielles couvrent le montage décrit et des comportements reproductibles. Les sources ne donnent pas de portée garantie sous décombres, de taux de détection généralisable ni de validation médicale.
