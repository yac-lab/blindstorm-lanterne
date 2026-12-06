import 'dart:convert';
import 'dart:math' as math;

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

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

/// Message terrain relayé par LoRa (Station en Série, `type: "operator_message"`).
@immutable
class OperatorMessage {
  OperatorMessage(Map<String, dynamic> data)
    : nodeId = data['node_id'] as int,
      msgSeq = data['msg_seq'] as int,
      text = data['text'] as String,
      time = DateTime.fromMillisecondsSinceEpoch(data['timestamp_ms'] as int),
      rssi = data['rssi'] as int?,
      snr = (data['snr'] as num?)?.toDouble();

  final int nodeId;
  final int msgSeq;
  final String text;

  /// Réception par la Station.
  final DateTime time;

  /// Qualité du lien LoRa mesurée par la Passerelle (dBm, dB).
  final int? rssi;
  final double? snr;
}
