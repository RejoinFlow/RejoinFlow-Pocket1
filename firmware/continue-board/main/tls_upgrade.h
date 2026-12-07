#pragma once
#include "esp_transport.h"
#include <stdint.h>
/* Non-owning WS parent. A one-shot reuse grant is restricted to this host/port.
 * The caller holds the cloud TLS mutex until this adapter is destroyed. */
esp_transport_handle_t cb_tls_upgrade_parent(esp_transport_handle_t raw,const char *host,int port,bool reuse);
void cb_tls_upgrade_warm_only(esp_transport_handle_t adapter);
void cb_tls_upgrade_window(esp_transport_handle_t adapter,uint64_t deadline,bool (*cancelled)(void *),void *context);
bool cb_tls_upgrade_reused(esp_transport_handle_t adapter);
unsigned cb_tls_upgrade_connect_ms(esp_transport_handle_t adapter);

void cb_tls_upgrade_diagnostics(esp_transport_handle_t,int *,int *,int *,unsigned *);
