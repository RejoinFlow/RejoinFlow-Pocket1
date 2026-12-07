#pragma once
#include <sys/time.h>
typedef struct {const char *server; void (*sync_cb)(struct timeval *);} esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(s) {.server=(s)}
#ifndef ESP_OK
#define ESP_OK 0
#endif
int esp_netif_sntp_init(const esp_sntp_config_t *);
int esp_netif_sntp_start(void);
void esp_netif_sntp_deinit(void);
