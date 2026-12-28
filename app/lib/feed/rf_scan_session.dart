import 'dart:async';

import 'package:flutter/foundation.dart';

import '../rf_scan.dart';
import 'feed_base.dart';

/// Balayage RF passif (BLE + Wi-Fi 2,4 GHz). Il se lance depuis le téléphone
/// branché à la Sonde : demande, attente du bilan, délai anti-rafale. Le QG
/// reçoit les mêmes bilans, sans pouvoir en demander.
mixin RfScanSession on FeedBase {
  /// Bilans de balayage RF conservés (même capacité que la reprise Station).
  static const rfScanHistoryMax = 10;

  /// Délai anti-rafale de la Sonde après un balayage (`kRfScanCooldownMs`).
  static const rfScanCooldown = Duration(seconds: 10);

  /// Même fenêtre que la déduplication Station des bilans (`RF_SCAN_DEDUP_SECONDS`).
  static const rfScanDedupWindow = Duration(seconds: 20);

  /// Attente d’un bilan au-delà de la durée estimée.
  static const rfScanUsbMargin = Duration(seconds: 15);

  /// Bilans de balayage RF passif, du plus récent au plus ancien (10 au plus).
  final List<RfScanResult> rfScans = [];

  /// Balayage lancé d’ici ; toujours au repos côté QG.
  RfScanPhase rfScanPhase = RfScanPhase.idle;
  RfScanMode? rfScanMode;
  DateTime? rfScanStartedAt;

  /// Fin du délai anti-rafale après un bilan.
  DateTime? rfScanCooldownUntil;

  /// Raison de l’échec de la dernière demande.
  String? rfScanStatus;

  Timer? _rfScanTimeout;
  Timer? _rfScanCooldownTimer;

  /// Balayage RF proposé : Sonde USB-OTG seulement.
  bool get rfScanAvailable => probeSelected;
  bool get rfScanActive => rfScanPhase == RfScanPhase.scanning;
  bool get canTriggerRfScan =>
      rfScanAvailable &&
      probeOpen &&
      (rfScanPhase == RfScanPhase.idle || rfScanPhase == RfScanPhase.error);

  /// Temps restant estimé du balayage en cours (jamais négatif).
  Duration? get rfScanRemaining {
    final start = rfScanStartedAt;
    final mode = rfScanMode;
    if (!rfScanActive || start == null || mode == null) return null;
    final left = mode.estimate - clock().difference(start);
    return left.isNegative ? Duration.zero : left;
  }

  /// Avancement estimé 0..1 du balayage en cours.
  double? get rfScanProgress {
    final left = rfScanRemaining;
    final mode = rfScanMode;
    if (left == null || mode == null) return null;
    return (1 - left.inMilliseconds / mode.estimate.inMilliseconds).clamp(0, 1);
  }

  /// Délai anti-rafale restant après un bilan.
  Duration? get rfScanCooldownLeft {
    final until = rfScanCooldownUntil;
    if (rfScanPhase != RfScanPhase.cooldown || until == null) return null;
    final left = until.difference(clock());
    return left.isNegative ? Duration.zero : left;
  }

  /// Lance un balayage RF : `SCAN_RF:FAST|FULL` + LF sur l’USB-OTG. Le bilan
  /// `FE 4F` arrive ~12 s (rapide) ou ~20 s (complet) plus tard. Vrai si la
  /// demande est partie.
  Future<bool> triggerRfScan(RfScanMode mode) async {
    if (!canTriggerRfScan) {
      if (rfScanAvailable &&
          rfScanPhase != RfScanPhase.scanning &&
          rfScanPhase != RfScanPhase.cooldown) {
        _failRfScan('Port USB fermé · balayage non lancé.');
      }
      return false;
    }
    _startRfScan(mode);
    notifyListeners();
    try {
      await probeLink.write(mode.command);
    } on Object catch (error) {
      if (disposed) return false;
      _failRfScan('Échec de l’écriture USB : ${errorReason(error)}');
      return false;
    }
    return true;
  }

  void _startRfScan(RfScanMode mode) {
    _rfScanCooldownTimer?.cancel();
    _rfScanTimeout?.cancel();
    rfScanPhase = RfScanPhase.scanning;
    rfScanMode = mode;
    rfScanStartedAt = clock();
    rfScanCooldownUntil = null;
    rfScanStatus = null;
    _rfScanTimeout = Timer(mode.estimate + rfScanUsbMargin, () {
      if (disposed || rfScanPhase != RfScanPhase.scanning) return;
      _failRfScan(
        'Aucun bilan reçu de la Sonde · balayage refusé (10 s entre deux balayages) ou firmware non compatible.',
      );
    });
  }

  void _failRfScan(String status) {
    _rfScanTimeout?.cancel();
    rfScanPhase = RfScanPhase.error;
    rfScanStatus = status;
    if (!disposed) notifyListeners();
  }

  /// Bilan reçu (USB-OTG ou Station) : historique dédupliqué (même Sonde,
  /// même `scan_seq` à moins de 20 s). En USB-OTG, il termine le balayage en
  /// cours et ouvre le délai anti-rafale, aligné sur celui de la Sonde.
  @protected
  void receiveRfScan(RfScanResult result) {
    final duplicate = rfScans.any(
      (known) =>
          known.nodeId == result.nodeId &&
          known.scanSeq == result.scanSeq &&
          known.time.difference(result.time).abs() < rfScanDedupWindow,
    );
    if (duplicate) return;
    rfScans.insert(0, result);
    if (rfScans.length > rfScanHistoryMax) rfScans.removeLast();
    if (!rfScanAvailable) return;
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    rfScanPhase = RfScanPhase.cooldown;
    rfScanStatus = null;
    rfScanCooldownUntil = clock().add(rfScanCooldown);
    _rfScanCooldownTimer = Timer(rfScanCooldown, () {
      if (disposed || rfScanPhase != RfScanPhase.cooldown) return;
      rfScanPhase = RfScanPhase.idle;
      rfScanCooldownUntil = null;
      notifyListeners();
    });
  }

  @override
  @protected
  void clearDisplay() {
    super.clearDisplay();
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    rfScans.clear();
    rfScanPhase = RfScanPhase.idle;
    rfScanMode = null;
    rfScanStartedAt = null;
    rfScanCooldownUntil = null;
    rfScanStatus = null;
  }

  @override
  void dispose() {
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    super.dispose();
  }
}
