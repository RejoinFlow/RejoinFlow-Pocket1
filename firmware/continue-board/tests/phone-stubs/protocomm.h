#pragma once
#include "esp_wifi.h"
#include <sys/types.h>
#include <stddef.h>
typedef struct {int value;} protocomm_t;
typedef esp_err_t (*phone_handler_t)(uint32_t,const uint8_t *,ssize_t,uint8_t **,ssize_t *,void *);
enum {ESP_ERR_INVALID_ARG=201,ESP_ERR_NO_MEM=202,ESP_ERR_INVALID_SIZE=203};
protocomm_t *protocomm_new(void);
void protocomm_delete(protocomm_t *);
int protocomm_set_security(protocomm_t *,const char *,const void *,const void *);
int protocomm_add_endpoint(protocomm_t *,const char *,phone_handler_t,void *);
