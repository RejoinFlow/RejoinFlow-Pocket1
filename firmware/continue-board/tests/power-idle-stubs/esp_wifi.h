#pragma once
#define WIFI_PS_NONE 0
#define WIFI_PS_MIN_MODEM 1
int esp_wifi_set_ps(int);

#define ESP_ERR_WIFI_NOT_INIT 0x3001
