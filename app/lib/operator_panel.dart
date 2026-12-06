import 'package:flutter/material.dart';

import 'feed.dart';
import 'operator_message.dart';
import 'tactical.dart';

String _clock(DateTime time) {
  final local = time.toLocal();
  String two(int value) => value.toString().padLeft(2, '0');
  return '${two(local.hour)}:${two(local.minute)}:${two(local.second)}';
}

/// Vue Sonde (APK USB-OTG) : message court au QG, relayé par la Sonde en LoRa.
class OperatorComposer extends StatefulWidget {
  const OperatorComposer({required this.feed, super.key});
  final BlindStormFeed feed;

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
        : feed.operatorSending
        ? 'Écriture USB en cours…'
        : feed.operatorStatus;
    final failed = closed || (!feed.operatorSending && feed.operatorFailed);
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
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Expanded(
                child: TextField(
                  key: const ValueKey('operator-text'),
                  controller: _text,
                  enabled: !closed,
                  textInputAction: TextInputAction.send,
                  inputFormatters: const [
                    Utf8LengthLimitingFormatter(operatorTextMaxBytes),
                  ],
                  onSubmitted: (value) {
                    if (feed.canSendOperatorMessage) {
                      _send(value, clear: true);
                    }
                  },
                  buildCounter:
                      (
                        context, {
                        required currentLength,
                        required isFocused,
                        maxLength,
                      }) => Text(
                        '${utf8Length(_text.text)}/$operatorTextMaxBytes',
                        style: const TextStyle(color: muted, fontSize: 11),
                      ),
                  decoration: const InputDecoration(labelText: 'Message court'),
                ),
              ),
              const SizedBox(width: 8),
              FilledButton.icon(
                onPressed: ready ? () => _send(_text.text, clear: true) : null,
                style: FilledButton.styleFrom(
                  minimumSize: const Size(48, 48),
                  backgroundColor: cyan,
                  foregroundColor: background,
                ),
                icon: const Icon(Icons.send, size: 18),
                label: Text(feed.operatorCoolingDown ? 'Patientez' : 'Envoyer'),
              ),
            ],
          ),
          if (status != null) ...[
            const SizedBox(height: 6),
            Semantics(
              liveRegion: true,
              child: Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Icon(
                    failed ? Icons.error_outline : Icons.check_circle_outline,
                    color: failed ? amber : cyan,
                    size: 16,
                  ),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Text(
                      status,
                      style: TextStyle(color: failed ? amber : cyan),
                    ),
                  ),
                ],
              ),
            ),
          ],
        ],
      ),
    );
  }
}

/// Vue Station (QG) : messages terrain reçus en direct par LoRa.
class FieldMessagesPanel extends StatefulWidget {
  const FieldMessagesPanel({required this.messages, super.key});

  /// Du plus récent au plus ancien (20 au plus).
  final List<OperatorMessage> messages;

  /// Messages visibles sans dépliage.
  static const compactCount = 5;

  @override
  State<FieldMessagesPanel> createState() => _FieldMessagesPanelState();
}

class _FieldMessagesPanelState extends State<FieldMessagesPanel> {
  bool _expanded = false;

  @override
  Widget build(BuildContext context) {
    final messages = widget.messages;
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
                '${messages.length} REÇU${messages.length > 1 ? 'S' : ''}',
                color: messages.isEmpty ? muted : cyan,
              ),
            ],
          ),
          const SizedBox(height: 6),
          const Text(
            'Saisis par un secouriste sur la Sonde, relayés par la Passerelle · 20 derniers',
            style: TextStyle(color: muted, fontSize: 12),
          ),
          if (messages.isEmpty)
            const Padding(
              padding: EdgeInsets.only(top: 14),
              child: Text(
                'Aucun message terrain reçu · écoute LoRa active.',
                style: TextStyle(color: muted),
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

class _MessageRow extends StatelessWidget {
  const _MessageRow({required this.message, required this.latest});
  final OperatorMessage message;
  final bool latest;

  @override
  Widget build(BuildContext context) {
    final rssi = message.rssi;
    final snr = message.snr;
    return Semantics(
      liveRegion: latest,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Wrap(
            spacing: 12,
            runSpacing: 2,
            children: [
              Text(
                '${_clock(message.time)} · Sonde ${message.nodeId}',
                style: TextStyle(
                  color: latest ? cyan : muted,
                  fontSize: 12,
                  fontWeight: latest ? FontWeight.w600 : FontWeight.w400,
                ),
              ),
              if (rssi != null)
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
