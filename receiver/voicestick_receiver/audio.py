from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
import math
import threading
import struct
import wave


@dataclass(frozen=True)
class AudioData:
    path: Path
    format: str
    payload: bytes
    sample_rate_hz: int
    channels: int
    sample_width_bytes: int
    duration_override_seconds: float | None = None

    @property
    def duration_seconds(self) -> float:
        if self.duration_override_seconds is not None:
            return self.duration_override_seconds
        if self.sample_rate_hz <= 0 or self.channels <= 0 or self.sample_width_bytes <= 0:
            return 0.0
        frames = len(self.payload) / (self.channels * self.sample_width_bytes)
        return frames / self.sample_rate_hz


@dataclass(frozen=True)
class AudioInfo:
    path: Path
    format: str
    sample_rate_hz: int
    channels: int
    sample_width_bytes: int
    duration_seconds: float
    payload_bytes: int


@dataclass(frozen=True)
class AudioInputDevice:
    index: int
    name: str
    max_input_channels: int
    default_sample_rate_hz: int
    is_default: bool


def read_audio_file(path: Path) -> AudioData:
    path = path.resolve()
    if not path.exists():
        raise FileNotFoundError(path)

    suffix = path.suffix.lower()
    if suffix == ".wav":
        return _read_wav(path)
    if suffix == ".pcm":
        payload = path.read_bytes()
        return AudioData(
            path=path,
            format="pcm_s16le",
            payload=payload,
            sample_rate_hz=16000,
            channels=1,
            sample_width_bytes=2,
        )
    if suffix in (".ogg", ".opus"):
        return _read_ogg_opus(path)

    raise ValueError(f"Unsupported audio file extension: {path.suffix}")


def inspect_audio_file(path: Path) -> AudioInfo:
    audio = read_audio_file(path)
    return AudioInfo(
        path=audio.path,
        format=audio.format,
        sample_rate_hz=audio.sample_rate_hz,
        channels=audio.channels,
        sample_width_bytes=audio.sample_width_bytes,
        duration_seconds=audio.duration_seconds,
        payload_bytes=len(audio.payload),
    )


def list_audio_input_devices() -> list[AudioInputDevice]:
    try:
        import sounddevice as sd
    except ImportError as exc:
        raise RuntimeError(
            "Recording requires the 'sounddevice' package. Run "
            "'pip install -r requirements.txt' in receiver\\venv."
        ) from exc

    default_input = sd.default.device[0]
    devices = []
    for index, device in enumerate(sd.query_devices()):
        max_input_channels = int(device.get("max_input_channels", 0))
        if max_input_channels <= 0:
            continue
        devices.append(
            AudioInputDevice(
                index=index,
                name=str(device.get("name", "")),
                max_input_channels=max_input_channels,
                default_sample_rate_hz=int(device.get("default_samplerate", 0)),
                is_default=index == default_input,
            )
        )
    return devices


def record_wav(
    path: Path,
    *,
    duration_seconds: float = 5.0,
    sample_rate_hz: int = 16000,
    channels: int = 1,
    device: int | None = None,
) -> Path:
    if duration_seconds <= 0:
        raise ValueError("Recording duration must be greater than 0.")
    if sample_rate_hz <= 0:
        raise ValueError("Sample rate must be greater than 0.")
    if channels <= 0:
        raise ValueError("Channel count must be greater than 0.")

    try:
        import sounddevice as sd
    except ImportError as exc:
        raise RuntimeError(
            "Recording requires the 'sounddevice' package. Run "
            "'pip install -r requirements.txt' in receiver\\venv."
        ) from exc

    path = path.resolve()
    path.parent.mkdir(parents=True, exist_ok=True)

    chunks: list[bytes] = []
    errors: list[str] = []
    done = threading.Event()

    def callback(indata, frames, time, status) -> None:
        if status:
            errors.append(str(status))
        chunks.append(bytes(indata))

    with sd.RawInputStream(
        samplerate=sample_rate_hz,
        channels=channels,
        dtype="int16",
        device=device,
        callback=callback,
    ):
        done.wait(duration_seconds)

    if errors:
        raise RuntimeError("Audio input error: " + "; ".join(errors))

    bytes_per_frame = channels * 2
    expected_bytes = int(duration_seconds * sample_rate_hz) * bytes_per_frame
    payload = b"".join(chunks)[:expected_bytes]
    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(channels)
        wav.setsampwidth(2)
        wav.setframerate(sample_rate_hz)
        wav.writeframes(payload)

    return path


def _read_wav(path: Path) -> AudioData:
    with wave.open(str(path), "rb") as wav:
        channels = wav.getnchannels()
        sample_width = wav.getsampwidth()
        sample_rate = wav.getframerate()
        frames = wav.readframes(wav.getnframes())

    if sample_width != 2:
        raise ValueError(f"Only 16-bit WAV is supported for now; got {sample_width * 8}-bit")

    return AudioData(
        path=path,
        format="wav",
        payload=frames,
        sample_rate_hz=sample_rate,
        channels=channels,
        sample_width_bytes=sample_width,
    )


def _read_ogg_opus(path: Path) -> AudioData:
    payload = path.read_bytes()
    sample_rate_hz = 16000
    channels = 1
    duration_seconds = 0.0
    offset = 0

    while offset + 27 <= len(payload):
        if payload[offset : offset + 4] != b"OggS":
            break
        granule = struct.unpack_from("<Q", payload, offset + 6)[0]
        page_segments = payload[offset + 26]
        lacing_start = offset + 27
        body_start = lacing_start + page_segments
        if body_start > len(payload):
            break
        body_size = sum(payload[lacing_start:body_start])
        body_end = body_start + body_size
        if body_end > len(payload):
            break
        body = payload[body_start:body_end]
        if body.startswith(b"OpusHead") and len(body) >= 19:
            channels = body[9]
            sample_rate_hz = struct.unpack_from("<I", body, 12)[0] or sample_rate_hz
        if granule != 0xFFFFFFFFFFFFFFFF:
            duration_seconds = granule / 48000.0
        offset = body_end

    return AudioData(
        path=path,
        format="opus",
        payload=payload,
        sample_rate_hz=sample_rate_hz,
        channels=channels,
        sample_width_bytes=0,
        duration_override_seconds=duration_seconds,
    )


def generate_test_wav(
    path: Path,
    *,
    duration_seconds: float = 1.0,
    sample_rate_hz: int = 16000,
    frequency_hz: float = 440.0,
) -> Path:
    path = path.resolve()
    path.parent.mkdir(parents=True, exist_ok=True)

    frame_count = int(duration_seconds * sample_rate_hz)
    amplitude = 0.20 * 32767
    frames = bytearray()
    for i in range(frame_count):
        sample = int(amplitude * math.sin(2 * math.pi * frequency_hz * i / sample_rate_hz))
        frames.extend(struct.pack("<h", sample))

    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(sample_rate_hz)
        wav.writeframes(bytes(frames))

    return path
