# Speaker and Prompt Audio

This page is mainly for contributors who want to modify speaker prompt behavior
or bring up audio output on a related board.

The StickS3 speaker prompt uses the ES8311 speaker DAC over I2S0 TX plus
M5PM1 PM1_G3/AW8737 amplifier control.

For reliable prompt playback, avoid large stack-local PCM buffers in button or
main event paths. Use static or heap buffers so the audio path does not depend
on the main task stack margin.

The firmware uses this approach:

- Use static or heap PCM buffers for speaker playback.
- Keep the main task stack at 8192 bytes.
- Use the M5Unified-style ES8311 speaker register path and PM1_G3 amplifier
  control.
- Keep product behavior quiet: the prompt only plays during the battery
  auto-shutdown warning window.

When adapting the speaker path, use measurable diagnostics early: I2S write
calls, frames and bytes written, short-write counts, and key register readbacks.
