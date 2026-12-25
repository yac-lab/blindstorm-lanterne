"""Préparons les annonces créoles embarquées pour leur lecture par l'application."""

from base64 import b64encode
from pathlib import Path


ALERT_TEXT = {
    "dynamic": "Atansyon! Siyal yon mouvman fò detekte nan zòn nan. Verifye kote a touswit.",
    "static": "Atansyon! Sanble gen yon moun imobil detekte nan zòn nan. Verifye ak prekosyon.",
    "structural_knock": "Alèt! Siyal plizyè frap detekte nan estrikti a. Verifye zòn nan touswit.",
    "unknown": "Atansyon! Nou resevwa yon siyal alèt sou stasyon an. Verifye ekran w.",
}
MAX_AUDIO_BYTES = 512 * 1024


def text_message(label: str) -> dict:
    return {
        "text": ALERT_TEXT.get(label, ALERT_TEXT["unknown"]),
        "language": "ht",
        "source": "text",
        "mime": None,
        "audio_base64": None,
    }


class VoiceService:
    def __init__(self, audio_dir: Path) -> None:
        self.audio_dir = audio_dir

    def prepare(self, label: str) -> dict:
        """Clip MP3 local de l'annonce, ou son texte seul si le clip est inutilisable."""
        message = text_message(label)
        clip = label if label in ALERT_TEXT else "unknown"
        try:
            with (self.audio_dir / f"{clip}.mp3").open("rb") as source:
                audio = source.read(MAX_AUDIO_BYTES + 1)
        except OSError:
            return message
        if not 0 < len(audio) <= MAX_AUDIO_BYTES:
            return message
        return {
            **message, "source": "local", "mime": "audio/mpeg",
            "audio_base64": b64encode(audio).decode("ascii"),
        }
