import 'package:flutter/material.dart';

import 'diagnostic_view.dart';
import 'feed.dart';
import 'platform/probe_link.dart';
import 'tactical.dart';

/// Choix de la source : Démo, Station locale ou Sonde USB-OTG selon la
/// plateforme, puis réglages et état de la connexion.
class SourcePanel extends StatelessWidget {
  const SourcePanel({required this.feed, required this.url, super.key});
  final BlindStormFeed feed;

  /// Adresse de la Station, conservée par la console entre deux ouvertures.
  final TextEditingController url;

  @override
  Widget build(BuildContext context) => Surface(
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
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
        if (feed.probeSelected) ...[
          const SizedBox(height: 16),
          _probeControls(),
        ],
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
        const SizedBox(height: 12),
        Text(_connectionStatus(), style: const TextStyle(color: muted)),
        if (technicalMessage(feed) case final message?) ...[
          const SizedBox(height: 12),
          NoticeLine(message),
        ],
      ],
    ),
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
}
