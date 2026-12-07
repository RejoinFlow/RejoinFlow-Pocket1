#pragma once
#include "protocomm.h"
typedef struct {const char *name;unsigned uuid;} protocomm_ble_name_uuid_t;
typedef struct {uint8_t service_uuid[16];unsigned nu_lookup_count;protocomm_ble_name_uuid_t *nu_lookup;char device_name[32];} protocomm_ble_config_t;
int protocomm_ble_start(protocomm_t *,const protocomm_ble_config_t *);
int protocomm_ble_stop(protocomm_t *);
