#include "audio_recorder.h"

#include "audio/opus_codec.h"
#include "ble/ble_audio.h"
#include "config.h"

#include "driver/i2c.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/i2s_ll.h"
#include "soc/i2s_struct.h"

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "audio_rec";

#define I2C_MASTER_PORT I2C_NUM_1
#define I2C_TIMEOUT_MS  1000

#define ES8311_RESET_REG00       0x00
#define ES8311_CLK_MANAGER_REG01 0x01
#define ES8311_CLK_MANAGER_REG02 0x02
#define ES8311_CLK_MANAGER_REG03 0x03
#define ES8311_CLK_MANAGER_REG04 0x04
#define ES8311_CLK_MANAGER_REG05 0x05
#define ES8311_CLK_MANAGER_REG06 0x06
#define ES8311_CLK_MANAGER_REG07 0x07
#define ES8311_CLK_MANAGER_REG08 0x08
#define ES8311_SDPIN_REG09       0x09
#define ES8311_SDPOUT_REG0A      0x0A
#define ES8311_SYSTEM_REG0B      0x0B
#define ES8311_SYSTEM_REG0C      0x0C
#define ES8311_SYSTEM_REG0D      0x0D
#define ES8311_SYSTEM_REG0E      0x0E
#define ES8311_SYSTEM_REG10      0x10
#define ES8311_SYSTEM_REG11      0x11
#define ES8311_SYSTEM_REG12      0x12
#define ES8311_SYSTEM_REG13      0x13
#define ES8311_SYSTEM_REG14      0x14
#define ES8311_ADC_REG15         0x15
#define ES8311_ADC_REG16         0x16
#define ES8311_ADC_REG17         0x17
#define ES8311_ADC_REG1B         0x1B
#define ES8311_ADC_REG1C         0x1C
#define ES8311_DAC_REG31         0x31
#define ES8311_DAC_REG32         0x32
#define ES8311_DAC_REG37         0x37
#define ES8311_GPIO_REG44        0x44
#define ES8311_GP_REG45          0x45
#define ES8311_CHD1_REGFD        0xFD
#define ES8311_CHD2_REGFE        0xFE
#define ES8311_CHVER_REGFF       0xFF

#define ES8311_MCLK_MULTIPLE     I2S_MCLK_MULTIPLE_256
#define REC_TASK_STACK_BYTES     49152
#define REC_LOG_EVERY_FRAMES     25
#define PCM_SLOTS_PER_FRAME      2
#define OPUS_MAX_PACKET_BYTES    220
#define SPEAKER_SAMPLE_RATE      44100
#define BEEP_AMPLITUDE           700
#define BEEP_CHUNK_MS            20
#define BEEP_PATTERN_COUNT       5
#define SPEAKER_DMA_BUF_LEN      256
#define SPEAKER_DMA_BUF_COUNT    8
#define SPEAKER_CHUNK_FRAMES     (SPEAKER_SAMPLE_RATE * BEEP_CHUNK_MS / 1000)

typedef struct {
    uint32_t frames;
    uint32_t samples;
    uint32_t clipped;
    uint32_t zero_crossings;
    int16_t min;
    int16_t max;
    uint64_t abs_sum;
    int64_t sum;
} pcm_stats_t;

static i2s_chan_handle_t tx_chan;
static i2s_chan_handle_t rx_chan;
static TaskHandle_t rec_task_handle;
static volatile bool recording;
static bool initialized;
static audio_recorder_speaker_diag_t last_speaker_diag;
static int32_t speaker_pcm_chunk[SPEAKER_CHUNK_FRAMES];

static esp_err_t es8311_read_reg(uint8_t reg, uint8_t *value);

static void speaker_diag_read_regs(audio_recorder_speaker_diag_t *diag)
{
    (void)es8311_read_reg(ES8311_RESET_REG00, &diag->reg00);
    (void)es8311_read_reg(ES8311_CLK_MANAGER_REG01, &diag->reg01);
    (void)es8311_read_reg(ES8311_CLK_MANAGER_REG02, &diag->reg02);
    (void)es8311_read_reg(ES8311_SDPIN_REG09, &diag->reg09);
    (void)es8311_read_reg(ES8311_SYSTEM_REG0D, &diag->reg0d);
    (void)es8311_read_reg(ES8311_SYSTEM_REG12, &diag->reg12);
    (void)es8311_read_reg(ES8311_SYSTEM_REG13, &diag->reg13);
    (void)es8311_read_reg(ES8311_DAC_REG31, &diag->reg31);
    (void)es8311_read_reg(ES8311_DAC_REG32, &diag->reg32);
    (void)es8311_read_reg(ES8311_DAC_REG37, &diag->reg37);
}

static void speaker_diag_print(const audio_recorder_speaker_diag_t *diag)
{
    printf("SPK_DIAG seq=%lu wait=%d wake=%d i2s=%d en=%d wr=%d "
           "calls=%lu short=%lu frames=%lu bytes=%lu "
           "regs=00:%02x 01:%02x 02:%02x 09:%02x 0d:%02x 12:%02x 13:%02x 31:%02x 32:%02x 37:%02x "
           "restore=%d/%d/%d\n",
           (unsigned long)diag->sequence,
           diag->wait_err,
           diag->wake_err,
           diag->i2s_init_err,
           diag->enable_err,
           diag->write_err,
           (unsigned long)diag->write_calls,
           (unsigned long)diag->short_writes,
           (unsigned long)diag->frames_written,
           (unsigned long)diag->bytes_written,
           diag->reg00,
           diag->reg01,
           diag->reg02,
           diag->reg09,
           diag->reg0d,
           diag->reg12,
           diag->reg13,
           diag->reg31,
           diag->reg32,
           diag->reg37,
           diag->restore_i2s_err,
           diag->restore_enable_err,
           diag->restore_codec_err);
    fflush(stdout);
}
static bool i2s_channels_enabled;
static const uint8_t default_tone_wav[16] = {
    177, 219, 246, 255, 246, 219, 177, 128,
    79, 37, 10, 1, 10, 37, 79, 128,
};

static esp_err_t es8311_write_reg(uint8_t reg, uint8_t value)
{
    uint8_t data[2] = {reg, value};
    return i2c_master_write_to_device(
        I2C_MASTER_PORT,
        ES8311_I2C_ADDR,
        data,
        sizeof(data),
        pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}

static esp_err_t es8311_read_reg(uint8_t reg, uint8_t *value)
{
    return i2c_master_write_read_device(
        I2C_MASTER_PORT,
        ES8311_I2C_ADDR,
        &reg,
        1,
        value,
        1,
        pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}

static esp_err_t es8311_update_reg(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    uint8_t value = 0;
    ESP_RETURN_ON_ERROR(es8311_read_reg(reg, &value), TAG, "read reg 0x%02x", reg);
    value &= (uint8_t)~clear_bits;
    value |= set_bits;
    return es8311_write_reg(reg, value);
}

static esp_err_t es8311_config_sample_rate_16k_256fs(void)
{
    /*
     * Ported from Espressif ADF esp_codec_dev ES8311 coeff table:
     * MCLK = 16000 * 256 = 4.096 MHz, I2S normal/Philips, 16-bit.
     */
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG02, 0x00), TAG, "reg02");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG05, 0x00), TAG, "reg05");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG03, 0x10), TAG, "reg03");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG04, 0x20), TAG, "reg04");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG07, 0x00), TAG, "reg07");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG08, 0xFF), TAG, "reg08");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG06, 0x03), TAG, "reg06");
    return ESP_OK;
}

static esp_err_t es8311_codec_init(void)
{
    uint8_t chip_id1 = 0;
    uint8_t chip_id2 = 0;
    uint8_t chip_ver = 0;
    esp_err_t err = es8311_read_reg(ES8311_CHD1_REGFD, &chip_id1);
    err |= es8311_read_reg(ES8311_CHD2_REGFE, &chip_id2);
    err |= es8311_read_reg(ES8311_CHVER_REGFF, &chip_ver);
    ESP_RETURN_ON_ERROR(err, TAG, "read ES8311 chip id");
    ESP_LOGI(TAG, "ES8311 id=%02x %02x ver=%02x", chip_id1, chip_id2, chip_ver);

    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG0D, 0xFA), TAG, "power key");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_GPIO_REG44, 0x08), TAG, "gpio44");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_GPIO_REG44, 0x08), TAG, "gpio44 retry");

    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG01, 0x30), TAG, "clk01 pre");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG02, 0x00), TAG, "clk02 pre");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG03, 0x10), TAG, "clk03 pre");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_ADC_REG16, 0x24), TAG, "adc16 pre");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG04, 0x10), TAG, "clk04 pre");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG05, 0x00), TAG, "clk05 pre");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG0B, 0x00), TAG, "sys0b");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG0C, 0x00), TAG, "sys0c");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG10, 0x1F), TAG, "sys10");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG11, 0x7F), TAG, "sys11");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_RESET_REG00, 0x80), TAG, "reset");

    /* Slave mode, clocked by ESP32-S3 I2S MCLK/BCLK/LRCK. */
    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_RESET_REG00, 0x00, 0x40), TAG, "slave mode");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_CLK_MANAGER_REG01, 0x3F), TAG, "use mclk");
    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_CLK_MANAGER_REG06, 0x00, 0x20), TAG, "sclk polarity");

    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG13, 0x10), TAG, "sys13");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_ADC_REG1B, 0x0A), TAG, "adc1b");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_ADC_REG1C, 0x6A), TAG, "adc1c");
    /*
     * Espressif's ES8311 open path uses 0x58 by default. This enables the
     * internal reference signal used by the analog ADC path on common ES8311
     * boards; 0x08 can leave capture stuck at digital zero on StickS3.
     */
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_GPIO_REG44, 0x58), TAG, "internal ref");

    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_SDPIN_REG09, 0x0C, 0x03), TAG, "i2s input fmt");
    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_SDPOUT_REG0A, 0x0C, 0x03), TAG, "i2s output fmt");
    ESP_RETURN_ON_ERROR(es8311_config_sample_rate_16k_256fs(), TAG, "sample rate");

    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_SDPIN_REG09, 0x00, 0x40), TAG, "dac iface on");
    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_SDPOUT_REG0A, 0x00, 0x40), TAG, "adc iface on");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_ADC_REG17, 0xBF), TAG, "adc volume");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG0E, 0x02), TAG, "adc power");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG14, 0x1A), TAG, "analog mic");
    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_SYSTEM_REG14, 0x00, 0x40), TAG, "disable dmic");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG0D, 0x01), TAG, "power up");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_ADC_REG15, 0x40), TAG, "adc ramp");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_DAC_REG37, 0x08), TAG, "dac ramp");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_GP_REG45, 0x00), TAG, "gp");

    /*
     * 36 dB proved the mic path is alive but clipped heavily in the PCM smoke
     * test. Use 24 dB for the minimal recorder and tune again with real speech.
     */
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_ADC_REG16, 0x04), TAG, "mic gain");
    ESP_LOGI(TAG, "ES8311 configured for %d Hz mono PCM", AUDIO_SAMPLE_RATE);
    return ESP_OK;
}

static void es8311_dump_key_regs(void)
{
    const uint8_t regs[] = {
        ES8311_RESET_REG00, ES8311_CLK_MANAGER_REG01, ES8311_CLK_MANAGER_REG02,
        ES8311_CLK_MANAGER_REG03, ES8311_CLK_MANAGER_REG04, ES8311_CLK_MANAGER_REG05,
        ES8311_CLK_MANAGER_REG06, ES8311_CLK_MANAGER_REG07, ES8311_CLK_MANAGER_REG08,
        ES8311_SDPIN_REG09, ES8311_SDPOUT_REG0A, ES8311_SYSTEM_REG0D,
        ES8311_SYSTEM_REG0E, ES8311_SYSTEM_REG12, ES8311_SYSTEM_REG13,
        ES8311_SYSTEM_REG14, ES8311_ADC_REG15,
        ES8311_ADC_REG16, ES8311_ADC_REG17, ES8311_GPIO_REG44,
        ES8311_DAC_REG31, ES8311_DAC_REG32, ES8311_DAC_REG37,
    };
    char line[160];
    int used = 0;

    for (size_t i = 0; i < sizeof(regs); i++) {
        uint8_t value = 0;
        if (es8311_read_reg(regs[i], &value) != ESP_OK) {
            continue;
        }
        int n = snprintf(line + used, sizeof(line) - used,
                         "%02x=%02x ", regs[i], value);
        if (n < 0 || n >= (int)(sizeof(line) - used)) {
            ESP_LOGI(TAG, "ES8311 regs %s", line);
            used = 0;
            line[0] = '\0';
            n = snprintf(line, sizeof(line), "%02x=%02x ", regs[i], value);
        }
        used += n;
    }
    if (used > 0) {
        ESP_LOGI(TAG, "ES8311 regs %s", line);
    }
}

static esp_err_t i2s_rx_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = AUDIO_FRAME_SAMPLES;

    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &tx_chan, &rx_chan), TAG, "new duplex channel");

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK,
            .bclk = PIN_I2S_BCLK,
            .ws = PIN_I2S_LRCK,
            .dout = PIN_I2S_DIN,
            .din = PIN_I2S_DOUT,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = ES8311_MCLK_MULTIPLE;
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;

    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx_chan, &std_cfg), TAG, "std tx mode");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx_chan, &std_cfg), TAG, "std rx mode");
    i2s_chan_info_t info = {0};
    if (i2s_channel_get_info(rx_chan, &info) == ESP_OK) {
        ESP_LOGI(TAG, "I2S duplex RX mclk=%lu bclk=%lu total_dma=%lu",
                 (unsigned long)info.mclk_hz,
                 (unsigned long)info.bclk_hz,
                 (unsigned long)info.total_dma_buf_size);
    }
    return ESP_OK;
}

static esp_err_t i2s_channels_enable_all(void)
{
    if (i2s_channels_enabled) {
        return ESP_OK;
    }
    ESP_RETURN_ON_FALSE(tx_chan != NULL && rx_chan != NULL,
                        ESP_ERR_INVALID_STATE, TAG, "I2S channels unavailable");

    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx_chan), TAG, "enable tx");
    esp_err_t err = i2s_channel_enable(rx_chan);
    if (err != ESP_OK) {
        (void)i2s_channel_disable(tx_chan);
        return err;
    }

    i2s_channels_enabled = true;
    return ESP_OK;
}

static void i2s_channels_disable_all(void)
{
    if (!i2s_channels_enabled) {
        return;
    }

    esp_err_t rx_err = i2s_channel_disable(rx_chan);
    esp_err_t tx_err = i2s_channel_disable(tx_chan);
    if (rx_err != ESP_OK) {
        ESP_LOGW(TAG, "disable rx failed: %s", esp_err_to_name(rx_err));
    }
    if (tx_err != ESP_OK) {
        ESP_LOGW(TAG, "disable tx failed: %s", esp_err_to_name(tx_err));
    }
    i2s_channels_enabled = false;
}

static void i2s_capture_channels_delete(void)
{
    i2s_channels_disable_all();

    if (rx_chan != NULL) {
        esp_err_t err = i2s_del_channel(rx_chan);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "delete rx channel failed: %s", esp_err_to_name(err));
        }
        rx_chan = NULL;
    }
    if (tx_chan != NULL) {
        esp_err_t err = i2s_del_channel(tx_chan);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "delete tx channel failed: %s", esp_err_to_name(err));
        }
        tx_chan = NULL;
    }
}

static void calc_clock_div(uint32_t *div_a,
                           uint32_t *div_b,
                           uint32_t *div_n,
                           uint32_t base_clock,
                           uint32_t target_freq)
{
    if (base_clock <= (target_freq << 1)) {
        *div_n = 2;
        *div_a = 1;
        *div_b = 0;
        return;
    }

    uint32_t save_n = 255;
    uint32_t save_a = 63;
    uint32_t save_b = 62;
    if (target_freq != 0) {
        float fdiv = (float)base_clock / (float)target_freq;
        uint32_t n = (uint32_t)fdiv;
        if (n < 256) {
            fdiv -= n;

            float check_base = (float)base_clock;
            while ((int32_t)target_freq >= 0) {
                target_freq <<= 1;
                check_base *= 2.0f;
            }
            float check_target = (float)target_freq;

            uint32_t save_diff = UINT32_MAX;
            if (n < 255) {
                save_a = 1;
                save_b = 0;
                save_n = n + 1;
                save_diff = (uint32_t)abs((int)(check_target - check_base / (float)save_n));
            }

            for (uint32_t a = 1; a < 64; ++a) {
                uint32_t b = (uint32_t)roundf((float)a * fdiv);
                if (a <= b) {
                    continue;
                }
                uint32_t diff = (uint32_t)abs((int)(check_target - ((check_base * (float)a) / (float)(n * a + b))));
                if (save_diff <= diff) {
                    continue;
                }
                save_diff = diff;
                save_a = a;
                save_b = b;
                save_n = n;
                if (diff == 0) {
                    break;
                }
            }
        }
    }
    *div_n = save_n;
    *div_a = save_a;
    *div_b = save_b;
}

static void __attribute__((unused)) speaker_apply_m5unified_tx_clock(uint32_t sample_rate)
{
    const uint32_t pll_d2_clk = 120U * 1000U * 1000U;
    const uint32_t bits = 16;
    const uint32_t div_m = 8; /* Official M5Unified path uses div_m=8 when MCLK is present. */
    uint32_t div_a = 0;
    uint32_t div_b = 0;
    uint32_t div_n = 0;

    calc_clock_div(&div_a, &div_b, &div_n, pll_d2_clk, div_m * bits * sample_rate);

    I2S0.tx_conf1.tx_bck_div_num = div_m - 1;

    bool yn1 = div_b > (div_a >> 1);
    if (yn1) {
        div_b = div_a - div_b;
    }
    uint32_t div_y = 1;
    uint32_t div_x = 0;
    if (div_b != 0) {
        div_x = div_a / div_b - 1;
        div_y = div_a % div_b;
        if (div_y == 0) {
            div_y = 1;
            div_b = 511;
        }
    }

    i2s_ll_tx_set_raw_clk_div(&I2S0, div_n, div_x, div_y, div_b, yn1);
    I2S0.tx_conf.tx_update = 1;
    I2S0.tx_conf.tx_update = 0;
    ESP_LOGI(TAG,
             "Speaker I2S0 clock sample=%lu div_n=%lu div_x=%lu div_y=%lu div_b=%lu yn1=%d",
             (unsigned long)sample_rate,
             (unsigned long)div_n,
             (unsigned long)div_x,
             (unsigned long)div_y,
             (unsigned long)div_b,
             yn1 ? 1 : 0);
}

static esp_err_t speaker_i2s_init(i2s_chan_handle_t *speaker_tx)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = SPEAKER_DMA_BUF_COUNT;
    chan_cfg.dma_frame_num = SPEAKER_DMA_BUF_LEN;
    chan_cfg.auto_clear = true;

    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, speaker_tx, NULL), TAG, "new speaker tx channel");

    i2s_std_config_t std_cfg = {0};
    std_cfg.clk_cfg.clk_src = I2S_CLK_SRC_PLL_160M;
    std_cfg.clk_cfg.sample_rate_hz = SPEAKER_SAMPLE_RATE;
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_128;
    std_cfg.slot_cfg.data_bit_width = I2S_DATA_BIT_WIDTH_16BIT;
    std_cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_16BIT;
    std_cfg.slot_cfg.slot_mode = I2S_SLOT_MODE_STEREO;
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    std_cfg.slot_cfg.ws_width = 16;
    std_cfg.slot_cfg.ws_pol = false;
    std_cfg.slot_cfg.bit_shift = true;
    std_cfg.slot_cfg.left_align = true;
    std_cfg.slot_cfg.big_endian = false;
    std_cfg.slot_cfg.bit_order_lsb = false;
    std_cfg.gpio_cfg.mclk = PIN_I2S_MCLK;
    std_cfg.gpio_cfg.bclk = PIN_I2S_BCLK;
    std_cfg.gpio_cfg.ws = PIN_I2S_LRCK;
    std_cfg.gpio_cfg.dout = PIN_I2S_DIN;
    std_cfg.gpio_cfg.din = I2S_GPIO_UNUSED;

    esp_err_t err = i2s_channel_init_std_mode(*speaker_tx, &std_cfg);
    if (err != ESP_OK) {
        (void)i2s_del_channel(*speaker_tx);
        *speaker_tx = NULL;
        return err;
    }

    i2s_chan_info_t info = {0};
    if (i2s_channel_get_info(*speaker_tx, &info) == ESP_OK) {
        ESP_LOGI(TAG, "Speaker I2S std TX mclk=%lu bclk=%lu total_dma=%lu",
                 (unsigned long)info.mclk_hz,
                 (unsigned long)info.bclk_hz,
                 (unsigned long)info.total_dma_buf_size);
    }
    return ESP_OK;
}

static void speaker_i2s_deinit(i2s_chan_handle_t speaker_tx, bool enabled)
{
    if (speaker_tx == NULL) {
        return;
    }
    if (enabled) {
        esp_err_t err = i2s_channel_disable(speaker_tx);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "disable speaker tx failed: %s", esp_err_to_name(err));
        }
    }
    esp_err_t err = i2s_del_channel(speaker_tx);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "delete speaker tx failed: %s", esp_err_to_name(err));
    }
}

static esp_err_t audio_capture_active(void)
{
    ESP_RETURN_ON_ERROR(i2s_channels_enable_all(), TAG, "enable i2s");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG0D, 0x01), TAG, "codec power up");
    ESP_RETURN_ON_ERROR(es8311_write_reg(ES8311_SYSTEM_REG0E, 0x02), TAG, "adc power up");
    ESP_RETURN_ON_ERROR(es8311_update_reg(ES8311_SDPOUT_REG0A, 0x00, 0x40), TAG, "adc iface on");
    vTaskDelay(pdMS_TO_TICKS(20));
    return ESP_OK;
}

static void audio_capture_idle(void)
{
    esp_err_t err = es8311_update_reg(ES8311_SDPOUT_REG0A, 0x40, 0x00);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "adc iface idle failed: %s", esp_err_to_name(err));
    }
    i2s_channels_disable_all();
}

static esp_err_t audio_speaker_active(void)
{
    static const struct {
        uint8_t reg;
        uint8_t value;
    } sticks3_speaker_regs[] = {
        {ES8311_RESET_REG00, 0x80},
        {ES8311_CLK_MANAGER_REG01, 0xB5},
        {ES8311_CLK_MANAGER_REG02, 0x18},
        {ES8311_SYSTEM_REG0D, 0x01},
        {ES8311_SYSTEM_REG12, 0x00},
        {ES8311_SYSTEM_REG13, 0x10},
        {ES8311_DAC_REG32, 0xBF},
        {ES8311_DAC_REG37, 0x08},
    };

    for (size_t i = 0; i < sizeof(sticks3_speaker_regs) / sizeof(sticks3_speaker_regs[0]); i++) {
        ESP_RETURN_ON_ERROR(es8311_write_reg(sticks3_speaker_regs[i].reg,
                                             sticks3_speaker_regs[i].value),
                            TAG, "speaker reg 0x%02x", sticks3_speaker_regs[i].reg);
    }
    /*
     * Keep this path as close as possible to M5Unified's StickS3 speaker
     * callback. The extra local reg09/reg31 tweaks produced only amplifier
     * on/off pops during physical testing, so this validation build leaves the
     * ES8311 serial input and DAC mute state exactly as the official sequence
     * leaves them.
     */
    vTaskDelay(pdMS_TO_TICKS(20));
    es8311_dump_key_regs();
    return ESP_OK;
}

static esp_err_t audio_write_beep_segment(i2s_chan_handle_t speaker_tx,
                                          uint32_t duration_ms,
                                          bool tone,
                                          uint32_t tone_hz,
                                          uint32_t sample_rate)
{
    const uint32_t samples_per_cycle = tone_hz > 0 ? sample_rate / tone_hz : 0;
    uint32_t frames_left = sample_rate * duration_ms / 1000;
    uint32_t phase = 0;

    while (frames_left > 0) {
        uint32_t frames = frames_left > SPEAKER_CHUNK_FRAMES ? SPEAKER_CHUNK_FRAMES : frames_left;
        for (uint32_t i = 0; i < frames; i++) {
            int16_t sample = 0;
            if (tone && samples_per_cycle > 0) {
                uint32_t pos = (phase % samples_per_cycle) * sizeof(default_tone_wav) / samples_per_cycle;
                int32_t signed_sample = (int32_t)default_tone_wav[pos] - 128;
                sample = (int16_t)(signed_sample * BEEP_AMPLITUDE / 127);
            }
            speaker_pcm_chunk[i] = ((int32_t)sample << 16) | (uint16_t)sample;
            phase++;
        }
        for (uint32_t i = frames; i < SPEAKER_CHUNK_FRAMES; i++) {
            speaker_pcm_chunk[i] = 0;
        }

        size_t bytes_written = 0;
        esp_err_t err = i2s_channel_write(
            speaker_tx,
            speaker_pcm_chunk,
            frames * sizeof(int32_t),
            &bytes_written,
            pdMS_TO_TICKS(100));
        last_speaker_diag.write_calls++;
        last_speaker_diag.bytes_written += (uint32_t)bytes_written;
        last_speaker_diag.frames_written += (uint32_t)(bytes_written / sizeof(int32_t));
        if (bytes_written != frames * sizeof(int32_t)) {
            last_speaker_diag.short_writes++;
        }
        if (err != ESP_OK) {
            last_speaker_diag.write_err = err;
            return err;
        }
        frames_left -= frames;
    }

    return ESP_OK;
}

static esp_err_t wait_for_recorder_task_idle(TickType_t timeout_ticks)
{
    TickType_t deadline = xTaskGetTickCount() + timeout_ticks;
    while (rec_task_handle != NULL) {
        if (xTaskGetTickCount() >= deadline) {
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_OK;
}

static void stats_reset(pcm_stats_t *stats)
{
    memset(stats, 0, sizeof(*stats));
    stats->min = INT16_MAX;
    stats->max = INT16_MIN;
}

static void stats_add_frame(pcm_stats_t *stats, const int16_t *pcm, size_t samples)
{
    int16_t prev = 0;
    bool have_prev = false;

    stats->frames++;
    stats->samples += samples;

    for (size_t i = 0; i < samples; i++) {
        int16_t sample = pcm[i];
        int32_t abs_sample = sample < 0 ? -(int32_t)sample : sample;

        if (sample < stats->min) {
            stats->min = sample;
        }
        if (sample > stats->max) {
            stats->max = sample;
        }
        if (sample >= 32760 || sample <= -32760) {
            stats->clipped++;
        }
        if (have_prev && ((prev < 0 && sample >= 0) || (prev >= 0 && sample < 0))) {
            stats->zero_crossings++;
        }
        prev = sample;
        have_prev = true;
        stats->sum += sample;
        stats->abs_sum += abs_sample;
    }
}

static void stats_add_interleaved_slot(pcm_stats_t *stats, const int16_t *pcm,
                                       size_t frames, size_t slot)
{
    int16_t prev = 0;
    bool have_prev = false;

    stats->frames++;
    stats->samples += frames;

    for (size_t i = 0; i < frames; i++) {
        int16_t sample = pcm[i * PCM_SLOTS_PER_FRAME + slot];
        int32_t abs_sample = sample < 0 ? -(int32_t)sample : sample;

        if (sample < stats->min) {
            stats->min = sample;
        }
        if (sample > stats->max) {
            stats->max = sample;
        }
        if (sample >= 32760 || sample <= -32760) {
            stats->clipped++;
        }
        if (have_prev && ((prev < 0 && sample >= 0) || (prev >= 0 && sample < 0))) {
            stats->zero_crossings++;
        }
        prev = sample;
        have_prev = true;
        stats->sum += sample;
        stats->abs_sum += abs_sample;
    }
}

static void stats_log(const char *prefix, const pcm_stats_t *stats)
{
    if (stats->samples == 0) {
        ESP_LOGI(TAG, "%s no samples", prefix);
        return;
    }

    uint32_t mean_abs = (uint32_t)(stats->abs_sum / stats->samples);
    int32_t dc = (int32_t)(stats->sum / (int64_t)stats->samples);
    ESP_LOGI(TAG,
             "%s frames=%lu samples=%lu min=%d max=%d mean_abs=%lu dc=%ld zc=%lu clip=%lu",
             prefix,
             (unsigned long)stats->frames,
             (unsigned long)stats->samples,
             stats->min,
             stats->max,
             (unsigned long)mean_abs,
             (long)dc,
             (unsigned long)stats->zero_crossings,
             (unsigned long)stats->clipped);
}

static void recorder_task(void *arg)
{
    int16_t *pcm = calloc(AUDIO_FRAME_SAMPLES * PCM_SLOTS_PER_FRAME, sizeof(int16_t));
    if (pcm == NULL) {
        ESP_LOGE(TAG, "No memory for PCM frame");
        rec_task_handle = NULL;
        recording = false;
        vTaskDelete(NULL);
        return;
    }
    int16_t *mono = calloc(AUDIO_FRAME_SAMPLES, sizeof(int16_t));
    if (mono == NULL) {
        ESP_LOGE(TAG, "No memory for mono PCM frame");
        free(pcm);
        rec_task_handle = NULL;
        recording = false;
        vTaskDelete(NULL);
        return;
    }
    uint8_t *opus_packet = calloc(OPUS_MAX_PACKET_BYTES, sizeof(uint8_t));
    if (opus_packet == NULL) {
        ESP_LOGE(TAG, "No memory for Opus packet");
        free(mono);
        free(pcm);
        rec_task_handle = NULL;
        recording = false;
        vTaskDelete(NULL);
        return;
    }

    pcm_stats_t total;
    pcm_stats_t window;
    pcm_stats_t left_total;
    pcm_stats_t right_total;
    pcm_stats_t left_window;
    pcm_stats_t right_window;
    stats_reset(&total);
    stats_reset(&window);
    stats_reset(&left_total);
    stats_reset(&right_total);
    stats_reset(&left_window);
    stats_reset(&right_window);

    ESP_LOGI(TAG, "PCM capture start: %d Hz, %d stereo frames/read",
             AUDIO_SAMPLE_RATE, AUDIO_FRAME_SAMPLES);
    es8311_dump_key_regs();
    ble_audio_set_state(1);

    uint32_t opus_frames_ok = 0;
    uint32_t opus_bytes_total = 0;
    uint32_t opus_min_bytes = UINT32_MAX;
    uint32_t opus_max_bytes = 0;
    uint32_t notify_fragments_ok = 0;
    uint32_t encode_failed = 0;
    uint32_t notify_failed = 0;
    bool notify_started_logged = false;

    while (recording) {
        size_t bytes_read = 0;
        esp_err_t err = i2s_channel_read(
            rx_chan,
            pcm,
            AUDIO_FRAME_SAMPLES * PCM_SLOTS_PER_FRAME * sizeof(int16_t),
            &bytes_read,
            pdMS_TO_TICKS(250));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "I2S read failed: %s", esp_err_to_name(err));
            continue;
        }

        size_t samples = bytes_read / sizeof(int16_t);
        size_t frames = samples / PCM_SLOTS_PER_FRAME;
        if (frames > 0) {
            int opus_len;
            uint16_t fragments_sent = 0;
            if (frames > AUDIO_FRAME_SAMPLES) {
                frames = AUDIO_FRAME_SAMPLES;
            }
            for (size_t i = 0; i < frames; i++) {
                mono[i] = pcm[i * PCM_SLOTS_PER_FRAME];
            }

            opus_len = opus_codec_encode(
                mono,
                (int)frames,
                opus_packet,
                OPUS_MAX_PACKET_BYTES);
            if (opus_len < 0) {
                encode_failed++;
                continue;
            }

            int notify_rc = ble_audio_notify_opus_frame(
                opus_packet,
                (uint16_t)opus_len,
                (uint16_t)frames,
                &fragments_sent);
            if (notify_rc == 0) {
                opus_frames_ok++;
                opus_bytes_total += (uint32_t)opus_len;
                if ((uint32_t)opus_len < opus_min_bytes) {
                    opus_min_bytes = (uint32_t)opus_len;
                }
                if ((uint32_t)opus_len > opus_max_bytes) {
                    opus_max_bytes = (uint32_t)opus_len;
                }
                notify_fragments_ok += fragments_sent;
                if (!notify_started_logged) {
                    ESP_LOGI(TAG, "Opus BLE frame notify started");
                    notify_started_logged = true;
                }
            } else {
                notify_failed++;
            }
        }

        stats_add_frame(&total, pcm, samples);
        stats_add_frame(&window, pcm, samples);
        stats_add_interleaved_slot(&left_total, pcm, frames, 0);
        stats_add_interleaved_slot(&right_total, pcm, frames, 1);
        stats_add_interleaved_slot(&left_window, pcm, frames, 0);
        stats_add_interleaved_slot(&right_window, pcm, frames, 1);

        if (window.frames >= REC_LOG_EVERY_FRAMES) {
            stats_log("PCM both", &window);
            stats_log("PCM L", &left_window);
            stats_log("PCM R", &right_window);
            if (opus_frames_ok > 0 || encode_failed > 0 || notify_failed > 0) {
                uint32_t avg = opus_frames_ok == 0 ? 0 : opus_bytes_total / opus_frames_ok;
                uint32_t min_bytes = opus_min_bytes == UINT32_MAX ? 0 : opus_min_bytes;
                ESP_LOGI(TAG,
                         "Opus BLE frames=%lu fragments=%lu bytes min/avg/max=%lu/%lu/%lu encode_fail=%lu notify_fail=%lu",
                         (unsigned long)opus_frames_ok,
                         (unsigned long)notify_fragments_ok,
                         (unsigned long)min_bytes,
                         (unsigned long)avg,
                         (unsigned long)opus_max_bytes,
                         (unsigned long)encode_failed,
                         (unsigned long)notify_failed);
                ESP_LOGI(TAG, "Recorder stack high water mark=%u",
                         (unsigned)uxTaskGetStackHighWaterMark(NULL));
            }
            stats_reset(&window);
            stats_reset(&left_window);
            stats_reset(&right_window);
        }
    }

    stats_log("PCM final both", &total);
    stats_log("PCM final L", &left_total);
    stats_log("PCM final R", &right_total);
    if (opus_frames_ok > 0 || encode_failed > 0 || notify_failed > 0) {
        uint32_t avg = opus_frames_ok == 0 ? 0 : opus_bytes_total / opus_frames_ok;
        uint32_t min_bytes = opus_min_bytes == UINT32_MAX ? 0 : opus_min_bytes;
        ESP_LOGI(TAG,
                 "Opus final BLE frames=%lu fragments=%lu bytes min/avg/max=%lu/%lu/%lu encode_fail=%lu notify_fail=%lu",
                 (unsigned long)opus_frames_ok,
                 (unsigned long)notify_fragments_ok,
                 (unsigned long)min_bytes,
                 (unsigned long)avg,
                 (unsigned long)opus_max_bytes,
                 (unsigned long)encode_failed,
                 (unsigned long)notify_failed);
    }
    ESP_LOGI(TAG, "Recorder final stack high water mark=%u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    ble_audio_set_state(0);
    audio_capture_idle();
    free(opus_packet);
    free(mono);
    free(pcm);
    rec_task_handle = NULL;
    vTaskDelete(NULL);
}

esp_err_t audio_recorder_init(void)
{
    if (initialized) {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(i2s_rx_init(), TAG, "I2S init");
    ESP_RETURN_ON_ERROR(i2s_channels_enable_all(), TAG, "I2S initial enable");
    ESP_RETURN_ON_ERROR(es8311_codec_init(), TAG, "ES8311 init");
    audio_capture_idle();
    ESP_RETURN_ON_ERROR(opus_codec_init(), TAG, "Opus init");

    initialized = true;
    ESP_LOGI(TAG, "Audio recorder ready");
    return ESP_OK;
}

esp_err_t audio_recorder_start(void)
{
    if (!initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (recording) {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(wait_for_recorder_task_idle(pdMS_TO_TICKS(500)),
                        TAG, "wait previous recorder exit");
    ESP_RETURN_ON_ERROR(audio_capture_active(), TAG, "audio capture wake");
    recording = true;
    BaseType_t ok = xTaskCreate(
        recorder_task,
        "pcm_rec",
        REC_TASK_STACK_BYTES,
        NULL,
        5,
        &rec_task_handle);
    if (ok != pdPASS) {
        recording = false;
        rec_task_handle = NULL;
        audio_capture_idle();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t audio_recorder_stop(void)
{
    recording = false;
    return ESP_OK;
}

esp_err_t audio_recorder_play_shutdown_beep(void)
{
    static const struct {
        uint32_t ms;
        bool tone;
        uint32_t hz;
    } pattern[BEEP_PATTERN_COUNT] = {
        {80, false, 0},
        {70, true, 1319},
        {25, false, 0},
        {90, true, 1760},
        {120, false, 0},
    };
    i2s_chan_handle_t speaker_tx = NULL;
    bool speaker_tx_enabled = false;
    esp_err_t err = ESP_OK;
    uint32_t next_sequence = last_speaker_diag.sequence + 1;
    memset(&last_speaker_diag, 0, sizeof(last_speaker_diag));
    last_speaker_diag.sequence = next_sequence;

    if (!initialized || recording) {
        last_speaker_diag.wait_err = ESP_ERR_INVALID_STATE;
        speaker_diag_print(&last_speaker_diag);
        return ESP_ERR_INVALID_STATE;
    }

    err = wait_for_recorder_task_idle(pdMS_TO_TICKS(500));
    last_speaker_diag.wait_err = err;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wait recorder idle for beep failed: %s", esp_err_to_name(err));
        speaker_diag_print(&last_speaker_diag);
        return err;
    }
    i2s_capture_channels_delete();
    err = audio_speaker_active();
    last_speaker_diag.wake_err = err;
    speaker_diag_read_regs(&last_speaker_diag);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "audio speaker wake failed: %s", esp_err_to_name(err));
        goto restore_capture;
    }
    err = speaker_i2s_init(&speaker_tx);
    last_speaker_diag.i2s_init_err = err;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "speaker i2s init failed: %s", esp_err_to_name(err));
        goto restore_capture;
    }
    err = i2s_channel_enable(speaker_tx);
    last_speaker_diag.enable_err = err;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "enable speaker tx failed: %s", esp_err_to_name(err));
        goto restore_capture;
    }
    speaker_tx_enabled = true;
    ESP_LOGI(TAG, "Shutdown warning beep");

    for (size_t i = 0; i < BEEP_PATTERN_COUNT; i++) {
        err = audio_write_beep_segment(speaker_tx, pattern[i].ms, pattern[i].tone,
                                       pattern[i].hz, SPEAKER_SAMPLE_RATE);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "beep segment failed: %s", esp_err_to_name(err));
            break;
        }
    }

restore_capture:
    speaker_i2s_deinit(speaker_tx, speaker_tx_enabled);
    esp_err_t i2s_err = i2s_rx_init();
    last_speaker_diag.restore_i2s_err = i2s_err;
    if (i2s_err != ESP_OK) {
        ESP_LOGW(TAG, "restore I2S capture channel failed: %s", esp_err_to_name(i2s_err));
    } else {
        esp_err_t enable_err = i2s_channels_enable_all();
        last_speaker_diag.restore_enable_err = enable_err;
        if (enable_err != ESP_OK) {
            ESP_LOGW(TAG, "restore I2S capture enable failed: %s", esp_err_to_name(enable_err));
        }
    }
    esp_err_t restore_err = es8311_codec_init();
    last_speaker_diag.restore_codec_err = restore_err;
    if (restore_err != ESP_OK) {
        ESP_LOGW(TAG, "restore ES8311 capture config failed: %s", esp_err_to_name(restore_err));
    }
    audio_capture_idle();
    speaker_diag_print(&last_speaker_diag);
    return err;
}

void audio_recorder_get_speaker_diag(audio_recorder_speaker_diag_t *diag)
{
    if (diag == NULL) {
        return;
    }
    *diag = last_speaker_diag;
}

bool audio_recorder_is_recording(void)
{
    return recording;
}
