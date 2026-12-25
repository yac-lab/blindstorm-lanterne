import 'package:blindstorm/decision_panel.dart';
import 'package:blindstorm/display_state.dart';
import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/console.dart';
import 'support/fakes.dart';

class FixtureFeed extends BlindStormFeed {
  FixtureFeed({FakeProbeLink? probe})
    : this._(FakeVoicePlayer(), probe ?? FakeProbeLink(supported: false));
  FixtureFeed._(this.player, FakeProbeLink probe)
    : super(
        player: player,
        probe: probe,
        stationSupported: true,
        connector: (_) => FakeSocket(),
      );

  final FakeVoicePlayer player;
  bool? lastReplay;

  @override
  Assessment? assessment;

  int soundRequests = 0;
  int replayRequests = 0;

  @override
  Future<void> start() async {}

  @override
  Future<void> enableSound({bool replay = true}) async {
    soundRequests++;
    lastReplay = replay;
    soundEnabled = true;
    notifyListeners();
  }

  @override
  Future<void> playVoice() async {
    replayRequests++;
  }

  void publish(Reading? value) {
    reading = value;
    notifyListeners();
  }
}

Reading sample({
  String state = 'idle',
  int flags = 1,
  int? distance = 240,
  int shock = 0,
  int seq = 42,
  int? ble = 2,
}) => Reading({
  'classification': state == 'idle' ? 'absent' : 'static',
  'state': state,
  'confidence_pct': 78,
  'dist_cm': distance,
  'flags': flags,
  'piezo_shock': shock,
  'ble_count': ble,
  'node_id': 1,
  'seq': seq,
  'gates': List.generate(16, (i) => i * 4096),
});

Widget host(FixtureFeed feed, {double scale = 1, LinkMonitor? link}) =>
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
    );

void main() {
  test('Rouge réservé à l’alerte confirmée, vert à une Sonde qui conclut', () {
    const colors = {
      Verdict.alert: alertRed,
      Verdict.hint: amber,
      Verdict.radarLost: amber,
      Verdict.moving: amber,
      Verdict.clear: emerald,
      Verdict.waiting: muted,
    };
    for (final verdict in Verdict.values) {
      expect(verdictStyle(verdict).$2, colors[verdict], reason: '$verdict');
    }
    // Ondes du scope : même échelle, grises quand rien ne permet de conclure.
    expect(rippleTone(Verdict.alert).$1, alertRed);
    expect(rippleTone(Verdict.hint).$1, amber);
    expect(rippleTone(Verdict.clear).$1, emerald);
    for (final verdict in [
      Verdict.radarLost,
      Verdict.moving,
      Verdict.waiting,
    ]) {
      expect(rippleTone(verdict).$1, muted, reason: '$verdict');
    }
    expect(
      rippleTone(Verdict.alert).$2 < rippleTone(Verdict.clear).$2,
      isTrue,
      reason: 'plus rapides en alerte',
    );
  });

  testWidgets('Le badge RF distingue attente, zéro, singulier et pluriel', (
    tester,
  ) async {
    await tester.binding.setSurfaceSize(const Size(375, 812));
    addTearDown(() => tester.binding.setSurfaceSize(null));
    final feed = FixtureFeed()..reading = sample(ble: null);
    addTearDown(feed.dispose);
    await tester.pumpWidget(host(feed));
    await openDiagnostic(tester);
    expect(find.text('RF · veille'), findsOneWidget);
    expect(find.text('Source & connexion'), findsNothing);

    feed.stationActive = true;
    for (final (count, label) in [
      (0, 'RF · 0 appareil BLE'),
      (1, 'RF · 1 appareil BLE'),
      (2, 'RF · 2 appareils BLE'),
    ]) {
      feed.publish(sample(ble: count));
      await tester.pump();
      expect(find.text(label), findsOneWidget);
      expect(find.text('Source & connexion'), findsNothing);
    }
    await tester.pumpWidget(const SizedBox());
  });

  testWidgets('Nous affichons LIVE et maintenons l’ambre IMU 2 s', (
    tester,
  ) async {
    await tester.binding.setSurfaceSize(const Size(1280, 900));
    addTearDown(() => tester.binding.setSurfaceSize(null));
    final feed = FixtureFeed()
      ..stationActive = true
      ..reading = sample();
    addTearDown(feed.dispose);
    await tester.pumpWidget(host(feed));
    await openDiagnostic(tester);
    expect(find.textContaining('LIVE ·'), findsOneWidget);
    expect(find.text('IMU · Sonde immobile'), findsOneWidget);
    feed.publish(sample(flags: 0));
    await tester.pump();
    expect(find.text('IMU · Sonde en mouvement'), findsOneWidget);
    feed.publish(sample());
    await tester.pump(const Duration(seconds: 1));
    expect(find.text('IMU · Sonde en mouvement'), findsOneWidget);
    await tester.pump(const Duration(milliseconds: 1100));
    expect(find.text('IMU · Sonde immobile'), findsOneWidget);
    await tester.pumpWidget(const SizedBox());
  });

  for (final size in [const Size(375, 812), const Size(1440, 900)]) {
    testWidgets(
      'Nous conservons les commandes à ${size.width.toInt()} × ${size.height.toInt()}',
      (tester) async {
        await tester.binding.setSurfaceSize(size);
        addTearDown(() => tester.binding.setSurfaceSize(null));
        final feed = FixtureFeed()
          ..demoActive = true
          ..reading = sample();
        addTearDown(feed.dispose);
        await tester.pumpWidget(host(feed));
        await tester.pump();
        expect(find.byType(DecisionPanel), findsOneWidget);
        expect(find.byType(RadarScope), findsNothing);
        expect(find.text('Démonstration · données rejouées'), findsOneWidget);
        await tester.tap(find.text('Activer le son'));
        await tester.pump();
        expect(feed.soundRequests, 1);
        expect(feed.lastReplay, isFalse);
        await tester.tap(find.text('Couper le son'));
        await tester.pump();
        expect(feed.soundEnabled, isFalse);
        expect(feed.player.stops, greaterThan(0));
        expect(find.text('Activer le son'), findsOneWidget);
        await openDiagnostic(tester);
        expect(find.byType(RadarScope), findsOneWidget);
        expect(find.byType(GateProfile), findsOneWidget);
        expect(find.text('DÉMO · REJEU LOCAL'), findsOneWidget);
        expect(find.text('Capteurs Sonde'), findsOneWidget);
        expect(find.text('Source & connexion'), findsNothing);
        await openSource(tester);
        expect(inDialog(find.text('Source & connexion')), findsOneWidget);
        await tester.pumpWidget(host(feed, scale: 1.5));
        await tester.pumpAndSettle();
        expectNoLayoutError(tester, 'texte × 1,5');
        await tester.pumpWidget(const SizedBox());
      },
    );
  }

  testWidgets(
    'Nous affichons la Série, le choc, la perte radar et la réécoute',
    (tester) async {
      await tester.binding.setSurfaceSize(const Size(375, 1100));
      addTearDown(() => tester.binding.setSurfaceSize(null));
      final feed = FixtureFeed()
        ..stationActive = true
        ..stationSerialConnected = true
        ..reading = sample();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      expect(find.text('En attente d’une alerte confirmée'), findsOneWidget);
      final replay = find.widgetWithText(OutlinedButton, 'Réécouter');
      expect(
        tester.widget<OutlinedButton>(replay).onPressed,
        isNull,
        reason: 'réécoute visible, inactive sans annonce',
      );
      await openDiagnostic(tester);
      expect(find.text('STATION · SÉRIE'), findsOneWidget);
      expect(find.text('RF · 2 appareils BLE'), findsOneWidget);
      expect(find.text('Écho non confirmé · environ 2,5 m'), findsOneWidget);
      feed.publish(sample(shock: 120));
      await tester.pump();
      feed.publish(sample(flags: 4));
      await tester.pump();
      expect(find.text('RADAR SANS SIGNAL'), findsOneWidget);
      expect(find.text('Distance indisponible'), findsOneWidget);
      expect(
        find.text('Rien détecté'),
        findsOneWidget,
        reason: 'légende seule',
      );
      feed.publish(sample(distance: 800));
      await tester.pump();
      expect(find.text('Écho non confirmé · au-delà de 6 m'), findsOneWidget);
      feed.publish(null);
      await tester.pump();
      expect(find.byType(RadarScope), findsOneWidget);
      expect(find.text('EN ATTENTE DE TÉLÉMÉTRIE'), findsOneWidget);
      final confirmed = sample(state: 'confirmed');
      feed.alerts.add(
        AlertEntry(7, confirmed, DateTime(2026, 12, 5, 9, 30, 12)),
      );
      feed.voice = VoiceAlert({
        'alert_id': 7,
        'text': 'Prezans konfime.',
      }, asset: 'assets/audio/static.mp3');
      feed.soundEnabled = true;
      feed.publish(confirmed);
      await openOperator(tester);
      expect(
        tester.widget<Text>(find.text('Prezans konfime.')).style!.color,
        alertRed,
      );
      await tester.tap(replay);
      expect(feed.replayRequests, 1);
      await tester.pumpWidget(const SizedBox());
    },
  );

  test('Nous déduisons les trames manquantes de seq et le silence', () {
    var now = DateTime(2026, 12, 5, 20);
    final link = LinkMonitor(clock: () => now);
    addTearDown(link.dispose);
    link.update(sample(), live: false);
    expect(link.lossPct, isNull);
    for (final seq in [
      65530,
      65531,
      65532,
      65533,
      65535,
      0,
      1,
      1,
      3,
      4,
      5,
      6,
    ]) {
      now = now.add(const Duration(seconds: 2));
      link.update(sample(seq: seq), live: true);
    }
    expect(link.lossPct, closeTo(100 * 2 / 13, .01)); // 65534 et 2 manquantes
    expect(link.stale, isFalse);
    now = now.add(const Duration(seconds: 6));
    expect(link.stale, isTrue);
    link.update(null, live: false);
    expect(link.stale, isFalse);
    expect(link.lossPct, isNull);
  });

  testWidgets('La dernière lecture survit à une coupure et reste datée', (
    tester,
  ) async {
    var now = DateTime(2026, 12, 5, 20);
    final link = LinkMonitor(clock: () => now);
    var ticks = 0;
    link.addListener(() => ticks++);
    final reading = sample();
    link.update(reading, live: true, source: 'Station');
    expect((link.lastReading, link.lastReadingAt), (reading, now));
    final received = now;

    // Coupure : l’âge des valeurs continue d’avancer à l’écran.
    link.update(null, live: false, source: 'Station');
    now = now.add(const Duration(seconds: 3));
    await tester.pump(const Duration(seconds: 3));
    expect(ticks, 3);
    expect((link.lastReading, link.lastReadingAt), (reading, received));
    expect(link.age, isNull, reason: 'aucune liaison');

    // Autre source : plus rien de l’ancienne, et plus de minuterie.
    link.update(null, live: false, source: 'Démo');
    expect((link.lastReading, link.lastReadingAt), (null, null));
    await tester.pump(const Duration(seconds: 3));
    expect(ticks, 3);
    link.dispose();
  });

  test('Durées et heures : courtes, et datées si ce n’est pas aujourd’hui', () {
    expect(
      [
        const Duration(milliseconds: 6900),
        const Duration(seconds: 59),
        const Duration(seconds: 185),
        const Duration(hours: 1, minutes: 2, seconds: 59),
      ].map(durationText),
      ['6 s', '59 s', '3 min 5 s', '1 h 2 min'],
    );
    final time = DateTime(2026, 12, 23, 9, 5, 7);
    expect(momentText(time, DateTime(2026, 12, 23, 23, 59)), '09:05:07');
    expect(momentText(time, DateTime(2026, 12, 24)), '23/12 09:05:07');
  });

  testWidgets('Nous signalons une liaison muette sans figer l’alerte', (
    tester,
  ) async {
    await tester.binding.setSurfaceSize(const Size(1280, 1400));
    addTearDown(() => tester.binding.setSurfaceSize(null));
    var now = DateTime(2026, 12, 5, 20);
    final link = LinkMonitor(clock: () => now);
    final confirmed = sample(state: 'confirmed', seq: 1);
    final feed = FixtureFeed()
      ..stationActive = true
      ..reading = confirmed;
    feed.alerts.add(AlertEntry(3, confirmed, DateTime(2026, 12, 5, 20)));
    feed.voice = VoiceAlert({'alert_id': 3, 'text': 'Prezans konfime.'});
    addTearDown(feed.dispose);
    await tester.pumpWidget(host(feed, link: link));
    expect(find.text('Alerte confirmée'), findsOneWidget);
    expect(
      tester.widget<Text>(find.text('Prezans konfime.')).style!.color,
      alertRed,
    );
    now = now.add(const Duration(seconds: 7));
    await tester.pump(const Duration(seconds: 1));
    expect(find.text('Sonde muette'), findsOneWidget);
    expect(find.text('depuis 7 s'), findsOneWidget);
    expect(find.text('Sonde muette depuis 7 s'), findsOneWidget);
    expect(find.text('Alerte confirmée'), findsNothing);
    expect(find.text('Dernières alertes'), findsOneWidget);
    expect(find.text('20:00:00'), findsOneWidget);
    expect(find.text(' · Présence immobile'), findsOneWidget);
    expect(
      tester.widget<Text>(find.text('Prezans konfime.')).style!.color,
      isNot(alertRed),
    );
    await openDiagnostic(tester);
    expect(find.text('SONDE MUETTE'), findsOneWidget);
    expect(find.text('RF · veille'), findsOneWidget);
    expect(find.text('IMU · inconnue'), findsOneWidget);
    expect(find.textContaining('SILENCE · 7 s'), findsOneWidget);
    await openOperator(tester);
    feed.publish(sample(seq: 2));
    await tester.pump();
    expect(find.text('Rien détecté'), findsOneWidget);
    expect(find.text('Sonde muette'), findsNothing);
    await tester.pumpWidget(const SizedBox());
    link.dispose();
  });

  test('Scope 1D : faisceau et arc uniquement avec une distance reçue', () {
    ScopeLayers layers(Reading? r) {
      final now = DateTime(2026, 12, 6, 9);
      final smoother = DecisionSmoother();
      if (r != null) smoother.add(r, now);
      return ScopeLayers.of(r, smoother.at(now));
    }

    (bool, bool, bool) of(Reading? r) {
      final l = layers(r);
      return (l.ripples, l.sweep, l.arc);
    }

    expect(of(sample()), (true, true, true));
    expect(of(sample(distance: null)), (true, false, false));
    expect(of(sample(distance: 800)), (true, true, false));
    expect(of(sample(flags: 4)), (false, false, false));
    expect(of(sample(distance: 0)), (true, false, false), reason: 'artefact');
    expect(layers(sample()).rawEcho, isTrue, reason: 'écho non confirmé');
    expect(layers(sample(state: 'confirmed')).rawEcho, isFalse);
    expect(of(null), (false, false, false));
    expect(decimal(2.4, 2), '2,40');
    expect((halfMetres(50), halfMetres(100)), ('0,5 m', '1 m'));
  });

  testWidgets('Nous affichons l’analyse temporelle de la Station en Série', (
    tester,
  ) async {
    await tester.binding.setSurfaceSize(const Size(375, 812));
    addTearDown(() => tester.binding.setSurfaceSize(null));
    final feed = FixtureFeed()
      ..stationActive = true
      ..reading = sample(state: 'confirmed')
      ..assessment = Assessment({
        ...assessmentData(),
        'ble_count': 2,
        'ble_peak': 4,
      }, DateTime.now());
    addTearDown(feed.dispose);
    await tester.pumpWidget(host(feed));
    await openDiagnostic(tester);
    expect(find.text('2 · pic 4'), findsOneWidget);
    expect(find.text('ANALYSE TEMPORELLE · 30 S · STATION'), findsOneWidget);
    expect(find.text('Régulières · ~3,0 s'), findsOneWidget);
    expect(find.text('Rapprochement · −12,0 cm/s'), findsOneWidget);
    expect(find.text('64 % du temps'), findsOneWidget);
    expect(find.byType(GateProfile), findsNothing);
    feed.assessment = Assessment(
      assessmentData(
        regular: false,
        episodes: 2,
        period: null,
        trend: 'inconnue',
        slope: null,
      ),
      DateTime.now(),
    );
    feed.publish(sample(state: 'confirmed', seq: 43));
    await tester.pump();
    expect(find.text('2 frappes · rythme non établi'), findsOneWidget);
    expect(find.text('Inconnue'), findsOneWidget);
    feed.assessment = Assessment({
      ...assessmentData(),
      'last_age_s': 7.0,
      'ble_count': 2,
      'ble_peak': 4,
    }, DateTime.now());
    feed.publish(sample(state: 'confirmed', seq: 44));
    await tester.pump();
    expect(find.text('Appareils BLE'), findsNothing);
    feed.assessment = null;
    feed.publish(sample(state: 'confirmed', seq: 45));
    await tester.pump();
    expect(find.textContaining('ANALYSE TEMPORELLE'), findsNothing);
    await tester.pumpWidget(const SizedBox());
  });

  testWidgets('Nous basculons le son et grisons l’annonce dépassée', (
    tester,
  ) async {
    await tester.binding.setSurfaceSize(const Size(375, 812));
    addTearDown(() => tester.binding.setSurfaceSize(null));
    var now = DateTime(2026, 12, 6, 9);
    final link = LinkMonitor(clock: () => now);
    final confirmed = sample(state: 'confirmed');
    final feed = FixtureFeed()
      ..stationActive = true
      ..reading = confirmed;
    feed.alerts.add(AlertEntry(5, confirmed, DateTime(2026, 12, 6, 9)));
    feed.voice = VoiceAlert({
      'alert_id': 5,
      'text': 'Prezans konfime.',
    }, asset: 'assets/audio/static.mp3');
    addTearDown(feed.dispose);
    await tester.pumpWidget(host(feed, link: link));
    expect(find.text('alerte en cours · son coupé'), findsOneWidget);
    expect(find.text('Réactiver le son\net réécouter'), findsOneWidget);
    await tester.tap(find.text('Activer le son'));
    await tester.pump();
    expect(feed.lastReplay, isTrue);
    expect(find.text('alerte en cours'), findsOneWidget);
    await tester.tap(find.text('Couper le son'));
    await tester.pump();
    expect(feed.soundEnabled, isFalse);
    Color? announcement() =>
        tester.widget<Text>(find.text('Prezans konfime.')).style!.color;
    now = now.add(const Duration(seconds: 4));
    feed.publish(sample(seq: 43));
    await tester.pump();
    expect(announcement(), alertRed, reason: 'alerte encore à l’écran');
    now = now.add(const Duration(seconds: 2));
    feed.publish(sample(seq: 44));
    await tester.pump();
    expect(announcement(), ink.withValues(alpha: .7));
    expect(find.text('précédente · plus d’alerte en cours'), findsOneWidget);
    await tester.tap(find.text('Activer le son'));
    await tester.pump();
    expect(feed.lastReplay, isFalse);
    await tester.pumpWidget(const SizedBox());
    link.dispose();
  });

  for (final scale in [1.0, 1.3]) {
    testWidgets('Aucun débordement à 375 × 812 en USB-OTG (texte × $scale)', (
      tester,
    ) async {
      await tester.binding.setSurfaceSize(const Size(375, 812));
      addTearDown(() => tester.binding.setSurfaceSize(null));
      final feed = FixtureFeed(
        probe: FakeProbeLink(attached: [espressifProbe]),
      );
      feed
        ..probeSelected = true
        ..probeDevices = [espressifProbe]
        ..reading = sample(state: 'confirmed', shock: 300, flags: 0x09)
        ..assessment = Assessment(assessmentData(), DateTime.now());
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed, scale: scale));
      expect(find.byType(DecisionPanel), findsOneWidget);
      expectNoLayoutError(tester, 'Vue Opérateur');
      await openDiagnostic(tester);
      expect(find.text('SONDE · USB-OTG'), findsOneWidget);
      expect(find.text('RF · 2 appareils BLE'), findsOneWidget);
      expect(find.text('Diagnostic USB-OTG'), findsOneWidget);
      expectNoLayoutError(tester, 'Vue Diagnostic');
      await openSource(tester);
      expect(inDialog(find.textContaining('Ouvrir Sonde')), findsOneWidget);
      expectNoLayoutError(tester, 'Source');
      await tester.pumpWidget(const SizedBox());
    });
  }
}
