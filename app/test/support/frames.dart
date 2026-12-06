import 'package:blindstorm/alert_frame.dart';
import 'package:flutter/foundation.dart';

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
