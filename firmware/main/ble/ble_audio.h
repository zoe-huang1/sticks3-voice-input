#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLE_AUDIO_SERVICE_UUID_STR "8f2f0b84-4b9f-8a6c-9c3d-5e4a1f2d7b9c"
#define BLE_AUDIO_DATA_UUID_STR    "8f2f0b84-4b9f-8a6d-9c3d-5e4a1f2d7b9d"
#define BLE_AUDIO_STATE_UUID_STR   "8f2f0b84-4b9f-8a6e-9c3d-5e4a1f2d7b9e"
#define BLE_AUDIO_CTRL_UUID_STR    "8f2f0b84-4b9f-8a6f-9c3d-5e4a1f2d7b9f"

/** Register the custom audio GATT service. Call after NimBLE init, before host start. */
int ble_audio_gatt_register(void);

/** True after the custom audio service has been registered successfully. */
bool ble_audio_gatt_is_registered(void);

/** Last GATT registration error, or 0 if none. */
int ble_audio_gatt_last_error(void);

/** Track the active BLE connection used for audio notifications. */
void ble_audio_set_connection(uint16_t conn_handle, bool is_connected);

/** Track notification subscription changes for the custom audio characteristics. */
void ble_audio_on_subscribe(uint16_t attr_handle, bool notify_enabled);

/** Update the one-byte audio state characteristic and notify subscribed clients. */
void ble_audio_set_state(uint8_t state);

/** Send one mono PCM frame, fragmented to fit the current ATT MTU. */
int ble_audio_notify_pcm_frame(const int16_t *samples,
                               uint16_t sample_count,
                               uint16_t *fragments_sent);

/** Send one Opus frame, fragmented to fit the current ATT MTU. */
int ble_audio_notify_opus_frame(const uint8_t *opus_data,
                                uint16_t opus_len,
                                uint16_t frame_samples,
                                uint16_t *fragments_sent);
