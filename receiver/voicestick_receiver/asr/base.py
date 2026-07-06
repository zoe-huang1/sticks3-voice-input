from __future__ import annotations

from abc import ABC, abstractmethod

from voicestick_receiver.audio import AudioData


class AsrClient(ABC):
    @abstractmethod
    def transcribe(self, audio: AudioData) -> str:
        """Transcribe audio and return final text."""
