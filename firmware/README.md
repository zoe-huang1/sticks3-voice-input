# StickS3 VoiceStick Firmware

ESP-IDF firmware for the M5Stack StickS3 voice input device.

The ESP-IDF project name is `sticks3_voice_input`, matching the recommended
public repository slug `sticks3-voice-input`.

## Target

- Board: M5Stack StickS3, ESP32-S3-PICO-1-N8R8.
- ESP-IDF: v5.5.x on Windows.
- BLE: HID keyboard service plus a custom Opus audio service.
- Audio: ES8311 microphone, I2S capture, Opus encode, BLE notify.
- Power: M5PM1 battery state and idle power-off.

## Build

Open an ESP-IDF PowerShell or Command Prompt. If ESP-IDF is not installed at
the default Windows path, set `IDF_PATH` first.

```powershell
cd firmware
python build.py
```

The helper initializes `esp32s3` when `sdkconfig` is missing, then runs
`idf.py build`.

Useful options:

```powershell
python build.py --reconfigure
python build.py --set-target
```

Use `--set-target` deliberately because it may rewrite ESP-IDF configuration.

## Flash

Build first, then flash to the COM port shown by Windows Device Manager:

```powershell
python flash_soft.py COM6
```

Replace `COM6` with your actual port. If the board remains in download mode
after flashing, power-cycle it manually.

## Layout

- `main/` contains the project-owned firmware sources.
- `main/audio/` handles ES8311/I2S capture, prompt tones, and Opus wrapping.
- `main/ble/` contains BLE HID and custom BLE audio transport code.
- `main/buttons/` contains front and side button behavior.
- `main/generated/` contains generated C assets used by the LCD UI.
- `assets/` contains the source PNG assets used to generate LCD UI data.
- `components/esp-opus/` is a minimal vendored ESP-IDF Opus component.

## Generated UI Assets

The firmware builds from `main/generated/ui_assets.c` and
`main/generated/ui_assets.h`. The PNG files under `assets/` are kept as the
public source assets for the LCD star UI.

This repository does not include draft images, historical UI previews, local
conversion scratch files, or build output.

## Vendored Opus Component

`components/esp-opus/` contains only the Opus sources needed by this firmware
build, plus the upstream license and notice files. The project root MIT license
applies to project-owned code only. See `../THIRD_PARTY_NOTICES.md`.
