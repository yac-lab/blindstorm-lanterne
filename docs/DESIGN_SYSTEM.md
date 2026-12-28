# BlindStorm — Poste de commandement tactique

Nous, Équipe Lanterne, fixons ici la spécification des deux vues de l’application, Opérateur et Diagnostic. Nous privilégions une lecture immédiate, sobre, inspirée des instruments d’aviation et des interfaces analytiques sombres.

## Palette verrouillée

| Usage | Couleur |
| :--- | :--- |
| Fond | `#090B10` |
| Cartes | `#11151E` |
| Bordures | `#1F2736` |
| Faisceau radar et accent technique | Cyan glacé `#38BDF8` |
| Rien détecté, consignes du QG (`QG › SONDE`) | Émeraude `#10B981` |
| Indice à vérifier, radar sans signal (`flags & 0x04`) ou Sonde à poser | Ambre `#F59E0B` |
| Alerte confirmée uniquement (`confirmed`) | Rouge `#EF4444` |
| Texte principal / secondaire | `#E2E8F0` / `#94A3B8` |

Nous utilisons des bordures de 1 px logique, des rayons de 8 px et un espacement de 16 px entre cartes (8 px sous 740 px de large). Nous évitons ombres, ornements et dégradés décoratifs. Les cartes gardent leur fond exact ; le bandeau vocal confirmé reçoit une bordure et un texte rouges. Les erreurs techniques restent ambre. Une confirmation et une perte radar peuvent coexister : la décision conserve la confirmation rouge, la ligne d’état et le scope signalent séparément la perte en ambre.

## Typographie et accessibilité

Nous utilisons exclusivement le fichier local `app/assets/fonts/NotoSans.ttf`, sans CDN ni Google Fonts. L’alias de famille Roboto existant pointe sur ce même fichier pour le démarrage de CanvasKit. Tous les styles du thème et les inscriptions peintes appliquent `FontFeature.tabularFigures()` : distances, pourcentages, horodatages et valeurs capteurs.

Nous associons les états à des libellés et des icônes, sans dépendre uniquement de la couleur. Les décisions et annonces sont des régions accessibles ; le scope expose les distances ou les 16 valeurs d’énergie aux lecteurs d’écran. Nous respectons la préférence de réduction des animations. En Vue Opérateur, chaque ligne a sa place réservée : à 375 × 812, tout tient sans défiler et rien ne bouge d’un état à l’autre. La Vue Diagnostic défile verticalement ; ses commandes passent à la ligne sur mobile.

## Identité vectorielle originale

Nous dessinons deux barres horizontales fines en haut et en bas, silhouette Lanterne, encadrant un anneau radar ouvert cyan, un point central lumineux et un arc de balayage. Le dessin utilise un repère 64 × 64. Nous le réalisons en `CustomPainter` dans l’en-tête et en SVG local pour le favicon `app/web/favicon.svg`, sans image distante.

## Architecture de présentation

Un même flux alimente les deux vues : passer de l’une à l’autre ne coupe ni n’efface rien. Nous conservons cet ordre sur desktop et mobile, dès 375 px :

1. En-tête compact, commun aux deux vues : logo, titre à partir de 740 px, bascule « Opérateur » / « Diagnostic » et bouton de source. En Vue Diagnostic, un point rouge sur « Opérateur » signale une alerte à l’écran.
2. Ligne d’état, commune elle aussi : liaison et Sonde en clair (« Sonde reliée », « Posez la Sonde », « Sonde muette depuis 12 s ») et avis ambre quand la Station n’enregistre plus la session.
3. Vue Opérateur, affichée à l’ouverture : « Décision », « Annonce créole », « Dernières alertes », puis messages rapides ou carte « Démonstration ». À partir de 740 px, deux colonnes ; en dessous, les cartes se suivent. Le bouton son a deux états, « Activer le son » / « Couper le son ». Couper arrête la lecture en cours, vide la file d’annonces et bloque toute lecture automatique jusqu’à la réactivation.
4. Vue Diagnostic, pastilles : source effective (voyant émeraude pulsant à chaque trame et âge de la dernière trame `LIVE · n s`, ambre `SILENCE` au-delà de 6 s ou `COUPÉE`), repérage RF permanent (« RF · veille » sans mesure, compteur d’appareils BLE sinon) et statut IMU compact (ambre « IMU · Posez la Sonde » maintenu 2 s). La même pastille LIVE/SILENCE sert la Station et la Sonde USB-OTG (`SONDE · USB-OTG`).
5. Vue Diagnostic, cartes : scope radar, toujours présent, avec état explicite ; « Capteurs Sonde » ; « Capteurs actifs » et « Diagnostic USB-OTG » en Vue Sonde USB-OTG ; « Balayage RF (BLE + Wi-Fi) », avec ses commandes en Vue Sonde USB-OTG et ses seuls bilans en Station Série (jamais en Démo ni en rejeu de scénario).
6. Panneaux ouverts par-dessus la vue, sur le même flux : « Source & connexion », « Historique des alertes » et « Messagerie » (absente en Démo).
7. Bandeau d’une nouvelle consigne du QG, sur le téléphone seulement : posé en haut de l’écran, au-dessus des deux vues et des panneaux (voir « Messagerie tactique LoRa »).

Nous limitons la largeur du contenu à 1 180 px et celle du scope à 780 px. Le bouton « Réécouter » reste visible ; il est indisponible sans audio et active aussi le son si nécessaire.

## Scope radar

Nous dessinons un demi-cercle gradué de 0 à 6 m, des repères fins, un grain de poussière très léger et déterministe, traversé par un faisceau cyan. Le faisceau est une animation de lecture, pas une mesure d’orientation : il ne tourne qu’avec une distance reçue (`dist_cm` non nul) et disparaît en animations réduites. Le LD2420 ne mesure qu’une distance radiale : aucune couche ne place une cible à gauche ou à droite.

- **Profil des portes (Démo / Rejeu)** : les 16 portes sont des tranches de distance, pas des angles. Nous les traçons sous le scope en barres alignées de 0 (proche) à 15 (lointaine), hauteur proportionnelle à l’énergie brute 0–65 535 ; une porte sans mesure reste neutre. Les Trames d’alerte ne transportant pas les portes, le profil est absent en Série et en USB-OTG.
- **Ondes concentriques** (Démo et Série) : des ondes « goutte d’eau » partent de la Sonde, purement radiales. Leur couleur et leur cadence suivent le verdict affiché : émeraude lente pour « Rien détecté », grise lente sans conclusion possible, ambre pour un indice, rouge rapide et épaisse uniquement pour une alerte `confirmed`. Une légende sous le scope coche l’état courant.
- **Arc d’équidistance** (Démo, Série et USB-OTG) : nous traçons l’arc complet à la distance reçue, arrondie au demi-mètre (« ~2,5 m »), estompé sans indice ni alerte (« Écho non confirmé »), ainsi qu’une onde marquée à réception d’un choc piézo (`flags & 0x08`) ; la valeur piézo s’affiche sous le scope. Nous ne fabriquons pas de portes absentes du flux Série.
- **Radar sans signal** : dès `flags & 0x04`, nous masquons la distance et le réticule, arrêtons le balayage et affichons « RADAR SANS SIGNAL » en ambre.
- **Attente / distance absente** : nous conservons la grille et affichons un libellé explicite ; jamais de panneau vide.
- **Distance supérieure à 6 m** : nous affichons « au-delà de 6 m », gardons la valeur reçue dans « Capteurs Sonde » et ne plaçons pas de faux réticule à 6 m.

## Décision honnête et annonces

Nous n’affichons pas `confidence_pct`, la **confiance du classifieur** : ce n’est pas une probabilité calibrée de présence. La carte « Décision » donne un verdict daté et son motif, par exemple « Alerte confirmée », « Indice à vérifier », « Posez la Sonde » ou « Rien détecté (portée d’environ 1 m) ». Une alerte confirmée reste une décision du système à vérifier sur le terrain.

En Série, la Vue Diagnostic affiche sous le scope l’**analyse temporelle** publiée par la Station (`type: "assessment"`, toutes les 2 s, fenêtre 30 s) : frappes régulières (~3 s, en ambre), tendance de distance (cm/s, signe moins typographique), part du temps en présence confirmée et compteur BLE avec son pic par Sonde sur 30 s. Le bloc disparaît si la liaison est muette ou si l’évaluation date de plus de 10 s. Ce sont des indicateurs, jamais une certitude. La carte « Décision » n’en reprend que les frappes régulières. Une absence de signal n’affiche jamais « Rien détecté ».

La carte « Annonce créole » affiche la dernière annonce et précise si son alerte est en cours ou passée. Sa couleur rouge dépend de l’alerte `confirmed` associée à son identifiant, jamais de sa seule existence ; une annonce dépassée (retour au calme, liaison muette) passe en gris. Son coupé, « Activer le son » ressort en cyan et « Réactiver le son et réécouter » reste un geste explicite. Nous conservons les quatre MP3 locaux : `static.mp3`, `dynamic.mp3`, `structural_knock.mp3`, `unknown.mp3`.

## Messagerie tactique LoRa

La Vue Opérateur porte le dernier message reçu et les envois en un geste ; « Messagerie LoRa » ouvre les cartes complètes décrites ci-dessous.

En Vue Sonde (APK USB-OTG), la carte « Message au QG (LoRa) » propose quatre messages en un geste (`Victime localisée`, `Besoin médical`, `Accès bloqué`, `Zone sécurisée`), un champ court borné à 48 octets UTF-8 (compteur `n/48`) et un bouton `Envoyer`. Un envoi écrit `MSG:<texte>` + LF sur le port USB ouvert, puis bloque les envois 3 s (« Patientez »). Le retour « Transmis à la Sonde » (cyan) signifie seulement que la Sonde a reçu la ligne : elle l’émet deux fois en LoRa, sans accusé de réception radio. Port fermé ou écriture en échec : message ambre, boutons désactivés.

En tête de cette carte, au-dessus des messages en un geste, nous affichons les consignes du QG recopiées par la Sonde (trame `FE 4E` sur l’USB-OTG) : fil compact des 3 plus récentes, badge émeraude `QG`, heure de lecture, texte ; sans consigne, « Aucune consigne du QG · écoute LoRa active. ». Une répétition radio (même `msg_seq` en moins de 5 s) n’apparaît qu’une fois. Le fil tient en 375 × 812 sans débordement.

Sur le téléphone, une nouvelle consigne ouvre aussi un bandeau émeraude en haut de l’écran : « Nouvelle consigne du QG · heure », puis le texte entier. Il couvre l’en-tête et la ligne d’état sans rien déplacer, et laisse la décision visible. Le téléphone vibre trois fois, sans permission Android. Le bandeau se ferme par la croix, d’un glissement ou seul après 15 s ; ce délai ne court que si l’application est affichée. Si plusieurs consignes attendent, il montre la dernière et leur nombre (« 3 nouvelles consignes du QG »). Une répétition radio ne l’ouvre pas une seconde fois. Chaque consigne reste dans la messagerie.

Côté QG, la carte « Messages terrain (LoRa) » liste les deux sens (`type: "operator_message"`, champ `direction`), du plus récent au plus ancien. Chaque ligne porte une étiquette de sens : cyan `SONDE › QG` (heure de réception, `Sonde <node_id>`, RSSI/SNR de la Passerelle, texte) ou émeraude `QG › SONDE` (heure d’écriture, « Toutes les Sondes », note « Transmis à la Passerelle · sans AR radio »). Le badge `n REÇU(S)` ne compte que les messages venus du terrain. Les 5 plus récents sont visibles, « Afficher les n messages » déplie les 20 conservés par la Station (rejoués à la connexion, dans l’ordre). Le plus récent est une région accessible ; le rouge reste réservé aux alertes confirmées.

En Station Série uniquement (jamais en Démo ni en rejeu de scénario), un bloc d’envoi compact bordé d’émeraude précède le fil : étiquette `QG › SONDE`, quatre consignes en un geste (`Reçu, renforts en route`, `Restez en position`, `Évacuez la zone`, `Confirmez la position`), champ « Consigne courte » borné à 48 octets UTF-8 (compteur `n/48`) et bouton `Envoyer à la Sonde`, puis 3 s de blocage (« Patientez »). L’envoi part en WebSocket (`send_operator_message`) ; la Station écrit `MSG:<texte>` + LF sur le port USB de la Passerelle, qui émet la trame `FE 4E` deux fois (700 ms d’écart). Le retour émeraude « Transmis à la Passerelle · sans AR radio » ne prouve pas la réception par la Sonde. Station coupée (« Station injoignable · envoi impossible. »), Passerelle non ouverte (« Passerelle déconnectée · envoi impossible. ») ou refus de la Station (« Message non transmis · <raison>. ») : message ambre, boutons désactivés si la Station ou la Passerelle est absente. Pendant un balayage RF, la consigne est perdue sans que rien ne le signale au QG : attendre le bilan.

## Balayage RF à la demande (BLE + Wi-Fi)

Le balayage se lance depuis le téléphone branché à la Sonde. En Vue Sonde, la carte « Balayage RF (BLE + Wi-Fi) » porte un badge d’état : cyan `EN COURS`, gris `PAUSE`, ambre `ÉCHEC`, `PRÊT` ou `INDISPONIBLE`. Elle propose deux commandes en un geste, « Scan rapide (12 s) » (canaux 1/6/11) et « Scan complet (20 s) » (11 canaux). Au QG, elle ne montre que les bilans reçus. Une ligne d’aide rappelle dans les deux cas qu’aucune adresse MAC n’est conservée.

- **Vue Sonde (USB-OTG).** Le bouton écrit `SCAN_RF:FAST` ou `SCAN_RF:FULL` + LF sur le port. Port fermé ou écriture en échec : message ambre, boutons désactivés.
- **QG (Station Série).** Ni badge ni bouton. La ligne d’aide dit d’où vient le bilan : « Lancé depuis le Moto, le téléphone branché à la Sonde ; le bilan arrive ici par LoRa. »
- **Pendant le balayage.** Sur le téléphone, la carte affiche « Balayage RF en cours · capteurs en veille… · ~n s » avec une barre de progression. Les deux boutons et les envois de la messagerie tactique y sont bloqués, car la Sonde n’écoute plus la LoRa ; un message ambre l’explique dans le compositeur. Rien n’avertit le QG. Sans bilan 15 s après la durée estimée, un échec ambre explicite remplace la progression. Après un bilan, « Nouveau balayage possible dans n s » couvre l’anti-rafale de 10 s.
- **Dernier bilan.** L’en-tête donne l’heure, les canaux, la durée, l’origine (`Moto`), la Sonde et, côté QG, le lien LoRa (RSSI/SNR). Viennent ensuite deux tuiles appareils, « BLE » et « Wi-Fi (clients) ». Chacune porte un compte en grand, un badge cyan « Proches (−68 dBm et plus) · n » (le signe « ≥ » est absent de NotoSans) (ou « Aucun appareil proche ») et « Signal max · −58 dBm » avec le signe moins typographique. Une tuile distincte et sobre, « Points d’accès / Hotspots », porte la mention « Infrastructure · jamais comptée comme appareil ». À partir de 560 px, les tuiles sont côte à côte ; en dessous, elles s’empilent.
- **Dégradation.** Wi-Fi indisponible, BLE indisponible ou balayage partiel donnent un bandeau ambre (« Wi-Fi indisponible · bilan BLE seul », « Balayage interrompu · résultat partiel ») et « Non mesuré » dans la tuile concernée. Le rouge reste réservé aux alertes confirmées.
- **Historique.** « Bilans précédents (n) » se replie par défaut et conserve les 10 derniers bilans. Chaque ligne est compacte et un bilan partiel y est étiqueté « incomplet ». Un même `scan_seq` reçu deux fois en moins de 20 s n’apparaît qu’une fois.
- **Honnêteté.** Une note permanente rappelle que l’indicateur est probabiliste : une adresse aléatoire peut compter plusieurs fois et un téléphone muet n’est pas compté. Ce n’est jamais une preuve de présence humaine.

La carte tient sans débordement en 375 × 812 et en 1440 × 900.

## Source, mesures brutes et historique

« Source & connexion » regroupe la sélection Démo/Station/Sonde USB-OTG (selon la plateforme), l’URL WebSocket, les scénarios et le statut de connexion/reconnexion. La Vue Diagnostic porte le diagnostic USB (trames valides, octets reçus/écartés, première `seq` du port, reculs seq/uptime) et la carte « Capteurs Sonde » (`dist_cm`, `piezo_shock`, IMU, `ble_count`, `node_id`, `seq`, `flags`). Liaison muette ou coupée : ses dernières valeurs sont estompées et datées (« PÉRIMÉES · il y a n s »). L’IMU non validée n’est pas présentée comme une preuve de mouvement.

« Historique des alertes » affiche toutes les alertes conservées par le flux existant, avec date, heure à la seconde, état, classification et annonce associée. Ce flux conserve au maximum 30 alertes ; nous n’inventons ni historique persistant ni événements absents du contrat.

## Invariants de fonctionnement

`app/lib/feed.dart` reste la seule source d’état ; il assemble les modules de `app/lib/feed/` (sources, annonces, messagerie, balayage RF, capteurs). Les accès de plateforme passent par `app/lib/platform/` en imports conditionnels : `package:web` et `<audio>` dans le navigateur (`*_web.dart`), `usb_serial` 0.6.0 (DTR/RTS bas, 115200 8N1) et `MediaPlayer` natif dans l’APK Android. Le même `app/` compile pour la Station Web (zéro CDN, zéro `dart:io`) et pour l’APK release `armeabi-v7a` sans permission Internet. L’APK garde l’écran allumé tant que l’application est affichée. La Démo ne démarre que sur un geste, jamais en repli d’une liaison coupée ; la ligne d’état affiche alors « Démonstration · données rejouées ». Les ressources CanvasKit, la police et les annonces restent locales.

## Vérification locale (PowerShell)

Depuis la racine du dépôt :

```powershell
.\scripts\verify.ps1 -Scope app -BuildWeb            # analyze, audit d'isolation, tests VM, build Web zéro CDN
.\scripts\verify.ps1 -Scope app -BuildApk            # + APK release armeabi-v7a, audit permissions/ABI/MP3
python -m http.server 8080 --directory app/build/web
```

Les tests Dart tournent sur la VM (`flutter test`) grâce aux doublures de `app/test/support/` : contrat commun, décodeur 24 octets, bilan RF `FE 4F`, bandeau de consigne, bascule du son, analyse temporelle, Démo ↔ Station, USB-OTG (canaux Android simulés), bascule entre les deux vues, absence de débordement et Vue Opérateur sans défilement à 375 × 812.
