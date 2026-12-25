import 'package:flutter/material.dart';

import 'display_state.dart';
import 'feed.dart';
import 'rf_scan_panel.dart';
import 'sensor_mute.dart';
import 'sensor_mute_panel.dart';
import 'status_line.dart';
import 'tactical.dart';

/// Avis technique du flux, sauf ce que la carte « Décision » dit déjà : Station
/// ou Passerelle coupée, port de la Sonde fermé ou en cours d’ouverture.
String? technicalMessage(BlindStormFeed feed) =>
    feed.message == BlindStormFeed.stationLostMessage ||
        feed.message == BlindStormFeed.gatewayLostMessage ||
        (feed.probeSelected && !feed.probeOpen)
    ? null
    : feed.message;

/// Avis en ambre, annoncé aux lecteurs d’écran.
class NoticeLine extends StatelessWidget {
  const NoticeLine(this.text, {super.key});
  final String text;

  @override
  Widget build(BuildContext context) => Semantics(
    liveRegion: true,
    child: Row(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        const Padding(
          padding: EdgeInsets.only(top: 2),
          child: Icon(Icons.warning_amber_rounded, color: amber, size: 18),
        ),
        const SizedBox(width: 10),
        Expanded(
          child: Text(text, style: const TextStyle(color: amber)),
        ),
      ],
    ),
  );
}

/// Vue Diagnostic : tout ce qui sert à comprendre ou régler la Sonde, sur le
/// même flux que la Vue Opérateur.
class DiagnosticView extends StatelessWidget {
  const DiagnosticView({
    required this.feed,
    required this.link,
    this.wide = false,
    this.journal = true,
    super.key,
  });
  final BlindStormFeed feed;
  final LinkMonitor link;

  /// Deux colonnes : scope à gauche, capteurs et réglages à droite.
  final bool wide;

  /// Avis « Disque plein » en toutes lettres, inutile quand la ligne d’état le
  /// donne déjà.
  final bool journal;

  /// Liaison coupée : mot affiché à la place de « LIVE ».
  bool get _cut => switch (feed.sourceState) {
    SourceState.stationLost ||
    SourceState.gatewayLost ||
    SourceState.probeClosed => true,
    _ => false,
  };

  /// Lecture affichable comme actuelle (masquée quand la liaison est muette).
  Reading? get _current => link.stale ? null : feed.reading;

  String get _sourceLabel => feed.probeSelected
      ? 'SONDE · USB-OTG'
      : feed.stationSelected
      ? (feed.serialMode
            ? 'STATION · SÉRIE'
            : feed.replaying
            ? 'STATION · REJEU'
            : 'STATION')
      : feed.demoActive
      ? 'DÉMO · REJEU LOCAL'
      : 'AUCUNE SOURCE';

  @override
  Widget build(BuildContext context) {
    final gap = SizedBox(height: wide ? 16 : 8);
    final details = [
      _sensors(),
      // Masquage logiciel des capteurs : Sonde USB-OTG seulement.
      if (feed.sensorMuteAvailable) SensorMutePanel(feed: feed),
      if (feed.probeSelected) _usbDiagnostics(),
      // Balayage RF passif à la demande (BLE + Wi-Fi) : Sonde USB-OTG et
      // Station en Série ; absent en Démo.
      if (feed.rfScanAvailable || feed.rfScans.isNotEmpty)
        RfScanPanel(feed: feed),
    ];
    final column = Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        for (final (index, card) in details.indexed) ...[
          if (index > 0) gap,
          card,
        ],
      ],
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Wrap(
          spacing: 8,
          runSpacing: 8,
          children: [
            LiveBadge(
              label: _sourceLabel,
              reading: feed.reading,
              link: link,
              fault: _cut ? 'COUPÉE' : null,
            ),
            _rfBadge(_current?.bleCount),
            ImuIndicator(reading: feed.reading, stale: link.stale || _cut),
          ],
        ),
        gap,
        if (wide)
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Expanded(child: _radar()),
              const SizedBox(width: 16),
              Expanded(child: column),
            ],
          )
        else ...[
          _radar(),
          gap,
          column,
        ],
        const SizedBox(height: 16),
        const Text(
          'Équipe Lanterne · Écoute structurelle & présence',
          style: TextStyle(color: muted, fontSize: 12),
          textAlign: TextAlign.center,
        ),
      ],
    );
  }

  Widget _rfBadge(int? count) => StatusBadge(
    count == null
        ? 'RF · veille'
        : 'RF · $count appareil${count > 1 ? 's' : ''} BLE',
    color: count == null || count == 0 ? muted : cyan,
  );

  Widget _radar() {
    final reading = _current;
    final lost = reading?.radarLost == true;
    var decision = link.decision;
    if (decision.verdict == Verdict.clear && feed.mutedSensors.isNotEmpty) {
      // Un capteur est coupé : ni ondes vertes ni « Rien détecté ».
      decision = Decision(Verdict.waiting, distanceCm: decision.distanceCm);
    }
    final distance = reading == null || lost ? null : decision.distanceCm;
    final detected =
        decision.verdict == Verdict.alert || decision.verdict == Verdict.hint;
    final status = _cut
        ? 'LIAISON COUPÉE'
        : link.stale
        ? 'SONDE MUETTE'
        : lost
        ? 'RADAR SANS SIGNAL'
        : reading == null
        ? 'EN ATTENTE DE TÉLÉMÉTRIE'
        : feed.probeSelected
        ? 'MESURE SONDE · USB-OTG'
        : feed.serialMode
        ? 'MESURE SÉRIE'
        : 'CAPTURE REJOUÉE · 16 PORTES';
    // Une ligne par information : la longueur d’une valeur ne déplace rien.
    final measures = [
      Text(
        reading == null
            ? 'Aucune mesure en cours'
            : distance == null
            ? (lost ? 'Distance indisponible' : 'Aucune distance mesurée')
            : '${detected ? 'Distance' : 'Écho non confirmé'} · ${distance > ScopeLayers.rangeCm ? 'au-delà de 6 m' : 'environ ${halfMetres(distance)}'}',
        style: TextStyle(
          color: lost
              ? amber
              : distance != null && detected
              ? ink
              : muted,
        ),
      ),
      if (feed.serialMode)
        Text(
          'Piézo · ${reading?.piezoShock ?? '—'}',
          style: const TextStyle(color: muted),
        ),
      const Text(
        'Arc d’équidistance · aucune direction mesurée',
        style: TextStyle(color: muted, fontSize: 12),
      ),
    ];
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Wrap(
            alignment: WrapAlignment.spaceBetween,
            crossAxisAlignment: WrapCrossAlignment.center,
            spacing: 12,
            runSpacing: 8,
            children: [
              const SectionTitle('Scope radar'),
              StatusBadge(
                status,
                color: _cut || link.stale || lost
                    ? amber
                    : reading == null
                    ? muted
                    : cyan,
              ),
            ],
          ),
          RadarScope(
            reading: reading,
            decision: decision,
            serialMode: feed.serialMode,
          ),
          for (final measure in measures)
            Padding(padding: const EdgeInsets.only(bottom: 4), child: measure),
          // Les Trames d’alerte ne transportent pas les portes : profil en
          // Démo et en rejeu Station uniquement.
          if (feed.replaying) ...[
            const SizedBox(height: 14),
            GateProfile(gates: reading?.gates),
          ],
          const SizedBox(height: 10),
          _rippleLegend(
            reading == null || lost ? Verdict.waiting : decision.verdict,
          ),
          // Analyse temporelle de la Station (Série), masquée si périmée.
          if (link.stale ? null : feed.assessment case final assessment?) ...[
            const SizedBox(height: 16),
            AssessmentSummary(assessment: assessment),
          ],
          for (final notice in [
            technicalMessage(feed),
            if (journal) journalNotice(feed),
          ])
            if (notice != null) ...[
              const SizedBox(height: 12),
              NoticeLine(notice),
            ],
        ],
      ),
    );
  }

  /// Légende des ondes : l’état affiché est coché, sans dépendre uniquement de
  /// la couleur. La graisse ne change pas, donc la largeur non plus.
  Widget _rippleLegend(Verdict current) {
    Widget item(Verdict verdict) {
      final (text, color, _) = verdictStyle(verdict);
      final active = verdict == current;
      return Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Icon(
            active ? Icons.radio_button_checked : Icons.circle_outlined,
            color: color,
            size: 12,
          ),
          const SizedBox(width: 6),
          Flexible(
            child: Text(
              text,
              style: TextStyle(color: active ? color : muted, fontSize: 12),
            ),
          ),
        ],
      );
    }

    return Wrap(
      spacing: 16,
      runSpacing: 6,
      crossAxisAlignment: WrapCrossAlignment.center,
      children: [
        const Text('Ondes', style: TextStyle(color: muted, fontSize: 12)),
        item(Verdict.clear),
        item(Verdict.hint),
        item(Verdict.alert),
      ],
    );
  }

  /// Diagnostic du décodeur 24 octets côté téléphone.
  Widget _usbDiagnostics() {
    final decoder = feed.probeDecoder;
    final regressions = feed.probeRegressions;
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const SectionTitle('Diagnostic USB-OTG'),
          const SizedBox(height: 16),
          Wrap(
            spacing: 28,
            runSpacing: 20,
            children: [
              Metric('Trames valides', '${decoder.validFrames}'),
              Metric(
                'Octets reçus · écartés',
                '${feed.probeBytes} · ${decoder.discardedBytes}',
              ),
              Metric('Candidats invalides', '${decoder.invalidCandidates}'),
              Metric(
                'Première seq du port',
                feed.probeFirstSeq?.toString() ?? '—',
              ),
              Metric('Reculs seq / uptime', '$regressions'),
            ],
          ),
          const SizedBox(height: 12),
          Text(
            regressions > 0
                ? 'Recul de seq ou d’uptime : redémarrage possible de la Sonde.'
                : feed.probeContinuity
                ? 'Continuité seq / uptime vérifiée pour cette Sonde.'
                : 'Continuité : en attente de deux trames de la même Sonde.',
            style: TextStyle(
              color: regressions > 0 ? amber : muted,
              fontSize: 12,
            ),
          ),
        ],
      ),
    );
  }

  /// Valeurs brutes de la dernière Trame. Liaison muette ou coupée : dernières
  /// valeurs reçues, estompées et datées, jamais présentées comme actuelles.
  Widget _sensors() {
    final reading = link.lastReading;
    final at = link.lastReadingAt;
    final current = _current != null;
    final flags = reading?.flags;
    final imu = reading?.imuStable;
    String value(Object? raw, [String unit = '']) =>
        raw == null ? '—' : '$raw$unit';
    // Un capteur coupé en logiciel transmet une valeur neutre, pas une mesure.
    Widget metric(String label, String value, [ProbeSensor? sensor]) =>
        current && sensor != null && feed.isSensorMuted(sensor)
        ? Metric(label, 'coupé', color: amber)
        : Metric(label, value);
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Wrap(
            alignment: WrapAlignment.spaceBetween,
            crossAxisAlignment: WrapCrossAlignment.center,
            spacing: 12,
            runSpacing: 8,
            children: [
              const SectionTitle('Capteurs Sonde'),
              reading == null || at == null
                  ? const StatusBadge('AUCUNE MESURE', color: muted)
                  : feed.replaying
                  ? const StatusBadge('REJOUÉES', color: cyan)
                  : current
                  ? const StatusBadge('ACTUELLES', color: emerald)
                  : StatusBadge(
                      'PÉRIMÉES · il y a ${durationText(link.now.difference(at))}',
                      color: amber,
                    ),
            ],
          ),
          const SizedBox(height: 8),
          Text(
            current && feed.replaying
                ? 'Valeurs de la capture rejouée.'
                : current || at == null
                ? 'Valeurs brutes de la dernière Trame.'
                : 'Dernières valeurs reçues, à ${momentText(at, link.now)} : '
                      'état actuel inconnu.',
            style: TextStyle(
              color: current || at == null ? muted : amber,
              fontSize: 12,
            ),
          ),
          const SizedBox(height: 14),
          Opacity(
            key: const ValueKey('sensor-values'),
            opacity: current || reading == null ? 1 : .45,
            child: Wrap(
              spacing: 28,
              runSpacing: 20,
              children: [
                metric(
                  'Radar · dist_cm',
                  value(reading?.distance, ' cm'),
                  ProbeSensor.radar,
                ),
                metric(
                  'Piézo · piezo_shock',
                  value(reading?.piezoShock),
                  ProbeSensor.piezo,
                ),
                metric(
                  'IMU',
                  imu == null
                      ? 'Indisponible'
                      : imu
                      ? 'Stable'
                      : 'Instable / non validée',
                  ProbeSensor.imu,
                ),
                metric('BLE · ble_count', value(reading?.bleCount)),
                metric('Sonde · node_id', value(reading?.nodeId)),
                metric('Séquence · seq', value(reading?.seq)),
                metric(
                  'Indicateurs · flags',
                  flags == null
                      ? '—'
                      : '0x${flags.toRadixString(16).padLeft(2, '0')}',
                ),
                metric(
                  'Trames manquantes · seq',
                  link.lossPct == null ? '—' : '${decimal(link.lossPct!, 1)} %',
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}
