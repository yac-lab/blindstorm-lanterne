import 'dart:async';

import 'package:blindstorm/feed.dart';
import 'package:blindstorm/platform/probe_link.dart';
import 'package:blindstorm/tactical.dart' show LinkMonitor;
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/fakes.dart';
import 'support/frames.dart';

const stationUrl = 'ws://127.0.0.1:8765';

/// Flux réel, entouré de doublures : lecteur audio, Sonde USB, Station et
/// horloge. Les `testWidgets` (temps simulé) échouent si une minuterie du
/// flux survit à `dispose`.
class Harness {
  Harness({FakeProbeLink? probe, bool station = true})
    : probe = probe ?? FakeProbeLink(supported: false) {
    feed = BlindStormFeed(
      player: player,
      probe: this.probe,
      connector: (uri) {
        final socket = FakeSocket();
        sockets.add(socket);
        return socket;
      },
      clock: () => now,
      stationSupported: station,
    );
  }

  final player = FakeVoicePlayer();
  final FakeProbeLink probe;
  final sockets = <FakeSocket>[];
  var now = DateTime(2026, 12, 6, 9);
  late final BlindStormFeed feed;

  FakeSocket get socket => sockets.last;

  void advance(Duration duration) => now = now.add(duration);

  /// Station en Série connectée (statut reçu).
  Future<void> connectSerial(WidgetTester tester) async {
    feed.connect(stationUrl);
    socket.emit('status', {'scenario': null, 'serial_connected': true});
    await tester.pump();
    expect(feed.stationActive, isTrue);
    expect(feed.serialMode, isTrue);
  }

  /// Alerte confirmée et annonce créole avec audio fourni par la Station.
  void alert(
    int id, {
    String state = 'confirmed',
    int timestampMs = 1764950000000,
  }) => socket
    ..emit('alert', {
      ...serialData(classification: 'static', state: state),
      'alert_id': id,
    })
    ..emit('voice', {
      'alert_id': id,
      'language': 'ht',
      'text': 'Anons $id',
      'mime': 'audio/mpeg',
      'audio_base64': 'QUJD',
    }, timestampMs: timestampMs);
}

const stationAudio = 'data:audio/mpeg;base64,QUJD';

void main() {
  group('Son', () {
    testWidgets(
      'La reprise Station ignore une annonce déjà lue automatiquement',
      (tester) async {
        final h = Harness();
        await h.connectSerial(tester);
        await h.feed.enableSound(replay: false);
        h.alert(1);
        await tester.pump();
        expect(h.player.played, [stationAudio]);

        await h.socket.sink.close();
        await tester.pump();
        await tester.pump(const Duration(seconds: 3));
        expect(h.sockets, hasLength(2));
        h.socket.emit('status', {'scenario': null, 'serial_connected': true});
        h.alert(1);
        await tester.pump();
        expect(h.feed.voice?.text, 'Anons 1');
        expect(h.feed.alerts.single.voiceText, 'Anons 1');
        expect(h.player.played, hasLength(1));

        await h.feed.playVoice();
        expect(h.player.played, hasLength(2), reason: 'réécoute explicite');
        h.player.finish();
        h.alert(1, timestampMs: 1764950000001);
        await tester.pump();
        expect(h.player.played, hasLength(3), reason: 'nouvel horodatage');
        h.feed.dispose();
      },
    );

    testWidgets(
      'Une annonce reçue son coupé reste éligible à sa première lecture',
      (tester) async {
        final h = Harness();
        await h.connectSerial(tester);
        h.alert(1);
        await tester.pump();
        expect(h.player.played, isEmpty);

        Future<void> resumeAnnouncement() async {
          await h.socket.sink.close();
          await tester.pump();
          await tester.pump(const Duration(seconds: 3));
          h.socket.emit('status', {'scenario': null, 'serial_connected': true});
          h.alert(1);
          await tester.pump();
        }

        await h.feed.enableSound(replay: false);
        await resumeAnnouncement();
        expect(h.player.played, [stationAudio]);
        h.feed.disableSound();
        expect(h.player.speaking, isFalse);
        await h.feed.enableSound(replay: false);
        await resumeAnnouncement();
        expect(h.player.played, [stationAudio]);
        h.feed.dispose();
      },
    );

    testWidgets(
      'Couper le son arrête la lecture, vide la file et bloque la lecture automatique',
      (tester) async {
        final h = Harness();
        await h.connectSerial(tester);
        h.alert(1);
        await tester.pump();
        expect(h.feed.voice?.text, 'Anons 1');
        expect(h.player.played, isEmpty, reason: 'son coupé au démarrage');

        await h.feed.enableSound();
        expect(h.feed.soundEnabled, isTrue);
        expect(h.player.played, [stationAudio], reason: 'relecture immédiate');

        // Même gravité : l’annonce attend la fin de la lecture en cours.
        h.alert(2);
        await tester.pump();
        expect(h.player.played, hasLength(1));

        h.feed.disableSound();
        expect(h.feed.soundEnabled, isFalse);
        expect(h.player.stops, greaterThan(0));
        expect(h.player.speaking, isFalse);
        h.player.finish(); // fin tardive : la file a été vidée
        h.alert(3);
        await tester.pump();
        expect(h.player.played, hasLength(1), reason: 'aucune lecture auto');

        await h.feed.enableSound(replay: false);
        expect(h.player.played, hasLength(1));
        h.alert(4);
        await tester.pump();
        expect(h.player.played, [stationAudio, stationAudio]);

        h.feed.dispose();
        expect(h.player.disposed, isTrue);
      },
    );

    testWidgets(
      '« Couper le son » pendant le déverrouillage l’emporte ; un refus est signalé',
      (tester) async {
        final h = Harness();
        h.player.unlockGate = Completer<void>();
        final enabling = h.feed.enableSound();
        h.feed.disableSound();
        h.player.unlockGate!.complete();
        await enabling;
        expect(h.feed.soundEnabled, isFalse);
        expect(h.feed.soundMessage, isNull);

        h.player
          ..unlockGate = null
          ..unlockError = StateError('NotAllowedError');
        await h.feed.enableSound();
        expect(h.feed.soundEnabled, isFalse);
        expect(h.feed.soundMessage, 'Le navigateur a bloqué le son.');
        h.feed.dispose();
      },
    );

    testWidgets(
      'Une lecture interrompue par « Couper le son » n’est pas une panne audio',
      (tester) async {
        final h = Harness();
        await h.connectSerial(tester);
        await h.feed.enableSound(replay: false);
        h.player.playGate = Completer<void>();
        h.alert(1);
        await tester.pump();
        expect(h.player.played, hasLength(1));
        h.feed.disableSound();
        h.player.playGate!.completeError(StateError('AbortError'));
        await tester.pump();
        expect(h.feed.soundMessage, isNull);

        await h.feed.enableSound(replay: false);
        h.player.playGate = Completer<void>();
        h.alert(2);
        await tester.pump();
        h.player.playGate!.completeError(StateError('décodage'));
        await tester.pump();
        expect(h.feed.soundMessage, 'Annonce audio indisponible.');
        h.feed.dispose();
      },
    );
  });

  group('Station coupée', () {
    /// Refuse chaque reconnexion pendant [seconds] s et contrôle l’affichage.
    Future<void> stayCut(
      WidgetTester tester,
      Harness h, {
      required int seconds,
      required void Function() check,
    }) async {
      for (var i = 0; i < seconds; i++) {
        for (final socket in h.sockets) {
          if (!socket.closed) unawaited(socket.incoming.close());
        }
        await tester.pump();
        check();
        h.advance(const Duration(seconds: 1));
        await tester.pump(const Duration(seconds: 1));
      }
    }

    testWidgets(
      'Alertes, annonce, messages et bilans conservés, zéro donnée de Démo',
      (tester) async {
        final h = Harness();
        // Captures de démonstration chargées : elles pourraient être rejouées.
        await tester.runAsync(h.feed.start);
        await h.connectSerial(tester);
        await h.feed.enableSound(replay: false);
        h.alert(1);
        h.alert(2);
        h.socket
          ..emit(
            'telemetry',
            serialData(classification: 'static', state: 'confirmed'),
          )
          ..emit('assessment', assessmentData())
          ..emit('operator_message', operatorData('Victime localisée'))
          ..emit('rf_scan_result', rfScanData());
        await tester.pump();
        h.player.finish();
        final alerts = List.of(h.feed.alerts);
        final played = h.player.played.length;
        expect(alerts.map((entry) => entry.id), [2, 1]);

        await stayCut(
          tester,
          h,
          seconds: 60,
          check: () {
            expect(h.feed.sourceState, SourceState.stationLost);
            expect(h.feed.message, contains('Reconnexion automatique'));
            expect(h.feed.demoActive, isFalse);
            expect(h.feed.replaying, isFalse);
            expect(h.feed.scenario, isNull);
            expect(h.feed.reading, isNull, reason: 'aucune mesure figée');
            expect(h.feed.assessment, isNull);
            expect(
              h.feed.alerts,
              alerts,
              reason: 'mêmes alertes, aucune autre',
            );
            expect(h.feed.voice?.text, 'Anons 2');
            expect(h.feed.operatorMessages.single.text, 'Victime localisée');
            expect(h.feed.rfScans, hasLength(1));
            // Les commandes restent visibles, mais n’envoient plus rien.
            expect(h.feed.serialMode, isTrue);
            expect(h.feed.canSendToProbe, isFalse);
            expect(h.feed.canTriggerRfScan, isFalse);
            expect(h.feed.demoOffered, isFalse, reason: 'elle les effacerait');
          },
        );
        expect(h.sockets.length, greaterThan(10), reason: 'essais répétés');
        expect(h.player.played, hasLength(played), reason: 'aucune lecture');
        h.feed.dispose();
      },
    );

    testWidgets(
      'Reconnexion : la reprise d’état complète le journal sans doublon',
      (tester) async {
        final h = Harness();
        await h.connectSerial(tester);
        void alert(int id, int timestampMs) => h.socket.emit('alert', {
          ...serialData(classification: 'static', state: 'confirmed'),
          'alert_id': id,
        }, timestampMs: timestampMs);
        alert(1, 1000);
        alert(2, 2000);
        await tester.pump();

        await stayCut(tester, h, seconds: 3, check: () {});
        h.socket.emit('status', {'scenario': null, 'serial_connected': true});
        alert(1, 1000);
        alert(2, 2000);
        alert(3, 3000); // survenue pendant la coupure
        await tester.pump();
        expect(h.feed.sourceState, SourceState.ready);
        expect(h.feed.message, isNull);
        expect(h.feed.alerts.map((entry) => entry.id), [3, 2, 1]);

        // Station redémarrée : ses numéros repartent à 1, l’heure les distingue.
        await stayCut(tester, h, seconds: 3, check: () {});
        h.socket.emit('status', {'scenario': null, 'serial_connected': true});
        alert(1, 9000);
        await tester.pump();
        expect(h.feed.alerts.map((entry) => entry.id), [1, 3, 2, 1]);

        // Relancée en rejeu : ses captures ne se mêlent pas aux vraies alertes.
        await stayCut(tester, h, seconds: 3, check: () {});
        h.socket.emit('status', {'scenario': 'static'}, mode: 'replay');
        await tester.pump();
        expect(h.feed.replaying, isTrue);
        expect(h.feed.alerts, isEmpty);
        h.feed.dispose();
      },
    );

    testWidgets('Passerelle absente : alertes conservées, puis reprise', (
      tester,
    ) async {
      final h = Harness();
      await h.connectSerial(tester);
      h.alert(1);
      h.socket.emit('telemetry', serialData());
      await tester.pump();
      expect(h.feed.sourceState, SourceState.ready);
      h.socket.emit('error', {'code': 'serial_lost'});
      await tester.pump();
      expect(h.feed.sourceState, SourceState.gatewayLost);
      expect(h.feed.alerts, hasLength(1));
      expect(h.feed.reading, isNull);
      h.socket.emit('status', {'scenario': null, 'serial_connected': true});
      await tester.pump();
      expect(h.feed.sourceState, SourceState.ready);
      expect(h.feed.alerts, hasLength(1));
      h.feed.dispose();
    });

    testWidgets('La démonstration ne démarre que sur un geste explicite', (
      tester,
    ) async {
      final h = Harness();
      await tester.runAsync(h.feed.start);
      await tester.pump(const Duration(seconds: 30));
      expect(h.feed.sourceState, SourceState.none);
      expect(h.feed.reading, isNull);
      expect(h.feed.demoOffered, isTrue);

      // Station jamais jointe : toujours rien de fictif.
      h.feed.connect(stationUrl);
      expect(h.feed.sourceState, SourceState.connecting);
      await stayCut(
        tester,
        h,
        seconds: 30,
        check: () {
          expect(h.feed.sourceState, SourceState.stationLost);
          expect(h.feed.reading, isNull);
          expect(h.feed.alerts, isEmpty);
          expect(h.feed.voice, isNull);
        },
      );
      expect(h.feed.demoOffered, isTrue);

      await h.feed.enableSound(replay: false);
      h.feed.useDemo();
      expect(h.feed.demoActive, isTrue);
      expect(h.feed.reconnecting, isFalse);
      expect(h.feed.liveSource, isFalse);
      for (var i = 0; i < 40 && h.player.played.isEmpty; i++) {
        await tester.pump(const Duration(seconds: 1));
      }
      expect(h.feed.replaying, isTrue);
      expect(h.feed.alerts, isNotEmpty);
      expect(h.player.played, hasLength(1), reason: 'annonce lue en Démo');

      h.feed.stopDemo();
      await tester.pump(const Duration(seconds: 30));
      expect(h.feed.sourceState, SourceState.none);
      expect(h.feed.reading, isNull);
      expect(h.feed.alerts, isEmpty);
      expect(h.player.played, hasLength(1));
      h.feed.dispose();
    });
  });

  group('Station', () {
    testWidgets(
      'Le silence puis la reconnexion repartent sans pertes fictives',
      (tester) async {
        final h = Harness();
        final link = LinkMonitor(clock: () => h.now);
        void syncLink() => link.update(
          h.feed.reading,
          live: h.feed.liveSource,
          source: h.feed.demoActive ? 'Démo' : 'Station',
        );
        h.feed.addListener(syncLink);
        addTearDown(() {
          h.feed.dispose();
          link.dispose();
        });
        await h.connectSerial(tester);
        h.socket.emit('telemetry', serialData(seq: 65000));
        await tester.pump();
        h.advance(const Duration(seconds: 7));
        await tester.pump(const Duration(seconds: 1));
        expect(link.stale, isTrue);

        await h.socket.sink.close();
        await tester.pump();
        await tester.pump(const Duration(seconds: 3));
        h.socket.emit('status', {'scenario': null, 'serial_connected': true});
        h.alert(1);
        await tester.pump();
        expect(
          link.age,
          isNull,
          reason: 'une alerte rejouée n’est pas une mesure',
        );
        expect(link.lossPct, isNull);

        for (var seq = 4; seq < 14; seq++) {
          h.socket.emit('telemetry', serialData(seq: seq));
          await tester.pump();
        }
        expect(link.stale, isFalse);
        expect(link.lossPct, 0);
        h.feed.useDemo();
      },
    );

    testWidgets(
      'Évaluation temporelle : rattachée à la Sonde, périmée après 10 s, effacée à la perte Série',
      (tester) async {
        final h = Harness();
        h.feed.connect(stationUrl);
        h.socket
          ..emit('assessment', assessmentData()) // avant le statut : ignorée
          ..emit('status', {'scenario': null, 'serial_connected': true});
        await tester.pump();
        expect(h.feed.assessment, isNull);

        h.socket
          ..emit('telemetry', serialData(node: 42))
          ..emit(
            'assessment',
            assessmentData(node: 7, regular: false, episodes: 1, period: null),
          )
          ..emit('assessment', assessmentData(node: 42))
          ..emit('type_futur', {'champ': 1}); // ignoré sans erreur
        await tester.pump();
        final assessment = h.feed.assessment!;
        expect(assessment.nodeId, 42, reason: 'Sonde affichée prioritaire');
        expect(assessment.knockRegular, isTrue);
        expect(assessment.knockPeriodS, 3.0);
        expect(assessment.distTrend, 'rapprochement');
        expect(assessment.distSlope, -12.0);
        expect(assessment.confirmedPct, 64);
        expect(assessment.windowS, 30);

        h.advance(const Duration(seconds: 11));
        expect(h.feed.assessment, isNull, reason: 'périmée');

        h.socket.emit('assessment', assessmentData());
        await tester.pump();
        expect(h.feed.assessment, isNotNull);
        h.socket.emit('error', {'code': 'serial_lost'});
        await tester.pump();
        expect(h.feed.reading, isNull);
        expect(h.feed.assessment, isNull);
        expect(h.feed.message, 'Passerelle déconnectée, reconnexion…');
        h.feed.dispose();
      },
    );

    testWidgets(
      'Bascule Démo ↔ Station : affichage vidé, socket fermée, reconnexion annulée',
      (tester) async {
        final h = Harness();
        await h.connectSerial(tester);
        final first = h.socket;
        first
          ..emit(
            'telemetry',
            serialData(classification: 'static', state: 'confirmed'),
          )
          ..emit('assessment', assessmentData())
          ..emit('status', {
            'scenario': null,
            'serial_connected': true,
            'journal_error': 'Disque plein',
          });
        h.alert(1);
        await tester.pump();
        expect(h.feed.alerts, hasLength(1));
        expect(h.feed.reading, isNotNull);
        expect(h.feed.stationJournalError, 'Disque plein');
        expect(h.feed.liveSource, isTrue);
        expect(h.feed.canSelectScenario, isFalse, reason: 'Série');

        h.feed.useDemo();
        expect(first.closed, isTrue);
        expect(h.feed.stationActive, isFalse);
        expect(h.feed.stationSelected, isFalse);
        expect(h.feed.liveSource, isFalse);
        expect(h.feed.reading, isNull);
        expect(h.feed.voice, isNull);
        expect(h.feed.alerts, isEmpty);
        expect(h.feed.assessment, isNull);
        expect(h.feed.stationJournalError, isNull);
        expect(h.feed.scenario, Scenario.auto);

        // Station en rejeu : le scénario est piloté par la Station.
        h.feed.connect(stationUrl);
        h.socket.emit('status', {'scenario': 'static'}, mode: 'replay');
        await tester.pump();
        expect(h.feed.serialMode, isFalse);
        expect(h.feed.scenario, Scenario.static);
        h.feed.selectScenario(Scenario.dynamic);
        expect(h.socket.sent.single, contains('"scenario":"dynamic"'));

        // Station perdue : reconnexion automatique (3 s), sans Démo.
        unawaited(h.socket.incoming.close());
        await tester.pump();
        expect(h.feed.stationActive, isFalse);
        expect(h.feed.demoActive, isFalse);
        expect(h.feed.reconnecting, isTrue);
        expect(
          h.feed.message,
          'Station indisponible. Reconnexion automatique…',
        );
        await tester.pump(const Duration(seconds: 3));
        expect(h.sockets, hasLength(3));
        h.socket.emit('status', {'scenario': null, 'serial_connected': true});
        await tester.pump();
        expect(h.feed.stationActive, isTrue);
        expect(h.feed.message, isNull);

        h.feed.useDemo();
        expect(h.feed.reconnecting, isFalse);
        h.feed.dispose();
      },
    );
  });

  group('Sonde USB-OTG', () {
    testWidgets(
      'Trames décodées, une alerte et une annonce par épisode, calme bref compris',
      (tester) async {
        final probe = FakeProbeLink(attached: [espressifProbe]);
        final h = Harness(probe: probe, station: false);
        // Captures réelles (textes créoles) : décodage hors du temps simulé.
        await tester.runAsync(h.feed.start);
        await tester.pump();
        expect(probe.opened, [espressifProbe]);
        expect(h.feed.probeSelected, isTrue);
        expect(h.feed.probeOpen, isTrue);
        expect(h.feed.serialMode, isTrue);
        expect(h.feed.liveSource, isTrue);
        expect(h.feed.canSelectScenario, isFalse);
        expect(h.feed.scenario, isNull, reason: 'aucun rejeu mêlé');
        await h.feed.enableSound(replay: false);

        final first = frameBytes(seq: 100, uptime: 500000);
        probe
          ..deliver([0, 0xff, ...first.take(9)])
          ..deliver(first.sublist(9));
        expect(h.feed.probeDecoder.validFrames, 1);
        expect(h.feed.probeDecoder.discardedBytes, 2);
        expect(h.feed.probeBytes, 26);
        expect(h.feed.reading?.seq, 100);
        expect(h.feed.reading?.classification, 'structural_knock');
        expect(h.feed.reading?.distance, 1127);
        expect(h.feed.alerts, hasLength(1));
        expect(h.feed.voice?.asset, 'assets/audio/structural_knock.mp3');
        expect(h.feed.alerts.single.voiceText, h.feed.voice?.text);
        expect(h.player.played, ['assets/audio/structural_knock.mp3']);

        // Même classe confirmée : pas de nouvelle alerte.
        probe.deliver(frameBytes(seq: 101, uptime: 501000));
        expect(h.feed.alerts, hasLength(1));

        // Retour au calme puis nouvelle frappe 1 s plus tard : même épisode.
        h.advance(const Duration(seconds: 1));
        probe
          ..deliver(frameBytes(seq: 102, uptime: 502000, cls: 0, state: 0))
          ..deliver(frameBytes(seq: 103, uptime: 503000));
        expect(h.feed.alerts, hasLength(1));
        expect(h.player.played, hasLength(1));

        h.advance(const Duration(seconds: 4));
        h.player.finish();
        probe
          ..deliver(frameBytes(seq: 104, uptime: 504000, cls: 0, state: 0))
          ..deliver(frameBytes(seq: 105, uptime: 505000, cls: 2));
        expect(h.feed.alerts, hasLength(2));
        expect(h.feed.reading?.classification, 'static');
        expect(h.player.played.last, 'assets/audio/static.mp3');
        expect(h.feed.probeRegressions, 0);
        expect(h.feed.probeContinuity, isTrue);
        expect(h.feed.probeFirstSeq, 100);

        h.feed.dispose();
        expect(probe.disposed, isTrue);
        expect(h.player.disposed, isTrue);
      },
    );

    testWidgets('Changer de source ouvre un nouvel épisode', (tester) async {
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final h = Harness(probe: probe, station: false);
      await h.feed.selectProbe();
      probe.deliver(frameBytes(seq: 1));
      expect(h.feed.alerts, hasLength(1));
      h.feed.useDemo();
      expect(h.feed.alerts, isEmpty);
      await h.feed.selectProbe();
      probe.deliver(frameBytes(seq: 2));
      expect(h.feed.alerts, hasLength(1), reason: 'journal vidé, même frappe');
      h.feed.dispose();
    });

    testWidgets(
      'Débranchement : lecture effacée, reprise au rebranchement, redémarrage repéré',
      (tester) async {
        final probe = FakeProbeLink(attached: [espressifProbe]);
        final h = Harness(probe: probe, station: false);
        await h.feed.selectProbe();
        expect(h.feed.probeOpen, isTrue);
        probe.deliver(frameBytes(seq: 200, uptime: 900000));
        expect(h.feed.reading?.seq, 200);

        probe.unplug();
        await tester.pump();
        expect(h.feed.probeOpen, isFalse);
        expect(h.feed.sourceState, SourceState.probeClosed);
        expect(h.feed.alerts, hasLength(1), reason: 'journal conservé');
        expect(h.feed.probeSelected, isTrue);
        expect(h.feed.reading, isNull, reason: 'jamais de mesure figée');
        expect(h.feed.liveSource, isFalse);
        expect(h.feed.probeDevices, isEmpty);
        expect(
          h.feed.message,
          'Sonde débranchée. Rebranchez-la : la lecture reprend automatiquement.',
        );

        probe.plug();
        await tester.pump();
        expect(probe.opened, hasLength(2));
        expect(h.feed.probeOpen, isTrue);
        expect(h.feed.message, isNull);

        // Seq et uptime reculent par rapport au port précédent.
        probe.deliver(frameBytes(seq: 3, uptime: 4000));
        expect(h.feed.probeRegressions, 1);
        expect(h.feed.probeFirstSeq, 3);
        expect(h.feed.probeContinuity, isTrue);

        await h.feed.disconnectProbe();
        expect(probe.isOpen, isFalse);
        expect(h.feed.probeOpen, isFalse);
        expect(h.feed.reading, isNull);
        expect(
          h.feed.message,
          'Port USB fermé. Rouvrez-le pour reprendre la lecture.',
        );
        h.feed.dispose();
      },
    );

    testWidgets(
      'Démo choisie pendant l’autorisation Android : le port ouvert est refermé',
      (tester) async {
        final probe = FakeProbeLink(attached: [espressifProbe])
          ..openGate = Completer<void>();
        final h = Harness(probe: probe, station: false);
        final selecting = h.feed.selectProbe();
        await tester.pump();
        expect(h.feed.probeBusy, isTrue);
        h.feed.useDemo();
        expect(h.feed.probeSelected, isFalse);
        probe.openGate!.complete();
        await selecting;
        expect(h.feed.probeOpen, isFalse);
        expect(probe.isOpen, isFalse);
        expect(h.feed.message, isNull);
        h.feed.dispose();
      },
    );

    testWidgets(
      'Autorisation refusée : message clair, aucune trame fabriquée',
      (tester) async {
        final probe = FakeProbeLink(attached: [espressifProbe])
          ..openError = PlatformException(
            code: 'permission',
            message: 'Permission USB refusée',
          );
        final h = Harness(probe: probe, station: false);
        await h.feed.selectProbe();
        expect(
          h.feed.message,
          'Connexion USB impossible : Permission USB refusée',
        );
        expect(h.feed.probeOpen, isFalse);
        expect(h.feed.reading, isNull);
        expect(h.feed.liveSource, isFalse);
        h.feed.dispose();
      },
    );

    testWidgets('Choix automatique : une seule Sonde, Espressif d’abord', (
      tester,
    ) async {
      const bridge = ProbeDevice(id: 9, name: 'CP2102', vid: 0x10c4, pid: 1);
      const second = ProbeDevice(id: 8, name: 'Sonde 2', vid: 0x303a, pid: 1);
      final probe = FakeProbeLink(attached: [bridge, espressifProbe, second]);
      final h = Harness(probe: probe, station: false);
      await h.feed.selectProbe();
      expect(probe.opened, isEmpty, reason: 'deux Sondes : choix manuel');
      expect(h.feed.probeDevices, hasLength(3));

      probe.attached = [bridge, espressifProbe];
      await h.feed.refreshProbes(connect: true);
      expect(probe.opened, [espressifProbe]);
      h.feed.dispose();
    });
  });
}
