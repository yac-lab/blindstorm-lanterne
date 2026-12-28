import 'package:flutter/material.dart';

import 'feed.dart';
import 'operator_message.dart';
import 'operator_panel.dart';
import 'tactical.dart';

/// Bandeau d’une nouvelle consigne du QG, reçue par la Sonde en USB-OTG.
///
/// Il se pose sur la barre et la ligne d’état, au-dessus des deux vues et des
/// panneaux ouverts : rien ne se déplace, et la décision reste visible. Il se
/// ferme du doigt (bouton ou glissement) ou seul, après un délai ; la consigne
/// reste dans la messagerie.
class OrderBanner extends StatelessWidget {
  const OrderBanner({required this.feed, super.key});
  final BlindStormFeed feed;

  /// Hauteur de la barre et de la ligne d’état d’un téléphone : une consigne
  /// courte ne laisse pas la ligne d’état à moitié cachée.
  static const _minHeight = 90.0;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: feed,
    builder: (context, _) {
      final count = feed.newOrders;
      if (count == 0) return const SizedBox.shrink();
      final order = feed.operatorMessages.first;
      final still = MediaQuery.disableAnimationsOf(context);
      return SafeArea(
        child: Align(
          alignment: Alignment.topCenter,
          child: TweenAnimationBuilder<double>(
            // Une nouvelle consigne descend à son tour, même texte ou non.
            key: ValueKey(order),
            tween: Tween(begin: still ? 1 : 0, end: 1),
            duration: const Duration(milliseconds: 220),
            curve: Curves.easeOutCubic,
            builder: (context, shown, child) => FractionalTranslation(
              translation: Offset(0, shown - 1),
              child: child,
            ),
            child: Padding(
              padding: const EdgeInsets.all(8),
              child: ConstrainedBox(
                constraints: const BoxConstraints(
                  minHeight: _minHeight,
                  maxWidth: 560,
                ),
                child: Dismissible(
                  key: ValueKey(order),
                  resizeDuration: null,
                  onDismissed: (_) => feed.dismissOrders(),
                  child: _card(order, count),
                ),
              ),
            ),
          ),
        ),
      );
    },
  );

  Widget _card(OperatorMessage order, int count) {
    final title = count > 1
        ? '$count nouvelles consignes du QG'
        : 'Nouvelle consigne du QG';
    return Material(
      color: Color.alphaBlend(qgColor.withValues(alpha: .16), panel),
      shape: RoundedRectangleBorder(
        side: const BorderSide(color: qgColor),
        borderRadius: BorderRadius.circular(8),
      ),
      child: Padding(
        padding: const EdgeInsets.fromLTRB(14, 10, 4, 10),
        child: Row(
          children: [
            Expanded(
              child: Semantics(
                container: true,
                liveRegion: true,
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Row(
                      children: [
                        const Icon(
                          Icons.mark_chat_unread_outlined,
                          color: qgColor,
                          size: 16,
                        ),
                        const SizedBox(width: 6),
                        Expanded(
                          child: Text(
                            '$title · ${clockTime(order.time)}',
                            style: const TextStyle(
                              color: qgColor,
                              fontSize: 12,
                              fontWeight: FontWeight.w600,
                            ),
                          ),
                        ),
                      ],
                    ),
                    const SizedBox(height: 4),
                    Text(
                      order.text,
                      style: const TextStyle(
                        color: ink,
                        fontSize: 18,
                        fontWeight: FontWeight.w700,
                      ),
                    ),
                  ],
                ),
              ),
            ),
            IconButton(
              tooltip: 'Fermer la consigne',
              onPressed: feed.dismissOrders,
              icon: const Icon(Icons.close),
            ),
          ],
        ),
      ),
    );
  }
}
