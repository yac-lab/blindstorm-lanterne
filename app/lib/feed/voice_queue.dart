import 'dart:async';

import 'package:flutter/foundation.dart';

import 'feed_base.dart';
import 'models.dart';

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

/// Son et annonces créoles : une lecture à la fois, la plus grave d’abord,
/// sans relire une annonce que la Station rejoue à la reconnexion.
mixin VoiceQueue on FeedBase {
  VoiceAlert? voice;
  bool soundEnabled = false;
  String? soundMessage;

  /// Clés des assets embarqués, dont les MP3 créoles.
  @protected
  Set<String> assets = {};

  VoiceAlert? _speaking;
  VoiceAlert? _pending;
  _StationVoiceSignature? _lastPlayedStationVoice;
  int _stationPlayback = 0;
  int _lastStartedStationPlayback = 0;
  int _soundGeneration = 0;

  @protected
  void bindVoicePlayer() => voicePlayer.onEnded = _playPending;

  /// Annonce locale d’une alerte (Démo ou Sonde USB) : texte créole des
  /// captures et MP3 embarqué de la classe.
  @protected
  void announce(int id, Reading current) {
    final texts = captures?['alert_text'];
    if (texts is! Map<String, dynamic>) return;
    final label = texts.containsKey(current.classification)
        ? current.classification
        : 'unknown';
    final text = texts[label];
    if (text is! String) return;
    final asset = 'assets/audio/$label.mp3';
    setVoice(
      VoiceAlert({
        'alert_id': id,
        'text': text,
      }, asset: assets.contains(asset) ? asset : null),
    );
  }

  @protected
  void setVoice(VoiceAlert announcement) {
    voice = announcement;
    for (final entry in alerts) {
      if (entry.id == announcement.id) {
        entry.voiceText = announcement.text;
        break;
      }
    }
    if (!soundEnabled) return;
    final signature = announcement._stationSignature(stationUri);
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

  bool get _isSpeaking => _speaking != null && voicePlayer.speaking;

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
    if (next != null && !disposed) unawaited(_play(next));
  }

  /// Active le son sur un geste de l’utilisateur. Avec [replay], la dernière
  /// annonce est relue aussitôt ; l’interface ne le demande que si elle reste
  /// d’actualité.
  Future<void> enableSound({bool replay = true}) async {
    final generation = ++_soundGeneration;
    try {
      await voicePlayer.unlock();
    } on Object {
      if (disposed || generation != _soundGeneration) return;
      soundMessage = 'Le navigateur a bloqué le son.';
      notifyListeners();
      return;
    }
    // Un « Couper le son » arrivé pendant le déverrouillage l’emporte.
    if (disposed || generation != _soundGeneration) return;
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
    voicePlayer.stop();
    notifyListeners();
  }

  /// Lecture demandée (réécoute ou activation du son) : toujours immédiate.
  Future<void> playVoice() {
    _pending = null;
    return _play(voice);
  }

  Future<void> _play(VoiceAlert? announcement) async {
    if (!soundEnabled || announcement == null || !announcement.hasAudio) return;
    final signature = announcement._stationSignature(stationUri);
    final playback = signature == null ? null : ++_stationPlayback;
    _speaking = announcement;
    try {
      await voicePlayer.play(
        asset: announcement.asset,
        dataUrl: announcement.embedded,
      );
    } on Object {
      if (identical(_speaking, announcement)) _speaking = null;
      // Couper le son interrompt la lecture : ce n’est pas une panne audio.
      if (disposed || !soundEnabled || voice != announcement) return;
      soundMessage = 'Annonce audio indisponible.';
      notifyListeners();
      return;
    }
    if (playback != null && playback > _lastStartedStationPlayback) {
      _lastStartedStationPlayback = playback;
      _lastPlayedStationVoice = signature;
    }
    if (!disposed && voice == announcement && soundMessage != null) {
      soundMessage = null;
      notifyListeners();
    }
  }

  @override
  @protected
  void clearDisplay() {
    super.clearDisplay();
    voice = null;
    _speaking = null;
    _pending = null;
    voicePlayer.stop();
  }

  @override
  void dispose() {
    _pending = null;
    voicePlayer
      ..onEnded = null
      ..dispose();
    super.dispose();
  }
}
