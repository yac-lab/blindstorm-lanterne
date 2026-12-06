import 'package:flutter/material.dart';
import 'package:flutter_localizations/flutter_localizations.dart';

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

  /// L’annonce affichée reste d’actualité : la situation est encore en alerte.
  bool get _voiceActive {
    final current = _current;
    return feed.voice != null && current != null && current.state != 'idle';
  }

  String get _sourceLabel => feed.probeSelected
      ? 'SONDE · USB-OTG'
      : feed.stationActive
      ? (feed.serialMode ? 'STATION · SÉRIE' : 'STATION · REJEU')
      : 'DÉMO · REJEU LOCAL';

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
            return SingleChildScrollView(
              padding: EdgeInsets.all(wide ? 28 : 12),
              child: Center(
                child: ConstrainedBox(
                  constraints: const BoxConstraints(maxWidth: 1180),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      _header(),
                      const SizedBox(height: 16),
                      _radar(),
                      const SizedBox(height: 16),
                      if (wide)
                        // Nous alignons la hauteur des deux cartes (grille bento).
                        IntrinsicHeight(
                          child: Row(
                            crossAxisAlignment: CrossAxisAlignment.stretch,
                            children: [
                              Expanded(child: _decision()),
                              const SizedBox(width: 16),
                              Expanded(child: _voiceBanner()),
                            ],
                          ),
                        )
                      else ...[
                        _decision(),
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
                      // Série) fil des deux sens et envoi. Absente en Démo.
                      if (feed.probeSelected) ...[
                        const SizedBox(height: 16),
                        OperatorComposer(feed: feed),
                      ],
                      if (feed.stationActive &&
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

  Widget _header() => Wrap(
    alignment: WrapAlignment.spaceBetween,
    crossAxisAlignment: WrapCrossAlignment.center,
    spacing: 16,
    runSpacing: 12,
    children: [
      Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Semantics(
            label: 'Logo BlindStorm · Lanterne et radar',
            image: true,
            child: const CustomPaint(
              size: Size(44, 44),
              painter: LogoPainter(),
            ),
          ),
          const SizedBox(width: 12),
          const Flexible(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  'BlindStorm',
                  style: TextStyle(fontSize: 23, fontWeight: FontWeight.w700),
                ),
                Text(
                  'POSTE DE COMMANDEMENT',
                  style: TextStyle(
                    fontSize: 10,
                    color: muted,
                    letterSpacing: 1.3,
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
      Wrap(
        crossAxisAlignment: WrapCrossAlignment.center,
        spacing: 12,
        runSpacing: 8,
        children: [
          LiveBadge(label: _sourceLabel, reading: feed.reading, link: link),
          _rfBadge(_current?.bleCount),
          ImuIndicator(reading: feed.reading, stale: _stale),
          _soundToggle(),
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
      style: on
          ? null
          : OutlinedButton.styleFrom(side: const BorderSide(color: cyan)),
      icon: Icon(
        on ? Icons.volume_up_outlined : Icons.volume_off_outlined,
        size: 18,
      ),
      label: Text(on ? 'Couper le son' : 'Activer le son'),
    );
  }

  Widget _radar() {
    final reading = _current;
    final stale = _stale;
    final lost = reading?.radarLost == true;
    final distance = reading?.distance;
    final status = stale
        ? 'LIAISON SONDE MUETTE'
        : lost
        ? 'RADAR SANS SIGNAL'
        : reading == null
        ? 'EN ATTENTE DE TÉLÉMÉTRIE'
        : feed.probeSelected
        ? 'MESURE SONDE · USB-OTG'
        : feed.serialMode
        ? 'MESURE SÉRIE'
        : 'CAPTURE REJOUÉE · 16 PORTES';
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
              StatusBadge(status, color: lost || stale ? amber : cyan),
            ],
          ),
          RadarScope(reading: reading, serialMode: feed.serialMode),
          Wrap(
            alignment: WrapAlignment.spaceBetween,
            spacing: 16,
            runSpacing: 8,
            children: [
              Wrap(
                spacing: 20,
                runSpacing: 4,
                children: [
                  Text(
                    stale
                        ? 'Distance périmée · aucune trame depuis ${link.age!.inSeconds} s'
                        : lost
                        ? 'Distance indisponible'
                        : distance == null || distance == 0
                        ? 'Aucune cible radar · distance non mesurée'
                        : '${reading?.state == 'idle' ? 'Écho brut · non confirmé' : 'Distance reçue'} · ${decimal(distance / 100, 2)} m${distance > ScopeLayers.rangeCm ? ' · hors échelle' : ''}',
                    style: TextStyle(
                      color: lost || stale
                          ? amber
                          : distance != null && reading?.state == 'idle'
                          ? muted
                          : ink,
                    ),
                  ),
                  if (reading?.piezoShock case final piezo?)
                    Text(
                      'Piézo · $piezo',
                      style: TextStyle(
                        color: rippleTone(reading).$2,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                ],
              ),
              const Text(
                'Arc d’équidistance · aucune direction mesurée',
                style: TextStyle(color: muted, fontSize: 12),
              ),
            ],
          ),
          // Les Trames d’alerte ne transportent pas les portes : profil en
          // Démo et en rejeu Station uniquement.
          if (!feed.serialMode) ...[
            const SizedBox(height: 14),
            GateProfile(gates: reading?.gates),
          ],
          const SizedBox(height: 10),
          _rippleLegend(reading),
          if (_notice() case final notice?) ...[
            const SizedBox(height: 12),
            notice,
          ],
        ],
      ),
    );
  }

  /// Légende des ondes : la gravité courante est soulignée, sans dépendre
  /// uniquement de la couleur.
  Widget _rippleLegend(Reading? reading) {
    final current = reading == null || reading.radarLost
        ? null
        : rippleTone(reading).$2;
    Widget item(String text, Color color) {
      final active = color == current;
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
              style: TextStyle(
                color: active ? color : muted,
                fontSize: 12,
                fontWeight: active ? FontWeight.w700 : FontWeight.w400,
              ),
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
        item('Veille · vibration faible', emerald),
        item('Suspect · présence ou vibration forte', amber),
        item('Alerte confirmée', alertRed),
      ],
    );
  }

  /// Nous regroupons repli Démo et message technique dans un seul avis ambre.
  Widget? _notice() {
    final fallback = feed.stationSelected && !feed.stationActive;
    final message = feed.message;
    if (!fallback && message == null) return null;
    return Semantics(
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
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  fallback
                      ? 'Station indisponible · données de démonstration affichées'
                      : message!,
                  style: const TextStyle(color: amber),
                ),
                if (fallback && message != null) ...[
                  const SizedBox(height: 2),
                  Text(
                    message,
                    style: const TextStyle(color: muted, fontSize: 12),
                  ),
                ],
              ],
            ),
          ),
        ],
      ),
    );
  }

  Widget _decision() {
    final stale = _stale;
    final reading = _current;
    final previous = feed.reading;
    final (state, color, icon) = stale
        ? ('Liaison Sonde perdue', amber, Icons.link_off)
        : detection(reading);
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const SectionTitle('Décision et confiance'),
          const SizedBox(height: 20),
          Semantics(
            liveRegion: true,
            child: Row(
              children: [
                Icon(icon, color: color),
                const SizedBox(width: 10),
                Expanded(
                  child: Text(
                    state,
                    style: TextStyle(
                      color: color,
                      fontSize: 25,
                      fontWeight: FontWeight.w700,
                    ),
                  ),
                ),
              ],
            ),
          ),
          const SizedBox(height: 8),
          Text(
            stale
                ? 'Aucune trame depuis ${link.age!.inSeconds} s${previous == null ? '' : ' · dernier état reçu : ${detection(previous).$1.toLowerCase()}'}. Vérifier ${feed.probeSelected ? 'le câble USB-OTG' : 'la Passerelle, l’antenne'} et l’alimentation de la Sonde.'
                : reading == null
                ? 'En attente des mesures de la Sonde.'
                : reading.radarLost && reading.state == 'idle'
                ? 'Présence indéterminée : signal radar indisponible.'
                : reading.label,
            style: const TextStyle(color: muted),
          ),
          const SizedBox(height: 20),
          Metric(
            'Confiance du classifieur',
            reading == null ? '—' : '${reading.confidence} %',
          ),
          const SizedBox(height: 10),
          ExcludeSemantics(
            child: LinearProgressIndicator(
              value: (reading?.confidence ?? 0).clamp(0, 100) / 100,
              color: color,
              backgroundColor: border,
              minHeight: 3,
            ),
          ),
          // Analyse temporelle de la Station (Série), masquée si périmée.
          if (stale ? null : feed.assessment case final assessment?) ...[
            const SizedBox(height: 16),
            AssessmentSummary(assessment: assessment),
          ],
          const SizedBox(height: 14),
          const Text(
            'Score du modèle, pas une probabilité calibrée de présence ni une certitude. Une confirmation reste à vérifier sur le terrain.',
            style: TextStyle(color: muted, fontSize: 12, height: 1.6),
          ),
        ],
      ),
    );
  }

  Widget _voiceBanner() {
    final voice = feed.voice;
    final confirmed = feed.alerts.any(
      (entry) => entry.id == voice?.id && entry.reading.state == 'confirmed',
    );
    // Nous ne colorons l’annonce que si la situation reste en alerte.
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
          if (voice != null) ...[
            const SizedBox(height: 12),
            Text(
              active
                  ? 'Dernière annonce reçue · indépendante de l’état courant'
                  : 'Annonce précédente · la situation actuelle n’est plus en alerte',
              style: const TextStyle(color: muted, fontSize: 12),
            ),
            const SizedBox(height: 12),
            Align(
              alignment: Alignment.centerLeft,
              child: TextButton.icon(
                // Réécouter son coupé est un geste explicite : il réactive le
                // son puis relit l’annonce, même en repli Démo.
                onPressed: !voice.hasAudio
                    ? null
                    : sound
                    ? feed.playVoice
                    : () async {
                        await feed.enableSound(replay: false);
                        await feed.playVoice();
                      },
                icon: const Icon(Icons.play_circle_outline, size: 18),
                label: Text(
                  sound
                      ? 'Réécouter l’annonce'
                      : 'Réactiver le son et réécouter',
                ),
              ),
            ),
          ],
          if (!sound)
            const Text(
              'Son coupé · aucune lecture automatique',
              style: TextStyle(color: muted, fontSize: 12),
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
            selected: !feed.stationSelected && !feed.probeSelected,
            onSelected: (_) => feed.useDemo(),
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
              feed.probeSelected ? 'Sonde · USB-OTG' : 'Passerelle · Série',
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
    if (!feed.stationSupported) return 'Démo autonome · rejeu local';
    return feed.connecting
        ? 'WebSocket · connexion en cours…'
        : feed.stationActive
        ? 'WebSocket · Station connectée'
        : feed.reconnecting
        ? 'WebSocket · reconnexion automatique · rejeu local actif'
        : 'WebSocket · déconnecté · Démo autonome';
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

  Widget _sensors() {
    final reading = feed.reading;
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
              '${detection(entry.reading).$1} · ${entry.reading.confidence} %',
              style: TextStyle(color: detection(entry.reading).$2),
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
}

String formatTimestamp(DateTime time) {
  final local = time.toLocal();
  String two(int value) => value.toString().padLeft(2, '0');
  return '${two(local.day)}/${two(local.month)}/${local.year} · ${two(local.hour)}:${two(local.minute)}:${two(local.second)}';
}
