import 'dart:math' as math;

import 'feed.dart' show Reading;

// Lissage d’affichage de la décision. La Sonde décide seule : nous ne changeons
// ni la fusion ni le contrat 24 octets, seulement la durée pendant laquelle un
// état reste lisible à l’écran. Dart pur : l’heure est toujours un paramètre et
// le résultat ne dépend pas de la fréquence d’appel.

/// Ce que l’opérateur lit en premier.
enum Verdict {
  /// Alerte confirmée par la Sonde : immédiate, puis maintenue 5 s.
  alert,

  /// Indice qui dure au moins 1 s, puis gardé 3 s.
  hint,

  /// Radar sans signal : aucune absence ne peut être conclue.
  radarLost,

  /// Sonde en mouvement ou IMU muette : aucune absence ne peut être conclue.
  moving,

  /// La Sonde mesure et ne détecte rien.
  clear,

  /// Aucune Trame récente, ou pas encore de conclusion.
  waiting,
}

/// Décision affichable à un instant donné.
class Decision {
  const Decision(
    this.verdict, {
    this.classification,
    this.age = Duration.zero,
    this.distanceCm,
    this.fault,
  });

  final Verdict verdict;

  /// Classe reçue avec l’alerte ou l’indice, `null` sinon.
  final String? classification;

  /// Âge de la dernière Trame qui fonde le verdict.
  final Duration age;

  /// Distance radar arrondie au demi-mètre, ou `null` sans mesure récente.
  final int? distanceCm;

  /// Défaut de mesure en cours ([Verdict.radarLost] ou [Verdict.moving]), même
  /// si une alerte ou un indice encore à l’écran passe devant lui.
  final Verdict? fault;

  /// Le verdict vient d’une Trame passée : l’écran le date (« vue il y a n s »).
  /// L’intervalle normal entre deux Trames ne compte pas.
  bool get held => age >= DecisionSmoother.freshFor;
}

/// Lisse les Trames d’alerte successives d’une Sonde.
class DecisionSmoother {
  static const alertHold = Duration(seconds: 5);
  static const hintDelay = Duration(seconds: 1);
  static const hintHold = Duration(seconds: 3);

  /// Mesures valides exigées avant de conclure de nouveau à une absence.
  static const recovery = Duration(seconds: 2);

  /// Au-delà, la Sonde est muette : plus rien n’est actuel.
  static const silence = Duration(seconds: 6);

  static const freshFor = Duration(seconds: 2);

  /// Un indice isolé que rien ne vient démentir : le battement de vie suivant
  /// (2 s) s’est perdu.
  static const _unanswered = Duration(milliseconds: 2500);
  static const _distanceHold = Duration(seconds: 3);
  static const _distanceStepCm = 50;
  static const _distanceSlackCm = 35;

  Reading? _current;
  DateTime? _currentAt;
  DateTime? _alertAt;
  DateTime? _hintAt;
  DateTime? _streakAt;
  bool _hintShown = false;
  final _alertClass = _SteadyClass();
  final _hintClass = _SteadyClass();
  Verdict? _fault;
  DateTime? _soundSince;
  bool _concluded = false;
  int? _distance;
  DateTime? _distanceAt;

  /// Oublie tout : source changée, liaison coupée ou Sonde restée muette.
  void reset() {
    _current = null;
    _currentAt = _alertAt = _hintAt = _streakAt = null;
    _hintShown = _concluded = false;
    _fault = null;
    _soundSince = null;
    _distance = null;
    _distanceAt = null;
  }

  /// Prend en compte une Trame reçue à l’instant [now].
  void add(Reading reading, DateTime now) {
    if (_silent(now)) reset();
    final shown = at(now).verdict;
    _hintShown = shown == Verdict.hint;
    _current = reading;
    _currentAt = now;
    switch (reading.state) {
      case 'confirmed':
        _alertAt = now;
        _streakAt ??= now;
        _alertClass.add(
          reading.classification,
          now,
          displayed: shown == Verdict.alert,
        );
      case 'suspect':
        _hintAt = now;
        _streakAt ??= now;
        _hintClass.add(reading.classification, now, displayed: _hintShown);
      default:
        _streakAt = null;
    }

    if (reading.radarLost || reading.imuStable == false) {
      _fault = reading.radarLost ? Verdict.radarLost : Verdict.moving;
      _soundSince = null;
    } else {
      _soundSince ??= now;
      if (reading.state == 'idle') _concluded = true;
    }

    final distance = reading.distance;
    if (reading.radarLost) {
      _distance = null;
    } else if (distance != null && distance > 0) {
      // 0 cm est un artefact de démarrage du LD2420 : ignoré.
      final previous = _distanceNow(now);
      if (previous == null || (distance - previous).abs() > _distanceSlackCm) {
        _distance = math.max(
          _distanceStepCm,
          (distance / _distanceStepCm).round() * _distanceStepCm,
        );
      }
      _distanceAt = now;
    }
  }

  /// Décision à afficher à l’instant [now], sans modifier l’état.
  Decision at(DateTime now) {
    final current = _current;
    final currentAt = _currentAt;
    if (current == null || currentAt == null || _silent(now)) {
      return const Decision(Verdict.waiting);
    }
    final distance = _distanceNow(now);
    final since = _soundSince;
    final fault = since == null || now.difference(since) < recovery
        ? _fault
        : null;

    final alertAt = _alertAt;
    if (alertAt != null) {
      final age = now.difference(alertAt);
      if (current.state == 'confirmed' || age <= alertHold) {
        return Decision(
          Verdict.alert,
          classification: _alertClass.shown,
          age: age,
          distanceCm: distance,
          fault: fault,
        );
      }
    }

    final hintAt = _hintAt;
    if (hintAt != null) {
      final age = now.difference(hintAt);
      final lasting =
          current.state == 'suspect' &&
          (currentAt.difference(_streakAt!) >= hintDelay || age >= _unanswered);
      if (lasting || (_hintShown && age <= hintHold)) {
        return Decision(
          Verdict.hint,
          classification: _hintClass.shown,
          age: age,
          distanceCm: distance,
          fault: fault,
        );
      }
    }

    return Decision(
      fault ?? (_concluded ? Verdict.clear : Verdict.waiting),
      age: now.difference(currentAt),
      distanceCm: distance,
      fault: fault,
    );
  }

  bool _silent(DateTime now) {
    final at = _currentAt;
    return at != null && now.difference(at) >= silence;
  }

  int? _distanceNow(DateTime now) {
    final at = _distanceAt;
    return at == null || now.difference(at) > _distanceHold ? null : _distance;
  }
}

/// Classe affichée : une autre ne la remplace que si elle dure 1 s. Une Trame
/// isolée ne fait donc pas basculer le texte pendant une alerte.
class _SteadyClass {
  String? shown;
  String? _other;
  DateTime? _otherAt;

  void add(String value, DateTime now, {required bool displayed}) {
    if (displayed && value != shown) {
      if (value != _other) {
        _other = value;
        _otherAt = now;
      }
      if (now.difference(_otherAt!) < DecisionSmoother.hintDelay) return;
    }
    shown = value;
    _other = null;
  }
}
