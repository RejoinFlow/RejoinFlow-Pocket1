#pragma once
int esp_event_loop_create_default(void);

#include <stdint.h>
typedef int esp_event_base_t;
typedef void *esp_event_handler_instance_t;
enum {WIFI_EVENT=1,WIFI_EVENT_SCAN_DONE=2};
enum {IP_EVENT=2,ESP_EVENT_ANY_ID=-1,WIFI_EVENT_STA_START=3,WIFI_EVENT_STA_STOP=4,WIFI_EVENT_STA_CONNECTED=5,WIFI_EVENT_STA_DISCONNECTED=6,IP_EVENT_STA_GOT_IP=7,IP_EVENT_STA_LOST_IP=8};
int esp_event_handler_instance_register(esp_event_base_t,int32_t,void (*)(void *,esp_event_base_t,int32_t,void *),void *,esp_event_handler_instance_t *);
int esp_event_handler_instance_unregister(esp_event_base_t,int32_t,esp_event_handler_instance_t);
