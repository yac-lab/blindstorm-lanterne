import 'dart:async';
import 'dart:convert';

import 'package:flutter/foundation.dart';

import '../rf_scan.dart';
import 'feed_base.dart';

/// Balayage RF passif à la demande (BLE + Wi-Fi 2,4 GHz) : demande, attente du
/// bilan, délai anti-rafale et historique.
mixin RfScanSession on FeedBase {
  /// Bilans de balayage RF conservés (même capacité que la reprise Station).
  static const rfScanHistoryMax = 10;

  /// Délai anti-rafale de la Sonde après un balayage (`kRfScanCooldownMs`).
  static const rfScanCooldown = Duration(seconds: 10);

  /// Même fenêtre que la déduplication Station des bilans (`RF_SCAN_DEDUP_SECONDS`).
  static const rfScanDedupWindow = Duration(seconds: 5);

  /// Attente d’un bilan au-delà de la durée estimée : USB-OTG direct, puis
  /// QG (commande LoRa sans accusé de réception, 2 émissions, tour de parole).
  static const rfScanUsbMargin = Duration(seconds: 15);
  static const rfScanQgMargin = Duration(seconds: 25);

  /// Bilans de balayage RF passif, du plus récent au plus ancien (10 au plus).
  final List<RfScanResult> rfScans = [];

  /// Balayage en cours : demandé ici (USB-OTG ou QG) ou annoncé par la Station.
  RfScanPhase rfScanPhase = RfScanPhase.idle;
  RfScanMode? rfScanMode;
  DateTime? rfScanStartedAt;

  /// Fin du délai anti-rafale après un bilan.
  DateTime? rfScanCooldownUntil;

  /// Retour de la dernière demande (QG : « Commande transmise… », erreurs).
  String? rfScanStatus;

  /// Demande partie par la Station (QG) : aucune preuve de réception radio.
  bool rfScanViaQg = false;

  Timer? _rfScanTimeout;
  Timer? _rfScanCooldownTimer;

  /// Balayage RF proposé : Sonde USB-OTG ou Station en Série (jamais en Démo
  /// ni en rejeu de scénario, où aucune Sonde n’écoute).
  bool get rfScanAvailable => serialMode;
  bool get rfScanActive => rfScanPhase == RfScanPhase.scanning;
  bool get canTriggerRfScan =>
      rfScanAvailable &&
      (rfScanPhase == RfScanPhase.idle || rfScanPhase == RfScanPhase.error) &&
      (probeSelected ? probeOpen : stationActive && stationSerialConnected);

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

  /// Lance un balayage RF : `SCAN_RF:FAST|FULL` + LF sur l’USB-OTG (Vue Sonde)
  /// ou `trigger_rf_scan` vers la Station (QG), qui le transmet à la
  /// Passerelle puis en LoRa (trame `FE 50`, sans accusé de réception radio).
  /// Le bilan `FE 4F` arrive ~12 s (rapide) ou ~20 s (complet) plus tard.
  /// Vrai si la demande est partie.
  Future<bool> triggerRfScan(RfScanMode mode) async {
    if (!canTriggerRfScan) {
      if (rfScanAvailable &&
          rfScanPhase != RfScanPhase.scanning &&
          rfScanPhase != RfScanPhase.cooldown) {
        failRfScan(
          probeSelected
              ? 'Port USB fermé · balayage non lancé.'
              : 'Passerelle déconnectée · balayage non lancé.',
        );
      }
      return false;
    }
    if (probeSelected) {
      _startRfScan(mode, viaQg: false);
      notifyListeners();
      try {
        await probeLink.write(mode.command);
      } on Object catch (error) {
        if (disposed) return false;
        failRfScan('Échec de l’écriture USB : ${errorReason(error)}');
        return false;
      }
      return true;
    }
    stationSocket!.sink.add(
      jsonEncode({'type': 'trigger_rf_scan', 'mode': mode.wire}),
    );
    _startRfScan(mode, viaQg: true);
    rfScanStatus = 'Envoi à la Station…';
    notifyListeners();
    return true;
  }

  void _startRfScan(RfScanMode mode, {required bool viaQg}) {
    _rfScanCooldownTimer?.cancel();
    _rfScanTimeout?.cancel();
    rfScanPhase = RfScanPhase.scanning;
    rfScanMode = mode;
    rfScanStartedAt = clock();
    rfScanCooldownUntil = null;
    rfScanViaQg = viaQg;
    rfScanStatus = null;
    _rfScanTimeout = Timer(
      mode.estimate + (viaQg ? rfScanQgMargin : rfScanUsbMargin),
      () {
        if (disposed || rfScanPhase != RfScanPhase.scanning) return;
        failRfScan(
          viaQg
              ? 'Aucun bilan reçu · commande LoRa sans accusé de réception (Sonde hors de portée ou occupée).'
              : 'Aucun bilan reçu de la Sonde · balayage refusé (10 s entre deux balayages) ou firmware non compatible.',
        );
      },
    );
  }

  /// La Station a écrit `SCAN_RF:…` sur l’USB de la Passerelle (diffusé à tous
  /// les clients du QG).
  @protected
  void rfScanRequested(RfScanMode? mode) {
    if (mode == null) return;
    if (rfScanPhase != RfScanPhase.scanning) _startRfScan(mode, viaQg: true);
    rfScanStatus = 'Commande transmise à la Passerelle · sans AR radio';
  }

  @protected
  void failRfScan(String status) {
    _rfScanTimeout?.cancel();
    rfScanPhase = RfScanPhase.error;
    rfScanStatus = status;
    if (!disposed) notifyListeners();
  }

  /// Bilan reçu (USB-OTG ou Station) : historique dédupliqué (même Sonde,
  /// même `scan_seq` à moins de 5 s), fin du balayage en cours et délai
  /// anti-rafale aligné sur celui de la Sonde.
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
    final age = clock().difference(result.time);
    if (age >= rfScanCooldown) return; // reprise d’état : bilan ancien
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    rfScanPhase = RfScanPhase.cooldown;
    rfScanStatus = null;
    final left = age.isNegative ? rfScanCooldown : rfScanCooldown - age;
    rfScanCooldownUntil = clock().add(left);
    _rfScanCooldownTimer = Timer(left, () {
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
    rfScanViaQg = false;
  }

  @override
  void dispose() {
    _rfScanTimeout?.cancel();
    _rfScanCooldownTimer?.cancel();
    super.dispose();
  }
}
