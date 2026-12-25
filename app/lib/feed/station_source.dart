import 'dart:async';
import 'dart:convert';

import 'package:flutter/foundation.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

import '../operator_message.dart';
import '../rf_scan.dart';
import 'feed_base.dart';
import 'models.dart';
import 'operator_channel.dart';
import 'rf_scan_session.dart';
import 'voice_queue.dart';

/// Source « Station locale » : WebSocket, reconnexion automatique et lecture
/// des messages de la Station.
mixin StationSource on FeedBase, VoiceQueue, RfScanSession, OperatorChannel {
  static const defaultUrl = 'ws://127.0.0.1:8765';
  static const stationLostMessage =
      'Station indisponible. Reconnexion automatique…';
  static const gatewayLostMessage = 'Passerelle déconnectée, reconnexion…';
  static const _reconnectDelay = Duration(seconds: 3);

  /// Au-delà, une évaluation temporelle n’est plus présentée comme actuelle.
  static const assessmentMaxAge = Duration(seconds: 10);

  static const _rfScanErrors = {
    'rf_scan_invalid',
    'rf_scan_failed',
    'rf_scan_cooldown',
  };

  Scenario? stationScenario;
  bool connecting = false;

  /// Raison pour laquelle la Station n’enregistre plus la session sur son
  /// disque (`journal_error`) ; `null` sinon. Le direct n’en dépend pas.
  String? stationJournalError;

  WebSocketChannel? _socket;
  Uri? _stationUri;

  /// Dernier mode annoncé par la Station choisie ; `null` : jamais jointe.
  bool? _stationSerial;

  /// Une connexion a échoué depuis le dernier statut reçu : l’écran n’alterne
  /// pas entre « connexion » et « injoignable » à chaque nouvel essai.
  bool _stationFailed = false;
  Timer? _handshake;
  Timer? _reconnect;
  final Map<int, Assessment> _assessments = {};

  @override
  @protected
  Uri? get stationUri => _stationUri;
  @override
  @protected
  WebSocketChannel? get stationSocket => _socket;
  @protected
  bool get stationReached => _stationSerial != null;
  @protected
  bool get stationFailed => _stationFailed;

  @override
  bool get serialMode =>
      probeSelected ||
      (_stationSerial ?? (stationActive && stationScenario == null));

  bool get reconnecting => _reconnect?.isActive ?? false;
  bool get stationSelected => _stationUri != null || stationActive;

  /// Dernière évaluation temporelle actuelle de la Station pour la Sonde
  /// affichée ; `null` hors Station, si elle manque ou si elle est périmée.
  Assessment? get assessment {
    if (!stationActive || _assessments.isEmpty) return null;
    final latest =
        _assessments[reading?.nodeId] ??
        _assessments.values.reduce(
          (a, b) => a.receivedAt.isAfter(b.receivedAt) ? a : b,
        );
    return clock().difference(latest.receivedAt) > assessmentMaxAge
        ? null
        : latest;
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
      leaveSource();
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
      final socket = connector(uri);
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
        if (_stationSerial != null && _stationSerial != serial) clearDisplay();
        _stationSerial = serial;
        _stationFailed = false;
        stationActive = true;
        connecting = false;
        stationScenario = mode == 'replay' ? selected : null;
        stationSerialConnected = data['serial_connected'] == true;
        final journalError = data['journal_error'];
        stationJournalError = journalError is String ? journalError : null;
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
              addAlert(id, Reading(data), time);
            }
          case 'voice':
            if (data['language'] != 'ht') return;
            final timestamp = event['timestamp_ms'];
            setVoice(
              VoiceAlert(
                data,
                stationTimestampMs: timestamp is int ? timestamp : null,
              ),
            );
          case 'assessment':
            // Message optionnel (Station en Série) : un client plus ancien l’ignore.
            final assessment = Assessment(data, clock());
            _assessments[assessment.nodeId] = assessment;
          case 'operator_message':
            receiveOperatorMessage(OperatorMessage(data));
          case 'rf_scan_result':
            // Bilan relayé par la Passerelle (FE 53) ; la reprise d’état les
            // rejoue du plus ancien au plus récent.
            receiveRfScan(RfScanResult.fromStation(data));
          case 'rf_scan_status' when data['state'] == 'requested':
            rfScanRequested(RfScanMode.fromWire(data['mode']));
          case 'error' when _rfScanErrors.contains(data['code']):
            final reason = data['reason'];
            failRfScan(
              'Balayage non lancé${reason is String ? ' · $reason' : ''}.',
            );
          case 'error'
              when data['code'] == 'operator_message_invalid' ||
                  data['code'] == 'operator_message_failed':
            operatorMessageRefused(data['reason']);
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

  /// Liaison Station coupée : plus aucune mesure n’est actuelle, mais alertes,
  /// messages, bilans RF et dernière annonce restent consultables.
  void _interruptStation() {
    if (!stationActive) return;
    stationActive = false;
    stationSerialConnected = false;
    stationJournalError = null;
    reading = null;
    _assessments.clear();
    operatorMessageUnconfirmed();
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

  @override
  @protected
  void leaveSource() {
    _reconnect?.cancel();
    _closeSocket();
    _stationUri = null;
    _stationSerial = null;
    _stationFailed = false;
    stationActive = false;
    stationScenario = null;
    stationSerialConnected = false;
    stationJournalError = null;
    connecting = false;
    super.leaveSource();
  }

  @override
  @protected
  void clearDisplay() {
    super.clearDisplay();
    _assessments.clear();
  }

  @override
  void dispose() {
    _closeSocket();
    _reconnect?.cancel();
    super.dispose();
  }
}
