#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"
#define CB_WIFI_PROFILES_MAX 4
typedef struct { char ssid[33],password[65]; } cb_wifi_profile_t;
typedef struct { uint32_t magic,revision;uint8_t version,count,preferred,reserved;cb_wifi_profile_t profiles[CB_WIFI_PROFILES_MAX]; } cb_wifi_profiles_t;
bool cb_wifi_profiles_load(cb_wifi_profiles_t *);
bool cb_wifi_profiles_valid(const cb_wifi_profiles_t *);
const char *cb_wifi_profiles_preflight(const char *,const char *,uint32_t);
/* Caller receives actual committed revision/index. Never writes legacy config
   or reboots; uncertain persistence retains the recording admission barrier. */
const char *cb_wifi_profiles_upsert(const char *,const char *,uint32_t,uint32_t *,int *);
const char *cb_wifi_profiles_merge_json(const char *,cb_wifi_profiles_t *);
const char *cb_wifi_profiles_prepare(const char *,const char *,uint32_t,cb_wifi_profiles_t *);
/* Internal: caller must hold the existing reconfiguration/flash admission. */
bool cb_wifi_profiles_store(const cb_wifi_profiles_t *);
bool cb_wifi_profiles_persisted_matches(const cb_wifi_profiles_t *);
cJSON *cb_wifi_profiles_read(void);
void cb_wifi_profiles_usb_status(cJSON *);
void cb_wifi_profiles_active(uint32_t *,int *);
void cb_wifi_profiles_runtime(uint32_t,int,unsigned);
