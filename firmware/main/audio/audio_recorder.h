#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t sequence;
    int wait_err;
    int wake_err;
    int i2s_init_err;
    int enable_err;
    int write_err;
    int restore_i2s_err;
    int restore_enable_err;
    int restore_codec_err;
    uint32_t write_calls;
    uint32_t short_writes;
    uint32_t frames_written;
    uint32_t bytes_written;
    uint8_t reg00;
    uint8_t reg01;
    uint8_t reg02;
    uint8_t reg09;
    uint8_t reg0d;
    uint8_t reg12;
    uint8_t reg13;
    uint8_t reg31;
    uint8_t reg32;
    uint8_t reg37;
} audio_recorder_speaker_diag_t;

esp_err_t audio_recorder_init(void);
esp_err_t audio_recorder_start(void);
esp_err_t audio_recorder_stop(void);
esp_err_t audio_recorder_play_shutdown_beep(void);
void audio_recorder_get_speaker_diag(audio_recorder_speaker_diag_t *diag);
bool audio_recorder_is_recording(void);
