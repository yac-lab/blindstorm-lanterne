import 'probe_link.dart';

ProbeLink createProbeLink() => UnsupportedProbeLink();

/// Le navigateur n’accède pas à l’USB de la Sonde : la Station Web lit la
/// Passerelle. Ce module tient `usb_serial` hors du build Web.
class UnsupportedProbeLink extends ProbeLink {
  @override
  bool get supported => false;

  @override
  Future<List<ProbeDevice>> devices() async => const [];

  @override
  Future<void> open(ProbeDevice device) =>
      Future.error(UnsupportedError('USB-OTG indisponible dans le navigateur'));

  @override
  Future<void> close() async {}

  @override
  void dispose() {}
}
