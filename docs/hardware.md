# Hardware

Verified target: M5Stack StickS3 with ESP32-S3-PICO-1-N8R8, ES8311 audio codec,
M5PM1 PMU, ST7789 LCD, and a 250 mAh battery.

## Pin Reference

| Pin | Function |
| --- | --- |
| G11 | Front button, active low |
| G12 | Side button, active low |
| G14 | I2S DIN, MCU to ES8311 speaker path |
| G15 | I2S LRCK |
| G17 | I2S BCLK |
| G18 | I2S MCLK |
| G16 | I2S DOUT, ES8311 mic data to MCU |
| G47/G48 | I2C SDA/SCL for ES8311 and M5PM1 |
| G39 | LCD MOSI |
| G40 | LCD SCLK |
| G41 | LCD CS |
| G45 | LCD DC |
| G21 | LCD reset |
| G38 | LCD backlight PWM |
| M5PM1 PM1_G3 | AW8737 speaker amplifier control |

## I2C Devices

- ES8311 codec: `0x18`
- M5PM1 PMU: `0x6e`

The firmware initializes the PMU before LCD and audio use.

