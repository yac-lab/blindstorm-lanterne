import 'dart:convert';
import 'dart:math' as math;

import 'package:blindstorm/alert_frame.dart';
import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/operator_message.dart';
import 'package:blindstorm/rf_scan.dart';
import 'package:blindstorm/rf_scan_panel.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/console.dart' hide expectNoLayoutError;
import 'support/fakes.dart';
import 'support/frames.dart';

const stationUrl = 'ws://127.0.0.1:8765';

/// Horloge pilotée par le test (avancée avec le temps simulé des minuteries).
class TestClock {
  DateTime now = DateTime(2026, 12, 6, 14, 30);
  DateTime call() => now;
}

/// Flux réel entouré de doublures ; captures Démo inutiles ici.
class RfFeed extends BlindStormFeed {
  RfFeed._(
    this.probe,
    this.sockets,
    this.autoStation,
    this.replay,
    TestClock clock,
  ) : super(
        player: FakeVoicePlayer(),
        probe: probe,
        connector: (uri) {
          final socket = FakeSocket();
          sockets.add(socket);
          return socket;
        },
        clock: clock.call,
        stationSupported: !probe.supported,
      );

  factory RfFeed({
    FakeProbeLink? probe,
    bool autoStation = false,
    bool replay = false,
    TestClock? clock,
  }) => RfFeed._(
    probe ?? FakeProbeLink(supported: false),
    <FakeSocket>[],
    autoStation,
    replay,
    clock ?? TestClock(),
  );

  final FakeProbeLink probe;
  final List<FakeSocket> sockets;
  final bool autoStation;
  final bool replay;

  FakeSocket get socket => sockets.last;

  @override
  Future<void> start() async {
    if (probe.supported) await refreshProbes(connect: true);
    if (autoStation) {
      connect(stationUrl);
      if (replay) {
        socket.emit('status', {'scenario': 'auto'}, mode: 'replay');
      } else {
        socket.emit('status', {'scenario': null, 'serial_connected': true});
      }
    }
  }
}

Widget host(BlindStormFeed feed) => MaterialApp(
  theme: tacticalTheme(),
  localizationsDelegates: GlobalMaterialLocalizations.delegates,
  supportedLocales: const [Locale('fr')],
  builder: (context, child) => MediaQuery(
    data: MediaQuery.of(context).copyWith(disableAnimations: true),
    child: child!,
  ),
  home: Console(feed: feed),
);

String decoded(Uint8List bytes) => utf8.decode(bytes);

List<Object> feedInChunks(ProbeUsbStream stream, List<int> bytes, int size) => [
  for (var start = 0; start < bytes.length; start += size)
    ...stream.feed(bytes.sublist(start, math.min(start + size, bytes.length))),
];

Uint8List resealed(List<int> bytes) {
  final body = bytes.take(rfScanCrcOffset).toList();
  final crc = crc16CcittFalse(body);
  return Uint8List.fromList([...body, crc & 0xff, crc >> 8]);
}

void expectNoLayoutError(WidgetTester tester) {
  final error = tester.takeException();
  expect(
    error,
    isNull,
    reason: error is FlutterError ? error.toStringDeep() : null,
  );
}

/// Laisse expirer toutes les minuteries du flux (délais, anti-rafale).
Future<void> drain(WidgetTester tester) async {
  await tester.pumpWidget(const SizedBox());
  await tester.pump(const Duration(minutes: 2));
}

void main() {
  group('Décodage FE 4F (contrat partagé C++ / Python / Dart)', () {
    test('vecteur de référence : champs, RSSI négatifs, origine et mode', () {
      final frame = RfScanFrame.decode(rfScanGolden)!;
      expect(frame.nodeId, 1);
      expect(frame.scanSeq, 42);
      expect(frame.flags, 0x0f);
      expect(frame.bleMaxRssi, -58);
      expect(frame.wifiMaxRssi, -62);
      final result = RfScanResult.fromFrame(frame, DateTime(2026));
      expect(result.mode, RfScanMode.full);
      expect(result.origin, RfScanOrigin.qg);
      expect(
        (result.bleOk, result.wifiOk, result.partial),
        (true, true, false),
      );
      expect((result.bleCount, result.bleCloseCount), (7, 2));
      expect((result.wifiClients, result.wifiCloseClients), (5, 1));
      expect((result.wifiAps, result.channelsScanned), (3, 11));
      expect(result.durationS, 20);
      expect(result.channelsLabel, '11 canaux');
      expect(result.devices, 12);
      expect(formatDbm(result.bleMaxRssi), '−58 dBm');
    });

    test('RSSI −127 = aucun appareil (null), −1 conservé', () {
      final quiet = RfScanResult.fromFrame(
        RfScanFrame.decode(
          rfScanBytes(
            ble: 0,
            bleClose: 0,
            bleRssi: -127,
            wifi: 0,
            wifiRssi: -127,
          ),
        )!,
        DateTime(2026),
      );
      expect((quiet.bleMaxRssi, quiet.wifiMaxRssi), (null, null));
      expect(formatDbm(null), '—');
      final loud = RfScanFrame.decode(rfScanBytes(bleRssi: -1))!;
      expect(loud.bleMaxRssi, -1);
      expect(
        RfScanResult.fromFrame(loud, DateTime(2026)).mode,
        RfScanMode.fast,
      );
    });

    test('CRC, taille, magic et champs incohérents rejetés', () {
      final corrupted = Uint8List.fromList(rfScanGolden)..[6] ^= 1;
      expect(RfScanFrame.decode(corrupted), isNull);
      expect(RfScanFrame.decode(rfScanGolden.sublist(0, 15)), isNull);
      expect(RfScanFrame.decode(downlinkBytes('Zone sure 1')), isNull);
      for (final (offset, value) in const [
        (4, 0x20),
        (7, 8),
        (10, 6),
        (13, 15),
      ]) {
        final bad = List<int>.of(rfScanGolden)..[offset] = value;
        expect(
          RfScanFrame.decode(resealed(bad)),
          isNull,
          reason: 'octet $offset',
        );
      }
      final cmd = [0xfe, 0x50, 0x00, 0x2a, 0x01, 0xc5, 0x6d];
      expect(RfScanFrame.decode(cmd), isNull);
    });

    test('flux USB-OTG : FE 4F, Trame d’alerte et FE 4E mêlés, découpés', () {
      for (final size in const [1, 3, 7, 40]) {
        final stream = ProbeUsbStream();
        final events = feedInChunks(stream, [
          ...rfScanGolden,
          ...golden,
          ...downlinkGolden,
          ...golden,
          ...rfScanBytes(seq: 43),
        ], size);
        expect(
          events.map((event) => event.runtimeType),
          [RfScanFrame, AlertFrameV2, DownlinkFrame, AlertFrameV2, RfScanFrame],
          reason: 'fragments de $size octets',
        );
        expect(stream.alerts.discardedBytes, 0);
        expect(stream.rfScanFrames, 2);
      }
    });

    test(
      'bruit FE 4F rejeté tôt : la Trame d’alerte suivante reste décodée',
      () {
        final stream = ProbeUsbStream();
        final corrupted = Uint8List.fromList(rfScanGolden)..[15] ^= 0xff;
        final events = stream.feed([
          0xfe, 0x4f, 0x01, 0x2a, 0xff, // flags réservés : rejet au 5e octet
          ...corrupted, // CRC faux : rejet au 16e octet
          ...golden,
        ]);
        expect(events.whereType<AlertFrameV2>(), hasLength(1));
        expect(events.whereType<RfScanFrame>(), isEmpty);
      },
    );

    test('commandes USB SCAN_RF exactes', () {
      expect(decoded(RfScanMode.fast.command), 'SCAN_RF:FAST\n');
      expect(decoded(RfScanMode.full.command), 'SCAN_RF:FULL\n');
      expect(RfScanMode.fromWire('full'), RfScanMode.full);
      expect(RfScanMode.fromWire('deep'), isNull);
    });
  });

  group('Vue Sonde · SCAN_RF sur l’USB-OTG', () {
    testWidgets(
      'scan rapide, bilan FE 4F, anti-rafale 10 s puis délai dépassé',
      (tester) async {
        final clock = TestClock();
        final probe = FakeProbeLink(attached: [espressifProbe]);
        final feed = RfFeed(probe: probe, clock: clock);
        addTearDown(feed.dispose);
        await feed.start();
        expect(feed.rfScanAvailable, isTrue);
        expect(feed.canTriggerRfScan, isTrue);

        expect(await feed.triggerRfScan(RfScanMode.fast), isTrue);
        expect(probe.written.map(decoded), ['SCAN_RF:FAST\n']);
        expect(feed.rfScanPhase, RfScanPhase.scanning);
        expect(feed.rfScanRemaining, const Duration(seconds: 12));
        expect(feed.canSendOperatorMessage, isFalse, reason: 'LoRa en veille');
        expect(await feed.triggerRfScan(RfScanMode.full), isFalse);
        expect(probe.written, hasLength(1));

        clock.now = clock.now.add(const Duration(seconds: 6));
        expect(feed.rfScanProgress, closeTo(.5, .01));
        clock.now = clock.now.add(const Duration(seconds: 6));
        probe.deliver([...golden, ...rfScanBytes(), ...golden]);
        expect(feed.rfScans, hasLength(1));
        expect(feed.rfScans.first.time, clock.now);
        expect(feed.rfScans.first.origin, RfScanOrigin.probe);
        expect(feed.probeDecoder.validFrames, 2);
        expect(feed.rfScanPhase, RfScanPhase.cooldown);
        expect(feed.canTriggerRfScan, isFalse);
        expect(feed.rfScanCooldownLeft, const Duration(seconds: 10));
        expect(feed.canSendOperatorMessage, isTrue);

        await tester.pump(const Duration(seconds: 10));
        expect(feed.rfScanPhase, RfScanPhase.idle);

        // Aucun bilan : échec explicite après la durée estimée + 15 s.
        expect(await feed.triggerRfScan(RfScanMode.full), isTrue);
        expect(decoded(probe.written.last), 'SCAN_RF:FULL\n');
        await tester.pump(const Duration(seconds: 34));
        expect(feed.rfScanPhase, RfScanPhase.scanning);
        await tester.pump(const Duration(seconds: 1));
        expect(feed.rfScanPhase, RfScanPhase.error);
        expect(feed.rfScanStatus, startsWith('Aucun bilan reçu de la Sonde'));
        expect(feed.canTriggerRfScan, isTrue, reason: 'nouvel essai possible');
      },
    );

    testWidgets('écriture en échec, port fermé, doublon et historique de 10', (
      tester,
    ) async {
      final clock = TestClock();
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final feed = RfFeed(probe: probe, clock: clock);
      addTearDown(feed.dispose);
      await feed.start();

      probe.writeError = PlatformException(
        code: 'io',
        message: 'câble arraché',
      );
      expect(await feed.triggerRfScan(RfScanMode.fast), isFalse);
      expect(feed.rfScanPhase, RfScanPhase.error);
      expect(feed.rfScanStatus, 'Échec de l’écriture USB : câble arraché');
      probe.writeError = null;

      // Même bilan relu (même scan_seq < 5 s) : une seule entrée.
      probe.deliver(rfScanBytes(seq: 1));
      clock.now = clock.now.add(const Duration(seconds: 1));
      probe.deliver(rfScanBytes(seq: 1));
      expect(feed.rfScans, hasLength(1));
      for (var seq = 2; seq <= 12; seq++) {
        clock.now = clock.now.add(const Duration(seconds: 30));
        probe.deliver(rfScanBytes(seq: seq));
      }
      expect(feed.rfScans, hasLength(BlindStormFeed.rfScanHistoryMax));
      expect(feed.rfScans.first.scanSeq, 12);
      expect(feed.rfScans.last.scanSeq, 3);

      await tester.pump(const Duration(seconds: 10));
      await feed.disconnectProbe();
      expect(await feed.triggerRfScan(RfScanMode.fast), isFalse);
      expect(feed.rfScanStatus, 'Port USB fermé · balayage non lancé.');
      expect(probe.written, isEmpty);
    });
  });

  group('Vue Station (QG) · trigger_rf_scan', () {
    testWidgets('commande, accusé Station, bilan diffusé et refus', (
      tester,
    ) async {
      final clock = TestClock();
      final feed = RfFeed(autoStation: true, clock: clock);
      addTearDown(feed.dispose);
      await feed.start();
      await tester.pump();
      expect(feed.rfScanAvailable, isTrue);

      expect(await feed.triggerRfScan(RfScanMode.full), isTrue);
      expect(feed.socket.sent.map((raw) => jsonDecode(raw as String)), [
        {'type': 'trigger_rf_scan', 'mode': 'full'},
      ]);
      expect(feed.rfScanStatus, 'Envoi à la Station…');
      expect(feed.canSendToProbe, isFalse, reason: 'Sonde sourde');
      feed.socket.emit('rf_scan_status', {
        'state': 'requested',
        'mode': 'full',
        'timestamp_ms': clock.now.millisecondsSinceEpoch,
      });
      await tester.pump();
      expect(
        feed.rfScanStatus,
        'Commande transmise à la Passerelle · sans AR radio',
      );

      clock.now = clock.now.add(const Duration(seconds: 21));
      feed.socket.emit(
        'rf_scan_result',
        rfScanData(timestampMs: clock.now.millisecondsSinceEpoch),
      );
      await tester.pump();
      expect(feed.rfScans.single.rssi, -97);
      expect(feed.rfScans.single.snr, -7.5);
      expect(feed.rfScanPhase, RfScanPhase.cooldown);
      await tester.pump(BlindStormFeed.rfScanCooldown);
      expect(feed.rfScanPhase, RfScanPhase.idle);

      expect(await feed.triggerRfScan(RfScanMode.fast), isTrue);
      feed.socket.emit('error', {
        'code': 'rf_scan_cooldown',
        'reason': 'Balayage déjà demandé, réessayez dans 4 s',
      });
      await tester.pump();
      expect(feed.rfScanPhase, RfScanPhase.error);
      expect(
        feed.rfScanStatus,
        'Balayage non lancé · Balayage déjà demandé, réessayez dans 4 s.',
      );
      expect(feed.message, isNull, reason: 'aucun bandeau global');

      // Aucun bilan : la commande LoRa est sans accusé de réception.
      expect(await feed.triggerRfScan(RfScanMode.fast), isTrue);
      await tester.pump(const Duration(seconds: 37));
      expect(feed.rfScanPhase, RfScanPhase.error);
      expect(feed.rfScanStatus, startsWith('Aucun bilan reçu · commande LoRa'));

      feed.socket.emit('error', {'code': 'serial_lost'});
      await tester.pump();
      expect(feed.canTriggerRfScan, isFalse);
      expect(await feed.triggerRfScan(RfScanMode.fast), isFalse);
      expect(feed.rfScanStatus, 'Passerelle déconnectée · balayage non lancé.');
    });

    testWidgets('reprise d’état : anciens bilans sans anti-rafale', (
      tester,
    ) async {
      final feed = RfFeed(autoStation: true);
      addTearDown(feed.dispose);
      await feed.start();
      for (var seq = 1; seq <= 3; seq++) {
        feed.socket.emit(
          'rf_scan_result',
          rfScanData(seq: seq, timestampMs: 1765030000000 + seq * 60000),
        );
      }
      await tester.pump();
      expect(feed.rfScans.map((result) => result.scanSeq), [3, 2, 1]);
      expect(feed.rfScanPhase, RfScanPhase.idle);
      expect(feed.canTriggerRfScan, isTrue);
    });

    testWidgets('Démo et rejeu de scénario : balayage absent', (tester) async {
      final demo = RfFeed();
      addTearDown(demo.dispose);
      await demo.start();
      expect(demo.rfScanAvailable, isFalse);
      expect(await demo.triggerRfScan(RfScanMode.fast), isFalse);

      final replay = RfFeed(autoStation: true, replay: true);
      addTearDown(replay.dispose);
      await replay.start();
      await tester.pump();
      expect(replay.stationActive, isTrue);
      expect(replay.rfScanAvailable, isFalse);
      expect(replay.socket.sent, isEmpty);
    });
  });

  group('Carte « Balayage RF (BLE + Wi-Fi) »', () {
    for (final size in const [Size(375, 812), Size(1440, 900)]) {
      testWidgets(
        'QG : badges de proximité, AP séparés, historique à ${size.width.toInt()} px',
        (tester) async {
          await tester.binding.setSurfaceSize(size);
          addTearDown(() => tester.binding.setSurfaceSize(null));
          final clock = TestClock();
          final feed = RfFeed(autoStation: true, clock: clock);
          addTearDown(feed.dispose);
          await tester.pumpWidget(host(feed));
          await tester.pump();
          await openDiagnostic(tester);
          expect(find.text('Balayage RF (BLE + Wi-Fi)'), findsOneWidget);
          expect(find.text('Aucun bilan RF reçu.'), findsOneWidget);

          feed.socket
            ..emit(
              'rf_scan_result',
              rfScanData(seq: 1, origin: 'probe', mode: 'fast', wifiOk: false),
            )
            ..emit('rf_scan_result', rfScanData(seq: 2, ble: 0, bleClose: 0))
            ..emit(
              'rf_scan_result',
              rfScanData(seq: 3, timestampMs: 1765030060000),
            );
          await tester.pump();
          await tester.ensureVisible(find.text('Balayage RF (BLE + Wi-Fi)'));
          expect(find.text('$rfCloseLabel · 2'), findsOneWidget);
          expect(find.text('$rfCloseLabel · 1'), findsOneWidget);
          expect(find.text('Points d’accès / Hotspots'), findsOneWidget);
          expect(
            find.text('Infrastructure · jamais comptée comme appareil'),
            findsOneWidget,
          );
          expect(find.text('Signal max · −58 dBm'), findsOneWidget);
          expect(find.text('Signal max · −62 dBm'), findsOneWidget);
          expect(find.textContaining('Origine QG'), findsOneWidget);
          expect(find.textContaining('11 canaux · 20 s'), findsOneWidget);
          expect(find.text('Bilans précédents (2)'), findsOneWidget);
          expectNoLayoutError(tester);

          await tester.ensureVisible(find.text('Bilans précédents (2)'));
          await tester.tap(find.text('Bilans précédents (2)'));
          await tester.pumpAndSettle();
          expect(
            find.text('BLE 7 (proches 2) · Wi-Fi — · AP —'),
            findsOneWidget,
          );
          expect(find.text('incomplet'), findsOneWidget);
          expectNoLayoutError(tester);

          // Commande 1-clic : progression et mention honnête.
          await tester.ensureVisible(find.text(RfScanMode.fast.label));
          await tester.tap(find.text(RfScanMode.fast.label));
          await tester.pump();
          expect(jsonDecode(feed.socket.sent.last as String), {
            'type': 'trigger_rf_scan',
            'mode': 'fast',
          });
          feed.socket.emit('rf_scan_status', {
            'state': 'requested',
            'mode': 'fast',
            'timestamp_ms': 0,
          });
          await tester.pump();
          expect(
            find.text('Balayage RF en cours · capteurs en veille… · ~12 s'),
            findsOneWidget,
          );
          expect(
            find.text('Commande transmise à la Passerelle · sans AR radio'),
            findsOneWidget,
          );
          expect(find.text('EN COURS'), findsOneWidget);
          final fast = tester.widget<FilledButton>(
            find.byKey(const ValueKey('rf-scan-fast')),
          );
          expect(fast.onPressed, isNull);
          await openOperator(tester);
          expect(
            find.text('Balayage RF en cours · la Sonde n’écoute pas la LoRa.'),
            findsOneWidget,
          );
          expectNoLayoutError(tester);
          await drain(tester);
        },
      );

      testWidgets(
        'Sonde USB-OTG : Wi-Fi indisponible signalé en ambre à ${size.width.toInt()} px',
        (tester) async {
          await tester.binding.setSurfaceSize(size);
          addTearDown(() => tester.binding.setSurfaceSize(null));
          final probe = FakeProbeLink(attached: [espressifProbe]);
          final feed = RfFeed(probe: probe);
          addTearDown(feed.dispose);
          await tester.pumpWidget(host(feed));
          await tester.pump();
          await openDiagnostic(tester);
          expect(find.text('PRÊT'), findsOneWidget);

          await tester.ensureVisible(find.text(RfScanMode.full.label));
          await tester.tap(find.text(RfScanMode.full.label));
          await tester.pump();
          expect(decoded(probe.written.single), 'SCAN_RF:FULL\n');
          await openOperator(tester);
          expect(
            find.text(
              'Balayage RF en cours · LoRa en veille, envoi possible après le bilan.',
            ),
            findsOneWidget,
          );
          await openDiagnostic(tester);

          probe.deliver(
            rfScanBytes(
              flags: 0x13,
              wifi: 0,
              wifiRssi: -127,
              aps: 0,
              channels: 0,
            ),
          );
          await tester.pump();
          expect(
            find.text(
              'Wi-Fi indisponible · bilan BLE seul · Balayage interrompu · résultat partiel',
            ),
            findsOneWidget,
          );
          expect(find.textContaining('Origine Moto'), findsOneWidget);
          expect(find.text('Non mesuré'), findsOneWidget);
          expect(find.text('$rfCloseLabel · 1'), findsOneWidget);
          expect(
            find.textContaining('Nouveau balayage possible dans'),
            findsOneWidget,
          );
          expectNoLayoutError(tester);
          await drain(tester);
        },
      );
    }

    testWidgets('Démo : carte absente', (tester) async {
      final feed = RfFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      await openDiagnostic(tester);
      expect(find.byType(RfScanPanel), findsNothing);
      await drain(tester);
    });
  });
}
