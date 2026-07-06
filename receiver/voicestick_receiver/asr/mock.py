from __future__ import annotations

from voicestick_receiver.audio import AudioData
from voicestick_receiver.config import MockAsrConfig

from .base import AsrClient


class MockAsrClient(AsrClient):
    def __init__(self, config: MockAsrConfig) -> None:
        self._config = config

    def transcribe(self, audio: AudioData) -> str:
        return self._config.text
