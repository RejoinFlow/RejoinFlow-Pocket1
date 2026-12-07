#pragma once
#include "esp_transport.h"
#include <stdint.h>
/* Call only while the single cloud transport mutex is held, and after closing
 * the previous HTTP/WS connection. The cache owns the returned transport. */
esp_transport_handle_t cb_tls_session_get(const char *origin,uint64_t now);
void cb_tls_session_remember(void);
esp_transport_handle_t cb_tls_session_borrow(void);
esp_transport_handle_t cb_tls_session_raw(void);
bool cb_tls_session_reusable(const char *origin,uint64_t now);

/* The owner must close even a handshake cancelled before HTTP_STATE_CONNECTED. */
void cb_tls_session_close(void);
/* Radio lease only, under the cloud mutex and with no active WS owner.
 * Free cached transport/ticket RAM; a later connection verifies normally. */
void cb_tls_session_reset(void);

/* Drop a failed handshake and stop reusing a rejected cached ticket for this origin. */
void cb_tls_session_failed(void);
