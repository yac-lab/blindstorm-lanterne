import 'package:flutter/foundation.dart';

// Choix à la compilation : `usb_serial` n’entre jamais dans le build Web.
import 'probe_link_usb.dart'
    if (dart.library.js_interop) 'probe_link_web.dart'
    as platform;

/// Liaison USB-OTG propre à la plateforme (Android uniquement).
ProbeLink createProbeLink() => platform.createProbeLink();

/// Périphérique USB détecté par le téléphone.
@immutable
class ProbeDevice {
  const ProbeDevice({required this.id, required this.name, this.vid, this.pid});

  /// Identifiant Android, valable jusqu’au débranchement.
  final int? id;
  final String name;
  final int? vid;
  final int? pid;

  /// USB natif de l’ESP32-S3 (Espressif, VID 0x303A) : la Sonde Heltec V4.
  bool get espressif => vid == 0x303a;

  String get usbId => '${_hex(vid)}:${_hex(pid)}';

  static String _hex(int? value) =>
      value == null ? '????' : value.toRadixString(16).padLeft(4, '0');
}

/// Liaison Série USB-OTG avec la Sonde, qui recopie ses Trames d’alerte
/// (24 octets, sans séparateur), les messages du QG (`FE 4E`) et ses bilans
/// de balayage RF (`FE 4F`, 16 octets) sur son port USB.
abstract class ProbeLink {
  static const baudRate = 115200;

  /// Faux dans le navigateur : la lecture USB n’existe que dans l’APK Android.
  bool get supported;

  /// Octets bruts reçus de la Sonde.
  void Function(Uint8List bytes)? onBytes;

  /// Fermeture subie : débranchement, erreur ou fin du flux.
  void Function(String reason)? onClosed;

  /// Branchement ou débranchement d’un périphérique USB.
  void Function(ProbeDevice device, {required bool attached})? onDeviceEvent;

  Future<List<ProbeDevice>> devices();

  /// Ouvre la Sonde en 115200 bauds 8N1, DTR/RTS bas. Échoue si l’autorisation
  /// Android est refusée ou si le port est indisponible.
  Future<void> open(ProbeDevice device);

  Future<void> close();

  /// Écrit des octets vers la Sonde (ligne `MSG:<texte>` ou
  /// `SCAN_RF:FAST|FULL` + LF). Échoue si le port est fermé ou si la
  /// plateforme n’a pas d’USB-OTG.
  Future<void> write(Uint8List bytes) =>
      Future.error(UnsupportedError('Écriture USB indisponible'));

  void dispose();
}
