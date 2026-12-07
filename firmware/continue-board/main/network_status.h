#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "connection_feedback.h"
cb_connection_state_t cb_network_connection_state(void);
/* Use only with cb_lock held. */
cb_connection_state_t cb_network_connection_state_locked(void);
void cb_network_state_init(bool configured,bool paired,bool failed);
void cb_network_state_disconnect(int reason);
void cb_network_state_host(const char *host);
void cb_network_state_http(int status,bool status_route);
void cb_network_usb_status(cJSON *out);
void cb_network_state_cloud_http(int);
#ifdef CB_BOARD_V3_NON_TOUCH
unsigned cb_network_spark_http_session(const char *recording,size_t length);
bool cb_network_receipt_card_waiting(void);
#endif
