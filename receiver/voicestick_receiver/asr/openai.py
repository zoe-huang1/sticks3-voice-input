from __future__ import annotations

import os

from voicestick_receiver.audio import AudioData
from voicestick_receiver.config import OpenAIAsrConfig

from .audio_upload import wav_upload_path
from .base import AsrClient


class OpenAIAsrClient(AsrClient):
    def __init__(self, config: OpenAIAsrConfig) -> None:
        self._config = config

    def transcribe(self, audio: AudioData) -> str:
        api_key = self._config.api_key or os.environ.get("OPENAI_API_KEY", "")
        if not api_key:
            raise RuntimeError(
                "OpenAI ASR is not configured. Set OPENAI_API_KEY or "
                "asr.openai.api_key in receiver/config.toml."
            )

        try:
            from openai import OpenAI
        except ImportError as exc:
            raise RuntimeError(
                "OpenAI ASR requires the 'openai' package. Run "
                "'pip install -r requirements.txt' in receiver\\venv."
            ) from exc

        kwargs = {
            "api_key": api_key,
            "timeout": self._config.timeout_seconds,
        }
        if self._config.base_url:
            kwargs["base_url"] = self._config.base_url

        client = OpenAI(**kwargs)

        with wav_upload_path(audio) as upload_path:
            with upload_path.open("rb") as audio_file:
                request = {
                    "model": self._config.model,
                    "file": audio_file,
                    "response_format": self._config.response_format,
                }
                if self._config.language:
                    request["language"] = self._config.language
                if self._config.prompt:
                    request["prompt"] = self._config.prompt

                result = client.audio.transcriptions.create(**request)

        if isinstance(result, str):
            return result.strip()

        text = getattr(result, "text", None)
        if isinstance(text, str):
            return text.strip()

        raise RuntimeError(f"Unexpected OpenAI transcription response: {result!r}")
