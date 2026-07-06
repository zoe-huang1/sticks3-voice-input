#pragma once

#include <stdint.h>

/* ================================================================
 * Pin Definitions (M5Stack StickS3)
 * ================================================================ */

// Buttons
#define PIN_BTN_FRONT        GPIO_NUM_11   // Front blue button (KEY1) - record + Enter
#define PIN_BTN_SIDE         GPIO_NUM_12   // Side button (KEY2) - Down arrow + Esc

// I2S audio (ES8311 codec, names from the codec's perspective)
#define PIN_I2S_MCLK         GPIO_NUM_18
#define PIN_I2S_DOUT         GPIO_NUM_16   // ASDOUT, codec -> MCU mic data
#define PIN_I2S_BCLK         GPIO_NUM_17
#define PIN_I2S_LRCK         GPIO_NUM_15
#define PIN_I2S_DIN          GPIO_NUM_14   // DSDIN, MCU -> codec speaker path (unused)

// I2C
#define PIN_I2C_SDA          GPIO_NUM_47
#define PIN_I2C_SCL          GPIO_NUM_48

// LCD SPI (ST7789P3, 240x135)
#define PIN_LCD_MOSI         GPIO_NUM_39
#define PIN_LCD_SCLK         GPIO_NUM_40
#define PIN_LCD_CS           GPIO_NUM_41
#define PIN_LCD_DC           GPIO_NUM_45
#define PIN_LCD_RST          GPIO_NUM_21
#define PIN_LCD_BL           GPIO_NUM_38   // Backlight

// I2C addresses
#define ES8311_I2C_ADDR      0x18
#define M5PM1_I2C_ADDR       0x6E

/* ================================================================
 * Button Timing Constants (milliseconds)
 * ================================================================ */

#define BTN_DEBOUNCE_MS      10
#define BTN_SHORT_PRESS_MAX  300
#define BTN_LONG_PRESS_MIN   500
#define BTN_DOUBLE_CLICK_MAX 400

/* ================================================================
 * Audio Configuration
 * ================================================================ */

#define AUDIO_SAMPLE_RATE    16000
#define AUDIO_BIT_DEPTH      16
#define AUDIO_CHANNELS       1
#define AUDIO_FRAME_MS       60
#define AUDIO_FRAME_SAMPLES  (AUDIO_SAMPLE_RATE * AUDIO_FRAME_MS / 1000)

/* ================================================================
 * BLE Configuration
 * ================================================================ */

#define BLE_DEVICE_NAME      "VoiceStick S3"
#define BLE_MANUFACTURER_ID  0xFFFF
#define BLE_ADV_INTERVAL_MIN 20    // 12.5ms units -> 25ms
#define BLE_ADV_INTERVAL_MAX 40    // 12.5ms units -> 50ms

/* Custom Audio Service UUIDs (VoiceStick-compatible) */
#define AUDIO_SVC_UUID       0x8F2F, 0x0B84, 0x4B9F, 0x8A6C, \
                             0x9C3D, 0x5E4A, 0x1F2D, 0x7B9C
#define AUDIO_DATA_CHR_UUID  0x8F2F, 0x0B84, 0x4B9F, 0x8A6D, \
                             0x9C3D, 0x5E4A, 0x1F2D, 0x7B9D
#define AUDIO_STATE_CHR_UUID 0x8F2F, 0x0B84, 0x4B9F, 0x8A6E, \
                             0x9C3D, 0x5E4A, 0x1F2D, 0x7B9E
#define AUDIO_CTRL_CHR_UUID  0x8F2F, 0x0B84, 0x4B9F, 0x8A6F, \
                             0x9C3D, 0x5E4A, 0x1F2D, 0x7B9F

/* ================================================================
 * USB HID Key Codes
 * ================================================================ */

#define HID_KEY_ENTER        0x28
#define HID_KEY_ESC          0x29
#define HID_KEY_DOWN_ARROW   0x51
