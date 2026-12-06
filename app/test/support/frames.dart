import 'dart:convert';

import 'package:blindstorm/alert_frame.dart';
import 'package:flutter/foundation.dart';

/// Sens QG → Sonde, copie exacte de `DOWN_GOLDEN` (`station/test_station.py`)
/// et de `test/native/test_tactical_msg.cpp` : « Évacuez la zone », toutes les
/// Sondes (0x00), msg_seq 42, CRC 0x6D4D.
final downlinkGolden = Uint8List.fromList(const [
  0xfe, 0x4e, 0x00, 0x2a, 0x10, 0xc3, 0x89, 0x76, 0x61, 0x63, 0x75, 0x65, //
  0x7a, 0x20, 0x6c, 0x61, 0x20, 0x7a, 0x6f, 0x6e, 0x65, 0x4d, 0x6d, //
]);

/// Trame `FE 4E` telle qu’émise par la Passerelle (CRC recalculé) ; `magic1`
/// 0x4D simule une trame Sonde → QG.
Uint8List downlinkBytes(
  String text, {
  int node = 0,
  int seq = 42,
  int magic1 = 0x4e,
}) {
  final textBytes = utf8.encode(text);
  final body = [0xfe, magic1, node, seq, textBytes.length, ...textBytes];
  final crc = crc16CcittFalse(body);
  return Uint8List.fromList([...body, crc & 0xff, crc >> 8]);
}

/// Copie exacte de `station/test_alert_frame.py` : GOLDEN (CRC 0xB623).
final golden = Uint8List.fromList(const [
  0x02, 0x01, 0x34, 0x12, 0xef, 0xcd, 0xab, 0x89, //
  0x67, 0x04, 0x78, 0x56, 0x03, 0x02, 0x63, 0x0b, //
  0x03, 0xff, 0x2a, 0x00, 0x00, 0x00, 0x23, 0xb6, //
]);

/// GOLDEN modifiée octet par octet, CRC recalculé.
Uint8List withChanges(Map<int, int> changes) {
  final bytes = Uint8List.fromList(golden);
  changes.forEach((offset, value) => bytes[offset] = value);
  return _sealed(bytes);
}

/// Trame d’alerte construite champ par champ (little-endian), CRC recalculé.
/// Classe : 0 none, 1 presence, 2 vitalSign, 3 structuralKnock, 4 unknown.
/// État : 0 idle, 1 suspect, 2 confirmed.
Uint8List frameBytes({
  int seq = 0x1234,
  int uptime = 0x89abcdef,
  int? dist = 0x0467,
  int cls = 3,
  int state = 2,
  int confidence = 99,
  int flags = 0x0b,
  int node = 42,
}) {
  final bytes = Uint8List.fromList(golden);
  ByteData.sublistView(bytes)
    ..setUint16(2, seq, Endian.little)
    ..setUint32(4, uptime, Endian.little)
    ..setUint16(8, dist ?? 0xffff, Endian.little)
    ..setUint8(12, cls)
    ..setUint8(13, state)
    ..setUint8(14, confidence)
    ..setUint8(15, flags)
    ..setUint8(18, node);
  return _sealed(bytes);
}

Uint8List _sealed(Uint8List bytes) {
  ByteData.sublistView(
    bytes,
  ).setUint16(22, crc16CcittFalse(bytes.take(22)), Endian.little);
  return bytes;
}
