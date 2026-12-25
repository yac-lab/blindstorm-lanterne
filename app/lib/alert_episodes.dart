/// Regroupe les Trames confirmées en épisodes : une alerte et une annonce chacun.
///
/// Un épisode est un signe relevé par une Sonde : une frappe, ou une présence
/// (immobile ou en mouvement, c’est le même signe). Il s’ouvre à la première
/// Trame confirmée et se ferme après 6 s sans Trame confirmée de ce signe, que
/// la Sonde soit revenue au calme ou devenue muette.
///
/// - L’annonce part avec l’alerte. Si la précédente date de moins de 4 s, ou si
///   personne ne peut l’entendre, elle attend une prochaine Trame confirmée de
///   l’épisode : elle est retardée, jamais abandonnée. Une frappe n’attend pas
///   ce délai de 4 s.
/// - Une Trame ne porte qu’une classe et la frappe y masque la présence : une
///   frappe prolonge donc la présence en cours.
///
/// La Station applique la même règle en Série (`station/alert_episodes.py`) ;
/// les deux suites de tests rejouent `test/fixtures/alert_episodes.json`.
class AlertEpisodes {
  static const silenceMs = 6000;
  static const voiceIntervalMs = 4000;

  final _episodes = <(int, _Sign), _Episode>{};
  int _count = 0;
  int? _lastVoiceMs;

  /// Rend le numéro de l’alerte à créer et celui de l’alerte à annoncer.
  ({int? alert, int? voice}) update({
    required int nodeId,
    required String state,
    required String classification,
    required int nowMs,
    bool audible = true,
  }) {
    if (state != 'confirmed') return (alert: null, voice: null);
    final sign = classification == 'structural_knock'
        ? _Sign.knock
        : _Sign.presence;
    if (sign == _Sign.knock) {
      _ongoing(nodeId, _Sign.presence, nowMs)?.lastMs = nowMs;
    }

    var episode = _ongoing(nodeId, sign, nowMs);
    final opened = episode == null;
    episode ??= _episodes[(nodeId, sign)] = _Episode(++_count, nowMs);
    episode.lastMs = nowMs;

    final lastVoice = _lastVoiceMs;
    final voiced =
        audible &&
        !episode.announced &&
        (sign == _Sign.knock ||
            lastVoice == null ||
            nowMs - lastVoice >= voiceIntervalMs);
    if (voiced) {
      episode.announced = true;
      _lastVoiceMs = nowMs;
    }
    return (
      alert: opened ? episode.alertId : null,
      voice: voiced ? episode.alertId : null,
    );
  }

  _Episode? _ongoing(int nodeId, _Sign sign, int nowMs) {
    final episode = _episodes[(nodeId, sign)];
    return episode == null || nowMs - episode.lastMs >= silenceMs
        ? null
        : episode;
  }
}

enum _Sign { presence, knock }

class _Episode {
  _Episode(this.alertId, this.lastMs);

  final int alertId;
  int lastMs;
  bool announced = false;
}
