import '../alert_frame.dart';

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

  bool get radarLost => ((flags ?? 0) & alertFlagRadarLost) != 0;
  bool? get imuStable =>
      flags == null ? null : (flags! & alertFlagImuStable) != 0;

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
