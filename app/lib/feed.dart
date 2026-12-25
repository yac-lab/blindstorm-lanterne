import 'dart:async';
import 'dart:convert';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

import 'alert_frame.dart';
import 'operator_message.dart';
import 'platform/probe_link.dart';
import 'platform/voice_player.dart';
import 'rf_scan.dart';
import 'sensor_mute.dart';

enum Scenario {
  absent('Absence'),
  static('Présence immobile'),
  dynamic('Présence en mouvement'),
  auto('Cycle automatique');

  const Scenario(this.label);
  final String label;

  static Scenario? fromWire(Object? value) {
    for (final scenario in values) {
      if (scenario.name == value) return scenario;
    }
    return null;
  }
}

/// État de la source choisie par l’opérateur, avant toute mesure.
enum SourceState {
  /// Aucune source : rien n’est mesuré.
  none,

  /// Première connexion à la Station, ou ouverture du port de la Sonde.
  connecting,

  /// Station injoignable : reconnexion automatique.
  stationLost,

  /// Station connectée, mais sans sa Passerelle.
  gatewayLost,

  /// Sonde USB-OTG débranchée ou port fermé.
  probeClosed,

  /// Liaison ouverte (ou démonstration en cours).
  ready,
}

class Reading {
  Reading(Map<String, dynamic> data)
    : classification = data['classification'] as String,
      state = data['state'] as String,
      confidence = data['confidence_pct'] as int,
      distance = data['dist_cm'] as int?,
      gates = data['gates'] == null
          ? null
          : List<int>.from(data['gates'] as List),
      capture = Scenario.fromWire(data['capture']),
      captureMs = data['capture_ms'] as int?,
      piezoShock = data['piezo_shock'] as int?,
      bleCount = data['ble_count'] as int?,
      flags = data['flags'] as int?,
      nodeId = data['node_id'] as int?,
      seq = data['seq'] as int?;

  /// Trame d’alerte lue en USB-OTG, au même contrat que la Station en Série.
  Reading.fromFrame(AlertFrameV2 frame) : this(frame.toSerialData());

  final String classification;
  final String state;
  final int confidence;
  final int? distance;
  final List<int>? gates;
  final Scenario? capture;
  final int? captureMs;
  final int? piezoShock;
  final int? bleCount;
  final int? flags;
  final int? nodeId;
  final int? seq;

  bool get radarLost => ((flags ?? 0) & 0x04) != 0;
  bool? get imuStable => flags == null ? null : (flags! & 0x01) != 0;

  String get label => classificationLabel(classification);
}

String classificationLabel(String? classification) => switch (classification) {
  'absent' => 'Aucune présence détectée',
  'static' => 'Présence immobile',
  'dynamic' => 'Présence en mouvement',
  'structural_knock' => 'Écoute structurelle · choc détecté',
  _ => 'Classe inconnue',
};

class AlertEntry {
  AlertEntry(this.id, this.reading, this.time);

  final int id;
  final Reading reading;
  final DateTime time;
  String? voiceText;
}

typedef _StationVoiceSignature = ({
  Uri station,
  int timestampMs,
  int alertId,
  String text,
  String? audio,
});

class VoiceAlert {
  VoiceAlert(Map<String, dynamic> data, {this.asset, int? stationTimestampMs})
    : _stationTimestampMs = stationTimestampMs,
      id = data['alert_id'] as int,
      text = data['text'] as String,
      embedded = _embeddedAudio(data);

  final int id;
  final String text;

  /// MP3 créole embarqué (clé d’asset, ex. `assets/audio/static.mp3`).
  final String? asset;

  /// Audio fourni par la Station (`data:audio/mpeg;base64,…`).
  final String? embedded;
  final int? _stationTimestampMs;

  _StationVoiceSignature? _stationSignature(Uri? station) {
    final timestampMs = _stationTimestampMs;
    if (station == null || timestampMs == null) return null;
    return (
      station: station,
      timestampMs: timestampMs,
      alertId: id,
      text: text,
      audio: embedded,
    );
  }

  bool get hasAudio => asset != null || embedded != null;

  static String? _embeddedAudio(Map<String, dynamic> data) {
    final audio = data['audio_base64'];
    if (data['mime'] != 'audio/mpeg' || audio is! String || audio.isEmpty) {
      return null;
    }
    return 'data:audio/mpeg;base64,$audio';
  }
}

/// Évaluation temporelle publiée par la Station en Série (`type: "assessment"`),
/// calculée sur une fenêtre glissante des Trames d’alerte d’une Sonde
/// (`station/analysis.py`). Ce sont des indicateurs, jamais une certitude.
class Assessment {
  Assessment(Map<String, dynamic> data, this.receivedAt)
    : nodeId = data['node_id'] as int,
      frames = data['frames'] as int,
      lossPct = (data['loss_pct'] as num).toDouble(),
      lastAgeS = (data['last_age_s'] as num).toDouble(),
      windowS = data['window_s'] as int,
      confirmedPct = data['confirmed_pct'] as int,
      imuMovingPct = data['imu_moving_pct'] as int,
      bleCount = data['ble_count'] as int?,
      blePeak = data['ble_peak'] as int?,
      distTrend = data['dist_trend'] as String,
      distSlope = (data['dist_slope_cm_s'] as num?)?.toDouble(),
      knockEpisodes = data['knock_episodes'] as int,
      knockRegular = data['knock_regular'] as bool,
      knockPeriodS = (data['knock_period_s'] as num?)?.toDouble();

  final int nodeId;
  final int frames;
  final double lossPct;
  final double lastAgeS;
  final int windowS;
  final int confirmedPct;
  final int imuMovingPct;
  final int? bleCount;
  final int? blePeak;

  /// `stable`, `rapprochement`, `éloignement` ou `inconnue`.
  final String distTrend;
  final double? distSlope;
  final int knockEpisodes;
  final bool knockRegular;
  final double? knockPeriodS;
  final DateTime receivedAt;
}

class BlindStormFeed extends ChangeNotifier {
  BlindStormFeed({
    VoicePlayer? player,
    ProbeLink? probe,
    WebSocketChannel Function(Uri uri)? connector,
    DateTime Function()? clock,
    bool? stationSupported,
  }) : _player = player ?? createVoicePlayer(),
       _probe = probe ?? createProbeLink(),
       _connector = connector ?? WebSocketChannel.connect,
       _clock = clock ?? DateTime.now,
       stationSupported = stationSupported ?? kIsWeb {
    _player.onEnded = _playPending;
    _probe
      ..onBytes = _receiveProbe
      ..onClosed = _probeClosed
      ..onDeviceEvent = _probeDeviceEvent;
  }

  static const defaultUrl = 'ws://127.0.0.1:8765';
  static const stationLostMessage =
      'Station indisponible. Reconnexion automatique…';
  static const gatewayLostMessage = 'Passerelle déconnectée, reconnexion…';
  static const _reconnectDelay = Duration(seconds: 3);

  /// Même espacement minimal des annonces que la Station en Série
  /// (`SERIAL_VOICE_INTERVAL`).
  static const probeVoiceInterval = Duration(seconds: 4);

  /// Au-delà, une évaluation temporelle n’est plus présentée comme actuelle.
  static const assessmentMaxAge = Duration(seconds: 10);

  /// Messages terrain conservés (même capacité que la reprise d’état Station).
  static const operatorMessagesMax = 20;

  /// Délai anti-rafale entre deux messages envoyés (Sonde → QG ou QG → Sonde).
  static const operatorCooldown = Duration(seconds: 3);

  /// Même fenêtre que la déduplication de la Sonde (`kTacticalDedupMs`).
  static const downlinkDedupWindow = Duration(seconds: 5);

  /// Bilans de balayage RF conservés (même capacité que la reprise Station).
  static const rfScanHistoryMax = 10;

  /// Délai anti-rafale de la Sonde après un balayage (`kRfScanCooldownMs`).
  static const rfScanCooldown = Duration(seconds: 10);

  /// Même fenêtre que la déduplication Station des bilans (`RF_SCAN_DEDUP_SECONDS`).
  static const rfScanDedupWindow = Duration(seconds: 5);

  /// Attente d’un bilan au-delà de la durée estimée : USB-OTG direct, puis
  /// QG (commande LoRa sans accusé de réception, 2 émissions, tour de parole).
  static const rfScanUsbMargin = Duration(seconds: 15);
  static const rfScanQgMargin = Duration(seconds: 25);

  final VoicePlayer _player;
  final ProbeLink _probe;
  final WebSocketChannel Function(Uri uri) _connector;
  final DateTime Function() _clock;

  /// La Station WebSocket n’est proposée que dans le navigateur : l’APK
  /// Android n’a aucune permission Internet.
  final bool stationSupported;

  final List<AlertEntry> alerts = [];
  Reading? reading;
  VoiceAlert? voice;
  Scenario demoScenario = Scenario.auto;
  Scenario? stationScenario;
  String? message;
  bool stationActive = false;
  bool connecting = false;

  /// Démonstration lancée par l’opérateur : jamais d’elle-même, ni en repli
  /// d’une liaison coupée.
  bool demoActive = false;
  bool soundEnabled = false;
  String? soundMessage;

  /// Sonde lue directement en USB-OTG (APK Android).
  bool probeSelected = false;
  bool probeOpen = false;
  bool probeBusy = false;
  List<ProbeDevice> probeDevices = const [];

  /// Diagnostic USB : octets reçus, première `seq` du port et reculs
  /// seq/uptime (redémarrage ou désordre possible de la Sonde).
  int probeBytes = 0;
  int? probeFirstSeq;
  int probeRegressions = 0;
  bool probeContinuity = false;

  /// Fil des messages tactiques LoRa, du plus récent au plus ancien : les deux
  /// sens côté QG (Station en Série), les messages du QG côté Sonde (USB-OTG).
  final List<OperatorMessage> operatorMessages = [];

  /// Retour de la dernière transmission d’un message : vers la Sonde (USB-OTG)
  /// ou, côté QG, vers la Station puis la Passerelle.
  String? operatorStatus;
  bool operatorFailed = false;
  bool operatorSending = false;

  /// Passerelle ouverte par la Station en Série (`serial_connected`).
  bool stationSerialConnected = false;

  /// Bilans de balayage RF passif, du plus récent au plus ancien (10 au plus).
  final List<RfScanResult> rfScans = [];

  /// Balayage en cours : demandé ici (USB-OTG ou QG) ou annoncé par la Station.
  RfScanPhase rfScanPhase = RfScanPhase.idle;
  RfScanMode? rfScanMode;
  DateTime? rfScanStartedAt;

  /// Fin du délai anti-rafale après un bilan.
  DateTime? rfScanCooldownUntil;

  /// Retour de la dernière demande (QG : « Commande transmise… », erreurs).
  String? rfScanStatus;

  /// Demande partie par la Station (QG) : aucune preuve de réception radio.
  bool rfScanViaQg = false;

  /// Capteurs de la Sonde coupés par l’opérateur (Vue Sonde USB-OTG). Vide :
  /// tous actifs, comme la Sonde à son démarrage. Remis à vide à chaque
  /// ouverture ou fermeture du port.
  final Set<ProbeSensor> mutedSensors = {};

  /// Retour d’une écriture `MUTE:` en échec (message ambre).
  String? sensorMuteStatus;

  /// Interrupteurs « Capteurs actifs » proposés : Vue Sonde USB-OTG seulement
  /// (jamais en Démo ni via la Station).
  bool get sensorMuteAvailable => probeSelected;
  bool get canSetSensorMute => probeSelected && probeOpen;
  bool isSensorMuted(ProbeSensor sensor) => mutedSensors.contains(sensor);
  bool isSensorMutePending(ProbeSensor sensor) =>
      _sensorMutePending.contains(sensor);

  /// Balayage RF proposé : Sonde USB-OTG ou Station en Série (jamais en Démo
  /// ni en rejeu de scénario, où aucune Sonde n’écoute).
  bool get rfScanAvailable => serialMode;
  bool get rfScanActive => rfScanPhase == RfScanPhase.scanning;
  bool get canTriggerRfScan =>
      rfScanAvailable &&
      (rfScanPhase == RfScanPhase.idle || rfScanPhase == RfScanPhase.error) &&
      (probeSelected ? probeOpen : stationActive && stationSerialConnected);

  /// Temps restant estimé du balayage en cours (jamais négatif).
  Duration? get rfScanRemaining {
    final start = rfScanStartedAt;
    final mode = rfScanMode;
    if (!rfScanActive || start == null || mode == null) return null;
    final left = mode.estimate - _clock().difference(start);
    return left.isNegative ? Duration.zero : left;
  }

  /// Avancement estimé 0..1 du balayage en cours.
  double? get rfScanProgress {
    final left = rfScanRemaining;
    final mode = rfScanMode;
    if (left == null || mode == null) return null;
    return (1 - left.inMilliseconds / mode.estimate.inMilliseconds).clamp(0, 1);
  }

  /// Délai anti-rafale restant après un bilan.
  Duration? get rfScanCooldownLeft {
    final until = rfScanCooldownUntil;
    if (rfScanPhase != RfScanPhase.cooldown || until == null) return null;
    final left = until.difference(_clock());
    return left.isNegative ? Duration.zero : left;
  }

  bool get operatorCoolingDown => _operatorCooldown?.isActive ?? false;
  bool get canSendOperatorMessage =>
      probeOpen && !operatorSending && !operatorCoolingDown && !rfScanActive;

  /// Bloc d’envoi QG → Sonde : Station en Série uniquement (jamais en Démo ni
  /// en rejeu, où aucune Passerelle n’existe). Il reste visible, désactivé,
  /// pendant une coupure : une saisie en cours n’est pas perdue.
  bool get canComposeToProbe => serialMode && !probeSelected;
  bool get canSendToProbe =>
      canComposeToProbe &&
      stationActive &&
      stationSerialConnected &&
      !operatorCoolingDown &&
      !rfScanActive;

  bool get probeSupported => _probe.supported;
  AlertFrameStream get probeDecoder => _usb.alerts;

  /// Source réelle en cours : Station connectée ou port USB ouvert.
  bool get liveSource => stationActive || probeOpen;

  /// Mesures réelles : Sonde USB-OTG ou Station en Série. Une coupure de la
  /// Station ne change pas la nature des données déjà reçues.
  bool get serialMode =>
      probeSelected ||
      (_stationSerial ?? (stationActive && stationScenario == null));

  /// Captures rejouées, ici ou par la Station : aucune mesure réelle.
  bool get replaying => demoActive || stationScenario != null;
  bool get reconnecting => _reconnect?.isActive ?? false;
  bool get stationSelected => _stationUri != null || stationActive;
  bool get canSelectScenario =>
      demoActive || (stationActive && stationScenario != null);
  Scenario? get scenario => demoActive ? demoScenario : stationScenario;

  /// Démonstration proposée tant qu’aucune source réelle n’a répondu : le
  /// geste ne peut pas effacer une vraie alerte.
  bool get demoOffered =>
      !demoActive && !probeSelected && !stationActive && _stationSerial == null;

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
      return _stationFailed ? SourceState.stationLost : SourceState.connecting;
    }
    return demoActive ? SourceState.ready : SourceState.none;
  }

  /// Dernière évaluation temporelle actuelle de la Station pour la Sonde
  /// affichée ; `null` hors Station, si elle manque ou si elle est périmée.
  Assessment? get assessment {
    if (!stationActive || _assessments.isEmpty) return null;
    final latest =
        _assessments[reading?.nodeId] ??
        _assessments.values.reduce(
          (a, b) => a.receivedAt.isAfter(b.receivedAt) ? a : b,
        );
    return _clock().difference(latest.receivedAt) > assessmentMaxAge
        ? null
        : latest;
  }

  VoiceAlert? _speaking;
  VoiceAlert? _pending;
  _StationVoiceSignature? _lastPlayedStationVoice;
  int _stationPlayback = 0;
  int _lastStartedStationPlayback = 0;
  int _soundGeneration = 0;
  WebSocketChannel? _socket;
  Uri? _stationUri;

  /// Dernier mode annoncé par la Station choisie ; `null` : jamais jointe.
  bool? _stationSerial;

  /// Une connexion a échoué depuis le dernier statut reçu : l’écran n’alterne
  /// pas entre « connexion » et « injoignable » à chaque nouvel essai.
  bool _stationFailed = false;
  Timer? _handshake;
  Timer? _reconnect;
  Timer? _replay;
  Timer? _operatorCooldown;
  Timer? _rfScanTimeout;
  Timer? _rfScanCooldownTimer;
  Map<String, dynamic>? _captures;
  bool _capturesMissing = false;
  Set<String> _assets = {};
  final Map<int, Assessment> _assessments = {};
  final Map<int, AlertClass> _confirmedClass = {};
  final Map<int, DateTime> _downlinkSeen = {};
  final Set<ProbeSensor> _sensorMutePending = {};

  /// Un `MUTE:…=1` est parti sans remise à zéro confirmée depuis : la Sonde,
  /// restée alimentée, peut encore masquer un capteur.
  bool _sensorMuteDirty = false;

  /// Compte les `MUTE:…=1` tentés : une remise à zéro achevée après un
  /// nouveau masquage ne le déclare pas levé.
  int _sensorMuteSerial = 0;
  ProbeUsbStream _usb = ProbeUsbStream();
  bool _stationSendPending = false;
  AlertFrameV2? _lastFrame;
  AlertFrameV2? _baselineFrame;
  DateTime? _lastProbeVoice;
  int _nextId = 0;
  bool _disposed = false;

  Future<void> start() async {
    if (stationSupported &&
        (Uri.base.host == 'localhost' || Uri.base.host == '127.0.0.1')) {
      connect(defaultUrl);
    }
    if (probeSupported) unawaited(refreshProbes(connect: true));
    try {
      final manifest = await AssetManifest.loadFromAssetBundle(rootBundle);
      _assets = manifest.listAssets().toSet();
    } on Object {
      // Nous conservons les annonces en texte si les assets audio sont indisponibles.
    }
    // Textes des annonces et captures de la démonstration : nous ne lançons
    // jamais celle-ci sans geste de l’opérateur.
    try {
      final asset = await rootBundle.loadString('assets/radar_replay.json');
      if (_disposed) return;
      _captures = jsonDecode(asset) as Map<String, dynamic>;
    } on Object {
      if (_disposed) return;
      _capturesMissing = true;
    }
    if (demoActive) {
      _startReplay();
      notifyListeners();
    }
  }

  void connect(String address) {
    final uri = Uri.tryParse(address.trim());
    if (uri == null ||
        (uri.scheme != 'ws' && uri.scheme != 'wss') ||
        uri.host.isEmpty ||
        uri.hasFragment) {
      message = 'Saisissez une URL WebSocket valide (ws:// ou wss://).';
      notifyListeners();
      return;
    }

    // Même Station : simple reconnexion, rien n’est effacé.
    if (uri != _stationUri) {
      _leaveSource();
      _stationUri = uri;
    }
    _stationFailed = false;
    message = null;
    _connectStation(uri);
  }

  void _connectStation(Uri uri) {
    _reconnect?.cancel();
    _closeSocket();
    _interruptStation();
    connecting = true;
    try {
      final socket = _connector(uri);
      _socket = socket;
      _handshake = Timer(const Duration(seconds: 4), () {
        _stationLost(socket);
      });
      unawaited(_watchSocket(socket));
    } on Object {
      _scheduleReconnect();
    }
    notifyListeners();
  }

  Future<void> _watchSocket(WebSocketChannel socket) async {
    try {
      // Nous observons les erreurs de connexion même si le flux se ferme en premier.
      unawaited(
        socket.ready.then<void>(
          (_) {},
          onError: (Object _) {
            _stationLost(socket);
          },
        ),
      );
      await for (final raw in socket.stream) {
        if (_socket != socket) return;
        _receive(raw);
      }
    } on Object {
      // Nous traitons de la même façon une fermeture et une erreur réseau.
    }
    _stationLost(socket);
  }

  void _receive(dynamic raw) {
    if (raw is! String) return;
    try {
      final event = jsonDecode(raw) as Map<String, dynamic>;
      if (event['version'] != 1) return;
      final data = event['data'] as Map<String, dynamic>;
      final type = event['type'];
      if (type == 'status') {
        final mode = event['mode'];
        if (mode != 'replay' && mode != 'serial') return;
        final selected = Scenario.fromWire(data['scenario']);
        if (mode == 'replay' && selected == null) return;
        _handshake?.cancel();
        // Une reconnexion garde les alertes déjà reçues. Seule une Station
        // relancée dans l’autre mode repart de zéro : rejeu et mesures
        // réelles ne se mêlent jamais.
        final serial = mode == 'serial';
        if (_stationSerial != null && _stationSerial != serial) _clearDisplay();
        _stationSerial = serial;
        _stationFailed = false;
        stationActive = true;
        connecting = false;
        stationScenario = mode == 'replay' ? selected : null;
        stationSerialConnected = data['serial_connected'] == true;
        message = data['serial_connected'] == false ? gatewayLostMessage : null;
      } else {
        if (!stationActive) return;
        switch (type) {
          case 'telemetry':
            reading = Reading(data);
          case 'alert':
            final id = data['alert_id'] as int;
            final time = DateTime.fromMillisecondsSinceEpoch(
              event['timestamp_ms'] as int,
            );
            // À chaque connexion, la Station rejoue ses dernières alertes avec
            // leur horodatage d’origine : nous gardons celles déjà affichées.
            if (!alerts.any((entry) => entry.id == id && entry.time == time)) {
              _addAlert(id, Reading(data), time);
            }
          case 'voice':
            if (data['language'] != 'ht') return;
            final timestamp = event['timestamp_ms'];
            _setVoice(
              VoiceAlert(
                data,
                stationTimestampMs: timestamp is int ? timestamp : null,
              ),
            );
          case 'assessment':
            // Message optionnel (Station en Série) : un client plus ancien l’ignore.
            final assessment = Assessment(data, _clock());
            _assessments[assessment.nodeId] = assessment;
          case 'operator_message':
            // Message tactique LoRa (Station en Série), dans les deux sens ; la
            // reprise d’état les rejoue du plus ancien au plus récent.
            final incoming = OperatorMessage(data);
            if (!operatorMessages.any(incoming.sameAs)) {
              _addOperatorMessage(incoming);
            }
            if (incoming.fromQg && _stationSendPending) {
              // La Station a écrit la ligne sur l’USB de la Passerelle : rien
              // ne prouve encore la réception radio par la Sonde.
              _stationSendPending = false;
              operatorStatus = 'Transmis à la Passerelle · sans AR radio';
              operatorFailed = false;
            }
          case 'rf_scan_result':
            // Bilan relayé par la Passerelle (FE 53) ; la reprise d’état les
            // rejoue du plus ancien au plus récent.
            _receiveRfScan(RfScanResult.fromStation(data));
          case 'rf_scan_status' when data['state'] == 'requested':
            _rfScanRequested(RfScanMode.fromWire(data['mode']));
          case 'error' when _rfScanErrors.contains(data['code']):
            final reason = data['reason'];
            _failRfScan(
              'Balayage non lancé${reason is String ? ' · $reason' : ''}.',
            );
          case 'error'
              when data['code'] == 'operator_message_invalid' ||
                  data['code'] == 'operator_message_failed':
            final reason = data['reason'];
            _stationSendPending = false;
            operatorStatus =
                'Message non transmis${reason is String ? ' · $reason' : ''}.';
            operatorFailed = true;
          case 'error':
            message = switch (data['code']) {
              'serial_lost' => gatewayLostMessage,
              'invalid_command' =>
                'La Station a refusé le changement de scénario.',
              _ => 'La Station a signalé une erreur.',
            };
            if (data['code'] == 'serial_lost') {
              reading = null;
              stationSerialConnected = false;
              _assessments.clear();
            }
          default:
            return;
        }
      }
      notifyListeners();
    } on FormatException {
      return;
    } on TypeError {
      return;
    }
  }

  void selectScenario(Scenario scenario) {
    if (!canSelectScenario) return;
    if (stationActive) {
      _socket?.sink.add(
        jsonEncode({'type': 'set_scenario', 'scenario': scenario.name}),
      );
      return;
    }
    demoScenario = scenario;
    reading = null;
    notifyListeners();
    _startReplay();
  }

  /// Lance la démonstration, sur un geste explicite uniquement.
  void useDemo() {
    if (demoActive) return;
    _leaveSource();
    message = null;
    demoActive = true;
    _startReplay();
    notifyListeners();
  }

  void stopDemo() {
    if (!demoActive) return;
    _leaveSource();
    message = null;
    notifyListeners();
  }

  /// Quitte la source en cours, sur un choix de l’opérateur : deux sources ne
  /// sont jamais mêlées à l’écran. Une coupure, elle, n’efface rien
  /// ([_interruptStation], [_probeClosed]).
  void _leaveSource() {
    _reconnect?.cancel();
    _replay?.cancel();
    _closeSocket();
    _stationUri = null;
    _stationSerial = null;
    _stationFailed = false;
    stationActive = false;
    stationScenario = null;
    stationSerialConnected = false;
    connecting = false;
    demoActive = false;
    final usb = probeSelected;
    probeSelected = false;
    probeOpen = false;
    _resetSensorMutes();
    _clearDisplay();
    if (usb) unawaited(_probe.close().catchError((Object _) {}));
  }

  /// Liaison Station coupée : plus aucune mesure n’est actuelle, mais alertes,
  /// messages, bilans RF et dernière annonce restent consultables.
  void _interruptStation() {
    if (!stationActive) return;
    stationActive = false;
    stationSerialConnected = false;
    reading = null;
    _assessments.clear();
    if (_stationSendPending) {
      _stationSendPending = false;
      operatorStatus = 'Station injoignable · envoi non confirmé.';
      operatorFailed = true;
    }
  }

  void _stationLost(WebSocketChannel socket) {
    if (_socket != socket) return;
    _closeSocket();
    _interruptStation();
    _scheduleReconnect();
    notifyListeners();
  }

  void _scheduleReconnect() {
    connecting = false;
    final uri = _stationUri;
    if (uri == null) return;
    _stationFailed = true;
    message = stationLostMessage;
    _reconnect?.cancel();
    _reconnect = Timer(_reconnectDelay, () => _connectStation(uri));
  }

  void _closeSocket() {
    _handshake?.cancel();
    final socket = _socket;
    _socket = null;
    if (socket != null) {
      unawaited(socket.sink.close().then<void>((_) {}, onError: (Object _) {}));
    }
  }

  // ---------------------------------------------------------------------------
  // Sonde USB-OTG (APK Android)
  // ---------------------------------------------------------------------------

  /// Recherche les périphériques USB. Avec [connect], ouvre la Sonde si elle
  /// est la seule candidate (branchement « prêt à l’emploi »).
  Future<void> refreshProbes({bool connect = false}) async {
    if (!probeSupported) return;
    try {
      final devices = await _probe.devices();
      if (_disposed) return;
      probeDevices = devices;
      final espressif = devices.where((device) => device.espressif).toList();
      final candidates = espressif.isEmpty ? devices : espressif;
      if (connect && candidates.length == 1 && !probeOpen && !probeBusy) {
        await connectProbe(candidates.single);
        return;
      }
    } on Object catch (error) {
      if (_disposed) return;
      message = 'Recherche USB impossible : ${_reason(error)}';
    }
    notifyListeners();
  }

  /// Choisit la Sonde USB comme source : ouverture immédiate si elle est
  /// branchée, sinon dès son branchement.
  Future<void> selectProbe() async {
    if (!probeSupported) return;
    _selectProbe();
    message = null;
    notifyListeners();
    await refreshProbes(connect: true);
  }

  /// Ouvre la Sonde en USB-OTG : 115200 bauds 8N1, DTR/RTS bas.
  Future<void> connectProbe(ProbeDevice device) async {
    if (!probeSupported || probeBusy) return;
    _selectProbe();
    probeBusy = true;
    probeOpen = false;
    message = 'Ouverture USB… Acceptez l’autorisation Android.';
    notifyListeners();
    try {
      await _probe.open(device);
      if (_disposed) {
        unawaited(_probe.close());
        return;
      }
      if (!probeSelected) {
        // L’opérateur a choisi une autre source pendant l’autorisation.
        unawaited(_probe.close());
      } else {
        // La dernière trame du port précédent sert de référence de continuité.
        _baselineFrame = _lastFrame ?? _baselineFrame;
        _usb = ProbeUsbStream();
        _lastFrame = null;
        probeBytes = 0;
        probeFirstSeq = null;
        probeContinuity = false;
        probeOpen = true;
        message = null;
        // Interrupteurs remis à « tous actifs » ; la Sonde aussi si un
        // masquage a pu lui survivre (port fermé alors qu’elle restait
        // alimentée).
        _resetSensorMutes();
        if (_sensorMuteDirty) unawaited(_restoreSensors());
      }
    } on Object catch (error) {
      if (_disposed) return;
      if (probeSelected) {
        message = 'Connexion USB impossible : ${_reason(error)}';
      }
    } finally {
      probeBusy = false;
    }
    if (!_disposed) notifyListeners();
  }

  /// Ferme le port sans quitter la source USB (contrôle de réouverture).
  Future<void> disconnectProbe() async {
    if (!probeOpen) return;
    probeOpen = false;
    _resetSensorMutes();
    reading = null;
    message = 'Port USB fermé. Rouvrez-le pour reprendre la lecture.';
    notifyListeners();
    // La Sonde continue d’émettre en LoRa : nous ne la laissons pas masquée.
    if (_sensorMuteDirty) await _restoreSensors();
    await _probe.close();
  }

  void _selectProbe() {
    if (probeSelected) return;
    _leaveSource();
    probeSelected = true;
  }

  void _receiveProbe(Uint8List bytes) {
    if (_disposed || !probeOpen) return;
    probeBytes += bytes.length;
    // Les messages du QG (FE 4E) sont extraits avant le décodage 24 octets.
    for (final event in _usb.feed(bytes)) {
      if (event is DownlinkFrame) {
        _receiveDownlink(event);
        continue;
      }
      if (event is RfScanFrame) {
        _receiveRfScan(RfScanResult.fromFrame(event, _clock()));
        continue;
      }
      final frame = event as AlertFrameV2;
      final previous = _lastFrame ?? _baselineFrame;
      if (previous != null && previous.nodeId == frame.nodeId) {
        probeContinuity = true;
        if (hasFrameRegression(previous, frame)) probeRegressions++;
      }
      _lastFrame = frame;
      probeFirstSeq ??= frame.seq;
      final current = Reading.fromFrame(frame);
      reading = current;
      // Même règle que la Station en Série : une alerte par classe confirmée,
      // réarmée au retour au calme.
      if (frame.state == AlertState.idle) {
        _confirmedClass.remove(frame.nodeId);
      } else if (frame.state == AlertState.confirmed &&
          _confirmedClass[frame.nodeId] != frame.classification) {
        _confirmedClass[frame.nodeId] = frame.classification;
        final id = ++_nextId;
        _addAlert(id, current, _clock());
        _announce(id, current, throttle: true);
      }
      // Un même bloc USB peut contenir plusieurs Trames : chacune compte pour
      // la surveillance de la liaison et le lissage de l’affichage.
      notifyListeners();
    }
    notifyListeners();
  }

  /// Message du QG recopié par la Sonde : affiché une seule fois même si la
  /// Sonde le recopiait deux fois (même `msg_seq` en moins de 5 s).
  void _receiveDownlink(DownlinkFrame frame) {
    final now = _clock();
    _downlinkSeen.removeWhere(
      (_, seen) => now.difference(seen) >= downlinkDedupWindow,
    );
    if (_downlinkSeen.containsKey(frame.msgSeq)) return;
    _downlinkSeen[frame.msgSeq] = now;
    _addOperatorMessage(OperatorMessage.fromDownlink(frame, now));
  }

  void _addOperatorMessage(OperatorMessage entry) {
    operatorMessages.insert(0, entry);
    if (operatorMessages.length > operatorMessagesMax) {
      operatorMessages.removeLast();
    }
  }

  void _probeClosed(String reason) {
    if (_disposed || !probeSelected) return;
    probeOpen = false;
    _resetSensorMutes();
    // Nous n’affichons jamais une mesure figée comme actuelle ; alertes et
    // annonce restent consultables.
    reading = null;
    message = '$reason Rebranchez-la : la lecture reprend automatiquement.';
    notifyListeners();
    unawaited(refreshProbes());
  }

  void _probeDeviceEvent(ProbeDevice device, {required bool attached}) {
    if (_disposed) return;
    final resume = attached && !probeOpen && !stationActive;
    unawaited(refreshProbes(connect: resume));
  }

  /// Écrit `MSG:<texte>` + LF sur le port USB-OTG ouvert : la Sonde émet le
  /// message en LoRa (deux fois, sans accusé de réception radio). Vrai si
  /// l’écriture USB a réussi ; un délai de 3 s évite les rafales.
  Future<bool> sendOperatorMessage(String text) async {
    if (!probeSupported || operatorSending || operatorCoolingDown) return false;
    final clean = sanitizeOperatorText(text);
    if (clean.isEmpty || !probeOpen) {
      operatorStatus = clean.isEmpty
          ? 'Message vide · rien n’a été transmis.'
          : 'Port USB fermé · message non transmis.';
      operatorFailed = true;
      notifyListeners();
      return false;
    }
    operatorSending = true;
    operatorStatus = null;
    _operatorCooldown?.cancel();
    _operatorCooldown = Timer(operatorCooldown, () {
      if (!_disposed) notifyListeners();
    });
    notifyListeners();
    String status;
    var sent = false;
    try {
      await _probe.write(operatorCommand(clean));
      sent = true;
      status = 'Transmis à la Sonde · « $clean »';
    } on Object catch (error) {
      status = 'Échec de l’écriture USB : ${_reason(error)}';
    }
    if (_disposed) return false;
    operatorSending = false;
    operatorStatus = status;
    operatorFailed = !sent;
    notifyListeners();
    return sent;
  }

  /// QG (Station en Série) : demande à la Station d’écrire `MSG:<texte>` sur
  /// l’USB de la Passerelle, qui l’émet deux fois en LoRa vers la Sonde, sans
  /// accusé de réception radio. Vrai si la demande est partie ; un délai de 3 s
  /// évite les rafales.
  bool sendToProbe(String text) {
    if (!canComposeToProbe || operatorCoolingDown) return false;
    final clean = sanitizeOperatorText(text);
    final socket = _socket;
    if (clean.isEmpty || !stationSerialConnected || socket == null) {
      operatorStatus = clean.isEmpty
          ? 'Message vide · rien n’a été transmis.'
          : 'Passerelle déconnectée · message non transmis.';
      operatorFailed = true;
      notifyListeners();
      return false;
    }
    socket.sink.add(
      jsonEncode({'type': 'send_operator_message', 'text': clean}),
    );
    _stationSendPending = true;
    operatorStatus = 'Envoi à la Station…';
    operatorFailed = false;
    _operatorCooldown?.cancel();
    _operatorCooldown = Timer(operatorCooldown, () {
      if (!_disposed) notifyListeners();
    });
    notifyListeners();
    return true;
  }

  // ---------------------------------------------------------------------------
  // Masquage logiciel des capteurs (Vue Sonde USB-OTG)
  // ---------------------------------------------------------------------------

  /// Coupe (`muted`) ou réactive un capteur de la Sonde (`PIEZO`, `RADAR`,
  /// `IMU`) : écrit `MUTE:<CAPTEUR>=1|0` + LF sur le port USB-OTG ouvert. La
  /// Sonde garde le capteur alimenté et lu ; seule sa contribution à la
  /// fusion est neutralisée. Vrai si l’écriture USB a réussi (la Sonde ne
  /// renvoie aucun accusé).
  Future<bool> setSensorMute(String sensor, bool muted) async {
    final target = ProbeSensor.parse(sensor);
    if (target == null ||
        !probeSupported ||
        _sensorMutePending.contains(target)) {
      return false;
    }
    if (!canSetSensorMute) {
      sensorMuteStatus = 'Port USB fermé · capteurs inchangés.';
      notifyListeners();
      return false;
    }
    final usb = _usb; // identifie le port ouvert à cet instant
    _sensorMutePending.add(target);
    sensorMuteStatus = null;
    if (muted) {
      _sensorMuteDirty = true; // par prudence : la ligne a pu partir
      _sensorMuteSerial++;
    }
    notifyListeners();
    var sent = false;
    String? failure;
    try {
      await _probe.write(target.command(muted: muted));
      sent = true;
    } on Object catch (error) {
      failure = 'Échec de l’écriture USB : ${_reason(error)}';
    }
    if (_disposed) return false;
    // Port fermé ou rouvert pendant l’écriture : interrupteurs déjà remis à
    // « tous actifs », rien à reporter.
    if (identical(usb, _usb) && probeOpen) {
      _sensorMutePending.remove(target);
      if (sent && muted) {
        mutedSensors.add(target);
      } else if (sent) {
        mutedSensors.remove(target);
      } else {
        sensorMuteStatus = failure;
      }
    }
    notifyListeners();
    return sent;
  }

  void _resetSensorMutes() {
    mutedSensors.clear();
    _sensorMutePending.clear();
    sensorMuteStatus = null;
  }

  /// Remet les trois capteurs actifs sur la Sonde (`MUTE:…=0` × 3, une
  /// seule écriture). En échec, nouvel essai à la prochaine ouverture ou
  /// fermeture du port.
  Future<void> _restoreSensors() async {
    final serial = _sensorMuteSerial;
    try {
      await _probe.write(sensorsActiveCommand());
      if (serial == _sensorMuteSerial) _sensorMuteDirty = false;
    } on Object catch (error) {
      if (_disposed || !probeOpen) return;
      sensorMuteStatus =
          'Remise en service des capteurs non confirmée : ${_reason(error)}';
      notifyListeners();
    }
  }

  // ---------------------------------------------------------------------------
  // Balayage RF passif à la demande (BLE + Wi-Fi 2,4 GHz)
  // ---------------------------------------------------------------------------

  static const _rfScanErrors = {
    'rf_scan_invalid',
    'rf_scan_failed',
    'rf_scan_cooldown',
  };

  /// Lance un balayage RF : `SCAN_RF:FAST|FULL` + LF sur l’USB-OTG (Vue Sonde)
  /// ou `trigger_rf_scan` vers la Station (QG), qui le transmet à la
  /// Passerelle puis en LoRa (trame `FE 50`, sans accusé de réception radio).
  /// Le bilan `FE 4F` arrive ~12 s (rapide) ou ~20 s (complet) plus tard.
  /// Vrai si la demande est partie.
  Future<bool> triggerRfScan(RfScanMode mode) async {
    if (!canTriggerRfScan) {
      if (rfScanAvailable &&
          rfScanPhase != RfScanPhase.scanning &&
          rfScanPhase != RfScanPhase.cooldown) {
        _failRfScan(
          probeSelected
              ? 'Port USB fermé · balayage non lancé.'
              : 'Passerelle déconnectée · balayage non lancé.',
        );
      }
      return false;
    }
    if (probeSelected) {
      _startRfScan(mode, viaQg: false);
      notifyListeners();
      try {
        await _probe.write(mode.command);
      } on Object catch (error) {
        if (_disposed) return false;
        _failRfScan('Échec de l’écriture USB : ${_reason(error)}');
        return false;
      }
      return true;
    }
    _socket!.sink.add(
      jsonEncode({'type': 'trigger_rf_scan', 'mode': mode.wire}),
    );
    _startRfScan(mode, viaQg: true);
    rfScanStatus = 'Envoi à la Station…';
    notifyListeners();
    return true;
  }

  void _startRfScan(RfScanMode mode, {required bool viaQg}) {
    _rfScanCooldownTimer?.cancel();
    _rfScanTimeout?.cancel();
    rfScanPhase = RfScanPhase.scanning;
    rfScanMode = mode;
    rfScanStartedAt = _clock();
    rfScanCooldownUntil = null;
    rfScanViaQg = viaQg;
    rfScanStatus = null;
    _rfScanTimeout = Timer(
      mode.estimate + (viaQg ? rfScanQgMargin : rfScanUsbMargin),
      () {
        if (_disposed || rfScanPhase != RfScanPhase.scanning) return;
        _failRfScan(
          viaQg
              ? 'Aucun bilan reçu · commande LoRa sans accusé de réception (Sonde hors de portée ou occupée).'
              : 'Aucun bilan reçu de la Sonde · balayage refusé (10 s entre deux balayages) ou firmware non compatible.',
        );
      },
    );
  }

  /// La Station a écrit `SCAN_RF:…` sur l’USB de la Passerelle (diffusé à tous
  /// les clients du QG).
  void _rfScanRequested(RfScanMode? mode) {
    if (mode == null) return;
    if (rfScanPhase != RfScanPhase.scanning) _startRfScan(mode, viaQg: true);
    rfScanStatus = 'Commande transmise à la Passerelle · sans AR radio';
  }

  void _failRfScan(String status) {
    _rfScanTimeout?.cancel();
    rfScanPhase = RfScanPhase.error;
    rfScanStatus = status;
    if (!_disposed) notifyListeners();
  }

  /// Bilan reçu (USB-OTG ou Station) : historique dédupliqué (même Sonde,
  /// même `scan_seq` à moins de 5 s), fin du balayage en cours et délai
  /// anti-rafale aligné sur celui de la Sonde.
  void _receiveRfScan(RfScanResult result) {
    final duplicate = rfScans.any(
      (known) =>
          known.nodeId == result.nodeId &&
          known.scanSeq == result.scanSeq &&
          known.time.difference(result.time).abs() < rfScanDedupWindow,
    );
    if (duplicate) return;
    rfScans.insert(0, result);
    if (rfScans.length > rfScanHistoryMax) rfScans.removeLast();
    final age = _clock().difference(result.time);
    if (age >= rfScanCooldown) return; // reprise d’état : bilan ancien
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    rfScanPhase = RfScanPhase.cooldown;
    rfScanStatus = null;
    final left = age.isNegative ? rfScanCooldown : rfScanCooldown - age;
    rfScanCooldownUntil = _clock().add(left);
    _rfScanCooldownTimer = Timer(left, () {
      if (_disposed || rfScanPhase != RfScanPhase.cooldown) return;
      rfScanPhase = RfScanPhase.idle;
      rfScanCooldownUntil = null;
      notifyListeners();
    });
  }

  void _resetRfScan() {
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    rfScans.clear();
    rfScanPhase = RfScanPhase.idle;
    rfScanMode = null;
    rfScanStartedAt = null;
    rfScanCooldownUntil = null;
    rfScanStatus = null;
    rfScanViaQg = false;
  }

  static String _reason(Object error) => switch (error) {
    PlatformException(:final message?) => message,
    StateError(:final message) => message,
    _ => '$error',
  };

  // ---------------------------------------------------------------------------
  // Rejeu Démo, alertes et annonces
  // ---------------------------------------------------------------------------

  void _startReplay() {
    _replay?.cancel();
    final captures = _captures;
    if (captures == null) {
      // Lecture en cours : [start] lancera le rejeu.
      if (_capturesMissing) {
        message = 'Les captures radar de démonstration sont indisponibles.';
      }
      return;
    }
    final sequence = demoScenario == Scenario.auto
        ? [Scenario.absent, Scenario.static, Scenario.dynamic]
        : [demoScenario];
    var captureIndex = 0;
    var sampleIndex = 0;

    void tick() {
      try {
        final samples = captures[sequence[captureIndex].name] as List<dynamic>;
        final sample = samples[sampleIndex] as Map<String, dynamic>;
        final current = Reading(sample['data'] as Map<String, dynamic>);
        reading = current;
        if (sample['voice'] != null) {
          final id = ++_nextId;
          _addAlert(id, current, _clock());
          _announce(id, current);
        }
        sampleIndex++;
        var delayMs = 105;
        if (sampleIndex < samples.length) {
          final next = samples[sampleIndex]['data'] as Map<String, dynamic>;
          delayMs = (next['capture_ms'] as int) - current.captureMs!;
        } else {
          sampleIndex = 0;
          captureIndex = (captureIndex + 1) % sequence.length;
        }
        _replay = Timer(Duration(milliseconds: delayMs), tick);
      } on Object {
        message = 'Le rejeu des captures radar est indisponible.';
      }
      notifyListeners();
    }

    tick();
  }

  void _addAlert(int id, Reading sample, DateTime time) {
    alerts.insert(0, AlertEntry(id, sample, time));
    if (alerts.length > 30) alerts.removeLast();
  }

  /// Annonce locale d’une alerte (Démo ou Sonde USB) : texte créole des
  /// captures et MP3 embarqué de la classe.
  void _announce(int id, Reading current, {bool throttle = false}) {
    final texts = _captures?['alert_text'];
    if (texts is! Map<String, dynamic>) return;
    final now = _clock();
    final last = _lastProbeVoice;
    if (throttle && last != null && now.difference(last) < probeVoiceInterval) {
      return;
    }
    final label = texts.containsKey(current.classification)
        ? current.classification
        : 'unknown';
    final text = texts[label];
    if (text is! String) return;
    if (throttle) _lastProbeVoice = now;
    final asset = 'assets/audio/$label.mp3';
    _setVoice(
      VoiceAlert({
        'alert_id': id,
        'text': text,
      }, asset: _assets.contains(asset) ? asset : null),
    );
  }

  void _setVoice(VoiceAlert announcement) {
    voice = announcement;
    for (final entry in alerts) {
      if (entry.id == announcement.id) {
        entry.voiceText = announcement.text;
        break;
      }
    }
    if (!soundEnabled) return;
    final signature = announcement._stationSignature(_stationUri);
    // La Station rejoue l’enveloppe originale, avec son horodatage inchangé.
    if (signature != null && signature == _lastPlayedStationVoice) return;
    // Une annonce en cours n’est interrompue que par une annonce plus grave ;
    // sinon la plus récente attend la fin de la lecture.
    if (_isSpeaking && _severity(announcement) <= _severity(_speaking)) {
      _pending = announcement;
      return;
    }
    _pending = null;
    unawaited(_play(announcement));
  }

  bool get _isSpeaking => _speaking != null && _player.speaking;

  int _severity(VoiceAlert? announcement) {
    if (announcement == null) return -1;
    for (final entry in alerts) {
      if (entry.id == announcement.id) {
        return switch (entry.reading.state) {
          'confirmed' => 2,
          'suspect' => 1,
          _ => 0,
        };
      }
    }
    return 0;
  }

  void _playPending() {
    _speaking = null;
    final next = _pending;
    _pending = null;
    if (next != null && !_disposed) unawaited(_play(next));
  }

  /// Active le son sur un geste de l’utilisateur. Avec [replay], la dernière
  /// annonce est relue aussitôt ; l’interface ne le demande que si elle reste
  /// d’actualité.
  Future<void> enableSound({bool replay = true}) async {
    final generation = ++_soundGeneration;
    try {
      await _player.unlock();
    } on Object {
      if (_disposed || generation != _soundGeneration) return;
      soundMessage = 'Le navigateur a bloqué le son.';
      notifyListeners();
      return;
    }
    // Un « Couper le son » arrivé pendant le déverrouillage l’emporte.
    if (_disposed || generation != _soundGeneration) return;
    soundEnabled = true;
    soundMessage = null;
    notifyListeners();
    if (replay) await playVoice();
  }

  /// Coupe le son : la lecture s’arrête, la file d’annonces est vidée et rien
  /// n’est plus lu automatiquement jusqu’à la réactivation.
  void disableSound() {
    ++_soundGeneration;
    soundEnabled = false;
    soundMessage = null;
    _pending = null;
    _speaking = null;
    _player.stop();
    notifyListeners();
  }

  /// Lecture demandée (réécoute ou activation du son) : toujours immédiate.
  Future<void> playVoice() {
    _pending = null;
    return _play(voice);
  }

  Future<void> _play(VoiceAlert? announcement) async {
    if (!soundEnabled || announcement == null || !announcement.hasAudio) return;
    final signature = announcement._stationSignature(_stationUri);
    final playback = signature == null ? null : ++_stationPlayback;
    _speaking = announcement;
    try {
      await _player.play(
        asset: announcement.asset,
        dataUrl: announcement.embedded,
      );
    } on Object {
      if (identical(_speaking, announcement)) _speaking = null;
      // Couper le son interrompt la lecture : ce n’est pas une panne audio.
      if (_disposed || !soundEnabled || voice != announcement) return;
      soundMessage = 'Annonce audio indisponible.';
      notifyListeners();
      return;
    }
    if (playback != null && playback > _lastStartedStationPlayback) {
      _lastStartedStationPlayback = playback;
      _lastPlayedStationVoice = signature;
    }
    if (!_disposed && voice == announcement && soundMessage != null) {
      soundMessage = null;
      notifyListeners();
    }
  }

  void _clearDisplay() {
    reading = null;
    voice = null;
    alerts.clear();
    operatorMessages.clear();
    operatorStatus = null;
    operatorFailed = false;
    _stationSendPending = false;
    _downlinkSeen.clear();
    _resetRfScan();
    _assessments.clear();
    _confirmedClass.clear();
    _speaking = null;
    _pending = null;
    _player.stop();
  }

  @override
  void dispose() {
    _disposed = true;
    _closeSocket();
    _reconnect?.cancel();
    _replay?.cancel();
    _operatorCooldown?.cancel();
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    _pending = null;
    _player
      ..onEnded = null
      ..dispose();
    _probe.dispose();
    super.dispose();
  }
}
