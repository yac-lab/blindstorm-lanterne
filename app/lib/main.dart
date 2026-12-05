import 'dart:math' as math;

import 'package:flutter/material.dart';
import 'package:flutter_localizations/flutter_localizations.dart';

import 'feed.dart';

const background = Color(0xff0d151c);
const panel = Color(0xff14202a);
const border = Color(0xff334550);
const muted = Color(0xffaabcc9);
const teal = Color(0xff67e7d3);

void main() => runApp(const BlindStorm());

class BlindStorm extends StatelessWidget {
  const BlindStorm({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'BlindStorm',
      localizationsDelegates: GlobalMaterialLocalizations.delegates,
      supportedLocales: const [Locale('fr')],
      debugShowCheckedModeBanner: false,
      theme: ThemeData(
        brightness: Brightness.dark,
        colorScheme: ColorScheme.fromSeed(
          seedColor: teal,
          brightness: Brightness.dark,
          surface: panel,
        ),
        scaffoldBackgroundColor: background,
        fontFamily: 'NotoSans',
        inputDecorationTheme: const InputDecorationTheme(
          border: OutlineInputBorder(),
          isDense: true,
        ),
      ),
      home: const Console(),
    );
  }
}

class Console extends StatefulWidget {
  const Console({super.key});

  @override
  State<Console> createState() => _ConsoleState();
}

class _ConsoleState extends State<Console> {
  final feed = BlindStormFeed();
  final url = TextEditingController(text: BlindStormFeed.defaultUrl);

  @override
  void initState() {
    super.initState();
    feed.start();
  }

  @override
  void dispose() {
    feed.dispose();
    url.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      body: SafeArea(
        child: ListenableBuilder(
          listenable: feed,
          builder: (context, _) {
            return LayoutBuilder(
              builder: (context, constraints) {
                final wide = constraints.maxWidth >= 900;
                final padding = wide ? 32.0 : 14.0;
                return SingleChildScrollView(
                  padding: EdgeInsets.fromLTRB(padding, 24, padding, 36),
                  child: Center(
                    child: ConstrainedBox(
                      constraints: const BoxConstraints(maxWidth: 1180),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          _header(),
                          const SizedBox(height: 18),
                          _voiceBanner(),
                          const SizedBox(height: 18),
                          if (wide)
                            Row(
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: [
                                Expanded(flex: 3, child: _sensorView()),
                                const SizedBox(width: 18),
                                Expanded(flex: 2, child: _detection()),
                              ],
                            )
                          else ...[
                            _detection(),
                            const SizedBox(height: 18),
                            _sensorView(),
                          ],
                          const SizedBox(height: 18),
                          _journal(),
                        ],
                      ),
                    ),
                  ),
                );
              },
            );
          },
        ),
      ),
    );
  }

  Widget _header() {
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Wrap(
            alignment: WrapAlignment.spaceBetween,
            crossAxisAlignment: WrapCrossAlignment.center,
            spacing: 18,
            runSpacing: 16,
            children: [
              Row(
                mainAxisSize: MainAxisSize.min,
                children: [
                  Container(
                    padding: const EdgeInsets.all(12),
                    decoration: BoxDecoration(
                      color: teal.withValues(alpha: .13),
                      borderRadius: BorderRadius.circular(12),
                    ),
                    child: const Icon(Icons.radar, color: teal, size: 30),
                  ),
                  const SizedBox(width: 13),
                  const Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        'BlindStorm',
                        style: TextStyle(
                          fontSize: 27,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                      Text('Équipe Lanterne', style: TextStyle(color: muted)),
                    ],
                  ),
                ],
              ),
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
            ],
          ),
          const SizedBox(height: 18),
          const Divider(height: 1, color: border),
          const SizedBox(height: 16),
          Wrap(
            spacing: 16,
            runSpacing: 14,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: [
              SizedBox(
                width: 320,
                child: TextField(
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
              ),
              SizedBox(
                width: 260,
                child: InputDecorator(
                  decoration: const InputDecoration(labelText: 'Scénario'),
                  child: DropdownButtonHideUnderline(
                    child: DropdownButton<Scenario>(
                      isExpanded: true,
                      isDense: true,
                      value: feed.scenario,
                      disabledHint: const Text('Passerelle USB'),
                      items: [
                        for (final scenario in Scenario.values)
                          DropdownMenuItem(
                            value: scenario,
                            child: Text(scenario.label),
                          ),
                      ],
                      onChanged: feed.canSelectScenario
                          ? (value) {
                              if (value != null) feed.selectScenario(value);
                            }
                          : null,
                    ),
                  ),
                ),
              ),
              SourceMark(
                icon: feed.stationActive ? Icons.link : Icons.replay,
                text: feed.connecting
                    ? 'Connexion à la Station…'
                    : feed.stationActive
                    ? 'Station connectée'
                    : feed.reconnecting
                    ? 'Rejeu local · Station en reconnexion'
                    : 'Rejeu local des captures',
              ),
            ],
          ),
          if (feed.message case final message?) ...[
            const SizedBox(height: 12),
            Semantics(
              liveRegion: true,
              child: Text(message, style: const TextStyle(color: muted)),
            ),
          ],
        ],
      ),
    );
  }

  Widget _voiceBanner() {
    final voice = feed.voice;
    final confirmed = feed.alerts.any(
      (entry) => entry.id == voice?.id && entry.reading.state == 'confirmed',
    );
    final color = confirmed ? alertRed : amber;
    return Surface(
      tint: voice == null ? null : color,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Icon(
                Icons.campaign_outlined,
                color: voice == null ? muted : color,
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Semantics(
                  liveRegion: true,
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      const Text(
                        'Alerte vocale · créole haïtien',
                        style: TextStyle(fontWeight: FontWeight.w700),
                      ),
                      const SizedBox(height: 6),
                      Text(
                        voice?.text ?? 'Aucune annonce reçue.',
                        style: TextStyle(
                          color: voice == null ? muted : Colors.white,
                          fontSize: voice == null ? 14 : 19,
                          height: 1.3,
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            ],
          ),
          const SizedBox(height: 12),
          Wrap(
            spacing: 12,
            runSpacing: 8,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: [
              if (!feed.soundEnabled)
                OutlinedButton.icon(
                  onPressed: feed.enableSound,
                  icon: const Icon(Icons.volume_up_outlined),
                  label: const Text('Activer le son'),
                ),
              Text(
                feed.soundMessage ??
                    (feed.soundEnabled ? 'Son activé' : 'Son désactivé'),
                style: TextStyle(
                  color: feed.soundMessage == null ? muted : amber,
                ),
              ),
              if (feed.soundEnabled && voice?.audioUrl != null)
                TextButton.icon(
                  onPressed: feed.playVoice,
                  icon: const Icon(Icons.play_circle_outline),
                  label: const Text('Réécouter l’annonce'),
                ),
            ],
          ),
        ],
      ),
    );
  }

  Widget _detection() {
    final reading = feed.reading;
    final (state, color, icon) = detection(reading);
    return Surface(
      tint: color,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const SectionTitle('État de la Sonde'),
          const SizedBox(height: 22),
          Semantics(
            liveRegion: true,
            child: Row(
              children: [
                Icon(icon, color: color, size: 28),
                const SizedBox(width: 10),
                Flexible(
                  child: Text(
                    state,
                    style: TextStyle(
                      fontSize: 29,
                      fontWeight: FontWeight.w800,
                      color: color,
                    ),
                  ),
                ),
              ],
            ),
          ),
          const SizedBox(height: 6),
          Text(
            reading == null
                ? 'En attente de télémétrie'
                : reading.radarLost && reading.state == 'idle'
                ? 'État de présence indisponible'
                : reading.label,
            style: const TextStyle(color: muted),
          ),
          const SizedBox(height: 24),
          const Divider(height: 1, color: border),
          const SizedBox(height: 18),
          Wrap(
            spacing: 30,
            runSpacing: 14,
            children: [
              Metric(
                'Distance radar',
                reading?.distance == null ? '—' : '${reading!.distance} cm',
              ),
              Metric(
                'Confiance',
                reading == null ? '—' : '${reading.confidence} %',
              ),
            ],
          ),
        ],
      ),
    );
  }

  Widget _sensorView() => feed.serialMode ? _sensors() : _radar();

  Widget _sensors() {
    final reading = feed.reading;
    final imu = reading?.imuStable;
    final flags = reading?.flags;
    final lost = reading?.radarLost == true;
    return Surface(
      tint: lost ? amber : null,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const SectionTitle('Capteurs de la Sonde'),
          const SizedBox(height: 16),
          Text(
            flags == null
                ? 'En attente de télémétrie'
                : lost
                ? 'Radar sans signal'
                : 'Signal radar reçu',
            style: TextStyle(color: lost ? amber : muted),
          ),
          const SizedBox(height: 14),
          Wrap(
            spacing: 24,
            runSpacing: 14,
            children: [
              Metric('Piézo · choc', reading?.piezoShock?.toString() ?? '—'),
              Metric('Appareils BLE', reading?.bleCount?.toString() ?? '—'),
              Metric('IMU', imu == null ? '—' : (imu ? 'Stable' : 'Instable')),
              Metric('ID de la Sonde', reading?.nodeId?.toString() ?? '—'),
              Metric('Séquence', reading?.seq?.toString() ?? '—'),
              Metric(
                'Indicateurs',
                flags == null
                    ? '—'
                    : '0x${flags.toRadixString(16).padLeft(2, '0')}',
              ),
            ],
          ),
        ],
      ),
    );
  }

  Widget _radar() {
    final reading = feed.reading;
    final gates = reading?.gates;
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Wrap(
            alignment: WrapAlignment.spaceBetween,
            runSpacing: 5,
            spacing: 12,
            children: [
              const SectionTitle('Radar · 16 portes'),
              Text(
                reading?.capture?.label ?? 'Énergie par porte',
                style: const TextStyle(color: muted),
              ),
            ],
          ),
          const SizedBox(height: 18),
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              const SizedBox(
                height: 124,
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.end,
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [
                    Text('65 535', style: axisStyle),
                    Text('32 768', style: axisStyle),
                    Text('0', style: axisStyle),
                  ],
                ),
              ),
              const SizedBox(width: 9),
              Expanded(
                child: Stack(
                  children: [
                    const Positioned.fill(
                      bottom: 22,
                      child: Column(
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: [
                          Divider(height: 1, color: border),
                          Divider(height: 1, color: border),
                          Divider(height: 1, color: border),
                        ],
                      ),
                    ),
                    Row(
                      children: [
                        for (var index = 0; index < 16; index++)
                          Expanded(
                            child: Gate(
                              index: index,
                              energy: gates != null && index < gates.length
                                  ? gates[index]
                                  : null,
                            ),
                          ),
                      ],
                    ),
                  ],
                ),
              ),
            ],
          ),
          const SizedBox(height: 10),
          Text(
            gates == null
                ? 'En attente des mesures radar'
                : 'Énergie radar brute · échelle linéaire',
            style: const TextStyle(color: muted, fontSize: 13),
          ),
        ],
      ),
    );
  }

  Widget _journal() {
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const SectionTitle('Journal des alertes'),
          const SizedBox(height: 12),
          if (feed.alerts.isEmpty)
            const Text('Aucune alerte reçue.', style: TextStyle(color: muted)),
          for (final entry in feed.alerts) ...[
            const Divider(height: 16, color: border),
            Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Icon(
                  detection(entry.reading).$3,
                  color: detection(entry.reading).$2,
                  size: 19,
                ),
                const SizedBox(width: 10),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        entry.reading.label,
                        style: const TextStyle(fontWeight: FontWeight.w700),
                      ),
                      Text(
                        [
                          if (feed.stationActive &&
                              feed.stationScenario == null)
                            'Trame d’alerte',
                          'Alerte n°${entry.id}',
                          detection(entry.reading).$1,
                          '${entry.reading.confidence} %',
                          if (entry.reading.distance case final distance?)
                            '$distance cm',
                          ?entry.voiceText,
                        ].join(' · '),
                        style: const TextStyle(color: muted, height: 1.4),
                      ),
                    ],
                  ),
                ),
                const SizedBox(width: 8),
                Text(
                  TimeOfDay.fromDateTime(entry.time).format(context),
                  style: const TextStyle(color: muted),
                ),
              ],
            ),
          ],
        ],
      ),
    );
  }
}

const amber = Color(0xffffc76a);
const alertRed = Color(0xffff848a);
const axisStyle = TextStyle(fontSize: 10, color: muted);

(String, Color, IconData) detection(Reading? reading) =>
    switch (reading?.state) {
      'idle' when reading!.radarLost => (
        'Radar sans signal',
        amber,
        Icons.sensors_off,
      ),
      'idle' => ('Absent', Color(0xff76e6ab), Icons.check_circle_outline),
      'suspect' => ('Suspect', amber, Icons.warning_amber_rounded),
      'confirmed' => ('Confirmé', alertRed, Icons.error_outline),
      _ => ('En attente', muted, Icons.sensors_off),
    };

class Gate extends StatelessWidget {
  const Gate({required this.index, required this.energy, super.key});

  final int index;
  final int? energy;

  @override
  Widget build(BuildContext context) {
    final label = 'Porte $index · ${energy ?? "indisponible"}';
    final fraction = (energy ?? 0).clamp(0, 65535) / 65535;
    return Tooltip(
      message: label,
      excludeFromSemantics: true,
      child: Semantics(
        label: label,
        excludeSemantics: true,
        child: Column(
          children: [
            SizedBox(
              height: 120,
              child: Align(
                alignment: Alignment.bottomCenter,
                child: Container(
                  height: energy == null ? 0 : math.max(2, fraction * 120),
                  margin: const EdgeInsets.symmetric(horizontal: 2),
                  decoration: const BoxDecoration(
                    gradient: LinearGradient(
                      begin: Alignment.bottomCenter,
                      end: Alignment.topCenter,
                      colors: [Color(0xff267c79), teal],
                    ),
                    borderRadius: BorderRadius.vertical(
                      top: Radius.circular(3),
                    ),
                  ),
                ),
              ),
            ),
            const SizedBox(height: 6),
            Text('$index', style: axisStyle),
          ],
        ),
      ),
    );
  }
}

class Surface extends StatelessWidget {
  const Surface({required this.child, this.tint, super.key});

  final Widget child;
  final Color? tint;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.all(18),
      decoration: BoxDecoration(
        color: panel,
        border: Border.all(color: tint?.withValues(alpha: .55) ?? border),
        borderRadius: BorderRadius.circular(14),
      ),
      child: child,
    );
  }
}

class SectionTitle extends StatelessWidget {
  const SectionTitle(this.text, {super.key});

  final String text;

  @override
  Widget build(BuildContext context) {
    return Semantics(
      header: true,
      child: Text(
        text,
        style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w700),
      ),
    );
  }
}

class SourceMark extends StatelessWidget {
  const SourceMark({required this.icon, required this.text, super.key});

  final IconData icon;
  final String text;

  @override
  Widget build(BuildContext context) {
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Icon(icon, color: teal, size: 17),
        const SizedBox(width: 7),
        Text(text, style: const TextStyle(color: muted)),
      ],
    );
  }
}

class Metric extends StatelessWidget {
  const Metric(this.label, this.value, {super.key});

  final String label;
  final String value;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(label, style: const TextStyle(color: muted)),
        Text(
          value,
          style: const TextStyle(fontWeight: FontWeight.w700, fontSize: 27),
        ),
      ],
    );
  }
}
