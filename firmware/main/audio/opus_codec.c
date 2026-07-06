#include "opus_codec.h"

#include "config.h"

#include "esp_log.h"
#include "opus.h"

#include <stdbool.h>

static const char *TAG = "opus_codec";

#define OPUS_BITRATE_BPS 20000
#define OPUS_COMPLEXITY  1

static OpusEncoder *encoder;
static bool initialized;

esp_err_t opus_codec_init(void)
{
    int err;

    if (initialized) {
        return ESP_OK;
    }

    encoder = opus_encoder_create(
        AUDIO_SAMPLE_RATE,
        AUDIO_CHANNELS,
        OPUS_APPLICATION_VOIP,
        &err);
    if (encoder == NULL || err != OPUS_OK) {
        ESP_LOGE(TAG, "opus_encoder_create failed: %d", err);
        return ESP_FAIL;
    }

    err = opus_encoder_ctl(encoder, OPUS_SET_BITRATE(OPUS_BITRATE_BPS));
    if (err != OPUS_OK) {
        ESP_LOGE(TAG, "OPUS_SET_BITRATE failed: %d", err);
        return ESP_FAIL;
    }

    err = opus_encoder_ctl(encoder, OPUS_SET_VBR(0));
    if (err != OPUS_OK) {
        ESP_LOGE(TAG, "OPUS_SET_VBR failed: %d", err);
        return ESP_FAIL;
    }

    err = opus_encoder_ctl(encoder, OPUS_SET_DTX(0));
    if (err != OPUS_OK) {
        ESP_LOGE(TAG, "OPUS_SET_DTX failed: %d", err);
        return ESP_FAIL;
    }

    err = opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(OPUS_COMPLEXITY));
    if (err != OPUS_OK) {
        ESP_LOGE(TAG, "OPUS_SET_COMPLEXITY failed: %d", err);
        return ESP_FAIL;
    }

    err = opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    if (err != OPUS_OK) {
        ESP_LOGW(TAG, "OPUS_SET_SIGNAL failed: %d", err);
    }

    initialized = true;
    ESP_LOGI(TAG, "Opus encoder ready: %d Hz mono %d ms %d bps complexity=%d",
             AUDIO_SAMPLE_RATE,
             AUDIO_FRAME_MS,
             OPUS_BITRATE_BPS,
             OPUS_COMPLEXITY);
    return ESP_OK;
}

int opus_codec_encode(const int16_t *pcm,
                      int frame_samples,
                      uint8_t *output,
                      int output_capacity)
{
    if (!initialized || encoder == NULL || pcm == NULL || output == NULL) {
        return OPUS_INVALID_STATE;
    }

    return opus_encode(
        encoder,
        pcm,
        frame_samples,
        output,
        output_capacity);
}
