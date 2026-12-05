# Module radar à ondes millimétriques 24 GHz HLK-LD2420

- **Statut de disponibilité** : En main — **validé au banc sur Heltec V4 #1 (`COM7`, `2026-12-02`, firmware `v1.6.1`)**.

## Identité

- **Nom / Modèle commercial** : Module capteur radar à ondes millimétriques `HLK-LD2420` / `LD2420` (source: `IMG_20261128_202536238.jpg`, `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221614.png`).
- **Révision matérielle du PCB réel** : `V2.1` sérigraphié en haut de la face antennes et `HLK-LD2420` en bas (source: `IMG_20261128_202536238.jpg`) ; marquage matriciel au dos `2509` (ou `2609`, second chiffre partiellement ambigu) et `E09` (source: `IMG_20261128_203554107.jpg`). *(Les visuels vendeur montrent une révision antérieure `HLK-LD2420-V2.0`, source: `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221844.png`.)*
- **Marque / Revendeur et identifiants logistiques** : Marque/vendeur `EC Buying` (source: `WhatsApp Image 2026-11-28 at 8.45.40 PM.jpeg`, `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221614.png`), `SKU: 87785`, `FNSKU` `X0040CL5I1`, `New Made in China` (source: `WhatsApp Image 2026-11-28 at 8.45.40 PM.jpeg`), `ASIN`: `B0CLCTT2YV` (source: `Screenshot 2026-11-28 221614.png`).
- **Fonction principale** : Radar `24GHz ISM` (`one transmitter, one receiver`) de détection de présence humaine en intérieur (mouvement, micro-mouvement et corps humain debout/immobile) jusqu'à `8 meters` (`8m`), précision annoncée `±0.5 meters`, proximité `0.2m` sans zone morte (`Proximity 0.2m induction, no detection area`) (source: `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221614.png`, `Screenshot 2026-11-28 221844.png`).
- **Puces principales (`SoC` / `IC`)** :
  - Face avant (`SoC` radar central `QFN`) : marquage laser `[ILLISIBLE]` sur la photo réelle (`IMG_20261128_202536238.jpg`) ; l'annonce mentionne `S3 series chip` (`1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`) et l'image vendeur basse résolution laisse deviner un texte proche de `S3KM1110` `[ILLISIBLE]` (`Screenshot 2026-11-28 221844.png`).
  - Face arrière (`U4`, boîtier `QFN`) et quartz `SMD` : marquages `[ILLISIBLE]` (`IMG_20261128_203554107.jpg`, `Screenshot 2026-11-28 221844.png`).
- **Quantité** : `1` module photographié recto/verso hors sachet (`IMG_20261128_202536238.jpg`, `IMG_20261128_203554107.jpg`), `1` sachet antistatique (`WhatsApp Image 2026-11-28 at 8.45.40 PM.jpeg`), conforme à `Number of Items: 1` (`Screenshot 2026-11-28 221614.png`).

## Spécifications électriques

- **Tension d'alimentation nominale (`3V3`)** : `3.3V` (source: `IMG_20261128_202536238.jpg`, `IMG_20261128_203554107.jpg`, `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221844.png`).
- **Plage de tension d'alimentation** : `3.0V to 3.6V` (source: `Screenshot 2026-11-28 221844.png`) ; `Maximum Supply Voltage`: `3.6 volts_of_direct_current` (source: `Screenshot 2026-11-28 221614.png`). **Ne pas alimenter en `5V`** au vu du maximum explicite de `3.6V`.
- **Courant de fonctionnement moyen** : `50 mA` / `50 milliamps` (source: `Screenshot 2026-11-28 221844.png`, `Screenshot 2026-11-28 221614.png`, `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png` — *coquille `50A` dans le titre de `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`*).
- **Courant crête / courant de veille** : `[NON VISIBLE]`.
- **Niveaux logiques des broches `UART` / `GPIO` (`RX`, `OT1`, `OT2`)** : `[NON VISIBLE]`.
- **Bande de fréquence radio** : Bande `24GHz ISM` (`24 GHz`) (source: `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221844.png`). Puissance RF exacte : `[NON VISIBLE]`.
- **Température maximale affichée sur Amazon** : `Upper Temperature Rating`: `97 °F` (source: `Screenshot 2026-11-28 221614.png` — *valeur suspecte sur la fiche Amazon, voir Points à vérifier*).

## Interfaces & Brochage (Pinout)

- **Interfaces supportées** : `GPIO` et `UART` (`Output Type: Digital`, `Supports GPIO and UART interfaces, plug and play`) (source: `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221614.png`).
- **Paramètres `UART` confirmés au banc (`V2.1`, firmware `v1.6.1`)** : **`115200` bauds**, `8N1` (`8` bits de données, sans parité, `1` bit de stop), niveaux logiques **`3.3V`** (non tolérant `5V`).
- **Affectation confirmée de `OT1` et `OT2` (`v1.6.1`)** : **`OT1` = `UART TX`** (vers `GPIO41` de la Heltec V4), **`RX` = `UART RX`** (depuis `GPIO42` de la Heltec V4, entrée haute impédance), **`OT2` = sortie logique `GPIO` de présence** (vers `GPIO38` de la Heltec V4 : `1` = présence détectée, `0` = absence).

### Connecteur principal `J2` (connecteur mâle 1×5 soudé — sérigraphie face avant)

| Ordre (gauche → droite, face antennes) | Label sérigraphié | Fonction confirmée / Remarque | Source |
| :---: | :--- | :--- | :--- |
| 1 | `3V3` | Alimentation `3.3V` (`3.0V` à `3.6V`) | `IMG_20261128_202536238.jpg`, banc `COM7` |
| 2 | `GND` | Masse (`Ground`) | `IMG_20261128_202536238.jpg`, banc `COM7` |
| 3 | `OT1` | **`UART TX`** (`115200` bauds `8N1`, `3.3V` → `Heltec GPIO41`) | `IMG_20261128_202536238.jpg`, banc `COM7` |
| 4 | `RX` | **`UART RX`** (`115200` bauds `8N1`, `3.3V`, haute impédance ← `Heltec GPIO42`) | `IMG_20261128_202536238.jpg`, banc `COM7` |
| 5 | `OT2` | **Sortie `GPIO` présence** (`3.3V` : `1` = présence, `0` = absence → `Heltec GPIO38`) | `IMG_20261128_202536238.jpg`, banc `COM7` |

> [!WARNING]
> **Précaution de câblage `J2` & Heltec V4** : sur le PCB réel `V2.1`, la sérigraphie `3V3 | GND | OT1 | RX | OT2` se lit **côté antennes dorées (face avant)**, alors que les broches mâles sortent **côté arrière (`U4`)**. En regardant côté broches arrière (connecteur en bas, de gauche à droite), l'ordre est inversé en miroir : **`OT2 — RX — OT1 — GND — 3V3`**. Côté Heltec V4 (rangée `Bat`), vérifier également que la masse va bien à la pastille carrée pos. `18` (`GND`) et non sur la seconde pastille `3V3` (pos. `17`).

### Pastilles de test / programmation `J1` (4 pastilles rondes `SMD` — face arrière)

| Ordre (haut → bas sur `IMG_20261128_203554107.jpg`) | Label sérigraphié | Fonction visible / Remarque | Source |
| :---: | :--- | :--- | :--- |
| 1 | `3V3` | Alimentation `3.3V` | `IMG_20261128_203554107.jpg`, `Screenshot 2026-11-28 221844.png` |
| 2 | `CLK` | Signal d'horloge (protocole exact `[NON VISIBLE]`) | `IMG_20261128_203554107.jpg`, `Screenshot 2026-11-28 221844.png` |
| 3 | `DIO` | Signal de données (protocole exact `[NON VISIBLE]`) | `IMG_20261128_203554107.jpg`, `Screenshot 2026-11-28 221844.png` |
| 4 | `GND` | Masse (`Ground`), juste au-dessus du repère `J1` | `IMG_20261128_203554107.jpg`, `Screenshot 2026-11-28 221844.png` |

## Connectique & Physique

- **Dimensions et poids (selon fiche vendeur)** : `20mm x 20mm` (source: `Screenshot 2026-11-28 221844.png`) ; poids affiché `0.01 kg` (source: `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`, `Screenshot 2026-11-28 221614.png`). Dimensions réelles non mesurées sur photo `[NON VISIBLE]`.
- **État des broches sur le matériel réel** : Connecteur mâle droit `1×5` broches (`pin header` à embase plastique noire) **déjà soudé** en traversant sur `J2`, broches sortant du côté arrière (`U4`) et soudures côté antennes (source: `IMG_20261128_202536238.jpg`, `IMG_20261128_203554107.jpg`), ce qui contredit la mention `Mounting Type: Surface Mount` du tableau Amazon (`Screenshot 2026-11-28 221614.png`).
- **Pas (`pitch`) du connecteur `1×5` `J2`** : `[NON VISIBLE]` dans les fichiers fournis (visuellement plus resserré qu'un pas standard `2.54 mm` au regard du PCB de `20mm x 20mm`).
- **Pastilles `J1` (face arrière)** : `4` pastilles rondes `SMD` dorées (`3V3`, `CLK`, `DIO`, `GND`) nues, sans broches ni fils soudés (source: `IMG_20261128_203554107.jpg`).
- **Antennes** : `2` antennes patch planaires dorées gravées directement sur le PCB (face avant, en haut à droite et en bas à gauche) ; aucun connecteur d'antenne externe (`IPEX`/`SMA`) (source: `IMG_20261128_202536238.jpg`, `1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`).
- **Câbles / connecteur femelle** : `[NON VISIBLE]` — aucun câble ni nappe femelle visible sur les photos réelles ni mentionné sur les captures Amazon.
- **Écarts visuels PCB réel vs images vendeur** :
  - PCB réel en révision `V2.1` (`HLK-LD2420`) contre `HLK-LD2420-V2.0` sur les visuels vendeur.
  - Empreintes non peuplées (`DNP`) visibles sur le module réel (`L2`, `U3`, `R14`, `R13`, `R15`, `R16` face avant ; autour de `R6`/`R7`/`R17`/`R20` face arrière) (source: `IMG_20261128_202536238.jpg`, `IMG_20261128_203554107.jpg`).

## Validation matérielle au banc — Heltec V4 #1 (`COM7`, `2026-12-02`)

- **Identité logicielle lue par `UART1` (`RX=GPIO41`, `TX=GPIO42`, `OT2=GPIO38`, `PA OFF`)** :
  - **Version firmware** : **`v1.6.1`** (réponse `0x0000` : `FD FC FB FA 0C 00 00 01 00 00 06 00 76 31 2E 36 2E 31 04 03 02 01`).
  - **Protocole de configuration** : **`v2`** (`0x00FF` répond `0x0002`, taille buffer `0x0020`).
  - **Paramètres usine lus (`0x0008`)** : `min_gate = 0` (`0x00000000`), `max_gate = 12` (`0x0000000C`), `timeout = 30 s` (`0x0000001E`).
- **Comportement au démarrage & réveil DSP (`CMD_RESTART` `0x0068`)** :
  - Lorsque l'ESP32-S3 redémarre (reset logiciel / flash) sans couper le rail `3V3` du radar, `OT1` (`GPIO41`) peut rester muet jusqu'à l'envoi de la commande `CMD_RESTART` (`FD FC FB FA 02 00 68 00 04 03 02 01`). Le pilote `src/hal/` devra prévoir un `CMD_RESTART` (`0x0068`) (ou la séquence `0x00FF` → `0x0012` → `0x00FE`) dans son initialisation si aucun octet n'arrive au boot.
- **Comparatif baudrate (`5 s` par vitesse) & format usine constaté** :

| Mesure au banc (`COM7`) | Résultat |
| :--- | :--- |
| **Test `5 s` @ `115200` bauds (`UART1`)** | **`611` octets** reçus (`100 %` ASCII imprimable/CRLF, `94` retours `\n`, `0` octet `0x00`/`0xFF`, **`47` `ON`** + **`47` `Range 0`**) |
| **Test `5 s` @ `256000` bauds (`UART1`)** | `1152` octets corrompus (`423` imprimables, `0` `\n`, `240` `0x00`/`0xFF`, `0` motif valide — mauvais échantillonnage) |
| **Format exact des trames d'usine** | **Mode ASCII simple** par paires de `13` octets : `ON\r\nRange <cm>\r\n` (`4F 4E 0D 0A 52 61 6E 67 65 20 30 0D 0A`), cadence **`~9.5` paires/s** (`~19` lignes/s) |
| **Comportement `OT2` (`GPIO38`)** | **`1` (`DRIVEN_HIGH`) continu** en présence cible devant le module (`2001/2001` éch. à `1` sur `10 s` après front initial `ot2_38_edges=1` au redémarrage DSP) |
| **Rejeu capture `10 s` dans `bs::core::Ld2420Parser`** | **`1235` octets** rejoués → **`190` `valid_frames`** (`PresentSimple=190`, `distance_cm=0`, `has_gate_energies=0`), **`0` `invalid_frames`**, **`0` `resync_count`**, `signal_lost_at_end=false` |

## Points à vérifier / Zones d'ombre

- `[CONFIRMÉ AU BANC]` Révision matérielle & firmware : PCB réel **`V2.1`** avec firmware **`v1.6.1`** (protocole **`v2`**, baudrate usine **`115200` bauds `8N1`**, flux ASCII usine `ON\r\nRange <cm>\r\n` à `~9.5` paires/s).
- `[CONFIRMÉ AU BANC]` Affectation `J2` sur `v1.6.1` : **`OT1` = `UART TX`** (`-> GPIO41`), **`RX` = `UART RX`** (`<- GPIO42`), **`OT2` = sortie `GPIO` présence** (`-> GPIO38`, `1` = présence).
- `[À CONFIRMER]` Mode binaire étendu (`0x0012 = 0x00000004`, `has_gate_energies = true`, trames `F4 F3 F2 F1 ... F8 F7 F6 F5`) et détection d'absence (`OFF` / `OT2 = 0`) à tester en environnement dégagé après expiration du `timeout` (`30 s`).
- `[À CONFIRMER]` Coquilles/contradictions de la fiche Amazon : titre mentionnant `50A` (`1effdf14-e5b2-4d60-a3bc-6b72d38e5803.png`) contre `50 mA` dans les specs ; `Mounting Type: Surface Mount` et `Upper Temperature Rating: 97 °F` (~36,1 °C) dans `Screenshot 2026-11-28 221614.png`.
- `[ILLISIBLE]` Marquages exacts du SoC radar central (`IMG_20261128_202536238.jpg` / `Screenshot 2026-11-28 221844.png`), de `U4` et du quartz `SMD` au dos (`IMG_20261128_203554107.jpg`), ainsi que le 2e chiffre du code matriciel `2509` / `2609` (`IMG_20261128_203554107.jpg`).
- `[NON VISIBLE]` Pas (`pitch`) exact du connecteur `1×5` `J2` (vraisemblablement `1.27 mm`), niveau logique max toléré sur `RX`, angle du cône de détection radar, courant crête et courant de veille.
- `[SUPPOSÉ — À CONFIRMER]` Les 4 pastilles `J1` (`3V3`, `CLK`, `DIO`, `GND`) correspondent vraisemblablement à une interface de programmation/débogage `SWD` d'usine.
