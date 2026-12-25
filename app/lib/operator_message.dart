import 'dart:collection';
import 'dart:convert';
import 'dart:math' as math;

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'alert_frame.dart';
import 'rf_scan.dart';

/// Texte maximal d’un message tactique, en octets UTF-8 : même borne que
/// `kTacticalTextMax` (`src/core/tactical_msg.h`).
const operatorTextMaxBytes = 48;

/// Messages tactiques envoyés en un geste depuis la Vue Sonde.
const quickOperatorMessages = [
  'Victime localisée',
  'Besoin médical',
  'Accès bloqué',
  'Zone sécurisée',
];

/// Consignes envoyées en un geste depuis le QG vers la Sonde.
const quickStationMessages = [
  'Reçu, renforts en route',
  'Restez en position',
  'Évacuez la zone',
  'Confirmez la position',
];

int utf8Length(String text) => utf8.encode(text).length;

/// Garde au plus [maxBytes] octets UTF-8 sans jamais couper un caractère.
String truncateUtf8(String text, int maxBytes) {
  final buffer = StringBuffer();
  var bytes = 0;
  for (final rune in text.runes) {
    final size = utf8Length(String.fromCharCode(rune));
    if (bytes + size > maxBytes) break;
    buffer.writeCharCode(rune);
    bytes += size;
  }
  return buffer.toString();
}

final _controls = RegExp(r'[\x00-\x1F\x7F]');

/// Texte réellement transmis : caractères de contrôle remplacés par une
/// espace (une fin de ligne terminerait la commande), espaces de bord
/// retirés, 48 octets UTF-8 au plus. Même nettoyage que la Sonde.
String sanitizeOperatorText(String text) => truncateUtf8(
  text.replaceAll(_controls, ' ').trim(),
  operatorTextMaxBytes,
).trimRight();

/// Commande USB lue par la Sonde : `MSG:<texte>` terminée par LF.
Uint8List operatorCommand(String text) =>
    Uint8List.fromList(utf8.encode('MSG:${sanitizeOperatorText(text)}\n'));

/// Borne la saisie en octets UTF-8 (et non en caractères) : ce que voit le
/// secouriste est exactement ce que la Sonde émettra.
class Utf8LengthLimitingFormatter extends TextInputFormatter {
  const Utf8LengthLimitingFormatter(this.maxBytes);
  final int maxBytes;

  @override
  TextEditingValue formatEditUpdate(
    TextEditingValue oldValue,
    TextEditingValue newValue,
  ) {
    if (utf8Length(newValue.text) <= maxBytes) return newValue;
    final text = truncateUtf8(newValue.text, maxBytes);
    return TextEditingValue(
      text: text,
      selection: TextSelection.collapsed(
        offset: math.min(newValue.selection.end, text.length),
      ),
    );
  }
}

/// Sens d’un message tactique LoRa.
enum OperatorDirection { probeToQg, qgToProbe }

/// Message tactique LoRa : reçu de la Station (`type: "operator_message"`,
/// deux sens) ou, côté Sonde, recopié de l’USB-OTG (trame `FE 4E` du QG).
@immutable
class OperatorMessage {
  OperatorMessage(Map<String, dynamic> data)
    : direction = data['direction'] == 'qg_to_probe'
          ? OperatorDirection.qgToProbe
          : OperatorDirection.probeToQg,
      nodeId = data['node_id'] as int,
      msgSeq = data['msg_seq'] as int?,
      text = data['text'] as String,
      time = DateTime.fromMillisecondsSinceEpoch(data['timestamp_ms'] as int),
      rssi = data['rssi'] as int?,
      snr = (data['snr'] as num?)?.toDouble();

  /// Message du QG reçu par la Sonde, horodaté à sa lecture USB.
  OperatorMessage.fromDownlink(DownlinkFrame frame, this.time)
    : direction = OperatorDirection.qgToProbe,
      nodeId = frame.nodeId,
      msgSeq = frame.msgSeq,
      text = frame.text,
      rssi = null,
      snr = null;

  final OperatorDirection direction;

  /// Sonde → QG : Sonde émettrice ; QG → Sonde : Sonde cible (0 = toutes).
  final int nodeId;

  /// Absent pour un envoi du QG vu par la Station (la Passerelle l’attribue).
  final int? msgSeq;
  final String text;

  /// Réception par la Station (ou lecture USB côté Sonde).
  final DateTime time;

  /// Qualité du lien LoRa mesurée par la Passerelle (dBm, dB).
  final int? rssi;
  final double? snr;

  bool get fromQg => direction == OperatorDirection.qgToProbe;

  /// Même message, rejoué par la Station à la reconnexion (horodatage
  /// d’origine conservé).
  bool sameAs(OperatorMessage other) =>
      time == other.time &&
      direction == other.direction &&
      nodeId == other.nodeId &&
      msgSeq == other.msgSeq &&
      text == other.text;
}

// -----------------------------------------------------------------------------
// Sens QG → Sonde : trame `FE 4E` recopiée par la Sonde sur son USB-OTG
// (même structure que `TacticalMsgFrame`, `src/core/tactical_msg.h`).
// -----------------------------------------------------------------------------

const tacticalMagic0 = 0xfe;
const downlinkMagic1 = 0x4e;
const _downlinkHeader = 5; // magic (2), node_id, msg_seq, text_len
const _downlinkCrc = 2;

/// Message du QG décodé depuis une trame `FE 4E` valide.
@immutable
class DownlinkFrame {
  const DownlinkFrame({
    required this.nodeId,
    required this.msgSeq,
    required this.text,
  });

  /// Sonde cible (0 = toutes).
  final int nodeId;
  final int msgSeq;
  final String text;

  /// Trame complète ou `null` : magic, longueur, CRC-16/CCITT-FALSE, UTF-8
  /// strict sans caractère de contrôle.
  static DownlinkFrame? decode(List<int> bytes) {
    if (bytes.length < _downlinkHeader + 1 + _downlinkCrc ||
        bytes[0] != tacticalMagic0 ||
        bytes[1] != downlinkMagic1) {
      return null;
    }
    final textLen = bytes[4];
    final crcOffset = _downlinkHeader + textLen;
    if (textLen < 1 ||
        textLen > operatorTextMaxBytes ||
        bytes.length != crcOffset + _downlinkCrc) {
      return null;
    }
    final crc = bytes[crcOffset] | (bytes[crcOffset + 1] << 8);
    if (crc != crc16CcittFalse(bytes.take(crcOffset))) return null;
    final String text;
    try {
      text = utf8.decode(bytes.sublist(_downlinkHeader, crcOffset));
    } on FormatException {
      return null;
    }
    if (_controls.hasMatch(text)) return null;
    return DownlinkFrame(nodeId: bytes[2], msgSeq: bytes[3], text: text);
  }
}

/// Flux USB-OTG de la Sonde : extrait les messages du QG (`FE 4E`) et les
/// bilans de balayage RF (`FE 4F`, 16 octets), et transmet tout le reste, dans
/// l’ordre, au décodeur de Trames d’alerte inchangé ([AlertFrameStream],
/// 24 octets, même resynchronisation).
///
/// Priorité aux Trames d’alerte : un candidat `FE 4E`/`FE 4F` ne s’ouvre qu’entre deux
/// trames (la Sonde écrit chacune d’un seul bloc), si bien qu’un octet `FE`
/// interne à une alerte ne la retarde jamais. Un candidat invalide ne retient
/// qu’un octet ; la suite est réexaminée.
class ProbeUsbStream {
  final AlertFrameStream alerts = AlertFrameStream();
  final List<int> _hold = [];
  int downlinkFrames = 0;
  int rfScanFrames = 0;

  /// Trames d’alerte ([AlertFrameV2]), messages du QG ([DownlinkFrame]) et
  /// bilans de balayage RF ([RfScanFrame]), dans l’ordre du flux.
  List<Object> feed(List<int> chunk) {
    final events = <Object>[];
    final work = ListQueue<int>.of(chunk);
    while (work.isNotEmpty) {
      final byte = work.removeFirst();
      if (_hold.isEmpty) {
        if (byte == tacticalMagic0 && alerts.bufferedBytes == 0) {
          _hold.add(byte);
        } else {
          events.addAll(alerts.feed([byte]));
        }
        continue;
      }
      _hold.add(byte);
      final verdict = _candidate();
      if (verdict == null) continue; // attendons la suite
      if (verdict is DownlinkFrame || verdict is RfScanFrame) {
        events.add(verdict);
        if (verdict is DownlinkFrame) {
          downlinkFrames++;
        } else {
          rfScanFrames++;
        }
        _hold.clear();
        continue;
      }
      // Rejet : le premier octet rejoint le flux des alertes, la suite est
      // réexaminée (elle peut contenir le vrai début d’une trame).
      events.addAll(alerts.feed([_hold.first]));
      final rest = _hold.sublist(1);
      _hold.clear();
      for (final held in rest.reversed) {
        work.addFirst(held);
      }
    }
    return events;
  }

  /// `null` : incomplet ; [DownlinkFrame] ou [RfScanFrame] : trame valide ;
  /// `false` : rejet. Chaque octet est contrôlé dès son arrivée : un bruit
  /// commençant par `FE` n’est retenu que quelques octets.
  Object? _candidate() {
    final n = _hold.length;
    if (n == 2 &&
        _hold[1] != downlinkMagic1 &&
        _hold[1] != rfScanResultMagic1) {
      return false;
    }
    if (_hold[1] == rfScanResultMagic1) {
      if (!RfScanFrame.plausiblePrefix(_hold)) return false;
      if (n < rfScanFrameSize) return null;
      return RfScanFrame.decode(_hold) ?? false;
    }
    if (n == 5 && (_hold[4] < 1 || _hold[4] > operatorTextMaxBytes)) {
      return false;
    }
    if (n < 5) return null;
    final end = _downlinkHeader + _hold[4];
    if (n > _downlinkHeader && n <= end) {
      final byte = _hold[n - 1];
      if (byte < 0x20 || byte == 0x7f || byte >= 0xf8) return false;
      return null;
    }
    if (n < end + _downlinkCrc) return null;
    return DownlinkFrame.decode(_hold) ?? false;
  }
}
