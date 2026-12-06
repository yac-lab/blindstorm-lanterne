import 'dart:convert';
import 'dart:typed_data';

// Masquage logiciel des capteurs de la Sonde (Vue Sonde USB-OTG uniquement).
// La Sonde garde le capteur alimenté et lu, mais n’en transmet plus rien au
// moteur de fusion (`src/main.cpp`) : piézo à 0, radar « aucune présence »
// sans lever `flags & 0x04`, IMU immobile. Tout est actif au démarrage de la
// Sonde ; aucun accusé n’est renvoyé et la Trame d’alerte reste inchangée.

/// Capteur masquable, avec son nom dans la commande `MUTE:<CAPTEUR>=1|0`.
enum ProbeSensor {
  piezo('PIEZO', 'Piézo'),
  radar('RADAR', 'Radar'),
  imu('IMU', 'IMU');

  const ProbeSensor(this.wire, this.label);

  /// Nom lu par la Sonde (`PIEZO`, `RADAR`, `IMU`).
  final String wire;

  /// Libellé de la puce.
  final String label;

  /// Libellé d’un capteur coupé volontairement (`Piézo coupé`).
  String get mutedLabel => '$label coupé';

  /// Ligne USB lue par la Sonde : `MUTE:PIEZO=1` (coupé) ou `=0` (actif) + LF.
  Uint8List command({required bool muted}) =>
      Uint8List.fromList(ascii.encode('MUTE:$wire=${muted ? 1 : 0}\n'));

  /// `PIEZO`, `piezo`, `Radar`… ; `null` si le capteur est inconnu.
  static ProbeSensor? parse(String name) {
    final key = name.trim().toUpperCase();
    for (final sensor in values) {
      if (sensor.wire == key) return sensor;
    }
    return null;
  }
}

/// Remet les trois capteurs actifs sur la Sonde (`MUTE:<CAPTEUR>=0` × 3).
Uint8List sensorsActiveCommand() => Uint8List.fromList([
  for (final sensor in ProbeSensor.values) ...sensor.command(muted: false),
]);
