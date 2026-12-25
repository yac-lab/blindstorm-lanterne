"""Regroupons les Trames confirmées en épisodes : une alerte et une annonce chacun.

Un épisode est un signe relevé par une Sonde : une frappe, ou une présence (immobile ou en
mouvement, c'est le même signe). Il s'ouvre à la première Trame confirmée et se ferme après
6 s sans Trame confirmée de ce signe, que la Sonde soit revenue au calme ou devenue muette.

- L'annonce part avec l'alerte. Si la précédente date de moins de 4 s, ou si personne ne
  peut l'entendre, elle attend une prochaine Trame confirmée de l'épisode : elle est
  retardée, jamais abandonnée. Une frappe n'attend pas ce délai de 4 s.
- Une Trame ne porte qu'une classe et la frappe y masque la présence : une frappe prolonge
  donc la présence en cours.

L'app applique la même règle à la Vue Sonde (`app/lib/alert_episodes.dart`) ; les deux
suites de tests rejouent `app/test/fixtures/alert_episodes.json`.
"""

from dataclasses import dataclass
from enum import Enum


EPISODE_SILENCE_MS = 6000
VOICE_INTERVAL_MS = 4000


class _Sign(Enum):
    PRESENCE = 1
    KNOCK = 2


@dataclass
class _Episode:
    alert_id: int
    last_ms: int
    announced: bool = False


class AlertEpisodes:
    def __init__(self) -> None:
        self._episodes: dict[tuple[int, _Sign], _Episode] = {}
        self._count = 0
        self._last_voice_ms: int | None = None

    def update(self, node_id: int, state: str, classification: str, now_ms: int, *,
               audible: bool = True) -> tuple[int | None, int | None]:
        """Rend le numéro de l'alerte à créer et celui de l'alerte à annoncer."""
        if state != "confirmed":
            return None, None
        sign = _Sign.KNOCK if classification == "structural_knock" else _Sign.PRESENCE
        if sign is _Sign.KNOCK and (masked := self._ongoing(node_id, _Sign.PRESENCE, now_ms)):
            masked.last_ms = now_ms

        episode = self._ongoing(node_id, sign, now_ms)
        opened = episode is None
        if episode is None:
            self._count += 1
            episode = self._episodes[node_id, sign] = _Episode(self._count, now_ms)
        episode.last_ms = now_ms

        voiced = audible and not episode.announced and (
            sign is _Sign.KNOCK or self._last_voice_ms is None
            or now_ms - self._last_voice_ms >= VOICE_INTERVAL_MS)
        if voiced:
            episode.announced = True
            self._last_voice_ms = now_ms
        return episode.alert_id if opened else None, episode.alert_id if voiced else None

    def _ongoing(self, node_id: int, sign: _Sign, now_ms: int) -> _Episode | None:
        episode = self._episodes.get((node_id, sign))
        if episode is None or now_ms - episode.last_ms >= EPISODE_SILENCE_MS:
            return None
        return episode
