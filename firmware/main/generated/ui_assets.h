#pragma once

#include <stdint.h>

typedef struct {
    uint16_t count;
    uint16_t color;
} ui_rle_run_t;

typedef struct {
    uint16_t width;
    uint16_t height;
    uint16_t run_count;
    const ui_rle_run_t *runs;
} ui_rle_image_t;

typedef struct {
    uint16_t offset;
    uint16_t count;
} ui_patch_span_t;

typedef struct {
    uint16_t span_count;
    const ui_patch_span_t *spans;
    const uint16_t *pixels;
} ui_patch_t;

#define UI_LCD_WIDTH 135
#define UI_LCD_HEIGHT 240
#define UI_PAIRING_FRAME_COUNT 10
#define UI_RECORDING_FRAME_COUNT 12

extern const ui_rle_image_t ui_img_disconnected;
extern const ui_rle_image_t ui_pairing_base;
extern const ui_patch_t ui_pairing_patches[UI_PAIRING_FRAME_COUNT];
extern const uint16_t ui_pairing_frame_durations_ms[UI_PAIRING_FRAME_COUNT];
extern const ui_rle_image_t ui_recording_base;
extern const ui_patch_t ui_recording_patches[UI_RECORDING_FRAME_COUNT];
extern const uint16_t ui_recording_frame_durations_ms[UI_RECORDING_FRAME_COUNT];
extern const ui_patch_t ui_rec_overlay_on_patches[UI_RECORDING_FRAME_COUNT];
extern const ui_patch_t ui_rec_overlay_off_patches[UI_RECORDING_FRAME_COUNT];
