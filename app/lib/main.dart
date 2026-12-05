import 'package:flutter/material.dart';
import 'package:flutter_localizations/flutter_localizations.dart';

import 'feed.dart';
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

  void _syncLink() => link.update(feed.reading, live: feed.stationActive);

  /// Liaison active mais muette : l’état reçu n’est plus actuel.
  bool get _stale => link.stale;

  /// Lecture affichable comme actuelle (masquée quand la liaison est muette).
  Reading? get _current => _stale ? null : feed.reading;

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
          LiveBadge(
            label: feed.stationActive
                ? (feed.serialMode ? 'STATION · SÉRIE' : 'STATION · REJEU')
                : 'DÉMO · REJEU LOCAL',
            reading: feed.reading,
            link: link,
          ),
          ImuIndicator(reading: feed.reading, stale: _stale),
          OutlinedButton.icon(
            onPressed: feed.soundEnabled && feed.soundMessage == null
                ? null
                : feed.enableSound,
            // Nous rendons l’appel à l’action évident tant que le son est coupé.
            style: feed.soundEnabled && feed.soundMessage == null
                ? null
                : OutlinedButton.styleFrom(side: const BorderSide(color: cyan)),
            icon: Icon(
              feed.soundEnabled
                  ? Icons.volume_up_outlined
                  : Icons.volume_off_outlined,
              size: 18,
            ),
            label: Text(
              feed.soundEnabled && feed.soundMessage == null
                  ? 'Son activé'
                  : 'Activer le son',
            ),
          ),
        ],
      ),
    ],
  );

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
                        : distance == null
                        ? 'Distance non reçue'
                        : 'Distance reçue · ${(distance / 100).toStringAsFixed(2)} m${distance > 600 ? ' · hors échelle' : ''}',
                    style: TextStyle(color: lost || stale ? amber : ink),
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
              Text(
                feed.serialMode
                    ? 'Arc d’équidistance · aucune direction mesurée'
                    : 'Énergie brute · 0–65 535 · aucune direction mesurée',
                style: const TextStyle(color: muted, fontSize: 12),
              ),
            ],
          ),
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
          Text(
            text,
            style: TextStyle(
              color: active ? color : muted,
              fontSize: 12,
              fontWeight: active ? FontWeight.w700 : FontWeight.w400,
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
        item('Suspect · vibration forte', amber),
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
          const SectionTitle('Décision & probabilité'),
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
                ? 'Aucune trame depuis ${link.age!.inSeconds} s${previous == null ? '' : ' · dernier état reçu : ${detection(previous).$1.toLowerCase()}'}. Vérifier la Passerelle, l’antenne et l’alimentation de la Sonde.'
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
            reading == null ? '—' : '${reading.confidence} %',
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
    final current = _current;
    final active = voice != null && current != null && current.state != 'idle';
    final color = !active
        ? muted
        : confirmed
        ? alertRed
        : amber;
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
              voice?.text ?? 'Aucune annonce reçue.',
              style: TextStyle(
                color: voice == null || active
                    ? color
                    : ink.withValues(alpha: .7),
                fontSize: 19,
                height: 1.5,
              ),
            ),
          ),
          const SizedBox(height: 12),
          Text(
            voice == null || active
                ? 'Dernière annonce reçue · indépendante de l’état courant'
                : 'Annonce précédente · la situation actuelle n’est plus en alerte',
            style: const TextStyle(color: muted, fontSize: 12),
          ),
          const SizedBox(height: 12),
          Align(
            alignment: Alignment.centerLeft,
            child: TextButton.icon(
              onPressed: voice?.audioUrl == null
                  ? null
                  : feed.soundEnabled
                  ? feed.playVoice
                  : feed.enableSound,
              icon: const Icon(Icons.play_circle_outline, size: 18),
              label: const Text('Réécouter l’annonce'),
            ),
          ),
          if (feed.soundMessage case final message?)
            Text(message, style: const TextStyle(color: amber)),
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
            selected: !feed.stationSelected,
            onSelected: (_) => feed.useDemo(),
          ),
          ChoiceChip(
            label: const Text('Station locale'),
            selected: feed.stationSelected,
            onSelected: (_) => feed.connect(url.text),
          ),
        ],
      ),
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
      const SizedBox(height: 16),
      InputDecorator(
        decoration: const InputDecoration(labelText: 'Scénario'),
        child: DropdownButtonHideUnderline(
          child: DropdownButton<Scenario>(
            isExpanded: true,
            isDense: true,
            value: feed.scenario,
            disabledHint: const Text('Passerelle · Série'),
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
      Text(
        feed.connecting
            ? 'WebSocket · connexion en cours…'
            : feed.stationActive
            ? 'WebSocket · Station connectée'
            : feed.reconnecting
            ? 'WebSocket · reconnexion automatique · rejeu local actif'
            : 'WebSocket · déconnecté · Démo autonome',
        style: const TextStyle(color: muted),
      ),
    ],
  );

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
              'Repérage RF · ble_count',
              reading?.bleCount?.toString() ?? '—',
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
              link.lossPct == null
                  ? '—'
                  : '${link.lossPct!.toStringAsFixed(1)} %',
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
              '${detection(entry.reading).$1} · ${entry.reading.confidence} %',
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
