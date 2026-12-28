import 'dart:async';
import 'dart:convert';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import '../operator_message.dart';
import 'feed_base.dart';
import 'rf_scan_session.dart';

/// Messages tactiques LoRa : fil affiché, envois vers la Sonde ou le QG, délai
/// anti-rafale et bandeau d’une nouvelle consigne.
mixin OperatorChannel on FeedBase, RfScanSession {
  /// Messages terrain conservés (même capacité que la reprise d’état Station).
  static const operatorMessagesMax = 20;

  /// Délai anti-rafale entre deux messages envoyés (Sonde → QG ou QG → Sonde).
  static const operatorCooldown = Duration(seconds: 3);

  /// Même fenêtre que la déduplication de la Sonde (`kTacticalDedupMs`).
  static const downlinkDedupWindow = Duration(seconds: 5);

  /// Temps d’affichage du bandeau d’une consigne, si l’opérateur ne le ferme pas.
  static const orderBannerDelay = Duration(seconds: 15);

  /// Vibration d’une consigne : trois impulsions, une seule passerait pour le
  /// retour d’une touche.
  static const orderPulses = 3;
  static const orderPulseGap = Duration(milliseconds: 200);

  /// Fil des messages tactiques LoRa, du plus récent au plus ancien : les deux
  /// sens côté QG (Station en Série), les messages du QG côté Sonde (USB-OTG).
  final List<OperatorMessage> operatorMessages = [];

  /// Retour de la dernière transmission d’un message : vers la Sonde (USB-OTG)
  /// ou, côté QG, vers la Station puis la Passerelle.
  String? operatorStatus;
  bool operatorFailed = false;
  bool operatorSending = false;

  /// Consignes du QG reçues par la Sonde et pas encore fermées. La dernière, en
  /// tête du fil, est dans le bandeau ; toutes restent dans la messagerie.
  int newOrders = 0;

  Timer? _orderDelay;
  Timer? _orderPulse;
  bool _appShown = true;

  Timer? _operatorCooldown;
  final Map<int, DateTime> _downlinkSeen = {};
  bool _stationSendPending = false;

  bool get operatorCoolingDown => _operatorCooldown?.isActive ?? false;
  bool get canSendOperatorMessage =>
      probeOpen && !operatorSending && !operatorCoolingDown && !rfScanActive;

  /// Bloc d’envoi QG → Sonde : Station en Série uniquement (jamais en Démo ni
  /// en rejeu, où aucune Passerelle n’existe). Il reste visible, désactivé,
  /// pendant une coupure : une saisie en cours n’est pas perdue.
  bool get canComposeToProbe => serialMode && !probeSelected;
  bool get canSendToProbe =>
      canComposeToProbe &&
      stationActive &&
      stationSerialConnected &&
      !operatorCoolingDown &&
      !rfScanActive;

  /// Écrit `MSG:<texte>` + LF sur le port USB-OTG ouvert : la Sonde émet le
  /// message en LoRa (deux fois, sans accusé de réception radio). Vrai si
  /// l’écriture USB a réussi ; un délai de 3 s évite les rafales.
  Future<bool> sendOperatorMessage(String text) async {
    if (!probeSupported || operatorSending || operatorCoolingDown) return false;
    final clean = sanitizeOperatorText(text);
    if (clean.isEmpty || !probeOpen) {
      operatorStatus = clean.isEmpty
          ? 'Message vide · rien n’a été transmis.'
          : 'Port USB fermé · message non transmis.';
      operatorFailed = true;
      notifyListeners();
      return false;
    }
    operatorSending = true;
    operatorStatus = null;
    _operatorCooldown?.cancel();
    _operatorCooldown = Timer(operatorCooldown, () {
      if (!disposed) notifyListeners();
    });
    notifyListeners();
    String status;
    var sent = false;
    try {
      await probeLink.write(operatorCommand(clean));
      sent = true;
      status = 'Transmis à la Sonde · « $clean »';
    } on Object catch (error) {
      status = 'Échec de l’écriture USB : ${errorReason(error)}';
    }
    if (disposed) return false;
    operatorSending = false;
    operatorStatus = status;
    operatorFailed = !sent;
    notifyListeners();
    return sent;
  }

  /// QG (Station en Série) : demande à la Station d’écrire `MSG:<texte>` sur
  /// l’USB de la Passerelle, qui l’émet deux fois en LoRa vers la Sonde, sans
  /// accusé de réception radio. Vrai si la demande est partie ; un délai de 3 s
  /// évite les rafales.
  bool sendToProbe(String text) {
    if (!canComposeToProbe || operatorCoolingDown) return false;
    final clean = sanitizeOperatorText(text);
    final socket = stationSocket;
    if (clean.isEmpty || !stationSerialConnected || socket == null) {
      operatorStatus = clean.isEmpty
          ? 'Message vide · rien n’a été transmis.'
          : 'Passerelle déconnectée · message non transmis.';
      operatorFailed = true;
      notifyListeners();
      return false;
    }
    socket.sink.add(
      jsonEncode({'type': 'send_operator_message', 'text': clean}),
    );
    _stationSendPending = true;
    operatorStatus = 'Envoi à la Station…';
    operatorFailed = false;
    _operatorCooldown?.cancel();
    _operatorCooldown = Timer(operatorCooldown, () {
      if (!disposed) notifyListeners();
    });
    notifyListeners();
    return true;
  }

  /// Message tactique LoRa relayé par la Station en Série, dans les deux sens ;
  /// la reprise d’état les rejoue du plus ancien au plus récent.
  @protected
  void receiveOperatorMessage(OperatorMessage incoming) {
    if (!operatorMessages.any(incoming.sameAs)) {
      _addOperatorMessage(incoming);
    }
    if (incoming.fromQg && _stationSendPending) {
      // La Station a écrit la ligne sur l’USB de la Passerelle : rien
      // ne prouve encore la réception radio par la Sonde.
      _stationSendPending = false;
      operatorStatus = 'Transmis à la Passerelle · sans AR radio';
      operatorFailed = false;
    }
  }

  /// Message refusé par la Station, avec la raison qu’elle en donne.
  @protected
  void operatorMessageRefused(Object? reason) {
    _stationSendPending = false;
    operatorStatus =
        'Message non transmis${reason is String ? ' · $reason' : ''}.';
    operatorFailed = true;
  }

  /// Station perdue avant d’avoir répondu à un envoi.
  @protected
  void operatorMessageUnconfirmed() {
    if (_stationSendPending) {
      _stationSendPending = false;
      operatorStatus = 'Station injoignable · envoi non confirmé.';
      operatorFailed = true;
    }
  }

  /// Message du QG recopié par la Sonde : affiché une seule fois même si la
  /// Sonde le recopiait deux fois (même `msg_seq` en moins de 5 s).
  @protected
  void receiveDownlink(DownlinkFrame frame) {
    final now = clock();
    _downlinkSeen.removeWhere(
      (_, seen) => now.difference(seen) >= downlinkDedupWindow,
    );
    if (_downlinkSeen.containsKey(frame.msgSeq)) return;
    _downlinkSeen[frame.msgSeq] = now;
    _addOperatorMessage(OperatorMessage.fromDownlink(frame, now));
    newOrders++;
    _startOrderDelay();
    _vibrate();
  }

  /// Ferme le bandeau : bouton, glissement ou délai écoulé.
  void dismissOrders() {
    _clearOrders();
    notifyListeners();
  }

  /// Application affichée ou masquée (écran éteint, autre application). Le délai
  /// ne court qu’à l’écran : une consigne arrivée entre-temps attend le retour
  /// de l’opérateur.
  void setAppShown(bool shown) {
    _appShown = shown;
    _startOrderDelay();
  }

  void _clearOrders() {
    newOrders = 0;
    _orderDelay?.cancel();
    _orderPulse?.cancel();
  }

  void _startOrderDelay() {
    _orderDelay?.cancel();
    if (newOrders > 0 && _appShown) {
      _orderDelay = Timer(orderBannerDelay, dismissOrders);
    }
  }

  /// Retour tactile d’Android, sans plugin ni permission.
  void _vibrate() {
    unawaited(HapticFeedback.vibrate());
    _orderPulse?.cancel();
    _orderPulse = Timer.periodic(orderPulseGap, (timer) {
      unawaited(HapticFeedback.vibrate());
      if (timer.tick >= orderPulses - 1) timer.cancel();
    });
  }

  void _addOperatorMessage(OperatorMessage entry) {
    operatorMessages.insert(0, entry);
    if (operatorMessages.length > operatorMessagesMax) {
      operatorMessages.removeLast();
    }
  }

  @override
  @protected
  void clearDisplay() {
    super.clearDisplay();
    operatorMessages.clear();
    operatorStatus = null;
    operatorFailed = false;
    _stationSendPending = false;
    _downlinkSeen.clear();
    _clearOrders();
  }

  @override
  void dispose() {
    _operatorCooldown?.cancel();
    _clearOrders();
    super.dispose();
  }
}
