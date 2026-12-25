import 'package:flutter/material.dart';

import 'display_state.dart';
import 'feed.dart';
import 'tactical.dart';

/// Textes de la carte « Décision » selon la source, la liaison et les mesures.
///
/// « Rien détecté » n’a qu’un seul chemin : la liaison est vivante, la Sonde
/// est immobile, son radar répond, aucun capteur n’est coupé, et elle conclut.
@immutable
class DecisionView {
  const DecisionView._(
    this.title,
    this.qualifier,
    this.what,
    this.why, {
    required this.color,
    required this.icon,
    this.at,
    this.distance,
    this.knocks,
  });

  factory DecisionView.of(BlindStormFeed feed, LinkMonitor link) {
    final last = link.lastReadingAt;
    final unknown = last == null
        ? 'Aucune mesure : état réel inconnu'
        : 'État réel inconnu depuis ${momentText(last, link.now)}';
    final usb = feed.probeSelected;
    switch (feed.sourceState) {
      case SourceState.none:
        final (what, why) = !feed.probeSupported
            ? (
                'Station non connectée',
                'Touchez « Source » en haut, puis « Station locale ».',
              )
            : feed.probeDevices.isEmpty
            ? (
                'Sonde non branchée',
                'Branchez la Sonde en USB-OTG : la lecture démarre seule.',
              )
            : (
                'Sonde branchée, port fermé',
                'Touchez « Source » en haut, puis « Sonde USB-OTG ».',
              );
        return DecisionView._(
          'Aucune source',
          'rien n’est mesuré',
          what,
          feed.message ?? why,
          color: muted,
          icon: Icons.power_off_outlined,
        );
      case SourceState.connecting:
        return DecisionView._(
          usb ? 'Ouverture du port' : 'Connexion en cours',
          usb ? 'Sonde USB-OTG' : 'Station locale',
          'Aucune mesure pour l’instant',
          usb
              ? feed.message ?? 'Acceptez l’autorisation Android.'
              : 'Vérifiez que la Station est lancée sur ce PC.',
          color: muted,
          icon: usb ? Icons.usb : Icons.sync,
        );
      case SourceState.stationLost:
        return DecisionView._(
          'Station injoignable',
          'reconnexion automatique',
          unknown,
          'Vérifiez que la Station est lancée sur ce PC.',
          color: amber,
          icon: Icons.link_off,
        );
      case SourceState.gatewayLost:
        return DecisionView._(
          'Passerelle absente',
          'reconnexion automatique',
          unknown,
          'Vérifiez le câble USB de la Passerelle sur ce PC.',
          color: amber,
          icon: Icons.usb_off,
        );
      case SourceState.probeClosed:
        return DecisionView._(
          feed.probeDevices.isEmpty ? 'Sonde débranchée' : 'Port USB fermé',
          'lecture arrêtée',
          unknown,
          feed.message ?? 'Branchez la Sonde : la lecture démarre seule.',
          color: amber,
          icon: Icons.usb_off,
        );
      case SourceState.ready:
        break;
    }
    if (link.stale) {
      return DecisionView._(
        'Sonde muette',
        'depuis ${durationText(link.age!)}',
        unknown,
        usb
            ? 'Vérifiez le câble USB-OTG et l’alimentation de la Sonde.'
            : 'Vérifiez l’alimentation de la Sonde, son antenne et la Passerelle.',
        color: amber,
        icon: Icons.link_off,
      );
    }
    if (feed.reading == null) {
      return DecisionView._(
        feed.replaying ? 'Rejeu en attente' : 'Sonde en attente',
        'aucune Trame reçue',
        'Aucune mesure pour l’instant',
        feed.replaying
            ? feed.message ?? 'Captures radar enregistrées, sans Sonde.'
            : usb
            ? 'Port ouvert : la première mesure arrive sous quelques secondes.'
            : 'Vérifiez que la Sonde est alimentée et à portée radio.',
        color: muted,
        icon: Icons.sensors_outlined,
      );
    }
    return DecisionView._measured(feed, link);
  }

  factory DecisionView._measured(BlindStormFeed feed, LinkMonitor link) {
    final decision = link.decision;
    final (title, color, icon) = verdictStyle(decision.verdict);
    final knock = decision.classification == 'structural_knock';
    final seconds = decision.age.inSeconds;
    final at = link.now.subtract(decision.age);
    final distance = decision.distanceCm;
    final detected =
        decision.verdict == Verdict.alert || decision.verdict == Verdict.hint;
    DecisionView view(String qualifier, String what, String why) =>
        DecisionView._(
          title,
          qualifier,
          what,
          why,
          color: color,
          icon: icon,
          at: at,
          distance: !detected || knock || distance == null
              ? null
              : distance > ScopeLayers.rangeCm
              ? 'au-delà de 6 m'
              : 'environ ${halfMetres(distance)}',
          // Une Sonde qui bouge fabrique elle-même des chocs.
          knocks: decision.fault == Verdict.moving
              ? null
              : _regularKnocks(feed.assessment),
        );
    switch (decision.verdict) {
      case Verdict.alert:
        return view(
          decision.held ? 'vue il y a $seconds s' : 'en cours',
          classificationLabel(decision.classification),
          knock
              ? 'Au moins deux coups nets rapprochés.'
              : 'Plusieurs mesures concordantes.',
        );
      case Verdict.hint:
        return view(
          decision.held ? 'vu il y a $seconds s' : 'en cours',
          knock
              ? 'Écoute structurelle · choc à confirmer'
              : 'Présence possible',
          knock
              ? 'Il faut deux coups nets rapprochés pour confirmer.'
              : 'Mesures encore insuffisantes pour confirmer.',
        );
      case Verdict.radarLost:
        return view(
          'aucune conclusion possible',
          'Le capteur radar ne répond plus',
          'Vérifiez son câblage. Seule l’Écoute structurelle peut encore alerter.',
        );
      case Verdict.moving:
        return view(
          'aucune conclusion possible',
          'Elle bouge : détection suspendue',
          'Si elle est déjà immobile, son capteur de mouvement ne répond pas.',
        );
      case Verdict.waiting:
        return view(
          'pas encore de conclusion',
          'Premières mesures reçues',
          'La décision s’affiche dès qu’elle est établie.',
        );
      case Verdict.clear:
        final cut = feed.mutedSensors;
        if (cut.isNotEmpty) {
          return DecisionView._(
            'Mesure partielle',
            [for (final sensor in cut) sensor.mutedLabel].join(' · '),
            'Rien détecté par les capteurs actifs',
            'Réactivez tous les capteurs pour pouvoir conclure.',
            color: amber,
            icon: Icons.tune,
            at: at,
          );
        }
        return view(
          '(portée d’environ 1 m)',
          _regularKnocks(feed.assessment) == null
              ? 'Aucun indice dans les mesures en cours'
              : 'Frappes récentes à vérifier',
          'Au-delà, une personne immobile peut passer inaperçue.',
        );
    }
  }

  /// « Frappes régulières » de l’analyse de la Station, avec leur période.
  static String? _regularKnocks(Assessment? assessment) {
    final period = assessment?.knockPeriodS;
    if (assessment == null || !assessment.knockRegular || period == null) {
      return null;
    }
    final digits = (period * 10).round() % 10 == 0 ? 0 : 1;
    return 'Frappes régulières, toutes les ${decimal(period, digits)} s '
        'environ, sur les ${assessment.windowS} dernières secondes.';
  }

  final String title;
  final String qualifier;
  final String what;
  final String why;
  final Color color;
  final IconData icon;

  /// Heure de la mesure qui fonde cet état ; `null` sans mesure actuelle.
  final DateTime? at;

  /// Distance au demi-mètre, pour une présence seulement : le piézo n’en
  /// mesure aucune.
  final String? distance;

  /// Frappes régulières en cours : affichées à la place du motif.
  final String? knocks;
}

/// Carte « Décision » : un état lissé, daté, et son motif en clair.
///
/// Chaque ligne a une place réservée : la hauteur de la carte ne change pas
/// d’un état à l’autre et les blocs placés dessous ne bougent pas.
class DecisionPanel extends StatelessWidget {
  const DecisionPanel({
    required this.feed,
    required this.link,
    this.scale = 1,
    super.key,
  });
  final BlindStormFeed feed;
  final LinkMonitor link;

  /// Agrandissement des textes sur grand écran.
  final double scale;

  @override
  Widget build(BuildContext context) {
    final view = DecisionView.of(feed, link);
    // « Rien détecté » n’est jamais lu à voix haute sans sa portée. L’âge d’une
    // alerte change chaque seconde : il est lisible, mais pas annoncé.
    final ranged = view.qualifier.startsWith('(');
    final at = view.at;
    final distance = view.distance;
    final knocks = view.knocks;
    final why = TextStyle(color: muted, fontSize: 13 * scale, height: 1.35);
    return Surface(
      padding: EdgeInsets.symmetric(
        horizontal: 12 * scale,
        vertical: 10 * scale,
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        mainAxisAlignment: MainAxisAlignment.center,
        children: [
          Row(
            children: [
              Icon(view.icon, color: view.color, size: 32 * scale),
              SizedBox(width: 10 * scale),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Semantics(
                      liveRegion: true,
                      label: ranged
                          ? '${view.title} ${view.qualifier}'
                          : view.title,
                      excludeSemantics: true,
                      child: FitLine(
                        view.title,
                        style: TextStyle(
                          color: view.color,
                          fontSize: 28 * scale,
                          fontWeight: FontWeight.w700,
                          height: 1.25,
                        ),
                      ),
                    ),
                    ExcludeSemantics(
                      excluding: ranged,
                      child: FitLine(
                        view.qualifier,
                        suffix: at == null
                            ? null
                            : ' · ${momentText(at, link.now)}',
                        style: TextStyle(
                          color: view.color,
                          fontSize: 14 * scale,
                        ),
                      ),
                    ),
                  ],
                ),
              ),
            ],
          ),
          SizedBox(height: 6 * scale),
          FitLine(
            view.what,
            suffix: distance == null ? null : ' · $distance',
            style: TextStyle(fontSize: 15 * scale, fontWeight: FontWeight.w600),
          ),
          const SizedBox(height: 2),
          Stack(
            children: [
              // Deux lignes réservées ; un texte agrandi peut en prendre plus.
              ExcludeSemantics(child: Text('\n', style: why)),
              Text(
                knocks ?? view.why,
                style: knocks == null
                    ? why
                    : why.copyWith(color: amber, fontWeight: FontWeight.w600),
              ),
            ],
          ),
          const SizedBox(height: 4),
          FitLine(
            'Indice probabiliste, jamais une certitude : à vérifier sur place.',
            style: TextStyle(color: muted, fontSize: 11 * scale),
          ),
        ],
      ),
    );
  }
}
