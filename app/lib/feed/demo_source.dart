import 'dart:async';

import 'package:flutter/foundation.dart';

import 'feed_base.dart';
import 'models.dart';
import 'voice_queue.dart';

/// Source « Démonstration » : rejeu des captures radar embarquées.
mixin DemoSource on FeedBase, VoiceQueue {
  Scenario demoScenario = Scenario.auto;

  /// Démonstration lancée par l’opérateur : jamais d’elle-même, ni en repli
  /// d’une liaison coupée.
  bool demoActive = false;

  /// Captures embarquées illisibles : la Démo l’annonce au lieu d’attendre.
  @protected
  bool capturesMissing = false;

  Timer? _replay;
  int _nextId = 0;

  /// Lance la démonstration, sur un geste explicite uniquement.
  void useDemo() {
    if (demoActive) return;
    leaveSource();
    message = null;
    demoActive = true;
    startReplay();
    notifyListeners();
  }

  void stopDemo() {
    if (!demoActive) return;
    leaveSource();
    message = null;
    notifyListeners();
  }

  @protected
  void startReplay() {
    _replay?.cancel();
    final captures = this.captures;
    if (captures == null) {
      // Lecture en cours : `start` lancera le rejeu.
      if (capturesMissing) {
        message = 'Les captures radar de démonstration sont indisponibles.';
      }
      return;
    }
    final sequence = demoScenario == Scenario.auto
        ? [Scenario.absent, Scenario.static, Scenario.dynamic]
        : [demoScenario];
    var captureIndex = 0;
    var sampleIndex = 0;

    void tick() {
      try {
        final samples = captures[sequence[captureIndex].name] as List<dynamic>;
        final sample = samples[sampleIndex] as Map<String, dynamic>;
        final current = Reading(sample['data'] as Map<String, dynamic>);
        reading = current;
        if (sample['voice'] != null) {
          final id = ++_nextId;
          addAlert(id, current, clock());
          announce(id, current);
        }
        sampleIndex++;
        var delayMs = 105;
        if (sampleIndex < samples.length) {
          final next = samples[sampleIndex]['data'] as Map<String, dynamic>;
          delayMs = (next['capture_ms'] as int) - current.captureMs!;
        } else {
          sampleIndex = 0;
          captureIndex = (captureIndex + 1) % sequence.length;
        }
        _replay = Timer(Duration(milliseconds: delayMs), tick);
      } on Object {
        message = 'Le rejeu des captures radar est indisponible.';
      }
      notifyListeners();
    }

    tick();
  }

  @override
  @protected
  void leaveSource() {
    _replay?.cancel();
    demoActive = false;
    super.leaveSource();
  }

  @override
  void dispose() {
    _replay?.cancel();
    super.dispose();
  }
}
