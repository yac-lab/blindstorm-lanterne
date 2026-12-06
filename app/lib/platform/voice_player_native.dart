import 'dart:async';

import 'package:flutter/services.dart';

import 'voice_player.dart';

VoicePlayer createVoicePlayer() => NativeVoicePlayer();

/// Lecture Android des quatre MP3 créoles embarqués par un `MediaPlayer` natif
/// (`MainActivity.kt`), sans dépendance ni permission supplémentaire.
class NativeVoicePlayer extends VoicePlayer {
  static const channel = MethodChannel('blindstorm/voice');

  bool _speaking = false;
  bool _listening = false;

  // Nous n’enregistrons le canal qu’au premier usage : aucun accès natif tant
  // que le son n’est pas activé.
  void _listen() {
    if (_listening) return;
    _listening = true;
    channel.setMethodCallHandler((call) async {
      if (call.method == 'ended') {
        _speaking = false;
        onEnded?.call();
      }
    });
  }

  @override
  Future<void> unlock() async => _listen();

  @override
  Future<void> play({String? asset, String? dataUrl}) async {
    if (asset == null) {
      throw UnsupportedError('Seuls les MP3 embarqués sont lus sur Android.');
    }
    _listen();
    _speaking = true;
    try {
      await channel.invokeMethod<void>('play', {
        'asset': asset,
        'rate': VoicePlayer.playbackRate,
      });
    } on Object {
      _speaking = false;
      rethrow;
    }
  }

  @override
  void stop() {
    _speaking = false;
    if (!_listening) return;
    unawaited(
      channel.invokeMethod<void>('stop').then<void>((_) {}, onError: (_) {}),
    );
  }

  @override
  bool get speaking => _speaking;

  @override
  void dispose() {
    stop();
    if (_listening) channel.setMethodCallHandler(null);
    _listening = false;
  }
}
