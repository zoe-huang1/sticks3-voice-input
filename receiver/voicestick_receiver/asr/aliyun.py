from __future__ import annotations

from contextlib import nullcontext
from http import HTTPStatus
import os
from pathlib import Path

from voicestick_receiver.audio import AudioData
from voicestick_receiver.config import AliyunParaformerAsrConfig

from .audio_upload import wav_upload_path
from .base import AsrClient


class AliyunParaformerAsrClient(AsrClient):
    def __init__(self, config: AliyunParaformerAsrConfig) -> None:
        self._config = config

    def transcribe(self, audio: AudioData) -> str:
        api_key = self._config.api_key or os.environ.get("DASHSCOPE_API_KEY", "")
        if not api_key:
            raise RuntimeError(
                "Alibaba Paraformer ASR is not configured. Set DASHSCOPE_API_KEY "
                "or asr.aliyun_paraformer.api_key in receiver/config.toml."
            )

        try:
            import dashscope
            from dashscope.audio.asr import Recognition, RecognitionCallback
        except ImportError as exc:
            raise RuntimeError(
                "Alibaba Paraformer ASR requires the 'dashscope' package. Run "
                "'pip install -r requirements.txt' in receiver\\venv."
            ) from exc

        dashscope.api_key = api_key

        audio_format = "opus" if audio.format == "opus" else "wav"
        upload_context = (
            nullcontext(audio.path)
            if audio_format == "opus"
            else wav_upload_path(audio)
        )

        with upload_context as upload_path:
            callback = (
                _build_paraformer_callback(RecognitionCallback)
                if self._config.mode == "stream"
                else None
            )
            recognition = Recognition(
                model=self._config.model,
                format=audio_format,
                sample_rate=audio.sample_rate_hz,
                vocabulary_id=self._config.vocabulary_id or None,
                disfluency_removal_enabled=self._config.disfluency_removal_enabled,
                language_hints=self._config.language_hints or None,
                semantic_punctuation_enabled=self._config.semantic_punctuation_enabled,
                max_sentence_silence=self._config.max_sentence_silence_ms,
                punctuation_prediction_enabled=self._config.punctuation_prediction_enabled,
                inverse_text_normalization_enabled=(
                    self._config.inverse_text_normalization_enabled
                ),
                callback=callback,
            )

            if self._config.mode == "file":
                return self._transcribe_file(recognition, upload_path)
            if self._config.mode == "stream":
                return self._transcribe_stream(recognition, upload_path, callback)

        raise ValueError(
            "Unsupported Alibaba Paraformer mode: "
            f"{self._config.mode!r}; expected 'file' or 'stream'."
        )

    def _transcribe_file(self, recognition, upload_path: Path) -> str:
        result = recognition.call(str(upload_path))
        status_code = getattr(result, "status_code", HTTPStatus.OK)
        if status_code != HTTPStatus.OK:
            message = getattr(result, "message", result)
            raise RuntimeError(f"Alibaba Paraformer ASR failed: {message}")

        text = _extract_text(result)
        if not text:
            raise RuntimeError(
                "Alibaba Paraformer returned no transcript. "
                + _response_summary(result)
            )
        return text.strip()

    def _transcribe_stream(self, recognition, upload_path: Path, callback) -> str:
        if callback is None:
            raise RuntimeError("Alibaba Paraformer stream mode missing callback.")

        recognition.start()

        try:
            with upload_path.open("rb") as handle:
                while True:
                    chunk = handle.read(self._config.chunk_bytes)
                    if not chunk:
                        break
                    recognition.send_audio_frame(chunk)
        finally:
            recognition.stop()

        text = "".join(callback.sentences).strip()
        if not text:
            raise RuntimeError("Alibaba Paraformer returned an empty transcript.")
        return text


def _build_paraformer_callback(callback_base):
    class ParaformerCallback(callback_base):
        def __init__(self) -> None:
            super().__init__()
            self.sentences: list[str] = []

        def on_open(self) -> None:
            pass

        def on_complete(self) -> None:
            pass

        def on_error(self, result) -> None:
            message = getattr(result, "message", result)
            raise RuntimeError(f"Alibaba Paraformer ASR error: {message}")

        def on_close(self) -> None:
            pass

        def on_event(self, result) -> None:
            text = _extract_text(result)
            if text:
                self.sentences.append(text)

    return ParaformerCallback()


def _extract_text(value) -> str:
    if value is None:
        return ""
    if isinstance(value, str):
        return value
    if isinstance(value, list):
        return "".join(_extract_text(item) for item in value).strip()
    if isinstance(value, dict):
        for key in ("text", "sentence", "output"):
            text = _extract_text(value.get(key))
            if text:
                return text
        sentences = value.get("sentences")
        if isinstance(sentences, list):
            return "".join(_extract_text(item) for item in sentences).strip()
        return ""

    for attr in ("text", "sentence"):
        text = _extract_text(getattr(value, attr, None))
        if text:
            return text

    try:
        text = _extract_text(value.get_sentence())
        if text:
            return text
    except AttributeError:
        pass

    output = getattr(value, "output", None)
    text = _extract_text(output)
    if text:
        return text

    try:
        return _extract_text(value.to_dict())
    except AttributeError:
        return ""


def _response_summary(value) -> str:
    parts = []
    for attr in ("status_code", "request_id", "code", "message"):
        try:
            item = getattr(value, attr)
        except (AttributeError, KeyError):
            continue
        if item:
            parts.append(f"{attr}={item}")

    try:
        sentence = value.get_sentence()
    except (AttributeError, KeyError):
        sentence = None
    if sentence:
        parts.append(f"sentence={sentence}")

    if not parts:
        return "No response details were available."
    return "Response: " + ", ".join(parts)
