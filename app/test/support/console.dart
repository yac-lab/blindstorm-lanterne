import 'dart:async';

import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/order_banner.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';

import 'fakes.dart';

/// Police réelle et captures de Démo, lues hors du temps simulé. Sans elles,
/// les largeurs seraient fausses (la police de test est bien plus large que
/// NotoSans) et aucune console ne pourrait rejouer la Démo.
Future<void> loadConsoleAssets() async {
  await rootBundle.loadString('assets/radar_replay.json');
  await (FontLoader(
    'NotoSans',
  )..addFont(rootBundle.load('assets/fonts/NotoSans.ttf'))).load();
}

/// Plus longue annonce créole de la Station (classe `static`).
const announcement =
    'Atansyon! Sanble gen yon moun imobil detekte nan zòn nan. Verifye ak prekosyon.';

/// Console complète sur un flux réel, avec une horloge commune au flux, à la
/// surveillance de liaison et à l’écran.
class Bench {
  Bench(this.tester, {this.probe}) {
    feed = BlindStormFeed(
      player: player,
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
  final player = FakeVoicePlayer();
  final sockets = <FakeSocket>[];
  late final BlindStormFeed feed;
  late final LinkMonitor link;
  var now = DateTime(2026, 12, 24, 9);
  int _seq = 0;

  FakeSocket get socket => sockets.last;

  /// Ouvre la console à la taille [size], [bars] réservées au système.
  Future<void> open(
    Size size, {
    double scale = 1,
    EdgeInsets bars = EdgeInsets.zero,
    bool animated = false,
  }) async {
    await tester.binding.setSurfaceSize(size);
    await tester.pumpWidget(
      MaterialApp(
        theme: tacticalTheme(),
        localizationsDelegates: GlobalMaterialLocalizations.delegates,
        supportedLocales: const [Locale('fr')],
        builder: (context, child) => MediaQuery(
          data: MediaQuery.of(context).copyWith(
            disableAnimations: !animated,
            textScaler: TextScaler.linear(scale),
            padding: bars,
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

  Future<void> showDiagnostic() => openDiagnostic(tester);
  Future<void> showOperator() => openOperator(tester);
}

// Gestes de l’opérateur dans la console.

Future<void> openDiagnostic(WidgetTester tester) =>
    tapAndSettle(tester, find.text('Diagnostic'));

Future<void> openOperator(WidgetTester tester) =>
    tapAndSettle(tester, find.text('Opérateur'));

/// Panneau « Source & connexion », depuis la barre des deux vues.
Future<void> openSource(WidgetTester tester) =>
    tapAndSettle(tester, find.byKey(const ValueKey('source')));

/// Messagerie complète, depuis les messages rapides de la Vue Opérateur.
Future<void> openMessaging(WidgetTester tester) =>
    tapAndSettle(tester, find.text('Messagerie LoRa'));

Future<void> closePanel(WidgetTester tester) =>
    tapAndSettle(tester, find.byTooltip('Fermer'));

/// Touche [finder], puis laisse finir la transition qu’il déclenche.
Future<void> tapAndSettle(WidgetTester tester, Finder finder) async {
  await tester.ensureVisible(finder);
  await tester.tap(finder);
  await tester.pump();
  await tester.pump(const Duration(milliseconds: 400));
}

/// Élément du panneau ouvert, et non de la vue qui reste dessous.
Finder inDialog(Finder finder) =>
    find.descendant(of: find.byType(Dialog), matching: finder);

/// Élément du bandeau d’une nouvelle consigne du QG.
Finder inBanner(Finder finder) =>
    find.descendant(of: find.byType(OrderBanner), matching: finder);

void expectNoLayoutError(WidgetTester tester, String reason) {
  final error = tester.takeException();
  expect(error, isNull, reason: '$reason : $error');
}
