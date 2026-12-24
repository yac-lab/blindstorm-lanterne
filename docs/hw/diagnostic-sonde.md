# Diagnostic cadencé de la Sonde

Nous contrôlons les Trames d’alerte de la Sonde en USB, avec le profil firmware `probe`. Voir l’[assemblage](assemblage.md) et le [brochage](pinmap.md) avant la mise sous tension.

## Préparation et commande

- Poser la Sonde sur une surface stable, idéalement rigide. **Tenue immobile en main, des contacts sur le boîtier peuvent déclencher une frappe.** L’IMU ne suffit pas à distinguer ces contacts d’un coup utile.
- Brancher l’antenne LoRa `915 MHz` avant l’USB. Mettre l’antenne et le pigtail du côté opposé à la zone `13–22` (LMC6482AIN et fils du piézo). Le redressement RF à l’entrée haute impédance peut donner des faux chocs de `900–1000` comptes. Les émissions qu’ils déclenchent peuvent entretenir la boucle.
- Brancher la Sonde directement au PC et vérifier le port COM. Fermer tout moniteur série ou processus qui utilise ce port. `check_probe.py` attend le flux binaire du profil `probe` à `115 200` bauds.

Depuis la racine dans un PowerShell interactif, remplacer `COM7` par le port de la Sonde. Le nom horodaté de la capture de travail protège les fichiers de référence.

```powershell
New-Item -ItemType Directory -Force -Path .\data\sessions | Out-Null
$capture = Join-Path .\data\sessions ('piezo_' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '.csv')
& .\station\.venv\Scripts\python.exe .\station\tools\check_probe.py COM7 --countdown 10 --rest 30 --csv $capture
```

Ajouter `--verbose` pour afficher chaque Trame d’alerte reçue. Sans `--csv`, l’outil affiche le bilan sans enregistrer de capture.

## Déroulement

1. Après les premières trames, lire le protocole, puis appuyer sur **Entrée**. Le décompte (`--countdown`, `10 s` par défaut) laisse le temps de s’écarter d’au moins `1,5 m`. Laisser la Sonde immobile pendant le repos (`--rest`, `30 s` par défaut).
2. Lire le bilan de repos. Appuyer sur **R** pour le refaire si le bruit ou l’environnement a perturbé la mesure. Appuyer sur **Entrée** pour lancer les blocs de gestes.
3. Attendre le bip ou le message `MAINTENANT`. Par défaut, effectuer cinq tapotements légers, cinq coups nets et trois doubles frappes, une consigne par bip. Pour une double frappe, espacer les deux coups d’environ une seconde. Garder les mains levées entre les gestes. Le double bip termine la fenêtre d’action.
4. Suivre ensuite les consignes radar et IMU. L’outil rejoue une consigne dont il ne perçoit pas le geste, jusqu’à trois essais. Un geste perçu mais raté est signalé au bilan.

## Lecture du bilan

| Indication | Ce que nous mesurons |
| --- | --- |
| Choc firmware à `450` comptes | Le seuil porte sur la crête par rapport à la ligne de base. La Trame d’alerte signale les chocs que le moteur a retenus. |
| `ECRETE?` à `≥ 1750` comptes | Avertissement PC fondé sur la crête transmise. Si l’avertissement se répète, frapper moins fort. |
| Écrêtage ADC dans le firmware | Le firmware détecte des échantillons bruts près des rails ADC (`0` / `4095`) et exclut le coup écrêté de la confirmation. La Trame d’alerte de `24` octets ne transporte pas ce verdict. |

Un repos autour de `900` comptes accompagné de `CHOC!` répétés suggère un couplage RF. Refaire la mesure après avoir vérifié le placement de l’antenne et du pigtail. `CONFIRMED` désigne une décision du moteur à vérifier, avec les limites observées au banc.

## Captures de référence et rejeu

- [piezo_apres_lmc.csv](../../piezo_apres_lmc.csv) atteint un maximum strict de `182` comptes sur les 11 trames marquées `repos`.
- La validation finale du moteur à `dcfb0a8`, `piezo_seuil_450_v5.csv`, contient 15 trames de repos. Moyenne `140,4`, maximum `158`, marge `450 / 158 ≈ ×2,85`. Le rejeu confirme un repos valide, `5/5` tapotements et `5/5` coups nets détectés, et `1/3` doubles frappes `CONFIRMED`.

`--replay` recalcule le bilan à partir du CSV sans ouvrir de port série ni écrire dans la capture. Exemple si la capture v5 est disponible à la racine locale :

```powershell
& .\station\.venv\Scripts\python.exe .\station\tools\check_probe.py --replay .\piezo_seuil_450_v5.csv
```
