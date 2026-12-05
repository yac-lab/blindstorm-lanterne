import 'dart:async';
import 'dart:convert';
import 'dart:js_interop';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:web/web.dart' as web;
import 'package:web_socket_channel/web_socket_channel.dart';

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

  String get label => switch (classification) {
    'absent' => 'Aucune présence détectée',
    'static' => 'Présence immobile',
    'dynamic' => 'Présence en mouvement',
    'structural_knock' => 'Écoute structurelle · choc détecté',
    _ => 'Classe inconnue',
  };
}

class AlertEntry {
  AlertEntry(this.id, this.reading, this.time);

  final int id;
  final Reading reading;
  final DateTime time;
  String? voiceText;
}

class VoiceAlert {
  VoiceAlert(Map<String, dynamic> data, {String? assetUrl})
    : id = data['alert_id'] as int,
      text = data['text'] as String,
      audioUrl = assetUrl ?? _embeddedAudioUrl(data);

  final int id;
  final String text;
  final String? audioUrl;

  static String? _embeddedAudioUrl(Map<String, dynamic> data) {
    final audio = data['audio_base64'];
    if (data['mime'] != 'audio/mpeg' || audio is! String || audio.isEmpty) {
      return null;
    }
    return 'data:audio/mpeg;base64,$audio';
  }
}

class BlindStormFeed extends ChangeNotifier {
  BlindStormFeed() {
    _audio.defaultPlaybackRate = _playbackRate;
    _audio.addEventListener('ended', _onAudioEnded);
  }

  static const defaultUrl = 'ws://127.0.0.1:8765';
  static const _serialLostMessage = 'Passerelle déconnectée, reconnexion…';
  static const _reconnectDelay = Duration(seconds: 3);
  // Nous accélérons légèrement les annonces créoles sans nuire à leur clarté.
  static const _playbackRate = 1.1;
  static const _silence =
      'data:audio/wav;base64,UklGRiYAAABXQVZFZm10IBAAAAABAAEAQB8AAEAfAAABAAgAZGF0YQIAAACAgA==';

  final List<AlertEntry> alerts = [];
  Reading? reading;
  VoiceAlert? voice;
  Scenario demoScenario = Scenario.auto;
  Scenario? stationScenario;
  String? message;
  bool stationActive = false;
  bool connecting = false;
  bool soundEnabled = false;
  String? soundMessage;
  bool get serialMode => stationActive && stationScenario == null;
  bool get reconnecting => _reconnect?.isActive ?? false;
  bool get stationSelected => _stationUri != null;
  bool get canSelectScenario => !stationActive || stationScenario != null;
  Scenario? get scenario => stationActive ? stationScenario : demoScenario;

  final _audio = web.HTMLAudioElement();
  late final JSFunction _onAudioEnded = ((web.Event _) => _playPending()).toJS;
  VoiceAlert? _speaking;
  VoiceAlert? _pending;
  WebSocketChannel? _socket;
  Uri? _stationUri;
  Timer? _handshake;
  Timer? _reconnect;
  Timer? _replay;
  Map<String, dynamic>? _captures;
  Set<String> _assets = {};
  int _nextId = 0;
  bool _disposed = false;

  Future<void> start() async {
    if (Uri.base.host == 'localhost' || Uri.base.host == '127.0.0.1') {
      connect(defaultUrl);
    }
    try {
      final manifest = await AssetManifest.loadFromAssetBundle(rootBundle);
      _assets = manifest.listAssets().toSet();
    } on Object {
      // Nous conservons les annonces en texte si les assets audio sont indisponibles.
    }
    try {
      final asset = await rootBundle.loadString('assets/radar_replay.json');
      if (_disposed) return;
      _captures = jsonDecode(asset) as Map<String, dynamic>;
      if (!stationActive) _startReplay();
    } on Object {
      if (_disposed) return;
      if (!stationActive) {
        message = 'Les captures radar de démonstration sont indisponibles.';
        notifyListeners();
      }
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

    _stationUri = uri;
    _connectStation(uri);
  }

  void _connectStation(Uri uri) {
    _reconnect?.cancel();
    _closeSocket();
    if (stationActive) {
      stationActive = false;
      _clearDisplay();
      _startReplay();
    }
    connecting = true;
    message = null;
    try {
      final socket = WebSocketChannel.connect(uri);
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
      // Nous utilisons le même repli pour une fermeture et une erreur réseau.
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
        _replay?.cancel();
        if (!stationActive) _clearDisplay();
        stationActive = true;
        connecting = false;
        stationScenario = mode == 'replay' ? selected : null;
        message = data['serial_connected'] == false ? _serialLostMessage : null;
      } else {
        if (!stationActive) return;
        switch (type) {
          case 'telemetry':
            reading = Reading(data);
          case 'alert':
            _addAlert(
              data['alert_id'] as int,
              Reading(data),
              DateTime.fromMillisecondsSinceEpoch(event['timestamp_ms'] as int),
            );
          case 'voice':
            if (data['language'] != 'ht') return;
            _setVoice(VoiceAlert(data));
          case 'error':
            message = switch (data['code']) {
              'serial_lost' => _serialLostMessage,
              'invalid_command' =>
                'La Station a refusé le changement de scénario.',
              _ => 'La Station a signalé une erreur.',
            };
            if (data['code'] == 'serial_lost') reading = null;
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
    if (stationActive) {
      if (!canSelectScenario) return;
      _socket?.sink.add(
        jsonEncode({'type': 'set_scenario', 'scenario': scenario.name}),
      );
    } else {
      demoScenario = scenario;
      reading = null;
      _startReplay();
      notifyListeners();
    }
  }

  void useDemo() {
    _stationUri = null;
    _reconnect?.cancel();
    _closeSocket();
    connecting = false;
    message = null;
    if (stationActive) {
      stationActive = false;
      _clearDisplay();
      _startReplay();
    }
    notifyListeners();
  }

  void _stationLost(WebSocketChannel socket) {
    if (_socket != socket) return;
    _closeSocket();
    _scheduleReconnect();
    if (stationActive) {
      stationActive = false;
      _clearDisplay();
      _startReplay();
    }
    notifyListeners();
  }

  void _scheduleReconnect() {
    connecting = false;
    final uri = _stationUri;
    if (uri == null) return;
    message = 'Station indisponible. Reconnexion automatique…';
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

  void _startReplay() {
    _replay?.cancel();
    final captures = _captures;
    if (captures == null) return;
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
        final announcement = sample['voice'] as Map<String, dynamic>?;
        if (announcement != null) {
          final id = ++_nextId;
          _addAlert(id, current, DateTime.now());
          final alertText = captures['alert_text'] as Map<String, dynamic>;
          final label = alertText.containsKey(current.classification)
              ? current.classification
              : 'unknown';
          final asset = 'assets/audio/$label.mp3';
          _setVoice(
            VoiceAlert({
              ...announcement,
              'text': alertText[label],
              'alert_id': id,
            }, assetUrl: _assets.contains(asset) ? 'assets/$asset' : null),
          );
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
        if (!stationSelected) {
          message = 'Le rejeu des captures radar est indisponible.';
        }
      }
      notifyListeners();
    }

    tick();
  }

  void _addAlert(int id, Reading sample, DateTime time) {
    alerts.insert(0, AlertEntry(id, sample, time));
    if (alerts.length > 30) alerts.removeLast();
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
    // Une annonce en cours n’est interrompue que par une annonce plus grave ;
    // sinon la plus récente attend la fin de la lecture.
    if (_isSpeaking && _severity(announcement) <= _severity(_speaking)) {
      _pending = announcement;
      return;
    }
    _pending = null;
    unawaited(_play(announcement));
  }

  bool get _isSpeaking => _speaking != null && !_audio.paused && !_audio.ended;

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

  Future<void> enableSound() async {
    // Nous utilisons le même élément audio pour le clic et les annonces.
    try {
      _audio.src = _silence;
      await _audio.play().toDart;
      if (_disposed) return;
      soundEnabled = true;
      soundMessage = null;
      notifyListeners();
      await playVoice();
    } on Object {
      if (_disposed) return;
      soundMessage = 'Le navigateur a bloqué le son.';
      notifyListeners();
    }
  }

  /// Lecture demandée (réécoute ou activation du son) : toujours immédiate.
  Future<void> playVoice() {
    _pending = null;
    return _play(voice);
  }

  Future<void> _play(VoiceAlert? announcement) async {
    final url = announcement?.audioUrl;
    if (!soundEnabled || url == null) return;
    _audio.pause();
    _speaking = announcement;
    try {
      _audio.src = url;
      _audio.playbackRate = _playbackRate;
      await _audio.play().toDart;
    } on Object {
      if (identical(_speaking, announcement)) _speaking = null;
      if (_disposed || voice != announcement) return;
      soundMessage = 'Annonce audio indisponible.';
      notifyListeners();
      return;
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
    _speaking = null;
    _pending = null;
    _audio.pause();
  }

  @override
  void dispose() {
    _disposed = true;
    _closeSocket();
    _reconnect?.cancel();
    _replay?.cancel();
    _pending = null;
    _audio.removeEventListener('ended', _onAudioEnded);
    _audio.pause();
    super.dispose();
  }
}
