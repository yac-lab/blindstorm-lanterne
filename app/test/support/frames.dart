import 'dart:convert';

import 'package:blindstorm/alert_frame.dart';
import 'package:flutter/foundation.dart';

import 'contract.dart';

/// Sens QG → Sonde : « Évacuez la zone », toutes les Sondes (0x00),
/// msg_seq 42, CRC 0x6D4D.
final downlinkGolden = hexBytes(
  protocol['app_commands']['operator_message']['lora'] as String,
);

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

/// Trame d’alerte de référence : frappe confirmée, Sonde 42, CRC 0xB623.
final golden = hexBytes(protocol['alert_frames']['knock']['hex'] as String);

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

/// Bilan de balayage RF `FE 4F` : Sonde 1, scan_seq 42, complet, BLE OK,
/// Wi-Fi OK, déclenché par le QG, 20 s, BLE 7 (2 proches, −58 dBm), Wi-Fi
/// 5 clients (1 proche, −62 dBm), 3 AP, 11 canaux, CRC 0xAAE9.
final rfScanGolden = hexBytes(
  protocol['uplink']['rf_scan_full']['lora'] as String,
);

/// Bilan `FE 4F` construit champ par champ, CRC recalculé.
Uint8List rfScanBytes({
  int node = 1,
  int seq = 42,
  int flags = 0x06,
  int duration = 12,
  int ble = 3,
  int bleClose = 1,
  int bleRssi = -60,
  int wifi = 2,
  int wifiClose = 0,
  int wifiRssi = -75,
  int aps = 4,
  int channels = 3,
}) {
  final body = [
    0xfe, 0x4f, node, seq, flags, duration, ble, bleClose, bleRssi & 0xff, //
    wifi, wifiClose, wifiRssi & 0xff, aps, channels,
  ];
  final crc = crc16CcittFalse(body);
  return Uint8List.fromList([...body, crc & 0xff, crc >> 8]);
}

/// Données `rf_scan_result` telles que `station/rf_scan.py:RfScanResult.to_data`.
Map<String, dynamic> rfScanData({
  int seq = 42,
  int node = 1,
  String mode = 'full',
  String origin = 'qg',
  bool wifiOk = true,
  bool partial = false,
  int ble = 7,
  int bleClose = 2,
  int wifi = 5,
  int wifiClose = 1,
  int aps = 3,
  int timestampMs = 1765030000000,
}) => {
  'node_id': node,
  'scan_seq': seq,
  'mode': mode,
  'triggered_by': origin,
  'ble_ok': true,
  'wifi_ok': wifiOk,
  'partial': partial,
  'duration_s': 20,
  'channels_scanned': wifiOk ? 11 : 0,
  'ble_count': ble,
  'ble_close_count': bleClose,
  'ble_max_rssi': -58,
  'wifi_clients': wifiOk ? wifi : 0,
  'wifi_close_clients': wifiOk ? wifiClose : 0,
  'wifi_max_rssi': wifiOk ? -62 : null,
  'wifi_aps': wifiOk ? aps : 0,
  'timestamp_ms': timestampMs,
  'rssi': -97,
  'snr': -7.5,
};
