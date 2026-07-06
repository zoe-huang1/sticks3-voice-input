# AGENTS.md

This repository is a DIY/reference build for the StickS3 VoiceStick project.
The recommended public repository slug is `sticks3-voice-input`.

## Project Context

The project turns an M5Stack StickS3 into a BLE push-to-talk voice input device
for Windows. The firmware exposes a BLE HID keyboard service and a custom BLE
audio service. The Windows receiver captures Opus audio, sends it to a user
configured ASR provider, and pastes the transcript at the active cursor.

## Stable Rules

- Do not commit real ASR keys, `receiver/config.toml`, audio samples, logs,
  firmware build output, Python virtual environments, or cache directories.
- Use Windows commands and paths in docs and scripts.
- Prefer `firmware/build.py` and `firmware/flash_soft.py COMx` for build and
  flash.
- Keep firmware behavior changes separate from documentation/release cleanup.
- `receiver/config.example.toml` should contain empty credential placeholders.
- The device stores no WiFi credentials and no ASR token.

## Verified Baseline

The current baseline has been verified on StickS3 plus Windows 10:

- HID shortcuts.
- Front-button push-to-talk recording.
- BLE Opus audio.
- Alibaba Cloud Paraformer transcription.
- Receiver paste flow.
- LCD star UI, battery icon, backlight dimming, and battery idle auto-shutdown.

See `docs/release-notes.md` for public release status and limitations.
