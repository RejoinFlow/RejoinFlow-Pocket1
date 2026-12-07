#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_netif.h"
void cb_wifi_diagnostics_interface(esp_netif_t *);
void cb_wifi_connect_attempt(void);
bool cb_wifi_reconnect_if_unassociated(void);
/* Call from the network task. A false gate pauses recovery and requires a new
   full 30-second idle observation window; this never changes pairing or IP.
   Returns true only when a radio recovery SDK call was attempted, so callers
   can delay their ordinary unassociated connect retry for the next five seconds. */
bool cb_wifi_recover_dhcp(uint64_t now_ms, bool allowed);
void cb_wifi_task_started(bool status_task);
void cb_wifi_usb_status(cJSON *);