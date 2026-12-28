import 'dart:async';
import 'dart:convert';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

import 'feed/demo_source.dart';
import 'feed/feed_base.dart';
import 'feed/models.dart';
import 'feed/operator_channel.dart';
import 'feed/probe_source.dart';
import 'feed/rf_scan_session.dart';
import 'feed/sensor_muting.dart';
import 'feed/station_source.dart';
import 'feed/voice_queue.dart';
import 'platform/probe_link.dart';
import 'platform/voice_player.dart';

export 'feed/models.dart';
export 'feed/voice_queue.dart' show VoiceAlert;

/// Seule source d’état de la console : elle assemble les modules de `feed/`,
/// démarre l’application et tient le choix de la source.
///
/// - [StationSource], [ProbeSource], [DemoSource] : les trois sources ;
/// - [VoiceQueue] : son et annonces créoles ;
/// - [OperatorChannel] : messages tactiques LoRa ;
/// - [RfScanSession] : balayage RF à la demande ;
/// - [SensorMuting] : masquage des capteurs de la Sonde.
class BlindStormFeed extends FeedBase
    with
        VoiceQueue,
        RfScanSession,
        OperatorChannel,
        SensorMuting,
        StationSource,
        ProbeSource,
        DemoSource {
  BlindStormFeed({
    VoicePlayer? player,
    ProbeLink? probe,
    WebSocketChannel Function(Uri uri)? connector,
    DateTime Function()? clock,
    bool? stationSupported,
  }) : stationSupported = stationSupported ?? kIsWeb,
       super(
         voicePlayer: player ?? createVoicePlayer(),
         probeLink: probe ?? createProbeLink(),
         connector: connector ?? WebSocketChannel.connect,
         clock: clock ?? DateTime.now,
       ) {
    bindVoicePlayer();
    bindProbeLink();
  }

  // Constantes des modules lues par l’interface et les tests.
  static const defaultUrl = StationSource.defaultUrl;
  static const stationLostMessage = StationSource.stationLostMessage;
  static const gatewayLostMessage = StationSource.gatewayLostMessage;
  static const operatorCooldown = OperatorChannel.operatorCooldown;
  static const downlinkDedupWindow = OperatorChannel.downlinkDedupWindow;
  static const orderBannerDelay = OperatorChannel.orderBannerDelay;
  static const rfScanHistoryMax = RfScanSession.rfScanHistoryMax;
  static const rfScanCooldown = RfScanSession.rfScanCooldown;

  /// La Station WebSocket n’est proposée que dans le navigateur : l’APK
  /// Android n’a aucune permission Internet.
  final bool stationSupported;

  /// Source réelle en cours : Station connectée ou port USB ouvert.
  bool get liveSource => stationActive || probeOpen;

  /// Captures rejouées, ici ou par la Station : aucune mesure réelle.
  bool get replaying => demoActive || stationScenario != null;
  bool get canSelectScenario =>
      demoActive || (stationActive && stationScenario != null);
  Scenario? get scenario => demoActive ? demoScenario : stationScenario;

  /// Démonstration proposée tant qu’aucune source réelle n’a répondu : le
  /// geste ne peut pas effacer une vraie alerte.
  bool get demoOffered =>
      !demoActive && !probeSelected && !stationActive && !stationReached;

  SourceState get sourceState {
    if (probeSelected) {
      return probeOpen
          ? SourceState.ready
          : probeBusy
          ? SourceState.connecting
          : SourceState.probeClosed;
    }
    if (stationActive) {
      return serialMode && !stationSerialConnected && reading == null
          ? SourceState.gatewayLost
          : SourceState.ready;
    }
    if (stationSelected) {
      return stationFailed ? SourceState.stationLost : SourceState.connecting;
    }
    return demoActive ? SourceState.ready : SourceState.none;
  }

  Future<void> start() async {
    if (stationSupported &&
        (Uri.base.host == 'localhost' || Uri.base.host == '127.0.0.1')) {
      connect(defaultUrl);
    }
    if (probeSupported) unawaited(refreshProbes(connect: true));
    try {
      final manifest = await AssetManifest.loadFromAssetBundle(rootBundle);
      assets = manifest.listAssets().toSet();
    } on Object {
      // Nous conservons les annonces en texte si les assets audio sont indisponibles.
    }
    // Textes des annonces et captures de la démonstration : nous ne lançons
    // jamais celle-ci sans geste de l’opérateur.
    try {
      final asset = await rootBundle.loadString('assets/radar_replay.json');
      if (disposed) return;
      captures = jsonDecode(asset) as Map<String, dynamic>;
    } on Object {
      if (disposed) return;
      capturesMissing = true;
    }
    if (demoActive) {
      startReplay();
      notifyListeners();
    }
  }

  void selectScenario(Scenario scenario) {
    if (!canSelectScenario) return;
    if (stationActive) {
      stationSocket?.sink.add(
        jsonEncode({'type': 'set_scenario', 'scenario': scenario.name}),
      );
      return;
    }
    demoScenario = scenario;
    reading = null;
    notifyListeners();
    startReplay();
  }

  @override
  void dispose() {
    disposed = true;
    super.dispose();
  }
}
