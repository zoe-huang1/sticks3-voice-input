from __future__ import annotations

from .aliyun import AliyunParaformerAsrClient
from .base import AsrClient
from .mock import MockAsrClient
from .openai import OpenAIAsrClient
from .volcengine import VolcengineAsrClient


def create_asr_client(provider: str, config) -> AsrClient:
    if provider == "mock":
        return MockAsrClient(config.asr.mock)
    if provider == "openai":
        return OpenAIAsrClient(config.asr.openai)
    if provider == "aliyun_paraformer":
        return AliyunParaformerAsrClient(config.asr.aliyun_paraformer)
    if provider == "volcengine":
        return VolcengineAsrClient(config.asr.volcengine)
    raise ValueError(f"Unsupported ASR provider: {provider}")
