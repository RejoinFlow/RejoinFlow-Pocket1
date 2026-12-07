#pragma once
#include <stdbool.h>
enum {CB_NEARBY_RADIO_CHANNEL=6};
bool cb_nearby_radio_begin(void);
/* BLE/QR first, without an initialized or connected Wi-Fi driver. */
bool cb_nearby_radio_begin_phone(void);
/* Set acquired when this caller must restore the radio, even after a partial failure. */
bool cb_nearby_radio_begin_ble_only(bool *acquired);
bool cb_nearby_radio_bulk(bool sending,const char *ssid,const char *psk);
bool cb_nearby_radio_end(bool resume);
/* Provisioning owns the same lease. These never write NVS or release it. */
bool cb_nearby_radio_trial(const char *ssid,const char *password);
bool cb_nearby_radio_trial_restore(void);
bool cb_nearby_radio_scan_ready(void);
