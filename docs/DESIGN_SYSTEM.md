# BlindStorm — Poste de commandement tactique

Nous, Équipe Lanterne, fixons ici la spécification de la vue de présentation et de sa télémétrie avancée. Nous privilégions une lecture immédiate, sobre, inspirée des instruments d’aviation et des interfaces analytiques sombres.

## Palette verrouillée

| Usage | Couleur |
| :--- | :--- |
| Fond | `#090B10` |
| Cartes | `#11151E` |
| Bordures | `#1F2736` |
| Faisceau radar et accent technique | Cyan glacé `#38BDF8` |
| Zone calme, consignes du QG (`QG → SONDE`) | Émeraude `#10B981` |
| Présence suspectée ou radar sans signal (`flags & 0x04`) | Ambre `#F59E0B` |
| Alerte confirmée uniquement (`confirmed`) | Rouge `#EF4444` |
| Texte principal / secondaire | `#E2E8F0` / `#94A3B8` |

Nous utilisons des bordures de 1 px logique, des rayons de 8 px et un espacement de 16 px entre cartes. Nous évitons ombres, ornements et dégradés décoratifs. Les cartes gardent leur fond exact ; le bandeau vocal confirmé reçoit une bordure et un texte rouges. Les erreurs techniques restent ambre. Une confirmation et une perte radar peuvent coexister : la décision conserve la confirmation rouge et le scope signale séparément la perte en ambre.

## Typographie et accessibilité

Nous utilisons exclusivement le fichier local `app/assets/fonts/NotoSans.ttf`, sans CDN ni Google Fonts. L’alias de famille Roboto existant pointe sur ce même fichier pour le démarrage de CanvasKit. Tous les styles du thème et les inscriptions peintes appliquent `FontFeature.tabularFigures()` : distances, pourcentages, horodatages et valeurs capteurs.

Nous associons les états à des libellés et des icônes, sans dépendre uniquement de la couleur. Les décisions et annonces sont des régions accessibles ; le scope expose les distances ou les 16 valeurs d’énergie aux lecteurs d’écran. Nous respectons la préférence de réduction des animations. Les commandes passent à la ligne sur mobile, les textes restent flexibles et la page défile verticalement.

## Identité vectorielle originale

Nous dessinons deux barres horizontales fines en haut et en bas, silhouette Lanterne, encadrant un anneau radar ouvert cyan, un point central lumineux et un arc de balayage. Le dessin utilise un repère 64 × 64. Nous le réalisons en `CustomPainter` dans l’en-tête et en SVG local pour le favicon `app/web/favicon.svg`, sans image distante.

## Architecture de présentation

Nous conservons cet ordre sur desktop et mobile, dès 375 px :

1. En-tête compact : logo, titre, badge de source effective Démo/Station (voyant émeraude pulsant à chaque trame et âge de la dernière trame `LIVE · n s` lorsque la Station est connectée, ambre `SILENCE` au-delà de 6 s), repérage RF permanent (« RF · veille » sans mesure, compteur d’appareils BLE sinon), statut IMU compact (ambre « IMU · Sonde en mouvement » maintenu 2 s) et bouton son à deux états « Activer le son » / « Couper le son ». Couper arrête la lecture en cours, vide la file d’annonces et bloque toute lecture automatique jusqu’à la réactivation. La même pastille LIVE/SILENCE sert la Station et la Sonde USB-OTG (`SONDE · USB-OTG`).
2. Scope radar central, toujours présent, avec état explicite.
3. Carte « Décision et confiance » et bandeau vocal créole haïtien. À partir de 900 px, ces deux cartes sont côte à côte ; en dessous, elles se suivent.
4. Messagerie tactique LoRa bidirectionnelle, en carte pleine largeur : « Message au QG (LoRa) » en Vue Sonde USB-OTG (envoi et consignes reçues du QG), « Messages terrain (LoRa) » quand une Station en Série est connectée (fil des deux sens et envoi vers la Sonde). Aucune des deux en Démo.
5. Panneau « Télémétrie avancée », fermé par défaut.

Nous limitons la largeur du contenu à 1 180 px et celle du scope à 780 px. Le bouton « Réécouter l’annonce » reste visible ; il est indisponible sans audio et active aussi le son si nécessaire.

## Scope radar

Nous dessinons un demi-cercle gradué de 0 à 6 m, des repères fins, un grain de poussière très léger et déterministe, traversé par un faisceau cyan. Le faisceau est une animation de lecture, pas une mesure d’orientation : il ne tourne qu’avec une distance reçue (`dist_cm` non nul) et disparaît en animations réduites. Le LD2420 ne mesure qu’une distance radiale : aucune couche ne place une cible à gauche ou à droite.

- **Profil des portes (Démo / Rejeu)** : les 16 portes sont des tranches de distance, pas des angles. Nous les traçons sous le scope en barres alignées de 0 (proche) à 15 (lointaine), hauteur proportionnelle à l’énergie brute 0–65 535 ; une porte sans mesure reste neutre. Les Trames d’alerte ne transportant pas les portes, le profil est absent en Série et en USB-OTG.
- **Ondes concentriques** (Démo et Série) : des ondes « goutte d’eau » partent de la Sonde, purement radiales. Leur couleur et leur cadence suivent la gravité : émeraude lente en veille, ambre pour une présence suspectée ou un choc piézo au-dessus du seuil (`flags & 0x08`), rouge rapide et épaisse uniquement pour une alerte `confirmed`. Une légende sous le scope souligne la gravité courante.
- **Arc d’équidistance** (Démo, Série et USB-OTG) : nous traçons l’arc complet à la distance reçue, étiqueté en mètres avec virgule décimale (« 2,40 m »), ainsi qu’une onde marquée à réception d’un choc piézo positif ; la valeur piézo s’affiche sous le scope. Nous ne fabriquons pas de portes absentes du flux Série.
- **Radar sans signal** : dès `flags & 0x04`, nous masquons la distance et le réticule, arrêtons le balayage et affichons « RADAR SANS SIGNAL » en ambre.
- **Attente / distance absente** : nous conservons la grille et affichons un libellé explicite ; jamais de panneau vide.
- **Distance supérieure à 6 m** : nous conservons la valeur reçue dans le texte, signalons le dépassement et ne plaçons pas de faux réticule à 6 m.

## Décision honnête et annonces

Nous présentons `confidence_pct` comme une **confiance du classifieur**, pas comme une probabilité calibrée de présence. Une alerte confirmée reste une décision du système à vérifier sur le terrain.

En Série, la carte de décision accueille discrètement l’**analyse temporelle** publiée par la Station (`type: "assessment"`, toutes les 2 s, fenêtre 30 s) : frappes régulières (~3 s, en ambre), tendance de distance (cm/s, signe moins typographique), part du temps en présence confirmée et compteur BLE avec son pic par Sonde sur 30 s. Le bloc disparaît si la liaison est muette ou si l’évaluation date de plus de 10 s. Ce sont des indicateurs, jamais une certitude. Une absence de signal ne signifie jamais une zone calme.

Le bandeau affiche la dernière annonce créole et indique qu’elle est indépendante de l’état courant. Sa couleur rouge dépend de l’alerte `confirmed` associée à son identifiant, jamais de sa seule existence ; une annonce dépassée (retour au calme, liaison muette) passe en gris. Son coupé, le bandeau l’indique (« Son coupé · aucune lecture automatique ») et « Réactiver le son et réécouter » reste un geste explicite. Nous conservons les quatre MP3 locaux : `static.mp3`, `dynamic.mp3`, `structural_knock.mp3`, `unknown.mp3`.

## Messagerie tactique LoRa

En Vue Sonde (APK USB-OTG), la carte « Message au QG (LoRa) » propose quatre messages en un geste (`Victime localisée`, `Besoin médical`, `Accès bloqué`, `Zone sécurisée`), un champ court borné à 48 octets UTF-8 (compteur `n/48`) et un bouton `Envoyer`. Un envoi écrit `MSG:<texte>` + LF sur le port USB ouvert, puis bloque les envois 3 s (« Patientez »). Le retour « Transmis à la Sonde » (cyan) signifie seulement que la Sonde a reçu la ligne : elle l’émet deux fois en LoRa, sans accusé de réception radio. Port fermé ou écriture en échec : message ambre, boutons désactivés.

En tête de cette carte, au-dessus des messages en un geste, nous affichons les consignes du QG recopiées par la Sonde (trame `FE 4E` sur l’USB-OTG) : fil compact des 3 plus récentes, badge émeraude `QG`, heure de lecture, texte ; sans consigne, « Aucune consigne du QG · écoute LoRa active. ». Une répétition radio (même `msg_seq` en moins de 5 s) n’apparaît qu’une fois. Le fil tient en 375 × 812 sans débordement.

Côté QG, la carte « Messages terrain (LoRa) » liste les deux sens (`type: "operator_message"`, champ `direction`), du plus récent au plus ancien. Chaque ligne porte une étiquette de sens : cyan `SONDE → QG` (heure de réception, `Sonde <node_id>`, RSSI/SNR de la Passerelle, texte) ou émeraude `QG → SONDE` (heure d’écriture, « Toutes les Sondes », note « Transmis à la Passerelle · sans AR radio »). Le badge `n REÇU(S)` ne compte que les messages venus du terrain. Les 5 plus récents sont visibles, « Afficher les n messages » déplie les 20 conservés par la Station (rejoués à la connexion, dans l’ordre). Le plus récent est une région accessible ; le rouge reste réservé aux alertes confirmées.

En Station Série uniquement (jamais en Démo ni en rejeu de scénario), un bloc d’envoi compact bordé d’émeraude précède le fil : étiquette `QG → SONDE`, quatre consignes en un geste (`Reçu, renforts en route`, `Restez en position`, `Évacuez la zone`, `Confirmez la position`), champ « Consigne courte » borné à 48 octets UTF-8 (compteur `n/48`) et bouton `Envoyer à la Sonde`, puis 3 s de blocage (« Patientez »). L’envoi part en WebSocket (`send_operator_message`) ; la Station écrit `MSG:<texte>` + LF sur le port USB de la Passerelle, qui émet la trame `FE 4E` deux fois (700 ms d’écart). Le retour émeraude « Transmis à la Passerelle · sans AR radio » ne prouve pas la réception par la Sonde. Passerelle non ouverte (« Passerelle déconnectée · envoi impossible. ») ou refus de la Station (« Message non transmis · <raison>. ») : message ambre, boutons désactivés si la Passerelle est absente.

## Télémétrie avancée

Nous regroupons la sélection Démo/Station/Sonde USB-OTG (selon la plateforme), le diagnostic USB (trames valides, octets reçus/écartés, première `seq` du port, reculs seq/uptime), l’URL WebSocket, les scénarios, le statut de connexion/reconnexion, la carte Capteurs Sonde (`piezo_shock`, IMU, `node_id`, `seq`, `flags`) et le journal. L’IMU non validée n’est pas présentée comme une preuve de mouvement.

Nous affichons toutes les alertes conservées par le flux existant, avec date, heure à la seconde, état, confiance, classification et annonce associée. Ce flux conserve au maximum 30 alertes ; nous n’inventons ni historique persistant ni événements absents du contrat.

## Invariants de fonctionnement

`app/lib/feed.dart` reste la seule source d’état : WebSocket, reconnexion, Mode Démo Autonome, scénarios et annonces. Les accès de plateforme passent par `app/lib/platform/` en imports conditionnels : `package:web` et `<audio>` dans le navigateur (`*_web.dart`), `usb_serial` 0.6.0 (DTR/RTS bas, 115200 8N1) et `MediaPlayer` natif dans l’APK Android. Le même `app/` compile pour la Station Web (zéro CDN, zéro `dart:io`) et pour l’APK release `armeabi-v7a` sans permission Internet. Lors du repli local, le badge indique Démo et un message visible signale que les données affichées sont rejouées. Les ressources CanvasKit, la police et les annonces restent locales.

## Vérification locale (PowerShell)

Depuis la racine du dépôt :

```powershell
.\scripts\verify.ps1 -Scope app -BuildWeb            # analyze, audit d'isolation, tests VM, build Web zéro CDN
.\scripts\verify.ps1 -Scope app -BuildApk            # + APK release armeabi-v7a, audit permissions/ABI/MP3
python -m http.server 8080 --directory app/build/web
```

Les tests Dart tournent sur la VM (`flutter test`) grâce aux doublures de `app/test/support/` : décodeur 24 octets, bascule du son, analyse temporelle, Démo ↔ Station, USB-OTG (canaux Android simulés) et absence de débordement à 375 × 812.
