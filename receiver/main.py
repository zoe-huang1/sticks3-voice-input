from __future__ import annotations

import argparse
from dataclasses import replace
from pathlib import Path
import sys
import tempfile
import time

from voicestick_receiver.audio import (
    generate_test_wav,
    inspect_audio_file,
    list_audio_input_devices,
    read_audio_file,
    record_wav,
)
from voicestick_receiver.asr import create_asr_client
from voicestick_receiver.ble_audio import (
    AUDIO_CTRL_UUID,
    AUDIO_DATA_UUID,
    AUDIO_SERVICE_UUID,
    AUDIO_STATE_UUID,
    listen_audio_probe_sync,
    probe_audio_service_sync,
    record_opus_ogg_sync,
)
from voicestick_receiver.config import load_config
from voicestick_receiver.text_injection import paste_text
from voicestick_receiver.transcript import postprocess_transcript
from voicestick_receiver.ui import run_app


ASR_PROVIDERS = ["mock", "openai", "aliyun_paraformer", "volcengine"]


def _provider_from_args(args: argparse.Namespace, config_provider: str) -> str:
    return args.provider or config_provider


def _print_state_values(values: list[int]) -> None:
    if values:
        formatted = " ".join(f"0x{value:02x}" for value in values)
        print(f"state_notifications: {formatted}")


def _run_ble_transcription(
    args: argparse.Namespace,
    *,
    paste: bool,
    daily_flow: bool,
) -> int:
    config = load_config(args.config)
    device_name = args.device_name or config.receiver.device_name
    provider = _provider_from_args(args, config.asr.provider)
    keep_audio = bool(args.output)
    output_path = Path(args.output) if args.output else None

    if output_path is None:
        temp_file = tempfile.NamedTemporaryFile(suffix=".ogg", delete=False)
        output_path = Path(temp_file.name)
        temp_file.close()

    try:
        if daily_flow:
            print(f"VoiceStick PTT ready: {device_name} -> {provider} -> paste")
        else:
            print(f"Connecting to {device_name} for BLE voice transcription...")

        record_result = record_opus_ogg_sync(
            output_path,
            device_name=device_name,
            timeout_seconds=args.timeout,
            address=args.address or "",
            duration_seconds=args.duration,
            stop_on_release=not args.no_stop_on_release,
            on_ready=lambda: print("Ready: hold the front button, speak, then release."),
        )
        print(
            f"Captured {record_result.duration_seconds:.3f}s "
            f"({record_result.opus_frames} Opus frames)."
        )

        audio = read_audio_file(record_result.path)
        client = create_asr_client(provider, config)
        transcript_config = config.transcript
        if getattr(args, "keep_final_period", False):
            transcript_config = replace(transcript_config, strip_final_period=False)
        text = postprocess_transcript(client.transcribe(audio), transcript_config)
        if not text:
            raise RuntimeError("ASR returned empty text.")

        print(text)
        if paste:
            paste_text(text, config.text_injection)
            print("Pasted.")
        if keep_audio:
            print(f"audio_path: {record_result.path}")
        return 0
    finally:
        if not keep_audio and output_path is not None:
            output_path.unlink(missing_ok=True)


def cmd_inspect_audio(args: argparse.Namespace) -> int:
    info = inspect_audio_file(Path(args.audio_file))
    print(f"path: {info.path}")
    print(f"format: {info.format}")
    print(f"sample_rate: {info.sample_rate_hz}")
    print(f"channels: {info.channels}")
    print(f"sample_width: {info.sample_width_bytes} bytes")
    print(f"duration: {info.duration_seconds:.3f}s")
    print(f"payload: {info.payload_bytes} bytes")
    return 0


def cmd_paste(args: argparse.Namespace) -> int:
    config = load_config(args.config)
    paste_text(args.text, config.text_injection)
    return 0


def cmd_generate_test_wav(args: argparse.Namespace) -> int:
    path = generate_test_wav(
        Path(args.output),
        duration_seconds=args.duration,
        sample_rate_hz=args.sample_rate,
    )
    print(path)
    return 0


def cmd_list_audio_devices(args: argparse.Namespace) -> int:
    devices = list_audio_input_devices()
    if not devices:
        print("No audio input devices found.")
        return 0

    for device in devices:
        marker = " *" if device.is_default else ""
        print(
            f"{device.index}: {device.name}"
            f" ({device.max_input_channels} input channels,"
            f" default {device.default_sample_rate_hz} Hz){marker}"
        )
    return 0


def cmd_record_wav(args: argparse.Namespace) -> int:
    print(
        f"Recording {args.duration:.1f}s to {args.output} "
        f"at {args.sample_rate} Hz..."
    )
    path = record_wav(
        Path(args.output),
        duration_seconds=args.duration,
        sample_rate_hz=args.sample_rate,
        channels=args.channels,
        device=args.device,
    )
    print(path)
    return 0


def cmd_transcribe_file(args: argparse.Namespace) -> int:
    config = load_config(args.config)
    provider = _provider_from_args(args, config.asr.provider)
    audio = read_audio_file(Path(args.audio_file))
    client = create_asr_client(provider, config)
    text = postprocess_transcript(client.transcribe(audio), config.transcript)

    print(text)
    if args.paste:
        paste_text(text, config.text_injection)
    return 0


def cmd_scan_ble_audio(args: argparse.Namespace) -> int:
    config = load_config(args.config)
    device_name = args.device_name or config.receiver.device_name
    result = probe_audio_service_sync(device_name, args.timeout, args.address or "")

    print(f"name: {result.name}")
    print(f"address: {result.address}")
    print(f"audio_service_uuid: {AUDIO_SERVICE_UUID}")
    print(f"audio_service_found: {result.service_found}")
    print("expected_characteristics:")
    print(f"  data:  {AUDIO_DATA_UUID}")
    print(f"  state: {AUDIO_STATE_UUID}")
    print(f"  ctrl:  {AUDIO_CTRL_UUID}")
    print("services:")
    for service in result.services:
        print(f"  {service}")
    print("characteristics:")
    for characteristic in result.characteristics:
        print(f"  {characteristic}")
    if result.state_value is not None:
        print(f"state_value_hex: {result.state_value.hex()}")
    return 0 if result.service_found else 2


def cmd_listen_ble_audio(args: argparse.Namespace) -> int:
    config = load_config(args.config)
    device_name = args.device_name or config.receiver.device_name
    print(
        f"Listening for audio notifications from {device_name} "
        f"for {args.duration:.1f}s..."
    )
    result = listen_audio_probe_sync(
        device_name=device_name,
        timeout_seconds=args.timeout,
        address=args.address or "",
        duration_seconds=args.duration,
        stop_on_release=not args.no_stop_on_release,
    )

    print(f"name: {result.name}")
    print(f"address: {result.address}")
    print(f"packets: {result.packets}")
    print(f"frames: {result.frames}")
    print(f"complete_frames: {result.complete_frames}")
    print(f"incomplete_frames: {result.incomplete_frames}")
    print(f"opus_packets: {result.opus_packets}")
    print(f"opus_frames: {result.opus_frames}")
    print(f"opus_complete_frames: {result.opus_complete_frames}")
    print(f"opus_incomplete_frames: {result.opus_incomplete_frames}")
    print(f"opus_bytes: {result.opus_bytes}")
    print(f"opus_min_bytes: {result.opus_min_bytes}")
    print(f"opus_max_bytes: {result.opus_max_bytes}")
    print(f"samples: {result.samples}")
    print(f"min: {result.minimum if result.minimum is not None else '-'}")
    print(f"max: {result.maximum if result.maximum is not None else '-'}")
    print(f"mean_abs: {result.mean_abs}")
    print(f"dc: {result.dc}")
    print(f"zc: {result.zero_crossings}")
    print(f"clip: {result.clipped}")
    if result.state_values:
        _print_state_values(result.state_values)
    has_pcm = result.packets > 0 and result.samples > 0
    has_opus = result.opus_complete_frames > 0 and result.opus_bytes > 0
    return 0 if has_pcm or has_opus else 2


def cmd_record_ble_ogg(args: argparse.Namespace) -> int:
    config = load_config(args.config)
    device_name = args.device_name or config.receiver.device_name
    print(f"Connecting to {device_name} for BLE Opus recording...")
    result = record_opus_ogg_sync(
        Path(args.output),
        device_name=device_name,
        timeout_seconds=args.timeout,
        address=args.address or "",
        duration_seconds=args.duration,
        stop_on_release=not args.no_stop_on_release,
        on_ready=lambda: print("Ready: hold the front button now."),
    )

    print(f"path: {result.path}")
    print(f"name: {result.name}")
    print(f"address: {result.address}")
    print(f"opus_packets: {result.opus_packets}")
    print(f"opus_frames: {result.opus_frames}")
    print(f"incomplete_frames: {result.incomplete_frames}")
    print(f"opus_bytes: {result.opus_bytes}")
    print(f"opus_min_bytes: {result.opus_min_bytes}")
    print(f"opus_max_bytes: {result.opus_max_bytes}")
    print(f"duration_seconds: {result.duration_seconds:.3f}")
    if result.state_values:
        _print_state_values(result.state_values)
    if result.duration_seconds < 0.5:
        print("warning: captured audio is shorter than 0.5s; hold the button longer after Ready.")
    return 0 if result.opus_frames > 0 and result.opus_bytes > 0 else 2


def cmd_transcribe_ble(args: argparse.Namespace) -> int:
    return _run_ble_transcription(args, paste=args.paste, daily_flow=False)


def cmd_ptt(args: argparse.Namespace) -> int:
    return _run_ble_transcription(args, paste=not args.no_paste, daily_flow=True)


def _read_windows_key(timeout_seconds: float) -> str:
    try:
        import msvcrt
    except ImportError as exc:
        raise RuntimeError("hid-test is only supported on Windows terminals.") from exc

    while msvcrt.kbhit():
        msvcrt.getwch()

    deadline = time.monotonic() + timeout_seconds
    while time.monotonic() < deadline:
        if not msvcrt.kbhit():
            time.sleep(0.02)
            continue
        key = msvcrt.getwch()
        if key in ("\x00", "\xe0"):
            if time.monotonic() < deadline:
                key += msvcrt.getwch()
        return key
    return ""


def _describe_key(key: str) -> str:
    names = {
        "": "timeout",
        "\r": "Enter",
        "\x1b": "Esc",
        "\xe0P": "Down",
        "\x00P": "Down",
    }
    if key in names:
        return names[key]
    return " ".join(f"0x{ord(char):02x}" for char in key)


def cmd_hid_test(args: argparse.Namespace) -> int:
    checks = [
        ("Front short press", "Press the front blue button once.", "\r"),
        ("Side single click", "Click the side button once.", "\xe0P"),
        ("Side double click", "Double-click the side button.", "\x1b"),
    ]

    print("Focus this terminal, then run each StickS3 HID button action.")
    print("Expected: front=Enter, side single=Down, side double=Esc.")
    failures = 0
    for label, prompt, expected in checks:
        print(f"\n{label}: {prompt}")
        key = _read_windows_key(args.timeout)
        ok = key == expected or (expected == "\xe0P" and key == "\x00P")
        status = "PASS" if ok else "FAIL"
        print(f"{status}: received {_describe_key(key)}")
        if not ok:
            failures += 1

    if failures:
        print(f"\nHID regression failed: {failures} check(s) did not match.")
        return 2
    print("\nHID regression passed.")
    return 0


def cmd_app(args: argparse.Namespace) -> int:
    run_app(
        config_path=args.config,
        provider=args.provider or "",
        device_name=args.device_name or "",
        address=args.address or "",
        timeout_seconds=args.timeout,
        duration_seconds=args.duration,
    )
    return 0


def add_ble_ptt_arguments(parser: argparse.ArgumentParser, *, default_paste: bool) -> None:
    parser.add_argument(
        "--output",
        help="Optional path to keep the captured Ogg Opus audio file.",
    )
    parser.add_argument("--provider", choices=ASR_PROVIDERS)
    if default_paste:
        parser.add_argument(
            "--no-paste",
            action="store_true",
            help="Print the transcript without pasting it.",
        )
    else:
        parser.add_argument("--paste", action="store_true")
    parser.add_argument(
        "--keep-final-period",
        action="store_true",
        help="Preserve a final sentence period instead of stripping it.",
    )
    parser.add_argument(
        "--device-name",
        help="BLE device name to scan for. Defaults to [receiver].device_name.",
    )
    parser.add_argument("--timeout", type=float, default=8.0)
    parser.add_argument("--duration", type=float, default=8.0)
    parser.add_argument(
        "--no-stop-on-release",
        action="store_true",
        help="Listen for the full duration instead of stopping after recording ends.",
    )
    parser.add_argument(
        "--address",
        help="Connect directly to a known BLE address instead of scanning by name.",
    )


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="voicestick-receiver",
        description="Windows receiver utilities for VoiceStick S3.",
    )
    parser.add_argument(
        "--config",
        default="config.toml",
        help="Path to receiver config TOML. Defaults to config.toml.",
    )

    parser.set_defaults(func=cmd_ptt)
    add_ble_ptt_arguments(parser, default_paste=True)

    subparsers = parser.add_subparsers(dest="command")

    inspect_parser = subparsers.add_parser("inspect-audio")
    inspect_parser.add_argument("audio_file")
    inspect_parser.set_defaults(func=cmd_inspect_audio)

    paste_parser = subparsers.add_parser("paste")
    paste_parser.add_argument("text")
    paste_parser.set_defaults(func=cmd_paste)

    wav_parser = subparsers.add_parser("generate-test-wav")
    wav_parser.add_argument(
        "output",
        nargs="?",
        default="samples/test_tone.wav",
    )
    wav_parser.add_argument("--duration", type=float, default=1.0)
    wav_parser.add_argument("--sample-rate", type=int, default=16000)
    wav_parser.set_defaults(func=cmd_generate_test_wav)

    devices_parser = subparsers.add_parser("list-audio-devices")
    devices_parser.set_defaults(func=cmd_list_audio_devices)

    record_parser = subparsers.add_parser("record-wav")
    record_parser.add_argument(
        "output",
        nargs="?",
        default="samples/speech.wav",
    )
    record_parser.add_argument("--duration", type=float, default=5.0)
    record_parser.add_argument("--sample-rate", type=int, default=16000)
    record_parser.add_argument("--channels", type=int, default=1)
    record_parser.add_argument("--device", type=int)
    record_parser.set_defaults(func=cmd_record_wav)

    transcribe_parser = subparsers.add_parser("transcribe-file")
    transcribe_parser.add_argument("audio_file")
    transcribe_parser.add_argument(
        "--provider",
        choices=ASR_PROVIDERS,
    )
    transcribe_parser.add_argument("--paste", action="store_true")
    transcribe_parser.set_defaults(func=cmd_transcribe_file)

    ble_parser = subparsers.add_parser("scan-ble-audio")
    ble_parser.add_argument(
        "--device-name",
        help="BLE device name to scan for. Defaults to [receiver].device_name.",
    )
    ble_parser.add_argument("--timeout", type=float, default=8.0)
    ble_parser.add_argument(
        "--address",
        help="Connect directly to a known BLE address instead of scanning by name.",
    )
    ble_parser.set_defaults(func=cmd_scan_ble_audio)

    listen_ble_parser = subparsers.add_parser("listen-ble-audio")
    listen_ble_parser.add_argument(
        "--device-name",
        help="BLE device name to scan for. Defaults to [receiver].device_name.",
    )
    listen_ble_parser.add_argument("--timeout", type=float, default=8.0)
    listen_ble_parser.add_argument("--duration", type=float, default=8.0)
    listen_ble_parser.add_argument(
        "--no-stop-on-release",
        action="store_true",
        help="Listen for the full duration instead of stopping after recording ends.",
    )
    listen_ble_parser.add_argument(
        "--address",
        help="Connect directly to a known BLE address instead of scanning by name.",
    )
    listen_ble_parser.set_defaults(func=cmd_listen_ble_audio)

    record_ble_ogg_parser = subparsers.add_parser("record-ble-ogg")
    record_ble_ogg_parser.add_argument(
        "output",
        nargs="?",
        default="samples/stick_ble.ogg",
    )
    record_ble_ogg_parser.add_argument(
        "--device-name",
        help="BLE device name to scan for. Defaults to [receiver].device_name.",
    )
    record_ble_ogg_parser.add_argument("--timeout", type=float, default=8.0)
    record_ble_ogg_parser.add_argument("--duration", type=float, default=8.0)
    record_ble_ogg_parser.add_argument(
        "--no-stop-on-release",
        action="store_true",
        help="Record for the full duration instead of stopping after recording ends.",
    )
    record_ble_ogg_parser.add_argument(
        "--address",
        help="Connect directly to a known BLE address instead of scanning by name.",
    )
    record_ble_ogg_parser.set_defaults(func=cmd_record_ble_ogg)

    ptt_parser = subparsers.add_parser("ptt")
    add_ble_ptt_arguments(ptt_parser, default_paste=True)
    ptt_parser.set_defaults(func=cmd_ptt)

    transcribe_ble_parser = subparsers.add_parser("transcribe-ble")
    add_ble_ptt_arguments(transcribe_ble_parser, default_paste=False)
    transcribe_ble_parser.set_defaults(func=cmd_transcribe_ble)

    hid_test_parser = subparsers.add_parser("hid-test")
    hid_test_parser.add_argument("--timeout", type=float, default=8.0)
    hid_test_parser.set_defaults(func=cmd_hid_test)

    app_parser = subparsers.add_parser("app")
    app_parser.add_argument("--provider", choices=ASR_PROVIDERS)
    app_parser.add_argument(
        "--device-name",
        help="BLE device name to scan for. Defaults to [receiver].device_name.",
    )
    app_parser.add_argument("--timeout", type=float, default=8.0)
    app_parser.add_argument(
        "--duration",
        type=float,
        default=3600.0,
        help="Maximum seconds to wait for each button press while started.",
    )
    app_parser.add_argument(
        "--address",
        help="Connect directly to a known BLE address instead of scanning by name.",
    )
    app_parser.set_defaults(func=cmd_app)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except (
        RuntimeError,
        NotImplementedError,
        ValueError,
        FileNotFoundError,
        ConnectionError,
    ) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
