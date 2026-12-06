# Scénarios de rejeu logiciel

Nous avons écrit ces données synthétiques uniquement pour le rejeu et les tests logiciels. Elles n’entrent jamais dans l’entraînement, la validation d’un modèle ML ou les mesures terrain.

| Scénario | Sortie attendue dans l’analyse Station |
| --- | --- |
| `presence_immobile_frappes_rf.csv` | Distance stable autour de 2,40 m, trois épisodes de frappe espacés de 3 s, deux appareils BLE en fin de rejeu et pic à quatre. |
| `mouvement_sonde_filtre_imu.csv` | Variations apparentes de distance pendant un mouvement de la Sonde, aucune présence confirmée et aucun épisode de frappe. L’état `idle` représente la sortie simulée du filtrage IMU. |

Une ligne simule une Trame d’alerte déjà décodée. `t_ms` indique la réception relative, `uptime_ms` l’horloge de la Sonde et une distance vide représente `0xFFFF`. Le rejeu avance selon ces valeurs et calcule la synthèse finale sans attendre en temps réel.

Depuis la racine du dépôt.

```powershell
python station/analysis.py data/simulated/presence_immobile_frappes_rf.csv --simulated-csv
python station/analysis.py data/simulated/mouvement_sonde_filtre_imu.csv --simulated-csv
```
