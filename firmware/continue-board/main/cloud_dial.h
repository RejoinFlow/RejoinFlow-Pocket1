#pragma once
#include "esp_transport.h"
#include "cJSON.h"
#include <stdbool.h>

/* One wrapper around the TLS transport shared by the HTTP and WebSocket clients.
   The caller owns both transports and destroys the TLS transport before releasing the retained SNI string. */
esp_transport_handle_t cb_cloud_dial_create(esp_transport_handle_t raw,const char *origin);
enum { CB_CLOUD_RAW_WRITE_POLL_MS=80 };
/* Set under the TLS mutex by the async raw HTTP owner; clear before release. */
void cb_cloud_dial_set_live_preempt(esp_transport_handle_t route,bool (*should_yield)(void));
void cb_cloud_dial_no_http_reply(void);
void cb_cloud_dial_status(cJSON *out);
