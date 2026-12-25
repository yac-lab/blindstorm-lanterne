import 'dart:async';

import 'package:flutter/foundation.dart';

import '../alert_episodes.dart';
import '../alert_frame.dart';
import '../operator_message.dart';
import '../platform/probe_link.dart';
import '../rf_scan.dart';
import 'feed_base.dart';
import 'models.dart';
import 'operator_channel.dart';
import 'rf_scan_session.dart';
import 'sensor_muting.dart';
import 'voice_queue.dart';

/// Source « Sonde USB-OTG » (APK Android) : choix du port, lecture des Trames
/// d’alerte et reprise après un débranchement.
mixin ProbeSource
    on FeedBase, VoiceQueue, RfScanSession, OperatorChannel, SensorMuting {
  bool probeBusy = false;
  List<ProbeDevice> probeDevices = const [];

  /// Diagnostic USB : octets reçus, première `seq` du port et reculs
  /// seq/uptime (redémarrage ou désordre possible de la Sonde).
  int probeBytes = 0;
  int? probeFirstSeq;
  int probeRegressions = 0;
  bool probeContinuity = false;

  ProbeUsbStream _usb = ProbeUsbStream();
  AlertFrameV2? _lastFrame;
  AlertFrameV2? _baselineFrame;
  AlertEpisodes _episodes = AlertEpisodes();

  @override
  AlertFrameStream get probeDecoder => _usb.alerts;

  @protected
  void bindProbeLink() => probeLink
    ..onBytes = _receiveProbe
    ..onClosed = _probeClosed
    ..onDeviceEvent = _probeDeviceEvent;

  /// Recherche les périphériques USB. Avec [connect], ouvre la Sonde si elle
  /// est la seule candidate (branchement « prêt à l’emploi »).
  Future<void> refreshProbes({bool connect = false}) async {
    if (!probeSupported) return;
    try {
      final devices = await probeLink.devices();
      if (disposed) return;
      probeDevices = devices;
      final espressif = devices.where((device) => device.espressif).toList();
      final candidates = espressif.isEmpty ? devices : espressif;
      if (connect && candidates.length == 1 && !probeOpen && !probeBusy) {
        await connectProbe(candidates.single);
        return;
      }
    } on Object catch (error) {
      if (disposed) return;
      message = 'Recherche USB impossible : ${errorReason(error)}';
    }
    notifyListeners();
  }

  /// Choisit la Sonde USB comme source : ouverture immédiate si elle est
  /// branchée, sinon dès son branchement.
  Future<void> selectProbe() async {
    if (!probeSupported) return;
    _selectProbe();
    message = null;
    notifyListeners();
    await refreshProbes(connect: true);
  }

  /// Ouvre la Sonde en USB-OTG : 115200 bauds 8N1, DTR/RTS bas.
  Future<void> connectProbe(ProbeDevice device) async {
    if (!probeSupported || probeBusy) return;
    _selectProbe();
    probeBusy = true;
    probeOpen = false;
    message = 'Ouverture USB… Acceptez l’autorisation Android.';
    notifyListeners();
    try {
      await probeLink.open(device);
      if (disposed) {
        unawaited(probeLink.close());
        return;
      }
      if (!probeSelected) {
        // L’opérateur a choisi une autre source pendant l’autorisation.
        unawaited(probeLink.close());
      } else {
        // La dernière trame du port précédent sert de référence de continuité.
        _baselineFrame = _lastFrame ?? _baselineFrame;
        _usb = ProbeUsbStream();
        _lastFrame = null;
        probeBytes = 0;
        probeFirstSeq = null;
        probeContinuity = false;
        probeOpen = true;
        message = null;
        // Interrupteurs remis à « tous actifs » ; la Sonde aussi si un
        // masquage a pu lui survivre (port fermé alors qu’elle restait
        // alimentée).
        resetSensorMutes();
        if (sensorMuteDirty) unawaited(restoreSensors());
      }
    } on Object catch (error) {
      if (disposed) return;
      if (probeSelected) {
        message = 'Connexion USB impossible : ${errorReason(error)}';
      }
    } finally {
      probeBusy = false;
    }
    if (!disposed) notifyListeners();
  }

  /// Ferme le port sans quitter la source USB (contrôle de réouverture).
  Future<void> disconnectProbe() async {
    if (!probeOpen) return;
    probeOpen = false;
    resetSensorMutes();
    reading = null;
    message = 'Port USB fermé. Rouvrez-le pour reprendre la lecture.';
    notifyListeners();
    // La Sonde continue d’émettre en LoRa : nous ne la laissons pas masquée.
    if (sensorMuteDirty) await restoreSensors();
    await probeLink.close();
  }

  void _selectProbe() {
    if (probeSelected) return;
    leaveSource();
    probeSelected = true;
  }

  void _receiveProbe(Uint8List bytes) {
    if (disposed || !probeOpen) return;
    probeBytes += bytes.length;
    // Les messages du QG (FE 4E) sont extraits avant le décodage 24 octets.
    for (final event in _usb.feed(bytes)) {
      if (event is DownlinkFrame) {
        receiveDownlink(event);
        continue;
      }
      if (event is RfScanFrame) {
        receiveRfScan(RfScanResult.fromFrame(event, clock()));
        continue;
      }
      final frame = event as AlertFrameV2;
      final previous = _lastFrame ?? _baselineFrame;
      if (previous != null && previous.nodeId == frame.nodeId) {
        probeContinuity = true;
        if (hasFrameRegression(previous, frame)) probeRegressions++;
      }
      _lastFrame = frame;
      probeFirstSeq ??= frame.seq;
      final current = Reading.fromFrame(frame);
      reading = current;
      final now = clock();
      final due = _episodes.update(
        nodeId: frame.nodeId,
        state: current.state,
        classification: current.classification,
        nowMs: now.millisecondsSinceEpoch,
        audible: captures != null, // textes des annonces chargés
      );
      if (due.alert case final id?) addAlert(id, current, now);
      if (due.voice case final id?) announce(id, current);
      // Un même bloc USB peut contenir plusieurs Trames : chacune compte pour
      // la surveillance de la liaison et le lissage de l’affichage.
      notifyListeners();
    }
    notifyListeners();
  }

  void _probeClosed(String reason) {
    if (disposed || !probeSelected) return;
    probeOpen = false;
    resetSensorMutes();
    // Nous n’affichons jamais une mesure figée comme actuelle ; alertes et
    // annonce restent consultables.
    reading = null;
    message = '$reason Rebranchez-la : la lecture reprend automatiquement.';
    notifyListeners();
    unawaited(refreshProbes());
  }

  void _probeDeviceEvent(ProbeDevice device, {required bool attached}) {
    if (disposed) return;
    final resume = attached && !probeOpen && !stationActive;
    unawaited(refreshProbes(connect: resume));
  }

  @override
  @protected
  void leaveSource() {
    final usb = probeSelected;
    probeSelected = false;
    probeOpen = false;
    resetSensorMutes();
    super.leaveSource();
    if (usb) unawaited(probeLink.close().catchError((Object _) {}));
  }

  @override
  @protected
  void clearDisplay() {
    super.clearDisplay();
    _episodes = AlertEpisodes();
  }

  @override
  void dispose() {
    probeLink.dispose();
    super.dispose();
  }
}
