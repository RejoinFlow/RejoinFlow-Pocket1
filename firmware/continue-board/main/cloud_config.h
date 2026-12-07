#pragma once
#include "app.h"
enum { CB_CLOUD_CONFIG_VERSION=1, CB_CLOUD_ORIGIN_BYTES=161 };
typedef struct {
    uint32_t version,enabled;
    char base_url[CB_CLOUD_ORIGIN_BYTES],device_id[CB_ID],workspace_id[CB_ID],token[65];
} cb_cloud_config_t;
bool cb_cloud_origin(const char *,char host[CB_CLOUD_ORIGIN_BYTES],unsigned *port);
bool cb_cloud_config_valid(const cb_cloud_config_t *);
bool cb_cloud_config_parse(const char *,const cb_cloud_config_t *,cb_cloud_config_t *);
bool cb_cloud_load(cb_cloud_config_t *);
void cb_cloud_init(void);
void cb_cloud_cache_guard(void);
void cb_cloud_cache_accept(void);
bool cb_cloud_enabled(void);
bool cb_cloud_faulted(void);
const cb_cloud_config_t *cb_cloud_config(void);
void cb_cloud_owner(const cb_cloud_config_t *,char [65]);
const char *cb_cloud_relocate(const char *);
const char *cb_cloud_reconfigure(const char *,bool clear);
void cb_cloud_config_status(cJSON *);
