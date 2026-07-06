# Release Notes

## Verified Build

This repository contains the verified StickS3 VoiceStick reference build tested
on one M5Stack StickS3 and Windows 10 setup.

Verified behavior:

- Windows can pair and connect to `VoiceStick S3`.
- Front short press sends Enter.
- Front double click disconnects and re-advertises while preserving bonds.
- Side single click sends Down Arrow.
- Side double click sends Esc.
- Side long press holds Down Arrow until release.
- Front hold/release records push-to-talk audio.
- BLE Opus audio is received by the Windows receiver.
- Alibaba Cloud Paraformer transcribes the captured audio.
- The receiver can paste the transcript at the active cursor.
- LCD star UI, recording UI, battery icon, active/dim backlight, and
  battery-powered auto-shutdown are verified.
- USB/charging suppresses auto-shutdown.
- Active recording suppresses auto-shutdown.

Known limits:

- Windows receiver only.
- OpenAI provider support is implemented but has not been cloud-verified in
  this build.
- No signed installer, prebuilt firmware, or prebuilt receiver executable.
- True streaming ASR is not included; the current flow transcribes after each
  push-to-talk clip is released.
