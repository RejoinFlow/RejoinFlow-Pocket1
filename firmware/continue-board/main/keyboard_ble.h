#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CB_KEYBOARD_BLE_MAX_PEERS 6
#define CB_KEYBOARD_BLE_NAME_BYTES 25

typedef enum {
    CB_KEYBOARD_BLE_STOPPED,
    CB_KEYBOARD_BLE_STARTING,
    CB_KEYBOARD_BLE_IDLE,
    CB_KEYBOARD_BLE_SCANNING,
    CB_KEYBOARD_BLE_CHOOSE,
    CB_KEYBOARD_BLE_CONNECTING,
    CB_KEYBOARD_BLE_PAIRING,
    CB_KEYBOARD_BLE_CONNECTED,
    CB_KEYBOARD_BLE_ERROR,
} cb_keyboard_ble_state_t;

typedef struct {
    cb_keyboard_ble_state_t state;
    bool has_known_peer;
    bool has_passkey;
    uint32_t passkey;
    unsigned count;
    char names[CB_KEYBOARD_BLE_MAX_PEERS][CB_KEYBOARD_BLE_NAME_BYTES];
} cb_keyboard_ble_snapshot_t;

typedef struct {
    // Clear pressed keys before interpreting data following a reset.
    bool reset;
    uint8_t data[8];
} cb_keyboard_ble_report_t;

// Give this module exclusive ownership of NimBLE from start through stop.
// All control calls run on one application worker, outside NimBLE callbacks.
bool cb_keyboard_ble_start(void);
bool cb_keyboard_ble_stop(void);
bool cb_keyboard_ble_scan(void);
bool cb_keyboard_ble_connect(unsigned index);
bool cb_keyboard_ble_reconnect(void);
bool cb_keyboard_ble_forget(void);
void cb_keyboard_ble_snapshot(cb_keyboard_ble_snapshot_t *out);
bool cb_keyboard_ble_take_report(cb_keyboard_ble_report_t *out);
