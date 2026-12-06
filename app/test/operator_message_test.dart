import 'dart:convert';

import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/operator_message.dart';
import 'package:blindstorm/operator_panel.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/fakes.dart';

const stationUrl = 'ws://127.0.0.1:8765';

/// Flux réel entouré de doublures ; captures Démo inutiles ici.
class OperatorFeed extends BlindStormFeed {
  factory OperatorFeed({FakeProbeLink? probe, bool autoStation = false}) =>
      OperatorFeed._(
        probe ?? FakeProbeLink(supported: false),
        <FakeSocket>[],
        autoStation,
      );

  OperatorFeed._(this.probe, this.sockets, this.autoStation)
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

Map<String, dynamic> operatorData(
  String text, {
  int seq = 42,
  int node = 7,
  int timestampMs = 1765030000000,
  int? rssi = -97,
  double? snr = -5.5,
}) => {
  'node_id': node,
  'msg_seq': seq,
  'text': text,
  'timestamp_ms': timestampMs,
  'rssi': rssi,
  'snr': snr,
};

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

void expectNoLayoutError(WidgetTester tester) {
  final error = tester.takeException();
  expect(
    error,
    isNull,
    reason: error is FlutterError ? error.toStringDeep() : null,
  );
}

void main() {
  group('Texte transmis (48 octets UTF-8, même règle que la Sonde)', () {
    test('nettoyage : contrôles, espaces de bord, ligne unique', () {
      expect(
        sanitizeOperatorText('  Victime\nlocalisée\t '),
        'Victime localisée',
      );
      expect(sanitizeOperatorText(' \r\n '), isEmpty);
      expect(
        decoded(operatorCommand('Besoin médical')),
        'MSG:Besoin médical\n',
      );
    });

    test('troncature sans couper un caractère multi-octets', () {
      expect(utf8Length(sanitizeOperatorText('é' * 30)), 48);
      expect(sanitizeOperatorText('${'a' * 47}é'), 'a' * 47);
      expect(sanitizeOperatorText('${'a' * 46}€'), 'a' * 46);
      expect(sanitizeOperatorText('${'a' * 45}€'), '${'a' * 45}€');
      expect(sanitizeOperatorText('${'a' * 46}🚑'), 'a' * 46);
      expect(utf8Length(sanitizeOperatorText('x' * 200)), 48);
      for (final text in quickOperatorMessages) {
        expect(sanitizeOperatorText(text), text);
        expect(utf8Length(text), lessThanOrEqualTo(operatorTextMaxBytes));
      }
    });

    test('saisie bornée en octets', () {
      const formatter = Utf8LengthLimitingFormatter(4);
      final value = formatter.formatEditUpdate(
        TextEditingValue.empty,
        const TextEditingValue(
          text: 'aéé',
          selection: TextSelection.collapsed(offset: 3),
        ),
      );
      expect(value.text, 'aé');
      expect(value.selection.baseOffset, 2);
    });
  });

  group('Vue Sonde · écriture MSG: sur le port USB-OTG', () {
    testWidgets('envoi, délai anti-rafale de 3 s et port fermé', (
      tester,
    ) async {
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final feed = OperatorFeed(probe: probe);
      addTearDown(feed.dispose);
      await feed.start();
      expect(feed.probeOpen, isTrue);

      expect(await feed.sendOperatorMessage(' Victime localisée '), isTrue);
      expect(probe.written.map(decoded), ['MSG:Victime localisée\n']);
      expect(
        feed.operatorStatus,
        'Transmis à la Sonde · « Victime localisée »',
      );
      expect(feed.operatorFailed, isFalse);

      // Anti-rafale : refus silencieux pendant 3 s.
      expect(feed.canSendOperatorMessage, isFalse);
      expect(await feed.sendOperatorMessage('Besoin médical'), isFalse);
      expect(probe.written, hasLength(1));
      await tester.pump(const Duration(milliseconds: 2999));
      expect(feed.operatorCoolingDown, isTrue);
      await tester.pump(const Duration(milliseconds: 1));
      expect(feed.canSendOperatorMessage, isTrue);

      // Écriture en échec : retour d’erreur explicite.
      probe.writeError = PlatformException(
        code: 'io',
        message: 'câble arraché',
      );
      expect(await feed.sendOperatorMessage('Accès bloqué'), isFalse);
      expect(feed.operatorStatus, 'Échec de l’écriture USB : câble arraché');
      expect(feed.operatorFailed, isTrue);
      await tester.pump(BlindStormFeed.operatorCooldown);

      // Port fermé : rien n’est écrit.
      probe.writeError = null;
      await feed.disconnectProbe();
      expect(await feed.sendOperatorMessage('Zone sécurisée'), isFalse);
      expect(feed.operatorStatus, 'Port USB fermé · message non transmis.');
      expect(probe.written, hasLength(1));
      expect(await feed.sendOperatorMessage('   '), isFalse);
    });

    for (final size in const [Size(375, 812), Size(1440, 900)]) {
      testWidgets('bouton 1-clic et saisie libre à ${size.width.toInt()} px', (
        tester,
      ) async {
        await tester.binding.setSurfaceSize(size);
        addTearDown(() => tester.binding.setSurfaceSize(null));
        final probe = FakeProbeLink(attached: [espressifProbe]);
        final feed = OperatorFeed(probe: probe);
        addTearDown(feed.dispose);
        await tester.pumpWidget(host(feed));
        await tester.pump();
        expect(find.text('Message au QG (LoRa)'), findsOneWidget);
        expect(find.text('Messages terrain (LoRa)'), findsNothing);

        await tester.ensureVisible(find.text('Victime localisée'));
        await tester.tap(find.text('Victime localisée'));
        await tester.pump();
        expect(probe.written.map(decoded), ['MSG:Victime localisée\n']);
        expect(
          find.text('Transmis à la Sonde · « Victime localisée »'),
          findsOneWidget,
        );
        expect(find.text('Patientez'), findsOneWidget);
        await tester.pump(BlindStormFeed.operatorCooldown);

        await tester.enterText(
          find.byKey(const ValueKey('operator-text')),
          'Deux blessés sous la dalle',
        );
        await tester.pump();
        expect(find.text('27/48'), findsOneWidget);
        await tester.tap(find.text('Envoyer'));
        await tester.pump();
        expect(decoded(probe.written.last), 'MSG:Deux blessés sous la dalle\n');
        expect(find.text('Deux blessés sous la dalle'), findsNothing);
        expectNoLayoutError(tester);

        await tester.runAsync(feed.disconnectProbe);
        await tester.pump(BlindStormFeed.operatorCooldown);
        expect(
          find.text('Port USB fermé · ouvrez la Sonde pour transmettre.'),
          findsOneWidget,
        );
        final button = tester.widget<OutlinedButton>(
          find.widgetWithText(OutlinedButton, 'Besoin médical'),
        );
        expect(button.onPressed, isNull);
        await tester.pumpWidget(const SizedBox());
      });
    }
  });

  group('Vue Station (QG) · réception operator_message', () {
    testWidgets('message diffusé puis reprise d’état sans doublon', (
      tester,
    ) async {
      final feed = OperatorFeed();
      addTearDown(feed.dispose);
      feed.connect(stationUrl);
      // Reprise d’état : du plus ancien au plus récent.
      feed.socket
        ..emit('status', {'scenario': null, 'serial_connected': true})
        ..emit('operator_message', operatorData('Victime localisée'))
        ..emit('operator_message', operatorData('Besoin médical', seq: 43));
      await tester.pump();
      expect(feed.operatorMessages.map((m) => m.text), [
        'Besoin médical',
        'Victime localisée',
      ]);
      final latest = feed.operatorMessages.first;
      expect((latest.nodeId, latest.msgSeq), (7, 43));
      expect((latest.rssi, latest.snr), (-97, -5.5));
      expect(latest.time.millisecondsSinceEpoch, 1765030000000);

      // Plafond de 20 messages.
      for (var seq = 0; seq < 25; seq++) {
        feed.socket.emit('operator_message', operatorData('M$seq', seq: seq));
      }
      await tester.pump();
      expect(feed.operatorMessages, hasLength(20));
      expect(feed.operatorMessages.first.text, 'M24');

      // Station perdue : repli Démo sans messages ; la reconnexion les rejoue.
      await feed.socket.sink.close();
      await tester.pump();
      expect(feed.stationActive, isFalse);
      expect(feed.operatorMessages, isEmpty);
      await tester.pump(const Duration(seconds: 3));
      feed.socket
        ..emit('status', {'scenario': null, 'serial_connected': true})
        ..emit('operator_message', operatorData('Victime localisée'));
      await tester.pump();
      expect(feed.operatorMessages.map((m) => m.text), ['Victime localisée']);
      feed.useDemo();
    });

    for (final size in const [Size(375, 812), Size(1440, 900)]) {
      testWidgets('panneau Messages terrain à ${size.width.toInt()} px', (
        tester,
      ) async {
        await tester.binding.setSurfaceSize(size);
        addTearDown(() => tester.binding.setSurfaceSize(null));
        final feed = OperatorFeed(autoStation: true);
        addTearDown(feed.dispose);
        await tester.pumpWidget(host(feed));
        await tester.pump();
        expect(find.text('Messages terrain (LoRa)'), findsOneWidget);
        expect(
          find.text('Aucun message terrain reçu · écoute LoRa active.'),
          findsOneWidget,
        );
        expect(find.text('Message au QG (LoRa)'), findsNothing);

        for (var seq = 0; seq < 6; seq++) {
          feed.socket.emit(
            'operator_message',
            operatorData(
              seq == 5 ? 'Accès bloqué côté nord, passer par l’est' : 'M$seq',
              seq: seq,
              timestampMs: 1765030000000 + seq * 1000,
            ),
          );
        }
        await tester.pump();
        await tester.ensureVisible(find.text('Messages terrain (LoRa)'));
        expect(find.text('6 REÇUS'), findsOneWidget);
        expect(
          find.text('Accès bloqué côté nord, passer par l’est'),
          findsOneWidget,
        );
        expect(find.textContaining('· Sonde 7'), findsNWidgets(5));
        expect(find.text('RSSI −97 dBm · SNR −5,5 dB'), findsNWidgets(5));
        expect(find.text('M0'), findsNothing, reason: '5 visibles en compact');
        await tester.ensureVisible(find.text('Afficher les 6 messages'));
        await tester.tap(find.text('Afficher les 6 messages'));
        await tester.pump();
        expect(find.text('M0'), findsOneWidget);
        expectNoLayoutError(tester);
        await tester.pumpWidget(const SizedBox());
      });
    }

    testWidgets('mode Démo : aucun panneau de messagerie', (tester) async {
      final feed = OperatorFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      expect(find.byType(FieldMessagesPanel), findsNothing);
      expect(find.byType(OperatorComposer), findsNothing);
      await tester.pumpWidget(const SizedBox());
    });
  });
}
