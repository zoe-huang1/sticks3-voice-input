# Power and Battery

The firmware is tuned for reliable daily push-to-talk use on StickS3 rather
than maximum battery life.

## Backlight

- Active brightness uses LEDC PWM on GPIO38.
- The LCD dims after 5 seconds with no button activity.
- Any button event restores active brightness.

## Audio Idle Power

I2S clocks and the ES8311 ADC output interface are disabled while idle and
re-enabled before each recording. The Opus/audio settings stay fixed at
16 kHz mono, 60 ms frames, and 20 kbps target bitrate.

## Battery Display

The firmware reads M5PM1 battery voltage and displays a protected top-left
5-bar icon. The display uses smoothing and bar hysteresis so USB/charging
voltage does not immediately masquerade as real battery state of charge.

## Auto-Shutdown

On battery power, 5 minutes without button activity and without active recording
starts a 3-second warning window with a quiet prompt sound, then powers off
through the official M5PM1 `SYS_CMD=0xA1` command.

USB/VIN or charging power suppresses auto-shutdown. Active recording also
suppresses auto-shutdown.
