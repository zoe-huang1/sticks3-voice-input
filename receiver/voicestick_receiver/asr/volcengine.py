from __future__ import annotations

from voicestick_receiver.audio import AudioData
from voicestick_receiver.config import VolcengineAsrConfig

from .base import AsrClient


class VolcengineAsrClient(AsrClient):
    def __init__(self, config: VolcengineAsrConfig) -> None:
        self._config = config

    def transcribe(self, audio: AudioData) -> str:
        missing = []
        if not self._config.app_id:
            missing.append("app_id")
        if not self._config.access_token:
            missing.append("access_token")
        if not self._config.endpoint:
            missing.append("endpoint")
        if missing:
            raise RuntimeError(
                "Volcengine ASR is not configured. Missing: "
                + ", ".join(missing)
                + ". Fill receiver/config.toml from current official docs."
            )

        raise NotImplementedError(
            "Volcengine streaming ASR wire protocol still needs validation "
            "against current official docs or a real API test."
        )
