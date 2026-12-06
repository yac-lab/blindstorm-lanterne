# TinyML v2 sans distance · décision de l’Équipe Lanterne

**Verdict — à garder en démonstration analytique.** Sur une personne à ≈150 cm, la Sonde retrouve 159 trames de présence supplémentaires sur 285. En pièce vide, 11 des 103 échos à 105 cm déclenchent désormais un vote de présence. Nous gardons v1 pour la démonstration terrain. V2 élimine la dépendance logicielle à la distance, mais cette campagne ne démontre pas une élimination des fausses détections.

## Résultats pour le binaire candidat

L’en-tête livré est appris exclusivement sur les deux captures à ≈60 cm. Les chiffres ci-dessous portent sur trois captures entièrement réservées au test de cet en-tête (deux à ≈150 cm, une pièce vide). Une prédiction de présence regroupe `static` et `dynamic`. V1 est le C++ de production compilé sans drapeau.

| Mesure | v1 | v2 livré |
|---|---:|---:|
| F1 macro, 3 classes sur 388 trames | 0,439952 | 0,647193 |
| Rappel de présence à ≈150 cm | 114/285 (40,00 %) | 273/285 (95,79 %) |
| Sujet immobile à ≈150 cm, détecté présent | 15/143 | 131/143 |
| Sujet mobile à ≈150 cm, détecté présent | 99/142 | 142/142 |
| Faux positifs pièce vide, fantôme à 105 cm | 0/103 | 11/103 (10,68 %) |
| RAM statique utilisée, Sonde ESP32-S3 | 31 012 octets | 31 012 octets (Δ 0) |
| Flash programme utilisée, Sonde ESP32-S3 | 632 913 octets | 632 989 octets (Δ +76) |
| Latence moyenne / maximum observé, hôte (µs) | 0,002202203 / 4,7 | 0,003379565 / 10,1 |

Matrices de confusion du test réservé. Chaque cellule donne **v1 / v2**, en nombre de trames.

| Classe réelle | Prédit absent | Prédit static | Prédit dynamic |
|---|---:|---:|---:|
| absent | 103 / 92 | 0 / 11 | 0 / 0 |
| static | 128 / 12 | 0 / 29 | 15 / 102 |
| dynamic | 43 / 0 | 0 / 0 | 99 / 142 |

## Comparaison des représentations à distance inédite

Nous utilisons les cinq CSV de `data/field_captures/`, soit 712 lignes. Les deux plis échangent les distances de consigne (60 → 150 et 150 → 60). Nous comptons chaque trame éligible une fois et évaluons l’unique capture vide avec le modèle appris à 60 cm. Les 39 trames d’état radar nul sont court-circuitées par `ProbeEngine` et exclues des métriques TinyML, mais incluses dans la parité. Le taux de votes de présence rapporté à toute la capture vide vaut donc 11/142 pour v2. Aucun bloc de calibration n’est prélevé dans la pièce vide.

| Modèle, 673 prédictions hors entraînement | F1 macro | Rappel de présence global | Rappel à ≈150 cm | Faux positifs pièce vide |
|---|---:|---:|---:|---:|
| v1 embarqué | 0,612961 | 399/570 | 114/285 | 0/103 |
| v2 portes brutes 2–15 | 0,708988 | 553/570 | 273/285 | 11/103 |
| v2 statistiques compactes | 0,811627 | 561/570 | 277/285 | 10/103 |

Matrices cumulées hors entraînement, dans le même ordre de classes.

| Classe réelle | Prédit absent (v1 / v2 livré¹) | Prédit static | Prédit dynamic |
|---|---:|---:|---:|
| absent | 103 / 92 | 0 / 11 | 0 / 0 |
| static | 128 / 16 | 92 / 108 | 65 / 161 |
| dynamic | 43 / 1 | 4 / 18 | 238 / 266 |

¹ Dans ce tableau cumulé, les seuils sont réappris pour chaque pli. Seul le pli 60 → 150 utilise l’en-tête livré.

**Sélection du candidat.** L’unique capture vide reste scellée pour l’évaluation. Nous apprenons un plancher d’énergie uniquement sur des présences. Pour les portes brutes, nous prenons la porte dont le 5e percentile d’énergie est le plus élevé. Pour la variante compacte, nous prenons le pic sur les 14 portes. Le plancher vaut la moitié du percentile entier (marge fixe d’environ 3 dB). Au-dessus ou au niveau du plancher, un arbre CART de profondeur maximale 3 et de feuille minimale 8 distingue les deux classes de présence. La variante compacte propose le total, le pic, la fraction d’énergie des portes 2–7 en millièmes et l’étendue maximum − minimum. Tous les calculs embarqués sont entiers et bornés.

Dans les seules données d’entraînement de chaque pli, nous choisissons d’abord la représentation qui manque le moins de présences quand une capture complète est omise du calcul du plancher. Nous départageons ensuite par les erreurs d’ajustement puis la taille de l’arbre. À 60 cm, les portes brutes manquent 38 présences dans ce contrôle interne, la variante compacte 43. L’export livré utilise donc la porte 2 (plancher 292) puis un arbre à 7 feuilles. La variante compacte obtient le meilleur F1 sur les distances croisées. La promouvoir à partir de ce résultat consommerait ce jeu de test. Nous livrons aussi cette variante dans `src/core/tinyml_v2_compact.h`. Elle se sélectionne avec `-DBLINDSTORM_ML_V2=2` et compile pour Xtensa ESP32-S3.

## Preuves et limites

- **Parité.** `classifyRadarReading` est l’entrée C++ utilisée par la Sonde. Sur 712/712 lignes, la classe, la confiance entière et la validité correspondent exactement à la référence Python (prédictions et probabilités de l’arbre scikit-learn). Écart maximal de confiance de 0 point. La variante compacte reproduit aussi 712/712 sorties. Les feuilles de présence donnent leur pureté d’apprentissage arrondie au pour cent. Le rejet énergétique renvoie `Absent` avec confiance 0, car aucune absence étiquetée ne sert à calibrer son score.
- **Firmware.** Les cinq environnements `probe`, `probe_diag`, `gateway`, `probe_rawradar` et `probe_ml_v2` compilent pour la Heltec V4.3. Le classifieur par défaut compilé isolément pour ESP32-S3 (`-Os`, sans debug) a le même objet avant et après le changement, SHA-256 `a4cddda6c80af7b05eb2b583d2c4509fdbe5c07e27b90913b27859be5074f52d`. L’objet v2 n’a aucun symbole externe indéfini (`nm -u`). L’inférence manipule le tableau fixe de la Sonde, sans heap. Le contrat de la Trame d’alerte reste à 24 octets.
- **Latence.** Ryzen 5 5500U, Windows, g++ 15.2.0, `-O2`. Moyenne mesurée sur 128 passages du corpus, soit 91 136 appels. Le maximum vient d’une seconde série de 91 136 appels chronométrés individuellement. Il inclut la lecture de l’horloge et les interruptions de l’hôte. La latence matérielle ESP32-S3 reste à mesurer. Les tailles RAM/Flash proviennent des ELF liés par PlatformIO.
- **Tests.** 45/45 tests natifs sur chacun des rôles Sonde et Passerelle (configuration par défaut), 30/30 tests Station et 3/3 tests des outils Station. Les fixtures historiques restent confinées aux tests de non-régression. L’apprentissage, l’évaluation et la preuve de parité v2 utilisent uniquement les captures terrain.
- **Portée.** Un sujet, une pièce encombrée, deux distances approximatives, cinq séquences de 15 s. Les trames successives sont corrélées. À 150 cm, 102/143 trames immobiles sont classées mobiles par v2. Le vote temporel de la Sonde intervient après le classifieur. Ces taux par trame ne mesurent donc pas le nombre d’alertes confirmées.

## Reproduire depuis le worktree

```powershell
python -m venv station/.venv
.\station\.venv\Scripts\python.exe -m pip install -r station/requirements.txt
.\station\.venv\Scripts\python.exe -X utf8 station/tools/train_ml_v2_candidate.py
.\scripts\verify.ps1 -Scope firmware
.\scripts\verify.ps1 -Scope station
.\station\.venv\Scripts\python.exe -X utf8 -m unittest discover -s station/tools -p 'test_*.py'
pio run -e probe_rawradar -e probe_ml_v2
```

Le pipeline vérifie l’en-tête suivi par Git et écrit les matrices, les effectifs exacts, les plis et les chronométrages dans `build/ml_v2_results.json`. L’option `--write-header` régénère les deux en-têtes. L’environnement `probe_ml_v2` hérite des paramètres de `probe` et ajoute `-DBLINDSTORM_ML_V2`.

**Compilation du candidat** en une ligne, depuis ce worktree.

```powershell
pio run -e probe_ml_v2
```

**Flash sur décision de l’équipe**, si la Sonde est toujours sur COM7, port indiqué par les captures.

```powershell
pio run -e probe_ml_v2 -t upload --upload-port COM7
```
