# StickS3 VoiceStick

A DIY BLE push-to-talk voice input device for M5Stack StickS3 and Windows. It
combines ESP-IDF firmware, BLE HID keyboard reports, Opus audio over a custom
BLE service, and a Python receiver that turns speech into text and pastes the
transcript at the active cursor.

Use it as a reference build for a StickS3 voice input remote: hold the front
button, speak, release, and the Windows receiver transcribes the clip and
pastes the text into the active app.

This is a verified reference build, not a consumer one-click installer. It is
intended for developers and hardware tinkerers who are comfortable with
ESP-IDF, Windows PowerShell, Python virtual environments, BLE pairing, and
cloud ASR credentials.

## Verified Build

This build has been verified on one M5Stack StickS3 and Windows 10 setup:

- BLE HID keyboard shortcuts.
- Front button push-to-talk recording.
- ES8311 microphone capture through I2S.
- Opus encoding on ESP32-S3.
- Custom BLE audio notifications to a Windows receiver.
- Alibaba Cloud Paraformer transcription and paste-to-cursor flow.
- Star LCD UI, battery icon, PWM backlight dimming, and battery idle
  auto-shutdown through M5PM1 `SYS_CMD=0xA1`.

OpenAI transcription support is implemented in the receiver but has not been
cloud-verified in this build. Volcengine/Doubao is kept as a future provider
candidate.

## Hardware

- M5Stack StickS3, ESP32-S3-PICO-1-N8R8.
- Built-in ES8311 audio codec.
- Built-in M5PM1 PMU.
- USB cable for flashing and power.
- Windows 10 or later host with Bluetooth.

The currently verified hardware target is StickS3. Other ESP32-S3 boards will
need pin, power, display, codec, and enclosure changes.

## Prerequisites

- M5Stack StickS3.
- Windows 10 or Windows 11 host with Bluetooth.
- Git for cloning the repository.
- Python 3.10 or newer for the Windows receiver.
- ESP-IDF v5.5.x for Windows for building and flashing the firmware.
- DashScope API key for the verified Alibaba Paraformer ASR path.

## Quick Start

1. Clone or download this repository.
2. Build and flash the firmware from `firmware/`.
3. Create the receiver Python virtual environment in `receiver/`.
4. Configure ASR credentials with environment variables or `config.toml`.
5. Pair `VoiceStick S3` in Windows Bluetooth settings.
6. Run `python main.py app` from `receiver/`.
7. Click `Start`, hold the StickS3 front button to speak, then release.

## Firmware

Install ESP-IDF v5.5.x for Windows, open an ESP-IDF PowerShell or Command
Prompt, then build. If ESP-IDF is not installed at the default Windows path,
set `IDF_PATH` before running the helper scripts.

```powershell
cd firmware
python build.py
```

Flash to the serial port used by your StickS3:

```powershell
python flash_soft.py COM6
```

Use the actual COM port shown by Windows Device Manager under `Ports (COM &
LPT)`. If flashing leaves the board in download mode, power-cycle the StickS3
manually.

Useful build options:

```powershell
python build.py --reconfigure
python build.py --set-target
```

`--set-target` may regenerate ESP-IDF configuration, so use it deliberately.

## Receiver

Create a Windows Python virtual environment:

```powershell
cd receiver
python -m venv venv
venv\Scripts\activate
pip install -r requirements.txt
copy config.example.toml config.toml
```

Edit `config.toml` and add your own ASR credentials, or set the credentials in
environment variables.

Run the resident receiver window:

```powershell
python main.py app
```

or:

```powershell
.\app.bat
```

Daily push-to-talk mode is also available from the terminal:

```powershell
python main.py
python main.py ptt
```

To build the optional Windows launcher executable locally:

```powershell
.\build_exe.bat
```

The repository intentionally does not include a prebuilt unsigned `.exe`.

## ASR Configuration

The verified default provider is Alibaba Cloud Paraformer through DashScope:

```powershell
$env:DASHSCOPE_API_KEY="<your DashScope API key>"
python main.py ptt
```

This path requires a DashScope account, internet access, and an API key.
Provider usage may be billed by Alibaba Cloud.

OpenAI transcription can be selected if you have an OpenAI API key:

```powershell
$env:OPENAI_API_KEY="<your OpenAI API key>"
python main.py ptt --provider openai
```

You can also place credentials in `receiver\config.toml`, but do not commit
that file. `receiver\config.example.toml` contains safe empty placeholders.

## First Use

1. Flash the firmware.
2. Pair `VoiceStick S3` in Windows Bluetooth settings.
3. Start the receiver with `python main.py app`.
4. Click `Start`.
5. Hold the front button to speak, then release.
6. The receiver transcribes the captured audio and pastes the text at the
   active cursor.

Button shortcuts:

- Front short press: Enter.
- Front double click: disconnect/re-advertise while preserving bonds.
- Side single click: Down Arrow.
- Side double click: Esc.
- Side long press: hold Down Arrow until release.

## Security and Privacy

- The StickS3 stores no WiFi credentials and no ASR token.
- ASR credentials live on the Windows receiver only.
- Voice recordings are sent to the cloud ASR provider configured by the user.
- Do not commit `receiver\config.toml`, local samples, logs, or generated
  receiver/firmware build artifacts.
- If a credential is accidentally stored in a local file or commit, rotate it
  in the provider console before sharing the repository.

## Documentation

- `firmware/README.md`
- `receiver/README.md`
- `docs/hardware.md`
- `docs/ble-protocol.md`
- `docs/power-battery.md`
- `docs/speaker-bring-up.md`
- `docs/troubleshooting.md`
- `docs/release-notes.md`

Agent-oriented contributor notes are in `AGENTS.md`.

## Limits

- Windows receiver only.
- Tested on one StickS3 hardware setup.
- No signed installer or binary release in this repository.
- No prebuilt firmware image in this repository.
- True streaming ASR is not part of this build; the current flow records a
  bounded push-to-talk clip and transcribes after release.
