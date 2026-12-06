import 'dart:async';
import 'dart:convert';

import 'package:blindstorm/feed.dart';
import 'package:blindstorm/main.dart';
import 'package:blindstorm/operator_message.dart';
import 'package:blindstorm/platform/probe_link_usb.dart';
import 'package:blindstorm/rf_scan.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:usb_serial/usb_serial.dart';

import 'support/fakes.dart';
import 'support/frames.dart';

const device = {
  'deviceName': '/dev/bus/usb/001/002',
  'vid': 0x303a,
  'pid': 0x1001,
  'productName': 'Sonde',
  'manufacturerName': 'Espressif',
  'deviceId': 7,
  'serialNumber': 'test',
  'interfaceCount': 2,
};
const portName = 'usb_serial/UsbSerialPortAdapter/99';
const codec = StandardMethodCodec();

/// Canaux Android de `usb_serial` 0.6.0 simulés : liste, création du port,
/// réglages, flux d’entrée et événements de branchement.
class UsbChannels {
  UsbChannels(this.tester, {this.createError}) {
    final messenger = tester.binding.defaultBinaryMessenger;
    messenger.setMockMethodCallHandler(const MethodChannel('usb_serial'), (
      call,
    ) async {
      if (call.method == 'listDevices') return devices;
      if (call.method == 'create') {
        if (createError case final error?) throw error;
        active = creations++ == 0 ? portName : '$portName-$creations';
        messenger
          ..setMockMethodCallHandler(MethodChannel(active), (call) async {
            calls.add(call);
            return call.method == 'open' || call.method == 'close'
                ? true
                : null;
          })
          ..setMockMethodCallHandler(
            MethodChannel('$active/stream'),
            (_) async => null,
          );
        return active;
      }
      throw PlatformException(code: 'unexpected', message: call.method);
    });
    messenger.setMockMethodCallHandler(
      const MethodChannel('usb_serial/usb_events'),
      (_) async => null,
    );
  }

  final WidgetTester tester;
  final Object? createError;
  final calls = <MethodCall>[];
  List<Map<String, Object>> devices = [device];
  String active = portName;
  int creations = 0;

  Iterable<String> get methods => calls.map((call) => call.method);

  Future<void> _push(String channel, Object? event) async {
    final delivered = Completer<void>();
    tester.binding.channelBuffers.push(
      channel,
      codec.encodeSuccessEnvelope(event),
      (_) => delivered.complete(),
    );
    await tester.pump();
    await delivered.future;
    await tester.pump();
  }

  /// Octets émis par la Sonde sur le port ouvert.
  Future<void> send(List<int> bytes) =>
      _push('$active/stream', Uint8List.fromList(bytes));

  /// Branchement ou débranchement signalé par Android.
  Future<void> usbEvent(String action) =>
      _push('usb_serial/usb_events', {...device, 'event': action});
}

/// Flux réel sur `UsbProbeLink` ; les captures de démonstration (80 ko,
/// décodées hors du fil principal) sont inutiles pour la liaison USB.
class UsbConsoleFeed extends BlindStormFeed {
  UsbConsoleFeed() : super(player: FakeVoicePlayer(), stationSupported: false);

  @override
  Future<void> start() => refreshProbes(connect: true);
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

/// Laisse aboutir les annulations de flux natifs (temps réel), puis redessine.
Future<void> settleReal(WidgetTester tester) async {
  await tester.runAsync(
    () => Future<void>.delayed(const Duration(milliseconds: 50)),
  );
  await tester.pump();
  await tester.pump();
}

final android = TargetPlatformVariant.only(TargetPlatform.android);

void main() {
  testWidgets(
    'UsbProbeLink : DTR/RTS bas avant open, 115200 8N1, fragments, fermeture',
    (tester) async {
      final channels = UsbChannels(tester);
      final link = UsbProbeLink();
      addTearDown(link.dispose);
      final received = <int>[];
      link.onBytes = received.addAll;
      expect(link.supported, isTrue);

      final devices = await link.devices();
      expect(devices.single.espressif, isTrue);
      expect(devices.single.usbId, '303a:1001');
      expect(devices.single.name, 'Sonde');
      await link.open(devices.single);
      expect(channels.methods, [
        'setDTR',
        'setRTS',
        'setFlowControl',
        'setPortParameters',
        'open',
      ]);
      expect(channels.calls[0].arguments, {'value': false});
      expect(channels.calls[1].arguments, {'value': false});
      expect(channels.calls[2].arguments, {'flowControl': 0});
      expect(channels.calls[3].arguments, {
        'baudRate': 115200,
        'dataBits': 8,
        'stopBits': 1,
        'parity': 0,
      });

      await channels.send(golden.take(9).toList());
      await channels.send(golden.sublist(9));
      expect(received, golden);

      // L’annulation d’un EventChannel se termine hors du temps simulé.
      await tester.runAsync(link.close);
      expect(channels.methods.last, 'close');
    },
    variant: android,
  );

  testWidgets(
    'UsbProbeLink : écriture MSG: sur le canal natif, refusée port fermé',
    (tester) async {
      final channels = UsbChannels(tester);
      final link = UsbProbeLink();
      addTearDown(link.dispose);
      await expectLater(
        link.write(operatorCommand('Victime localisée')),
        throwsStateError,
      );
      await link.open((await link.devices()).single);
      await link.write(operatorCommand('Victime localisée'));
      final write = channels.calls.last;
      expect(write.method, 'write');
      final data = (write.arguments as Map)['data'] as Uint8List;
      expect(utf8.decode(data), 'MSG:Victime localisée\n');
      expect(data.last, 0x0a);
      await tester.runAsync(link.close);
      await expectLater(
        link.write(operatorCommand('Zone sécurisée')),
        throwsStateError,
      );
      expect(channels.methods.where((m) => m == 'write'), hasLength(1));
    },
    variant: android,
  );

  testWidgets(
    'Console Android : Sonde ouverte au branchement, trame affichée, port refermé puis rouvert',
    (tester) async {
      await tester.binding.setSurfaceSize(const Size(375, 812));
      addTearDown(() => tester.binding.setSurfaceSize(null));
      final channels = UsbChannels(tester);
      final feed = UsbConsoleFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      expect(channels.methods, [
        'setDTR',
        'setRTS',
        'setFlowControl',
        'setPortParameters',
        'open',
      ]);
      expect(find.text('SONDE · USB-OTG'), findsOneWidget);
      expect(find.text('LIVE · en attente'), findsOneWidget);
      expect(find.text('Station locale'), findsNothing);

      await channels.send([0, 0xff, ...golden.take(9)]);
      expect(find.text('MESURE SONDE · USB-OTG'), findsNothing);
      await channels.send(golden.sublist(9));
      expect(
        find.text('Alerte confirmée'),
        findsNWidgets(2),
      ); // décision + légende
      expect(find.text('MESURE SONDE · USB-OTG'), findsOneWidget);
      expect(
        find.text('Distance reçue · 11,27 m · hors échelle'),
        findsOneWidget,
      );
      expect(find.textContaining('LIVE · 0 s'), findsOneWidget);
      expect(find.byType(GateProfile), findsNothing, reason: 'pas de portes');

      await tester.ensureVisible(find.text('Télémétrie avancée'));
      await tester.tap(find.text('Télémétrie avancée'));
      await tester.pump(const Duration(milliseconds: 400));
      expect(find.text('Diagnostic USB-OTG'), findsOneWidget);
      expect(find.text('4660'), findsWidgets);
      expect(
        find.text('USB-OTG · port ouvert · 115200 bauds 8N1 · DTR/RTS bas'),
        findsOneWidget,
      );

      await tester.ensureVisible(find.text('Fermer le port'));
      final close = tester.widget<OutlinedButton>(
        find.widgetWithText(OutlinedButton, 'Fermer le port'),
      );
      await tester.runAsync(() async => close.onPressed!());
      await settleReal(tester);
      expect(channels.methods.where((m) => m == 'close'), hasLength(1));
      expect(find.text('USB-OTG · port fermé'), findsOneWidget);
      expect(find.text('EN ATTENTE DE TÉLÉMÉTRIE'), findsOneWidget);

      final reopen = tester.widget<OutlinedButton>(
        find.ancestor(
          of: find.textContaining('Ouvrir Sonde'),
          matching: find.byType(OutlinedButton),
        ),
      );
      reopen.onPressed!();
      await tester.pump();
      await tester.pump();
      expect(channels.creations, 2);
      await channels.send(frameBytes(seq: 4661, uptime: 0x89abcdef + 2000));
      expect(find.text('4661'), findsWidgets);
      expect(
        find.text('Continuité seq / uptime vérifiée pour cette Sonde.'),
        findsOneWidget,
      );
      final error = tester.takeException();
      expect(
        error,
        isNull,
        reason: error is FlutterError ? error.toStringDeep() : null,
      );
      await tester.pumpWidget(const SizedBox());
    },
    variant: android,
  );

  testWidgets(
    'Console Android : débranchement signalé puis reprise automatique',
    (tester) async {
      final channels = UsbChannels(tester);
      final feed = UsbConsoleFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      await channels.send(golden);
      expect(find.text('MESURE SONDE · USB-OTG'), findsOneWidget);

      channels.devices = [];
      await channels.usbEvent(UsbEvent.ACTION_USB_DETACHED);
      await settleReal(tester);
      expect(
        find.text(
          'Sonde débranchée. Rebranchez-la : la lecture reprend automatiquement.',
        ),
        findsOneWidget,
      );
      expect(find.text('EN ATTENTE DE TÉLÉMÉTRIE'), findsOneWidget);
      expect(find.textContaining('LIVE'), findsNothing);

      channels.devices = [device];
      await channels.usbEvent(UsbEvent.ACTION_USB_ATTACHED);
      await settleReal(tester);
      expect(channels.creations, 2);
      expect(find.text('LIVE · en attente'), findsOneWidget);
      await channels.send(golden);
      expect(find.text('MESURE SONDE · USB-OTG'), findsOneWidget);
      await tester.pumpWidget(const SizedBox());
    },
    variant: android,
  );

  testWidgets(
    'Console Android : message du QG (FE 4E) et Trame d’alerte mêlés sur l’USB-OTG',
    (tester) async {
      await tester.binding.setSurfaceSize(const Size(375, 812));
      addTearDown(() => tester.binding.setSurfaceSize(null));
      final channels = UsbChannels(tester);
      final feed = UsbConsoleFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      expect(
        find.text(
          'Aucune consigne du QG · écoute LoRa active.',
          skipOffstage: false,
        ),
        findsOneWidget,
      );

      // Recopie de la Sonde : message du QG, Trame d’alerte, puis répétition
      // radio du même message (même msg_seq), découpés au hasard de l’USB.
      final stream = [...downlinkGolden, ...golden, ...downlinkGolden];
      await channels.send(stream.sublist(0, 7));
      await channels.send(stream.sublist(7, 30));
      await channels.send(stream.sublist(30));

      expect(feed.probeDecoder.validFrames, 1);
      expect(feed.probeDecoder.discardedBytes, 0);
      expect(find.text('MESURE SONDE · USB-OTG'), findsOneWidget);
      expect(
        feed.operatorMessages,
        hasLength(1),
        reason: 'répétition dédupliquée',
      );
      expect(feed.operatorMessages.single.fromQg, isTrue);
      expect(find.text('Évacuez la zone', skipOffstage: false), findsOneWidget);
      expect(
        find.text(
          'Aucune consigne du QG · écoute LoRa active.',
          skipOffstage: false,
        ),
        findsNothing,
      );
      final error = tester.takeException();
      expect(
        error,
        isNull,
        reason: error is FlutterError ? error.toStringDeep() : null,
      );
      await tester.pumpWidget(const SizedBox());
    },
    variant: android,
  );

  testWidgets(
    'Console Android : autorisation refusée affichée sans trame fabriquée',
    (tester) async {
      UsbChannels(
        tester,
        createError: PlatformException(
          code: 'permission',
          message: 'Permission USB refusée',
        ),
      );
      final feed = UsbConsoleFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      expect(
        find.text('Connexion USB impossible : Permission USB refusée'),
        findsOneWidget,
      );
      expect(find.text('EN ATTENTE DE TÉLÉMÉTRIE'), findsOneWidget);
      expect(find.textContaining('LIVE'), findsNothing);
      expect(feed.reading, isNull);
      await tester.pumpWidget(const SizedBox());
    },
    variant: android,
  );

  testWidgets(
    'UsbProbeLink : commandes SCAN_RF:FAST et SCAN_RF:FULL écrites telles quelles',
    (tester) async {
      final channels = UsbChannels(tester);
      final link = UsbProbeLink();
      addTearDown(link.dispose);
      await link.open((await link.devices()).single);
      await link.write(RfScanMode.fast.command);
      await link.write(RfScanMode.full.command);
      final writes = [
        for (final call in channels.calls.where((c) => c.method == 'write'))
          (call.arguments as Map)['data'] as Uint8List,
      ];
      expect(writes.map(ascii.decode), ['SCAN_RF:FAST\n', 'SCAN_RF:FULL\n']);
      await tester.runAsync(link.close);
    },
    variant: android,
  );

  testWidgets(
    'Console Android : Scan complet, bilan FE 4F mêlé à la Trame d’alerte sur l’USB-OTG',
    (tester) async {
      await tester.binding.setSurfaceSize(const Size(375, 812));
      addTearDown(() => tester.binding.setSurfaceSize(null));
      final channels = UsbChannels(tester);
      final feed = UsbConsoleFeed();
      addTearDown(feed.dispose);
      await tester.pumpWidget(host(feed));
      await tester.pump();
      expect(feed.rfScanAvailable, isTrue);

      await tester.ensureVisible(find.text(RfScanMode.full.label));
      await tester.tap(find.text(RfScanMode.full.label));
      await tester.pump();
      await tester.pump();
      final write = channels.calls.lastWhere((call) => call.method == 'write');
      expect(
        ascii.decode((write.arguments as Map)['data'] as Uint8List),
        'SCAN_RF:FULL\n',
      );
      expect(feed.rfScanPhase, RfScanPhase.scanning);

      // Heartbeat recopié pendant le balayage, puis bilan, découpés par l’USB.
      final stream = [...golden, ...rfScanBytes(flags: 0x07, channels: 11)];
      await channels.send(stream.sublist(0, 20));
      await channels.send(stream.sublist(20, 33));
      await channels.send(stream.sublist(33));
      expect(feed.probeDecoder.validFrames, 1);
      expect(feed.probeDecoder.discardedBytes, 0);
      expect(feed.rfScans.single.origin, RfScanOrigin.probe);
      expect(feed.rfScans.single.mode, RfScanMode.full);
      expect(feed.rfScanPhase, RfScanPhase.cooldown);
      expect(find.text('MESURE SONDE · USB-OTG'), findsOneWidget);
      expect(
        find.text('Points d’accès / Hotspots', skipOffstage: false),
        findsOneWidget,
      );
      final error = tester.takeException();
      expect(
        error,
        isNull,
        reason: error is FlutterError ? error.toStringDeep() : null,
      );
      await tester.pumpWidget(const SizedBox());
      await tester.pump(BlindStormFeed.rfScanCooldown);
    },
    variant: android,
  );
}
