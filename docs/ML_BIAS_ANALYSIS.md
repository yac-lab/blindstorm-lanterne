# Biais de distance du classifieur radar : mesure terrain

*Équipe Lanterne, campagne du 05/12/2026, 22 h 22 – 22 h 31. Rapport chiffré, aucune modification du firmware.*

## En une phrase
Notre arbre TinyML embarqué a appris un **écho fantôme du capteur** (`dist_cm = 105`) au lieu de la présence humaine. Résultat : sur le terrain, il **manque 90 % des trames d'une personne immobile à ≈150 cm**. Un classifieur fondé uniquement sur les énergies des portes ne présente pas ce biais (rappel de présence 99 % en validation croisée par distance).

## Protocole
- **Matériel.** Sonde Heltec V4 + LD2420 en mode énergie (firmware `probe_rawradar`), posée sur une table de 1 m. La pièce fait environ 3,5 × 3,5 m, est encombrée, et le radar est orienté vers un couloir.
- **Captures terrain.** 5 captures de 15 s (≈142 trames chacune) avec un seul sujet : `absent`, `static` à ≈60 cm, `static` à ≈150 cm, `dynamic` à ≈60 cm, `dynamic` à ≈150 cm. Les distances ont été mesurées en longueurs de sandale (±10 %).
- **Corpus banc existant.** 3 captures de 20 s (`data/radar_bench/`), qui ont servi à entraîner le modèle actuel.
- **Trames évaluées.** Seules les trames que la Sonde transmet réellement au classifieur sont comptées (état LD2420 ≠ 0). Les 30 % initiaux de chaque capture `absent` servent de ligne de base « pièce vide » et sont exclus de l'évaluation pour tous les modèles, soit 1 183 trames évaluées.
- **Reproduction :** `python -X utf8 station/tools/analyze_field_bias.py`. Les résultats bruts sont dans `build/ml_bias_results.json`.

## 1. Origine du biais : un fantôme à 105 cm
| Pièce vide | trames état ≠ 0 | distance annoncée |
|---|---:|---|
| Banc | 191 / 191 | **105 cm, figée** |
| Terrain | 103 / 142 | **105 cm, figée** |

Sans personne devant lui, le LD2420 annonce la plupart du temps « présence à 105 cm ». Au banc, nos sujets se tenaient à 77–92 cm. L'arbre a donc appris la règle `dist_cm ≤ 104 → présent`. C'est une corrélation propre à la séance de banc, pas une propriété physique de la présence humaine.

## 2. Bruit de champ proche (portes 0 et 1)
| | porte 0 | porte 1 | portes 2 à 7 |
|---|---|---|---|
| Énergie médiane, pièce vide, par rapport à la médiane des portes 2 à 15 | **+30 dB** (banc), **+29,5 dB** (terrain) | +24 dB / +23 dB | — |
| Gain apporté par une personne, par rapport à la pièce vide (6 captures) | **+0,0 à +4,5 dB** | +0,1 à +10,7 dB | **+16 à +31 dB** (porte 2) |

Les portes 0 et 1 sont saturées par le champ proche (table, boîtier, antenne) qu'il y ait quelqu'un ou non. Elles concentrent l'énergie mais n'apportent presque aucun contraste. L'information utile se trouve dans les portes 2 et suivantes, **y compris à 150 cm** : une personne immobile y apporte +19 dB sur la porte 2 et +18 dB sur la porte 3.

## 3. L'arbre embarqué actuel sur le terrain
Nous avons recopié à l'identique en Python l'arbre de `src/core/tinyml_classifier.cpp`, puis évalué chaque trame séparément.

| Capture terrain | absent | static | dynamic | Présence manquée |
|---|---:|---:|---:|---:|
| absent | **103** | 0 | 0 | — |
| static ≈60 cm (radar : 74 cm) | 0 | **92** | 50 | 0 % |
| dynamic ≈60 cm (radar : 53–66 cm) | 0 | 4 | **139** | 0 % |
| static ≈150 cm (radar : 162 cm) | **128** | 0 | 15 | **90 %** |
| dynamic ≈150 cm (radar : 137–182 cm) | **43** | 0 | 99 | **30 %** |

| Jeu de données | Exactitude | Macro-F1 | Rappel de présence |
|---|---:|---:|---:|
| Banc (données d'entraînement) | 94,7 % | 0,95 | 100 % |
| **Terrain** | **64,3 %** | **0,61** | **70,0 %** |

## 4. Validation croisée : avec `dist_cm` ou avec les portes seules
Le modèle évalué est un arbre de profondeur 3, la même taille que l'arbre TinyML embarqué. Chaque case donne le macro-F1, puis le **rappel de présence** (part des trames avec une personne qui ne sont pas classées `absent`).

| Variables | Blocs chronologiques *(protocole d'origine, optimiste)* | Banc → terrain | **Distance croisée** (60 ↔ 150 cm) | Leave-one-group-out (banc / proche / loin) |
|---|---|---|---|---|
| A · `dist_cm` + 16 portes *(modèle actuel)* | 0,88 · 100 % | 0,72 · 97 % | **0,29 · 49 %** | 0,70 · 96 % |
| B · `dist_cm` seul | 0,74 · 94 % | 0,56 · 100 % | **0,09 · 0 %** | 0,57 · 100 % |
| C · 16 portes brutes | 0,85 · 97 % | 0,73 · 98 % | **0,74 · 99 %** | 0,72 · 98 % |
| D · 16 portes − ligne de base `absent` | 0,82 · 97 % | 0,73 · 99 % | **0,74 · 99 %** | 0,72 · 98 % |
| E · portes 2–15 − ligne de base | 0,82 · 97 % | 0,73 · 99 % | **0,75 · 100 %** | 0,72 · 98 % |

Avec la RandomForest de la Station (64 arbres), la tendance est la même. En distance croisée, A obtient F1 0,59 et B F1 0,09 ; avec les portes seules (C, D, E), le F1 est de 0,76 à 0,79 et le rappel de présence de 99 à 100 %.

**Matrices de confusion (arbre de profondeur 3, leave-one-group-out)**

| A · modèle actuel | absent | static | dynamic | | E · portes 2–15 − ligne de base | absent | static | dynamic |
|---|---:|---:|---:|---|---|---:|---:|---:|
| **absent** | 182 | 51 | 0 | | **absent** | 192 | 41 | 0 |
| **static** | 37 | 262 | 176 | | **static** | 17 | 273 | 185 |
| **dynamic** | 0 | 111 | 364 | | **dynamic** | 0 | 121 | 354 |

## Ce que nous en concluons
1. **Le biais est démontré.** La validation par blocs chronologiques (F1 0,88) masquait la dépendance à la distance. Dès que l'on teste à une distance non vue à l'entraînement, `dist_cm` seul tombe à 0 % de rappel de présence et le modèle actuel à 49 %.
2. **Les énergies des portes généralisent.** Sans `dist_cm`, le rappel de présence reste à 98–100 % sur tous les schémas de validation.
3. **Retirer les portes 0 et 1 ne coûte rien (E ≈ D).** Le gain de la soustraction de ligne de base est faible ici : la spécificité `absent` passe de 78 à 82 % en leave-one-group-out.
4. **Distinguer `static` de `dynamic` reste fragile, quelles que soient les variables** (F1 ≈ 0,72–0,81). Une trame isolée de 100 ms ne suffit pas pour trancher. La détection de présence est fiable ; le type de présence reste une indication probabiliste.

## Limites (à dire au jury)
- **Échantillon réduit.** Un seul sujet, une seule pièce, une capture `absent` par séance, 15 à 20 s par capture.
- **Trames corrélées.** Les trames successives se ressemblent : ces scores mesurent une tendance, pas une performance certifiée.
- **Mesures approximatives.** Distances au pas de sandale (±10 %) ; les distances du corpus banc n'ont pas été consignées.
- **Pas de lissage temporel.** Le vote de confirmation de la Sonde (plusieurs trames consécutives) n'est pas modélisé : l'évaluation est faite trame par trame.
- **Rien n'a été modifié dans le produit.** Le firmware `probe` et l'arbre embarqué sont inchangés. Piste suivante, non implémentée : réentraîner l'arbre sur les portes 2 à 15 (avec ou sans ligne de base) sur davantage de séances, et garder `dist_cm` pour l'affichage seulement.
