#pragma once
#include "cJSON.h"
#include <stdbool.h>
#include <stddef.h>
typedef struct {char ssid[33];int rssi;unsigned channel;const char *security;} cb_wifi_network_t;
/* Caller already owns a running STA radio lease. No NVS/mode/lease changes. */
const char *cb_wifi_scan_collect(cb_wifi_network_t *,size_t,size_t *,bool (*)(void *),void *);
cJSON *cb_wifi_scan(void);
