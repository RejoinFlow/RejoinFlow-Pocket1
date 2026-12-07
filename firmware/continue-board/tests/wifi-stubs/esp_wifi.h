#pragma once
#include <stdint.h>
#define ESP_OK 0
typedef struct {uint8_t ssid[33],bssid[6];int8_t rssi;} wifi_ap_record_t;
int esp_wifi_connect(void);
int esp_wifi_sta_get_ap_info(wifi_ap_record_t *);
int esp_wifi_disconnect(void);

typedef enum {WIFI_PS_NONE,WIFI_PS_MIN_MODEM,WIFI_PS_MAX_MODEM} wifi_ps_type_t;
int esp_wifi_get_ps(wifi_ps_type_t *);
