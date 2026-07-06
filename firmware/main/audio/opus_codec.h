#pragma once

#include "esp_err.h"

#include <stdint.h>

esp_err_t opus_codec_init(void);
int opus_codec_encode(const int16_t *pcm,
                      int frame_samples,
                      uint8_t *output,
                      int output_capacity);

