import 'package:flutter/material.dart';

import 'feed.dart';
import 'operator_message.dart';
import 'tactical.dart';

/// Couleur du sens QG → Sonde : distincte du cyan des messages terrain, jamais
/// le rouge (réservé aux alertes confirmées) ni l’ambre (avertissements).
const qgColor = emerald;

/// Mention honnête d’un envoi QG → Sonde : la Station n’a aucune preuve de
/// réception radio.
const qgDeliveryNote = 'Transmis à la Passerelle · sans AR radio';

/// Étiquette compacte du sens d’un message (`QG › SONDE`, `SONDE › QG`) : la
/// flèche « → » manque à la police embarquée.
class DirectionTag extends StatelessWidget {
  const DirectionTag(this.label, {required this.color, super.key});
  final String label;
  final Color color;

  @override
  Widget build(BuildContext context) => Container(
    padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
    decoration: BoxDecoration(
      color: color.withValues(alpha: .14),
      border: Border.all(color: color.withValues(alpha: .7)),
      borderRadius: BorderRadius.circular(4),
    ),
    child: Text(
      label,
      style: TextStyle(
        color: color,
        fontSize: 11,
        fontWeight: FontWeight.w700,
        letterSpacing: .6,
      ),
    ),
  );
}

/// Ligne de retour d’envoi (succès ou échec), annoncée aux lecteurs d’écran.
class _SendStatus extends StatelessWidget {
  const _SendStatus(this.text, {required this.failed, required this.okColor});
  final String text;
  final bool failed;
  final Color okColor;

  @override
  Widget build(BuildContext context) => Semantics(
    liveRegion: true,
    child: Row(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Icon(
          failed ? Icons.error_outline : Icons.check_circle_outline,
          color: failed ? amber : okColor,
          size: 16,
        ),
        const SizedBox(width: 8),
        Expanded(
          child: Text(text, style: TextStyle(color: failed ? amber : okColor)),
        ),
      ],
    ),
  );
}

/// Champ court borné à 48 octets UTF-8 (compteur `n/48`) et bouton d’envoi ;
/// empilés sur un écran étroit pour que la saisie reste lisible.
class _ComposeField extends StatelessWidget {
  const _ComposeField({
    required this.fieldKey,
    required this.controller,
    required this.label,
    required this.enabled,
    required this.ready,
    required this.buttonLabel,
    required this.color,
    required this.onSend,
  });

  final Key fieldKey;
  final TextEditingController controller;
  final String label;
  final bool enabled;
  final bool ready;
  final String buttonLabel;
  final Color color;
  final void Function(String text) onSend;

  @override
  Widget build(BuildContext context) {
    final field = TextField(
      key: fieldKey,
      controller: controller,
      enabled: enabled,
      textInputAction: TextInputAction.send,
      inputFormatters: const [
        Utf8LengthLimitingFormatter(operatorTextMaxBytes),
      ],
      onSubmitted: (value) {
        if (ready) onSend(value);
      },
      buildCounter:
          (context, {required currentLength, required isFocused, maxLength}) =>
              Text(
                '${utf8Length(controller.text)}/$operatorTextMaxBytes',
                style: const TextStyle(color: muted, fontSize: 11),
              ),
      decoration: InputDecoration(labelText: label),
    );
    final button = FilledButton.icon(
      onPressed: ready ? () => onSend(controller.text) : null,
      style: FilledButton.styleFrom(
        minimumSize: const Size(48, 48),
        backgroundColor: color,
        foregroundColor: background,
      ),
      icon: const Icon(Icons.send, size: 18),
      label: Text(buttonLabel),
    );
    return LayoutBuilder(
      builder: (context, constraints) => constraints.maxWidth < 440
          ? Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [field, const SizedBox(height: 8), button],
            )
          : Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Expanded(child: field),
                const SizedBox(width: 8),
                button,
              ],
            ),
    );
  }
}

// -----------------------------------------------------------------------------
// Vue Sonde (APK USB-OTG)
// -----------------------------------------------------------------------------

/// Vue Sonde (APK USB-OTG) : consignes reçues du QG et message court au QG,
/// relayé par la Sonde en LoRa.
class OperatorComposer extends StatefulWidget {
  const OperatorComposer({required this.feed, super.key});
  final BlindStormFeed feed;

  /// Consignes du QG visibles dans la carte.
  static const threadCount = 3;

  @override
  State<OperatorComposer> createState() => _OperatorComposerState();
}

class _OperatorComposerState extends State<OperatorComposer> {
  final _text = TextEditingController();

  BlindStormFeed get feed => widget.feed;

  Future<void> _send(String text, {bool clear = false}) async {
    final sent = await feed.sendOperatorMessage(text);
    if (sent && clear && mounted) _text.clear();
  }

  @override
  void dispose() {
    _text.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final ready = feed.canSendOperatorMessage;
    final closed = !feed.probeOpen;
    final status = closed
        ? 'Port USB fermé · ouvrez la Sonde pour transmettre.'
        : feed.rfScanActive
        ? 'Balayage RF en cours · LoRa en veille, envoi possible après le bilan.'
        : feed.operatorSending
        ? 'Écriture USB en cours…'
        : feed.operatorStatus;
    final failed =
        closed ||
        feed.rfScanActive ||
        (!feed.operatorSending && feed.operatorFailed);
    final orders = feed.operatorMessages
        .where((message) => message.fromQg)
        .take(OperatorComposer.threadCount)
        .toList();
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const Row(
            children: [
              Icon(Icons.forum_outlined, color: cyan, size: 20),
              SizedBox(width: 10),
              Expanded(child: SectionTitle('Message au QG (LoRa)')),
            ],
          ),
          const SizedBox(height: 6),
          const Text(
            'La Sonde émet le message deux fois en LoRa 915 MHz, sans accusé de réception radio.',
            style: TextStyle(color: muted, fontSize: 12),
          ),
          const SizedBox(height: 12),
          if (orders.isEmpty)
            const Text(
              'Aucune consigne du QG · écoute LoRa active.',
              style: TextStyle(color: muted, fontSize: 12),
            )
          else
            for (final (index, order) in orders.indexed)
              Padding(
                padding: EdgeInsets.only(top: index == 0 ? 0 : 8),
                child: _QgOrderRow(message: order, latest: index == 0),
              ),
          const SizedBox(height: 14),
          Wrap(
            spacing: 8,
            runSpacing: 8,
            children: [
              for (final text in quickOperatorMessages)
                OutlinedButton(
                  onPressed: ready ? () => _send(text) : null,
                  child: Text(text),
                ),
            ],
          ),
          const SizedBox(height: 14),
          _ComposeField(
            fieldKey: const ValueKey('operator-text'),
            controller: _text,
            label: 'Message court',
            enabled: !closed,
            ready: ready,
            buttonLabel: feed.operatorCoolingDown ? 'Patientez' : 'Envoyer',
            color: cyan,
            onSend: (text) => _send(text, clear: true),
          ),
          if (status != null) ...[
            const SizedBox(height: 6),
            _SendStatus(status, failed: failed, okColor: cyan),
          ],
        ],
      ),
    );
  }
}

/// Consigne du QG reçue par la Sonde : badge `QG` bien visible, heure de
/// lecture USB, texte.
class _QgOrderRow extends StatelessWidget {
  const _QgOrderRow({required this.message, required this.latest});
  final OperatorMessage message;
  final bool latest;

  @override
  Widget build(BuildContext context) => Semantics(
    liveRegion: latest,
    child: Container(
      padding: const EdgeInsets.fromLTRB(10, 8, 10, 8),
      decoration: BoxDecoration(
        color: latest ? qgColor.withValues(alpha: .08) : null,
        border: Border(
          left: BorderSide(
            color: latest ? qgColor : qgColor.withValues(alpha: .4),
            width: 3,
          ),
        ),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Wrap(
            spacing: 8,
            runSpacing: 4,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: [
              const DirectionTag('QG', color: qgColor),
              Text(
                clockTime(message.time),
                style: TextStyle(
                  color: latest ? qgColor : muted,
                  fontSize: 12,
                  fontWeight: latest ? FontWeight.w600 : FontWeight.w400,
                ),
              ),
            ],
          ),
          const SizedBox(height: 4),
          Text(
            message.text,
            style: TextStyle(
              color: latest ? ink : ink.withValues(alpha: .8),
              fontSize: latest ? 17 : 15,
              fontWeight: latest ? FontWeight.w600 : FontWeight.w400,
            ),
          ),
        ],
      ),
    ),
  );
}

// -----------------------------------------------------------------------------
// Vue Station (QG)
// -----------------------------------------------------------------------------

/// Vue Station (QG) : fil LoRa bidirectionnel (Sonde → QG reçus en direct,
/// QG → Sonde transmis à la Passerelle) et bloc d’envoi vers la Sonde.
class FieldMessagesPanel extends StatefulWidget {
  const FieldMessagesPanel({required this.feed, super.key});
  final BlindStormFeed feed;

  /// Messages visibles sans dépliage.
  static const compactCount = 5;

  @override
  State<FieldMessagesPanel> createState() => _FieldMessagesPanelState();
}

class _FieldMessagesPanelState extends State<FieldMessagesPanel> {
  bool _expanded = false;

  @override
  Widget build(BuildContext context) {
    final feed = widget.feed;
    // Du plus récent au plus ancien (20 au plus).
    final messages = feed.operatorMessages;
    final received = messages.where((message) => !message.fromQg).length;
    final shown = _expanded
        ? messages
        : messages.take(FieldMessagesPanel.compactCount).toList();
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              const Icon(Icons.forum_outlined, color: cyan, size: 20),
              const SizedBox(width: 10),
              const Expanded(child: SectionTitle('Messages terrain (LoRa)')),
              StatusBadge(
                '$received REÇU${received > 1 ? 'S' : ''}',
                color: received == 0 ? muted : cyan,
              ),
            ],
          ),
          const SizedBox(height: 6),
          const Text(
            'Sonde › QG relayés par la Passerelle, QG › Sonde émis par la Passerelle · 20 derniers',
            style: TextStyle(color: muted, fontSize: 12),
          ),
          if (feed.canComposeToProbe) ...[
            const SizedBox(height: 14),
            _StationComposer(feed: feed),
          ],
          if (messages.isEmpty)
            Padding(
              padding: const EdgeInsets.only(top: 14),
              child: Text(
                feed.stationSerialConnected
                    ? 'Aucun message terrain reçu · écoute LoRa active.'
                    : 'Aucun message terrain reçu · liaison coupée.',
                style: const TextStyle(color: muted),
              ),
            ),
          for (final (index, message) in shown.indexed) ...[
            const Divider(height: 22, color: border),
            _MessageRow(message: message, latest: index == 0),
          ],
          if (messages.length > FieldMessagesPanel.compactCount)
            Align(
              alignment: Alignment.centerLeft,
              child: TextButton(
                // Aligné sur la liste, zone tactile de 48 px conservée.
                style: TextButton.styleFrom(
                  padding: EdgeInsets.zero,
                  minimumSize: const Size(48, 48),
                ),
                onPressed: () => setState(() => _expanded = !_expanded),
                child: Text(
                  _expanded
                      ? 'Réduire la liste'
                      : 'Afficher les ${messages.length} messages',
                ),
              ),
            ),
        ],
      ),
    );
  }
}

/// Bloc compact d’envoi QG → Sonde (Station en Série uniquement).
class _StationComposer extends StatefulWidget {
  const _StationComposer({required this.feed});
  final BlindStormFeed feed;

  @override
  State<_StationComposer> createState() => _StationComposerState();
}

class _StationComposerState extends State<_StationComposer> {
  final _text = TextEditingController();

  BlindStormFeed get feed => widget.feed;

  void _send(String text, {bool clear = false}) {
    if (feed.sendToProbe(text) && clear) _text.clear();
  }

  @override
  void dispose() {
    _text.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final ready = feed.canSendToProbe;
    final offline = !feed.stationSerialConnected;
    final status = !feed.stationActive
        ? 'Station injoignable · envoi impossible.'
        : offline
        ? 'Passerelle déconnectée · envoi impossible.'
        : feed.rfScanActive
        ? 'Balayage RF en cours · la Sonde n’écoute pas la LoRa.'
        : feed.operatorStatus;
    return Container(
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        border: Border.all(color: qgColor.withValues(alpha: .35)),
        borderRadius: BorderRadius.circular(6),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const Wrap(
            spacing: 8,
            runSpacing: 4,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: [
              DirectionTag('QG › SONDE', color: qgColor),
              Text(
                'Consigne envoyée deux fois en LoRa par la Passerelle.',
                style: TextStyle(color: muted, fontSize: 12),
              ),
            ],
          ),
          const SizedBox(height: 10),
          Wrap(
            spacing: 8,
            runSpacing: 8,
            children: [
              for (final text in quickStationMessages)
                OutlinedButton(
                  onPressed: ready ? () => _send(text) : null,
                  child: Text(text),
                ),
            ],
          ),
          const SizedBox(height: 12),
          _ComposeField(
            fieldKey: const ValueKey('station-text'),
            controller: _text,
            label: 'Consigne courte',
            enabled: !offline,
            ready: ready,
            buttonLabel: feed.operatorCoolingDown
                ? 'Patientez'
                : 'Envoyer à la Sonde',
            color: qgColor,
            onSend: (text) => _send(text, clear: true),
          ),
          if (status != null) ...[
            const SizedBox(height: 6),
            _SendStatus(
              status,
              failed: offline || feed.rfScanActive || feed.operatorFailed,
              okColor: qgColor,
            ),
          ],
        ],
      ),
    );
  }
}

class _MessageRow extends StatelessWidget {
  const _MessageRow({required this.message, required this.latest});
  final OperatorMessage message;
  final bool latest;

  @override
  Widget build(BuildContext context) {
    final fromQg = message.fromQg;
    final color = fromQg ? qgColor : cyan;
    final rssi = message.rssi;
    final snr = message.snr;
    final target = message.nodeId == 0
        ? 'Toutes les Sondes'
        : 'Sonde ${message.nodeId}';
    return Semantics(
      liveRegion: latest,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Wrap(
            spacing: 12,
            runSpacing: 4,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: [
              DirectionTag(fromQg ? 'QG › SONDE' : 'SONDE › QG', color: color),
              Text(
                fromQg
                    ? '${clockTime(message.time)} · $target'
                    : '${clockTime(message.time)} · Sonde ${message.nodeId}',
                style: TextStyle(
                  color: latest ? color : muted,
                  fontSize: 12,
                  fontWeight: latest ? FontWeight.w600 : FontWeight.w400,
                ),
              ),
              if (fromQg)
                const Text(
                  qgDeliveryNote,
                  style: TextStyle(color: muted, fontSize: 12),
                )
              else if (rssi != null)
                Text(
                  'RSSI ${rssi.toString().replaceFirst('-', '−')} dBm'
                  '${snr == null ? '' : ' · SNR ${decimal(snr, 1).replaceFirst('-', '−')} dB'}',
                  style: const TextStyle(color: muted, fontSize: 12),
                ),
            ],
          ),
          const SizedBox(height: 4),
          Text(
            message.text,
            style: TextStyle(
              color: latest ? ink : ink.withValues(alpha: .8),
              fontSize: latest ? 17 : 15,
              fontWeight: latest ? FontWeight.w600 : FontWeight.w400,
            ),
          ),
        ],
      ),
    );
  }
}
