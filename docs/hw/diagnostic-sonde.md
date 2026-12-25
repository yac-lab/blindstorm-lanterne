# Diagnostic cadencé de la Sonde

Nous contrôlons les Trames d’alerte de la Sonde en USB, avec le profil firmware `probe`. Voir l’[assemblage](assemblage.md) et le [brochage](pinmap.md) avant la mise sous tension.

## Préparation et commande

- Poser la Sonde sur une surface stable, idéalement rigide, puis ne plus y toucher. **En main, les chocs sont ignorés.** Posée, un heurt sur le boîtier peut encore compter comme un coup.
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
3. Attendre le bip ou le message `MAINTENANT`. Par défaut, effectuer cinq tapotements légers, cinq coups nets et trois doubles frappes, une consigne par bip. Pour une double frappe, donner deux coups francs, chacun au-dessus de `450` comptes, espacés d’environ une seconde ; `CONFIRMED` arrive environ `1,2 s` après le second. Garder les mains levées entre les gestes. Le double bip termine la fenêtre d’action.
4. Suivre ensuite les consignes radar et IMU. L’outil rejoue une consigne dont il ne perçoit pas le geste, jusqu’à trois essais. Un geste perçu mais raté est signalé au bilan.

## Lecture du bilan

| Indication | Ce que nous mesurons |
| --- | --- |
| Choc firmware à `450` comptes | Le seuil porte sur la crête par rapport à la ligne de base. La Trame d’alerte signale les chocs que le moteur a retenus. |
| `ECRETE?` à `≥ 1750` comptes | Avertissement PC fondé sur la crête transmise. Le coup compte quand même. |
| Écrêtage ADC dans le firmware | Le firmware détecte des échantillons bruts près des rails ADC (`0` / `4095`), mais le coup écrêté compte comme les autres. La Trame d’alerte de `24` octets ne transporte pas ce verdict. |
| Crête à `0` en continu | Ampli du piézo sans courant. Le firmware ignore alors le piézo, mais l’outil juge quand même le repos `valide`. Refaire les [contrôles de l’assemblage](assemblage.md#6-contrôles-et-remise-en-service). |

Un repos autour de `900` comptes accompagné de `CHOC!` répétés suggère un couplage RF. Refaire la mesure après avoir vérifié le placement de l’antenne et du pigtail. `CONFIRMED` désigne une décision du moteur à vérifier, avec les limites observées au banc.

## Captures de référence et rejeu

La [fiche de preuves piézo](../../data/piezo_bench/README.md) rassemble le montage et les résultats des trois captures. Le maximum est de `182` comptes au repos après ajout de l’ampli. Pour la validation finale du seuil `450`, le repos est de `140,4` comptes en moyenne et de `158` au maximum (marge `×2,85`).

`--replay` recalcule le bilan à partir du CSV sans ouvrir de port série ni écrire dans la capture. Depuis la racine du dépôt :

```powershell
& .\station\.venv\Scripts\python.exe -X utf8 .\station\tools\check_probe.py --replay .\data\piezo_bench\piezo_seuil_450_v5.csv
```
