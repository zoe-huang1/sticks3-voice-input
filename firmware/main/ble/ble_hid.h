#pragma once

#include <stdbool.h>
#include <stdint.h>

/** Initialize NimBLE, register HID + Battery GATT services, start advertising */
void ble_hid_init(void);

/** Send a single key press + release (complete keystroke). Non-blocking. */
void ble_hid_send_key(uint8_t keycode);

/** Send key press without release (for chording) */
void ble_hid_key_press(uint8_t keycode);

/** Release all keys */
void ble_hid_key_release(void);

/** True if a BLE central is connected */
bool ble_hid_is_connected(void);

/** True after advertising has started successfully */
bool ble_hid_is_advertising(void);

/** Last negative BLE startup/advertising error, or 0 if none */
int ble_hid_last_error(void);

/** Disconnect the current BLE host if needed, keep bonds, and advertise again. */
void ble_hid_readvertise(void);
