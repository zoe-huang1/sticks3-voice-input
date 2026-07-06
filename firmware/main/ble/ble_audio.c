#include "ble_audio.h"

#include "esp_log.h"
#include "host/ble_att.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_mbuf.h"
#include "host/ble_uuid.h"

#include <assert.h>
#include <stdbool.h>
#include <string.h>

static const char *TAG = "ble_audio";

static bool registered;
static int last_error;
static uint8_t audio_state;
static uint8_t audio_ctrl;
static uint16_t audio_data_val_handle;
static uint16_t audio_state_val_handle;
static uint16_t audio_ctrl_val_handle;
static uint16_t audio_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static bool audio_data_notify_enabled;
static bool audio_state_notify_enabled;
static uint8_t pcm_frame_seq;
static uint8_t opus_frame_seq;

static const ble_uuid128_t audio_svc_uuid =
    BLE_UUID128_INIT(0x9c, 0x7b, 0x2d, 0x1f, 0x4a, 0x5e, 0x3d, 0x9c,
                     0x6c, 0x8a, 0x9f, 0x4b, 0x84, 0x0b, 0x2f, 0x8f);
static const ble_uuid128_t audio_data_uuid =
    BLE_UUID128_INIT(0x9d, 0x7b, 0x2d, 0x1f, 0x4a, 0x5e, 0x3d, 0x9c,
                     0x6d, 0x8a, 0x9f, 0x4b, 0x84, 0x0b, 0x2f, 0x8f);
static const ble_uuid128_t audio_state_uuid =
    BLE_UUID128_INIT(0x9e, 0x7b, 0x2d, 0x1f, 0x4a, 0x5e, 0x3d, 0x9c,
                     0x6e, 0x8a, 0x9f, 0x4b, 0x84, 0x0b, 0x2f, 0x8f);
static const ble_uuid128_t audio_ctrl_uuid =
    BLE_UUID128_INIT(0x9f, 0x7b, 0x2d, 0x1f, 0x4a, 0x5e, 0x3d, 0x9c,
                     0x6f, 0x8a, 0x9f, 0x4b, 0x84, 0x0b, 0x2f, 0x8f);

static int audio_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    const ble_uuid_t *uuid = NULL;
    int rc;

    switch (ctxt->op) {
    case BLE_GATT_ACCESS_OP_READ_CHR:
        uuid = ctxt->chr->uuid;
        if (ble_uuid_cmp(uuid, &audio_state_uuid.u) == 0) {
            rc = os_mbuf_append(ctxt->om, &audio_state, sizeof(audio_state));
            return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(uuid, &audio_ctrl_uuid.u) == 0) {
            rc = os_mbuf_append(ctxt->om, &audio_ctrl, sizeof(audio_ctrl));
            return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return BLE_ATT_ERR_READ_NOT_PERMITTED;

    case BLE_GATT_ACCESS_OP_WRITE_CHR:
        uuid = ctxt->chr->uuid;
        if (ble_uuid_cmp(uuid, &audio_ctrl_uuid.u) == 0) {
            uint16_t len = 0;
            rc = ble_hs_mbuf_to_flat(ctxt->om, &audio_ctrl, sizeof(audio_ctrl), &len);
            if (rc != 0 || len != sizeof(audio_ctrl)) {
                return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            }
            ESP_LOGI(TAG, "Audio ctrl write conn=%u value=0x%02x",
                     conn_handle, audio_ctrl);
            return 0;
        }
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;

    default:
        return BLE_ATT_ERR_UNLIKELY;
    }
}

static const struct ble_gatt_svc_def audio_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &audio_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &audio_data_uuid.u,
                .access_cb = audio_access_cb,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &audio_data_val_handle,
            },
            {
                .uuid = &audio_state_uuid.u,
                .access_cb = audio_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &audio_state_val_handle,
            },
            {
                .uuid = &audio_ctrl_uuid.u,
                .access_cb = audio_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE,
                .val_handle = &audio_ctrl_val_handle,
            },
            {
                0,
            },
        },
    },
    {
        0,
    },
};

int ble_audio_gatt_register(void)
{
    int rc;

    if (registered) {
        return 0;
    }

    rc = ble_gatts_count_cfg(audio_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed: %d", rc);
        last_error = rc;
        return rc;
    }

    rc = ble_gatts_add_svcs(audio_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: %d", rc);
        last_error = rc;
        return rc;
    }

    registered = true;
    last_error = 0;
    ESP_LOGI(TAG, "Registered audio GATT service %s", BLE_AUDIO_SERVICE_UUID_STR);
    return 0;
}

bool ble_audio_gatt_is_registered(void)
{
    return registered;
}

int ble_audio_gatt_last_error(void)
{
    return last_error;
}

void ble_audio_set_connection(uint16_t conn_handle, bool is_connected)
{
    if (!is_connected) {
        audio_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        audio_data_notify_enabled = false;
        audio_state_notify_enabled = false;
        return;
    }

    audio_conn_handle = conn_handle;
}

void ble_audio_on_subscribe(uint16_t attr_handle, bool notify_enabled)
{
    if (attr_handle == audio_data_val_handle) {
        audio_data_notify_enabled = notify_enabled;
        ESP_LOGI(TAG, "Audio data notify %s", notify_enabled ? "enabled" : "disabled");
    } else if (attr_handle == audio_state_val_handle) {
        audio_state_notify_enabled = notify_enabled;
        ESP_LOGI(TAG, "Audio state notify %s", notify_enabled ? "enabled" : "disabled");
    }
}

void ble_audio_set_state(uint8_t state)
{
    struct os_mbuf *om;
    int rc;

    audio_state = state;
    if (audio_conn_handle == BLE_HS_CONN_HANDLE_NONE || !audio_state_notify_enabled) {
        return;
    }

    om = ble_hs_mbuf_from_flat(&audio_state, sizeof(audio_state));
    if (om == NULL) {
        ESP_LOGW(TAG, "No mbuf for state notify");
        return;
    }

    rc = ble_gatts_notify_custom(audio_conn_handle, audio_state_val_handle, om);
    if (rc != 0) {
        ESP_LOGW(TAG, "State notify failed: %d", rc);
    }
}

int ble_audio_notify_pcm_frame(const int16_t *samples,
                               uint16_t sample_count,
                               uint16_t *fragments_sent)
{
    enum {
        PCM_FRAME_HEADER_BYTES = 8,
        PCM_FRAME_PACKET_MAX_BYTES = 244,
    };
    uint8_t packet[PCM_FRAME_PACKET_MAX_BYTES];
    uint16_t mtu;
    uint16_t notify_payload_bytes;
    uint16_t samples_per_fragment;
    uint16_t fragment_count;
    uint8_t frame_seq;
    uint16_t offset = 0;
    uint16_t sent = 0;

    if (audio_conn_handle == BLE_HS_CONN_HANDLE_NONE || !audio_data_notify_enabled) {
        return BLE_HS_ENOTCONN;
    }
    if (samples == NULL || sample_count == 0) {
        return BLE_HS_EINVAL;
    }

    mtu = ble_att_mtu(audio_conn_handle);
    if (mtu <= 3) {
        notify_payload_bytes = 20;
    } else {
        notify_payload_bytes = mtu - 3;
    }
    if (notify_payload_bytes > PCM_FRAME_PACKET_MAX_BYTES) {
        notify_payload_bytes = PCM_FRAME_PACKET_MAX_BYTES;
    }
    if (notify_payload_bytes <= PCM_FRAME_HEADER_BYTES + sizeof(int16_t)) {
        return BLE_HS_EMSGSIZE;
    }

    samples_per_fragment =
        (uint16_t)((notify_payload_bytes - PCM_FRAME_HEADER_BYTES) / sizeof(int16_t));
    fragment_count = (uint16_t)((sample_count + samples_per_fragment - 1) /
                                samples_per_fragment);
    if (fragment_count > 255) {
        return BLE_HS_EMSGSIZE;
    }

    frame_seq = pcm_frame_seq++;
    while (offset < sample_count) {
        uint16_t fragment_samples = sample_count - offset;
        uint16_t packet_len;
        struct os_mbuf *om;
        int rc;

        if (fragment_samples > samples_per_fragment) {
            fragment_samples = samples_per_fragment;
        }

        packet[0] = 'M';
        packet[1] = frame_seq;
        packet[2] = (uint8_t)sent;
        packet[3] = (uint8_t)fragment_count;
        packet[4] = (uint8_t)fragment_samples;
        packet[5] = 0;
        packet[6] = (uint8_t)(sample_count & 0xFF);
        packet[7] = (uint8_t)(sample_count >> 8);
        for (uint16_t i = 0; i < fragment_samples; i++) {
            uint16_t sample = (uint16_t)samples[offset + i];
            packet[PCM_FRAME_HEADER_BYTES + i * 2] = (uint8_t)(sample & 0xFF);
            packet[PCM_FRAME_HEADER_BYTES + i * 2 + 1] = (uint8_t)(sample >> 8);
        }

        packet_len = (uint16_t)(PCM_FRAME_HEADER_BYTES +
                                fragment_samples * sizeof(int16_t));
        om = ble_hs_mbuf_from_flat(packet, packet_len);
        if (om == NULL) {
            return BLE_HS_ENOMEM;
        }

        rc = ble_gatts_notify_custom(audio_conn_handle, audio_data_val_handle, om);
        if (rc != 0) {
            return rc;
        }

        offset = (uint16_t)(offset + fragment_samples);
        sent++;
    }

    if (fragments_sent != NULL) {
        *fragments_sent = sent;
    }
    return 0;
}

int ble_audio_notify_opus_frame(const uint8_t *opus_data,
                                uint16_t opus_len,
                                uint16_t frame_samples,
                                uint16_t *fragments_sent)
{
    enum {
        OPUS_FRAME_HEADER_BYTES = 10,
        OPUS_FRAME_PACKET_MAX_BYTES = 244,
    };
    uint8_t packet[OPUS_FRAME_PACKET_MAX_BYTES];
    uint16_t mtu;
    uint16_t notify_payload_bytes;
    uint16_t bytes_per_fragment;
    uint16_t fragment_count;
    uint8_t frame_seq;
    uint16_t offset = 0;
    uint16_t sent = 0;

    if (audio_conn_handle == BLE_HS_CONN_HANDLE_NONE || !audio_data_notify_enabled) {
        return BLE_HS_ENOTCONN;
    }
    if (opus_data == NULL || opus_len == 0) {
        return BLE_HS_EINVAL;
    }

    mtu = ble_att_mtu(audio_conn_handle);
    if (mtu <= 3) {
        notify_payload_bytes = 20;
    } else {
        notify_payload_bytes = mtu - 3;
    }
    if (notify_payload_bytes > OPUS_FRAME_PACKET_MAX_BYTES) {
        notify_payload_bytes = OPUS_FRAME_PACKET_MAX_BYTES;
    }
    if (notify_payload_bytes <= OPUS_FRAME_HEADER_BYTES + 1) {
        return BLE_HS_EMSGSIZE;
    }

    bytes_per_fragment = (uint16_t)(notify_payload_bytes - OPUS_FRAME_HEADER_BYTES);
    fragment_count = (uint16_t)((opus_len + bytes_per_fragment - 1) /
                                bytes_per_fragment);
    if (fragment_count > 255) {
        return BLE_HS_EMSGSIZE;
    }

    frame_seq = opus_frame_seq++;
    while (offset < opus_len) {
        uint16_t fragment_bytes = opus_len - offset;
        uint16_t packet_len;
        struct os_mbuf *om;
        int rc;

        if (fragment_bytes > bytes_per_fragment) {
            fragment_bytes = bytes_per_fragment;
        }

        packet[0] = 'O';
        packet[1] = frame_seq;
        packet[2] = (uint8_t)sent;
        packet[3] = (uint8_t)fragment_count;
        packet[4] = (uint8_t)(fragment_bytes & 0xFF);
        packet[5] = (uint8_t)(fragment_bytes >> 8);
        packet[6] = (uint8_t)(opus_len & 0xFF);
        packet[7] = (uint8_t)(opus_len >> 8);
        packet[8] = (uint8_t)(frame_samples & 0xFF);
        packet[9] = (uint8_t)(frame_samples >> 8);
        memcpy(packet + OPUS_FRAME_HEADER_BYTES, opus_data + offset, fragment_bytes);

        packet_len = (uint16_t)(OPUS_FRAME_HEADER_BYTES + fragment_bytes);
        om = ble_hs_mbuf_from_flat(packet, packet_len);
        if (om == NULL) {
            return BLE_HS_ENOMEM;
        }

        rc = ble_gatts_notify_custom(audio_conn_handle, audio_data_val_handle, om);
        if (rc != 0) {
            return rc;
        }

        offset = (uint16_t)(offset + fragment_bytes);
        sent++;
    }

    if (fragments_sent != NULL) {
        *fragments_sent = sent;
    }
    return 0;
}
