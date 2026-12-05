# BlindStorm — Poste de commandement tactique

Nous, Équipe Lanterne, fixons ici la spécification de la vue de présentation et de sa télémétrie avancée. Nous privilégions une lecture immédiate, sobre, inspirée des instruments d’aviation et des interfaces analytiques sombres.

## Palette verrouillée

| Usage | Couleur |
| :--- | :--- |
| Fond | `#090B10` |
| Cartes | `#11151E` |
| Bordures | `#1F2736` |
| Faisceau radar et accent technique | Cyan glacé `#38BDF8` |
| Zone calme | Émeraude `#10B981` |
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

1. En-tête compact : logo, titre, badge de source effective Démo/Station (voyant émeraude pulsant à chaque trame et âge de la dernière trame `LIVE · n s` lorsque la Station est connectée, ambre `SILENCE` au-delà de 6 s), statut IMU compact (ambre « Mouvement sonde · filtrage IMU » maintenu 2 s) et bouton « Activer le son ».
2. Scope radar central, toujours présent, avec état explicite.
3. Carte « Décision & probabilité » et bandeau vocal créole haïtien. À partir de 900 px, ces deux cartes sont côte à côte ; en dessous, elles se suivent.
4. Panneau « Télémétrie avancée », fermé par défaut.

Nous limitons la largeur du contenu à 1 180 px et celle du scope à 780 px. Le bouton « Réécouter l’annonce » reste visible ; il est indisponible sans audio et active aussi le son si nécessaire.

## Scope radar

Nous dessinons un demi-cercle gradué de 0 à 6 m, des repères fins, un grain de poussière très léger et déterministe, traversé par un faisceau cyan. Le faisceau est une animation de lecture, pas une mesure d’orientation.

- **Démo / Rejeu** : nous affichons les 16 portes numérotées de 0 à 15 le long de l’arc. Leur intensité et leur taille suivent l’énergie brute, bornée à 0–65 535. Une porte sans mesure reste neutre. La disposition est schématique et ne représente aucun azimut.
- **Ondes concentriques** (Démo et Série) : des ondes « goutte d’eau » partent de la Sonde, purement radiales. Leur couleur et leur cadence suivent la gravité : émeraude lente en veille, ambre pour une présence suspectée ou un choc piézo au-dessus du seuil (`flags & 0x08`), rouge rapide et épaisse uniquement pour une alerte `confirmed`. Une légende sous le scope souligne la gravité courante.
- **Série** : nous traçons l’arc d’équidistance complet à la distance reçue (le LD2420 ne mesure aucun angle), étiqueté en mètres, ainsi qu’une onde marquée à réception d’un choc piézo positif ; la valeur piézo s’affiche sous le scope. Nous ne fabriquons pas de portes absentes du flux Série.
- **Radar sans signal** : dès `flags & 0x04`, nous masquons la distance et le réticule, arrêtons le balayage et affichons « RADAR SANS SIGNAL » en ambre.
- **Attente / distance absente** : nous conservons la grille et affichons un libellé explicite ; jamais de panneau vide.
- **Distance supérieure à 6 m** : nous conservons la valeur reçue dans le texte, signalons le dépassement et ne plaçons pas de faux réticule à 6 m.

## Décision honnête et annonces

Nous présentons `confidence_pct` comme une **confiance du classifieur**, pas comme une probabilité calibrée de présence. Une alerte confirmée reste une décision du système à vérifier sur le terrain. Une absence de signal ne signifie jamais une zone calme.

Le bandeau affiche la dernière annonce créole et indique qu’elle est indépendante de l’état courant. Sa couleur rouge dépend de l’alerte `confirmed` associée à son identifiant, jamais de sa seule existence. Nous conservons les quatre MP3 locaux : `static.mp3`, `dynamic.mp3`, `structural_knock.mp3`, `unknown.mp3`.

## Télémétrie avancée

Nous regroupons la sélection Démo/Station, l’URL WebSocket, les scénarios, le statut de connexion/reconnexion, la carte Capteurs Sonde (`piezo_shock`, `ble_count`, IMU, `node_id`, `seq`, `flags`) et le journal. L’IMU non validée n’est pas présentée comme une preuve de mouvement.

Nous affichons toutes les alertes conservées par le flux existant, avec date, heure à la seconde, état, confiance, classification et annonce associée. Ce flux conserve au maximum 30 alertes ; nous n’inventons ni historique persistant ni événements absents du contrat.

## Invariants de fonctionnement

Nous ne modifions pas `app/lib/feed.dart` : WebSocket, reconnexion, Mode Démo Autonome, scénarios et lecture audio restent inchangés. Lors du repli local, le badge indique Démo et un message visible signale que les données affichées sont rejouées. Les ressources CanvasKit, la police et les annonces restent locales.

## Vérification locale (PowerShell)

Depuis la racine de la branche `feat/ui-pro-bento` :

```powershell
Set-Location app
flutter pub get
dart format --output=none --set-exit-if-changed lib/main.dart lib/tactical.dart test/tactical_test.dart
flutter analyze
flutter test --platform chrome
flutter build web --release --no-web-resources-cdn
python -m http.server 8080 --directory build/web
```

Nous ouvrons ensuite `http://localhost:8080` : contrôler la vue à 375 px puis sur desktop, les scénarios, l’activation du son et la réécoute. Avec une Station locale déjà démarrée, sélectionner Station dans le panneau avancé et vérifier distance, perte radar, choc piézo et repli Démo après déconnexion. Pour le contrôle hors ligne, nous servons toujours les fichiers locaux et coupons seulement l’accès Internet ; le fonctionnement après fermeture de la page sans service HTTP local n’est pas promis.
