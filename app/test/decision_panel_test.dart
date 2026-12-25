import 'package:blindstorm/decision_panel.dart';
import 'package:blindstorm/display_state.dart';
import 'package:blindstorm/feed.dart';
import 'package:blindstorm/sensor_mute.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/console.dart';
import 'support/fakes.dart';
import 'support/frames.dart';

const ranged = 'Rien détecté (portée d’environ 1 m)';

Finder inPanel(Finder finder) =>
    find.descendant(of: find.byType(DecisionPanel), matching: finder);

/// La carte montre ces textes, et aucun pourcentage.
void expectPanel(String title, String qualifier, [String? what, String? why]) {
  for (final text in [title, qualifier, ?what, ?why]) {
    expect(inPanel(find.text(text)), findsOneWidget, reason: text);
  }
  expect(inPanel(find.textContaining('%')), findsNothing);
  expect(
    inPanel(find.textContaining('jamais une certitude')),
    findsOneWidget,
    reason: 'mention permanente',
  );
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  setUpAll(loadConsoleAssets);

  testWidgets('Textes par état : en clair, sans pourcentage ni certitude', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    expectPanel(
      'Aucune source',
      'rien n’est mesuré',
      'Station non connectée',
      'Touchez « Source » en haut, puis « Station locale ».',
    );

    await bench.connect(gateway: false);
    expectPanel('Passerelle absente', 'reconnexion automatique');
    bench.socket.emit('status', {'scenario': null, 'serial_connected': true});
    await bench.settle();
    expectPanel('Sonde en attente', 'aucune Trame reçue');

    await bench.frame();
    expectPanel(
      'Rien détecté',
      '(portée d’environ 1 m)',
      'Aucun indice dans les mesures en cours',
      'Au-delà, une personne immobile peut passer inaperçue.',
    );

    await bench.frame(state: 'suspect');
    await bench.frame(state: 'suspect');
    expectPanel(
      'Indice à vérifier',
      'en cours',
      'Présence possible',
      'Mesures encore insuffisantes pour confirmer.',
    );
    await bench.frame(state: 'suspect', classification: 'structural_knock');
    await bench.frame(state: 'suspect', classification: 'structural_knock');
    expectPanel(
      'Indice à vérifier',
      'en cours',
      'Écoute structurelle · choc à confirmer',
      'Il faut deux coups nets rapprochés pour confirmer.',
    );

    await bench.alert();
    expectPanel(
      'Alerte confirmée',
      'en cours',
      'Présence immobile',
      'Plusieurs mesures concordantes.',
    );
    await bench.frame();
    await bench.frame();
    await bench.frame();
    expectPanel('Alerte confirmée', 'vue il y a 3 s', 'Présence immobile');
    await bench.alert(classification: 'structural_knock');
    await bench.frame(
      state: 'confirmed',
      classification: 'structural_knock',
      after: const Duration(seconds: 1),
    );
    expectPanel(
      'Alerte confirmée',
      'en cours',
      'Écoute structurelle · choc détecté',
      'Au moins deux coups nets rapprochés.',
    );
    expect(find.text('Historique (2)'), findsOneWidget);

    for (var i = 0; i < 6; i++) {
      await bench.frame(flags: 0);
    }
    expectPanel(
      'Posez la Sonde',
      'aucune conclusion possible',
      'Elle bouge : détection suspendue',
    );
    await bench.frame(flags: 0x05, dist: null);
    expectPanel(
      'Radar sans signal',
      'aucune conclusion possible',
      'Le capteur radar ne répond plus',
    );
    expectNoLayoutError(tester, 'textes');
    await bench.close();
  });

  testWidgets('Frappes régulières : signalées, jamais avec « aucun indice »', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.connect();
    await bench.frame();
    final knocks = inPanel(find.textContaining('Frappes régulières'));
    Future<void> assess({bool regular = true}) async {
      bench.socket.emit('assessment', assessmentData(regular: regular));
      await bench.settle();
    }

    await assess(regular: false);
    expect(knocks, findsNothing);
    await assess();
    expect(tester.widget<Text>(knocks).style!.color, amber);
    expectPanel(
      'Rien détecté',
      '(portée d’environ 1 m)',
      'Frappes récentes à vérifier',
    );
    expect(inPanel(find.textContaining('Aucun indice')), findsNothing);
    await bench.alert(classification: 'structural_knock');
    expectPanel(
      'Alerte confirmée',
      'en cours',
      'Écoute structurelle · choc détecté',
    );
    expect(knocks, findsOneWidget);
    expect(
      inPanel(find.textContaining('environ 1 m')),
      findsNothing,
      reason: 'le piézo ne mesure aucune distance',
    );

    // Une Sonde qui bouge fabrique elle-même des chocs.
    await bench.frame(flags: 0);
    expect(knocks, findsNothing);
    await bench.close();
  });

  testWidgets('« Rien détecté » est toujours lu avec sa portée', (
    tester,
  ) async {
    final semantics = tester.ensureSemantics();
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.connect();
    expect(find.bySemanticsLabel(ranged), findsNothing);
    await bench.frame();
    expect(find.bySemanticsLabel(ranged), findsOneWidget);
    semantics.dispose();
    await bench.close();
  });

  testWidgets('Un capteur coupé : jamais « Rien détecté »', (tester) async {
    final probe = FakeProbeLink(attached: [espressifProbe]);
    final bench = Bench(tester, probe: probe);
    await bench.open(const Size(375, 812));
    expect(bench.feed.probeOpen, isTrue);
    void idle(int seq) => probe.deliver(
      frameBytes(seq: seq, uptime: seq * 1000, cls: 0, state: 0, flags: 0x01),
    );
    idle(1);
    await tester.pump();
    expectPanel('Rien détecté', '(portée d’environ 1 m)');
    await bench.showDiagnostic();
    Verdict scope() =>
        tester.widget<RadarScope>(find.byType(RadarScope)).decision.verdict;
    expect(rippleTone(scope()).$1, emerald);

    await bench.feed.setSensorMute(ProbeSensor.radar.wire, true);
    idle(2);
    await tester.pump();
    expect(scope(), Verdict.waiting, reason: 'ondes grises');
    await bench.showOperator();
    expectPanel(
      'Mesure partielle',
      'Radar coupé',
      'Rien détecté par les capteurs actifs',
    );

    // Débranchée : la raison n’est écrite qu’une fois à l’écran.
    probe.unplug();
    await bench.settle();
    expectPanel(
      'Sonde débranchée',
      'lecture arrêtée',
      'État réel inconnu depuis 09:00:00',
    );
    expect(find.textContaining('Rebranchez-la'), findsOneWidget);
    expectNoLayoutError(tester, 'USB-OTG');
    await bench.close();
  });

  testWidgets('Station coupée : vraies alertes à l’écran, aucune Démo', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.connect();
    await bench.alert();
    await bench.cut();
    for (var i = 0; i < 20; i++) {
      expectPanel(
        'Station injoignable',
        'reconnexion automatique',
        'État réel inconnu depuis 09:00:01',
      );
      expect(find.textContaining('Démonstration'), findsNothing);
      expect(find.text('Lancer la démonstration'), findsNothing);
      expect(find.text(announcement), findsOneWidget);
      expect(find.text('09:00:01'), findsOneWidget);
      expect(find.text(' · Présence immobile'), findsOneWidget);
      expect(find.text('précédente · état actuel inconnu'), findsOneWidget);
      await bench.wait(const Duration(seconds: 1));
      if (!bench.socket.closed) await bench.cut();
    }
    await bench.showDiagnostic();
    expect(find.text('STATION · SÉRIE'), findsOneWidget);
    expect(find.text('COUPÉE'), findsOneWidget);
    expect(find.text('LIAISON COUPÉE'), findsOneWidget);
    expect(find.textContaining('DÉMO'), findsNothing);
    expectNoLayoutError(tester, 'Station coupée');
    await bench.close();
  });

  testWidgets('Sonde muette plus de 6 s : alertes gardées, reprise nette', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.connect();
    await bench.alert();
    await bench.wait(const Duration(seconds: 5));
    expect(find.text('Sonde muette'), findsNothing);
    await bench.wait(const Duration(seconds: 1));
    expectPanel(
      'Sonde muette',
      'depuis 6 s',
      'État réel inconnu depuis 09:00:01',
    );
    expect(find.text('Sonde muette depuis 6 s'), findsOneWidget);
    expect(find.text(' · Présence immobile'), findsOneWidget);
    expect(find.text('Historique (1)'), findsOneWidget);
    await bench.showDiagnostic();
    expect(find.text('SONDE MUETTE'), findsOneWidget);
    await bench.showOperator();
    await bench.frame();
    expectPanel('Rien détecté', '(portée d’environ 1 m)');
    await bench.close();
  });

  testWidgets('Coupure signalée en ambre, une seule fois, URL refusée visible', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.connect();
    await bench.frame();
    // Passerelle débranchée juste après une Trame : pas encore 6 s de silence.
    bench.socket.emit('error', {'code': 'serial_lost'});
    await bench.settle();
    expectPanel('Passerelle absente', 'reconnexion automatique');
    await bench.showDiagnostic();
    expect(tester.widget<Text>(find.text('COUPÉE')).style!.color, amber);
    expect(find.text('IMU · inconnue'), findsOneWidget);
    expect(find.text(BlindStormFeed.gatewayLostMessage), findsNothing);

    await bench.cut();
    expect(find.text(BlindStormFeed.stationLostMessage), findsNothing);
    await openSource(tester);
    bench.feed.connect('http://exemple');
    await bench.settle();
    expect(
      inDialog(find.textContaining('Saisissez une URL WebSocket')),
      findsOneWidget,
    );
    expect(bench.feed.sourceState, SourceState.stationLost);
    await bench.close();
  });

  testWidgets('Disque de la Station plein : avis ambre, direct intact', (
    tester,
  ) async {
    const notice =
        'Enregistrement de la session arrêté · Disque plein. '
        'Mesures et alertes continuent.';
    final reason = find.text('Disque plein');
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.connect();
    await bench.alert();
    expect(reason, findsNothing);
    bench.socket.emit('status', {
      'scenario': null,
      'serial_connected': true,
      'journal_error': 'Disque plein',
    });
    await bench.settle();
    expect(tester.widget<Text>(reason).style!.color, amber);
    expect(find.text('Sonde reliée'), findsOneWidget);
    expectPanel('Alerte confirmée', 'en cours', 'Présence immobile');
    await bench.frame(state: 'confirmed');
    expectPanel('Alerte confirmée', 'en cours', 'Présence immobile');

    // Ni une coupure de la Passerelle ni un autre avis ne le remplacent.
    bench.socket
      ..emit('error', {'code': 'serial_lost'})
      ..emit('error', {'code': 'type_futur'});
    await bench.settle();
    expect(reason, findsOneWidget);
    await bench.showDiagnostic();
    expect(reason, findsOneWidget, reason: 'ligne d’état des deux vues');
    expect(tester.widget<Text>(find.text(notice)).style!.color, amber);
    expect(find.text('La Station a signalé une erreur.'), findsOneWidget);
    expectNoLayoutError(tester, 'Deux avis');

    // Station relancée : elle enregistre à nouveau, l’avis disparaît.
    await bench.cut();
    expect(reason, findsNothing);
    expect(find.text(notice), findsNothing);
    await bench.wait(const Duration(seconds: 3));
    bench.socket.emit('status', {'scenario': null, 'serial_connected': true});
    await bench.settle();
    expect(reason, findsNothing);
    await bench.showOperator();
    expectPanel('Sonde en attente', 'aucune Trame reçue');
    await bench.close();
  });

  testWidgets('Démonstration : bouton explicite, données toujours signalées', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    const replayed = 'Démonstration · données rejouées';
    await bench.wait(const Duration(seconds: 30));
    expect(find.text(replayed), findsNothing);
    expect(find.text('Source'), findsOneWidget);
    await tester.tap(find.text('Lancer la démonstration'));
    await bench.wait(const Duration(milliseconds: 200));
    expect(find.text(replayed), findsOneWidget);
    expect(find.text('Démo'), findsOneWidget);
    await bench.showDiagnostic();
    expect(find.text(replayed), findsOneWidget);
    expect(find.text('DÉMO · REJEU LOCAL'), findsOneWidget);
    expect(find.text('ACTUELLES'), findsNothing);
    expect(find.byType(GateProfile), findsOneWidget);
    await bench.showOperator();
    await tester.tap(find.text('Arrêter la démonstration'));
    await tester.pump();
    expect(find.text(replayed), findsNothing);
    expectPanel('Aucune source', 'rien n’est mesuré');
    await bench.close();
  });

  testWidgets('Texte agrandi : aucun débordement, rien de tronqué', (
    tester,
  ) async {
    for (final scale in [1.3, 1.6, 2.0]) {
      final bench = Bench(tester);
      await bench.open(const Size(360, 740), scale: scale);
      await bench.connect();
      await bench.frame(flags: 0);
      final why = inPanel(find.textContaining('son capteur de mouvement'));
      expect(
        tester.renderObject<RenderBox>(why).size.height,
        greaterThan(0),
        reason: 'motif entier',
      );
      await bench.alert(classification: 'structural_knock');
      expectNoLayoutError(tester, 'texte × $scale');
      await bench.showDiagnostic();
      expectNoLayoutError(tester, 'Diagnostic, texte × $scale');
      await bench.close();
    }
  });
}
