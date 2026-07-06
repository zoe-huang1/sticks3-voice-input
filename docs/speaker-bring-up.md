# Speaker Bring-Up Notes

The StickS3 speaker prompt uses the ES8311 speaker DAC over I2S0 TX plus
M5PM1 PM1_G3/AW8737 amplifier control.

The key bring-up lesson was not a missing codec register. Earlier tests only
produced small pops because the playback code allocated a large stack-local
PCM buffer inside the main event path. That nearly exhausted the original main
task stack and made the speaker test unreliable.

The verified fix:

- Use static or heap PCM buffers for speaker playback.
- Keep the main task stack at 8192 bytes.
- Use the M5Unified-style ES8311 speaker register path and PM1_G3 amplifier
  control.
- Keep product behavior quiet: the prompt only plays during the battery
  auto-shutdown warning window.

When debugging audio output, add measurable diagnostics early: I2S write calls,
frames and bytes written, short-write counts, and key register readbacks.

