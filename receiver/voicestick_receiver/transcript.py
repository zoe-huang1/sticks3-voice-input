from __future__ import annotations

from .config import TranscriptConfig


ELLIPSIS_SUFFIXES = ("...", "\u2026", "\u2026\u2026")
CLOSING_PUNCTUATION = "\")]}>\u201d\u2019\u300b\u300d\u300f\uff09\uff3d\uff5d"


def postprocess_transcript(text: str, config: TranscriptConfig) -> str:
    result = text.strip()
    if config.strip_final_period:
        result = _strip_final_period(result, set(config.final_period_chars))
    return result


def _strip_final_period(text: str, period_chars: set[str]) -> str:
    if not text or text.endswith(ELLIPSIS_SUFFIXES):
        return text

    index = len(text) - 1
    while index >= 0 and text[index] in CLOSING_PUNCTUATION:
        index -= 1

    if index >= 0 and text[index] in period_chars:
        text = text[:index] + text[index + 1 :]
    return text.rstrip()
