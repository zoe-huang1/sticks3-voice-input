# VoiceStick Receiver

Windows-side receiver for StickS3 VoiceStick.

## Setup

```powershell
cd receiver
python -m venv venv
venv\Scripts\activate
pip install -r requirements.txt
copy config.example.toml config.toml
```

Edit `config.toml`, or set ASR credentials in environment variables.

## Daily Use

For most users, launch the resident receiver window:

```powershell
python main.py app
```

or:

```powershell
.\app.bat
```

Run terminal push-to-talk mode:

```powershell
python main.py
python main.py ptt
```

The terminal modes are useful for diagnostics, scripting, or running without
the GUI window.

Build the optional local launcher executable:

```powershell
.\build_exe.bat
```

This repository does not include a prebuilt unsigned `VoiceStickReceiver.exe`.

## Diagnostics

```powershell
python main.py hid-test
python main.py scan-ble-audio
python main.py listen-ble-audio --duration 8
python main.py record-ble-ogg .\samples\stick_ble.ogg --duration 8
python main.py transcribe-ble --provider aliyun_paraformer
```

Mock provider smoke test:

```powershell
mkdir .\samples -Force
python main.py generate-test-wav .\samples\sample.wav
python main.py transcribe-file .\samples\sample.wav --provider mock
```

Alibaba Paraformer:

```powershell
$env:DASHSCOPE_API_KEY="<your DashScope API key>"
python main.py ptt --provider aliyun_paraformer
```

OpenAI:

```powershell
$env:OPENAI_API_KEY="<your OpenAI API key>"
python main.py ptt --provider openai
```

Do not commit `config.toml`, local audio samples, logs, or the local virtual
environment.
