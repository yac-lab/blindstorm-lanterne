import 'package:flutter/foundation.dart';

// Choix à la compilation : `package:web` et `dart:js_interop` ne sont importés
// que dans le navigateur, le canal natif Android jamais dans le build Web.
import 'voice_player_native.dart'
    if (dart.library.js_interop) 'voice_player_web.dart'
    as platform;

/// Lecteur des annonces créoles, propre à la plateforme.
VoicePlayer createVoicePlayer() => platform.createVoicePlayer();

/// Lecture locale des annonces créoles, indépendante de la plateforme : un
/// élément `<audio>` dans le navigateur, un `MediaPlayer` natif dans l’APK.
abstract class VoicePlayer {
  /// Nous accélérons légèrement les annonces sans nuire à leur clarté.
  static const playbackRate = 1.1;

  /// Appelé quand une annonce se termine d’elle-même (jamais après [stop]).
  VoidCallback? onEnded;

  /// Déverrouille la sortie audio pendant un geste de l’utilisateur.
  Future<void> unlock();

  /// Démarre une annonce : MP3 embarqué ([asset], clé d’asset Flutter comme
  /// `assets/audio/static.mp3`) ou audio fourni par la Station ([dataUrl],
  /// `data:audio/mpeg;base64,…`). Échoue si la lecture est impossible.
  Future<void> play({String? asset, String? dataUrl});

  /// Arrête immédiatement la lecture en cours.
  void stop();

  /// Vrai tant qu’une annonce est en cours de lecture.
  bool get speaking;

  void dispose();
}
