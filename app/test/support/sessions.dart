import 'dart:convert';
import 'dart:io';

import 'package:blindstorm/feed.dart';

/// Journaux réels de la Station (5 et 6 décembre 2026), réduits à ce que lisent
/// le lissage et la règle d’alerte : une ligne « #AAAAMMJJ-HHMMSS » par session,
/// puis une ligne « écart_ms,état,classe,dist_cm,flags » par Trame. Ils
/// précèdent l’étage LMC6482 et le seuil de choc 450 : ils mesurent la stabilité
/// de l’écran et des alertes, pas la qualité de la détection.
Map<String, List<(int, Reading)>> loadSessions() {
  const states = {'i': 'idle', 's': 'suspect', 'c': 'confirmed'};
  const classes = {
    'a': 'absent',
    'd': 'dynamic',
    's': 'static',
    'k': 'structural_knock',
    'u': 'unknown',
  };
  final sessions = <String, List<(int, Reading)>>{};
  var frames = <(int, Reading)>[];
  var time = 0;
  final csv = gzip.decode(
    File('test/fixtures/sessions.csv.gz').readAsBytesSync(),
  );
  for (final line in const LineSplitter().convert(ascii.decode(csv))) {
    if (line.startsWith('#')) {
      frames = sessions[line.substring(1)] = [];
      time = 0;
      continue;
    }
    final [gap, state, classification, distance, flags] = line.split(',');
    time += int.parse(gap);
    frames.add((
      time,
      Reading({
        'classification': classes[classification]!,
        'state': states[state]!,
        'confidence_pct': 80,
        'dist_cm': int.tryParse(distance),
        'flags': int.parse(flags),
      }),
    ));
  }
  return sessions;
}
