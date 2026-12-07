#pragma once
#include "esp_http_client.h"
#include "app.h"
cJSON *cb_network_ui_request(esp_http_client_method_t,const char *,const cJSON *,size_t,int *);
cJSON *cb_network_ui_prepare(esp_http_client_method_t,const char *,const cJSON *,size_t,int *);
