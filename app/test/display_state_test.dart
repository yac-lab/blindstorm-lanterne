import 'dart:convert';
import 'dart:io';
import 'dart:math' as math;

import 'package:blindstorm/display_state.dart';
import 'package:blindstorm/feed.dart';
import 'package:flutter_test/flutter_test.dart';

final _start = DateTime(2026, 12, 6, 9);

/// Instant du test, en secondes depuis son début.
DateTime at(double seconds) =>
    _start.add(Duration(milliseconds: (seconds * 1000).round()));

Reading frame({
  String state = 'idle',
  String classification = 'static',
  int? distance = 100,
  int flags = 0x01,
  int piezo = 0,
  int confidence = 80,
}) => Reading({
  'classification': state == 'idle' ? 'absent' : classification,
  'state': state,
  'confidence_pct': confidence,
  'dist_cm': distance,
  'flags': flags,
  'piezo_shock': piezo,
});

/// Journaux réels de la Station (5 et 6 décembre 2026), réduits à ce que lit le
/// lissage : une ligne « #AAAAMMJJ-HHMMSS » par session, puis une ligne
/// « écart_ms,état,classe,dist_cm,flags » par Trame. Ils précèdent l’étage
/// LMC6482 et le seuil de choc 450 : ils mesurent la stabilité de l’écran, pas
/// la qualité de la détection.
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
      frame(
        state: states[state]!,
        classification: classes[classification]!,
        distance: int.tryParse(distance),
        flags: int.parse(flags),
      ),
    ));
  }
  return sessions;
}

/// Rejoue une session comme l’écran : à chaque Trame, puis toutes les 100 ms
/// jusqu’à la suivante (silence compris). Rend la dernière Trame reçue, son âge
/// et la décision affichée.
Iterable<(Reading, int, Decision)> play(List<(int, Reading)> frames) sync* {
  final smoother = DecisionSmoother();
  for (final (index, (time, reading)) in frames.indexed) {
    smoother.add(reading, at(time / 1000));
    final next = index + 1 < frames.length ? frames[index + 1].$1 : time;
    final end = math.max(time + 1, math.min(next, time + 7000));
    for (var ms = time; ms < end; ms += 100) {
      yield (reading, ms - time, smoother.at(at(ms / 1000)));
    }
  }
}

void main() {
  late DecisionSmoother smoother;
  setUp(() => smoother = DecisionSmoother());

  void add(double seconds, Reading reading) =>
      smoother.add(reading, at(seconds));
  Verdict verdict(double seconds) => smoother.at(at(seconds)).verdict;

  test('Alerte : immédiate, puis maintenue 5 s et datée', () {
    add(0, frame());
    expect(verdict(0), Verdict.clear);
    add(1, frame(state: 'confirmed'));
    expect(verdict(1), Verdict.alert);
    expect(smoother.at(at(1)).classification, 'static');

    for (var second = 2; second <= 7; second++) {
      add(second.toDouble(), frame());
    }
    expect(smoother.at(at(2.9)).held, isFalse, reason: 'en cours');
    final held = smoother.at(at(4));
    expect((held.verdict, held.held), (Verdict.alert, true));
    expect(held.age, const Duration(seconds: 3), reason: 'vue il y a 3 s');
    expect(verdict(6), Verdict.alert);
    expect(verdict(6.1), Verdict.clear);
  });

  test('Indice : affiché s’il dure 1 s, gardé 3 s', () {
    add(0, frame());
    add(1, frame(state: 'suspect'));
    add(1.5, frame(state: 'suspect'));
    expect(verdict(1.5), Verdict.clear, reason: 'trop bref');
    add(2, frame());
    expect(verdict(2), Verdict.clear);

    add(3, frame(state: 'suspect'));
    add(4, frame(state: 'suspect'));
    expect(verdict(4), Verdict.hint);
    add(4.5, frame());
    add(6.5, frame());
    expect(smoother.at(at(6.5)).held, isTrue, reason: 'vu il y a 2 s');
    expect(verdict(7), Verdict.hint);
    expect(verdict(7.1), Verdict.clear);
  });

  test(
    'Indice isolé dont la Trame suivante s’est perdue : tout de même dit',
    () {
      add(0, frame());
      add(1, frame(state: 'suspect'));
      expect(verdict(3), Verdict.clear);
      expect(verdict(3.5), Verdict.hint);
    },
  );

  test('L’alerte passe devant l’indice, qui reprend ensuite sa place', () {
    add(0, frame(state: 'suspect'));
    add(1, frame(state: 'suspect'));
    expect(verdict(1), Verdict.hint);
    add(1.5, frame(state: 'confirmed'));
    expect(verdict(1.5), Verdict.alert);
    for (final second in [2.0, 3.0, 4.0, 5.0, 6.0]) {
      add(second, frame(state: 'suspect'));
      expect(verdict(second), Verdict.alert);
    }
    expect(verdict(6.6), Verdict.hint);
  });

  test('Radar perdu ou Sonde en mouvement : aucune absence conclue', () {
    for (final (flags, fault) in [
      (0x05, Verdict.radarLost),
      (0x00, Verdict.moving),
      (0x04, Verdict.radarLost),
    ]) {
      smoother = DecisionSmoother();
      add(0, frame());
      add(1, frame(flags: flags));
      expect(verdict(1), fault, reason: 'immédiat');
      add(2, frame());
      add(3, frame());
      expect(verdict(3.9), fault, reason: 'moins de 2 s de mesures valides');
      expect(verdict(4), Verdict.clear);
    }
    // L’Écoute structurelle confirme encore quand le radar est perdu.
    add(5, frame(state: 'confirmed', flags: 0x0d, distance: null));
    expect(verdict(5), Verdict.alert);
  });

  test('Classe affichée : une Trame isolée ne la fait pas basculer', () {
    add(0, frame(state: 'confirmed'));
    add(1, frame(state: 'confirmed', classification: 'dynamic'));
    expect(smoother.at(at(1)).classification, 'static');
    add(1.5, frame(state: 'confirmed'));
    add(2, frame(state: 'confirmed', classification: 'dynamic'));
    add(3, frame(state: 'confirmed', classification: 'dynamic'));
    expect(smoother.at(at(3)).classification, 'dynamic', reason: 'dure 1 s');
  });

  test('Distance : au demi-mètre, sans osciller entre deux paliers', () {
    int? distance(double seconds) => smoother.at(at(seconds)).distanceCm;
    add(0, frame(distance: 104));
    expect(distance(0), 100);
    add(1, frame(distance: 130));
    expect(distance(1), 100, reason: 'écart de 30 cm : palier gardé');
    add(2, frame(distance: 140));
    expect(distance(2), 150);
    add(3, frame(distance: 120));
    expect(distance(3), 150);
    add(4, frame(distance: 10));
    expect(distance(4), 50, reason: 'jamais « 0 m »');
    add(5, frame(distance: 0));
    expect(distance(5), 50, reason: '0 cm : artefact du radar');
    add(6, frame(distance: null));
    expect(distance(7), 50);
    expect(distance(7.1), isNull, reason: 'plus de mesure depuis 3 s');
    add(8, frame(distance: 200));
    add(9, frame(distance: null, flags: 0x05));
    expect(distance(9), isNull, reason: 'radar perdu');
  });

  test('Silence de 6 s : plus aucune conclusion, puis reprise à neuf', () {
    add(0, frame());
    expect(verdict(5.9), Verdict.clear);
    expect(verdict(6), Verdict.waiting);
    add(7, frame(state: 'confirmed'));
    expect(verdict(12.9), Verdict.alert);
    expect(verdict(13), Verdict.waiting);
    add(20, frame());
    expect(verdict(20), Verdict.clear, reason: 'l’ancienne alerte est oubliée');
    smoother.reset();
    expect(verdict(20), Verdict.waiting);
  });

  test('Ni le niveau brut du piézo ni le pourcentage ne changent l’état', () {
    add(0, frame(piezo: 1000, confidence: 0));
    add(1, frame(piezo: 3000, confidence: 99));
    expect(verdict(1), Verdict.clear);
  });

  group('Journaux réels', () {
    final sessions = loadSessions();

    test('Au plus 3 changements par minute, contre 12 à l’écran précédent', () {
      // État de l’écran précédent, recalculé à chaque Trame.
      String before(Reading r) => r.state == 'confirmed'
          ? 'alerte'
          : r.radarLost
          ? 'radar'
          : r.state;
      var minutes = 0.0, shown = 0, raw = 0;
      for (final MapEntry(key: name, value: frames) in sessions.entries) {
        var length = 0.0, changes = 0;
        Verdict? last;
        for (final (_, _, decision) in play(frames)) {
          if (last != null && decision.verdict != last) changes++;
          last = decision.verdict;
        }
        for (var i = 1; i < frames.length; i++) {
          final gap = frames[i].$1 - frames[i - 1].$1;
          length += math.min(gap, 6000) / 60000; // hors silences
          if (gap <= 6000 && before(frames[i].$2) != before(frames[i - 1].$2)) {
            raw++;
          }
        }
        printOnFailure(
          '$name : ${length.toStringAsFixed(1)} min, '
          '${(changes / length).toStringAsFixed(1)} changements/min',
        );
        minutes += length;
        shown += changes;
      }
      expect(minutes, greaterThan(260));
      expect(raw / minutes, greaterThan(11));
      expect(shown / minutes, lessThanOrEqualTo(3));
    });

    test('Chaque Trame confirmée est à l’écran dès sa réception', () {
      var confirmed = 0, late = 0;
      for (final frames in sessions.values) {
        for (final (reading, age, decision) in play(frames)) {
          if (age > 0 || reading.state != 'confirmed') continue;
          confirmed++;
          if (decision.verdict != Verdict.alert) late++;
        }
      }
      expect(confirmed, greaterThan(11000));
      expect(late, 0);
    });

    test('Jamais « Rien détecté » sans mesure valide et récente', () {
      var clear = 0, wrong = 0;
      for (final frames in sessions.values) {
        for (final (reading, age, decision) in play(frames)) {
          if (decision.verdict != Verdict.clear) continue;
          clear++;
          if (reading.radarLost ||
              reading.imuStable != true ||
              reading.state == 'confirmed' ||
              age >= 6000) {
            wrong++;
          }
        }
      }
      expect(clear, greaterThan(0));
      expect(wrong, 0);
    });
  });
}
