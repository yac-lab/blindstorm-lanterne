# Captures de référence de l’Écoute structurelle

Ces captures documentent le passage au LMC6482AIN et la validation au banc du seuil de choc `450` comptes. Les statistiques de repos utilisent uniquement les trames dont la colonne `phase` vaut `repos`.

| Capture | Date et montage | Repos |
| --- | --- | --- |
| [Avant l’ampli](piezo_avant_lmc.csv) | Référence du montage passif, importée le 19 décembre 2026 dans `db2dadd`. Disque piézo 35 mm sur la Sonde avant le passage au LMC6482AIN. | 19 trames de repos sur 162. Maximum **799** comptes. |
| [Après l’ampli](piezo_apres_lmc.csv) | Mise en service de l’étage actif LMC6482AIN (`5,7×`), consignée le 23 décembre 2026 dans `18b3616`. | 11 trames de repos sur 74. Maximum **182** comptes. |
| [Validation finale du seuil 450](piezo_seuil_450_v5.csv) | Banc du 24 décembre 2026. Sonde avec étage actif LMC6482AIN, profil `probe`, moteur de `716ac67` rétabli par `dcfb0a8`. | 15 trames de repos sur 512. Moyenne **140,4**, maximum **158**, marge **×2,85** (`450 / 158`). |

Pour l’essai v5, la Sonde était posée sur une table stable et les gestes réalisés à environ 20–25 cm. Le rejeu retrouve **5/5 tapotements légers détectés**, **5/5 coups nets détectés** et **1/3 doubles frappes confirmées** (`CONFIRMED`). Ces résultats décrivent cet essai sur table. Pour reproduire le montage, poser la Sonde et garder l’antenne `915 MHz` et le pigtail du côté opposé à l’étage piézo et à ses fils. Voir l’[assemblage](../../docs/hw/assemblage.md) et le [protocole du diagnostic](../../docs/hw/diagnostic-sonde.md).

## Rejouer la validation finale

Depuis la racine du dépôt, avec l’environnement Python de la Station installé :

```powershell
& .\station\.venv\Scripts\python.exe -X utf8 .\station\tools\check_probe.py --replay .\data\piezo_bench\piezo_seuil_450_v5.csv
```

Le rejeu recalcule le bilan sans Sonde et sans modifier le CSV. Pour les captures de travail, utiliser `data/sessions/`.

SHA-256 du CSV v5 original, conservé octet pour octet (fins de ligne comprises) : `66333C351818B4AD70F9A82143B1D744C7BE594F48D676EADB541EE8CDAEA315`.
