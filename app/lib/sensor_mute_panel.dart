import 'package:flutter/material.dart';

import 'feed.dart';
import 'sensor_mute.dart';
import 'tactical.dart';

/// Ligne « Capteurs actifs » (Vue Sonde USB-OTG uniquement) : trois puces
/// Piézo, Radar, IMU. Une puce coupée passe en ambre (« Piézo coupé ») pour
/// que l’opérateur sache que le silence est volontaire.
class SensorMutePanel extends StatelessWidget {
  const SensorMutePanel({required this.feed, super.key});
  final BlindStormFeed feed;

  static IconData _icon(ProbeSensor sensor) => switch (sensor) {
    ProbeSensor.piezo => Icons.vibration,
    ProbeSensor.radar => Icons.radar,
    ProbeSensor.imu => Icons.screen_rotation,
  };

  @override
  Widget build(BuildContext context) {
    final open = feed.canSetSensorMute;
    final cut = feed.mutedSensors.length;
    final (badge, badgeColor) = !open
        ? ('PORT FERMÉ', muted)
        : cut == 0
        ? ('TOUS ACTIFS', emerald)
        : (cut == 1 ? '1 COUPÉ' : '$cut COUPÉS', amber);
    final status = feed.sensorMuteStatus;
    final (help, helpColor) = status != null
        ? (status, amber)
        : !open
        ? ('Port USB fermé · ouvrez la Sonde pour régler les capteurs.', muted)
        : cut == 0
        ? ('Touchez un capteur pour le couper sans le débrancher.', muted)
        : (
            'Silence volontaire · ${cut == 1 ? 'capteur coupé' : 'capteurs coupés'} '
                'en logiciel sur la Sonde, alertes LoRa du QG comprises.',
            amber,
          );
    return Surface(
      edge: open && cut > 0 ? amber : null,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              const Icon(Icons.tune, color: cyan, size: 20),
              const SizedBox(width: 10),
              const Expanded(child: SectionTitle('Capteurs actifs')),
              StatusBadge(badge, color: badgeColor),
            ],
          ),
          const SizedBox(height: 12),
          Wrap(
            spacing: 8,
            runSpacing: 8,
            children: [
              for (final sensor in ProbeSensor.values)
                _chip(sensor, enabled: open),
            ],
          ),
          const SizedBox(height: 10),
          Text(help, style: TextStyle(color: helpColor, fontSize: 12)),
        ],
      ),
    );
  }

  Widget _chip(ProbeSensor sensor, {required bool enabled}) {
    final isMuted = feed.isSensorMuted(sensor);
    final pending = feed.isSensorMutePending(sensor);
    return Semantics(
      toggled: !isMuted,
      child: OutlinedButton.icon(
        key: ValueKey('sensor-mute-${sensor.name}'),
        onPressed: enabled && !pending
            ? () => feed.setSensorMute(sensor.wire, !isMuted)
            : null,
        style: OutlinedButton.styleFrom(
          foregroundColor: isMuted ? amber : ink,
          side: BorderSide(color: enabled && isMuted ? amber : border),
          shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(8)),
        ),
        icon: Icon(
          _icon(sensor),
          size: 18,
          color: !enabled
              ? muted
              : isMuted
              ? amber
              : emerald,
        ),
        label: Text(isMuted ? sensor.mutedLabel : sensor.label),
      ),
    );
  }
}
