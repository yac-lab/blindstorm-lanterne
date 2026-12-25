import 'dart:convert';

import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/sensor_mute.dart';
import 'package:blindstorm/sensor_mute_panel.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/console.dart' hide expectNoLayoutError;
import 'support/fakes.dart';

const stationUrl = 'ws://127.0.0.1:8765';
const resetLine = 'MUTE:PIEZO=0\nMUTE:RADAR=0\nMUTE:IMU=0\n';

/// Flux réel entouré de doublures ; captures Démo inutiles ici.
class MuteFeed extends BlindStormFeed {
  factory MuteFeed({FakeProbeLink? probe, bool autoStation = false}) =>
      MuteFeed._(
        probe ?? FakeProbeLink(supported: false),
        <FakeSocket>[],
        autoStation,
      );

  MuteFeed._(this.probe, this.sockets, this.autoStation)
    : super(
        player: FakeVoicePlayer(),
        probe: probe,
        connector: (uri) {
          final socket = FakeSocket();
          sockets.add(socket);
          return socket;
        },
        stationSupported: !probe.supported,
      );

  final FakeProbeLink probe;
  final List<FakeSocket> sockets;
  final bool autoStation;

  FakeSocket get socket => sockets.last;

  @override
  Future<void> start() async {
    if (probe.supported) await refreshProbes(connect: true);
    if (autoStation) {
      connect(stationUrl);
      socket.emit('status', {'scenario': null, 'serial_connected': true});
    }
  }
}

String decoded(Uint8List bytes) => utf8.decode(bytes);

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

void expectNoLayoutError(WidgetTester tester) {
  final error = tester.takeException();
  expect(
    error,
    isNull,
    reason: error is FlutterError ? error.toStringDeep() : null,
  );
}

Future<void> drain(WidgetTester tester) async {
  await tester.pumpWidget(const SizedBox());
  await tester.pump(const Duration(minutes: 2));
}

void main() {
  group('Commandes MUTE: (même syntaxe que src/main.cpp)', () {
    test('lignes exactes, noms reconnus et remise à zéro groupée', () {
      expect(
        decoded(ProbeSensor.piezo.command(muted: true)),
        'MUTE:PIEZO=1\n',
      );
      expect(
        decoded(ProbeSensor.piezo.command(muted: false)),
        'MUTE:PIEZO=0\n',
      );
      expect(
        decoded(ProbeSensor.radar.command(muted: true)),
        'MUTE:RADAR=1\n',
      );
      expect(decoded(ProbeSensor.imu.command(muted: true)), 'MUTE:IMU=1\n');
      expect(decoded(sensorsActiveCommand()), resetLine);
      expect(ProbeSensor.parse('PIEZO'), ProbeSensor.piezo);
      expect(ProbeSensor.parse(' radar '), ProbeSensor.radar);
      expect(ProbeSensor.parse('Imu'), ProbeSensor.imu);
      expect(ProbeSensor.parse('LIDAR'), isNull);
      expect(ProbeSensor.piezo.mutedLabel, 'Piézo coupé');
    });
  });

  group('Vue Sonde · écriture MUTE: sur le port USB-OTG', () {
    testWidgets('coupure, réactivation, capteur inconnu et port fermé', (
      tester,
    ) async {
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final feed = MuteFeed(probe: probe);
      addTearDown(feed.dispose);
      await feed.start();
      expect(feed.probeOpen, isTrue);
      expect(feed.sensorMuteAvailable, isTrue);
      expect(feed.mutedSensors, isEmpty, reason: 'tous actifs à l’ouverture');
      expect(probe.written, isEmpty, reason: 'aucune écriture superflue');

      expect(await feed.setSensorMute('PIEZO', true), isTrue);
      expect(probe.written.map(decoded), ['MUTE:PIEZO=1\n']);
      expect(feed.isSensorMuted(ProbeSensor.piezo), isTrue);

      expect(await feed.setSensorMute('PIEZO', false), isTrue);
      expect(decoded(probe.written.last), 'MUTE:PIEZO=0\n');
      expect(feed.isSensorMuted(ProbeSensor.piezo), isFalse);

      expect(await feed.setSensorMute('RADAR', true), isTrue);
      expect(await feed.setSensorMute('IMU', true), isTrue);
      expect(probe.written.skip(2).map(decoded), [
        'MUTE:RADAR=1\n',
        'MUTE:IMU=1\n',
      ]);
      expect(feed.mutedSensors, {ProbeSensor.radar, ProbeSensor.imu});

      // Capteur inconnu : rien n’est écrit.
      expect(await feed.setSensorMute('LIDAR', true), isFalse);
      expect(probe.written, hasLength(4));

      // Écriture en échec : état inchangé, retour ambre explicite.
      probe.writeError = PlatformException(code: 'io', message: 'câble arraché');
      expect(await feed.setSensorMute('PIEZO', true), isFalse);
      expect(feed.isSensorMuted(ProbeSensor.piezo), isFalse);
      expect(feed.sensorMuteStatus, 'Échec de l’écriture USB : câble arraché');
      probe.writeError = null;

      // « Fermer le port » : la Sonde, qui continue d’émettre en LoRa, est
      // remise « tous actifs » avant la fermeture ; interrupteurs remis à zéro.
      await feed.disconnectProbe();
      expect(decoded(probe.written.last), resetLine);
      expect(probe.closes, 1);
      expect(feed.mutedSensors, isEmpty);
      expect(feed.sensorMuteStatus, isNull);

      // Port fermé : aucune écriture.
      final count = probe.written.length;
      expect(await feed.setSensorMute('RADAR', true), isFalse);
      expect(feed.sensorMuteStatus, 'Port USB fermé · capteurs inchangés.');
      expect(probe.written, hasLength(count));

      // Réouverture : Sonde déjà remise à zéro, aucune écriture répétée.
      await feed.connectProbe(espressifProbe);
      expect(feed.probeOpen, isTrue);
      expect(feed.mutedSensors, isEmpty);
      expect(feed.sensorMuteStatus, isNull);
      expect(probe.written, hasLength(count));
    });

    testWidgets('débranchement : interrupteurs remis à zéro, Sonde resynchronisée', (
      tester,
    ) async {
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final feed = MuteFeed(probe: probe);
      addTearDown(feed.dispose);
      await feed.start();

      expect(await feed.setSensorMute('PIEZO', true), isTrue);
      expect(await feed.setSensorMute('RADAR', true), isTrue);
      expect(feed.mutedSensors, hasLength(2));

      // Débranchement subi : aucune écriture possible, interrupteurs à zéro.
      probe.unplug();
      await tester.pump();
      expect(feed.probeOpen, isFalse);
      expect(feed.mutedSensors, isEmpty);
      expect(probe.written, hasLength(2));

      // Rebranchement : réouverture automatique et remise à zéro de la Sonde
      // (elle a pu rester alimentée et masquée).
      probe.plug();
      await tester.pump();
      expect(feed.probeOpen, isTrue);
      expect(feed.mutedSensors, isEmpty);
      expect(probe.written.map(decoded), [
        'MUTE:PIEZO=1\n',
        'MUTE:RADAR=1\n',
        resetLine,
      ]);

      // Remise à zéro confirmée : une nouvelle réouverture n’écrit plus rien.
      probe.unplug();
      await tester.pump();
      probe.plug();
      await tester.pump();
      expect(feed.probeOpen, isTrue);
      expect(probe.written, hasLength(3));
    });
  });

  group('Ligne « Capteurs actifs »', () {
    for (final size in const [Size(375, 812), Size(1440, 900)]) {
      testWidgets('puces Piézo · Radar · IMU à ${size.width.toInt()} px', (
        tester,
      ) async {
        await tester.binding.setSurfaceSize(size);
        addTearDown(() => tester.binding.setSurfaceSize(null));
        final probe = FakeProbeLink(attached: [espressifProbe]);
        final feed = MuteFeed(probe: probe);
        addTearDown(feed.dispose);
        await tester.pumpWidget(host(feed));
        await tester.pump();
        expect(find.byType(SensorMutePanel), findsNothing);
        await openDiagnostic(tester);
        expect(find.text('Capteurs actifs'), findsOneWidget);
        expect(find.text('TOUS ACTIFS'), findsOneWidget);
        for (final label in ['Piézo', 'Radar', 'IMU']) {
          expect(
            find.descendant(
              of: find.byType(SensorMutePanel),
              matching: find.text(label),
            ),
            findsOneWidget,
          );
        }

        final piezo = find.byKey(const ValueKey('sensor-mute-piezo'));
        await tester.ensureVisible(piezo);
        await tester.tap(piezo);
        await tester.pump();
        expect(probe.written.map(decoded), ['MUTE:PIEZO=1\n']);
        expect(find.text('Piézo coupé'), findsOneWidget);
        expect(find.text('1 COUPÉ'), findsOneWidget);
        // Couleur du texte animée par le bouton (200 ms) : état final.
        await tester.pump(const Duration(milliseconds: 300));
        final label = tester.widget<Text>(find.text('Piézo coupé'));
        final style = DefaultTextStyle.of(
          tester.element(find.text('Piézo coupé')),
        ).style.merge(label.style);
        expect(style.color, amber, reason: 'silence volontaire en ambre');
        expect(
          find.textContaining('Silence volontaire · capteur coupé'),
          findsOneWidget,
        );
        expectNoLayoutError(tester);

        await tester.tap(find.byKey(const ValueKey('sensor-mute-radar')));
        await tester.pump();
        expect(find.text('Radar coupé'), findsOneWidget);
        expect(find.text('2 COUPÉS'), findsOneWidget);

        await tester.tap(piezo);
        await tester.pump();
        expect(decoded(probe.written.last), 'MUTE:PIEZO=0\n');
        expect(find.text('Piézo'), findsOneWidget);
        expect(find.text('1 COUPÉ'), findsOneWidget);
        expectNoLayoutError(tester);

        // Port fermé : puces désactivées, libellés remis à « actif ».
        await tester.runAsync(feed.disconnectProbe);
        await tester.pump();
        expect(find.text('PORT FERMÉ'), findsOneWidget);
        expect(find.text('Radar'), findsOneWidget);
        final button = tester.widget<ButtonStyleButton>(
          find.byKey(const ValueKey('sensor-mute-imu')),
        );
        expect(button.onPressed, isNull);
        await drain(tester);
      });
    }

    testWidgets('Démo et Station : ligne absente', (tester) async {
      final demo = MuteFeed();
      addTearDown(demo.dispose);
      await tester.pumpWidget(host(demo));
      await tester.pump();
      await openDiagnostic(tester);
      expect(demo.sensorMuteAvailable, isFalse);
      expect(find.byType(SensorMutePanel), findsNothing);
      expect(await demo.setSensorMute('PIEZO', true), isFalse);
      await drain(tester);

      final station = MuteFeed(autoStation: true);
      addTearDown(station.dispose);
      await tester.pumpWidget(host(station));
      await tester.pump();
      await openDiagnostic(tester);
      expect(station.stationActive, isTrue);
      expect(station.sensorMuteAvailable, isFalse);
      expect(find.byType(SensorMutePanel), findsNothing);
      expect(station.socket.sent, isEmpty);
      await drain(tester);
    });
  });
}
