import 'dart:async';
import 'dart:convert';

import 'package:blindstorm/platform/probe_link.dart';
import 'package:blindstorm/platform/voice_player.dart';
import 'package:flutter/foundation.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

/// Lecteur audio simulé : enregistre lectures, arrêts et déverrouillages.
class FakeVoicePlayer extends VoicePlayer {
  final played = <String>[];
  int stops = 0;
  int unlocks = 0;
  bool disposed = false;

  /// Déverrouillage refusé (navigateur sans geste utilisateur).
  Object? unlockError;

  /// Déverrouillage suspendu jusqu’à complétion (course avec « Couper »).
  Completer<void>? unlockGate;

  /// Lecture suspendue jusqu’à complétion, éventuellement en erreur.
  Completer<void>? playGate;

  bool _speaking = false;

  @override
  Future<void> unlock() async {
    unlocks++;
    await unlockGate?.future;
    if (unlockError case final error?) throw error;
  }

  @override
  Future<void> play({String? asset, String? dataUrl}) async {
    played.add(asset ?? dataUrl ?? '?');
    _speaking = true;
    await playGate?.future;
  }

  @override
  void stop() {
    stops++;
    _speaking = false;
  }

  @override
  bool get speaking => _speaking;

  /// Fin naturelle de l’annonce en cours.
  void finish() {
    _speaking = false;
    onEnded?.call();
  }

  @override
  void dispose() => disposed = true;
}

const espressifProbe = ProbeDevice(
  id: 7,
  name: 'Sonde',
  vid: 0x303a,
  pid: 0x1001,
);

/// Liaison USB-OTG simulée, pilotée par le test.
class FakeProbeLink extends ProbeLink {
  FakeProbeLink({this.supported = true, List<ProbeDevice>? attached})
    : attached = attached ?? [];

  @override
  final bool supported;

  List<ProbeDevice> attached;
  final opened = <ProbeDevice>[];
  int closes = 0;
  bool isOpen = false;
  bool disposed = false;

  /// Erreur levée à l’ouverture (autorisation Android refusée…).
  Object? openError;

  /// Ouverture suspendue (fenêtre d’autorisation Android).
  Completer<void>? openGate;

  @override
  Future<List<ProbeDevice>> devices() async => List.of(attached);

  @override
  Future<void> open(ProbeDevice device) async {
    await openGate?.future;
    if (openError case final error?) throw error;
    opened.add(device);
    isOpen = true;
  }

  @override
  Future<void> close() async {
    closes++;
    isOpen = false;
  }

  /// Octets écrits vers la Sonde (commandes `MSG:`), un élément par écriture.
  final written = <Uint8List>[];

  /// Erreur levée à l’écriture (câble arraché pendant l’envoi…).
  Object? writeError;

  @override
  Future<void> write(Uint8List bytes) async {
    if (!isOpen) throw StateError('Port USB fermé');
    if (writeError case final error?) throw error;
    written.add(bytes);
  }

  void deliver(List<int> bytes) => onBytes?.call(Uint8List.fromList(bytes));

  /// Débranchement : fermeture subie puis événement Android.
  void unplug([ProbeDevice device = espressifProbe]) {
    isOpen = false;
    attached = [];
    onClosed?.call('Sonde débranchée.');
    onDeviceEvent?.call(device, attached: false);
  }

  void plug([ProbeDevice device = espressifProbe]) {
    attached = [device];
    onDeviceEvent?.call(device, attached: true);
  }

  @override
  void dispose() => disposed = true;
}

/// WebSocket simulée de la Station.
class FakeSocket implements WebSocketChannel {
  final incoming = StreamController<dynamic>();
  final sent = <dynamic>[];
  late final FakeSink _sink = FakeSink(this);

  bool get closed => _sink.closed;

  /// Message de la Station, enveloppe `version: 1`.
  void emit(
    String type,
    Map<String, dynamic> data, {
    String mode = 'serial',
    int timestampMs = 1764950000000,
  }) => incoming.add(
    jsonEncode({
      'version': 1,
      'type': type,
      'mode': mode,
      'timestamp_ms': timestampMs,
      'data': data,
    }),
  );

  @override
  Stream<dynamic> get stream => incoming.stream;

  @override
  WebSocketSink get sink => _sink;

  @override
  Future<void> get ready => Future.value();

  @override
  String? get protocol => null;

  @override
  int? get closeCode => null;

  @override
  String? get closeReason => null;

  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

class FakeSink implements WebSocketSink {
  FakeSink(this.socket);
  final FakeSocket socket;
  bool closed = false;

  @override
  void add(dynamic data) => socket.sent.add(data);

  @override
  Future<void> close([int? closeCode, String? closeReason]) {
    if (!closed) {
      closed = true;
      unawaited(socket.incoming.close());
    }
    return Future.value();
  }

  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

/// Données Série telles que `station/main.py:serial_data`.
Map<String, dynamic> serialData({
  String classification = 'absent',
  String state = 'idle',
  int confidence = 90,
  int? dist = 240,
  int flags = 0x01,
  int seq = 1,
  int node = 42,
  int piezo = 0,
}) => {
  'classification': classification,
  'state': state,
  'confidence_pct': confidence,
  'dist_cm': dist,
  'gates': null,
  'capture': null,
  'capture_ms': null,
  'window_ms': null,
  'frame_type': 'alert',
  'seq': seq,
  'uptime_ms': 1000 * seq,
  'node_id': node,
  'flags': flags,
  'radar_state': 3,
  'piezo_shock': piezo,
  'ble_count': 0,
};

/// Message terrain Sonde → QG diffusé par la Station.
Map<String, dynamic> operatorData(
  String text, {
  int seq = 42,
  int node = 7,
  int timestampMs = 1765030000000,
  int? rssi = -97,
  double? snr = -5.5,
}) => {
  'direction': 'probe_to_qg',
  'node_id': node,
  'msg_seq': seq,
  'text': text,
  'timestamp_ms': timestampMs,
  'rssi': rssi,
  'snr': snr,
};

/// Évaluation telle que `station/analysis.py:SessionAnalyzer.snapshot`.
Map<String, dynamic> assessmentData({
  int node = 42,
  bool regular = true,
  int episodes = 9,
  double? period = 3.0,
  String trend = 'rapprochement',
  double? slope = -12.0,
  int confirmed = 64,
}) => {
  'node_id': node,
  'frames': 120,
  'missing': 2,
  'loss_pct': 1.6,
  'duplicates': 0,
  'reboots': 0,
  'last_age_s': 0.4,
  'window_s': 30,
  'ble_count': 2,
  'ble_peak': 4,
  'confirmed_pct': confirmed,
  'imu_moving_pct': 3,
  'dist_trend': trend,
  'dist_slope_cm_s': slope,
  'knock_episodes': episodes,
  'knock_regular': regular,
  'knock_period_s': period,
};
