import 'dart:convert';
import 'dart:io';

import 'package:blindstorm/alert_episodes.dart';
import 'package:blindstorm/feed.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/fakes.dart';
import 'support/frames.dart';
import 'support/sessions.dart';

/// Scénarios et comptes partagés avec `station/test_alert_episodes.py`.
final _shared =
    jsonDecode(File('test/fixtures/alert_episodes.json').readAsStringSync())
        as Map<String, dynamic>;

/// Codes de la Trame, dans l’ordre du contrat 24 octets.
const _classes = ['absent', 'dynamic', 'static', 'structural_knock', 'unknown'];
const _states = ['idle', 'suspect', 'confirmed'];

void main() {
  final scenarios = [
    for (final scenario in _shared['scenarios'] as List)
      (
        name: scenario['name'] as String,
        steps: (scenario['steps'] as List).cast<Map<String, dynamic>>(),
      ),
  ];

  group('Règle partagée avec la Station', () {
    for (final (:name, :steps) in scenarios) {
      test(name, () {
        final episodes = AlertEpisodes();
        for (final step in steps) {
          if (step.containsKey('link')) continue;
          expect(
            episodes.update(
              nodeId: step['node_id'] as int,
              state: step['state'] as String,
              classification: step['classification'] as String,
              nowMs: step['t_ms'] as int,
              audible: step['audible'] as bool? ?? true,
            ),
            (alert: step['alert'] as int?, voice: step['voice'] as int?),
            reason: 'à ${step['t_ms']} ms',
          );
        }
      });
    }

    test('Journaux réels : autant d’alertes et d’annonces que la Station', () {
      final counts = {
        for (final MapEntry(key: name, value: frames) in loadSessions().entries)
          name: () {
            final episodes = AlertEpisodes();
            var alerts = 0, voices = 0;
            for (final (time, reading) in frames) {
              final (:alert, :voice) = episodes.update(
                nodeId: 1,
                state: reading.state,
                classification: reading.classification,
                nowMs: time,
              );
              if (alert != null) alerts++;
              if (voice != null) voices++;
            }
            return {'alerts': alerts, 'voices': voices};
          }(),
      };
      expect(counts, _shared['sessions']);
    });
  });

  group('Vue Sonde, des octets USB au journal et à l’annonce', () {
    for (final (:name, :steps) in scenarios) {
      testWidgets(name, (tester) async {
        final start = DateTime(2026, 12, 6, 9);
        var now = start;
        final probe = FakeProbeLink(attached: [espressifProbe]);
        final feed = BlindStormFeed(
          player: FakeVoicePlayer(),
          probe: probe,
          clock: () => now,
          stationSupported: false,
        );
        await feed.selectProbe();
        var started = false;
        for (final (index, step) in steps.indexed) {
          if (!started && step['audible'] != false) {
            // Textes des annonces : décodage hors du temps simulé.
            await tester.runAsync(feed.start);
            await tester.pump();
            started = true;
          }
          if (step.containsKey('link')) {
            probe.unplug();
            await tester.pump();
            expect(feed.probeOpen, isFalse);
            probe.plug();
            await tester.pump();
            expect(feed.probeOpen, isTrue);
            continue;
          }
          final time = step['t_ms'] as int;
          now = start.add(Duration(milliseconds: time));
          final entries = feed.alerts.length;
          final lastVoice = feed.voice;
          final classification = step['classification'] as String;
          probe.deliver(
            frameBytes(
              seq: index,
              uptime: time,
              node: step['node_id'] as int,
              cls: _classes.indexOf(classification),
              state: _states.indexOf(step['state'] as String),
            ),
          );
          final added = feed.alerts.length - entries;
          expect(
            [for (final entry in feed.alerts.take(added)) entry.id],
            [?step['alert']],
            reason: 'alerte à $time ms',
          );
          final voice = identical(feed.voice, lastVoice) ? null : feed.voice;
          expect(voice?.id, step['voice'], reason: 'annonce à $time ms');
          if (voice == null) continue;
          expect(voice.asset, 'assets/audio/$classification.mp3');
          final entry = feed.alerts.firstWhere((entry) => entry.id == voice.id);
          expect(entry.voiceText, voice.text);
        }
        feed.dispose();
      });
    }
  });
}
