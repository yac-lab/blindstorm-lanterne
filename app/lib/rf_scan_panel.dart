import 'dart:async';

import 'package:flutter/material.dart';

import 'feed.dart';
import 'rf_scan.dart';
import 'tactical.dart';

String _clock(DateTime time) {
  final local = time.toLocal();
  String two(int value) => value.toString().padLeft(2, '0');
  return '${two(local.hour)}:${two(local.minute)}:${two(local.second)}';
}

/// Badge mis en valeur des appareils très proches (RSSI ≥ −68 dBm). Le signe
/// « ≥ » est absent de NotoSans : nous l’écrivons en toutes lettres.
const rfCloseLabel = 'Proches (−68 dBm et plus)';

/// Carte « Balayage RF (BLE + Wi-Fi) » : Vue Sonde USB-OTG et Station en
/// Série (QG). Deux commandes en un geste, progression, bilan lisible
/// (appareils BLE, clients Wi-Fi, points d’accès séparés) et historique.
class RfScanPanel extends StatefulWidget {
  const RfScanPanel({required this.feed, super.key});
  final BlindStormFeed feed;

  @override
  State<RfScanPanel> createState() => _RfScanPanelState();
}

class _RfScanPanelState extends State<RfScanPanel> {
  Timer? _ticker;

  BlindStormFeed get feed => widget.feed;

  /// Rafraîchit compte à rebours et délai anti-rafale (2 fois par seconde).
  void _syncTicker() {
    final live =
        feed.rfScanPhase == RfScanPhase.scanning ||
        feed.rfScanPhase == RfScanPhase.cooldown;
    if (live && _ticker == null) {
      _ticker = Timer.periodic(const Duration(milliseconds: 500), (_) {
        if (mounted) setState(() {});
      });
    } else if (!live && _ticker != null) {
      _ticker!.cancel();
      _ticker = null;
    }
  }

  @override
  void dispose() {
    _ticker?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    _syncTicker();
    final phase = feed.rfScanPhase;
    final ready = feed.canTriggerRfScan;
    final latest = feed.rfScans.isEmpty ? null : feed.rfScans.first;
    final older = feed.rfScans.skip(1).toList();
    final (badge, badgeColor) = switch (phase) {
      RfScanPhase.scanning => ('EN COURS', cyan),
      RfScanPhase.cooldown => ('PAUSE', muted),
      RfScanPhase.error => ('ÉCHEC', amber),
      RfScanPhase.idle => (
        feed.rfScanAvailable ? 'PRÊT' : 'INDISPONIBLE',
        feed.rfScanAvailable ? emerald : muted,
      ),
    };
    return Surface(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              const Icon(Icons.wifi_tethering, color: cyan, size: 20),
              const SizedBox(width: 10),
              const Expanded(child: SectionTitle('Balayage RF (BLE + Wi-Fi)')),
              StatusBadge(badge, color: badgeColor),
            ],
          ),
          const SizedBox(height: 6),
          Text(
            feed.probeSelected
                ? 'Écoute passive 2,4 GHz par la Sonde : BLE puis Wi-Fi, jamais en même temps. Aucune adresse MAC conservée ni transmise.'
                : 'Commande relayée en LoRa par la Passerelle : BLE puis Wi-Fi sur la Sonde. Aucune adresse MAC conservée ni transmise.',
            style: const TextStyle(color: muted, fontSize: 12),
          ),
          if (feed.rfScanAvailable) ...[
            const SizedBox(height: 14),
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: [
                FilledButton.icon(
                  key: const ValueKey('rf-scan-fast'),
                  onPressed: ready
                      ? () => feed.triggerRfScan(RfScanMode.fast)
                      : null,
                  style: FilledButton.styleFrom(
                    minimumSize: const Size(48, 48),
                    backgroundColor: cyan,
                    foregroundColor: background,
                  ),
                  icon: const Icon(Icons.radar, size: 18),
                  label: Text(RfScanMode.fast.label),
                ),
                OutlinedButton.icon(
                  key: const ValueKey('rf-scan-full'),
                  onPressed: ready
                      ? () => feed.triggerRfScan(RfScanMode.full)
                      : null,
                  style: OutlinedButton.styleFrom(
                    minimumSize: const Size(48, 48),
                  ),
                  icon: const Icon(Icons.travel_explore, size: 18),
                  label: Text(RfScanMode.full.label),
                ),
              ],
            ),
            ..._progress(),
          ],
          if (latest == null)
            const Padding(
              padding: EdgeInsets.only(top: 14),
              child: Text(
                'Aucun bilan RF reçu.',
                style: TextStyle(color: muted),
              ),
            )
          else ...[
            const SizedBox(height: 16),
            RfScanSummary(result: latest),
          ],
          if (older.isNotEmpty) ...[
            const SizedBox(height: 8),
            ExpansionTile(
              key: const ValueKey('rf-scan-history'),
              tilePadding: EdgeInsets.zero,
              childrenPadding: EdgeInsets.zero,
              title: Text(
                'Bilans précédents (${older.length})',
                style: const TextStyle(fontSize: 14),
              ),
              subtitle: const Text(
                'Comparer plusieurs mesures dans la même zone',
                style: TextStyle(color: muted, fontSize: 12),
              ),
              children: [
                for (final result in older) ...[
                  const Divider(height: 18, color: border),
                  _HistoryRow(result: result),
                ],
              ],
            ),
          ],
        ],
      ),
    );
  }

  List<Widget> _progress() {
    final phase = feed.rfScanPhase;
    final status = feed.rfScanStatus;
    if (phase == RfScanPhase.scanning) {
      final left = feed.rfScanRemaining;
      return [
        const SizedBox(height: 12),
        ExcludeSemantics(
          child: LinearProgressIndicator(
            value: feed.rfScanProgress,
            color: cyan,
            backgroundColor: border,
            minHeight: 3,
          ),
        ),
        const SizedBox(height: 8),
        Semantics(
          liveRegion: true,
          child: Text(
            'Balayage RF en cours · capteurs en veille…'
            '${left == null ? '' : ' · ~${(left.inMilliseconds / 1000).ceil()} s'}',
            style: const TextStyle(color: cyan),
          ),
        ),
        if (feed.rfScanViaQg && status != null) ...[
          const SizedBox(height: 4),
          Text(status, style: const TextStyle(color: muted, fontSize: 12)),
        ],
      ];
    }
    if (phase == RfScanPhase.cooldown) {
      final left = feed.rfScanCooldownLeft;
      return [
        const SizedBox(height: 8),
        Text(
          'Nouveau balayage possible dans ${left == null ? 10 : (left.inMilliseconds / 1000).ceil()} s',
          style: const TextStyle(color: muted, fontSize: 12),
        ),
      ];
    }
    if (phase == RfScanPhase.error && status != null) {
      return [
        const SizedBox(height: 10),
        Semantics(
          liveRegion: true,
          child: Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              const Icon(Icons.error_outline, color: amber, size: 16),
              const SizedBox(width: 8),
              Expanded(
                child: Text(status, style: const TextStyle(color: amber)),
              ),
            ],
          ),
        ),
      ];
    }
    if (!feed.canTriggerRfScan) {
      return [
        const SizedBox(height: 8),
        Text(
          feed.probeSelected
              ? 'Port USB fermé · ouvrez la Sonde pour lancer un balayage.'
              : 'Passerelle déconnectée · balayage impossible.',
          style: const TextStyle(color: amber, fontSize: 12),
        ),
      ];
    }
    return const [];
  }
}

/// Dernier bilan : appareils (BLE, clients Wi-Fi), infrastructure séparée,
/// métadonnées et avertissements.
class RfScanSummary extends StatelessWidget {
  const RfScanSummary({required this.result, super.key});
  final RfScanResult result;

  @override
  Widget build(BuildContext context) {
    final r = result;
    final tiles = [
      _CountTile(
        title: 'BLE',
        caption: 'Appareils Bluetooth',
        icon: Icons.bluetooth_searching,
        available: r.bleOk,
        count: r.bleCount,
        close: r.bleCloseCount,
        maxRssi: r.bleMaxRssi,
      ),
      _CountTile(
        title: 'Wi-Fi (clients)',
        caption: 'Téléphones et terminaux',
        icon: Icons.smartphone,
        available: r.wifiOk,
        count: r.wifiClients,
        close: r.wifiCloseClients,
        maxRssi: r.wifiMaxRssi,
      ),
    ];
    final infra = _InfraTile(available: r.wifiOk, aps: r.wifiAps);
    return Semantics(
      container: true,
      liveRegion: true,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Wrap(
            spacing: 12,
            runSpacing: 4,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: [
              Text(
                'Dernier bilan · ${_clock(r.time)}',
                style: const TextStyle(
                  color: cyan,
                  fontSize: 12,
                  fontWeight: FontWeight.w600,
                ),
              ),
              Text(
                '${r.channelsLabel} · ${r.durationS} s · Origine ${r.origin.label} · Sonde ${r.nodeId}',
                style: const TextStyle(color: muted, fontSize: 12),
              ),
              if (r.rssi != null)
                Text(
                  'LoRa ${formatDbm(r.rssi)}',
                  style: const TextStyle(color: muted, fontSize: 12),
                ),
            ],
          ),
          if (r.degraded) ...[
            const SizedBox(height: 10),
            _Warning(
              [
                if (!r.wifiOk) 'Wi-Fi indisponible · bilan BLE seul',
                if (!r.bleOk) 'BLE indisponible',
                if (r.partial) 'Balayage interrompu · résultat partiel',
              ].join(' · '),
            ),
          ],
          const SizedBox(height: 12),
          const Text(
            'Téléphones / appareils détectés',
            style: TextStyle(fontSize: 13, fontWeight: FontWeight.w600),
          ),
          const SizedBox(height: 8),
          LayoutBuilder(
            builder: (context, constraints) => constraints.maxWidth < 560
                ? Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      tiles[0],
                      const SizedBox(height: 8),
                      tiles[1],
                      const SizedBox(height: 8),
                      infra,
                    ],
                  )
                : IntrinsicHeight(
                    child: Row(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        Expanded(child: tiles[0]),
                        const SizedBox(width: 8),
                        Expanded(child: tiles[1]),
                        const SizedBox(width: 8),
                        Expanded(child: infra),
                      ],
                    ),
                  ),
          ),
          const SizedBox(height: 10),
          const Text(
            'Indicateur probabiliste : un téléphone peut changer d’adresse (plusieurs comptes) ou rester muet (aucun compte). Jamais une preuve de présence humaine.',
            style: TextStyle(color: muted, fontSize: 12, height: 1.5),
          ),
        ],
      ),
    );
  }
}

class _CountTile extends StatelessWidget {
  const _CountTile({
    required this.title,
    required this.caption,
    required this.icon,
    required this.available,
    required this.count,
    required this.close,
    required this.maxRssi,
  });

  final String title;
  final String caption;
  final IconData icon;
  final bool available;
  final int count;
  final int close;
  final int? maxRssi;

  @override
  Widget build(BuildContext context) => Container(
    padding: const EdgeInsets.all(12),
    decoration: BoxDecoration(
      border: Border.all(
        color: close > 0 ? cyan.withValues(alpha: .6) : border,
      ),
      borderRadius: BorderRadius.circular(6),
    ),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Row(
          children: [
            Icon(icon, color: available ? cyan : muted, size: 18),
            const SizedBox(width: 8),
            Expanded(
              child: Text(
                title,
                style: const TextStyle(fontWeight: FontWeight.w600),
              ),
            ),
          ],
        ),
        Text(caption, style: const TextStyle(color: muted, fontSize: 11)),
        const SizedBox(height: 8),
        Text(
          available ? '$count' : '—',
          style: const TextStyle(fontSize: 28, fontWeight: FontWeight.w700),
        ),
        const SizedBox(height: 6),
        if (available && close > 0)
          Container(
            padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
            decoration: BoxDecoration(
              color: cyan.withValues(alpha: .16),
              border: Border.all(color: cyan),
              borderRadius: BorderRadius.circular(4),
            ),
            child: Text(
              '$rfCloseLabel · $close',
              style: const TextStyle(
                color: cyan,
                fontSize: 12,
                fontWeight: FontWeight.w700,
              ),
            ),
          )
        else
          Text(
            available ? 'Aucun appareil proche' : 'Non mesuré',
            style: const TextStyle(color: muted, fontSize: 12),
          ),
        const SizedBox(height: 6),
        Text(
          'Signal max · ${available ? formatDbm(maxRssi) : '—'}',
          style: const TextStyle(color: muted, fontSize: 12),
        ),
      ],
    ),
  );
}

class _InfraTile extends StatelessWidget {
  const _InfraTile({required this.available, required this.aps});
  final bool available;
  final int aps;

  @override
  Widget build(BuildContext context) => Container(
    padding: const EdgeInsets.all(12),
    decoration: BoxDecoration(
      color: background,
      border: Border.all(color: border),
      borderRadius: BorderRadius.circular(6),
    ),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        const Row(
          children: [
            Icon(Icons.router_outlined, color: muted, size: 18),
            SizedBox(width: 8),
            Expanded(
              child: Text(
                'Points d’accès / Hotspots',
                style: TextStyle(fontWeight: FontWeight.w600),
              ),
            ),
          ],
        ),
        const Text(
          'Infrastructure · jamais comptée comme appareil',
          style: TextStyle(color: muted, fontSize: 11),
        ),
        const SizedBox(height: 8),
        Text(
          available ? '$aps' : '—',
          style: const TextStyle(fontSize: 28, fontWeight: FontWeight.w700),
        ),
      ],
    ),
  );
}

class _Warning extends StatelessWidget {
  const _Warning(this.text);
  final String text;

  @override
  Widget build(BuildContext context) => Row(
    crossAxisAlignment: CrossAxisAlignment.start,
    children: [
      const Icon(Icons.warning_amber_rounded, color: amber, size: 16),
      const SizedBox(width: 8),
      Expanded(
        child: Text(text, style: const TextStyle(color: amber)),
      ),
    ],
  );
}

class _HistoryRow extends StatelessWidget {
  const _HistoryRow({required this.result});
  final RfScanResult result;

  @override
  Widget build(BuildContext context) {
    final r = result;
    String count(int total, int close) =>
        close > 0 ? '$total (proches $close)' : '$total';
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Wrap(
          spacing: 10,
          runSpacing: 2,
          children: [
            Text(
              _clock(r.time),
              style: const TextStyle(fontWeight: FontWeight.w600),
            ),
            Text(
              '${r.channelsLabel} · ${r.durationS} s · ${r.origin.label}',
              style: const TextStyle(color: muted, fontSize: 12),
            ),
            if (r.degraded)
              const Text(
                'incomplet',
                style: TextStyle(color: amber, fontSize: 12),
              ),
          ],
        ),
        const SizedBox(height: 2),
        Text(
          'BLE ${r.bleOk ? count(r.bleCount, r.bleCloseCount) : '—'}'
          ' · Wi-Fi ${r.wifiOk ? count(r.wifiClients, r.wifiCloseClients) : '—'}'
          ' · AP ${r.wifiOk ? r.wifiAps : '—'}',
        ),
      ],
    );
  }
}
