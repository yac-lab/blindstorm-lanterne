import 'package:flutter/foundation.dart';

import '../alert_frame.dart';
import '../sensor_mute.dart';
import 'feed_base.dart';

/// Masquage logiciel des capteurs (Vue Sonde USB-OTG).
mixin SensorMuting on FeedBase {
  /// Capteurs de la Sonde coupés par l’opérateur (Vue Sonde USB-OTG). Vide :
  /// tous actifs, comme la Sonde à son démarrage. Remis à vide à chaque
  /// ouverture ou fermeture du port.
  final Set<ProbeSensor> mutedSensors = {};

  /// Retour d’une écriture `MUTE:` en échec (message ambre).
  String? sensorMuteStatus;

  final Set<ProbeSensor> _sensorMutePending = {};

  /// Un `MUTE:…=1` est parti sans remise à zéro confirmée depuis : la Sonde,
  /// restée alimentée, peut encore masquer un capteur.
  bool _sensorMuteDirty = false;

  /// Compte les `MUTE:…=1` tentés : une remise à zéro achevée après un
  /// nouveau masquage ne le déclare pas levé.
  int _sensorMuteSerial = 0;

  /// Décodeur du port USB ouvert : chaque ouverture en crée un nouveau.
  AlertFrameStream get probeDecoder;

  /// Interrupteurs « Capteurs actifs » proposés : Vue Sonde USB-OTG seulement
  /// (jamais en Démo ni via la Station).
  bool get sensorMuteAvailable => probeSelected;
  bool get canSetSensorMute => probeSelected && probeOpen;
  bool isSensorMuted(ProbeSensor sensor) => mutedSensors.contains(sensor);
  bool isSensorMutePending(ProbeSensor sensor) =>
      _sensorMutePending.contains(sensor);

  @protected
  bool get sensorMuteDirty => _sensorMuteDirty;

  /// Coupe (`muted`) ou réactive un capteur de la Sonde (`PIEZO`, `RADAR`,
  /// `IMU`) : écrit `MUTE:<CAPTEUR>=1|0` + LF sur le port USB-OTG ouvert. La
  /// Sonde garde le capteur alimenté et lu ; seule sa contribution à la
  /// fusion est neutralisée. Vrai si l’écriture USB a réussi (la Sonde ne
  /// renvoie aucun accusé).
  Future<bool> setSensorMute(String sensor, bool muted) async {
    final target = ProbeSensor.parse(sensor);
    if (target == null ||
        !probeSupported ||
        _sensorMutePending.contains(target)) {
      return false;
    }
    if (!canSetSensorMute) {
      sensorMuteStatus = 'Port USB fermé · capteurs inchangés.';
      notifyListeners();
      return false;
    }
    final port = probeDecoder; // identifie le port ouvert à cet instant
    _sensorMutePending.add(target);
    sensorMuteStatus = null;
    if (muted) {
      _sensorMuteDirty = true; // par prudence : la ligne a pu partir
      _sensorMuteSerial++;
    }
    notifyListeners();
    var sent = false;
    String? failure;
    try {
      await probeLink.write(target.command(muted: muted));
      sent = true;
    } on Object catch (error) {
      failure = 'Échec de l’écriture USB : ${errorReason(error)}';
    }
    if (disposed) return false;
    // Port fermé ou rouvert pendant l’écriture : interrupteurs déjà remis à
    // « tous actifs », rien à reporter.
    if (identical(port, probeDecoder) && probeOpen) {
      _sensorMutePending.remove(target);
      if (sent && muted) {
        mutedSensors.add(target);
      } else if (sent) {
        mutedSensors.remove(target);
      } else {
        sensorMuteStatus = failure;
      }
    }
    notifyListeners();
    return sent;
  }

  @protected
  void resetSensorMutes() {
    mutedSensors.clear();
    _sensorMutePending.clear();
    sensorMuteStatus = null;
  }

  /// Remet les trois capteurs actifs sur la Sonde (`MUTE:…=0` × 3, une
  /// seule écriture). En échec, nouvel essai à la prochaine ouverture ou
  /// fermeture du port.
  @protected
  Future<void> restoreSensors() async {
    final serial = _sensorMuteSerial;
    try {
      await probeLink.write(sensorsActiveCommand());
      if (serial == _sensorMuteSerial) _sensorMuteDirty = false;
    } on Object catch (error) {
      if (disposed || !probeOpen) return;
      sensorMuteStatus =
          'Remise en service des capteurs non confirmée : ${errorReason(error)}';
      notifyListeners();
    }
  }
}
