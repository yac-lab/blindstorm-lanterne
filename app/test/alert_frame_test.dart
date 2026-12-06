import 'dart:convert';

import 'package:blindstorm/alert_frame.dart';
import 'package:blindstorm/feed.dart';
import 'package:flutter/foundation.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/frames.dart';

Uint8List sequence(int seq, int uptime, {int node = 42}) =>
    frameBytes(seq: seq, uptime: uptime, node: node);

void main() {
  test('CRC CCITT-FALSE : référence 123456789', () {
    expect(crc16CcittFalse(ascii.encode('123456789')), 0x29b1);
  });

  test('GOLDEN Station : tous les champs et little-endian', () {
    final frame = AlertFrameV2.decode(golden);
    expect(frame.type, AlertFrameType.alert);
    expect(frame.seq, 0x1234);
    expect(frame.uptimeMs, 0x89abcdef);
    expect(frame.distanceCm, 0x0467);
    expect(frame.piezoShock, 0x5678);
    expect(frame.classification, AlertClass.structuralKnock);
    expect(frame.state, AlertState.confirmed);
    expect(frame.confidencePct, 99);
    expect(frame.flags, 11);
    expect(frame.radarState, 3);
    expect(frame.bleCount, 255);
    expect(frame.nodeId, 42);
    expect(frame.crc, 0xb623);
  });

  test('Sentinelle distance, heartbeat et tous les enums', () {
    final frame = AlertFrameV2.decode(withChanges({1: 2, 8: 255, 9: 255}));
    expect(frame.distanceCm, isNull);
    expect(frame.type, AlertFrameType.heartbeat);
    for (var value = 0; value <= 4; value++) {
      expect(
        AlertFrameV2.decode(withChanges({12: value})).classification,
        AlertClass.values[value],
      );
    }
    for (var value = 0; value <= 2; value++) {
      expect(
        AlertFrameV2.decode(withChanges({13: value})).state,
        AlertState.values[value],
      );
    }
  });

  test('Flags indépendants : IMU, BLE, radar perdu, piézo', () {
    for (var flags = 0; flags <= 15; flags++) {
      final frame = AlertFrameV2.decode(withChanges({15: flags}));
      expect(frame.imuStable, (flags & 1) != 0);
      expect(frame.bleDevices, (flags & 2) != 0);
      expect(frame.radarLost, (flags & 4) != 0);
      expect(frame.piezoDetected, (flags & 8) != 0);
    }
  });

  test('Taille et chaque bit corrompu rejetés', () {
    for (final bytes in [
      <int>[],
      golden.sublist(1),
      [...golden, 0],
    ]) {
      expect(() => AlertFrameV2.decode(bytes), throwsFormatException);
    }
    for (var offset = 0; offset < 24; offset++) {
      for (var bit = 0; bit < 8; bit++) {
        final bytes = Uint8List.fromList(golden);
        bytes[offset] ^= 1 << bit;
        expect(() => AlertFrameV2.decode(bytes), throwsFormatException);
      }
    }
  });

  test('Champs invalides rejetés même avec CRC valide', () {
    for (final entry in {
      0: 3,
      1: 0,
      12: 5,
      13: 3,
      14: 101,
      15: 16,
      16: 4,
    }.entries) {
      expect(
        () => AlertFrameV2.decode(withChanges({entry.key: entry.value})),
        throwsFormatException,
      );
    }
    expect(
      () => AlertFrameV2.decode(withChanges({1: 3})),
      throwsFormatException,
    );
  });

  test('Réservés ignorés et couverts par CRC', () {
    for (var offset = 19; offset <= 21; offset++) {
      expect(AlertFrameV2.decode(withChanges({offset: 255})).seq, 0x1234);
    }
  });

  test(
    'Resynchronisation : bruit, faux en-tête, CRC, fragments, concaténation',
    () {
      final stream = AlertFrameStream();
      final damaged = Uint8List.fromList(golden)..[23] = 0;
      expect(stream.feed([0, 2, 240, ...damaged, ...golden.take(9)]), isEmpty);
      final frames = stream.feed([...golden.skip(9), ...golden, golden.first]);
      expect(frames.map((f) => f.seq), [0x1234, 0x1234]);
      expect(stream.feed(golden.sublist(1)).single.seq, 0x1234);
      expect(stream.invalidCandidates, greaterThan(0));
      expect(stream.validFrames, 3);
    },
  );

  test('Toute frontière de fragmentation USB et flux octet par octet', () {
    for (var split = 1; split < 24; split++) {
      final stream = AlertFrameStream();
      expect(stream.feed(golden.sublist(0, split)), isEmpty);
      expect(stream.feed(golden.sublist(split)).single.seq, 0x1234);
    }
    final stream = AlertFrameStream();
    final frames = [
      for (final byte in golden) ...stream.feed([byte]),
    ];
    expect(frames.single.seq, 0x1234);
  });

  test('Tampon borné et reprise après longue séquence de faux en-têtes', () {
    final stream = AlertFrameStream();
    expect(stream.feed(List.filled(10000, 2)), isEmpty);
    expect(stream.bufferedBytes, lessThan(24));
    expect(stream.feed(golden).single.seq, 0x1234);
    expect(stream.bufferedBytes, 0);
  });

  test(
    'Continuité : progression, débordements, redémarrage probable, autre Sonde',
    () {
      AlertFrameV2 frame(int seq, int uptime, {int node = 42}) =>
          AlertFrameV2.decode(sequence(seq, uptime, node: node));
      expect(
        hasFrameRegression(frame(100, 500000), frame(101, 502000)),
        isFalse,
      );
      expect(
        hasFrameRegression(frame(65535, 500000), frame(0, 502000)),
        isFalse,
      );
      expect(
        hasFrameRegression(frame(100, 0xfffffff0), frame(101, 2000)),
        isFalse,
      );
      expect(hasFrameRegression(frame(100, 500000), frame(0, 2000)), isTrue);
      expect(hasFrameRegression(frame(100, 500000), frame(99, 502000)), isTrue);
      expect(
        hasFrameRegression(frame(100, 500000), frame(0, 2000, node: 7)),
        isFalse,
      );
    },
  );

  test('Données Série identiques à station/main.py:serial_data(GOLDEN)', () {
    final frame = AlertFrameV2.decode(golden);
    expect(frame.toSerialData(), {
      'classification': 'structural_knock',
      'state': 'confirmed',
      'confidence_pct': 99,
      'dist_cm': 1127,
      'gates': null,
      'capture': null,
      'capture_ms': null,
      'window_ms': null,
      'frame_type': 'alert',
      'seq': 4660,
      'uptime_ms': 2309737967,
      'node_id': 42,
      'flags': 11,
      'radar_state': 3,
      'piezo_shock': 22136,
      'ble_count': 255,
    });
    final unknown = AlertFrameV2.decode(
      withChanges({1: 2, 8: 255, 9: 255, 12: 1, 13: 1}),
    ).toSerialData();
    expect(unknown['dist_cm'], isNull);
    expect(unknown['frame_type'], 'heartbeat');
    expect(unknown['classification'], 'dynamic');
    expect(unknown['state'], 'suspect');
    for (final (value, label) in [
      (0, 'absent'),
      (1, 'dynamic'),
      (2, 'static'),
      (3, 'structural_knock'),
      (4, 'unknown'),
    ]) {
      expect(
        AlertFrameV2.decode(
          withChanges({12: value}),
        ).toSerialData()['classification'],
        label,
      );
    }
    final reading = Reading.fromFrame(frame);
    expect(reading.label, 'Écoute structurelle · choc détecté');
    expect(reading.imuStable, isTrue);
    expect(reading.radarLost, isFalse);
    expect(reading.distance, 1127);
  });
}
