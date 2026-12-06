# Protocole terrain — 20 minutes (Équipe Lanterne)

Objectif : enregistrer de vraies trames radar à travers un obstacle, mesurer les faux positifs et ré-entraîner le RandomForest de la Station et l'arbre TinyML de la Sonde.

## 0. Avant de partir (à faire la veille)

```powershell
cd "C:\Users\utilisateur\Desktop\Ayiti Ai Hackaton 2026\Lanterne\2026-lanterne"
station\.venv\Scripts\python.exe -m unittest station/tools/test_field_tools.py -v   # 3 tests OK attendus
station\.venv\Scripts\python.exe station/tools/retrain_and_export.py               # référence banc : arbre 93,17 %
```

Matériel : Sonde (Heltec V4 + `HLK-LD2420` + `MPU-6050` + Piézo 35 mm), 2e ESP32 flashé en Passerelle, 2 câbles USB-C, PC portable chargé, mètre ruban, ruban adhésif, chronomètre.

> **Source des trames.** L'entraînement exige les **énergies des 16 portes** (`has_gates=1`) : il faut lire le `LD2420` en mode énergie (trames binaires de 45 octets). Seul l'environnement **`probe_rawradar`** les fournit sur l'USB de la Sonde : il recopie tels quels les octets du `LD2420` (aucune Trame d'alerte ni texte sur l'USB), tandis que LoRa et la détection continuent de tourner (Passerelle + Station restent utilisables pendant la collecte).
>
> ```powershell
> pio run -e probe_rawradar -t upload --upload-port COM7          # avant la séance
> station\.venv\Scripts\python.exe station/tools/collect_field.py --port COM7 --label absent --duration 30 --env mur_beton --obstacle "mur béton 20 cm" --distance-cm 150
> pio run -e probe -t upload --upload-port COM7                   # après la séance : retour au fonctionnement normal
> ```
>
> La sortie `probe` (Trames d'alerte de 24 octets) ne contient aucune trame radar, et la sortie `probe_diag` (lignes `[DIAG …]`) ne donne que distance + état : `collect_field.py` enregistre cette dernière avec `has_gates=0`, ce qui sert au contrôle visuel mais **pas** à l'entraînement. Le script détecte automatiquement la source. Le Piézo (§ 3) se calibre toujours avec `probe_diag`.

## 1. Installation (T+0 → T+3 min)

1. Poser la Sonde **fixe** (scotchée, posée au sol ou sur un trépied) derrière l'obstacle. **Ne jamais la tenir à la main ni marcher avec** : le rejet IMU (seuil `80 mg`) bloquerait les confirmations et polluerait les données.
2. Mesurer et noter : type d'obstacle (ex. `mur béton 20 cm`), distance Sonde → zone cible (cm).
3. Brancher la Sonde en USB, repérer le port : `Get-CimInstance Win32_SerialPort | Select DeviceID,Description` (ou Gestionnaire de périphériques).
4. Personne dans la zone de détection (≈ 3 m autour) pendant les captures `absent`.

## 2. Les 5 scénarios (T+3 → T+15 min, 30 s chacun, 2 répétitions)

Commande type (remplacer `COM5`, `mur_beton`, obstacle et distance) :

```powershell
station\.venv\Scripts\python.exe station/tools/collect_field.py --port COM5 --label absent --duration 30 --env mur_beton --obstacle "mur béton 20 cm" --distance-cm 150
```

| # | `--label` | Consigne précise | Ce qu'on vérifie |
|---|-----------|------------------|------------------|
| 1 | `absent` | Zone vide, tout le monde à > 3 m, ne pas bouger | taux de faux positifs |
| 2 | `static` | Une personne allongée/assise immobile derrière l'obstacle, respiration normale | détection statique (cas victime) |
| 3 | `dynamic` | Une personne bouge lentement (bras, rampe) derrière l'obstacle | détection mouvement |
| 4 | `knock` | Zone vide côté radar ; frapper 3 coups secs sur l'obstacle toutes les 5 s | Écoute structurelle, absence de fausse présence radar |
| 5 | `imu_shake` | Zone vide ; secouer légèrement la Sonde 2 s toutes les 10 s | le rejet IMU doit bloquer toute confirmation |

- Le compteur en direct affiche : trames reçues, distance courante, état, reconnexions.
- Viser **≥ 250 trames** par capture `absent` / `static` / `dynamic`. Si `0 trame avec énergies` → vérifier la source (encadré ci-dessus).
- Un câble USB arraché est géré : le script rouvre le port automatiquement ; noter l'incident.
- `Ctrl+C` arrête proprement et **sauvegarde** ce qui a été reçu.
- Fichiers produits : `data/field_captures/<label>_<env>_<AAAAMMJJ-HHMMSS>.csv` (en-tête `# clé=valeur`, puis colonnes identiques à `data/radar_bench/`).

## 3. Check-list calibrage Piézo (T+15 → T+17 min)

Flasher/garder l'env `probe_diag`, lire la ligne `PIEZO max=X/800` :

- [ ] Au repos (personne ne touche) : `max` < 200 → bruit de fond OK.
- [ ] Coup doigt léger sur l'obstacle : `max` visible mais < 800.
- [ ] Coup franc (poing / objet) : `max` ≥ 800 → crête retenue.
- [ ] `ADC perdu=0` sur toute la durée.
- [ ] Si coup franc < 800 : rapprocher/mieux coller le Piézo **avant** de toucher au seuil (`piezo_threshold`, firmware, hors de ce protocole).
- [ ] Aucune valeur écrêtée (4095) en continu : sinon contact mécanique défectueux.

## 4. Test LoRa avec le 2e ESP32 (T+17 → T+20 min)

1. Passerelle (2e ESP32, env `gateway`) en USB sur le PC, Station lancée.
2. Sonde alimentée, à 2 m puis à travers l'obstacle.
3. Vérifier côté `probe_diag` : `SX1262=0 pret`, `ok=` augmente, `to=0`.
4. Vérifier côté Station : heartbeats toutes les ~2 s, une Trame d'alerte apparaît lors du scénario `static`/`dynamic` (3 lectures consécutives → `Confirmed`).
5. Rappels figés : `915 MHz`, `SF10`, `SyncWord 0x12`, `14 dBm` max. Ne jamais couper `Vext` (`GPIO36`).

## 5. Après la séance : ré-entraînement

```powershell
station\.venv\Scripts\python.exe station/tools/retrain_and_export.py
```

Le rapport affiche, pour le RandomForest et l'arbre profondeur 3 : exactitude, matrice de confusion, F1 par classe, **taux de faux positifs sur `absent`**, puis la répartition des prédictions sur `knock` et `imu_shake` (non appris, évaluation seule).

- Validation croisée par **5 blocs chronologiques** par capture (pas de mélange aléatoire → pas de fuite temporelle).
- Sorties : `build/generated_tinyml_classifier.cpp` (à comparer avec `src/core/tinyml_classifier.cpp`) et `build/rf_station_field.joblib`.
- `--install-rf` écrase `station/models/rf_station.joblib` : seulement après validation du rapport.
- Comparer : `git diff --no-index src/core/tinyml_classifier.cpp build/generated_tinyml_classifier.cpp`. L'intégration dans `src/core/` reste une tâche Firmware séparée (tests natifs probe + gateway à relancer).

**Critères d'acceptation** : faux positifs `absent` ≤ 2 %, F1 `static` ≥ 0,85, aucune régression sur `data/radar_bench/` seul.
