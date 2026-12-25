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
  });

  factory DecisionView.of(BlindStormFeed feed, LinkMonitor link) {
    const unknown = 'Aucune mesure : état réel inconnu';
    final usb = feed.probeSelected;
    switch (feed.sourceState) {
      case SourceState.none:
        final (what, why) = !feed.probeSupported
            ? (
                'Station non connectée',
                'Choisissez « Station locale » dans « Télémétrie avancée ».',
              )
            : feed.probeDevices.isEmpty
            ? (
                'Sonde non branchée',
                'Branchez la Sonde en USB-OTG : la lecture démarre seule.',
              )
            : (
                'Sonde branchée, port fermé',
                'Choisissez « Sonde USB-OTG » dans « Télémétrie avancée ».',
              );
        return DecisionView._(
          'Aucune source',
          'rien n’est mesuré',
          what,
          why,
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
        return const DecisionView._(
          'Station injoignable',
          'reconnexion automatique',
          unknown,
          'Vérifiez que la Station est lancée sur ce PC.',
          color: amber,
          icon: Icons.link_off,
        );
      case SourceState.gatewayLost:
        return const DecisionView._(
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
        'depuis ${link.age!.inSeconds} s',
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
            ? 'Captures radar enregistrées, sans Sonde.'
            : usb
            ? 'Port ouvert : la première mesure arrive sous quelques secondes.'
            : 'Vérifiez que la Sonde est alimentée et à portée radio.',
        color: muted,
        icon: Icons.sensors_outlined,
      );
    }
    return DecisionView._measured(feed, link.decision);
  }

  factory DecisionView._measured(BlindStormFeed feed, Decision decision) {
    final (title, color, icon) = verdictStyle(decision.verdict);
    final knock = decision.classification == 'structural_knock';
    final seconds = decision.age.inSeconds;
    DecisionView view(String qualifier, String what, String why) =>
        DecisionView._(title, qualifier, what, why, color: color, icon: icon);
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
          );
        }
        return view(
          '(portée d’environ 1 m)',
          'Aucun indice dans les mesures en cours',
          'Au-delà, une personne immobile peut passer inaperçue.',
        );
    }
  }

  final String title;
  final String qualifier;
  final String what;
  final String why;
  final Color color;
  final IconData icon;
}

/// Carte « Décision », première chose lue : un état lissé, son motif en clair
/// et la dernière alerte reçue, conservée même quand la liaison est coupée.
///
/// Chaque ligne a une place réservée : la hauteur de la carte ne change pas
/// d’un état à l’autre et le scope, placé dessous, ne bouge pas.
class DecisionPanel extends StatelessWidget {
  const DecisionPanel({required this.feed, required this.link, super.key});
  final BlindStormFeed feed;
  final LinkMonitor link;

  @override
  Widget build(BuildContext context) {
    final view = DecisionView.of(feed, link);
    // « Rien détecté » n’est jamais lu à voix haute sans sa portée. L’âge d’une
    // alerte change chaque seconde : il est lisible, mais pas annoncé.
    final ranged = view.qualifier.startsWith('(');
    const why = TextStyle(color: muted, fontSize: 13, height: 1.45);
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              const Expanded(child: SectionTitle('Décision')),
              if (feed.replaying)
                const StatusBadge('DONNÉES REJOUÉES', color: cyan),
            ],
          ),
          const SizedBox(height: 14),
          Row(
            children: [
              Icon(view.icon, color: view.color, size: 32),
              const SizedBox(width: 12),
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
                      child: _line(
                        view.title,
                        TextStyle(
                          color: view.color,
                          fontSize: 25,
                          fontWeight: FontWeight.w700,
                        ),
                      ),
                    ),
                    ExcludeSemantics(
                      excluding: ranged,
                      child: _line(
                        view.qualifier,
                        TextStyle(color: view.color, fontSize: 15),
                      ),
                    ),
                  ],
                ),
              ),
            ],
          ),
          const SizedBox(height: 14),
          _line(
            view.what,
            const TextStyle(fontSize: 15, fontWeight: FontWeight.w600),
          ),
          const SizedBox(height: 2),
          Stack(
            children: [
              // Deux lignes réservées ; un texte agrandi peut en prendre plus.
              const ExcludeSemantics(child: Text('\n', style: why)),
              Text(view.why, style: why),
            ],
          ),
          const Divider(height: 25, color: border),
          _lastAlert(),
          const SizedBox(height: 12),
          const Text(
            'Indice probabiliste, jamais une certitude : à vérifier sur le terrain.',
            style: TextStyle(color: muted, fontSize: 12, height: 1.45),
          ),
          if (feed.demoOffered || feed.demoActive) ...[
            const SizedBox(height: 14),
            OutlinedButton.icon(
              onPressed: feed.demoActive ? feed.stopDemo : feed.useDemo,
              icon: Icon(
                feed.demoActive ? Icons.stop : Icons.slideshow,
                size: 18,
              ),
              label: Text(
                feed.demoActive
                    ? 'Arrêter la démonstration'
                    : 'Lancer la démonstration',
              ),
            ),
          ],
        ],
      ),
    );
  }

  /// Texte sur une seule ligne, réduit plutôt que replié s’il est trop large,
  /// sans changer la hauteur occupée.
  static Widget _line(String text, TextStyle style) => Stack(
    alignment: Alignment.centerLeft,
    children: [
      ExcludeSemantics(child: Text(' ', style: style)),
      FittedBox(
        fit: BoxFit.scaleDown,
        alignment: Alignment.centerLeft,
        child: Text(text, style: style),
      ),
    ],
  );

  Widget _lastAlert() {
    final count = feed.alerts.length;
    final last = feed.alerts.firstOrNull;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          count == 0
              ? 'Dernière alerte'
              : 'Dernière alerte · $count au journal',
          style: const TextStyle(color: muted, fontSize: 12),
        ),
        const SizedBox(height: 2),
        Text(
          last == null
              ? 'Aucune alerte reçue'
              : '${_when(last.time)} · ${last.reading.label}',
          maxLines: 1,
          overflow: TextOverflow.ellipsis,
          style: TextStyle(color: last == null ? muted : ink, fontSize: 13),
        ),
      ],
    );
  }

  /// Heure seule le jour même, précédée de la date sinon.
  String _when(DateTime time) {
    final at = time.toLocal();
    final now = link.now.toLocal();
    final today =
        at.year == now.year && at.month == now.month && at.day == now.day;
    return today ? clockTime(time) : formatTimestamp(time);
  }
}
