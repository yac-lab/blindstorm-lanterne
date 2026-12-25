import 'package:flutter/material.dart';

import 'decision_panel.dart';
import 'display_state.dart';
import 'feed.dart';
import 'operator_panel.dart';
import 'tactical.dart';

/// Vue Opérateur : ce qu’il faut pour agir, sans rien de technique. La ligne
/// d’état est affichée au-dessus, avec la barre commune aux deux vues.
///
/// Dans l’ordre de lecture : décision, annonce créole, dernières alertes,
/// messages rapides. Chaque bloc garde sa hauteur quel que soit l’état : à
/// 375 × 812, tout tient sans défiler et rien ne se déplace.
class OperatorView extends StatelessWidget {
  const OperatorView({
    required this.feed,
    required this.link,
    required this.onHistory,
    required this.onMessages,
    this.wide = false,
    this.scale = 1,
    super.key,
  });
  final BlindStormFeed feed;
  final LinkMonitor link;
  final VoidCallback onHistory;
  final VoidCallback onMessages;

  /// Deux colonnes : décision et alertes à gauche, annonce et messages à droite.
  final bool wide;

  /// Agrandissement des textes sur grand écran.
  final double scale;

  @override
  Widget build(BuildContext context) {
    // Sur grand écran, la décision grandit encore plus que le reste.
    final decision = DecisionPanel(
      feed: feed,
      link: link,
      scale: scale > 1 ? 1.5 : 1,
    );
    final voice = VoicePanel(feed: feed, link: link, scale: scale);
    final alerts = RecentAlerts(
      feed: feed,
      now: link.now,
      onHistory: onHistory,
      scale: scale,
    );
    // Messagerie avec une Sonde USB-OTG ou une Station en Série, gardée pendant
    // une coupure. Sans Sonde ni Passerelle, la démonstration prend sa place.
    final last =
        feed.probeSelected ||
            feed.stationSelected &&
                (feed.serialMode || feed.operatorMessages.isNotEmpty)
        ? QuickMessages(
            feed: feed,
            onOpen: onMessages,
            count: wide ? 3 : 1,
            scale: scale,
          )
        : feed.demoOffered || feed.demoActive
        ? DemoPanel(feed: feed)
        : null;
    if (!wide) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          decision,
          const SizedBox(height: 8),
          voice,
          const SizedBox(height: 8),
          alerts,
          if (last != null) ...[const SizedBox(height: 8), last],
        ],
      );
    }
    // Deux colonnes de même hauteur : la décision et les messages occupent la
    // place que laissent les autres cartes.
    Widget column(List<Widget> children) => Expanded(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: children,
      ),
    );
    return IntrinsicHeight(
      child: Row(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          column([
            Expanded(child: decision),
            const SizedBox(height: 16),
            alerts,
          ]),
          const SizedBox(width: 16),
          column([
            if (last == null)
              Expanded(child: voice)
            else ...[
              voice,
              const SizedBox(height: 16),
              Expanded(child: last),
            ],
          ]),
        ],
      ),
    );
  }
}

/// Annonce en créole haïtien et commandes du son.
class VoicePanel extends StatelessWidget {
  const VoicePanel({
    required this.feed,
    required this.link,
    this.scale = 1,
    super.key,
  });
  final BlindStormFeed feed;
  final LinkMonitor link;
  final double scale;

  @override
  Widget build(BuildContext context) {
    final voice = feed.voice;
    // L’annonce reste d’actualité tant que son alerte est à l’écran.
    final active = voice != null && link.decision.verdict == Verdict.alert;
    final confirmed = feed.alerts.any(
      (entry) => entry.id == voice?.id && entry.reading.state == 'confirmed',
    );
    final color = !active
        ? muted
        : confirmed
        ? alertRed
        : amber;
    final measuring = feed.sourceState == SourceState.ready && !link.stale;
    final sound = feed.soundEnabled;
    final (note, noteColor) = feed.soundMessage != null
        ? (feed.soundMessage!, amber)
        : voice == null
        ? (sound ? 'aucune reçue' : 'son coupé', muted)
        : active
        ? (sound ? 'alerte en cours' : 'alerte en cours · son coupé', color)
        : measuring
        ? ('précédente · plus d’alerte en cours', muted)
        : ('précédente · état actuel inconnu', muted);
    // Sans espacement de lettres : la plus longue annonce tient en deux lignes
    // dès 360 px de large.
    final text = TextStyle(
      fontSize: 15 * scale,
      height: 1.35,
      letterSpacing: 0,
    );
    return Surface(
      edge: active ? color : null,
      padding: EdgeInsets.symmetric(
        horizontal: 12 * scale,
        vertical: 10 * scale,
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        mainAxisAlignment: MainAxisAlignment.spaceBetween,
        children: [
          Row(
            children: [
              Icon(Icons.campaign_outlined, color: color, size: 18),
              const SizedBox(width: 8),
              const SectionTitle('Annonce créole'),
              const SizedBox(width: 10),
              Expanded(
                child: Align(
                  alignment: Alignment.centerRight,
                  child: FitLine(
                    note,
                    style: TextStyle(color: noteColor, fontSize: 12),
                  ),
                ),
              ),
            ],
          ),
          const SizedBox(height: 4),
          Stack(
            children: [
              // Deux lignes réservées : la carte ne grandit pas à la première
              // annonce.
              ExcludeSemantics(child: Text('\n', style: text)),
              Semantics(
                liveRegion: true,
                child: Text(
                  voice?.text ?? 'En attente d’une alerte confirmée',
                  style: text.copyWith(
                    color: voice == null || active
                        ? color
                        : ink.withValues(alpha: .7),
                  ),
                ),
              ),
            ],
          ),
          SizedBox(height: scale > 1 ? 12 : 6),
          Row(
            children: [
              Expanded(
                child: _action(
                  // Réécouter son coupé est un geste explicite : il réactive
                  // le son puis relit l’annonce.
                  onPressed: voice == null || !voice.hasAudio
                      ? null
                      : sound
                      ? feed.playVoice
                      : () async {
                          await feed.enableSound(replay: false);
                          await feed.playVoice();
                        },
                  icon: Icons.play_circle_outline,
                  label: sound || voice == null
                      ? 'Réécouter'
                      : scale > 1
                      ? 'Réactiver le son et réécouter'
                      : 'Réactiver le son\net réécouter',
                ),
              ),
              const SizedBox(width: 8),
              Expanded(
                child: _action(
                  // Couper arrête la lecture, vide la file d’annonces et bloque
                  // toute lecture automatique jusqu’à la réactivation.
                  onPressed: sound
                      ? feed.disableSound
                      : () => feed.enableSound(replay: active),
                  icon: sound
                      ? Icons.volume_up_outlined
                      : Icons.volume_off_outlined,
                  label: sound ? 'Couper le son' : 'Activer le son',
                  // L’appel à l’action reste évident tant que le son est coupé.
                  accent: !sound,
                ),
              ),
            ],
          ),
        ],
      ),
    );
  }

  Widget _action({
    required VoidCallback? onPressed,
    required IconData icon,
    required String label,
    bool accent = false,
  }) => OutlinedButton(
    onPressed: onPressed,
    style: OutlinedButton.styleFrom(
      padding: const EdgeInsets.symmetric(horizontal: 8),
      side: BorderSide(color: accent ? cyan : border),
    ),
    child: FittedBox(
      fit: BoxFit.scaleDown,
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Icon(icon, size: 18),
          const SizedBox(width: 6),
          Text(label, style: TextStyle(fontSize: 13 * scale, height: 1.25)),
        ],
      ),
    ),
  );
}

/// Style d’une entrée de l’historique.
(String, Color, IconData) alertStyle(AlertEntry entry) => verdictStyle(
  entry.reading.state == 'confirmed' ? Verdict.alert : Verdict.hint,
);

/// Les trois dernières alertes, toujours visibles ; toucher la carte ouvre
/// l’historique complet.
class RecentAlerts extends StatelessWidget {
  const RecentAlerts({
    required this.feed,
    required this.now,
    required this.onHistory,
    this.scale = 1,
    super.key,
  });
  final BlindStormFeed feed;
  final DateTime now;
  final VoidCallback onHistory;
  final double scale;

  static const count = 3;

  @override
  Widget build(BuildContext context) {
    final alerts = feed.alerts;
    return Surface(
      padding: EdgeInsets.zero,
      child: Material(
        type: MaterialType.transparency,
        child: InkWell(
          borderRadius: BorderRadius.circular(8),
          onTap: alerts.isEmpty ? null : onHistory,
          child: Padding(
            padding: EdgeInsets.symmetric(
              horizontal: 12 * scale,
              vertical: 10 * scale,
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Row(
                  children: [
                    const Expanded(child: SectionTitle('Dernières alertes')),
                    if (alerts.isNotEmpty)
                      PanelLink('Historique (${alerts.length})'),
                  ],
                ),
                const SizedBox(height: 4),
                // Trois lignes réservées : une nouvelle alerte ne déplace rien.
                for (var i = 0; i < count; i++)
                  Padding(
                    padding: EdgeInsets.only(top: 3 * scale),
                    child: i < alerts.length
                        ? _row(alerts[i], latest: i == 0)
                        : FitLine(
                            alerts.isEmpty && i == 0
                                ? 'Aucune alerte reçue'
                                : ' ',
                            style: TextStyle(
                              color: muted,
                              fontSize: 13 * scale,
                            ),
                          ),
                  ),
              ],
            ),
          ),
        ),
      ),
    );
  }

  Widget _row(AlertEntry entry, {required bool latest}) {
    final (state, color, icon) = alertStyle(entry);
    final time = momentText(entry.time, now);
    return Semantics(
      label: '$state, $time, ${entry.reading.label}',
      excludeSemantics: true,
      child: Row(
        children: [
          Icon(icon, color: color, size: 14 * scale),
          const SizedBox(width: 6),
          Expanded(
            child: FitLine(
              time,
              suffix: ' · ${entry.reading.label}',
              style: TextStyle(
                color: latest ? ink : ink.withValues(alpha: .75),
                fontSize: 13 * scale,
                fontWeight: latest ? FontWeight.w600 : FontWeight.w400,
              ),
            ),
          ),
        ],
      ),
    );
  }
}

/// Historique complet des alertes conservées par le flux.
class AlertJournal extends StatelessWidget {
  const AlertJournal({required this.feed, super.key});
  final BlindStormFeed feed;

  @override
  Widget build(BuildContext context) => Surface(
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        const Text(
          'Toutes les alertes conservées par le flux · 30 maximum',
          style: TextStyle(color: muted, fontSize: 12),
        ),
        if (feed.alerts.isEmpty)
          const Padding(
            padding: EdgeInsets.symmetric(vertical: 16),
            child: Text('Aucune alerte reçue.'),
          ),
        for (final entry in feed.alerts) ...[
          const Divider(height: 24, color: border),
          Wrap(
            spacing: 12,
            runSpacing: 6,
            alignment: WrapAlignment.spaceBetween,
            children: [
              Text(
                alertStyle(entry).$1,
                style: TextStyle(color: alertStyle(entry).$2),
              ),
              Text(
                formatTimestamp(entry.time),
                style: const TextStyle(color: muted, fontSize: 12),
              ),
            ],
          ),
          const SizedBox(height: 6),
          Text(entry.reading.label),
          if (entry.voiceText != null)
            Text(entry.voiceText!, style: const TextStyle(color: muted)),
        ],
      ],
    ),
  );
}

/// Démonstration, lancée sur un geste explicite uniquement.
class DemoPanel extends StatelessWidget {
  const DemoPanel({required this.feed, super.key});
  final BlindStormFeed feed;

  @override
  Widget build(BuildContext context) => Surface(
    padding: const EdgeInsets.all(12),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        const SectionTitle('Démonstration'),
        const SizedBox(height: 4),
        const Text(
          'Captures radar enregistrées, sans Sonde.',
          style: TextStyle(color: muted, fontSize: 12),
        ),
        const SizedBox(height: 8),
        OutlinedButton.icon(
          onPressed: feed.demoActive ? feed.stopDemo : feed.useDemo,
          icon: Icon(feed.demoActive ? Icons.stop : Icons.slideshow, size: 18),
          label: Text(
            feed.demoActive
                ? 'Arrêter la démonstration'
                : 'Lancer la démonstration',
          ),
        ),
      ],
    ),
  );
}
