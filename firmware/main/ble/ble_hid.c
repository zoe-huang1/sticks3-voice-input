#include "ble_hid.h"
#include "ble_audio.h"
#include "config.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_hidd.h"
#include "esp_hid_common.h"
#include "esp_log.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_hci.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"

#include <string.h>

static const char *TAG = "ble_hid";

#define HID_REPORT_ID_KEYBOARD 1
#define HID_MAP_INDEX_KEYBOARD 0

static esp_hidd_dev_t *hid_dev;
static bool connected;
static bool advertising;
static int last_error;
static uint8_t own_addr_type;
static uint16_t conn_handle = BLE_HS_CONN_HANDLE_NONE;

static uint8_t kb_report[8];

/*
 * Standard boot-capable keyboard report:
 * - Report ID 1
 * - Input: 8 bytes [modifier][reserved][key0..key5]
 * - Output: 1 byte LED state
 */
static const uint8_t keyboard_report_map[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x06,        // Usage (Keyboard)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)

    0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
    0x19, 0xE0,        //   Usage Minimum (Left Control)
    0x29, 0xE7,        //   Usage Maximum (Right GUI)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x08,        //   Report Count (8)
    0x81, 0x02,        //   Input (Data, Variable, Absolute)

    0x95, 0x01,        //   Report Count (1)
    0x75, 0x08,        //   Report Size (8)
    0x81, 0x03,        //   Input (Constant, Variable, Absolute)

    0x95, 0x05,        //   Report Count (5)
    0x75, 0x01,        //   Report Size (1)
    0x05, 0x08,        //   Usage Page (LEDs)
    0x19, 0x01,        //   Usage Minimum (Num Lock)
    0x29, 0x05,        //   Usage Maximum (Kana)
    0x91, 0x02,        //   Output (Data, Variable, Absolute)

    0x95, 0x01,        //   Report Count (1)
    0x75, 0x03,        //   Report Size (3)
    0x91, 0x03,        //   Output (Constant, Variable, Absolute)

    0x95, 0x06,        //   Report Count (6)
    0x75, 0x08,        //   Report Size (8)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x65,        //   Logical Maximum (101)
    0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
    0x19, 0x00,        //   Usage Minimum (0)
    0x29, 0x65,        //   Usage Maximum (101)
    0x81, 0x00,        //   Input (Data, Array, Absolute)

    0xC0               // End Collection
};

static esp_hid_raw_report_map_t report_maps[] = {
    {
        .data = keyboard_report_map,
        .len = sizeof(keyboard_report_map),
    },
};

static const esp_hid_device_config_t hid_config = {
    .vendor_id = 0x16C0,
    .product_id = 0x05DF,
    .version = 0x0100,
    .device_name = BLE_DEVICE_NAME,
    .manufacturer_name = "Zoe",
    .serial_number = "VS-S3-001",
    .report_maps = report_maps,
    .report_maps_len = 1,
};

void ble_store_config_init(void);

static void start_advertising(void);

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        advertising = false;
        if (event->connect.status != 0) {
            ESP_LOGW(TAG, "Connect failed, status=%d", event->connect.status);
            connected = false;
            conn_handle = BLE_HS_CONN_HANDLE_NONE;
            ble_audio_set_connection(BLE_HS_CONN_HANDLE_NONE, false);
            start_advertising();
        } else {
            conn_handle = event->connect.conn_handle;
            ble_audio_set_connection(conn_handle, true);
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "GAP disconnect, reason=%d", event->disconnect.reason);
        connected = false;
        advertising = false;
        conn_handle = BLE_HS_CONN_HANDLE_NONE;
        ble_audio_set_connection(BLE_HS_CONN_HANDLE_NONE, false);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ESP_LOGI(TAG, "Advertising complete, reason=%d", event->adv_complete.reason);
        advertising = false;
        if (!connected) {
            start_advertising();
        }
        return 0;

    case BLE_GAP_EVENT_CONN_UPDATE:
        ESP_LOGI(TAG, "Connection update, status=%d", event->conn_update.status);
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "Encryption change, status=%d", event->enc_change.status);
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        ble_audio_on_subscribe(event->subscribe.attr_handle,
                               event->subscribe.cur_notify);
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU update conn=%u channel=%u value=%u",
                 event->mtu.conn_handle,
                 event->mtu.channel_id,
                 event->mtu.value);
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        int rc = ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc);
        if (rc == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    default:
        return 0;
    }
}

static void start_advertising(void)
{
    int rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_id_infer_auto err=%d", rc);
        last_error = 4300 + rc;
        advertising = false;
        return;
    }

    static const ble_uuid16_t hid_uuid = BLE_UUID16_INIT(0x1812);
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.appearance = ESP_HID_APPEARANCE_KEYBOARD;
    fields.appearance_is_present = 1;
    fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
    fields.tx_pwr_lvl_is_present = 1;
    fields.name = (uint8_t *)BLE_DEVICE_NAME;
    fields.name_len = strlen(BLE_DEVICE_NAME);
    fields.name_is_complete = 1;
    fields.uuids16 = &hid_uuid;
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields err=%d", rc);
        last_error = 4100 + rc;
        advertising = false;
        return;
    }

    struct ble_gap_adv_params params = {0};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    params.itvl_min = BLE_GAP_ADV_ITVL_MS(30);
    params.itvl_max = BLE_GAP_ADV_ITVL_MS(50);

    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                           &params, gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_start err=%d", rc);
        last_error = 4200 + rc;
        advertising = false;
        return;
    }

    last_error = 0;
    advertising = true;
    ESP_LOGI(TAG, "Advertising official HID as \"%s\"", BLE_DEVICE_NAME);
}

static void hidd_event_cb(void *handler_args, esp_event_base_t base,
                          int32_t id, void *event_data)
{
    esp_hidd_event_t event = (esp_hidd_event_t)id;
    esp_hidd_event_data_t *param = (esp_hidd_event_data_t *)event_data;

    switch (event) {
    case ESP_HIDD_START_EVENT:
        ESP_LOGI(TAG, "HID started");
        start_advertising();
        break;

    case ESP_HIDD_CONNECT_EVENT:
        ESP_LOGI(TAG, "HID connected");
        connected = true;
        advertising = false;
        last_error = 0;
        if (conn_handle != BLE_HS_CONN_HANDLE_NONE) {
            ble_audio_set_connection(conn_handle, true);
        }
        if (hid_dev) {
            esp_hidd_dev_battery_set(hid_dev, 100);
        }
        break;

    case ESP_HIDD_DISCONNECT_EVENT:
        ESP_LOGI(TAG, "HID disconnected, reason=%d", param->disconnect.reason);
        connected = false;
        advertising = false;
        conn_handle = BLE_HS_CONN_HANDLE_NONE;
        ble_audio_set_connection(BLE_HS_CONN_HANDLE_NONE, false);
        start_advertising();
        break;

    case ESP_HIDD_PROTOCOL_MODE_EVENT:
        ESP_LOGI(TAG, "Protocol mode: %s",
                 esp_hid_protocol_mode_str(param->protocol_mode.protocol_mode));
        break;

    case ESP_HIDD_CONTROL_EVENT:
        ESP_LOGI(TAG, "Control point: 0x%02x", param->control.control);
        break;

    case ESP_HIDD_OUTPUT_EVENT:
        ESP_LOGI(TAG, "Output report id=%u len=%u",
                 param->output.report_id, param->output.length);
        break;

    case ESP_HIDD_FEATURE_EVENT:
        ESP_LOGI(TAG, "Feature report id=%u len=%u",
                 param->feature.report_id, param->feature.length);
        break;

    case ESP_HIDD_STOP_EVENT:
        ESP_LOGI(TAG, "HID stopped");
        connected = false;
        advertising = false;
        ble_audio_set_connection(BLE_HS_CONN_HANDLE_NONE, false);
        break;

    default:
        break;
    }
}

static void host_task(void *param)
{
    ESP_LOGI(TAG, "NimBLE host task running");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void configure_security(void)
{
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC |
                                 BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC |
                                   BLE_SM_PAIR_KEY_DIST_ID;

    ble_store_config_init();
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
}

void ble_hid_init(void)
{
    ESP_LOGI(TAG, "Initialising official ESP-IDF NimBLE HID...");

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        last_error = 4001;
        return;
    }

    configure_security();

    err = esp_hidd_dev_init(&hid_config, ESP_HID_TRANSPORT_BLE,
                            hidd_event_cb, &hid_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_hidd_dev_init failed: %s", esp_err_to_name(err));
        last_error = 4002;
        return;
    }

    int rc = ble_svc_gap_device_name_set(BLE_DEVICE_NAME);
    if (rc != 0) {
        ESP_LOGW(TAG, "GAP device name set failed: %d", rc);
    }

    err = esp_hidd_dev_battery_set(hid_dev, 100);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Initial battery set failed: %s", esp_err_to_name(err));
    }

    rc = ble_audio_gatt_register();
    if (rc != 0) {
        ESP_LOGE(TAG, "custom audio GATT registration failed: %d", rc);
        last_error = 4600 + rc;
        return;
    }

    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "Official BLE HID initialised");
}

static void send_kb_report(void)
{
    if (!hid_dev || !connected) {
        return;
    }

    esp_err_t err = esp_hidd_dev_input_set(hid_dev,
                                           HID_MAP_INDEX_KEYBOARD,
                                           HID_REPORT_ID_KEYBOARD,
                                           kb_report,
                                           sizeof(kb_report));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "input report failed: %s", esp_err_to_name(err));
    }
}

void ble_hid_send_key(uint8_t keycode)
{
    if (!connected) {
        return;
    }
    ble_hid_key_press(keycode);
    vTaskDelay(pdMS_TO_TICKS(20));
    ble_hid_key_release();
}

void ble_hid_key_press(uint8_t keycode)
{
    memset(kb_report, 0, sizeof(kb_report));
    kb_report[2] = keycode;
    send_kb_report();
}

void ble_hid_key_release(void)
{
    memset(kb_report, 0, sizeof(kb_report));
    send_kb_report();
}

bool ble_hid_is_connected(void)
{
    return connected || (hid_dev && esp_hidd_dev_connected(hid_dev));
}

bool ble_hid_is_advertising(void)
{
    return advertising;
}

int ble_hid_last_error(void)
{
    return last_error;
}

void ble_hid_readvertise(void)
{
    ESP_LOGW(TAG, "Re-advertising BLE HID; existing bonds preserved");

    if (conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        int rc = ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        if (rc != 0 && rc != BLE_HS_ENOTCONN) {
            ESP_LOGW(TAG, "ble_gap_terminate failed: %d", rc);
            last_error = 4500 + rc;
        }
        connected = false;
        conn_handle = BLE_HS_CONN_HANDLE_NONE;
        ble_audio_set_connection(BLE_HS_CONN_HANDLE_NONE, false);
        return;
    }

    if (!advertising) {
        start_advertising();
    }
}
