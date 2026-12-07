#pragma once
#include "app.h"
void cb_cloud_events_init(const char *owner);
bool cb_cloud_events_due(uint64_t now,bool allowed);
bool cb_cloud_events_pending(uint64_t now);
uint64_t cb_cloud_events_cursor(void);
uint64_t cb_cloud_events_head(void);
bool cb_cloud_events_receive(const cJSON *,uint64_t now);
void cb_cloud_events_complete(bool bundle_ok,uint64_t now);
void cb_cloud_events_defer(uint64_t now);
bool cb_cloud_events_checkpoint_busy(void);
/* Authenticated refresh hints outlive the socket that delivered them. These
 * generations are cache work only, never event cursors or display receipts. */
unsigned cb_cloud_events_refresh_hint(void);
void cb_cloud_events_refresh_head(uint64_t); /* Caller holds cb_lock. */
unsigned cb_cloud_events_refresh_pending(void);
void cb_cloud_events_refresh_complete(unsigned generation);
