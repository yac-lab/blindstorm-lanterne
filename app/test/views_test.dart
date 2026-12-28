import 'package:blindstorm/decision_panel.dart';
import 'package:blindstorm/display_state.dart';
import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/operator_panel.dart';
import 'package:blindstorm/operator_view.dart';
import 'package:blindstorm/rf_scan.dart';
import 'package:blindstorm/rf_scan_panel.dart';
import 'package:blindstorm/sensor_mute.dart';
import 'package:blindstorm/sensor_mute_panel.dart';
import 'package:blindstorm/status_line.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/console.dart';
import 'support/fakes.dart';
import 'support/frames.dart';

const phone = Size(375, 812);

/// Message de 48 octets, le plus long que la LoRa transporte.
const longMessage = 'Victimes sous la dalle nord, envoyez un treuil !';

/// Les cinq blocs de la Vue Opérateur, dans l’ordre de lecture.
Map<String, Rect> blocks(WidgetTester tester) => {
  for (final (name, type) in const [
    ('ligne d’état', StatusLine),
    ('décision', DecisionPanel),
    ('annonce', VoicePanel),
    ('alertes', RecentAlerts),
    ('messages', QuickMessages),
  ])
    name: tester.getRect(find.byType(type)),
};

/// Hauteur cachée, à atteindre en faisant défiler.
double hidden(WidgetTester tester) => tester
    .state<ScrollableState>(
      find.descendant(
        of: find.byType(Console),
        matching: find.byType(Scrollable),
      ),
    )
    .position
    .maxScrollExtent;

/// Chaque bloc est entier à l’écran, sans défilement ni débordement.
void expectOneScreen(WidgetTester tester, Size size, String state) {
  for (final MapEntry(key: name, value: rect) in blocks(tester).entries) {
    expect(
      rect.left >= 0 &&
          rect.top >= 0 &&
          rect.right <= size.width &&
          rect.bottom <= size.height,
      isTrue,
      reason: '$state : $name hors de l’écran, $rect',
    );
  }
  expect(hidden(tester), 0, reason: '$state : défilement nécessaire');
  expectNoLayoutError(tester, state);
}

/// Les cinq blocs se suivent de haut en bas, sans se recouvrir.
void expectOrdered(WidgetTester tester) {
  final rects = blocks(tester).values.toList();
  for (var i = 1; i < rects.length; i++) {
    expect(rects[i].top, greaterThanOrEqualTo(rects[i - 1].bottom));
  }
}

/// Texte de la ligne d’état, et non d’une autre carte.
Finder inStatus(String text) =>
    find.descendant(of: find.byType(StatusLine), matching: find.text(text));

Finder inDecision(String text) =>
    find.descendant(of: find.byType(DecisionPanel), matching: find.text(text));

extension on Bench {
  Future<void> status({String? journalError}) async {
    socket.emit('status', {
      'scenario': null,
      'serial_connected': true,
      'journal_error': ?journalError,
    });
    await settle();
  }

  Future<void> message(String text) async {
    socket.emit('operator_message', operatorData(text));
    await settle();
  }

  Future<void> regularKnocks() async {
    socket.emit('assessment', assessmentData());
    await settle();
  }
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  setUpAll(loadConsoleAssets);

  group('Vue Opérateur · un seul écran', () {
    testWidgets('375 × 812, Station : cinq blocs entiers que rien ne déplace', (
      tester,
    ) async {
      final bench = Bench(tester);
      await bench.open(phone);
      await bench.connect();
      expectOrdered(tester);
      final expected = blocks(tester);

      /// L’état attendu est bien affiché, et aucun bloc n’a bougé.
      void check(String state, {String? status, String? decision}) {
        if (status != null) expect(inStatus(status), findsOneWidget);
        if (decision != null) expect(inDecision(decision), findsOneWidget);
        expectOneScreen(tester, phone, state);
        expect(blocks(tester), expected, reason: 'bloc déplacé : $state');
      }

      check('attente', decision: 'Sonde en attente');
      await bench.frame();
      check('repos', status: 'Sonde reliée', decision: 'Rien détecté');
      await bench.frame(flags: 0);
      check('IMU', status: 'Posez la Sonde', decision: 'Posez la Sonde');
      await bench.frame(flags: 0x05, dist: null);
      check('radar', status: 'Radar sans signal');
      for (var i = 0; i < 2; i++) {
        await bench.frame(state: 'suspect', dist: 160);
      }
      check('indice', decision: 'Indice à vérifier');
      expect(inDecision(' · environ 1,5 m'), findsOneWidget);
      for (var i = 0; i < 2; i++) {
        await bench.frame(state: 'suspect', classification: 'structural_knock');
      }
      check('choc', decision: 'Écoute structurelle · choc à confirmer');

      await bench.alert();
      check('alerte', decision: 'Alerte confirmée');
      expect(find.text(announcement), findsOneWidget);
      await bench.regularKnocks();
      check(
        'frappes régulières',
        decision:
            'Frappes régulières, toutes les 3\u00a0s environ, '
            'sur les 30 dernières secondes.',
      );
      await bench.frame(flags: 0);
      check(
        'alerte maintenue, Sonde en mouvement',
        status: 'Posez la Sonde',
        decision: 'Alerte confirmée',
      );

      // Le cas le plus chargé : disque plein, trois alertes, message, envoi.
      await bench.status(journalError: 'Disque plein');
      await bench.message(longMessage);
      await bench.alert(classification: 'structural_knock');
      await bench.alert();
      await bench.alert(classification: 'dynamic');
      check('disque plein', status: 'Disque plein');
      expect(inStatus('Sonde reliée'), findsOneWidget);
      expect(find.text('Historique (4)'), findsOneWidget);
      expect(find.text(longMessage), findsOneWidget);
      await tapAndSettle(tester, find.text('Restez en position'));
      expect(bench.socket.sent, hasLength(1));
      check('envoi en cours');
      await tapAndSettle(tester, find.text('Activer le son'));
      expect(bench.feed.soundEnabled, isTrue);
      check('son actif', decision: 'Alerte confirmée');

      await bench.wait(const Duration(seconds: 7));
      check('muette', status: 'Sonde muette depuis 7 s');
      await bench.wait(const Duration(hours: 13, minutes: 20));
      check('muette depuis des heures', decision: 'Sonde muette');
      bench.socket.emit('error', {'code': 'serial_lost'});
      await bench.settle();
      check('Passerelle', status: 'Passerelle absente');
      await bench.cut();
      check('Station', status: 'Station injoignable');
      await bench.close();
    });

    testWidgets('375 × 812, Sonde USB-OTG : même écran, mêmes places', (
      tester,
    ) async {
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final bench = Bench(tester, probe: probe);
      await bench.open(phone);
      expectOrdered(tester);
      final expected = blocks(tester);
      var seq = 0;
      Future<void> frame({int cls = 0, int state = 0, int flags = 0x01}) async {
        await bench.wait(const Duration(seconds: 1));
        probe.deliver(
          frameBytes(
            seq: ++seq,
            uptime: seq * 1000,
            dist: 100,
            cls: cls,
            state: state,
            flags: flags,
          ),
        );
        await tester.pump();
      }

      void check(String state, {String? status, String? decision}) {
        if (status != null) expect(inStatus(status), findsOneWidget);
        if (decision != null) expect(inDecision(decision), findsOneWidget);
        expectOneScreen(tester, phone, state);
        expect(blocks(tester), expected, reason: 'bloc déplacé : $state');
      }

      check('port ouvert', decision: 'Sonde en attente');
      await frame();
      check('repos', status: 'Sonde reliée', decision: 'Rien détecté');
      await frame(cls: 2, state: 2);
      check('alerte', decision: 'Alerte confirmée');
      expect(find.text('Historique (1)'), findsOneWidget);
      probe.deliver(downlinkBytes('Restez en position'));
      await tester.pump();
      final order = find.text('Restez en position');
      expect(order, findsNWidgets(2), reason: 'bandeau et messages');
      expect(inBanner(order), findsOneWidget);
      check('consigne du QG');
      await tapAndSettle(tester, find.text('Victime localisée'));
      check('message transmis');
      await bench.wait(BlindStormFeed.operatorCooldown);
      expect(await bench.feed.sendOperatorMessage(longMessage), isTrue);
      await tester.pump();
      check('long message transmis', status: 'Sonde reliée');
      await bench.feed.triggerRfScan(RfScanMode.fast);
      await tester.pump();
      expect(find.textContaining('LoRa en veille'), findsOneWidget);
      check('balayage RF en cours');
      probe.deliver(rfScanBytes());
      await tester.pump();
      await bench.feed.setSensorMute(ProbeSensor.radar.wire, true);
      await bench.wait(DecisionSmoother.alertHold);
      await frame();
      check(
        'capteur coupé',
        status: 'Radar coupé · mesure partielle',
        decision: 'Mesure partielle',
      );
      probe.unplug();
      await bench.settle();
      check('débranchée', status: 'Sonde débranchée');
      await bench.close();
    });

    testWidgets('Barres Android comprises, et cibles tactiles de 48 px', (
      tester,
    ) async {
      final semantics = tester.ensureSemantics();
      final bench = Bench(tester);
      // État en haut, navigation par gestes en bas : 24 px chacune.
      const bars = EdgeInsets.symmetric(vertical: 24);
      await bench.open(phone, bars: bars);
      await bench.connect();
      await bench.alert();
      await bench.status(journalError: 'Disque plein');
      await bench.message(longMessage);
      expectOneScreen(tester, bars.deflateSize(phone) + bars.topLeft, 'barres');
      expect(blocks(tester)['ligne d’état']!.top, greaterThan(bars.top));
      for (final show in [bench.showOperator, bench.showDiagnostic]) {
        await show();
        await expectLater(tester, meetsGuideline(androidTapTargetGuideline));
        await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
      }
      semantics.dispose();
      await bench.close();
    });

    for (final size in const [
      Size(360, 740),
      Size(412, 915),
      Size(768, 1024),
      Size(1024, 768),
      Size(1366, 768),
      Size(1440, 900),
      Size(1920, 1080),
    ]) {
      final name = '${size.width.toInt()} × ${size.height.toInt()}';
      testWidgets('$name : stable, sans élément de diagnostic', (tester) async {
        final bench = Bench(tester);
        await bench.open(size);
        await bench.connect();
        final expected = blocks(tester);
        Future<void> check(String state) async {
          expect(blocks(tester), expected, reason: 'bloc déplacé : $state');
          if (size.width == 360) {
            // Plus petit que la cible : la page défile, mais l’essentiel reste
            // visible d’emblée.
            expect(expected['alertes']!.bottom, lessThan(size.height));
            expectNoLayoutError(tester, state);
          } else {
            expectOneScreen(tester, size, state);
          }
        }

        await check('attente');
        await bench.frame(flags: 0);
        await check('IMU');
        await bench.alert();
        await bench.regularKnocks();
        await bench.status(journalError: 'Disque plein');
        await bench.message(longMessage);
        await check('alerte, disque plein, message');
        await bench.wait(const Duration(seconds: 7));
        await check('muette');

        for (final type in const [
          RadarScope,
          GateProfile,
          LiveBadge,
          ImuIndicator,
          AssessmentSummary,
          SensorMutePanel,
          RfScanPanel,
        ]) {
          expect(find.byType(type), findsNothing, reason: '$type');
        }
        expect(find.textContaining('dist_cm'), findsNothing);
        expect(find.textContaining('seq'), findsNothing);

        if (size.width < 740) {
          expectOrdered(tester);
        } else {
          // Deux colonnes de même hauteur, la décision en premier et en grand.
          final decision = expected['décision']!;
          final voice = expected['annonce']!;
          expect(voice.left, greaterThan(decision.right));
          expect(voice.top, decision.top);
          expect(decision.height, greaterThan(voice.height));
          expect(expected['alertes']!.top, greaterThan(decision.bottom));
          expect(expected['messages']!.top, greaterThan(voice.bottom));
          expect(expected['messages']!.bottom, expected['alertes']!.bottom);
        }
        await bench.close();
      });
    }
  });

  group('Bascule Opérateur ↔ Diagnostic', () {
    testWidgets('même flux : ni coupure, ni alerte, ni message perdus', (
      tester,
    ) async {
      final bench = Bench(tester);
      await bench.open(phone);
      await bench.connect();
      await bench.feed.enableSound(replay: false);
      await bench.alert();
      expect(find.byType(OperatorView), findsOneWidget, reason: 'par défaut');
      final (reading, voice) = (bench.feed.reading, bench.feed.voice);
      final (played, stops) = (bench.player.played.length, bench.player.stops);

      await bench.showDiagnostic();
      expect(find.byType(OperatorView), findsNothing);
      expect(bench.feed.reading, same(reading));
      expect(bench.feed.voice, same(voice));
      expect(find.text('LIVE · 0 s'), findsOneWidget);
      expect(tester.widget<Badge>(find.byType(Badge)).isLabelVisible, isTrue);
      final dot = tester.getRect(
        find.descendant(
          of: find.byType(Badge),
          matching: find.byType(Container),
        ),
      );
      expect(
        dot.deflate(.5).overlaps(tester.getRect(find.text('Opérateur'))),
        isFalse,
        reason: 'le point rouge ne couvre pas le texte',
      );

      // Tout ce qui arrive pendant le Diagnostic est gardé.
      bench.player.finish();
      await bench.alert(classification: 'structural_knock');
      await bench.message('Besoin médical');
      await bench.status(journalError: 'Disque plein');
      await bench.frame();
      await bench.showOperator();
      expect(inDecision('Alerte confirmée'), findsOneWidget);
      expect(inDecision('vue il y a 1 s'), findsNothing);
      expect(inDecision('en cours'), findsOneWidget);
      expect(find.text('Historique (2)'), findsOneWidget);
      expect(find.text(' · Présence immobile'), findsOneWidget);
      expect(find.text('Besoin médical'), findsOneWidget);
      expect(inStatus('Disque plein'), findsOneWidget);
      expect(find.text('alerte en cours'), findsOneWidget);
      expect(bench.player.played, hasLength(played + 1), reason: '2 annonces');
      expect(bench.player.stops, stops, reason: 'lecture jamais coupée');

      for (var i = 0; i < 6; i++) {
        await (i.isEven ? bench.showDiagnostic() : bench.showOperator());
        await bench.frame();
      }
      expect(find.text('Rien détecté'), findsOneWidget);
      expect(tester.widget<Badge>(find.byType(Badge)).isLabelVisible, isFalse);
      expect(bench.sockets, hasLength(1), reason: 'aucune reconnexion');
      expect(bench.socket.closed, isFalse);
      expect(bench.socket.sent, isEmpty);
      expectNoLayoutError(tester, 'bascule');
      await bench.close();
    });

    testWidgets('Source accessible depuis les deux vues, sans place dédiée', (
      tester,
    ) async {
      final bench = Bench(tester);
      await bench.open(phone);
      for (final show in [bench.showOperator, bench.showDiagnostic]) {
        await show();
        expect(find.byType(ChoiceChip), findsNothing);
        await openSource(tester);
        expect(inDialog(find.byType(ChoiceChip)), findsNWidgets(2));
        await closePanel(tester);
        expect(find.byType(Dialog), findsNothing);
      }
      await bench.showOperator();
      await openSource(tester);
      await tester.enterText(
        inDialog(find.byType(TextField)),
        'ws://192.168.1.20:8765',
      );
      await tapAndSettle(tester, inDialog(find.text('Station locale')));
      expect(bench.sockets, hasLength(1));
      await bench.status();
      expect(
        inDialog(find.text('WebSocket · Station connectée')),
        findsOneWidget,
        reason: 'le panneau suit la connexion',
      );
      await closePanel(tester);
      expect(find.text('Station'), findsOneWidget);
      expect(inDecision('Sonde en attente'), findsOneWidget);

      // L’adresse saisie est gardée d’une ouverture à l’autre.
      await openSource(tester);
      expect(inDialog(find.text('ws://192.168.1.20:8765')), findsOneWidget);
      await tapAndSettle(tester, inDialog(find.text('Démo autonome')));
      expect(bench.feed.demoActive, isTrue);
      expect(bench.socket.closed, isTrue);
      await closePanel(tester);
      expect(find.text('Démo'), findsOneWidget);
      expectNoLayoutError(tester, 'Source');
      await bench.close();
    });

    testWidgets('Historique complet : ouvert d’un geste, tenu à jour', (
      tester,
    ) async {
      final bench = Bench(tester);
      await bench.open(phone);
      await bench.connect();
      expect(find.textContaining('Historique'), findsNothing);
      for (var i = 0; i < 5; i++) {
        await bench.alert();
      }
      // Trois alertes sur la vue, toutes dans l’historique.
      expect(find.text(' · Présence immobile'), findsNWidgets(3));
      await tapAndSettle(tester, find.byType(RecentAlerts));
      final rows = inDialog(find.text('Présence immobile'));
      expect(rows, findsNWidgets(5));
      expect(inDialog(find.text('ALERTE CONFIRMÉE')), findsOneWidget);
      await bench.alert();
      expect(rows, findsNWidgets(6));
      for (var i = 0; i < 6; i++) {
        await bench.frame();
      }
      expect(inDialog(find.text('ALERTE CONFIRMÉE')), findsNothing);
      await closePanel(tester);
      expect(find.text('Historique (6)'), findsOneWidget);
      expectNoLayoutError(tester, 'historique');
      await bench.close();
    });

    testWidgets('Retour Android : panneau, puis Vue Opérateur, puis sortie', (
      tester,
    ) async {
      final bench = Bench(tester);
      await bench.open(phone);
      await bench.connect();
      await bench.showDiagnostic();
      await openSource(tester);
      Future<bool> back() async {
        final handled = await tester.binding.handlePopRoute();
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 400));
        return handled;
      }

      expect(await back(), isTrue);
      expect(find.byType(Dialog), findsNothing);
      expect(find.byType(RadarScope), findsOneWidget, reason: 'Diagnostic');
      expect(await back(), isTrue, reason: 'l’application reste ouverte');
      expect(find.byType(OperatorView), findsOneWidget);
      expect(await back(), isFalse, reason: 'sortie laissée à Android');
      expect(bench.sockets.single.closed, isFalse);
      await bench.close();
    });
  });

  group('Vue Diagnostic · valeurs des capteurs', () {
    double opacity(WidgetTester tester) => tester
        .widget<Opacity>(find.byKey(const ValueKey('sensor-values')))
        .opacity;

    testWidgets('Sonde muette ou coupée : estompées et datées, puis reprise', (
      tester,
    ) async {
      final bench = Bench(tester);
      await bench.open(phone);
      await bench.connect();
      await bench.showDiagnostic();
      expect(find.text('AUCUNE MESURE'), findsOneWidget);
      void current() {
        expect(find.text('ACTUELLES'), findsOneWidget);
        expect(find.textContaining('PÉRIMÉES'), findsNothing);
        expect(find.textContaining('Dernières valeurs reçues'), findsNothing);
        expect(find.text('240\u00a0cm'), findsOneWidget);
        expect(opacity(tester), 1);
      }

      void outdated(String age, String time) {
        expect(find.text('ACTUELLES'), findsNothing);
        final badge = find.text('PÉRIMÉES · il y a $age');
        expect(tester.widget<Text>(badge).style!.color, amber);
        final notice = find.text(
          'Dernières valeurs reçues, à $time : état actuel inconnu.',
        );
        expect(tester.widget<Text>(notice).style!.color, amber);
        expect(
          find.text('240\u00a0cm'),
          findsOneWidget,
          reason: 'encore lisible',
        );
        expect(opacity(tester), lessThan(.6), reason: 'estompées');
      }

      await bench.frame(dist: 240);
      current();
      await bench.wait(const Duration(seconds: 5));
      current();
      await bench.wait(const Duration(seconds: 1));
      outdated('6 s', '09:00:01');
      await bench.wait(const Duration(minutes: 2));
      outdated('2 min 6 s', '09:00:01');
      await bench.frame(dist: 240);
      current();

      // Coupures : périmées tout de suite, sans attendre six secondes.
      bench.socket.emit('error', {'code': 'serial_lost'});
      await bench.settle();
      outdated('0 s', '09:02:08');
      await bench.cut();
      await bench.wait(const Duration(seconds: 1));
      outdated('1 s', '09:02:08');
      await bench.wait(const Duration(seconds: 2));
      await bench.status();
      outdated('3 s', '09:02:08');
      await bench.frame(dist: 240);
      current();
      expectNoLayoutError(tester, 'valeurs périmées');

      // Une autre source ne montre jamais les valeurs de la précédente.
      bench.feed.useDemo();
      await tester.pump();
      expect(find.text('AUCUNE MESURE'), findsOneWidget);
      expect(find.text('240\u00a0cm'), findsNothing);
      await bench.close();
    });

    testWidgets('Rejeu de la Station : jamais présentées comme actuelles', (
      tester,
    ) async {
      for (final size in const [phone, Size(1440, 900)]) {
        final bench = Bench(tester);
        await bench.open(size);
        bench.feed.connect('ws://127.0.0.1:8765');
        bench.socket
          ..emit('status', {'scenario': 'static'}, mode: 'replay')
          ..emit('telemetry', serialData(dist: 240), mode: 'replay');
        await bench.settle();
        expect(inStatus('Rejeu Station · données rejouées'), findsOneWidget);
        expect(find.byType(QuickMessages), findsNothing, reason: 'sans Sonde');
        expect(find.byType(DemoPanel), findsNothing);
        expect(hidden(tester), 0);
        await bench.showDiagnostic();
        expect(find.text('240\u00a0cm'), findsOneWidget);
        expect(find.text('REJOUÉES'), findsOneWidget);
        expect(find.text('ACTUELLES'), findsNothing);
        expect(find.text('Valeurs de la capture rejouée.'), findsOneWidget);
        expectNoLayoutError(tester, 'rejeu à $size');
        await bench.close();
      }
    });

    testWidgets('Capteur coupé : avertissement clair, jamais une mesure', (
      tester,
    ) async {
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final bench = Bench(tester, probe: probe);
      await bench.open(phone);
      await bench.showDiagnostic();
      await bench.feed.setSensorMute(ProbeSensor.piezo.wire, true);
      probe.deliver(frameBytes(cls: 0, state: 0, flags: 0x01));
      await tester.pump();
      expect(tester.widget<Text>(find.text('coupé')).style!.color, amber);
      expect(
        find.textContaining('Silence volontaire · capteur coupé'),
        findsOneWidget,
      );
      expect(inStatus('Piézo coupé · mesure partielle'), findsOneWidget);
      await bench.feed.setSensorMute(ProbeSensor.piezo.wire, false);
      await tester.pump();
      expect(find.text('coupé'), findsNothing);
      expectNoLayoutError(tester, 'capteur coupé');
      await bench.close();
    });
  });
}
