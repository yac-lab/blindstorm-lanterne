# Documentation BlindStorm

[Retour au projet](../README.md) · [Glossaire](../GLOSSARY.md)

## Découvrir et lancer

- [Présentation grand public](presentation-grand-public/01-c-est-quoi-blindstorm.md) et [questions fréquentes](presentation-grand-public/03-voir-la-demo-et-questions-frequentes.md).
- [Présentation technique](presentation-technique/README.md) · [English version](presentation-technique/en/README.md).
- [Déploiement et démonstration](presentation-technique/03-deploiement-tests-et-demo.md) pour compiler, lancer la Station ou utiliser la Démo autonome hors ligne. Le [README du projet](../README.md#architecture-et-lancement-hors-ligne) détaille la préparation des dépendances.

## Monter la Sonde et vérifier le matériel

- [Assemblage de la Sonde](hw/assemblage.md) pour le montage actif, les repères de breadboard et le placement de l’antenne.
- [Brochage et règles électriques](hw/pinmap.md) · [inventaire et fiches des composants](hw/inventory.md).
- [Diagnostic cadencé](hw/diagnostic-sonde.md) pour vérifier la Sonde posée et interpréter le bilan.
- [Captures de référence du piézo](../data/piezo_bench/README.md) pour retrouver les mesures au repos et rejouer la validation du seuil `450`.
- [Protocole terrain](FIELD_TEST_PROTOCOL.md) pour collecter de nouvelles trames radar. [Repérage RF passif](hw/rf-passive-scan.md) pour le BLE périodique et le balayage à la demande.

## Preuves et décisions

- [Brief du projet](project-brief.md), [dossier jury](JURY_BRIEFING.md) et [diaporama du hackathon](pitch_deck.html). Les résultats du jury correspondent aux campagnes citées.
- [Biais de distance](ML_BIAS_ANALYSIS.md), [évaluation TinyML v2](ML_V2_CANDIDATE_REPORT.md) et [banc de stress](BENCHMARK_STRESS_REPORT.md).
- [Rejeu synthétique](../data/simulated/README.md) pour illustrer les indicateurs de la Station.
- [Décisions d’architecture](adr/) · [contrat commun des trois couches](../contract/protocol.json) · [standards de code](../CODING_STANDARDS.md) · [système de design](DESIGN_SYSTEM.md).
