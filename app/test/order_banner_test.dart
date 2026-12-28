import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/operator_view.dart';
import 'package:blindstorm/status_line.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/console.dart';
import 'support/fakes.dart';
import 'support/frames.dart';

const phone = Size(375, 812);

/// Barre d’état d’Android en haut, navigation par gestes en bas.
const bars = EdgeInsets.symmetric(vertical: 24);

/// Consigne de 48 octets, la plus longue que la LoRa transporte.
const longOrder = 'Victimes sous la dalle nord, envoyez un treuil !';

final banner = inBanner(find.byType(Dismissible));
final closeButton = inBanner(find.byType(IconButton));

/// Console du Moto, Sonde USB-OTG branchée : les consignes du QG arrivent par
/// la trame `FE 4E` que la Sonde recopie.
class Moto extends Bench {
  Moto(super.tester) : super(probe: FakeProbeLink(attached: [espressifProbe])) {
    tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(
      SystemChannels.platform,
      (call) async {
        if (call.method == 'HapticFeedback.vibrate') pulses++;
        return null;
      },
    );
  }

  /// Impulsions de vibration demandées à Android.
  int pulses = 0;
  int _orders = 0;

  Future<void> order(String text, {int? seq}) async {
    probe!.deliver(downlinkBytes(text, seq: seq ?? ++_orders));
    await settle();
  }

  /// Touche la croix du bandeau.
  Future<void> dismiss() => tapAndSettle(tester, closeButton);

  Future<bool> back() => tester.binding.handlePopRoute();
}

/// Place de chaque carte de la vue et défilement possible.
List<Object> layout(WidgetTester tester) {
  final view = find.byType(Console);
  final cards = find.descendant(of: view, matching: find.byType(Surface));
  final scroll = find.descendant(of: view, matching: find.byType(Scrollable));
  return [
    for (var i = 0; i < cards.evaluate().length; i++)
      tester.getRect(cards.at(i)),
    tester.state<ScrollableState>(scroll).position.maxScrollExtent,
  ];
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  setUpAll(loadConsoleAssets);

  for (final diagnostic in [false, true]) {
    final view = diagnostic ? 'Diagnostic' : 'Opérateur';

    testWidgets('Vue $view : consigne entière, sans rien déplacer', (
      tester,
    ) async {
      final moto = Moto(tester);
      await moto.open(phone, bars: bars);
      if (diagnostic) await moto.showDiagnostic();
      expect(find.byType(OperatorView), findsNWidgets(diagnostic ? 0 : 1));
      final before = layout(tester);
      if (!diagnostic) expect(before.last, 0.0, reason: 'sans défilement');

      for (final text in ['Évacuez la zone', longOrder]) {
        await moto.order(text);
        expect(inBanner(find.text(text)), findsOneWidget);
        expect(
          inBanner(find.text('Nouvelle consigne du QG · 09:00:00')),
          findsOneWidget,
        );
        final rect = tester.getRect(banner);
        final status = tester.getRect(find.byType(StatusLine));
        expect(rect.top, greaterThanOrEqualTo(bars.top));
        expect(
          rect.bottom,
          inInclusiveRange(status.bottom, status.bottom + 8),
          reason: 'couvre la barre et la ligne d’état, pas la vue',
        );
        expect(rect.left >= 0 && rect.right <= phone.width, isTrue);
        expect(layout(tester), before, reason: 'vue déplacée');
        expectNoLayoutError(tester, text);

        await moto.dismiss();
        expect(find.text('Diagnostic').hitTestable(), findsOneWidget);
        expect(layout(tester), before);
      }
      await moto.close();
    });

    testWidgets('Vue $view : fermé par la croix, un glissement ou le délai', (
      tester,
    ) async {
      final moto = Moto(tester);
      await moto.open(phone, bars: bars);
      if (diagnostic) await moto.showDiagnostic();
      final gestures = <String, Future<void> Function()>{
        'croix': () => tester.tap(closeButton),
        'glissement à droite': () =>
            tester.fling(banner, const Offset(200, 0), 1000),
        'glissement à gauche': () =>
            tester.fling(banner, const Offset(-200, 0), 1000),
        'délai': () async {
          await moto.wait(
            BlindStormFeed.orderBannerDelay - const Duration(seconds: 1),
          );
          expect(banner, findsOneWidget, reason: 'délai non écoulé');
          await moto.wait(const Duration(seconds: 1));
        },
      };
      for (final MapEntry(key: name, value: gesture) in gestures.entries) {
        await moto.order(name);
        expect(inBanner(find.text(name)), findsOneWidget);
        await gesture();
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 400));
        await tester.pump();
        expect(banner, findsNothing, reason: name);
        expect(moto.feed.operatorMessages.first.text, name, reason: 'gardée');
        expectNoLayoutError(tester, name);
      }
      await moto.close();
    });
  }

  testWidgets('Vibration : trois impulsions par consigne, pas par répétition', (
    tester,
  ) async {
    const second = Duration(seconds: 1);
    final moto = Moto(tester);
    await moto.open(phone);
    await moto.order('Évacuez la zone', seq: 1);
    expect(moto.pulses, 1, reason: 'dès la réception');
    await moto.wait(second);
    expect(moto.pulses, 3);

    // La Passerelle émet chaque consigne deux fois.
    await moto.order('Évacuez la zone', seq: 1);
    await moto.wait(second);
    expect((moto.pulses, moto.feed.newOrders), (3, 1));

    await moto.order('Restez en position', seq: 2);
    await moto.wait(second);
    expect((moto.pulses, moto.feed.newOrders), (6, 2));
    await moto.close();
  });

  testWidgets('Deux consignes : la dernière, leur nombre, délai relancé', (
    tester,
  ) async {
    const texts = ['Évacuez la zone', 'Reçu, renforts en route'];
    final moto = Moto(tester);
    await moto.open(phone);
    for (final text in texts) {
      await moto.order(text);
      expect(inBanner(find.text(text)), findsOneWidget);
      await moto.wait(const Duration(seconds: 10));
      expect(banner, findsOneWidget, reason: 'délai compté depuis la dernière');
    }
    expect(inBanner(find.text(texts.first)), findsNothing);
    expect(
      inBanner(find.text('2 nouvelles consignes du QG · 09:00:10')),
      findsOneWidget,
    );
    await moto.dismiss();
    expect(banner, findsNothing);
    await openMessaging(tester);
    for (final text in texts) {
      expect(inDialog(find.text(text)), findsOneWidget);
    }
    await moto.close();
  });

  testWidgets('Envois du Moto et messages vus au QG : rien', (tester) async {
    final moto = Moto(tester);
    await moto.open(phone);
    await tapAndSettle(tester, find.text('Victime localisée'));
    await moto.wait(BlindStormFeed.operatorCooldown);
    expect(await moto.feed.sendOperatorMessage('Accès par le toit'), isTrue);
    await moto.settle();
    expect(moto.probe!.written, hasLength(2));
    expect(banner, findsNothing);
    await moto.close();

    // QG : son propre envoi en écho, un message du terrain, puis une
    // reconnexion qui les rejoue.
    final station = Bench(tester);
    await station.open(phone);
    await station.connect();
    expect(station.feed.sendToProbe('Évacuez la zone'), isTrue);
    Future<void> replay() async {
      station.socket
        ..emit('operator_message', {
          ...operatorData('Évacuez la zone'),
          'direction': 'qg_to_probe',
        })
        ..emit('operator_message', operatorData('Victime localisée', seq: 43));
      await station.settle();
    }

    await replay();
    await station.cut();
    await station.connect();
    await replay();
    expect(station.feed.operatorMessages, hasLength(2));
    for (final show in [station.showOperator, station.showDiagnostic]) {
      await show();
      expect(banner, findsNothing);
    }
    expect(moto.pulses, 0);
    await station.close();
  });

  testWidgets('Au-dessus des panneaux, sans les fermer', (tester) async {
    final moto = Moto(tester);
    await moto.open(phone, bars: bars);
    // Consigne reçue panneau ouvert, puis panneau ouvert sous le bandeau.
    await openSource(tester);
    await moto.order('Évacuez la zone');
    await moto.dismiss();
    expect(banner, findsNothing);
    expect(find.byType(Dialog), findsOneWidget);
    await closePanel(tester);

    await moto.order('Restez en position');
    await openMessaging(tester);
    expect(inDialog(find.text('Restez en position')), findsOneWidget);
    await moto.dismiss();
    expect(banner, findsNothing);
    expect(find.byType(Dialog), findsOneWidget);
    expectNoLayoutError(tester, 'panneaux');
    await moto.close();
  });

  testWidgets('Gardé en changeant de vue, effacé en changeant de source', (
    tester,
  ) async {
    final moto = Moto(tester);
    await moto.open(phone);
    await moto.showDiagnostic();
    await moto.order('Évacuez la zone');
    await moto.wait(const Duration(seconds: 1));
    expect(await moto.back(), isTrue);
    await moto.settle();
    expect(find.byType(OperatorView), findsOneWidget);
    expect(inBanner(find.text('Évacuez la zone')), findsOneWidget);
    expect(moto.pulses, 3, reason: 'une seule vibration');

    // Câble débranché : la consigne reste valable.
    moto.probe!.unplug();
    await moto.settle();
    expect(banner, findsOneWidget);
    moto.feed.useDemo();
    await moto.settle();
    expect(banner, findsNothing);
    expect(moto.feed.operatorMessages, isEmpty);
    await moto.close();
  });

  testWidgets('Écran éteint : le délai attend le retour de l’opérateur', (
    tester,
  ) async {
    void go(List<AppLifecycleState> states) =>
        states.forEach(tester.binding.handleAppLifecycleStateChanged);
    final moto = Moto(tester);
    await moto.open(phone);
    await moto.order('Restez en position');
    go(const [
      AppLifecycleState.inactive,
      AppLifecycleState.hidden,
      AppLifecycleState.paused,
    ]);
    await moto.order('Évacuez la zone');
    await moto.wait(const Duration(minutes: 5));
    go(const [
      AppLifecycleState.hidden,
      AppLifecycleState.inactive,
      AppLifecycleState.resumed,
    ]);
    await moto.settle();
    expect(inBanner(find.text('Évacuez la zone')), findsOneWidget);
    expect(moto.feed.newOrders, 2);
    await moto.wait(BlindStormFeed.orderBannerDelay);
    expect(banner, findsNothing);
    await moto.close();
  });

  for (final (size, scale) in const [
    (Size(360, 740), 1.0),
    (Size(360, 740), 2.0),
    (Size(412, 915), 1.3),
    (Size(812, 375), 1.0),
    (Size(1280, 800), 1.0),
  ]) {
    final name = '${size.width.toInt()} × ${size.height.toInt()}';
    testWidgets('$name, texte × $scale : entier à l’écran, touches de 48 px', (
      tester,
    ) async {
      final semantics = tester.ensureSemantics();
      final moto = Moto(tester);
      await moto.open(size, scale: scale, bars: bars);
      await moto.order(longOrder);
      final rect = tester.getRect(banner);
      final screen = bars.deflateRect(Offset.zero & size);
      expect(screen.expandToInclude(rect), screen);
      final text = inBanner(find.text(longOrder));
      final area = tester.getRect(text);
      expect(rect.expandToInclude(area), rect);
      expect(area.overlaps(tester.getRect(closeButton)), isFalse);
      final paragraph = tester.renderObject<RenderParagraph>(
        find.descendant(of: text, matching: find.byType(RichText)),
      );
      expect(paragraph.didExceedMaxLines, isFalse, reason: 'texte entier');
      expect(
        tester.getSize(closeButton).shortestSide,
        greaterThanOrEqualTo(48),
      );
      await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
      expectNoLayoutError(tester, name);
      semantics.dispose();
      await moto.close();
    });
  }

  testWidgets('Lecteur d’écran : consigne annoncée une seule fois', (
    tester,
  ) async {
    final semantics = tester.ensureSemantics();
    final moto = Moto(tester);
    await moto.open(phone);
    final announced = find.semantics.byPredicate(
      (node) =>
          node.flagsCollection.isLiveRegion &&
          node.label.contains('Évacuez la zone'),
    );
    await moto.order('Évacuez la zone');
    expect(announced, findsOne, reason: 'Vue Opérateur');
    expect(inBanner(find.byTooltip('Fermer la consigne')), findsOneWidget);
    await openMessaging(tester);
    expect(announced, findsOne, reason: 'messagerie ouverte');
    await moto.dismiss();
    expect(announced, findsNothing);
    await closePanel(tester);
    await moto.showDiagnostic();
    await moto.order('Évacuez la zone');
    expect(announced, findsOne, reason: 'Vue Diagnostic');
    semantics.dispose();
    await moto.close();
  });

  for (final animated in [true, false]) {
    testWidgets(
      animated
          ? 'Descend du haut de l’écran'
          : 'Animations réduites : en place d’emblée',
      (tester) async {
        final moto = Moto(tester);
        await moto.open(phone, bars: bars, animated: animated);
        moto.probe!.deliver(downlinkBytes('Évacuez la zone'));
        await tester.pump();
        final end = bars.top + 8;
        expect(moto.top(banner), animated ? lessThan(0) : end);
        await tester.pump(const Duration(milliseconds: 300));
        expect(moto.top(banner), end);
        await moto.close();
      },
    );
  }
}
