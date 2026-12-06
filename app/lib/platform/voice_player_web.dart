import 'dart:js_interop';

import 'package:web/web.dart' as web;

import 'voice_player.dart';

VoicePlayer createVoicePlayer() => WebVoicePlayer();

/// Lecture navigateur : un seul élément `<audio>` sert au déverrouillage par
/// un geste utilisateur puis à toutes les annonces.
class WebVoicePlayer extends VoicePlayer {
  WebVoicePlayer() {
    _audio.defaultPlaybackRate = VoicePlayer.playbackRate;
    _audio.addEventListener('ended', _onEnded);
  }

  static const _silence =
      'data:audio/wav;base64,UklGRiYAAABXQVZFZm10IBAAAAABAAEAQB8AAEAfAAABAAgAZGF0YQIAAACAgA==';

  final _audio = web.HTMLAudioElement();
  late final JSFunction _onEnded = ((web.Event _) => onEnded?.call()).toJS;

  @override
  Future<void> unlock() async {
    _audio.src = _silence;
    await _audio.play().toDart;
  }

  @override
  Future<void> play({String? asset, String? dataUrl}) async {
    // Flutter Web sert les assets sous `assets/<clé>`.
    final url = dataUrl ?? (asset == null ? null : 'assets/$asset');
    if (url == null) throw ArgumentError('Annonce sans audio');
    _audio.pause();
    _audio.src = url;
    _audio.playbackRate = VoicePlayer.playbackRate;
    await _audio.play().toDart;
  }

  @override
  void stop() {
    // Nous rembobinons pour qu’une réactivation ne reprenne pas en plein milieu.
    _audio.pause();
    _audio.currentTime = 0;
  }

  @override
  bool get speaking => !_audio.paused && !_audio.ended;

  @override
  void dispose() {
    _audio.removeEventListener('ended', _onEnded);
    _audio.pause();
  }
}
