import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

import '../platform/probe_link.dart';
import '../platform/voice_player.dart';
import 'models.dart';

/// Cause lisible d’une erreur de la plateforme (USB, canal natif).
String errorReason(Object error) => switch (error) {
  PlatformException(:final message?) => message,
  StateError(:final message) => message,
  _ => '$error',
};

/// Socle des modules du flux : dépendances, mesure, alertes, avis et liaison
/// en cours, c’est-à-dire ce que plusieurs modules lisent.
///
/// Chaque module est un mixin posé sur ce socle. Ses minuteries et ses files
/// lui restent privées ; ce qu’il ouvre aux autres modules est `@protected`,
/// et `flutter analyze` signale tout appel depuis l’interface.
abstract class FeedBase extends ChangeNotifier {
  FeedBase({
    required this.voicePlayer,
    required this.probeLink,
    required this.connector,
    required this.clock,
  });

  @protected
  final VoicePlayer voicePlayer;
  @protected
  final ProbeLink probeLink;
  @protected
  final WebSocketChannel Function(Uri uri) connector;
  @protected
  final DateTime Function() clock;

  /// Alertes conservées (même capacité que la reprise d’état Station).
  static const alertsMax = 30;

  final List<AlertEntry> alerts = [];
  Reading? reading;
  String? message;
  bool stationActive = false;

  /// Passerelle ouverte par la Station en Série (`serial_connected`).
  bool stationSerialConnected = false;

  /// Sonde lue directement en USB-OTG (APK Android).
  bool probeSelected = false;
  bool probeOpen = false;

  /// Captures embarquées : mesures de la Démo et textes créoles des annonces.
  /// `null` tant qu’elles ne sont pas lues.
  @protected
  Map<String, dynamic>? captures;

  /// Vrai dès le début de [dispose] : une réponse tardive ne change plus rien.
  @protected
  bool disposed = false;

  bool get probeSupported => probeLink.supported;

  /// Mesures réelles : Sonde USB-OTG ou Station en Série. Une coupure de la
  /// Station ne change pas la nature des données déjà reçues.
  bool get serialMode;

  /// Station choisie, jointe ou non.
  @protected
  Uri? get stationUri;

  /// Liaison ouverte vers la Station.
  @protected
  WebSocketChannel? get stationSocket;

  @protected
  void addAlert(int id, Reading sample, DateTime time) {
    alerts.insert(0, AlertEntry(id, sample, time));
    if (alerts.length > alertsMax) alerts.removeLast();
  }

  /// Quitte la source en cours, sur un choix de l’opérateur : deux sources ne
  /// sont jamais mêlées à l’écran. Une coupure, elle, n’efface rien. Chaque
  /// source remet d’abord son propre état à zéro.
  @protected
  @mustCallSuper
  void leaveSource() => clearDisplay();

  /// Vide l’écran. Chaque module efface ce qu’il affiche.
  @protected
  @mustCallSuper
  void clearDisplay() {
    reading = null;
    alerts.clear();
  }
}
