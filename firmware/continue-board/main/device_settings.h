#pragma once
#include "app.h"
void cb_settings_init(void);
bool cb_settings_recording_allowed(void);
bool cb_settings_upload_allowed(void);
bool cb_settings_local_only(void);
bool cb_settings_upload_paused(void);
bool cb_settings_policy_fault(void);
const char *cb_settings_set(bool paused,bool local);
void cb_settings_record_owner(char out[65]);
void cb_settings_status(cJSON *);
const char *cb_settings_receiver(bool cloud);
