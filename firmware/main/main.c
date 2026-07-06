/**
 * StickS3 VoiceStick firmware entry point.
 */
#include "config.h"
#include "audio_recorder.h"
#include "ble_hid.h"
#include "button_task.h"
#include "ui_assets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "vibe-stick";

/* ================================================================
 * ST7789 command definitions
 * ================================================================ */
#define ST7789_NOP      0x00
#define ST7789_SWRESET  0x01
#define ST7789_SLPOUT   0x11
#define ST7789_NORON    0x13
#define ST7789_INVON    0x21
#define ST7789_DISPON   0x29
#define ST7789_CASET    0x2A
#define ST7789_RASET    0x2B
#define ST7789_RAMWR    0x2C
#define ST7789_MADCTL   0x36
#define ST7789_COLMOD   0x3A

/* MADCTL flags */
#define MADCTL_MX       0x40
#define MADCTL_MY       0x80
#define MADCTL_MV       0x20
#define MADCTL_BGR      0x08

#define LCD_WIDTH       135
#define LCD_HEIGHT      240
#define LCD_OFFSET_X    52
#define LCD_OFFSET_Y    40
#define TEXT_SCALE      2

#define I2C_MASTER_PORT I2C_NUM_1
#define I2C_MASTER_FREQ 100000
#define I2C_TIMEOUT_MS  1000

#define M5PM1_REG_GPIO_MODE  0x10
#define M5PM1_REG_GPIO_OUT   0x11
#define M5PM1_REG_GPIO_DRV   0x13
#define M5PM1_REG_GPIO_FUNC0 0x16
#define M5PM1_REG_PWR_CFG    0x06
#define M5PM1_REG_HOLD_CFG   0x07
#define M5PM1_REG_I2C_CFG    0x09
#define M5PM1_REG_SYS_CMD    0x0C
#define M5PM1_REG_AW8737A_PULSE 0x53
#define M5PM1_REG_GPIO_IN    0x12
#define M5PM1_REG_BAT_L      0x22
#define M5PM1_REG_VIN_L      0x24
#define M5PM1_LCD_PWR_BIT    (1 << 2)
#define M5PM1_SPK_PWR_BIT    (1 << 3)
#define M5PM1_GPIO_FUNC_MASK(pin) (0x03U << ((pin) * 2))
#define M5PM1_PWR_CFG_LDO_EN BIT(2)
#define M5PM1_PWR_CFG_LED_CTRL BIT(4)
#define M5PM1_HOLD_CFG_LDO_HOLD BIT(5)
#define M5PM1_SYS_CMD_POWER_OFF 0xA1
#define M5PM1_AW8737A_REFRESH_BIT BIT(7)
#define M5PM1_AW8737A_PULSE_SHIFT 5
#define M5PM1_AW8737A_REG_MASK 0x7F
#define M5PM1_AW8737A_PIN 3
#define M5PM1_AW8737A_MODE_MUTE 0
#define M5PM1_AW8737A_MODE_MEDIUM_GAIN 2

#define BATTERY_REFRESH_MS   10000
#define BATTERY_EMPTY_MV     3300
#define BATTERY_FULL_MV      4150
#define BATTERY_USB_PRESENT_MV 4500
#define BATTERY_SMOOTH_STEP_PERCENT 5
#define BATTERY_EXTERNAL_SMOOTH_STEP_PERCENT 2
#define BATTERY_CHARGING_MAX_BARS 4
#define BATTERY_BAR_HYST_PERCENT 4
#define BATTERY_BAR_ZERO_DOWN_PERCENT 5
#define BATTERY_BAR_ZERO_UP_PERCENT 8
#define LCD_IDLE_DIM_MS      5000
#define LCD_BL_LEDC_MODE     LEDC_LOW_SPEED_MODE
#define LCD_BL_LEDC_TIMER    LEDC_TIMER_0
#define LCD_BL_LEDC_CHANNEL  LEDC_CHANNEL_0
#define LCD_BL_LEDC_FREQ_HZ  5000
#define LCD_BL_DUTY_FULL     153
#define LCD_BL_DUTY_DIM      8
#define BATTERY_ICON_X       7
#define BATTERY_ICON_Y       8
#define BATTERY_ICON_W       18
#define BATTERY_ICON_H       10
#define BATTERY_TIP_W        2
#define BATTERY_TIP_H        4
#define BATTERY_PROTECT_X    BATTERY_ICON_X
#define BATTERY_PROTECT_Y    BATTERY_ICON_Y
#define BATTERY_PROTECT_W    (BATTERY_ICON_W + BATTERY_TIP_W)
#define BATTERY_PROTECT_H    BATTERY_ICON_H
#define AUTO_SHUTDOWN_IDLE_MS    (5 * 60 * 1000)
#define AUTO_SHUTDOWN_WARNING_MS 3000

/* ================================================================
 * Glcdfont (5x7 font, from Adafruit_GFX, trimmed to ASCII 32-127)
 * Each character = 5 bytes, one byte per column, MSB at top
 * ================================================================ */
static const uint8_t font5x7[96][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, // 32  space
    {0x00, 0x00, 0x5F, 0x00, 0x00}, // 33  !
    {0x00, 0x07, 0x00, 0x07, 0x00}, // 34  "
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, // 35  #
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, // 36  $
    {0x23, 0x13, 0x08, 0x64, 0x62}, // 37  %
    {0x36, 0x49, 0x55, 0x22, 0x50}, // 38  &
    {0x00, 0x05, 0x03, 0x00, 0x00}, // 39  '
    {0x00, 0x1C, 0x22, 0x41, 0x00}, // 40  (
    {0x00, 0x41, 0x22, 0x1C, 0x00}, // 41  )
    {0x08, 0x2A, 0x1C, 0x2A, 0x08}, // 42  *
    {0x08, 0x08, 0x3E, 0x08, 0x08}, // 43  +
    {0x00, 0x50, 0x30, 0x00, 0x00}, // 44  ,
    {0x08, 0x08, 0x08, 0x08, 0x08}, // 45  -
    {0x00, 0x60, 0x60, 0x00, 0x00}, // 46  .
    {0x20, 0x10, 0x08, 0x04, 0x02}, // 47  /
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, // 48  0
    {0x00, 0x42, 0x7F, 0x40, 0x00}, // 49  1
    {0x42, 0x61, 0x51, 0x49, 0x46}, // 50  2
    {0x21, 0x41, 0x45, 0x4B, 0x31}, // 51  3
    {0x18, 0x14, 0x12, 0x7F, 0x10}, // 52  4
    {0x27, 0x45, 0x45, 0x45, 0x39}, // 53  5
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, // 54  6
    {0x01, 0x71, 0x09, 0x05, 0x03}, // 55  7
    {0x36, 0x49, 0x49, 0x49, 0x36}, // 56  8
    {0x06, 0x49, 0x49, 0x29, 0x1E}, // 57  9
    {0x00, 0x36, 0x36, 0x00, 0x00}, // 58  :
    {0x00, 0x56, 0x36, 0x00, 0x00}, // 59  ;
    {0x00, 0x08, 0x14, 0x22, 0x41}, // 60  <
    {0x14, 0x14, 0x14, 0x14, 0x14}, // 61  =
    {0x41, 0x22, 0x14, 0x08, 0x00}, // 62  >
    {0x02, 0x01, 0x51, 0x09, 0x06}, // 63  ?
    {0x32, 0x49, 0x79, 0x41, 0x3E}, // 64  @
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, // 65  A
    {0x7F, 0x49, 0x49, 0x49, 0x36}, // 66  B
    {0x3E, 0x41, 0x41, 0x41, 0x22}, // 67  C
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, // 68  D
    {0x7F, 0x49, 0x49, 0x49, 0x41}, // 69  E
    {0x7F, 0x09, 0x09, 0x01, 0x01}, // 70  F
    {0x3E, 0x41, 0x41, 0x51, 0x32}, // 71  G
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, // 72  H
    {0x00, 0x41, 0x7F, 0x41, 0x00}, // 73  I
    {0x20, 0x40, 0x41, 0x3F, 0x01}, // 74  J
    {0x7F, 0x08, 0x14, 0x22, 0x41}, // 75  K
    {0x7F, 0x40, 0x40, 0x40, 0x40}, // 76  L
    {0x7F, 0x02, 0x04, 0x02, 0x7F}, // 77  M
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, // 78  N
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, // 79  O
    {0x7F, 0x09, 0x09, 0x09, 0x06}, // 80  P
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, // 81  Q
    {0x7F, 0x09, 0x19, 0x29, 0x46}, // 82  R
    {0x46, 0x49, 0x49, 0x49, 0x31}, // 83  S
    {0x01, 0x01, 0x7F, 0x01, 0x01}, // 84  T
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, // 85  U
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, // 86  V
    {0x7F, 0x20, 0x18, 0x20, 0x7F}, // 87  W
    {0x63, 0x14, 0x08, 0x14, 0x63}, // 88  X
    {0x03, 0x04, 0x78, 0x04, 0x03}, // 89  Y
    {0x61, 0x51, 0x49, 0x45, 0x43}, // 90  Z
    {0x00, 0x00, 0x7F, 0x41, 0x41}, // 91  [
    {0x02, 0x04, 0x08, 0x10, 0x20}, // 92  backslash
    {0x41, 0x41, 0x7F, 0x00, 0x00}, // 93  ]
    {0x04, 0x02, 0x01, 0x02, 0x04}, // 94  ^
    {0x40, 0x40, 0x40, 0x40, 0x40}, // 95  _
    {0x00, 0x01, 0x02, 0x04, 0x00}, // 96  `
    {0x20, 0x54, 0x54, 0x54, 0x78}, // 97  a
    {0x7F, 0x48, 0x44, 0x44, 0x38}, // 98  b
    {0x38, 0x44, 0x44, 0x44, 0x20}, // 99  c
    {0x38, 0x44, 0x44, 0x48, 0x7F}, // 100 d
    {0x38, 0x54, 0x54, 0x54, 0x18}, // 101 e
    {0x08, 0x7E, 0x09, 0x01, 0x02}, // 102 f
    {0x08, 0x14, 0x54, 0x54, 0x3C}, // 103 g
    {0x7F, 0x08, 0x04, 0x04, 0x78}, // 104 h
    {0x00, 0x44, 0x7D, 0x40, 0x00}, // 105 i
    {0x20, 0x40, 0x44, 0x3D, 0x00}, // 106 j
    {0x00, 0x7F, 0x10, 0x28, 0x44}, // 107 k
    {0x00, 0x41, 0x7F, 0x40, 0x00}, // 108 l
    {0x7C, 0x04, 0x18, 0x04, 0x78}, // 109 m
    {0x7C, 0x08, 0x04, 0x04, 0x78}, // 110 n
    {0x38, 0x44, 0x44, 0x44, 0x38}, // 111 o
    {0x7C, 0x14, 0x14, 0x14, 0x08}, // 112 p
    {0x08, 0x14, 0x14, 0x18, 0x7C}, // 113 q
    {0x7C, 0x08, 0x04, 0x04, 0x08}, // 114 r
    {0x48, 0x54, 0x54, 0x54, 0x20}, // 115 s
    {0x04, 0x3F, 0x44, 0x40, 0x20}, // 116 t
    {0x3C, 0x40, 0x40, 0x20, 0x7C}, // 117 u
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, // 118 v
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, // 119 w
    {0x44, 0x28, 0x10, 0x28, 0x44}, // 120 x
    {0x0C, 0x50, 0x50, 0x50, 0x3C}, // 121 y
    {0x44, 0x64, 0x54, 0x4C, 0x44}, // 122 z
    {0x00, 0x08, 0x36, 0x41, 0x00}, // 123 {
    {0x00, 0x00, 0x7F, 0x00, 0x00}, // 124 |
    {0x00, 0x41, 0x36, 0x08, 0x00}, // 125 }
    {0x08, 0x04, 0x08, 0x10, 0x08}, // 126 ~
};

/* ================================================================
 * SPI & display globals
 * ================================================================ */
static spi_device_handle_t spi_dev;

typedef enum {
    LCD_UI_DISCONNECTED,
    LCD_UI_PAIRING,
    LCD_UI_CONNECTED,
    LCD_UI_RECORDING,
} lcd_ui_mode_t;

static lcd_ui_mode_t lcd_ui_mode = LCD_UI_DISCONNECTED;
static bool lcd_ui_mode_valid;
static uint8_t lcd_ui_frame;
static uint32_t lcd_ui_next_frame_ms;
static bool lcd_ui_rec_overlay_on;
static uint32_t lcd_ui_next_rec_overlay_ms;
static bool ble_pairing_ui_requested;
static bool ble_pairing_ui_saw_disconnect;
static int battery_level_percent = -1;
static int battery_display_bars = -1;
static bool battery_charging;
static bool battery_usb_powered;
static uint32_t battery_next_refresh_ms;
static bool battery_overlay_drawn;
static bool lcd_backlight_dimmed;
static uint32_t lcd_last_button_activity_ms;
static uint32_t auto_shutdown_last_activity_ms;
static bool auto_shutdown_warning_active;
static uint32_t auto_shutdown_deadline_ms;

static bool time_reached(uint32_t now, uint32_t due);
static lcd_ui_mode_t lcd_ui_mode_for_state(bool connected);
static void lcd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
static void lcd_note_button_activity(uint32_t now);

/* ================================================================
 * I2C / M5PM1 helpers
 * ================================================================ */
static void i2c_init(void)
{
    i2c_config_t cfg = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ,
    };

    ESP_ERROR_CHECK(i2c_param_config(I2C_MASTER_PORT, &cfg));
    ESP_ERROR_CHECK(i2c_driver_install(I2C_MASTER_PORT, cfg.mode, 0, 0, 0));
}

static esp_err_t m5pm1_read_reg(uint8_t reg, uint8_t *value)
{
    return i2c_master_write_read_device(
        I2C_MASTER_PORT,
        M5PM1_I2C_ADDR,
        &reg,
        1,
        value,
        1,
        pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}

static esp_err_t m5pm1_read_regs(uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_write_read_device(
        I2C_MASTER_PORT,
        M5PM1_I2C_ADDR,
        &reg,
        1,
        data,
        len,
        pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}

static esp_err_t i2c_probe(uint8_t addr)
{
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(
        I2C_MASTER_PORT,
        cmd,
        pdMS_TO_TICKS(50));
    i2c_cmd_link_delete(cmd);
    return err;
}

static void i2c_scan(void)
{
    ESP_LOGI(TAG, "Scanning I2C%d on SDA=%d SCL=%d...",
             I2C_MASTER_PORT, PIN_I2C_SDA, PIN_I2C_SCL);

    int found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_probe(addr) == ESP_OK) {
            ESP_LOGI(TAG, "I2C device found at 0x%02x", addr);
            found++;
        }
    }

    if (found == 0) {
        ESP_LOGW(TAG, "No I2C devices found");
    }
}

static esp_err_t m5pm1_write_reg(uint8_t reg, uint8_t value)
{
    uint8_t data[2] = {reg, value};
    return i2c_master_write_to_device(
        I2C_MASTER_PORT,
        M5PM1_I2C_ADDR,
        data,
        sizeof(data),
        pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}

static esp_err_t m5pm1_update_reg(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    uint8_t value = 0;
    esp_err_t err = m5pm1_read_reg(reg, &value);
    if (err != ESP_OK) {
        return err;
    }

    value &= (uint8_t)~clear_bits;
    value |= set_bits;
    return m5pm1_write_reg(reg, value);
}

static esp_err_t m5pm1_speaker_amp_set(bool enabled)
{
    esp_err_t err = m5pm1_update_reg(M5PM1_REG_GPIO_FUNC0, 0, M5PM1_GPIO_FUNC_MASK(3));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Speaker amp GPIO func setup failed: %s", esp_err_to_name(err));
        return err;
    }

    err = m5pm1_update_reg(M5PM1_REG_GPIO_MODE, M5PM1_SPK_PWR_BIT, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Speaker amp GPIO output setup failed: %s", esp_err_to_name(err));
        return err;
    }

    err = m5pm1_update_reg(M5PM1_REG_GPIO_DRV, 0, M5PM1_SPK_PWR_BIT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Speaker amp GPIO drive setup failed: %s", esp_err_to_name(err));
        return err;
    }

    err = m5pm1_update_reg(M5PM1_REG_GPIO_OUT,
                           enabled ? M5PM1_SPK_PWR_BIT : 0,
                           enabled ? 0 : M5PM1_SPK_PWR_BIT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Speaker amp %s failed: %s",
                 enabled ? "enable" : "disable", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "Speaker amp %s", enabled ? "on" : "off");
    }
    return err;
}

static esp_err_t __attribute__((unused)) m5pm1_aw8737a_set_mode(uint8_t mode)
{
    if (mode > 3) {
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * Official M5PM1 exposes AW8737A gain through register 0x53:
     * [7] refresh, [6:5] pulse count, [4:0] PM1 GPIO number.
     */
    esp_err_t err = m5pm1_update_reg(M5PM1_REG_GPIO_FUNC0, 0, M5PM1_GPIO_FUNC_MASK(M5PM1_AW8737A_PIN));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AW8737A GPIO func setup failed: %s", esp_err_to_name(err));
        return err;
    }

    err = m5pm1_update_reg(M5PM1_REG_GPIO_MODE, M5PM1_SPK_PWR_BIT, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AW8737A GPIO output setup failed: %s", esp_err_to_name(err));
        return err;
    }

    err = m5pm1_update_reg(M5PM1_REG_GPIO_DRV, 0, M5PM1_SPK_PWR_BIT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AW8737A GPIO drive setup failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t reg_value = (uint8_t)((mode << M5PM1_AW8737A_PULSE_SHIFT) | M5PM1_AW8737A_PIN);
    err = m5pm1_write_reg(M5PM1_REG_AW8737A_PULSE, reg_value);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AW8737A pulse config failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t actual = 0;
    err = m5pm1_read_reg(M5PM1_REG_AW8737A_PULSE, &actual);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AW8737A pulse readback failed: %s", esp_err_to_name(err));
        return err;
    }
    if ((actual & M5PM1_AW8737A_REG_MASK) != reg_value) {
        ESP_LOGW(TAG, "AW8737A pulse readback mismatch: expected=0x%02x actual=0x%02x",
                 reg_value, actual);
        return ESP_FAIL;
    }

    err = m5pm1_write_reg(M5PM1_REG_AW8737A_PULSE,
                          reg_value | M5PM1_AW8737A_REFRESH_BIT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AW8737A pulse refresh failed: %s", esp_err_to_name(err));
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_LOGI(TAG, "AW8737A mode %u refreshed on PM1_G3", mode);
    return ESP_OK;
}

static void m5pm1_lcd_power_on(void)
{
    uint8_t chip_id_l = 0;
    uint8_t chip_id_h = 0;
    esp_err_t err_l = m5pm1_read_reg(0x00, &chip_id_l);
    esp_err_t err_h = m5pm1_read_reg(0x01, &chip_id_h);
    if (err_l != ESP_OK || err_h != ESP_OK) {
        ESP_LOGW(TAG, "M5PM1 not responding at 0x%02x (err=%s/%s)",
                 M5PM1_I2C_ADDR, esp_err_to_name(err_l), esp_err_to_name(err_h));
        return;
    }

    ESP_LOGI(TAG, "M5PM1 detected, id=0x%02x%02x", chip_id_h, chip_id_l);

    ESP_ERROR_CHECK(m5pm1_update_reg(M5PM1_REG_PWR_CFG,
                                     M5PM1_PWR_CFG_LDO_EN | M5PM1_PWR_CFG_LED_CTRL,
                                     0));
    ESP_ERROR_CHECK(m5pm1_update_reg(M5PM1_REG_HOLD_CFG,
                                     M5PM1_HOLD_CFG_LDO_HOLD,
                                     0));

    /* PM1_G2 is the StickS3 L3B/LCD power enable. */
    ESP_ERROR_CHECK(m5pm1_update_reg(M5PM1_REG_GPIO_FUNC0, 0, M5PM1_GPIO_FUNC_MASK(2)));
    ESP_ERROR_CHECK(m5pm1_update_reg(M5PM1_REG_GPIO_MODE, M5PM1_LCD_PWR_BIT, 0));
    ESP_ERROR_CHECK(m5pm1_update_reg(M5PM1_REG_GPIO_DRV, 0, M5PM1_LCD_PWR_BIT));
    ESP_ERROR_CHECK(m5pm1_update_reg(M5PM1_REG_GPIO_OUT, M5PM1_LCD_PWR_BIT, 0));

    /* PM1_G3 controls the AW8737 speaker amplifier. Keep it off by default. */
    ESP_ERROR_CHECK(m5pm1_speaker_amp_set(false));

    /*
     * The PMIC can keep state across battery-powered resets. Disabling its
     * I2C idle sleep keeps later PMIC communication predictable.
     */
    ESP_ERROR_CHECK(m5pm1_write_reg(M5PM1_REG_I2C_CFG, 0x00));
    vTaskDelay(pdMS_TO_TICKS(100));
}

static void m5pm1_lcd_power_off(void)
{
    esp_err_t err = m5pm1_update_reg(M5PM1_REG_GPIO_OUT, 0, M5PM1_LCD_PWR_BIT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "LCD power off failed: %s", esp_err_to_name(err));
    }
}

static void m5pm1_power_off(void)
{
    ESP_LOGI(TAG, "M5PM1 power off: SYS_CMD power-off");
    (void)m5pm1_speaker_amp_set(false);
    esp_err_t err = m5pm1_write_reg(M5PM1_REG_SYS_CMD, M5PM1_SYS_CMD_POWER_OFF);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "M5PM1 SYS_CMD power-off failed: %s", esp_err_to_name(err));
    }

    vTaskDelay(pdMS_TO_TICKS(500));

    ESP_LOGW(TAG, "M5PM1 SYS_CMD returned; falling back to LDO hold release");
    err = m5pm1_update_reg(M5PM1_REG_PWR_CFG,
                           0,
                           M5PM1_PWR_CFG_LED_CTRL | M5PM1_PWR_CFG_LDO_EN);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Disable LED/LDO failed: %s", esp_err_to_name(err));
    }

    vTaskDelay(pdMS_TO_TICKS(50));

    err = m5pm1_update_reg(M5PM1_REG_HOLD_CFG, 0, M5PM1_HOLD_CFG_LDO_HOLD);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Release LDO hold failed: %s", esp_err_to_name(err));
    }
}

static esp_err_t battery_read_voltage_mv(uint8_t reg_l, int *voltage_mv)
{
    uint8_t data[2] = {0};
    esp_err_t err = m5pm1_read_regs(reg_l, data, sizeof(data));
    if (err != ESP_OK) {
        return err;
    }

    *voltage_mv = ((int)data[1] << 8) | data[0];
    return *voltage_mv > 0 ? ESP_OK : ESP_FAIL;
}

static int battery_clamp_percent(int level)
{
    if (level < 0) {
        return 0;
    }
    if (level > 100) {
        return 100;
    }
    return level;
}

static int battery_percent_from_mv(int battery_mv)
{
    return battery_clamp_percent(
        (battery_mv - BATTERY_EMPTY_MV) * 100 /
        (BATTERY_FULL_MV - BATTERY_EMPTY_MV));
}

static int battery_smooth_percent(int current, int raw, int step)
{
    if (current < 0) {
        return raw;
    }

    if (raw > current + step) {
        return current + step;
    }
    if (raw < current - step) {
        return current - step;
    }
    return raw;
}

static int battery_update_display_bars(int current_bars, int level_percent, bool charging)
{
    int bars = current_bars < 0 ? (level_percent + 19) / 20 : current_bars;

    if (bars == 0) {
        if (level_percent >= BATTERY_BAR_ZERO_UP_PERCENT) {
            bars = 1;
        }
        return bars;
    }

    if (bars == 1 && level_percent <= BATTERY_BAR_ZERO_DOWN_PERCENT) {
        return 0;
    }

    while (bars < 5 && level_percent > bars * 20 + BATTERY_BAR_HYST_PERCENT) {
        bars++;
    }
    while (bars > 1 && level_percent <= (bars - 1) * 20 - BATTERY_BAR_HYST_PERCENT) {
        bars--;
    }
    if (charging && bars > BATTERY_CHARGING_MAX_BARS) {
        bars = BATTERY_CHARGING_MAX_BARS;
    }
    return bars;
}

static esp_err_t battery_read_status(int *raw_percent,
                                     bool *charging,
                                     bool *usb_powered,
                                     int *battery_mv_out,
                                     int *vbus_mv_out)
{
    int battery_mv = 0;
    esp_err_t err = battery_read_voltage_mv(M5PM1_REG_BAT_L, &battery_mv);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t gpio_in = 0;
    err = m5pm1_read_reg(M5PM1_REG_GPIO_IN, &gpio_in);
    if (err != ESP_OK) {
        return err;
    }

    int vbus_mv = 0;
    err = battery_read_voltage_mv(M5PM1_REG_VIN_L, &vbus_mv);
    if (err != ESP_OK) {
        vbus_mv = 0;
    }

    *raw_percent = battery_percent_from_mv(battery_mv);
    *charging = (gpio_in & BIT(0)) == 0;
    *usb_powered = vbus_mv > BATTERY_USB_PRESENT_MV;
    *battery_mv_out = battery_mv;
    *vbus_mv_out = vbus_mv;
    return ESP_OK;
}

static bool battery_update_if_due(uint32_t now, bool force)
{
    if (!force && !time_reached(now, battery_next_refresh_ms)) {
        return false;
    }

    int raw_percent = 0;
    int battery_mv = 0;
    int vbus_mv = 0;
    bool charging = false;
    bool usb_powered = false;
    esp_err_t err = battery_read_status(&raw_percent, &charging, &usb_powered,
                                        &battery_mv, &vbus_mv);
    if (err == ESP_OK) {
        bool was_external_powered = battery_charging || battery_usb_powered;
        bool external_powered = charging || usb_powered;
        if (battery_level_percent < 0 || (was_external_powered && !external_powered)) {
            battery_level_percent = raw_percent;
        } else {
            int smooth_step = external_powered
                ? BATTERY_EXTERNAL_SMOOTH_STEP_PERCENT
                : BATTERY_SMOOTH_STEP_PERCENT;
            battery_level_percent = battery_smooth_percent(battery_level_percent,
                                                           raw_percent,
                                                           smooth_step);
        }
        battery_display_bars = battery_update_display_bars(battery_display_bars,
                                                           battery_level_percent,
                                                           charging);
        battery_charging = charging;
        battery_usb_powered = usb_powered;
        ESP_LOGD(TAG, "Battery display=%d%% raw=%d%% bars=%d bat=%dmV vbus=%dmV charging=%d usb=%d",
                 battery_level_percent, raw_percent, battery_display_bars,
                 battery_mv, vbus_mv, charging, usb_powered);
    } else {
        ESP_LOGW(TAG, "Battery read failed: %s", esp_err_to_name(err));
    }

    battery_next_refresh_ms = now + BATTERY_REFRESH_MS;
    return err == ESP_OK;
}

static void lcd_reset(void)
{
    gpio_set_direction(PIN_LCD_RST, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
}

/* ================================================================
 * ST7789 helper: send command byte
 * ================================================================ */
static void st7789_cmd(uint8_t cmd)
{
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &cmd,
        .user = (void *)0,  // 0 = command mode
    };
    spi_device_polling_transmit(spi_dev, &t);
}

/* ================================================================
 * ST7789 helper: send data byte(s)
 * ================================================================ */
static void st7789_data(const uint8_t *data, size_t len)
{
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
        .user = (void *)1,  // 1 = data mode
    };
    spi_device_polling_transmit(spi_dev, &t);
}

/* ================================================================
 * SPI pre-transmit callback: set DC pin for command vs data
 * ================================================================ */
static void spi_pre_transfer_callback(spi_transaction_t *t)
{
    int dc = (int)(uintptr_t)t->user;
    gpio_set_level(PIN_LCD_DC, dc);
}

/* ================================================================
 * Set ST7789 drawing window
 * ================================================================ */
static void st7789_set_window(uint16_t xs, uint16_t ys, uint16_t xe, uint16_t ye)
{
    uint8_t buf[4];
    xs += LCD_OFFSET_X;
    xe += LCD_OFFSET_X;
    ys += LCD_OFFSET_Y;
    ye += LCD_OFFSET_Y;

    st7789_cmd(ST7789_CASET);
    buf[0] = xs >> 8; buf[1] = xs & 0xFF;
    buf[2] = xe >> 8; buf[3] = xe & 0xFF;
    st7789_data(buf, 4);

    st7789_cmd(ST7789_RASET);
    buf[0] = ys >> 8; buf[1] = ys & 0xFF;
    buf[2] = ye >> 8; buf[3] = ye & 0xFF;
    st7789_data(buf, 4);

    st7789_cmd(ST7789_RAMWR);
}

/* ================================================================
 * Fill entire screen with one color (RGB565)
 * ================================================================ */
static void st7789_fill_screen(uint16_t color)
{
    st7789_set_window(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);

    uint8_t hi = color >> 8;
    uint8_t lo = color & 0xFF;

    /* Send pixels in chunks to avoid huge transactions */
    uint16_t total = LCD_WIDTH * LCD_HEIGHT;
    uint8_t buf[480];  // 240 pixels per chunk
    for (int i = 0; i < 240; i++) {
        buf[i * 2]     = hi;
        buf[i * 2 + 1] = lo;
    }

    while (total > 0) {
        uint16_t chunk = (total > 240) ? 240 : total;
        st7789_data(buf, chunk * 2);
        total -= chunk;
    }
}

/* ================================================================
 * Draw a 5x7 glyph at (x,y) in given color
 * ================================================================ */
static void draw_glyph(int x, int y, uint8_t c, uint16_t color, uint16_t bg)
{
    if (c < 32 || c > 126) c = 32;
    const uint8_t *glyph = font5x7[c - 32];

    const int glyph_w = 6 * TEXT_SCALE;
    const int glyph_h = 7 * TEXT_SCALE;
    st7789_set_window(x, y, x + glyph_w - 1, y + glyph_h - 1);

    uint8_t buf[6 * TEXT_SCALE * 7 * TEXT_SCALE * 2];
    size_t idx = 0;

    for (int row = 0; row < 7; row++) {
        for (int sy = 0; sy < TEXT_SCALE; sy++) {
            for (int col = 0; col < 6; col++) {
                uint16_t px = bg;
                if (col < 5 && ((glyph[col] >> row) & 0x01)) {
                    px = color;
                }
                for (int sx = 0; sx < TEXT_SCALE; sx++) {
                    buf[idx++] = px >> 8;
                    buf[idx++] = px & 0xFF;
                }
            }
        }
    }

    st7789_data(buf, sizeof(buf));
}

/* ================================================================
 * Draw a string at (x,y) in given color
 * ================================================================ */
static void draw_string(int x, int y, const char *str, uint16_t color, uint16_t bg)
{
    while (*str) {
        draw_glyph(x, y, (uint8_t)*str, color, bg);
        x += 6 * TEXT_SCALE;  // 5px glyph + 1px spacing, scaled
        str++;
    }
}

static void __attribute__((unused)) lcd_show_message(const char *msg, uint16_t color)
{
    const uint16_t black = 0x0000;
    st7789_fill_screen(black);

    int text_w = strlen(msg) * 6 * TEXT_SCALE;
    int text_h = 7 * TEXT_SCALE;
    int x = (LCD_WIDTH - text_w) / 2;
    int y = (LCD_HEIGHT - text_h) / 2;
    if (x < 0) {
        x = 0;
    }

    draw_string(x, y, msg, color, black);
}

static void st7789_write_rgb565_values(const uint16_t *pixels, uint16_t count)
{
    uint8_t buf[480];  /* 240 RGB565 pixels */

    while (count > 0) {
        uint16_t chunk = (count > 240) ? 240 : count;
        for (uint16_t i = 0; i < chunk; i++) {
            uint16_t px = pixels[i];
            buf[i * 2] = (uint8_t)(px >> 8);
            buf[i * 2 + 1] = (uint8_t)(px & 0xFF);
        }
        st7789_data(buf, chunk * 2);
        pixels += chunk;
        count = (uint16_t)(count - chunk);
    }
}

static void st7789_write_rgb565_color(uint16_t color, uint16_t count)
{
    uint8_t hi = (uint8_t)(color >> 8);
    uint8_t lo = (uint8_t)(color & 0xFF);
    uint8_t buf[480];  /* 240 RGB565 pixels */

    for (int i = 0; i < 240; i++) {
        buf[i * 2] = hi;
        buf[i * 2 + 1] = lo;
    }

    while (count > 0) {
        uint16_t chunk = (count > 240) ? 240 : count;
        st7789_data(buf, chunk * 2);
        count = (uint16_t)(count - chunk);
    }
}

static void lcd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (w == 0 || h == 0 || x >= LCD_WIDTH || y >= LCD_HEIGHT) {
        return;
    }
    if (x + w > LCD_WIDTH) {
        w = LCD_WIDTH - x;
    }
    if (y + h > LCD_HEIGHT) {
        h = LCD_HEIGHT - y;
    }

    st7789_set_window(x, y, x + w - 1, y + h - 1);
    st7789_write_rgb565_color(color, (uint16_t)(w * h));
}

static bool lcd_battery_rect_active(void)
{
    return battery_overlay_drawn && battery_level_percent >= 0;
}

static bool lcd_span_intersects_battery(uint16_t x, uint16_t y, uint16_t count)
{
    if (!lcd_battery_rect_active()) {
        return false;
    }
    if (y < BATTERY_PROTECT_Y || y >= BATTERY_PROTECT_Y + BATTERY_PROTECT_H) {
        return false;
    }
    return x < BATTERY_PROTECT_X + BATTERY_PROTECT_W &&
           x + count > BATTERY_PROTECT_X;
}

static void lcd_write_row_span_clipped_pixels(uint16_t x,
                                              uint16_t y,
                                              uint16_t count,
                                              const uint16_t *pixels)
{
    if (count == 0) {
        return;
    }
    if (!lcd_span_intersects_battery(x, y, count)) {
        st7789_set_window(x, y, x + count - 1, y);
        st7789_write_rgb565_values(pixels, count);
        return;
    }

    uint16_t span_end = (uint16_t)(x + count);
    uint16_t protected_start = BATTERY_PROTECT_X;
    uint16_t protected_end = BATTERY_PROTECT_X + BATTERY_PROTECT_W;

    if (x < protected_start) {
        uint16_t left_count = (uint16_t)(protected_start - x);
        st7789_set_window(x, y, protected_start - 1, y);
        st7789_write_rgb565_values(pixels, left_count);
    }
    if (span_end > protected_end) {
        uint16_t right_x = protected_end;
        uint16_t right_count = (uint16_t)(span_end - protected_end);
        st7789_set_window(right_x, y, span_end - 1, y);
        st7789_write_rgb565_values(pixels + (right_x - x), right_count);
    }
}

static void lcd_draw_battery_overlay(void)
{
    if (battery_level_percent < 0) {
        return;
    }

    const uint16_t bg = 0x2128;       /* dark UI background approximation */
    const uint16_t shell_battery = 0xF5EB;   /* warm amber */
    const uint16_t shell_external = 0x87FF;  /* pale cyan */
    const uint16_t fill_ok = 0xFEAF;         /* soft star-gold */
    const uint16_t fill_low = 0xFC0D;        /* warm coral */
    const uint16_t fill_external = 0x57FF;   /* external power cyan */
    const bool external_powered = battery_charging || battery_usb_powered;
    const uint16_t shell = external_powered ? shell_external : shell_battery;
    const uint16_t fill = external_powered ? fill_external :
        (battery_level_percent <= 20 ? fill_low : fill_ok);

    const uint16_t x = BATTERY_ICON_X;
    const uint16_t y = BATTERY_ICON_Y;
    const uint16_t w = BATTERY_ICON_W;
    const uint16_t h = BATTERY_ICON_H;
    const uint16_t tip_y = y + (h - BATTERY_TIP_H) / 2;
    const uint16_t filled_bars = (uint16_t)(battery_display_bars < 0 ? 0 : battery_display_bars);

    lcd_fill_rect(BATTERY_PROTECT_X,
                  BATTERY_PROTECT_Y,
                  BATTERY_PROTECT_W,
                  BATTERY_PROTECT_H,
                  bg);

    lcd_fill_rect(x, y, w, 1, shell);
    lcd_fill_rect(x, y + h - 1, w, 1, shell);
    lcd_fill_rect(x, y, 1, h, shell);
    lcd_fill_rect(x + w - 1, y, 1, h, shell);
    lcd_fill_rect(x + w, tip_y, BATTERY_TIP_W, BATTERY_TIP_H, shell);

    lcd_fill_rect(x + 1, y + 1, w - 2, h - 2, bg);
    for (uint16_t i = 0; i < filled_bars && i < 5; i++) {
        lcd_fill_rect(x + 2 + i * 3, y + 2, 2, 6, fill);
    }

    battery_overlay_drawn = true;
}

static void lcd_draw_rle_image(const ui_rle_image_t *image)
{
    uint16_t row[LCD_WIDTH];
    uint16_t x = 0;
    uint16_t y = 0;

    for (uint16_t i = 0; i < image->run_count; i++) {
        uint16_t remaining = image->runs[i].count;
        uint16_t color = image->runs[i].color;

        while (remaining > 0) {
            uint16_t row_remaining = (uint16_t)(image->width - x);
            uint16_t chunk = remaining < row_remaining ? remaining : row_remaining;

            for (uint16_t j = 0; j < chunk; j++) {
                row[x + j] = color;
            }

            x = (uint16_t)(x + chunk);
            remaining = (uint16_t)(remaining - chunk);

            if (x == image->width) {
                lcd_write_row_span_clipped_pixels(0, y, image->width, row);
                x = 0;
                y++;
            }
        }
    }
}

static void lcd_apply_patch(const ui_patch_t *patch)
{
    const uint16_t *pixels = patch->pixels;

    for (uint16_t i = 0; i < patch->span_count; i++) {
        uint16_t offset = patch->spans[i].offset;
        uint16_t count = patch->spans[i].count;
        uint16_t x = (uint16_t)(offset % LCD_WIDTH);
        uint16_t y = (uint16_t)(offset / LCD_WIDTH);

        lcd_write_row_span_clipped_pixels(x, y, count, pixels);
        pixels += count;
    }
}

static bool time_reached(uint32_t now, uint32_t due)
{
    return (int32_t)(now - due) >= 0;
}

static void lcd_backlight_set_dimmed(bool dimmed)
{
    if (lcd_backlight_dimmed == dimmed) {
        return;
    }

    uint32_t duty = dimmed ? LCD_BL_DUTY_DIM : LCD_BL_DUTY_FULL;
    ESP_ERROR_CHECK(ledc_set_duty(LCD_BL_LEDC_MODE, LCD_BL_LEDC_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LCD_BL_LEDC_MODE, LCD_BL_LEDC_CHANNEL));
    lcd_backlight_dimmed = dimmed;
}

static void lcd_backlight_set_duty(uint32_t duty)
{
    ESP_ERROR_CHECK(ledc_set_duty(LCD_BL_LEDC_MODE, LCD_BL_LEDC_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LCD_BL_LEDC_MODE, LCD_BL_LEDC_CHANNEL));
}

static void lcd_note_button_activity(uint32_t now)
{
    lcd_last_button_activity_ms = now;
    lcd_backlight_set_dimmed(false);
}

static void app_note_user_activity(uint32_t now)
{
    auto_shutdown_last_activity_ms = now;
    auto_shutdown_warning_active = false;
    lcd_note_button_activity(now);
}

static void lcd_backlight_tick(uint32_t now)
{
    if (!lcd_backlight_dimmed &&
        time_reached(now, lcd_last_button_activity_ms + LCD_IDLE_DIM_MS)) {
        lcd_backlight_set_dimmed(true);
    }
}

static void lcd_backlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LCD_BL_LEDC_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LCD_BL_LEDC_TIMER,
        .freq_hz = LCD_BL_LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    ledc_channel_config_t channel = {
        .gpio_num = PIN_LCD_BL,
        .speed_mode = LCD_BL_LEDC_MODE,
        .channel = LCD_BL_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LCD_BL_LEDC_TIMER,
        .duty = LCD_BL_DUTY_FULL,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
    lcd_backlight_dimmed = false;
}

static void lcd_ui_set_mode(lcd_ui_mode_t mode, uint32_t now)
{
    if (lcd_ui_mode_valid && lcd_ui_mode == mode) {
        return;
    }

    lcd_ui_mode = mode;
    lcd_ui_mode_valid = true;
    lcd_ui_frame = 0;
    lcd_ui_rec_overlay_on = false;

    switch (mode) {
    case LCD_UI_DISCONNECTED:
        lcd_draw_rle_image(&ui_img_disconnected);
        break;

    case LCD_UI_PAIRING:
        lcd_draw_rle_image(&ui_pairing_base);
        lcd_ui_next_frame_ms = now + ui_pairing_frame_durations_ms[0];
        break;

    case LCD_UI_CONNECTED:
        lcd_draw_rle_image(&ui_pairing_base);
        break;

    case LCD_UI_RECORDING:
        lcd_draw_rle_image(&ui_recording_base);
        lcd_ui_rec_overlay_on = true;
        lcd_apply_patch(&ui_rec_overlay_on_patches[0]);
        lcd_ui_next_frame_ms = now + ui_recording_frame_durations_ms[0];
        lcd_ui_next_rec_overlay_ms = now + 560;
        break;
    }

    lcd_draw_battery_overlay();
}

static void lcd_ui_tick(uint32_t now)
{
    if (!lcd_ui_mode_valid) {
        return;
    }

    if (lcd_ui_mode == LCD_UI_PAIRING) {
        while (time_reached(now, lcd_ui_next_frame_ms)) {
            lcd_ui_frame = (uint8_t)((lcd_ui_frame + 1) % UI_PAIRING_FRAME_COUNT);
            lcd_apply_patch(&ui_pairing_patches[lcd_ui_frame]);
            lcd_ui_next_frame_ms += ui_pairing_frame_durations_ms[lcd_ui_frame];
        }
        return;
    }

    if (lcd_ui_mode != LCD_UI_RECORDING) {
        return;
    }

    bool updated = false;
    while (time_reached(now, lcd_ui_next_frame_ms)) {
        lcd_ui_frame = (uint8_t)((lcd_ui_frame + 1) % UI_RECORDING_FRAME_COUNT);
        lcd_apply_patch(&ui_recording_patches[lcd_ui_frame]);
        if (lcd_ui_rec_overlay_on) {
            lcd_apply_patch(&ui_rec_overlay_on_patches[lcd_ui_frame]);
        }
        lcd_ui_next_frame_ms += ui_recording_frame_durations_ms[lcd_ui_frame];
        updated = true;
    }

    while (time_reached(now, lcd_ui_next_rec_overlay_ms)) {
        if (lcd_ui_rec_overlay_on) {
            lcd_apply_patch(&ui_rec_overlay_off_patches[lcd_ui_frame]);
            lcd_ui_rec_overlay_on = false;
        } else {
            lcd_apply_patch(&ui_rec_overlay_on_patches[lcd_ui_frame]);
            lcd_ui_rec_overlay_on = true;
        }
        lcd_ui_next_rec_overlay_ms += 560;
        updated = true;
    }

    (void)updated;
}

static lcd_ui_mode_t lcd_ui_mode_for_state(bool connected)
{
    if (audio_recorder_is_recording()) {
        return LCD_UI_RECORDING;
    }
    if (ble_pairing_ui_requested) {
        return LCD_UI_PAIRING;
    }
    if (connected) {
        return LCD_UI_CONNECTED;
    }
    return ble_pairing_ui_requested ? LCD_UI_PAIRING : LCD_UI_DISCONNECTED;
}

/* ================================================================
 * ST7789 initialization sequence
 * ================================================================ */
static void st7789_init(void)
{
    st7789_cmd(ST7789_SWRESET);
    vTaskDelay(pdMS_TO_TICKS(150));

    st7789_cmd(ST7789_SLPOUT);   // Sleep out
    vTaskDelay(pdMS_TO_TICKS(120));

    /* Color mode: 16-bit (RGB565) */
    st7789_cmd(ST7789_COLMOD);
    {
        uint8_t d = 0x55;  // 16-bit color
        st7789_data(&d, 1);
    }

    /* Memory access control: native 135x240 orientation, RGB */
    st7789_cmd(ST7789_MADCTL);
    {
        uint8_t d = 0;
        st7789_data(&d, 1);
    }

    /* Inversion ON (ST7789 typical) */
    st7789_cmd(ST7789_INVON);

    /* Normal display mode */
    st7789_cmd(ST7789_NORON);
    vTaskDelay(pdMS_TO_TICKS(10));

    /* Display ON */
    st7789_cmd(ST7789_DISPON);
    vTaskDelay(pdMS_TO_TICKS(100));
}

/* ================================================================
 * SPI initialization
 * ================================================================ */
static void spi_init(void)
{
    gpio_set_direction(PIN_LCD_DC, GPIO_MODE_OUTPUT);

    spi_bus_config_t bus_cfg = {
        .mosi_io_num     = PIN_LCD_MOSI,
        .miso_io_num     = -1,
        .sclk_io_num     = PIN_LCD_SCLK,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = LCD_WIDTH * LCD_HEIGHT * 2 + 32,
    };

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = 40000000,
        .mode           = 0,           // SPI mode 0
        .spics_io_num   = PIN_LCD_CS,
        .queue_size     = 7,
        .pre_cb         = spi_pre_transfer_callback,
    };

    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev_cfg, &spi_dev));
}

static void nvs_init_or_erase(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

static bool auto_shutdown_external_powered(uint32_t now, bool force)
{
    if (force) {
        (void)battery_update_if_due(now, true);
    }
    return battery_usb_powered || battery_charging;
}

static void auto_shutdown_power_off(uint32_t now)
{
    if (audio_recorder_is_recording()) {
        auto_shutdown_warning_active = false;
        auto_shutdown_last_activity_ms = now;
        return;
    }
    if (auto_shutdown_external_powered(now, true)) {
        ESP_LOGI(TAG, "Skip auto shutdown on USB/charging power");
        auto_shutdown_warning_active = false;
        auto_shutdown_last_activity_ms = now;
        return;
    }
    if (gpio_get_level(PIN_BTN_FRONT) == 0) {
        ESP_LOGI(TAG, "Skip auto shutdown: front button pressed");
        auto_shutdown_warning_active = false;
        auto_shutdown_last_activity_ms = now;
        return;
    }

    ESP_LOGI(TAG, "Auto shutdown: powering off via M5PM1");
    (void)m5pm1_speaker_amp_set(false);
    lcd_backlight_set_duty(0);
    m5pm1_lcd_power_off();
    vTaskDelay(pdMS_TO_TICKS(50));
    m5pm1_power_off();

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static void auto_shutdown_play_warning_beep(void)
{
    esp_err_t err = m5pm1_speaker_amp_set(true);
    if (err != ESP_OK) {
        return;
    }

    err = audio_recorder_play_shutdown_beep();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Auto shutdown warning beep failed: %s", esp_err_to_name(err));
    }

    vTaskDelay(pdMS_TO_TICKS(20));
    (void)m5pm1_speaker_amp_set(false);
}

static void auto_shutdown_tick(uint32_t now)
{
    if (audio_recorder_is_recording() || auto_shutdown_external_powered(now, false)) {
        auto_shutdown_warning_active = false;
        auto_shutdown_last_activity_ms = now;
        return;
    }

    if (!auto_shutdown_warning_active) {
        if (!time_reached(now, auto_shutdown_last_activity_ms + AUTO_SHUTDOWN_IDLE_MS)) {
            return;
        }

        ESP_LOGI(TAG, "Auto shutdown: power off in %d ms",
                 AUTO_SHUTDOWN_WARNING_MS);
        auto_shutdown_warning_active = true;
        auto_shutdown_deadline_ms = now + AUTO_SHUTDOWN_WARNING_MS;
        auto_shutdown_play_warning_beep();
        return;
    }

    if (time_reached(now, auto_shutdown_deadline_ms)) {
        auto_shutdown_power_off(now);
    }
}

static void handle_button_event(const btn_event_t *evt)
{
    switch (evt->type) {
    case BTN_EVT_SHORT_PRESS:
        ESP_LOGI(TAG, "Front short press -> Enter");
        ble_hid_send_key(HID_KEY_ENTER);
        break;

    case BTN_EVT_FRONT_DOUBLE_CLICK:
        ESP_LOGI(TAG, "Front double click -> BLE re-advertise");
        ble_pairing_ui_requested = true;
        ble_pairing_ui_saw_disconnect = false;
        lcd_ui_set_mode(LCD_UI_PAIRING, evt->timestamp_ms);
        ble_hid_readvertise();
        break;

    case BTN_EVT_SINGLE_CLICK:
        ESP_LOGI(TAG, "Side single click -> Down");
        ble_hid_send_key(HID_KEY_DOWN_ARROW);
        break;

    case BTN_EVT_DOUBLE_CLICK:
        ESP_LOGI(TAG, "Side double click -> Esc");
        ble_hid_send_key(HID_KEY_ESC);
        break;

    case BTN_EVT_SIDE_LONG_PRESS_START:
        ESP_LOGI(TAG, "Side long press start -> hold Down");
        ble_hid_key_press(HID_KEY_DOWN_ARROW);
        break;

    case BTN_EVT_SIDE_LONG_PRESS_END:
        ESP_LOGI(TAG, "Side long press end -> release Down");
        ble_hid_key_release();
        break;

    case BTN_EVT_LONG_PRESS_START: {
        ESP_LOGI(TAG, "Front long press start -> PCM recording");
        esp_err_t start_err = audio_recorder_start();
        if (start_err != ESP_OK) {
            ESP_LOGE(TAG, "audio_recorder_start failed: %s", esp_err_to_name(start_err));
        } else {
            lcd_ui_set_mode(LCD_UI_RECORDING, evt->timestamp_ms);
        }
        break;
    }

    case BTN_EVT_LONG_PRESS_END:
        ESP_LOGI(TAG, "Front long press end -> stop PCM recording");
        audio_recorder_stop();
        lcd_ui_set_mode(lcd_ui_mode_for_state(ble_hid_is_connected()), evt->timestamp_ms);
        break;

    default:
        ESP_LOGW(TAG, "Unknown button event %d", evt->type);
        break;
    }
}

/* ================================================================
 * Main
 * ================================================================ */
void app_main(void)
{
    ESP_LOGI(TAG, "Starting Phase 1 BLE HID firmware...");

    /* Init PMU first: StickS3 uses M5PM1 PM1_G2 for LCD panel power. */
    i2c_init();
    i2c_scan();
    m5pm1_lcd_power_on();

    /* Backlight ON at full brightness. */
    lcd_backlight_init();

    lcd_reset();

    /* Init SPI + ST7789 */
    spi_init();
    st7789_init();

    ESP_LOGI(TAG, "LCD initialized.");
    uint32_t boot_now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    lcd_last_button_activity_ms = boot_now;
    auto_shutdown_last_activity_ms = boot_now;
    battery_update_if_due(boot_now, true);
    lcd_ui_set_mode(LCD_UI_DISCONNECTED, boot_now);

    nvs_init_or_erase();
    ble_hid_init();
    esp_err_t audio_err = audio_recorder_init();
    if (audio_err != ESP_OK) {
        ESP_LOGE(TAG, "Audio recorder init failed: %s", esp_err_to_name(audio_err));
    }
    button_task_init();

    ESP_LOGI(TAG, "Phase 1 ready: pair as \"%s\"", BLE_DEVICE_NAME);

    while (1) {
        btn_event_t evt;
        if (xQueueReceive(button_event_queue, &evt, pdMS_TO_TICKS(5)) == pdTRUE) {
            app_note_user_activity(evt.timestamp_ms);
            handle_button_event(&evt);
        }

        bool connected = ble_hid_is_connected();
        uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

        if (ble_pairing_ui_requested) {
            if (!connected) {
                ble_pairing_ui_saw_disconnect = true;
            } else if (ble_pairing_ui_saw_disconnect) {
                ble_pairing_ui_requested = false;
                ble_pairing_ui_saw_disconnect = false;
            }
        } else if (connected) {
            ble_pairing_ui_requested = false;
        }

        lcd_ui_set_mode(lcd_ui_mode_for_state(connected), now);
        lcd_ui_tick(now);
        if (battery_update_if_due(now, false)) {
            lcd_draw_battery_overlay();
        }
        lcd_backlight_tick(now);
        auto_shutdown_tick(now);
    }
}
