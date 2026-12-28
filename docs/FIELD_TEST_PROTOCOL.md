# Protocole terrain — 20 minutes (Équipe Lanterne)

Nous enregistrons des trames radar à travers un obstacle pour mesurer les faux positifs et réentraîner l’arbre TinyML de la Sonde. Prévoir un contrôle de la Sonde au banc en plus des 20 minutes sur le terrain.

## 0. Avant de partir (à faire la veille)

```powershell
# Depuis la racine du dépôt, après installation des dépendances Station
# Une seule fois, avec Internet : scikit-learn et NumPy, pour les outils de laboratoire
& .\station\.venv\Scripts\python.exe -m pip install -r .\station\requirements-ml.txt
& .\station\.venv\Scripts\python.exe -X utf8 -m unittest station/tools/test_field_tools.py -v
& .\station\.venv\Scripts\python.exe -X utf8 .\station\tools\retrain_and_export.py
```

Préparer la Sonde selon le [guide d’assemblage](hw/assemblage.md), la Passerelle, deux câbles USB-C, un PC portable chargé, un mètre ruban, du ruban adhésif et un chronomètre.

> **Source des trames.** L'entraînement exige les **énergies des 16 portes** (`has_gates=1`) : il faut lire le `LD2420` en mode énergie (trames binaires de 45 octets). Seul l'environnement **`probe_rawradar`** les fournit sur l'USB de la Sonde : il recopie tels quels les octets du `LD2420` (aucune Trame d'alerte ni texte sur l'USB), tandis que LoRa et la détection continuent de tourner (Passerelle + Station restent utilisables pendant la collecte).
>
> ```powershell
> pio run -e probe_rawradar -t upload --upload-port COM7          # COM7 est le port de la Sonde dans cet exemple
> & .\station\.venv\Scripts\python.exe -X utf8 .\station\tools\collect_field.py --port COM7 --label absent --duration 30 --env mur_beton --obstacle "mur béton 20 cm" --distance-cm 150
> pio run -e probe -t upload --upload-port COM7                   # après la séance : retour au fonctionnement normal
> ```
>
> La sortie `probe` (Trames d'alerte de 24 octets) ne contient aucune trame radar, et la sortie `probe_diag` (lignes `[DIAG …]`) ne donne que distance + état : `collect_field.py` enregistre cette dernière avec `has_gates=0`, ce qui sert au contrôle visuel mais **pas** à l'entraînement. Le script détecte automatiquement la source. Pour l’Écoute structurelle, utiliser le profil `probe` avec le [diagnostic cadencé](hw/diagnostic-sonde.md).

## 1. Installation (T+0 → T+3 min)

1. Poser la Sonde derrière l’obstacle sur une surface stable, idéalement rigide. En main, les chocs sont ignorés ; posée, un heurt sur le boîtier peut encore compter comme un coup. Brancher l’antenne LoRa `915 MHz` avant la mise sous tension, avec le pigtail et l’antenne à l’opposé de la zone piézo `13–22` et de ses fils. [Montage et règle RF](hw/assemblage.md)
2. Mesurer et noter : type d'obstacle (ex. `mur béton 20 cm`), distance Sonde → zone cible (cm).
3. Brancher la Sonde en USB, repérer le port : `Get-CimInstance Win32_SerialPort | Select DeviceID,Description` (ou Gestionnaire de périphériques).
4. Personne dans la zone de détection (≈ 3 m autour) pendant les captures `absent`.

## 2. Les 5 scénarios (T+3 → T+15 min, 30 s chacun, 2 répétitions)

Dans l’exemple, `COM7` désigne le port de la Sonde. Adapter le port, le lieu, l’obstacle et la distance.

```powershell
& .\station\.venv\Scripts\python.exe -X utf8 .\station\tools\collect_field.py --port COM7 --label absent --duration 30 --env mur_beton --obstacle "mur béton 20 cm" --distance-cm 150
```

| # | `--label` | Consigne précise | Ce qu'on vérifie |
|---|-----------|------------------|------------------|
| 1 | `absent` | Zone vide, tout le monde à > 3 m, ne pas bouger | taux de faux positifs |
| 2 | `static` | Une personne allongée/assise immobile derrière l'obstacle, respiration normale | détection statique (cas victime) |
| 3 | `dynamic` | Une personne bouge lentement (bras, rampe) derrière l'obstacle | détection mouvement |
| 4 | `knock` | Zone vide côté radar ; frapper 3 coups secs sur l'obstacle toutes les 5 s | Écoute structurelle, absence de fausse présence radar |
| 5 | `imu_shake` | Zone vide, secouer légèrement la Sonde 2 s toutes les 10 s | Observer le rejet des confirmations pendant les mouvements détectés par l’IMU |

- Le compteur en direct affiche : trames reçues, distance courante, état, reconnexions.
- Viser **≥ 250 trames** par capture `absent` / `static` / `dynamic`. Si `0 trame avec énergies` → vérifier la source (encadré ci-dessus).
- Un câble USB arraché est géré : le script rouvre le port automatiquement ; noter l'incident.
- `Ctrl+C` arrête proprement et **sauvegarde** ce qui a été reçu.
- Fichiers produits : `data/field_captures/<label>_<env>_<AAAAMMJJ-HHMMSS>.csv` (en-tête `# clé=valeur`, puis colonnes identiques à `data/radar_bench/`).

## 3. Contrôle de l’Écoute structurelle (essai séparé)

Avec le profil `probe`, suivre le [diagnostic cadencé de la Sonde](hw/diagnostic-sonde.md) pour le repos, les tapotements et les frappes. Le guide indique les seuils, comment lire l’avertissement d’écrêtage et comment comparer les captures de référence. Pour le seul compteur `ADC perdu`, utiliser le profil texte `probe_diag` et lire la ligne `PIEZO max` dans un moniteur Série. Revenir au profil requis par la prochaine étape.

## 4. Test LoRa avec la Passerelle (T+15 → T+20 min)

1. Passerelle (2e ESP32, env `gateway`) en USB sur le PC, Station lancée.
2. Sonde alimentée, à 2 m puis à travers l'obstacle.
3. Si la Sonde utilise le profil texte `probe_diag`, contrôler dans un moniteur Série que `SX1262=0 pret`, que `ok=` augmente et que `to=0`.
4. Dans la Station, vérifier la réception des battements de vie (environ toutes les 2 s au repos). Relever les Trames d’alerte et les états effectivement observés pendant les essais `static` et `dynamic`.
5. Rappels figés : `915 MHz`, `SF10`, `SyncWord 0x12`, `14 dBm` max. Ne jamais couper `Vext` (`GPIO36`).

## 5. Après la séance : ré-entraînement

Les dépendances de laboratoire sont celles de la section 0.

```powershell
& .\station\.venv\Scripts\python.exe -X utf8 .\station\tools\retrain_and_export.py
```

Le rapport affiche, pour l'arbre de profondeur 3 : exactitude, matrice de confusion, F1 par classe, **taux de faux positifs sur `absent`**, puis la répartition des prédictions sur `knock` et `imu_shake` (non appris, évaluation seule).

- Validation croisée par **5 blocs chronologiques** par capture (pas de mélange aléatoire → pas de fuite temporelle).
- Sortie : `build/generated_tinyml_classifier.cpp`, à comparer avec `src/core/tinyml_classifier.cpp`.
- Comparer : `git diff --no-index src/core/tinyml_classifier.cpp build/generated_tinyml_classifier.cpp`. L'intégration dans `src/core/` reste une tâche Firmware séparée (tests natifs probe + gateway à relancer).

**Critères d'acceptation** : faux positifs `absent` ≤ 2 %, F1 `static` ≥ 0,85, aucune régression sur `data/radar_bench/` seul.
