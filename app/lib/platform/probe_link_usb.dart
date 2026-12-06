import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:usb_serial/usb_serial.dart';

import 'probe_link.dart';

ProbeLink createProbeLink() => UsbProbeLink();

/// Sonde en USB-OTG via `usb_serial` 0.6.0. Version figée : la 0.5.2 levait
/// DTR/RTS à l’ouverture, ce qui peut redémarrer l’ESP32-S3.
class UsbProbeLink extends ProbeLink {
  final Map<int?, UsbDevice> _devices = {};
  UsbPort? _port;
  int? _deviceId;
  StreamSubscription<Uint8List>? _input;
  StreamSubscription<UsbEvent>? _events;

  @override
  bool get supported =>
      !kIsWeb && defaultTargetPlatform == TargetPlatform.android;

  void _watch() {
    if (_events != null) return;
    _events = UsbSerial.usbEventStream?.listen(
      _onUsbEvent,
      onError: (Object _) {},
    );
  }

  void _onUsbEvent(UsbEvent event) {
    final device = event.device;
    if (device == null) return;
    final attached = event.event == UsbEvent.ACTION_USB_ATTACHED;
    if (!attached && device.deviceId != null && device.deviceId == _deviceId) {
      unawaited(_lost('Sonde débranchée.'));
    }
    onDeviceEvent?.call(_describe(device), attached: attached);
  }

  static ProbeDevice _describe(UsbDevice device) => ProbeDevice(
    id: device.deviceId,
    name: device.productName ?? device.manufacturerName ?? 'Périphérique USB',
    vid: device.vid,
    pid: device.pid,
  );

  @override
  Future<List<ProbeDevice>> devices() async {
    _watch();
    final found = await UsbSerial.listDevices();
    _devices
      ..clear()
      ..addEntries(found.map((device) => MapEntry(device.deviceId, device)));
    return [for (final device in found) _describe(device)];
  }

  @override
  Future<void> open(ProbeDevice device) async {
    _watch();
    await _release();
    final usb = _devices[device.id];
    if (usb == null) throw StateError('Périphérique USB introuvable');
    final port = await usb.create();
    if (port == null) throw StateError('Port USB indisponible');
    _port = port;
    _deviceId = device.id;
    try {
      // usb_serial 0.6.0 mémorise ces réglages avant l’ouverture native :
      // DTR/RTS restent bas pour ne pas redémarrer la Sonde.
      await port.setDTR(false);
      await port.setRTS(false);
      await port.setFlowControl(UsbPort.FLOW_CONTROL_OFF);
      await port.setPortParameters(
        ProbeLink.baudRate,
        UsbPort.DATABITS_8,
        UsbPort.STOPBITS_1,
        UsbPort.PARITY_NONE,
      );
      if (!await port.open()) {
        throw StateError('Port indisponible ou autorisation refusée');
      }
      final input = port.inputStream;
      if (input == null) throw StateError('Flux USB absent');
      _input = input.listen(
        (bytes) => onBytes?.call(bytes),
        onError: (Object error) =>
            unawaited(_lost('Lecture USB interrompue : $error')),
        onDone: () => unawaited(_lost('Flux USB fermé.')),
      );
    } on Object {
      await _release();
      rethrow;
    }
  }

  Future<void> _lost(String reason) async {
    if (_port == null) return;
    await _release();
    onClosed?.call(reason);
  }

  Future<void> _release() async {
    final input = _input;
    final port = _port;
    _input = null;
    _port = null;
    _deviceId = null;
    try {
      await input?.cancel();
    } finally {
      try {
        await port?.close();
      } on Object {
        // Port déjà fermé côté Android (débranchement).
      }
    }
  }

  @override
  Future<void> close() => _release();

  @override
  Future<void> write(Uint8List bytes) async {
    final port = _port;
    if (port == null) throw StateError('Port USB fermé');
    await port.write(bytes);
  }

  @override
  void dispose() {
    onBytes = null;
    onClosed = null;
    onDeviceEvent = null;
    unawaited(_events?.cancel());
    _events = null;
    unawaited(_release().catchError((Object _) {}));
  }
}
