import 'dart:convert';
import 'dart:math' as math;

import 'package:blindstorm/alert_frame.dart';
import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/operator_message.dart';
import 'package:blindstorm/operator_panel.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/console.dart' hide expectNoLayoutError;
import 'support/fakes.dart';
import 'support/frames.dart';

const stationUrl = 'ws://127.0.0.1:8765';

/// Flux réel entouré de doublures ; captures Démo inutiles ici.
class OperatorFeed extends BlindStormFeed {
  factory OperatorFeed({
    FakeProbeLink? probe,
    bool autoStation = false,
    DateTime Function()? clock,
  }) => OperatorFeed._(
    probe ?? FakeProbeLink(supported: false),
    <FakeSocket>[],
    autoStation,
    clock,
  );

  OperatorFeed._(
    this.probe,
    this.sockets,
    this.autoStation,
    DateTime Function()? clock,
  ) : super(
        player: FakeVoicePlayer(),
        probe: probe,
        connector: (uri) {
          final socket = FakeSocket();
          sockets.add(socket);
          return socket;
        },
        clock: clock,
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

/// Envoi QG → Sonde diffusé par la Station (`direction: "qg_to_probe"`).
Map<String, dynamic> qgData(String text, {int timestampMs = 1765030005000}) => {
  'direction': 'qg_to_probe',
  'node_id': 0,
  'msg_seq': null,
  'text': text,
  'timestamp_ms': timestampMs,
  'rssi': null,
  'snr': null,
};

/// Événements du flux USB, lisibles dans un `expect`.
String describe(Object event) => switch (event) {
  AlertFrameV2(:final seq) => 'alerte $seq',
  DownlinkFrame(:final msgSeq, :final text) => 'QG $msgSeq $text',
  _ => '?',
};

List<Object> feedInChunks(ProbeUsbStream stream, List<int> bytes, int size) => [
  for (var start = 0; start < bytes.length; start += size)
    ...stream.feed(bytes.sublist(start, math.min(start + size, bytes.length))),
];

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
        expect(find.text('Messages au QG'), findsOneWidget);
        expect(find.text('Messages à la Sonde'), findsNothing);

        await tester.ensureVisible(find.text('Victime localisée'));
        await tester.tap(find.text('Victime localisée'));
        await tester.pump();
        expect(probe.written.map(decoded), ['MSG:Victime localisée\n']);
        const sent = 'Transmis à la Sonde · « Victime localisée »';
        expect(find.text(sent), findsOneWidget);

        // Texte libre : messagerie complète, sur le même état d’envoi.
        await openMessaging(tester);
        expect(inDialog(find.text('Message au QG (LoRa)')), findsOneWidget);
        expect(inDialog(find.text(sent)), findsOneWidget);
        expect(inDialog(find.text('Patientez')), findsOneWidget);
        await tester.pump(BlindStormFeed.operatorCooldown);

        await tester.enterText(
          find.byKey(const ValueKey('operator-text')),
          'Deux blessés sous la dalle',
        );
        // Panneau refermé en cours de saisie : le texte est gardé.
        await closePanel(tester);
        await openMessaging(tester);
        expect(find.text('27/48'), findsOneWidget);
        await tester.tap(find.text('Envoyer'));
        await tester.pump();
        expect(decoded(probe.written.last), 'MSG:Deux blessés sous la dalle\n');
        expect(find.text('Deux blessés sous la dalle'), findsNothing);
        expectNoLayoutError(tester);

        await closePanel(tester);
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

      // Station perdue : le fil reste lisible. La reconnexion rejoue les 20
      // derniers messages : aucun doublon, et le nouveau arrive en tête.
      await feed.socket.sink.close();
      await tester.pump();
      expect(feed.stationActive, isFalse);
      expect(feed.operatorMessages, hasLength(20));
      await tester.pump(const Duration(seconds: 3));
      feed.socket.emit('status', {'scenario': null, 'serial_connected': true});
      for (var seq = 6; seq < 26; seq++) {
        feed.socket.emit('operator_message', operatorData('M$seq', seq: seq));
      }
      await tester.pump();
      expect(feed.operatorMessages.map((m) => m.text), [
        for (var seq = 25; seq >= 6; seq--) 'M$seq',
      ]);
      feed.useDemo();
      expect(feed.operatorMessages, isEmpty, reason: 'source quittée');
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
        const none = 'Aucun message terrain reçu · écoute LoRa active.';
        expect(find.text(none), findsOneWidget);
        await openMessaging(tester);
        expect(inDialog(find.text('Messages terrain (LoRa)')), findsOneWidget);
        expect(inDialog(find.text(none)), findsOneWidget);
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
        expect(find.text('6 REÇUS'), findsOneWidget);
        expect(
          inDialog(find.text('Accès bloqué côté nord, passer par l’est')),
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

        // Panneau fermé : le dernier message reste sur la Vue Opérateur.
        await closePanel(tester);
        expect(
          find.text('Accès bloqué côté nord, passer par l’est'),
          findsOneWidget,
        );
        await tester.pumpWidget(const SizedBox());
      });
    }

    testWidgets('mode Démo : aucun panneau de messagerie', (tester) async {
      final feed = OperatorFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      expect(find.byType(QuickMessages), findsNothing);
      expect(find.text('Messagerie LoRa'), findsNothing);
      expect(feed.canComposeToProbe, isFalse);
      expect(feed.sendToProbe('Restez en position'), isFalse);
      await tester.pumpWidget(const SizedBox());
    });
  });

  group('Sens QG → Sonde · trame FE 4E sur l’USB-OTG', () {
    test('vecteur de référence partagé avec le firmware et la Station', () {
      expect(downlinkBytes('Évacuez la zone'), downlinkGolden);
      final frame = DownlinkFrame.decode(downlinkGolden)!;
      expect(
        (frame.nodeId, frame.msgSeq, frame.text),
        (0, 42, 'Évacuez la zone'),
      );
      // CRC, champs ou texte altérés, sens Sonde → QG (FE 4D) : rejet.
      for (final index in [2, 3, 7, downlinkGolden.length - 1]) {
        final bad = Uint8List.fromList(downlinkGolden)..[index] ^= 0x01;
        expect(DownlinkFrame.decode(bad), isNull, reason: 'octet $index');
      }
      expect(
        DownlinkFrame.decode(downlinkBytes('Victime', magic1: 0x4d)),
        isNull,
      );
      expect(DownlinkFrame.decode(downlinkGolden.sublist(0, 22)), isNull);
      expect(DownlinkFrame.decode(downlinkBytes('a\u0007b')), isNull);
      expect(DownlinkFrame.decode(downlinkBytes('')), isNull);
      expect(DownlinkFrame.decode(downlinkBytes('B' * 48))!.text, 'B' * 48);
      expect(DownlinkFrame.decode(downlinkBytes('B' * 49)), isNull);
    });

    test(
      'FE 4E extraites avant le décodage 24 octets, resynchronisation intacte',
      () {
        // 17 octets de texte : 24 octets au CRC valide, jamais pris pour une alerte.
        final seventeen = downlinkBytes('Zone securisee 3!', seq: 43);
        expect(seventeen, hasLength(alertFrameSize));
        final corrupted = Uint8List.fromList(
          downlinkBytes('Restez en position', seq: 44),
        )..[8] ^= 0x01;
        final payload = [
          0x00, 0xfe, ...golden, ...downlinkGolden, ...corrupted, //
          ...golden, ...seventeen, 0x02, 0x01, ...frameBytes(seq: 7),
        ];
        for (final size in [1, 7, payload.length]) {
          final stream = ProbeUsbStream();
          final events = feedInChunks(stream, payload, size);
          expect(events.map(describe), [
            'alerte 4660',
            'QG 42 Évacuez la zone',
            'alerte 4660',
            'QG 43 Zone securisee 3!',
            'alerte 7',
          ], reason: 'fragments de $size octets');
          expect(stream.downlinkFrames, 2);
          expect(stream.alerts.validFrames, 3);
        }
      },
    );

    test('un octet FE interne à une Trame d’alerte ne la retarde jamais', () {
      // FE 4E dans seq, puis un CRC qui se termine par FE (dernier octet du bloc).
      final inner = frameBytes(seq: 0x4efe, uptime: 0x89100000);
      final crcEndsFe = Iterable.generate(
        0x10000,
        (seq) => frameBytes(seq: seq),
      ).firstWhere((frame) => frame.last == tacticalMagic0);
      final stream = ProbeUsbStream();
      for (final frame in [inner, crcEndsFe]) {
        final events = stream.feed(frame);
        expect(events, hasLength(1));
        expect(events.single, isA<AlertFrameV2>());
      }
      expect(stream.downlinkFrames, 0);
      expect(stream.alerts.bufferedBytes, 0);
    });

    for (final size in const [Size(375, 812), Size(1440, 900)]) {
      testWidgets(
        'Vue Sonde : consigne du QG affichée une fois, badge QG, à ${size.width.toInt()} px',
        (tester) async {
          await tester.binding.setSurfaceSize(size);
          addTearDown(() => tester.binding.setSurfaceSize(null));
          var now = DateTime(2026, 12, 6, 14, 3, 22); // heure locale affichée
          final probe = FakeProbeLink(attached: [espressifProbe]);
          final feed = OperatorFeed(probe: probe, clock: () => now);
          await tester.pumpWidget(host(feed));
          await tester.pump();
          expect(
            find.text('Aucune consigne du QG · écoute LoRa active.'),
            findsOneWidget,
          );

          // Trame coupée en deux lectures USB, puis Trame d’alerte et doublon.
          probe
            ..deliver(downlinkGolden.sublist(0, 9))
            ..deliver([...downlinkGolden.sublist(9), ...golden])
            ..deliver(downlinkGolden);
          await tester.pump();
          final order = find.text('Évacuez la zone');
          expect(order, findsNWidgets(2), reason: 'bandeau et messages');
          expect(inBanner(order), findsOneWidget);
          expect(find.text('QG · 14:03:22'), findsOneWidget);
          await openMessaging(tester);
          expect(inDialog(find.text('Évacuez la zone')), findsOneWidget);
          expect(find.text('QG'), findsOneWidget);
          expect(feed.operatorMessages.single.fromQg, isTrue);
          expect(feed.reading?.seq, 0x1234, reason: 'alerte toujours décodée');
          expect(feed.probeDecoder.validFrames, 1);
          expect(feed.probeDecoder.discardedBytes, 0);

          // Nouvelle consigne : en tête du fil ; même msg_seq après 5 s : accepté.
          now = now.add(const Duration(seconds: 2));
          probe.deliver(downlinkBytes('Restez en position', seq: 43));
          now = now.add(BlindStormFeed.downlinkDedupWindow);
          probe.deliver(downlinkGolden);
          await tester.pump();
          expect(feed.operatorMessages.map((m) => m.text), [
            'Évacuez la zone',
            'Restez en position',
            'Évacuez la zone',
          ]);
          expect(find.text('QG'), findsNWidgets(3));
          expect(
            find.descendant(
              of: find.byType(OperatorComposer),
              matching: find.textContaining('14:03:'),
            ),
            findsNWidgets(3),
          );
          expectNoLayoutError(tester);
          await tester.pumpWidget(const SizedBox());
          feed.dispose();
        },
      );
    }
  });

  group('Vue Station (QG) · envoi vers la Sonde', () {
    for (final size in const [Size(375, 812), Size(1440, 900)]) {
      testWidgets(
        'send_operator_message, délai de 3 s et retour honnête à ${size.width.toInt()} px',
        (tester) async {
          await tester.binding.setSurfaceSize(size);
          addTearDown(() => tester.binding.setSurfaceSize(null));
          final feed = OperatorFeed(autoStation: true);
          addTearDown(feed.dispose);
          await tester.pumpWidget(host(feed));
          await tester.pump();
          expect(find.text('Messages à la Sonde'), findsOneWidget);
          for (final text in quickStationMessages) {
            expect(find.widgetWithText(OutlinedButton, text), findsOneWidget);
          }

          await tester.ensureVisible(find.text('Restez en position'));
          await tester.tap(find.text('Restez en position'));
          await tester.pump();
          expect(feed.socket.sent.map((raw) => jsonDecode(raw as String)), [
            {'type': 'send_operator_message', 'text': 'Restez en position'},
          ]);
          expect(find.text('Envoi à la Station…'), findsOneWidget);
          expect(feed.sendToProbe('Évacuez la zone'), isFalse, reason: '3 s');
          await openMessaging(tester);
          expect(inDialog(find.text('Patientez')), findsOneWidget);

          // Diffusion de la Station : la ligne est écrite sur l’USB de la Passerelle.
          feed.socket.emit('operator_message', qgData('Restez en position'));
          await tester.pump();
          expect(
            inDialog(find.text(qgDeliveryNote)),
            findsNWidgets(2),
          ); // retour + fil
          expect(find.text('QG › SONDE'), findsNWidgets(2)); // bloc + fil
          expect(find.textContaining('· Toutes les Sondes'), findsOneWidget);
          expect(
            find.text('0 REÇU'),
            findsOneWidget,
            reason: 'envoi non compté',
          );

          // Saisie libre, refus de la Station signalé sans bandeau global.
          await tester.pump(BlindStormFeed.operatorCooldown);
          await tester.enterText(
            find.byKey(const ValueKey('station-text')),
            'Deux équipes en route',
          );
          // Panneau refermé en cours de saisie : le texte est gardé.
          await closePanel(tester);
          await openMessaging(tester);
          expect(find.text('22/48'), findsOneWidget);
          await tester.ensureVisible(find.text('Envoyer à la Sonde'));
          await tester.tap(find.text('Envoyer à la Sonde'));
          await tester.pump();
          expect(jsonDecode(feed.socket.sent.last as String), {
            'type': 'send_operator_message',
            'text': 'Deux équipes en route',
          });
          expect(find.text('Deux équipes en route'), findsNothing);
          feed.socket.emit('error', {
            'code': 'operator_message_failed',
            'reason': 'Écriture USB impossible',
          });
          await tester.pump();
          expect(
            inDialog(
              find.text('Message non transmis · Écriture USB impossible.'),
            ),
            findsOneWidget,
          );
          expect(feed.message, isNull);
          await closePanel(tester);

          // Passerelle perdue : envoi désactivé et signalé.
          await tester.pump(BlindStormFeed.operatorCooldown);
          feed.socket.emit('error', {'code': 'serial_lost'});
          await tester.pump();
          expect(
            find.text('Passerelle déconnectée · envoi impossible.'),
            findsOneWidget,
          );
          final quick = tester.widget<OutlinedButton>(
            find.widgetWithText(OutlinedButton, 'Évacuez la zone'),
          );
          expect(quick.onPressed, isNull);
          expect(feed.socket.sent, hasLength(2));
          expectNoLayoutError(tester);
          await tester.pumpWidget(const SizedBox());
        },
      );
    }

    test(
      'texte vide, Passerelle absente ou rejeu : rien n’est envoyé',
      () async {
        Future<void> delivered() => Future<void>.delayed(Duration.zero);
        final feed = OperatorFeed();
        addTearDown(feed.dispose);
        feed.connect(stationUrl);
        feed.socket.emit('status', {
          'scenario': null,
          'serial_connected': false,
        });
        await delivered();
        expect(feed.canComposeToProbe, isTrue);
        expect(feed.canSendToProbe, isFalse);
        expect(feed.sendToProbe('Reçu'), isFalse);
        expect(
          feed.operatorStatus,
          'Passerelle déconnectée · message non transmis.',
        );

        feed.socket.emit('status', {
          'scenario': null,
          'serial_connected': true,
        });
        await delivered();
        expect(feed.sendToProbe(' \n '), isFalse);
        expect(feed.operatorStatus, 'Message vide · rien n’a été transmis.');
        expect(feed.socket.sent, isEmpty);

        // Rejeu de la Station : aucune Passerelle, aucun bloc d’envoi.
        feed.socket.emit('status', {'scenario': 'auto'}, mode: 'replay');
        await delivered();
        expect(feed.canComposeToProbe, isFalse);
        expect(feed.sendToProbe('Reçu'), isFalse);
        expect(feed.socket.sent, isEmpty);
        feed.useDemo();
      },
    );

    for (final size in const [Size(375, 812), Size(1440, 900)]) {
      testWidgets(
        'fil bidirectionnel et reprise d’état à ${size.width.toInt()} px',
        (tester) async {
          await tester.binding.setSurfaceSize(size);
          addTearDown(() => tester.binding.setSurfaceSize(null));
          final feed = OperatorFeed(autoStation: true);
          addTearDown(feed.dispose);
          await tester.pumpWidget(host(feed));
          feed.socket
            ..emit('operator_message', operatorData('Victime localisée'))
            ..emit('operator_message', qgData('Reçu, renforts en route'))
            ..emit('operator_message', operatorData('Besoin médical', seq: 43));
          await tester.pump();
          expect(
            find.text('Besoin médical'),
            findsOneWidget,
            reason: 'dernier message reçu, sans ouvrir la messagerie',
          );
          await openMessaging(tester);
          expect(feed.operatorMessages.map((m) => (m.fromQg, m.text)), [
            (false, 'Besoin médical'),
            (true, 'Reçu, renforts en route'),
            (false, 'Victime localisée'),
          ]);
          expect(find.text('SONDE › QG'), findsNWidgets(2));
          expect(find.text('QG › SONDE'), findsNWidgets(2)); // bloc + fil
          expect(find.text('2 REÇUS'), findsOneWidget);
          expect(find.text('RSSI −97 dBm · SNR −5,5 dB'), findsNWidgets(2));
          expect(find.text(qgDeliveryNote), findsOneWidget);
          expect(feed.operatorMessages[1].msgSeq, isNull);
          expectNoLayoutError(tester);

          // Station perdue : le fil et les envois restent, désactivés.
          await closePanel(tester);
          await feed.socket.sink.close();
          await tester.pump();
          expect(feed.operatorMessages, hasLength(3));
          expect(
            find.text('Station injoignable · envoi impossible.'),
            findsOneWidget,
          );
          final quick = tester.widget<OutlinedButton>(
            find.widgetWithText(OutlinedButton, 'Évacuez la zone'),
          );
          expect(quick.onPressed, isNull);
          expectNoLayoutError(tester);

          // Reprise : la Station rejoue les deux sens, sans doublon.
          await tester.pump(const Duration(seconds: 3));
          feed.socket
            ..emit('status', {'scenario': null, 'serial_connected': true})
            ..emit('operator_message', operatorData('Victime localisée'))
            ..emit('operator_message', qgData('Reçu, renforts en route'));
          await tester.pump();
          expect(feed.operatorMessages, hasLength(3));
          expect(feed.operatorMessages[1].fromQg, isTrue);
          expect(
            feed.operatorStatus,
            isNull,
            reason: 'aucun envoi de ce poste',
          );
          feed.useDemo();
          await tester.pumpWidget(const SizedBox());
        },
      );
    }
  });
}
