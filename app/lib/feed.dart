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
      gates = (data['gates'] as List<dynamic>?)?.cast<int>(),
      capture = Scenario.fromWire(data['capture']),
      captureMs = data['capture_ms'] as int?;

  final String classification;
  final String state;
  final int confidence;
  final int? distance;
  final List<int>? gates;
  final Scenario? capture;
  final int? captureMs;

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
  VoiceAlert(Map<String, dynamic> data)
    : id = data['alert_id'] as int,
      text = data['text'] as String,
      audio = data['mime'] == 'audio/mpeg'
          ? data['audio_base64'] as String?
          : null;

  final int id;
  final String text;
  final String? audio;
}

class BlindStormFeed extends ChangeNotifier {
  static const defaultUrl = 'ws://127.0.0.1:8765';

  final List<AlertEntry> alerts = [];
  Reading? reading;
  VoiceAlert? voice;
  Scenario demoScenario = Scenario.auto;
  Scenario? stationScenario;
  String? message;
  bool stationActive = false;
  bool connecting = false;
  bool get canSelectScenario => !stationActive || stationScenario != null;
  Scenario? get scenario => stationActive ? stationScenario : demoScenario;

  final _audio = web.HTMLAudioElement();
  WebSocketChannel? _socket;
  Timer? _handshake;
  Timer? _replay;
  Map<String, dynamic>? _captures;
  int _nextId = 0;
  bool _disposed = false;

  Future<void> start() async {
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
      connecting = false;
      message = 'Station indisponible. Démo autonome active.';
    }
    notifyListeners();
  }

  Future<void> _watchSocket(WebSocketChannel socket) async {
    try {
      await socket.ready;
      if (_socket != socket) return;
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
        message = null;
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
            message = data['code'] == 'invalid_command'
                ? 'La Station a refusé le changement de scénario.'
                : 'La Station a signalé une erreur.';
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
    final wasStation = stationActive;
    _closeSocket();
    stationActive = false;
    connecting = false;
    message = null;
    if (wasStation) {
      _clearDisplay();
      _startReplay();
    }
    notifyListeners();
  }

  void _stationLost(WebSocketChannel socket) {
    if (_socket != socket) return;
    useDemo();
    message = 'Station indisponible. Démo autonome active.';
    notifyListeners();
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
      final samples = captures[sequence[captureIndex].name] as List<dynamic>;
      final sample = samples[sampleIndex] as Map<String, dynamic>;
      final current = Reading(sample['data'] as Map<String, dynamic>);
      reading = current;
      final announcement = sample['voice'] as Map<String, dynamic>?;
      if (announcement != null) {
        final id = ++_nextId;
        _addAlert(id, current, DateTime.now());
        _setVoice(VoiceAlert({...announcement, 'alert_id': id}));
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
    _audio.pause();
    final audio = announcement.audio;
    if (audio != null && audio.isNotEmpty) {
      _audio.src = 'data:audio/mpeg;base64,$audio';
      unawaited(playVoice());
    }
  }

  Future<void> playVoice({bool manual = false}) async {
    final announcement = voice;
    if (announcement?.audio?.isNotEmpty != true) return;
    try {
      _audio.currentTime = 0;
      await _audio.play().toDart;
    } on Object {
      // Nous gardons le texte et le bouton si le navigateur bloque la lecture.
      if (manual && !_disposed && voice == announcement) {
        message = 'Lecture audio indisponible dans ce navigateur.';
        notifyListeners();
      }
    }
  }

  void _clearDisplay() {
    reading = null;
    voice = null;
    alerts.clear();
    _audio.pause();
  }

  @override
  void dispose() {
    _disposed = true;
    _closeSocket();
    _replay?.cancel();
    _audio.pause();
    super.dispose();
  }
}
