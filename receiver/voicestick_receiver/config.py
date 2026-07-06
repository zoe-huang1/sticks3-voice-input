from __future__ import annotations

from dataclasses import dataclass
import os
from pathlib import Path
import tomllib
from typing import Any


@dataclass(frozen=True)
class ReceiverConfig:
    device_name: str


@dataclass(frozen=True)
class TextInjectionConfig:
    restore_clipboard: bool
    paste_hotkey: str
    paste_delay_ms: int
    restore_delay_ms: int


@dataclass(frozen=True)
class TranscriptConfig:
    strip_final_period: bool
    final_period_chars: list[str]


@dataclass(frozen=True)
class MockAsrConfig:
    text: str


@dataclass(frozen=True)
class OpenAIAsrConfig:
    api_key: str
    model: str
    language: str
    prompt: str
    response_format: str
    timeout_seconds: float
    base_url: str


@dataclass(frozen=True)
class AliyunParaformerAsrConfig:
    api_key: str
    model: str
    mode: str
    language_hints: list[str]
    vocabulary_id: str
    disfluency_removal_enabled: bool
    semantic_punctuation_enabled: bool
    max_sentence_silence_ms: int
    punctuation_prediction_enabled: bool
    inverse_text_normalization_enabled: bool
    chunk_bytes: int


@dataclass(frozen=True)
class VolcengineAsrConfig:
    app_id: str
    access_token: str
    cluster: str
    endpoint: str
    audio_format: str
    sample_rate: int
    language: str


@dataclass(frozen=True)
class AsrConfig:
    provider: str
    mock: MockAsrConfig
    openai: OpenAIAsrConfig
    aliyun_paraformer: AliyunParaformerAsrConfig
    volcengine: VolcengineAsrConfig


@dataclass(frozen=True)
class AppConfig:
    receiver: ReceiverConfig
    text_injection: TextInjectionConfig
    transcript: TranscriptConfig
    asr: AsrConfig


def load_config(path: str | Path) -> AppConfig:
    config_path = Path(path)
    if not config_path.exists():
        fallback = Path(__file__).resolve().parents[1] / "config.example.toml"
        config_path = fallback

    with config_path.open("rb") as handle:
        raw = tomllib.load(handle)

    receiver = raw.get("receiver", {})
    text_injection = raw.get("text_injection", {})
    transcript = raw.get("transcript", {})
    asr = raw.get("asr", {})
    mock = asr.get("mock", {})
    openai = asr.get("openai", {})
    aliyun_paraformer = asr.get("aliyun_paraformer", {})
    volcengine = asr.get("volcengine", {})

    return AppConfig(
        receiver=ReceiverConfig(
            device_name=str(receiver.get("device_name", "VoiceStick S3")),
        ),
        text_injection=TextInjectionConfig(
            restore_clipboard=bool(text_injection.get("restore_clipboard", True)),
            paste_hotkey=str(text_injection.get("paste_hotkey", "ctrl+v")),
            paste_delay_ms=int(text_injection.get("paste_delay_ms", 80)),
            restore_delay_ms=int(text_injection.get("restore_delay_ms", 120)),
        ),
        transcript=TranscriptConfig(
            strip_final_period=bool(transcript.get("strip_final_period", True)),
            final_period_chars=_string_list(
                transcript.get("final_period_chars", [".", "\u3002"])
            ),
        ),
        asr=AsrConfig(
            provider=str(asr.get("provider", "mock")),
            mock=MockAsrConfig(
                text=str(mock.get("text", "hello from VoiceStick mock ASR")),
            ),
            openai=OpenAIAsrConfig(
                api_key=str(openai.get("api_key", os.environ.get("OPENAI_API_KEY", ""))),
                model=str(openai.get("model", "gpt-4o-mini-transcribe")),
                language=str(openai.get("language", "zh")),
                prompt=str(openai.get("prompt", "")),
                response_format=str(openai.get("response_format", "text")),
                timeout_seconds=float(openai.get("timeout_seconds", 30.0)),
                base_url=str(openai.get("base_url", "")),
            ),
            aliyun_paraformer=AliyunParaformerAsrConfig(
                api_key=str(
                    aliyun_paraformer.get(
                        "api_key",
                        os.environ.get("DASHSCOPE_API_KEY", ""),
                    )
                ),
                model=str(aliyun_paraformer.get("model", "paraformer-realtime-v2")),
                mode=str(aliyun_paraformer.get("mode", "file")),
                language_hints=_string_list(
                    aliyun_paraformer.get("language_hints", ["zh", "en"])
                ),
                vocabulary_id=str(aliyun_paraformer.get("vocabulary_id", "")),
                disfluency_removal_enabled=bool(
                    aliyun_paraformer.get("disfluency_removal_enabled", False)
                ),
                semantic_punctuation_enabled=bool(
                    aliyun_paraformer.get("semantic_punctuation_enabled", False)
                ),
                max_sentence_silence_ms=int(
                    aliyun_paraformer.get("max_sentence_silence_ms", 800)
                ),
                punctuation_prediction_enabled=bool(
                    aliyun_paraformer.get("punctuation_prediction_enabled", True)
                ),
                inverse_text_normalization_enabled=bool(
                    aliyun_paraformer.get(
                        "inverse_text_normalization_enabled",
                        True,
                    )
                ),
                chunk_bytes=int(aliyun_paraformer.get("chunk_bytes", 3200)),
            ),
            volcengine=VolcengineAsrConfig(
                app_id=str(volcengine.get("app_id", "")),
                access_token=str(volcengine.get("access_token", "")),
                cluster=str(volcengine.get("cluster", "")),
                endpoint=str(volcengine.get("endpoint", "")),
                audio_format=str(volcengine.get("audio_format", "wav")),
                sample_rate=int(volcengine.get("sample_rate", 16000)),
                language=str(volcengine.get("language", "zh-CN")),
            ),
        ),
    )


def _string_list(value: Any) -> list[str]:
    if isinstance(value, str):
        return [value]
    if isinstance(value, list):
        return [str(item) for item in value]
    return []
