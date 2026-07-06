# Troubleshooting

## Build

Open an ESP-IDF Windows shell or run Espressif's `export.bat`, then:

```powershell
cd firmware
python build.py
```

If `idf.py` is not found, set `IDF_PATH` or reopen the ESP-IDF shell.

## Flash

Use the COM port shown by Windows Device Manager:

```powershell
python flash_soft.py COM6
```

If the board stays in download mode after flashing, power-cycle it manually.
`firmware\monitor.py` is a diagnostic helper for testing DTR/RTS reset-line
behavior when automatic reset is unreliable.

## BLE

If Windows has stale pairing state, remove `VoiceStick S3` from Bluetooth
settings, power-cycle the device, then pair again.

If the LCD/backlight is alive but BLE is not visible, debug NimBLE advertising
and bonding. If the LCD/backlight is not alive, debug boot, PMU, LCD power, and
reset first.

## Receiver

Create a fresh venv and install dependencies:

```powershell
cd receiver
python -m venv venv
venv\Scripts\activate
pip install -r requirements.txt
```

Generate a local no-network test file:

```powershell
mkdir .\samples -Force
python main.py generate-test-wav .\samples\sample.wav
python main.py transcribe-file .\samples\sample.wav --provider mock
```

## ASR

For Alibaba Paraformer, set:

```powershell
$env:DASHSCOPE_API_KEY="<your DashScope API key>"
```

For OpenAI, set:

```powershell
$env:OPENAI_API_KEY="<your OpenAI API key>"
```

Do not commit `receiver\config.toml`.
