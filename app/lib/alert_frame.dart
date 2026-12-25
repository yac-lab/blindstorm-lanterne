import 'dart:typed_data';

/// Contrat AlertFrameV2 partagé avec src/core/alert_frame.h et la Station :
/// octets et champs de référence dans contract/protocol.json.
const alertFrameSize = 24;
const alertFrameVersion = 2;

/// Bits de `flags`.
const alertFlagImuStable = 0x01;
const alertFlagBleDevices = 0x02;
const alertFlagRadarLost = 0x04;
const alertFlagPiezoShock = 0x08;
const alertFlagMask = 0x0f;

enum AlertFrameType { alert, heartbeat }

enum AlertClass { none, presence, vitalSign, structuralKnock, unknown }

enum AlertState { idle, suspect, confirmed }

/// CRC-16/CCITT-FALSE : poly 0x1021, init 0xFFFF, sans réflexion ni xor final.
int crc16CcittFalse(Iterable<int> bytes) {
  var crc = 0xffff;
  for (final byte in bytes) {
    crc ^= byte << 8;
    for (var bit = 0; bit < 8; bit++) {
      crc = ((crc & 0x8000) != 0 ? (crc << 1) ^ 0x1021 : crc << 1) & 0xffff;
    }
  }
  return crc;
}

class AlertFrameV2 {
  const AlertFrameV2._({
    required this.type,
    required this.seq,
    required this.uptimeMs,
    required this.distanceCm,
    required this.piezoShock,
    required this.classification,
    required this.state,
    required this.confidencePct,
    required this.flags,
    required this.radarState,
    required this.bleCount,
    required this.nodeId,
    required this.crc,
  });

  final AlertFrameType type;
  final int seq;
  final int uptimeMs;
  final int? distanceCm;
  final int piezoShock;
  final AlertClass classification;
  final AlertState state;
  final int confidencePct;
  final int flags;
  final int radarState;
  final int bleCount;
  final int nodeId;
  final int crc;

  bool get imuStable => (flags & alertFlagImuStable) != 0;
  bool get bleDevices => (flags & alertFlagBleDevices) != 0;
  bool get radarLost => (flags & alertFlagRadarLost) != 0;
  bool get piezoDetected => (flags & alertFlagPiezoShock) != 0;

  /// Même contrat JSON que la Station en Série (`station/main.py`,
  /// `SERIAL_CLASS` et `serial_data`) : l’APK et la Station Web affichent ainsi
  /// une Trame d’alerte de façon identique. La sentinelle `0xFFFF` est déjà
  /// convertie en `null` au décodage.
  Map<String, dynamic> toSerialData() => {
    'classification': switch (classification) {
      AlertClass.none => 'absent',
      AlertClass.presence => 'dynamic',
      AlertClass.vitalSign => 'static',
      AlertClass.structuralKnock => 'structural_knock',
      AlertClass.unknown => 'unknown',
    },
    'state': state.name,
    'confidence_pct': confidencePct,
    'dist_cm': distanceCm,
    'gates': null,
    'capture': null,
    'capture_ms': null,
    'window_ms': null,
    'frame_type': type.name,
    'seq': seq,
    'uptime_ms': uptimeMs,
    'node_id': nodeId,
    'flags': flags,
    'radar_state': radarState,
    'piezo_shock': piezoShock,
    'ble_count': bleCount,
  };

  static AlertFrameV2 decode(List<int> bytes) {
    if (bytes.length != alertFrameSize || bytes.any((b) => b < 0 || b > 255)) {
      throw const FormatException("Une Trame d'alerte doit contenir 24 octets");
    }
    final data = ByteData.sublistView(Uint8List.fromList(bytes));
    final crc = data.getUint16(22, Endian.little);
    if (crc != crc16CcittFalse(bytes.take(22))) {
      throw const FormatException("CRC de Trame d'alerte invalide");
    }
    if (bytes[0] != alertFrameVersion || (bytes[1] != 1 && bytes[1] != 2)) {
      throw const FormatException("Version ou type de Trame d'alerte invalide");
    }
    if (bytes[12] > 4 ||
        bytes[13] > 2 ||
        bytes[14] > 100 ||
        (bytes[15] & ~alertFlagMask) != 0 ||
        bytes[16] > 3) {
      throw const FormatException("Champ de Trame d'alerte invalide");
    }
    final distance = data.getUint16(8, Endian.little);
    // Les octets réservés 19..21 sont ignorés, mais couverts par le CRC.
    return AlertFrameV2._(
      type: AlertFrameType.values[bytes[1] - 1],
      seq: data.getUint16(2, Endian.little),
      uptimeMs: data.getUint32(4, Endian.little),
      distanceCm: distance == 0xffff ? null : distance,
      piezoShock: data.getUint16(10, Endian.little),
      classification: AlertClass.values[bytes[12]],
      state: AlertState.values[bytes[13]],
      confidencePct: bytes[14],
      flags: bytes[15],
      radarState: bytes[16],
      bleCount: bytes[17],
      nodeId: bytes[18],
      crc: crc,
    );
  }
}

/// Flux binaire sans séparateur : récupère les trames après bruit ou corruption.
/// Le tampon reste borné à 24 octets, quelle que soit la taille du fragment.
class AlertFrameStream {
  final List<int> _buffer = [];
  int discardedBytes = 0;
  int invalidCandidates = 0;
  int validFrames = 0;
  int get bufferedBytes => _buffer.length;

  List<AlertFrameV2> feed(List<int> chunk) {
    final frames = <AlertFrameV2>[];
    for (final byte in chunk) {
      if (_buffer.isEmpty && byte != alertFrameVersion) {
        discardedBytes++;
        continue;
      }
      _buffer.add(byte);
      if (_buffer.length < alertFrameSize) continue;
      try {
        frames.add(AlertFrameV2.decode(_buffer));
        validFrames++;
        _buffer.clear();
      } on FormatException {
        invalidCandidates++;
        _buffer.removeAt(0);
        discardedBytes++;
        while (_buffer.isNotEmpty && _buffer.first != alertFrameVersion) {
          _buffer.removeAt(0);
          discardedBytes++;
        }
      }
    }
    return frames;
  }
}

/// Indice de recul uniquement : une première réception ne prouve pas l'absence
/// de redémarrage. Les débordements naturels uint16/uint32 sont acceptés.
bool hasFrameRegression(AlertFrameV2 previous, AlertFrameV2 current) {
  if (previous.nodeId != current.nodeId) return false;
  final uptimeDelta = (current.uptimeMs - previous.uptimeMs) & 0xffffffff;
  final seqDelta = (current.seq - previous.seq) & 0xffff;
  return uptimeDelta > 0x7fffffff || seqDelta > 0x7fff;
}
