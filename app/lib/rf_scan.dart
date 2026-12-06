import 'dart:convert';

import 'package:flutter/foundation.dart';

import 'alert_frame.dart';

// -----------------------------------------------------------------------------
// Balayage RF passif à la demande (BLE + Wi-Fi 2,4 GHz) : bilan `FE 4F`
// (16 octets, `src/core/rf_scan_frame.h`), commandes `SCAN_RF:FAST|FULL`.
// Contrats AlertFrameV2, `FE 4D` et `FE 4E` inchangés.
// -----------------------------------------------------------------------------

const rfScanMagic0 = 0xfe;
const rfScanResultMagic1 = 0x4f;
const rfScanFrameSize = 16;
const rfScanCrcOffset = 14;

/// Aucun appareil observé (`kRfRssiNone`).
const rfRssiNone = -127;

/// Seuil « très proche » (`kRfRssiCloseDbm`).
const rfRssiCloseDbm = -68;
const rfMaxWifiChannel = 14;

const rfFlagFull = 0x01;
const rfFlagBleOk = 0x02;
const rfFlagWifiOk = 0x04;
const rfFlagFromQg = 0x08;
const rfFlagPartial = 0x10;
const rfFlagMask = 0x1f;

/// Mode de balayage : rapide (canaux 1/6/11) ou complet (canaux 1 à 11).
enum RfScanMode {
  fast('Scan rapide (12 s)', 'ch 1/6/11', Duration(seconds: 12)),
  full('Scan complet (20 s)', '11 canaux', Duration(seconds: 20));

  const RfScanMode(this.label, this.channels, this.estimate);

  /// Libellé du bouton.
  final String label;

  /// Canaux Wi-Fi balayés.
  final String channels;

  /// Durée estimée côté Sonde (BLE + Wi-Fi + init du pilote).
  final Duration estimate;

  /// Valeur WebSocket (`trigger_rf_scan`).
  String get wire => name;

  /// Ligne USB lue par la Sonde : `SCAN_RF:FAST` ou `SCAN_RF:FULL` + LF.
  Uint8List get command =>
      Uint8List.fromList(ascii.encode('SCAN_RF:${name.toUpperCase()}\n'));

  static RfScanMode? fromWire(Object? value) {
    for (final mode in values) {
      if (mode.name == value) return mode;
    }
    return null;
  }
}

/// Origine d’un balayage : téléphone (USB-OTG) ou QG (trame `FE 50`).
enum RfScanOrigin {
  probe('Moto'),
  qg('QG');

  const RfScanOrigin(this.label);
  final String label;
}

/// État local du balayage vu par l’interface.
enum RfScanPhase { idle, scanning, cooldown, error }

/// Bilan `FE 4F` tel qu’émis par la Sonde (valeurs brutes du fil).
@immutable
class RfScanFrame {
  const RfScanFrame._(this.bytes);

  /// 16 octets validés (magic, CRC, champs).
  final List<int> bytes;

  int get nodeId => bytes[2];
  int get scanSeq => bytes[3];
  int get flags => bytes[4];
  int get durationS => bytes[5];
  int get bleCount => bytes[6];
  int get bleCloseCount => bytes[7];
  int get bleMaxRssi => _int8(bytes[8]);
  int get wifiClients => bytes[9];
  int get wifiCloseClients => bytes[10];
  int get wifiMaxRssi => _int8(bytes[11]);
  int get wifiAps => bytes[12];
  int get channelsScanned => bytes[13];

  static int _int8(int byte) => byte >= 0x80 ? byte - 0x100 : byte;

  /// Trame complète ou `null` : taille, magic, CRC-16/CCITT-FALSE puis champs
  /// (même ordre que `decodeRfScanFrame`).
  static RfScanFrame? decode(List<int> bytes) {
    if (bytes.length != rfScanFrameSize ||
        bytes[0] != rfScanMagic0 ||
        bytes[1] != rfScanResultMagic1) {
      return null;
    }
    final crc = bytes[rfScanCrcOffset] | (bytes[rfScanCrcOffset + 1] << 8);
    if (crc != crc16CcittFalse(bytes.take(rfScanCrcOffset))) return null;
    if (!plausiblePrefix(bytes)) return null;
    return RfScanFrame._(List.unmodifiable(bytes));
  }

  /// Contrôle des octets déjà reçus d’un candidat (flags réservés, proches ≤
  /// total, canaux ≤ 14) : un bruit `FE 4F` est rejeté sans attendre 16 octets.
  static bool plausiblePrefix(List<int> bytes) {
    final n = bytes.length;
    if (n > 4 && (bytes[4] & ~rfFlagMask) != 0) return false;
    if (n > 7 && bytes[7] > bytes[6]) return false;
    if (n > 10 && bytes[10] > bytes[9]) return false;
    if (n > 13 && bytes[13] > rfMaxWifiChannel) return false;
    return true;
  }
}

/// Bilan d’un balayage RF passif : appareils BLE, clients Wi-Fi et points
/// d’accès au-dessus de −85 dBm. Indicateur probabiliste, jamais une preuve de
/// présence : un téléphone peut changer d’adresse ou rester muet.
@immutable
class RfScanResult {
  const RfScanResult({
    required this.nodeId,
    required this.scanSeq,
    required this.mode,
    required this.origin,
    required this.bleOk,
    required this.wifiOk,
    required this.partial,
    required this.durationS,
    required this.channelsScanned,
    required this.bleCount,
    required this.bleCloseCount,
    required this.bleMaxRssi,
    required this.wifiClients,
    required this.wifiCloseClients,
    required this.wifiMaxRssi,
    required this.wifiAps,
    required this.time,
    this.rssi,
    this.snr,
  });

  /// Bilan lu sur l’USB-OTG, horodaté à sa lecture.
  factory RfScanResult.fromFrame(RfScanFrame frame, DateTime time) =>
      RfScanResult(
        nodeId: frame.nodeId,
        scanSeq: frame.scanSeq,
        mode: (frame.flags & rfFlagFull) != 0
            ? RfScanMode.full
            : RfScanMode.fast,
        origin: (frame.flags & rfFlagFromQg) != 0
            ? RfScanOrigin.qg
            : RfScanOrigin.probe,
        bleOk: (frame.flags & rfFlagBleOk) != 0,
        wifiOk: (frame.flags & rfFlagWifiOk) != 0,
        partial: (frame.flags & rfFlagPartial) != 0,
        durationS: frame.durationS,
        channelsScanned: frame.channelsScanned,
        bleCount: frame.bleCount,
        bleCloseCount: frame.bleCloseCount,
        bleMaxRssi: frame.bleMaxRssi == rfRssiNone ? null : frame.bleMaxRssi,
        wifiClients: frame.wifiClients,
        wifiCloseClients: frame.wifiCloseClients,
        wifiMaxRssi: frame.wifiMaxRssi == rfRssiNone ? null : frame.wifiMaxRssi,
        wifiAps: frame.wifiAps,
        time: time,
      );

  /// Bilan diffusé par la Station (`type: "rf_scan_result"`).
  factory RfScanResult.fromStation(Map<String, dynamic> data) => RfScanResult(
    nodeId: data['node_id'] as int,
    scanSeq: data['scan_seq'] as int,
    mode: RfScanMode.fromWire(data['mode']) ?? RfScanMode.fast,
    origin: data['triggered_by'] == 'qg' ? RfScanOrigin.qg : RfScanOrigin.probe,
    bleOk: data['ble_ok'] as bool,
    wifiOk: data['wifi_ok'] as bool,
    partial: data['partial'] as bool,
    durationS: data['duration_s'] as int,
    channelsScanned: data['channels_scanned'] as int,
    bleCount: data['ble_count'] as int,
    bleCloseCount: data['ble_close_count'] as int,
    bleMaxRssi: data['ble_max_rssi'] as int?,
    wifiClients: data['wifi_clients'] as int,
    wifiCloseClients: data['wifi_close_clients'] as int,
    wifiMaxRssi: data['wifi_max_rssi'] as int?,
    wifiAps: data['wifi_aps'] as int,
    time: DateTime.fromMillisecondsSinceEpoch(data['timestamp_ms'] as int),
    rssi: data['rssi'] as int?,
    snr: (data['snr'] as num?)?.toDouble(),
  );

  final int nodeId;
  final int scanSeq;
  final RfScanMode mode;
  final RfScanOrigin origin;
  final bool bleOk;
  final bool wifiOk;
  final bool partial;
  final int durationS;
  final int channelsScanned;
  final int bleCount;
  final int bleCloseCount;

  /// RSSI max en dBm, `null` si aucun appareil.
  final int? bleMaxRssi;
  final int wifiClients;
  final int wifiCloseClients;
  final int? wifiMaxRssi;
  final int wifiAps;

  /// Réception (Station) ou lecture USB (Sonde).
  final DateTime time;

  /// Qualité du lien LoRa mesurée par la Passerelle (QG uniquement).
  final int? rssi;
  final double? snr;

  /// Appareils susceptibles d’être des téléphones (BLE + clients Wi-Fi).
  int get devices => bleCount + wifiClients;
  int get closeDevices => bleCloseCount + wifiCloseClients;

  /// Bilan à lire avec prudence : Wi-Fi ou BLE indisponible, balayage partiel.
  bool get degraded => !wifiOk || !bleOk || partial;

  /// Canaux effectivement balayés, en clair.
  String get channelsLabel => !wifiOk
      ? 'Wi-Fi indisponible'
      : partial
      ? '$channelsScanned canal${channelsScanned > 1 ? 'aux' : ''} sur ${mode == RfScanMode.full ? 11 : 3}'
      : mode.channels;
}

/// Puissance en dBm avec signe moins typographique (`−58 dBm`).
String formatDbm(int? dbm) =>
    dbm == null ? '—' : '${dbm.toString().replaceFirst('-', '−')} dBm';
