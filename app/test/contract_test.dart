// L’app comparée au contrat commun du firmware, de la Station et de l’app :
// contract/protocol.json.

import 'dart:async';
import 'dart:convert';

import 'package:blindstorm/alert_episodes.dart';
import 'package:blindstorm/alert_frame.dart';
import 'package:blindstorm/display_state.dart';
import 'package:blindstorm/feed.dart';
import 'package:blindstorm/feed/feed_base.dart';
import 'package:blindstorm/feed/operator_channel.dart';
import 'package:blindstorm/feed/rf_scan_session.dart';
import 'package:blindstorm/operator_message.dart';
import 'package:blindstorm/rf_scan.dart';
import 'package:blindstorm/sensor_mute.dart';
import 'package:blindstorm/tactical.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/contract.dart';
import 'support/fakes.dart';
import 'support/frames.dart';

typedef Check = void Function(BlindStormFeed feed, dynamic data);
typedef Gesture = FutureOr<Object?> Function(BlindStormFeed feed);

/// Chaque valeur lue par l’app, sous le nom de son champ JSON, est celle du
/// contrat.
void expectFields(Map<String, Object?> read, dynamic data) =>
    expect(read, {for (final field in read.keys) field: data[field]});

Map<String, Object?> readingFields(Reading reading) => {
  'classification': reading.classification,
  'state': reading.state,
  'confidence_pct': reading.confidence,
  'dist_cm': reading.distance,
  'gates': reading.gates,
  'capture': reading.capture?.name,
  'capture_ms': reading.captureMs,
  'piezo_shock': reading.piezoShock,
  'ble_count': reading.bleCount,
  'flags': reading.flags,
  'node_id': reading.nodeId,
  'seq': reading.seq,
};

Map<String, Object?> assessmentFields(Assessment assessment) => {
  'node_id': assessment.nodeId,
  'frames': assessment.frames,
  'loss_pct': assessment.lossPct,
  'last_age_s': assessment.lastAgeS,
  'window_s': assessment.windowS,
  'ble_count': assessment.bleCount,
  'ble_peak': assessment.blePeak,
  'confirmed_pct': assessment.confirmedPct,
  'imu_moving_pct': assessment.imuMovingPct,
  'dist_trend': assessment.distTrend,
  'dist_slope_cm_s': assessment.distSlope,
  'knock_episodes': assessment.knockEpisodes,
  'knock_regular': assessment.knockRegular,
  'knock_period_s': assessment.knockPeriodS,
};

Map<String, Object?> messageFields(OperatorMessage message) => {
  'direction': message.fromQg ? 'qg_to_probe' : 'probe_to_qg',
  'node_id': message.nodeId,
  'msg_seq': message.msgSeq,
  'text': message.text,
  'timestamp_ms': message.time.millisecondsSinceEpoch,
  'rssi': message.rssi,
  'snr': message.snr,
};

Map<String, Object?> scanFields(RfScanResult scan) => {
  'node_id': scan.nodeId,
  'scan_seq': scan.scanSeq,
  'mode': scan.mode.wire,
  'triggered_by': scan.origin.name,
  'ble_ok': scan.bleOk,
  'wifi_ok': scan.wifiOk,
  'partial': scan.partial,
  'duration_s': scan.durationS,
  'channels_scanned': scan.channelsScanned,
  'ble_count': scan.bleCount,
  'ble_close_count': scan.bleCloseCount,
  'ble_max_rssi': scan.bleMaxRssi,
  'wifi_clients': scan.wifiClients,
  'wifi_close_clients': scan.wifiCloseClients,
  'wifi_max_rssi': scan.wifiMaxRssi,
  'wifi_aps': scan.wifiAps,
  'timestamp_ms': scan.time.millisecondsSinceEpoch,
  'rssi': scan.rssi,
  'snr': scan.snr,
};

/// Flux réel relié à une fausse Station, une fois ce premier statut reçu.
Future<(BlindStormFeed, FakeSocket)> connect(
  WidgetTester tester, {
  required String mode,
}) async {
  final socket = FakeSocket();
  final feed = BlindStormFeed(
    player: FakeVoicePlayer(),
    probe: FakeProbeLink(supported: false),
    connector: (_) => socket,
    stationSupported: true,
  )..connect(BlindStormFeed.defaultUrl);
  final status = protocol['station_messages']['status_$mode'];
  socket.incoming.add(jsonEncode(status));
  await tester.pump();
  expect(feed.stationActive, isTrue);
  return (feed, socket);
}

void main() {
  final frames = protocol['alert_frames'] as ContractData;

  group('Codes et bornes', () {
    final codes = protocol['codes'] as ContractData;

    test('Trame d’alerte', () {
      for (final (name, offset, count) in [
        ('frame_type', 1, AlertFrameType.values.length),
        ('classification', 12, AlertClass.values.length),
        ('state', 13, AlertState.values.length),
      ]) {
        final values = codes[name] as ContractData;
        expect(values, hasLength(count));
        values.forEach((label, code) {
          final frame = AlertFrameV2.decode(withChanges({offset: code as int}));
          expect(frame.toSerialData()[name], label);
        });
      }
      expect(codes['flags'], {
        'imu_stable': alertFlagImuStable,
        'ble_devices': alertFlagBleDevices,
        'radar_lost': alertFlagRadarLost,
        'piezo_shock': alertFlagPiezoShock,
      });
      (codes['flags'] as ContractData).forEach((flag, bit) {
        final frame = AlertFrameV2.decode(withChanges({15: bit as int}));
        expect(
          {
            if (frame.imuStable) 'imu_stable',
            if (frame.bleDevices) 'ble_devices',
            if (frame.radarLost) 'radar_lost',
            if (frame.piezoDetected) 'piezo_shock',
          },
          {flag},
        );
      });
    });

    test('Balayage RF et scénarios', () {
      expect([
        for (final mode in RfScanMode.values) mode.wire,
      ], (codes['rf_scan_mode'] as ContractData).keys);
      expect(codes['rf_scan_flags'], {
        'full': rfFlagFull,
        'ble_ok': rfFlagBleOk,
        'wifi_ok': rfFlagWifiOk,
        'from_qg': rfFlagFromQg,
        'partial': rfFlagPartial,
      });
      expect([
        for (final scenario in Scenario.values) scenario.name,
      ], codes['scenario']);
    });

    testWidgets('Tendances de distance', (tester) async {
      const labels = {
        'stable': 'Stable · ',
        'rapprochement': 'Rapprochement · ',
        'éloignement': 'Éloignement · ',
        'inconnue': 'Inconnue',
      };
      expect(labels.keys, codes['dist_trend']);
      final data = protocol['station_messages']['assessment']['data'] as Map;
      for (final MapEntry(key: trend, value: label) in labels.entries) {
        final assessment = Assessment({
          ...data,
          'dist_trend': trend,
        }, DateTime.now());
        await tester.pumpWidget(
          MaterialApp(home: AssessmentSummary(assessment: assessment)),
        );
        expect(find.textContaining(label), findsOneWidget);
      }
    });

    test('Bornes, délais et capacités', () {
      expectFields({
        'alert_frame_bytes': alertFrameSize,
        'message_text_bytes': operatorTextMaxBytes,
        'rf_rssi_none': rfRssiNone,
        'rf_rssi_close_dbm': rfRssiCloseDbm,
        'rf_wifi_channel_max': rfMaxWifiChannel,
        'silence_ms': AlertEpisodes.silenceMs,
        'voice_interval_ms': AlertEpisodes.voiceIntervalMs,
        'message_dedup_ms': OperatorChannel.downlinkDedupWindow.inMilliseconds,
        'message_cooldown_ms': OperatorChannel.operatorCooldown.inMilliseconds,
        'rf_scan_dedup_ms': RfScanSession.rfScanDedupWindow.inMilliseconds,
        'rf_scan_cooldown_ms': RfScanSession.rfScanCooldown.inMilliseconds,
        'alerts_kept': FeedBase.alertsMax,
        'messages_kept': OperatorChannel.operatorMessagesMax,
        'rf_scans_kept': RfScanSession.rfScanHistoryMax,
      }, protocol['limits']);
      // L’écran et la liaison deviennent muets quand l’épisode se ferme.
      expectFields({
        'silence_ms': LinkMonitor.staleAfter.inMilliseconds,
      }, protocol['limits']);
    });
  });

  group('Trame d’alerte de 24 octets', () {
    frames.forEach((name, frame) {
      test(name, () {
        final decoded = AlertFrameV2.decode(hexBytes(frame['hex'] as String));
        expect(decoded.toSerialData(), frame['data']);
        final reading = Reading(frame['data'] as ContractData);
        expectFields(readingFields(reading), frame['data']);

        final smoother = DecisionSmoother();
        final start = DateTime(2026, 12, 25);
        var now = start;
        while (now.difference(start) <= const Duration(seconds: 3)) {
          smoother.add(reading, now);
          now = now.add(const Duration(milliseconds: 500));
        }
        expect(smoother.at(now).verdict.name, frame['verdict']);
      });
    });

    test('Trames tolérées', () {
      (protocol['tolerated_alert_frames'] as ContractData).forEach((
        name,
        frame,
      ) {
        final decoded = AlertFrameV2.decode(hexBytes(frame['hex'] as String));
        final model = frames[frame['reads_as']];
        expect(decoded.toSerialData(), model['data'], reason: name);
      });
    });

    test('Trames refusées', () {
      const reasons = {
        'BadLength': '24 octets',
        'BadCrc': 'CRC',
        'BadVersion': 'Version ou type',
        'BadType': 'Version ou type',
        'BadField': 'Champ',
      };
      (protocol['rejected_alert_frames'] as ContractData).forEach((
        name,
        frame,
      ) {
        expect(
          () => AlertFrameV2.decode(hexBytes(frame['hex'] as String)),
          throwsA(
            isFormatException.having(
              (error) => error.message,
              'message',
              contains(reasons[frame['status']]!),
            ),
          ),
          reason: name,
        );
      });
    });
  });

  group('Station → app', () {
    final messages = <String, dynamic>{
      ...protocol['station_messages'] as ContractData,
      for (final MapEntry(key: name, value: event)
          in (protocol['uplink'] as ContractData).entries)
        name: ContractData({
          'version': 1,
          'type': event['type'],
          'mode': 'serial',
          'timestamp_ms': event['data']['timestamp_ms'],
          'data': event['data'],
        }),
    };

    /// Ce que l’écran retient de chaque message.
    final checks = <String, Check>{
      'status_replay': (feed, data) =>
          expectFields({'scenario': feed.scenario?.name}, data),
      'status_serial': (feed, data) => expectFields({
        'scenario': feed.scenario?.name,
        'serial_connected': feed.stationSerialConnected,
      }, data),
      'status_journal_stopped': (feed, data) => expectFields({
        'serial_connected': feed.stationSerialConnected,
        'journal_error': feed.stationJournalError,
      }, data),
      'telemetry_replay': (feed, data) =>
          expectFields(readingFields(feed.reading!), data),
      'alert': (feed, data) {
        final alert = feed.alerts.single;
        expectFields({
          ...readingFields(alert.reading),
          'alert_id': alert.id,
        }, data);
        expect(
          alert.time.millisecondsSinceEpoch,
          messages['alert']['timestamp_ms'],
        );
      },
      'voice_text': (feed, data) {
        final voice = feed.voice!;
        expectFields({'alert_id': voice.id, 'text': voice.text}, data);
        expect(voice.hasAudio, isFalse);
      },
      'voice_clip': (feed, data) {
        final voice = feed.voice!;
        expectFields({'alert_id': voice.id, 'text': voice.text}, data);
        expect(
          voice.embedded,
          'data:${data['mime']};base64,${data['audio_base64']}',
        );
      },
      for (final name in ['assessment', 'assessment_first_frame'])
        name: (feed, data) =>
            expectFields(assessmentFields(feed.assessment!), data),
      for (final name in ['operator_message', 'operator_message_sent'])
        name: (feed, data) =>
            expectFields(messageFields(feed.operatorMessages.single), data),
      for (final name in ['rf_scan_full', 'rf_scan_partial'])
        name: (feed, data) =>
            expectFields(scanFields(feed.rfScans.single), data),
      'rf_scan_requested': (feed, data) {
        expect(feed.rfScanActive, isTrue);
        expectFields({'mode': feed.rfScanMode?.wire}, data);
      },
      'error_serial_lost': (feed, _) {
        expect(feed.message, BlindStormFeed.gatewayLostMessage);
        expect(feed.stationSerialConnected, isFalse);
      },
      'error_invalid_command': (feed, _) => expect(
        feed.message,
        'La Station a refusé le changement de scénario.',
      ),
      for (final code in [
        'operator_message_invalid',
        'operator_message_failed',
      ])
        'error_$code': (feed, data) => expect(
          feed.operatorStatus,
          'Message non transmis · ${data['reason']}.',
        ),
      for (final code in [
        'rf_scan_invalid',
        'rf_scan_failed',
        'rf_scan_cooldown',
      ])
        'error_$code': (feed, data) => expect(
          feed.rfScanStatus,
          'Balayage non lancé · ${data['reason']}.',
        ),
    };

    test('Chaque message du contrat est vérifié', () {
      expect(checks.keys, unorderedEquals(messages.keys));
    });

    checks.forEach((name, check) {
      testWidgets(name, (tester) async {
        final message = messages[name];
        final (feed, socket) = await connect(
          tester,
          mode: message['mode'] as String,
        );
        socket.incoming.add(jsonEncode(message));
        await tester.pump();
        check(feed, message['data']);
        feed.dispose();
      });
    });

    test('Aucun champ lu hors du contrat', () {
      for (final message in messages.values) {
        final data = message['data'] as ContractData;
        final _ = switch (message['type']) {
          'telemetry' || 'alert' => Reading(data),
          'voice' => VoiceAlert(data),
          'assessment' => Assessment(data, DateTime.now()),
          'operator_message' => OperatorMessage(data),
          'rf_scan_result' => RfScanResult.fromStation(data),
          _ => null,
        };
      }
    });

    test('Les doublures des autres tests ont les champs du contrat', () {
      final sent = protocol['uplink'];
      for (final (fake, data) in [
        (serialData(), frames['knock']['data']),
        (operatorData('Reçu'), sent['operator_message']['data']),
        (rfScanData(), sent['rf_scan_full']['data']),
        (assessmentData(), messages['assessment']['data']),
      ]) {
        expect(fake.keys, unorderedEquals((data as ContractData).keys));
      }
    });
  });

  group('App → Station', () {
    final commands = protocol['app_commands'] as ContractData;
    final gestures = <String, Gesture>{
      'set_scenario': (feed) => feed.selectScenario(Scenario.static),
      'operator_message': (feed) => feed.sendToProbe('Évacuez la zone'),
      'rf_scan_fast': (feed) => feed.triggerRfScan(RfScanMode.fast),
      'rf_scan_full': (feed) => feed.triggerRfScan(RfScanMode.full),
    };

    test('Chaque commande du contrat est vérifiée', () {
      expect(gestures.keys, unorderedEquals(commands.keys));
    });

    gestures.forEach((name, gesture) {
      testWidgets(name, (tester) async {
        final (feed, socket) = await connect(
          tester,
          mode: name == 'set_scenario' ? 'replay' : 'serial',
        );
        await gesture(feed);
        expect(
          jsonDecode(socket.sent.single as String),
          commands[name]['json'],
        );
        feed.dispose();
      });
    });
  });

  group('Téléphone ↔ Sonde en USB-OTG', () {
    final lines = protocol['phone_lines'] as ContractData;
    final gestures = <String, Gesture>{
      'operator_message': (feed) =>
          feed.sendOperatorMessage('Victime localisée'),
      'rf_scan_fast': (feed) => feed.triggerRfScan(RfScanMode.fast),
      'rf_scan_full': (feed) => feed.triggerRfScan(RfScanMode.full),
      for (final sensor in ProbeSensor.values) ...{
        'mute_${sensor.name}': (feed) => feed.setSensorMute(sensor.wire, true),
        'unmute_${sensor.name}': (feed) =>
            feed.setSensorMute(sensor.wire, false),
      },
    };

    Future<(BlindStormFeed, FakeProbeLink)> open() async {
      final probe = FakeProbeLink(attached: [espressifProbe]);
      final feed = BlindStormFeed(player: FakeVoicePlayer(), probe: probe);
      await feed.selectProbe();
      return (feed, probe);
    }

    test('Chaque ligne du contrat est vérifiée', () {
      expect(gestures.keys, unorderedEquals(lines.keys));
    });

    gestures.forEach((name, gesture) {
      testWidgets(name, (tester) async {
        final (feed, probe) = await open();
        await gesture(feed);
        expect(utf8.decode(probe.written.single), lines[name]);
        feed.dispose();
      });
    });

    testWidgets('Trames de la Sonde lues comme celles de la Station', (
      tester,
    ) async {
      final (feed, probe) = await open();
      for (final name in ['rf_scan_full', 'rf_scan_partial']) {
        final event = protocol['uplink'][name];
        probe.deliver(hexBytes(event['lora'] as String));
        // Horodatage local ; aucun lien LoRa mesuré par USB.
        final read = scanFields(feed.rfScans.first)
          ..removeWhere(
            (field, _) => ['timestamp_ms', 'rssi', 'snr'].contains(field),
          );
        expectFields(read, event['data']);
      }
      final order = protocol['app_commands']['operator_message'];
      probe.deliver(hexBytes(order['lora'] as String));
      expect(feed.operatorMessages.single.fromQg, isTrue);
      expect(feed.operatorMessages.single.text, order['json']['text']);
      feed.dispose();
    });
  });
}
