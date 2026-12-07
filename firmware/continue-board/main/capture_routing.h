#pragma once
#include "app.h"
/* Lock order: filesystem then cb_lock. No filesystem work on REC admission. */
void cb_capture_routing_init_locked(void);
void cb_capture_routing_begin_locked(const cb_record_t *,uint32_t organization_version);
void cb_capture_routing_saved(const char *recording_id);
void cb_capture_routing_cancel_locked(void);
bool cb_capture_routing_key(const char *,bool);
void cb_capture_routing_tick(void);
uint32_t cb_capture_routing_frame(uint8_t *);
void cb_capture_routing_shown_locked(uint32_t);
void cb_capture_routing_settings(const cJSON *);
cJSON *cb_capture_routing_next(const char *current_owner);
bool cb_capture_routing_ack(const cJSON *);
void cb_capture_routing_status(cJSON *);

void cb_capture_routing_result(const char *operation_id,int http_status);
