#pragma once
#include "policy.h"

/* Network-task-owned state: remember only a receipt already accepted and
   durably committed by cb_storage_ack. Never interpret an HTTP code as ACK. */
typedef struct {
    bool pending;
    char recording_id[CB_ID];
} cb_delivery_receipt_t;
typedef struct {
    bool mark_received;
    bool received_notice;
} cb_delivery_effect_t;
bool cb_delivery_accept(cb_delivery_receipt_t *,const char *recording_id);
/* Caller holds cb_lock through decision and effect application. An active REC
   retains the receipt for reconciliation after its own state/notice settles. */
cb_delivery_effect_t cb_delivery_reconcile(cb_delivery_receipt_t *,bool recording_active,
    unsigned pending,const char *current_id,const char *recording_state,const char *notice);

typedef enum { CB_DELIVERY_NONE,CB_DELIVERY_UPLOAD,CB_DELIVERY_SETTINGS,CB_DELIVERY_BUNDLE } cb_delivery_work_t;
cb_delivery_work_t cb_delivery_next(unsigned pending,bool settings_due,bool bundle_due,bool display_busy);

unsigned cb_delivery_bundle_interval_ms(bool idle,bool recent_capture);
/* Cloud events and a just-accepted durable receipt bypass a quiet 5 s fallback.
   LAN retains its existing awake/recent-capture cadence. */
bool cb_delivery_bundle_due(bool cloud,bool idle,bool recent_capture,uint64_t elapsed_ms,
    bool event_pending,bool receipt_pending);

unsigned cb_delivery_loop_delay_ms(bool standby,bool idle,bool upload_progress,bool standby_audio_active);

/* Only the V3 network task owns or resets this per-physical-wake budget. */
typedef struct {
    uint64_t retry_at, until;
    unsigned attempts, physical_input;
} cb_standby_spark_budget_t;
void cb_delivery_standby_spark_observe(cb_standby_spark_budget_t *,unsigned physical_input);
bool cb_delivery_standby_spark_due(const cb_standby_spark_budget_t *,uint64_t now);
void cb_delivery_standby_spark_begin(cb_standby_spark_budget_t *,uint64_t now,bool power_ok);

/* At most one due maintenance turn before a pending raw-audio step. */
cb_delivery_work_t cb_delivery_schedule(unsigned pending,bool settings_due,bool bundle_due,bool display_busy,bool *upload_turn);
unsigned cb_wifi_reconnect_delay_ms(unsigned attempt);
