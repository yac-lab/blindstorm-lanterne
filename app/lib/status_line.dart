import 'package:flutter/material.dart';

import 'decision_panel.dart';
import 'feed.dart';
import 'tactical.dart';

/// Avis complet quand la Station n’enregistre plus la session sur son disque.
String? journalNotice(BlindStormFeed feed) =>
    switch (feed.stationJournalError) {
      null => null,
      final reason =>
        'Enregistrement de la session arrêté · $reason. '
            'Mesures et alertes continuent.',
    };

/// Première ligne des deux vues : état de la liaison et de la Sonde, en clair,
/// et avis « Disque plein » de la Station. Sa hauteur ne dépend pas de l’état.
class StatusLine extends StatelessWidget {
  const StatusLine({
    required this.feed,
    required this.link,
    this.full = false,
    super.key,
  });
  final BlindStormFeed feed;
  final LinkMonitor link;

  /// Avis « Disque plein » en toutes lettres, au lieu de sa seule raison.
  final bool full;

  /// « Sonde reliée » exige une Sonde réelle, immobile, dont tous les capteurs
  /// répondent. L’état vient des mesures, pas de la décision : une alerte
  /// encore à l’écran ne cache pas une Sonde qui bouge.
  static (String, Color) describe(BlindStormFeed feed, LinkMonitor link) {
    final ready = feed.sourceState == SourceState.ready;
    if (ready && link.stale) {
      return ('Sonde muette depuis ${durationText(link.age!)}', amber);
    }
    if (ready && feed.replaying) {
      return (
        '${feed.demoActive ? 'Démonstration' : 'Rejeu Station'} · données rejouées',
        cyan,
      );
    }
    if (!ready || feed.reading == null) {
      final view = DecisionView.of(feed, link);
      return (view.title, view.color);
    }
    if (link.decision.fault case final fault?) {
      final (text, color, _) = verdictStyle(fault);
      return (text, color);
    }
    if (feed.mutedSensors.isNotEmpty) {
      final cut = [for (final sensor in feed.mutedSensors) sensor.mutedLabel];
      return ('${cut.join(' · ')} · mesure partielle', amber);
    }
    return ('Sonde reliée', emerald);
  }

  @override
  Widget build(BuildContext context) {
    final (text, color) = describe(feed, link);
    final notice = journalNotice(feed);
    return Surface(
      padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 7),
      edge: color == amber ? amber.withValues(alpha: .6) : null,
      child: Row(
        children: [
          PulseDot(
            color: color,
            reading: feed.reading,
            live: link.live && !link.stale,
          ),
          const SizedBox(width: 8),
          Expanded(
            flex: 3,
            child: Semantics(
              liveRegion: true,
              // La durée du silence change chaque seconde : lisible, mais pas
              // annoncée.
              label: text.startsWith('Sonde muette') ? 'Sonde muette' : text,
              excludeSemantics: true,
              child: FitLine(
                text,
                style: TextStyle(
                  color: color,
                  fontSize: 14,
                  fontWeight: FontWeight.w600,
                ),
              ),
            ),
          ),
          if (notice != null)
            Expanded(
              flex: full ? 5 : 2,
              child: Tooltip(
                message: notice,
                triggerMode: TooltipTriggerMode.tap,
                excludeFromSemantics: true,
                child: Semantics(
                  liveRegion: true,
                  label: notice,
                  excludeSemantics: true,
                  child: Row(
                    mainAxisAlignment: MainAxisAlignment.end,
                    children: [
                      const Icon(
                        Icons.sd_card_alert_outlined,
                        color: amber,
                        size: 16,
                      ),
                      const SizedBox(width: 4),
                      Flexible(
                        child: FitLine(
                          full ? notice : feed.stationJournalError!,
                          style: const TextStyle(
                            color: amber,
                            fontSize: 12,
                            fontWeight: FontWeight.w600,
                          ),
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            ),
        ],
      ),
    );
  }
}
