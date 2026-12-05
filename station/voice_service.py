"""Préparons les annonces créoles pour leur lecture par l'application."""

from base64 import b64encode
from os import getenv
from pathlib import Path
from urllib.parse import quote

import requests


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
        self.api_key = getenv("ELEVENLABS_API_KEY", "").strip()
        if self.api_key == "your_elevenlabs_api_key_here":
            self.api_key = ""
        self.voice_id = getenv("ELEVENLABS_VOICE_ID", "pNInz6obpgDQGcFmaJgB")
        self.model_id = getenv("ELEVENLABS_MODEL_ID", "eleven_multilingual_v2")
        self.generated: dict[str, bytes] = {}

    def prepare(self, label: str) -> dict:
        message = text_message(label)
        clip = label if label in ALERT_TEXT else "unknown"
        try:
            with (self.audio_dir / f"{clip}.mp3").open("rb") as source:
                audio = source.read(MAX_AUDIO_BYTES + 1)
            if 0 < len(audio) <= MAX_AUDIO_BYTES:
                return self.with_audio(message, "local", audio)
        except OSError:
            pass

        audio = self.generated.get(clip)
        if audio is None and self.api_key:
            audio = self.generate(message["text"])
            if audio is not None:
                self.generated[clip] = audio
        if audio is not None:
            return self.with_audio(message, "elevenlabs", audio)
        return message

    @staticmethod
    def with_audio(message: dict, source: str, audio: bytes) -> dict:
        return {
            **message, "source": source, "mime": "audio/mpeg",
            "audio_base64": b64encode(audio).decode("ascii"),
        }

    def generate(self, text: str) -> bytes | None:
        voice_id = quote(self.voice_id, safe="")
        try:
            with requests.post(
                f"https://api.elevenlabs.io/v1/text-to-speech/{voice_id}",
                headers={"xi-api-key": self.api_key, "Accept": "audio/mpeg"},
                params={"output_format": "mp3_44100_128"},
                json={"text": text, "model_id": self.model_id},
                timeout=(2, 3),
                stream=True,
                allow_redirects=False,
            ) as response:
                response.raise_for_status()
                if not response.headers.get("Content-Type", "").lower().startswith("audio/"):
                    return None
                audio = bytearray()
                for chunk in response.iter_content(chunk_size=16384):
                    audio.extend(chunk)
                    if len(audio) > MAX_AUDIO_BYTES:
                        return None
                return bytes(audio) or None
        except requests.RequestException:
            return None
