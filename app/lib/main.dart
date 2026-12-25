import 'dart:math' as math;

import 'package:flutter/material.dart';
import 'package:flutter_localizations/flutter_localizations.dart';

import 'decision_panel.dart';
import 'display_state.dart';
import 'feed.dart';
import 'operator_panel.dart';
import 'platform/probe_link.dart';
import 'rf_scan_panel.dart';
import 'sensor_mute_panel.dart';
import 'tactical.dart';

void main() => runApp(const BlindStorm());

class BlindStorm extends StatelessWidget {
  const BlindStorm({super.key});

  @override
  Widget build(BuildContext context) => MaterialApp(
    title: 'BlindStorm',
    localizationsDelegates: GlobalMaterialLocalizations.delegates,
    supportedLocales: const [Locale('fr')],
    debugShowCheckedModeBanner: false,
    theme: tacticalTheme(),
    home: const Console(),
  );
}

class Console extends StatefulWidget {
  const Console({this.feed, this.link, super.key});
  final BlindStormFeed? feed;

  /// Moniteur de liaison injectable (tests) ; créé par la console sinon.
  final LinkMonitor? link;

  @override
  State<Console> createState() => _ConsoleState();
}

class _ConsoleState extends State<Console> {
  late final BlindStormFeed feed;
  late final LinkMonitor link;
  final url = TextEditingController(text: BlindStormFeed.defaultUrl);

  @override
  void initState() {
    super.initState();
    feed = widget.feed ?? BlindStormFeed();
    link = widget.link ?? LinkMonitor();
    feed.addListener(_syncLink);
    _syncLink();
    feed.start();
  }

  /// Station connectée ou Sonde USB ouverte : même surveillance LIVE/SILENCE.
  void _syncLink() => link.update(feed.reading, live: feed.liveSource);

  /// Liaison active mais muette : l’état reçu n’est plus actuel.
  bool get _stale => link.stale;

  /// Lecture affichable comme actuelle (masquée quand la liaison est muette).
  Reading? get _current => _stale ? null : feed.reading;

  /// L’annonce affichée reste d’actualité : son alerte est encore à l’écran.
  bool get _voiceActive =>
      feed.voice != null && link.decision.verdict == Verdict.alert;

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

  /// Liaison coupée : mot affiché à la place de « LIVE ».
  bool get _cut => switch (feed.sourceState) {
    SourceState.stationLost ||
    SourceState.gatewayLost ||
    SourceState.probeClosed => true,
    _ => false,
  };

  @override
  void dispose() {
    feed.removeListener(_syncLink);
    if (widget.link == null) link.dispose();
    if (widget.feed == null) feed.dispose();
    url.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Scaffold(
    body: SafeArea(
      child: ListenableBuilder(
        listenable: Listenable.merge([feed, link]),
        builder: (context, _) => LayoutBuilder(
          builder: (context, constraints) {
            final wide = constraints.maxWidth >= 900;
            final margin = wide ? 28.0 : 12.0;
            return SingleChildScrollView(
              padding: EdgeInsets.all(margin),
              child: Center(
                child: ConstrainedBox(
                  constraints: const BoxConstraints(maxWidth: 1180),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      _header(
                        math.min(1180, constraints.maxWidth - 2 * margin),
                      ),
                      const SizedBox(height: 16),
                      // La décision d’abord, le scope ensuite.
                      if (wide)
                        // Nous alignons la hauteur des deux cartes (grille bento).
                        IntrinsicHeight(
                          child: Row(
                            crossAxisAlignment: CrossAxisAlignment.stretch,
                            children: [
                              Expanded(
                                child: DecisionPanel(feed: feed, link: link),
                              ),
                              const SizedBox(width: 16),
                              Expanded(child: _voiceBanner()),
                            ],
                          ),
                        )
                      else
                        DecisionPanel(feed: feed, link: link),
                      const SizedBox(height: 16),
                      _radar(wide),
                      if (!wide) ...[
                        const SizedBox(height: 16),
                        _voiceBanner(),
                      ],
                      // Masquage logiciel des capteurs : Vue Sonde USB-OTG
                      // seulement (absent en Démo et via la Station).
                      if (feed.sensorMuteAvailable) ...[
                        const SizedBox(height: 16),
                        SensorMutePanel(feed: feed),
                      ],
                      // Messagerie tactique LoRa bidirectionnelle : côté Sonde
                      // (USB-OTG) saisie et consignes du QG, côté QG (Station en
                      // Série) fil des deux sens et envoi, gardé pendant une
                      // coupure. Absente en Démo.
                      if (feed.probeSelected) ...[
                        const SizedBox(height: 16),
                        OperatorComposer(feed: feed),
                      ],
                      if (feed.stationSelected &&
                          (feed.serialMode ||
                              feed.operatorMessages.isNotEmpty)) ...[
                        const SizedBox(height: 16),
                        FieldMessagesPanel(feed: feed),
                      ],
                      // Balayage RF passif à la demande (BLE + Wi-Fi) : Vue Sonde
                      // USB-OTG et Station en Série ; absent en Démo.
                      if (feed.rfScanAvailable || feed.rfScans.isNotEmpty) ...[
                        const SizedBox(height: 16),
                        RfScanPanel(feed: feed),
                      ],
                      const SizedBox(height: 16),
                      _advanced(),
                      const SizedBox(height: 20),
                      const Text(
                        'Équipe Lanterne · Écoute structurelle & présence',
                        style: TextStyle(color: muted, fontSize: 12),
                        textAlign: TextAlign.center,
                      ),
                    ],
                  ),
                ),
              ),
            );
          },
        ),
      ),
    ),
  );

  /// Rangées fixes, une ligne par badge : un texte plus long (IMU, SILENCE,
  /// pertes) ne déplace jamais la décision placée dessous.
  Widget _header(double width) {
    final live = LiveBadge(
      label: _sourceLabel,
      reading: feed.reading,
      link: link,
      fault: _cut ? 'COUPÉE' : null,
    );
    final rf = _rfBadge(_current?.bleCount);
    final imu = ImuIndicator(reading: feed.reading, stale: _stale || _cut);
    // Texte agrandi : un élément par rangée plutôt que des libellés tronqués.
    final enlarged = MediaQuery.textScalerOf(context).scale(10) > 11;
    final single = width >= 1130 && !enlarged;
    final badges = Row(
      mainAxisAlignment: single
          ? MainAxisAlignment.end
          : MainAxisAlignment.start,
      children: [
        Flexible(flex: 3, child: live),
        const SizedBox(width: 8),
        Flexible(flex: 2, child: rf),
        const SizedBox(width: 8),
        Flexible(flex: 2, child: imu),
      ],
    );
    if (single) {
      return Row(
        children: [
          _brand(),
          const SizedBox(width: 16),
          Expanded(child: badges),
          const SizedBox(width: 12),
          _soundToggle(),
        ],
      );
    }
    final brand = FittedBox(
      fit: BoxFit.scaleDown,
      alignment: Alignment.centerLeft,
      child: _brand(),
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        if (enlarged) ...[
          brand,
          const SizedBox(height: 8),
          _soundToggle(),
        ] else
          Row(
            children: [
              Expanded(child: brand),
              const SizedBox(width: 8),
              _soundToggle(),
            ],
          ),
        const SizedBox(height: 10),
        if (width >= 700 && !enlarged)
          badges
        else ...[
          live,
          const SizedBox(height: 8),
          if (enlarged) ...[
            rf,
            const SizedBox(height: 8),
            imu,
          ] else
            Row(
              children: [
                rf,
                const SizedBox(width: 8),
                Flexible(child: imu),
              ],
            ),
        ],
      ],
    );
  }

  Widget _brand() => Row(
    mainAxisSize: MainAxisSize.min,
    children: [
      Semantics(
        label: 'Logo BlindStorm · Lanterne et radar',
        image: true,
        child: const CustomPaint(size: Size(44, 44), painter: LogoPainter()),
      ),
      const SizedBox(width: 12),
      const Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text(
            'BlindStorm',
            style: TextStyle(fontSize: 23, fontWeight: FontWeight.w700),
          ),
          Text(
            'POSTE DE COMMANDEMENT',
            style: TextStyle(fontSize: 10, color: muted, letterSpacing: 1.3),
          ),
        ],
      ),
    ],
  );

  Widget _rfBadge(int? count) => StatusBadge(
    count == null
        ? 'RF · veille'
        : 'RF · $count appareil${count > 1 ? 's' : ''} BLE',
    color: count == null || count == 0 ? muted : cyan,
  );

  /// Bascule à deux états. Couper arrête la lecture, vide la file d’annonces
  /// et bloque toute lecture automatique jusqu’à la réactivation.
  Widget _soundToggle() {
    final on = feed.soundEnabled;
    return OutlinedButton.icon(
      onPressed: on
          ? feed.disableSound
          : () => feed.enableSound(replay: _voiceActive),
      // Nous rendons l’appel à l’action évident tant que le son est coupé.
      style: OutlinedButton.styleFrom(
        padding: const EdgeInsets.symmetric(horizontal: 14),
        side: BorderSide(color: on ? border : cyan),
      ),
      icon: Icon(
        on ? Icons.volume_up_outlined : Icons.volume_off_outlined,
        size: 18,
      ),
      label: Text(on ? 'Couper le son' : 'Activer le son'),
    );
  }

  Widget _radar(bool wide) {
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
        : _stale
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
            spacing: 12,
            runSpacing: 8,
            children: [
              const SectionTitle('Scope radar'),
              StatusBadge(
                status,
                color: _cut || _stale || lost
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
          if (wide)
            Row(
              children: [
                for (final (index, measure) in measures.indexed)
                  Expanded(
                    child: Align(
                      alignment: index == 0
                          ? Alignment.centerLeft
                          : index == measures.length - 1
                          ? Alignment.centerRight
                          : Alignment.center,
                      child: measure,
                    ),
                  ),
              ],
            )
          else
            for (final measure in measures)
              Padding(
                padding: const EdgeInsets.only(bottom: 4),
                child: measure,
              ),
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
          if (_stale ? null : feed.assessment case final assessment?) ...[
            const SizedBox(height: 16),
            AssessmentSummary(assessment: assessment),
          ],
          for (final notice in _notices) ...[
            const SizedBox(height: 12),
            _notice(notice),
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

  /// Avis techniques, sauf ce que la carte « Décision » dit déjà : Station ou
  /// Passerelle coupée, port de la Sonde fermé ou en cours d’ouverture.
  List<String> get _notices => [
    if (feed.message case final message?
        when message != BlindStormFeed.stationLostMessage &&
            message != BlindStormFeed.gatewayLostMessage &&
            (!feed.probeSelected || feed.probeOpen))
      message,
    if (feed.stationJournalError case final reason?)
      'Enregistrement de la session arrêté · $reason. '
          'Mesures et alertes continuent.',
  ];

  Widget _notice(String text) => Semantics(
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

  Widget _voiceBanner() {
    final voice = feed.voice;
    final confirmed = feed.alerts.any(
      (entry) => entry.id == voice?.id && entry.reading.state == 'confirmed',
    );
    // Nous ne colorons l’annonce que tant que son alerte est à l’écran.
    final active = _voiceActive;
    final color = !active
        ? muted
        : confirmed
        ? alertRed
        : amber;
    final sound = feed.soundEnabled;
    return Surface(
      edge: active ? color : null,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              Icon(Icons.campaign_outlined, color: color, size: 20),
              const SizedBox(width: 10),
              const Expanded(child: SectionTitle('Annonce · créole haïtien')),
            ],
          ),
          const SizedBox(height: 16),
          Semantics(
            liveRegion: true,
            child: Text(
              voice?.text ?? 'En attente d’une alerte confirmée',
              style: TextStyle(
                color: voice == null || active
                    ? color
                    : ink.withValues(alpha: .7),
                fontSize: 19,
                height: 1.5,
              ),
            ),
          ),
          // Lignes et bouton toujours présents : la carte ne s’agrandit pas à la
          // première annonce.
          const SizedBox(height: 12),
          Text(
            voice == null
                ? 'Aucune annonce reçue'
                : active
                ? 'Dernière annonce, indépendante de l’état actuel'
                : _cut || _stale
                ? 'Annonce précédente · état actuel inconnu'
                : 'Annonce précédente · plus d’alerte en cours',
            style: const TextStyle(color: muted, fontSize: 12),
          ),
          const SizedBox(height: 12),
          Align(
            alignment: Alignment.centerLeft,
            child: TextButton.icon(
              // Réécouter son coupé est un geste explicite : il réactive le
              // son puis relit l’annonce.
              onPressed: voice == null || !voice.hasAudio
                  ? null
                  : sound
                  ? feed.playVoice
                  : () async {
                      await feed.enableSound(replay: false);
                      await feed.playVoice();
                    },
              icon: const Icon(Icons.play_circle_outline, size: 18),
              label: Text(
                sound ? 'Réécouter l’annonce' : 'Réactiver le son et réécouter',
              ),
            ),
          ),
          Text(
            sound
                ? 'Son actif · lecture automatique des alertes'
                : 'Son coupé · aucune lecture automatique',
            style: const TextStyle(color: muted, fontSize: 12),
          ),
          if (feed.soundMessage case final message?) ...[
            const SizedBox(height: 4),
            Text(message, style: const TextStyle(color: amber)),
          ],
        ],
      ),
    );
  }

  Widget _advanced() => Surface(
    child: ExpansionTile(
      key: const ValueKey('advanced-telemetry'),
      initiallyExpanded: false,
      tilePadding: EdgeInsets.zero,
      childrenPadding: const EdgeInsets.only(top: 16),
      title: const Text('Télémétrie avancée', style: TextStyle(fontSize: 15)),
      subtitle: const Text(
        'Source · Capteurs Sonde · Journal',
        style: TextStyle(color: muted, fontSize: 12),
      ),
      children: [
        _connection(),
        if (feed.probeSelected) ...[
          const Divider(height: 32, color: border),
          _usbDiagnostics(),
        ],
        const Divider(height: 32, color: border),
        _sensors(),
        const Divider(height: 32, color: border),
        _journal(),
      ],
    ),
  );

  Widget _connection() => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      const SectionTitle('Source & connexion'),
      const SizedBox(height: 12),
      Wrap(
        spacing: 8,
        runSpacing: 8,
        children: [
          ChoiceChip(
            label: const Text('Démo autonome'),
            selected: feed.demoActive,
            onSelected: (on) => on ? feed.useDemo() : feed.stopDemo(),
          ),
          if (feed.stationSupported)
            ChoiceChip(
              label: const Text('Station locale'),
              selected: feed.stationSelected,
              onSelected: (_) => feed.connect(url.text),
            ),
          if (feed.probeSupported)
            ChoiceChip(
              label: const Text('Sonde USB-OTG'),
              selected: feed.probeSelected,
              onSelected: (_) => feed.selectProbe(),
            ),
        ],
      ),
      if (feed.stationSupported && !feed.probeSelected) ...[
        const SizedBox(height: 16),
        TextField(
          controller: url,
          keyboardType: TextInputType.url,
          textInputAction: TextInputAction.go,
          autocorrect: false,
          onSubmitted: feed.connect,
          decoration: InputDecoration(
            labelText: 'URL de la Station',
            suffixIcon: IconButton(
              tooltip: 'Connecter la Station',
              onPressed: () => feed.connect(url.text),
              icon: const Icon(Icons.link),
            ),
          ),
        ),
      ],
      if (feed.probeSelected) ...[const SizedBox(height: 16), _probeControls()],
      const SizedBox(height: 16),
      InputDecorator(
        decoration: const InputDecoration(labelText: 'Scénario'),
        child: DropdownButtonHideUnderline(
          child: DropdownButton<Scenario>(
            isExpanded: true,
            isDense: true,
            value: feed.scenario,
            disabledHint: Text(
              feed.probeSelected
                  ? 'Sonde · USB-OTG'
                  : feed.serialMode
                  ? 'Passerelle · Série'
                  : 'Aucun rejeu en cours',
            ),
            items: [
              for (final scenario in Scenario.values)
                DropdownMenuItem(value: scenario, child: Text(scenario.label)),
            ],
            onChanged: feed.canSelectScenario
                ? (value) {
                    if (value != null) feed.selectScenario(value);
                  }
                : null,
          ),
        ),
      ),
      const SizedBox(height: 12),
      Text(_connectionStatus(), style: const TextStyle(color: muted)),
    ],
  );

  String _connectionStatus() {
    if (feed.probeSelected) {
      return feed.probeBusy
          ? 'USB-OTG · ouverture en cours…'
          : feed.probeOpen
          ? 'USB-OTG · port ouvert · ${ProbeLink.baudRate} bauds 8N1 · DTR/RTS bas'
          : feed.probeDevices.isEmpty
          ? 'USB-OTG · aucune Sonde branchée'
          : 'USB-OTG · port fermé';
    }
    if (feed.demoActive) return 'Démo autonome · rejeu local';
    if (!feed.stationSupported) {
      return feed.probeDevices.isEmpty
          ? 'USB-OTG · aucune Sonde branchée'
          : 'USB-OTG · Sonde à choisir';
    }
    return switch (feed.sourceState) {
      SourceState.connecting => 'WebSocket · connexion en cours…',
      SourceState.stationLost =>
        'WebSocket · Station injoignable · reconnexion automatique',
      SourceState.none => 'WebSocket · déconnecté',
      _ => 'WebSocket · Station connectée',
    };
  }

  /// Recherche, ouverture et fermeture du port de la Sonde (APK Android).
  Widget _probeControls() => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      Wrap(
        spacing: 8,
        runSpacing: 8,
        children: [
          OutlinedButton.icon(
            onPressed: feed.probeBusy
                ? null
                : () => feed.refreshProbes(connect: true),
            icon: const Icon(Icons.usb, size: 18),
            label: const Text('Rechercher USB'),
          ),
          if (feed.probeOpen)
            OutlinedButton.icon(
              onPressed: feed.disconnectProbe,
              icon: const Icon(Icons.usb_off, size: 18),
              label: const Text('Fermer le port'),
            ),
        ],
      ),
      if (!feed.probeOpen)
        for (final device in feed.probeDevices) ...[
          const SizedBox(height: 8),
          OutlinedButton(
            onPressed: feed.probeBusy ? null : () => feed.connectProbe(device),
            child: Text(
              'Ouvrir ${device.name} · USB ${device.usbId}'
              '${device.espressif ? ' · ESP32-S3' : ''}',
              textAlign: TextAlign.center,
            ),
          ),
        ],
    ],
  );

  /// Diagnostic du décodeur 24 octets côté téléphone.
  Widget _usbDiagnostics() {
    final decoder = feed.probeDecoder;
    final regressions = feed.probeRegressions;
    return Column(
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
    );
  }

  /// Valeurs brutes de la dernière Trame, vides dès que la liaison est muette.
  Widget _sensors() {
    final reading = _current;
    final flags = reading?.flags;
    final imu = reading?.imuStable;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        const SectionTitle('Capteurs Sonde'),
        const SizedBox(height: 16),
        Wrap(
          spacing: 28,
          runSpacing: 20,
          children: [
            Metric(
              'Radar · dist_cm',
              reading?.distance == null ? '—' : '${reading!.distance} cm',
            ),
            Metric(
              'Piézo · piezo_shock',
              reading?.piezoShock?.toString() ?? '—',
            ),
            Metric(
              'IMU',
              imu == null
                  ? 'Indisponible'
                  : imu
                  ? 'Stable'
                  : 'Instable / non validée',
            ),
            Metric('Sonde · node_id', reading?.nodeId?.toString() ?? '—'),
            Metric('Séquence · seq', reading?.seq?.toString() ?? '—'),
            Metric(
              'Indicateurs · flags',
              flags == null
                  ? '—'
                  : '0x${flags.toRadixString(16).padLeft(2, '0')}',
            ),
            Metric(
              'Trames manquantes · seq',
              link.lossPct == null ? '—' : '${decimal(link.lossPct!, 1)} %',
            ),
          ],
        ),
      ],
    );
  }

  Widget _journal() => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      const SectionTitle('Journal des événements'),
      const SizedBox(height: 8),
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
              _alertStyle(entry).$1,
              style: TextStyle(color: _alertStyle(entry).$2),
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
  );

  (String, Color, IconData) _alertStyle(AlertEntry entry) => verdictStyle(
    entry.reading.state == 'confirmed' ? Verdict.alert : Verdict.hint,
  );
}
