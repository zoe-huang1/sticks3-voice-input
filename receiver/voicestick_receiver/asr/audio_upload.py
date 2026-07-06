from __future__ import annotations

from contextlib import contextmanager
from pathlib import Path
import tempfile
import wave

from voicestick_receiver.audio import AudioData


@contextmanager
def wav_upload_path(audio: AudioData):
    if audio.format == "wav" and audio.path.suffix.lower() == ".wav":
        yield audio.path
        return

    temp_file = tempfile.NamedTemporaryFile(suffix=".wav", delete=False)
    temp_path = Path(temp_file.name)
    temp_file.close()

    try:
        with wave.open(str(temp_path), "wb") as wav:
            wav.setnchannels(audio.channels)
            wav.setsampwidth(audio.sample_width_bytes)
            wav.setframerate(audio.sample_rate_hz)
            wav.writeframes(audio.payload)
        yield temp_path
    finally:
        temp_path.unlink(missing_ok=True)
