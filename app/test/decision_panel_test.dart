import 'dart:async';

import 'package:blindstorm/decision_panel.dart';
import 'package:blindstorm/display_state.dart';
import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/sensor_mute.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/fakes.dart';
import 'support/frames.dart';

const ranged = 'Rien détecté (portée d’environ 1 m)';

/// Plus longue annonce créole de la Station (classe `static`).
const announcement =
    'Atansyon! Sanble gen yon moun imobil detekte nan zòn nan. Verifye ak prekosyon.';

/// Console complète sur un flux réel, avec une horloge commune au flux, à la
/// surveillance de liaison et à l’écran.
class Bench {
  Bench(this.tester, {this.probe}) {
    feed = BlindStormFeed(
      player: FakeVoicePlayer(),
      probe: probe ?? FakeProbeLink(supported: false),
      connector: (_) {
        final socket = FakeSocket();
        sockets.add(socket);
        return socket;
      },
      clock: () => now,
      stationSupported: probe == null,
    );
    link = LinkMonitor(clock: () => now);
  }

  final WidgetTester tester;
  final FakeProbeLink? probe;
  final sockets = <FakeSocket>[];
  late final BlindStormFeed feed;
  late final LinkMonitor link;
  var now = DateTime(2026, 12, 24, 9);
  int _seq = 0;

  FakeSocket get socket => sockets.last;

  Future<void> open(Size size, {double scale = 1}) async {
    await tester.binding.setSurfaceSize(size);
    await tester.pumpWidget(
      MaterialApp(
        theme: tacticalTheme(),
        localizationsDelegates: GlobalMaterialLocalizations.delegates,
        supportedLocales: const [Locale('fr')],
        builder: (context, child) => MediaQuery(
          data: MediaQuery.of(context).copyWith(
            disableAnimations: true,
            textScaler: TextScaler.linear(scale),
          ),
          child: child!,
        ),
        home: Console(feed: feed, link: link),
      ),
    );
    await tester.pump();
  }

  Future<void> close() async {
    await tester.pumpWidget(const SizedBox());
    feed.dispose();
    link.dispose();
    await tester.binding.setSurfaceSize(null);
  }

  /// Remet un événement au flux, puis dessine l’écran qui en résulte.
  Future<void> settle() async {
    await tester.pump();
    await tester.pump();
  }

  Future<void> connect({bool gateway = true}) async {
    feed.connect('ws://127.0.0.1:8765');
    socket.emit('status', {'scenario': null, 'serial_connected': gateway});
    await settle();
  }

  /// Trame reçue par la Station, [after] la précédente.
  Future<void> frame({
    String state = 'idle',
    String classification = 'static',
    int flags = 0x01,
    int? dist = 100,
    Duration after = const Duration(seconds: 1),
  }) async {
    await wait(after);
    socket.emit(
      'telemetry',
      serialData(
        classification: state == 'idle' ? 'absent' : classification,
        state: state,
        flags: flags,
        dist: dist,
        seq: ++_seq,
      ),
    );
    await settle();
  }

  /// Alerte confirmée, journalisée comme par la Station.
  Future<void> alert({String classification = 'static'}) async {
    await frame(state: 'confirmed', classification: classification);
    socket
      ..emit('alert', {
        ...serialData(classification: classification, state: 'confirmed'),
        'alert_id': _seq,
      }, timestampMs: now.millisecondsSinceEpoch)
      ..emit('voice', {
        'alert_id': _seq,
        'language': 'ht',
        'text': announcement,
        'mime': 'audio/mpeg',
        'audio_base64': 'QUJD',
      });
    await settle();
  }

  Future<void> wait(Duration duration) async {
    now = now.add(duration);
    await tester.pump(duration);
  }

  Future<void> cut() async {
    unawaited(socket.incoming.close());
    await settle();
  }

  double top(Finder finder) => tester.getTopLeft(finder).dy;
}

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

void expectNoLayoutError(WidgetTester tester, String reason) {
  final error = tester.takeException();
  expect(error, isNull, reason: '$reason : $error');
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  // Largeurs réelles : la police de test est bien plus large que NotoSans. Les
  // captures de Démo sont lues ici, hors du temps simulé : chaque console les a
  // sous la main et pourrait les rejouer.
  setUpAll(() async {
    await rootBundle.loadString('assets/radar_replay.json');
    await (FontLoader(
      'NotoSans',
    )..addFont(rootBundle.load('assets/fonts/NotoSans.ttf'))).load();
  });

  testWidgets('Textes par état : en clair, sans pourcentage ni certitude', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    expectPanel(
      'Aucune source',
      'rien n’est mesuré',
      'Station non connectée',
      'Choisissez « Station locale » dans « Télémétrie avancée ».',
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
    expect(find.text('Dernière alerte · 2 au journal'), findsOneWidget);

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
    expect(
      rippleTone(
        tester.widget<RadarScope>(find.byType(RadarScope)).decision.verdict,
      ).$1,
      emerald,
    );

    await bench.feed.setSensorMute(ProbeSensor.radar.wire, true);
    idle(2);
    await tester.pump();
    expectPanel(
      'Mesure partielle',
      'Radar coupé',
      'Rien détecté par les capteurs actifs',
    );
    final scope = tester.widget<RadarScope>(find.byType(RadarScope));
    expect(scope.decision.verdict, Verdict.waiting, reason: 'ondes grises');

    // Débranchée : la raison n’est écrite qu’une fois à l’écran.
    probe.unplug();
    await bench.settle();
    expectPanel(
      'Sonde débranchée',
      'lecture arrêtée',
      'Aucune mesure : état réel inconnu',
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
        'Aucune mesure : état réel inconnu',
      );
      expect(find.text('STATION · SÉRIE'), findsOneWidget);
      expect(find.text('COUPÉE'), findsOneWidget);
      expect(find.text('LIAISON COUPÉE'), findsOneWidget);
      expect(find.textContaining('DÉMO'), findsNothing);
      expect(find.text('Lancer la démonstration'), findsNothing);
      expect(find.text(announcement), findsOneWidget);
      expect(find.text('09:00:01 · Présence immobile'), findsOneWidget);
      expect(
        find.text('Annonce précédente · état actuel inconnu'),
        findsOneWidget,
      );
      await bench.wait(const Duration(seconds: 1));
      if (!bench.socket.closed) await bench.cut();
    }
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
      'Aucune mesure : état réel inconnu',
    );
    expect(find.text('09:00:01 · Présence immobile'), findsOneWidget);
    expect(find.text('Dernière alerte · 1 au journal'), findsOneWidget);
    expect(find.text('SONDE MUETTE'), findsOneWidget);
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
    expect(tester.widget<Text>(find.text('COUPÉE')).style!.color, amber);
    expect(find.text('IMU · inconnue'), findsOneWidget);
    expect(find.text(BlindStormFeed.gatewayLostMessage), findsNothing);

    await bench.cut();
    expect(find.text(BlindStormFeed.stationLostMessage), findsNothing);
    bench.feed.connect('http://exemple');
    await bench.settle();
    expect(find.textContaining('Saisissez une URL WebSocket'), findsOneWidget);
    expect(bench.feed.sourceState, SourceState.stationLost);
    await bench.close();
  });

  testWidgets('Disque de la Station plein : avis ambre, direct intact', (
    tester,
  ) async {
    const notice =
        'Enregistrement de la session arrêté · Disque plein. '
        'Mesures et alertes continuent.';
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.connect();
    await bench.alert();
    expect(find.text(notice), findsNothing);
    bench.socket.emit('status', {
      'scenario': null,
      'serial_connected': true,
      'journal_error': 'Disque plein',
    });
    await bench.settle();
    expect(tester.widget<Text>(find.text(notice)).style!.color, amber);
    expectPanel('Alerte confirmée', 'en cours', 'Présence immobile');
    await bench.frame(state: 'confirmed');
    expectPanel('Alerte confirmée', 'en cours', 'Présence immobile');

    // Ni une coupure de la Passerelle ni un autre avis ne le remplacent.
    bench.socket
      ..emit('error', {'code': 'serial_lost'})
      ..emit('error', {'code': 'type_futur'});
    await bench.settle();
    expect(find.text(notice), findsOneWidget);
    expect(find.text('La Station a signalé une erreur.'), findsOneWidget);
    expectNoLayoutError(tester, 'Deux avis');

    // Station relancée : elle enregistre à nouveau, l’avis disparaît.
    await bench.cut();
    expect(find.text(notice), findsNothing);
    await bench.wait(const Duration(seconds: 3));
    bench.socket.emit('status', {'scenario': null, 'serial_connected': true});
    await bench.settle();
    expectPanel('Sonde en attente', 'aucune Trame reçue');
    expect(find.text(notice), findsNothing);
    await bench.close();
  });

  testWidgets('Démonstration : bouton explicite, données toujours signalées', (
    tester,
  ) async {
    final bench = Bench(tester);
    await bench.open(const Size(375, 812));
    await bench.wait(const Duration(seconds: 30));
    expect(find.textContaining('DÉMO'), findsNothing);
    await tester.ensureVisible(find.text('Lancer la démonstration'));
    await tester.tap(find.text('Lancer la démonstration'));
    await bench.wait(const Duration(milliseconds: 200));
    expect(find.text('DÉMO · REJEU LOCAL'), findsOneWidget);
    expect(find.text('DONNÉES REJOUÉES'), findsOneWidget);
    expect(find.byType(GateProfile), findsOneWidget);
    await tester.ensureVisible(find.text('Arrêter la démonstration'));
    await tester.tap(find.text('Arrêter la démonstration'));
    await tester.pump();
    expect(find.text('DONNÉES REJOUÉES'), findsNothing);
    expectPanel('Aucune source', 'rien n’est mesuré');
    await bench.close();
  });

  for (final size in const [
    Size(360, 740),
    Size(375, 812),
    Size(768, 1024),
    Size(900, 800),
    Size(1200, 800),
    Size(1440, 900),
  ]) {
    testWidgets(
      'Décision avant le scope, rien ne se déplace à ${size.width.toInt()} px',
      (tester) async {
        final bench = Bench(tester);
        await bench.open(size);
        await bench.connect();
        await bench.frame();
        // Du haut de l’écran jusqu’à la carte placée sous le scope.
        List<double> places() => [
          bench.top(find.text('Décision')),
          bench.top(find.byType(RadarScope)),
          bench.top(
            find.text(
              size.width >= 900
                  ? 'Messages terrain (LoRa)'
                  : 'Annonce · créole haïtien',
            ),
          ),
        ];
        final expected = places();
        expect(expected, orderedEquals([...expected]..sort()));
        expect(
          expected.first,
          lessThan(size.height / 4),
          reason: 'décision lisible sans défiler',
        );

        // Carte suivante : fixe dès la première annonce, dont le texte prend
        // plus de place que « En attente d’une alerte confirmée ».
        final next = find.text('Messages terrain (LoRa)');
        double? announced;
        Future<void> check(String state) async {
          final now = places();
          for (final (index, top) in now.indexed) {
            expect(
              top,
              moreOrLessEquals(expected[index], epsilon: .01),
              reason: 'élément $index déplacé : $state',
            );
          }
          if (bench.feed.voice != null) {
            announced ??= bench.top(next);
            expect(
              bench.top(next),
              moreOrLessEquals(announced!, epsilon: .01),
              reason: 'carte sous l’annonce déplacée : $state',
            );
          }
          expectNoLayoutError(tester, state);
        }

        await bench.frame(flags: 0);
        await check('Sonde en mouvement (badge IMU)');
        await bench.frame(flags: 0x05, dist: null);
        await check('radar perdu');
        await bench.frame(dist: 250);
        await bench.frame(dist: null);
        await bench.frame(state: 'suspect');
        await bench.frame(state: 'suspect');
        await check('indice');
        await bench.frame(state: 'suspect', classification: 'structural_knock');
        await bench.frame(state: 'suspect', classification: 'structural_knock');
        await check('indice de choc');
        await bench.alert(classification: 'structural_knock');
        await check('alerte');
        await bench.frame(dist: 800);
        await bench.frame();
        await check('alerte maintenue');
        await bench.wait(const Duration(seconds: 7));
        await check('Sonde muette');
        bench.socket.emit('error', {'code': 'serial_lost'});
        await bench.settle();
        await check('Passerelle absente');
        await bench.cut();
        await check('Station coupée');
        await bench.close();
      },
    );
  }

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
      await bench.close();
    }
  });
}
