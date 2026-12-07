#pragma once
#include "policy.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "board_pins_v3_non_touch.h"
#else
#include "board_pins.h"
#endif
#ifdef CB_BOARD_V3_SD_NAND
#if !defined(CB_BOARD_V3_NON_TOUCH) || defined(CB_NO_TF)
#error "Soldered SD NAND requires the V3 SDSPI hardware"
#endif
#undef HT_BOARD_ID
#define HT_BOARD_ID "continue-v3-non-touch-sd-nand"
#endif
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdatomic.h>
#define CB_PROFILE "se0368nqw52-portrait-mono-v1"
#ifdef CB_BOARD_V3_NON_TOUCH
#define CB_VERSION_V3_NON_TOUCH "1.0.319"
#define CB_VERSION CB_VERSION_V3_NON_TOUCH
#else
#define CB_VERSION "1.0.158"
#endif
#ifdef CB_STARTUP_TRACE
void cb_boot_trace(const char *stage);
#endif
bool cb_display_home_shown_locked(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_first_refresh_confirmed(void);
bool cb_display_home_can_standby(void);
bool cb_display_retained_home_locked(void);
bool cb_display_home_navigation_locked(void);
bool cb_display_default_home_navigation_locked(void);
bool cb_display_sparks_capture_locked(void);
bool cb_display_spark_detail_shown_locked(void);
bool cb_display_kanshan_shown_locked(void);
bool cb_display_kanshan_retained_locked(void);
void cb_network_kanshan_open_locked(const char *thread);
#endif
int cb_display_local_home_focus_locked(int direction);
bool cb_display_home_capture_locked(void);
bool cb_display_oc_shown_locked(void);
#ifndef CB_STORE
#define CB_STORE "/outbox"
#endif
typedef struct {
    char id[CB_ID], hash[65], owner[65], created_at[40];
    uint32_t bytes, duration_ms;
    cb_context_t context;
} cb_record_t;
enum {CB_CARD_SLOTS=128,CB_FLASH_FILE_SLOTS=16,CB_FLASH_FILE_BASE=CB_SLOTS+CB_CARD_SLOTS,CB_STORAGE_SLOTS=CB_FLASH_FILE_BASE+CB_FLASH_FILE_SLOTS};
typedef struct {
    char session_id[CB_ID];uint32_t segment_index;bool session_ended;
    char book_id[CB_ID],book_version[65];uint32_t book_page,book_chapter;
} cb_record_extra_t;
extern SemaphoreHandle_t cb_lock, cb_fs_lock, cb_hw_lock;
extern atomic_bool cb_record_active, cb_record_stop, cb_display_busy;
extern atomic_bool cb_safe, cb_memory_ok, cb_storage_ready, cb_wifi_ready;
extern uint8_t *cb_pcm,*cb_pcm_second;
extern atomic_bool cb_audio_unsaved,cb_record_provisional,cb_record_discard;
extern char cb_boot_id[33], cb_hardware_id[33], cb_last_error[160];
extern char cb_record_state[32], cb_record_id[CB_ID];
extern cb_mode_t cb_mode;
extern atomic_bool cb_record_latched,cb_rec_pressed,cb_host_telemetry,cb_host_workflow;
extern bool cb_time_known;
extern bool cb_utc_offset_known;
extern int cb_utc_offset_minutes;
extern uint64_t cb_unix_ms,cb_sync_ms;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
extern cb_bundle_t *cb_bundle_storage;
#define cb_bundle (*cb_bundle_storage)
#else
extern cb_bundle_t cb_bundle;
#endif
extern cb_page_t cb_displayed;
extern char cb_display_revision[CB_REVISION];
extern bool cb_display_valid,cb_display_context_valid;
extern char cb_notice[40];
void cb_notify(const char *);
extern int cb_selected, cb_display_requested;
extern atomic_uint cb_pending;
uint64_t cb_now(void);
void cb_id(char out[33]);
void cb_error(const char *message);
cJSON *cb_status(void);
cJSON *cb_context_json(const cb_context_t *);
bool cb_context_parse(const cJSON *,cb_context_t *);
bool cb_context_valid(const cb_context_t *);
bool cb_board_init(void);
bool cb_rail(unsigned,bool);
bool cb_read(uint8_t,uint8_t,uint8_t *,size_t);
bool cb_write(uint8_t,uint8_t,uint8_t);
int cb_i2c_error(uint8_t);
bool cb_pin(int,int);
bool cb_recording_indicator_init(void);
bool cb_recording_indicator_start(void);
uint32_t cb_recording_indicator_begin(void);
void cb_recording_indicator_error(void);
void cb_recording_indicator_error_for(uint32_t);
void cb_recording_indicator_snapshot(bool *,int *,const char **);
bool cb_recording_indicator(bool);
bool cb_recording_indicator_active(void);
int cb_recording_indicator_level(void);
typedef struct {unsigned attempts,failures,last_attempt_succeeded;int last_failure_code;unsigned last_failure_stage,last_failure_at_ms,internal_free_at_failure,largest_dma_at_failure;} cb_audio_diagnostics_t;
void cb_audio_diagnostics(cb_audio_diagnostics_t *out);
void cb_audio_capture_status(cJSON *out);
bool cb_audio_check(void);
bool cb_capture(uint8_t *,size_t *,const char **);
typedef uint8_t *(*cb_segment_sink_t)(uint8_t *,size_t,bool,void *);
bool cb_capture_stream(uint8_t *,cb_segment_sink_t,void *,const char **,bool desktop_dictation);
bool cb_capture_stream_limited(uint8_t *,size_t,cb_segment_sink_t,void *,const char **,bool desktop_dictation);
bool cb_recorder_start(void);
bool cb_recorder_freeze_context_locked(void);
/* Only an open take can be discarded. Release has already handed off to save. */
static inline bool cb_recorder_cancel_active_locked(void){
    if(!cb_record_active||cb_record_stop)return false;
    cb_record_discard=true;
    cb_record_stop=true;
    return true;
}
bool cb_recorder_run(const cb_record_t *);
bool cb_recorder_discarded(void);
unsigned cb_recorder_min_pcm_bytes(void);
const char *cb_recorder_failure_notice(void);
void cb_record_set_state(const char *);
#ifdef CB_BOARD_V3_NON_TOUCH
#define CB_DISPLAY_STACK_BYTES 12288
#define CB_NAVIGATION_STACK_BYTES 8192
#else
#define CB_DISPLAY_STACK_BYTES 8192
#define CB_NAVIGATION_STACK_BYTES 6144
#endif
void cb_display_task(void *);
void cb_display_usb_status(cJSON *);
void cb_display_spark_usb_status(cJSON *);
void cb_display_off(void);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_display_shutdown_off(void);
bool cb_display_shutdown_request(void);
bool cb_display_shutdown_pending(void);
void cb_display_shutdown_restore(void);
#endif
bool cb_display_activity(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_key_activity(void);
bool cb_display_top_key_activity(void);
void cb_display_record_activity(const char *recording_id);
bool cb_display_spark_result_locked(int selected, bool terminal);
#endif
void cb_display_notify(void);
void cb_display_record_complete(void);
bool cb_display_copy_handoff_locked(uint8_t *,const cb_page_t *,const char *);
void cb_display_standby(void);
bool cb_display_is_standby(void);
bool cb_display_is_standby_locked(void);
void cb_display_motion_activity_locked(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_orientation_sample(const double a[3],const double g[3],uint32_t now);
void cb_display_orientation_usb_status(cJSON *);
#endif
extern atomic_bool cb_home_after_record;
bool cb_storage_mount(bool initialize);
int cb_storage_reserve(void);
#ifdef CB_BOARD_V3_NON_TOUCH
int cb_storage_reserve_short_internal(size_t minimum_bytes,size_t *max_bytes);
#endif
int cb_storage_free_slots(void);
#ifdef CB_BOARD_V3_NON_TOUCH
int cb_storage_pools_status_locked(cJSON *storage);
#endif
unsigned cb_storage_capacity_locked(void);
void cb_storage_cancel(int);
bool cb_storage_commit(int,const cb_record_t *,const uint8_t *);
bool cb_storage_commit_extra(int,const cb_record_t *,const cb_record_extra_t *,const uint8_t *);
bool cb_storage_extra(int,cb_record_extra_t *);
int cb_storage_reserve_internal(void);
bool cb_storage_peek(int *,cb_record_t *);
bool cb_storage_peek_slot(int,cb_record_t *);
bool cb_storage_read(int,size_t,uint8_t *,size_t);
bool cb_storage_ack(int,const cb_record_t *,const cJSON *);
/* Caller holds cb_fs_lock and has independently verified the exact slot. */
bool cb_storage_retire_locked(int,const cb_record_t *);
bool cb_bundle_install(const cJSON *);
bool cb_bundle_installing(void);
void cb_bundle_status(cJSON *);
bool cb_network_frame(const char *,uint8_t *);
bool cb_bundle_load(void);
bool cb_cache_legacy_tabs_locked(void);
bool cb_frame_read(int,uint8_t *);
bool cb_cache_persist_selection(const char *);
void cb_network_task(void *);
void cb_network_wake(void);
void cb_network_dictation_status_wake(void);
void cb_network_upload_wake(void);
void cb_network_record_saved(int slot,const char *id);
bool cb_network_defer_background(void);
#ifdef CB_BOARD_V3_NON_TOUCH
/* Schedule a verified list refresh after leaving a recorded OC conversation. */
void cb_network_oc_list_changed(void);
bool cb_display_page_pending(void);
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_network_media_try_lock(void);
void cb_network_media_unlock(bool changed);
#endif
bool cb_network_init(void);
extern atomic_bool cb_reconfiguring;
bool cb_record_admit(const char **refusal);
bool cb_storage_owners_match_locked(const char *);
bool cb_network_owner(char [65]);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_network_spark_owner_locked(const char owner[65]);
void cb_network_spark_history_wake(void);
#endif
void cb_action_request(const cb_page_t *,const char *operation_id);
void cb_record_begin(void);
extern atomic_bool cb_always_on;
void cb_always_on_receive(const cJSON *control,uint64_t sent_at);
void cb_key(const char *,bool);
void cb_navigation_input_status(cJSON *);
typedef struct {char thread[CB_ID],frame[CB_ID],revision[CB_REVISION],action[16];} cb_item_command_t;
bool cb_item_request(const cb_item_command_t *);
void cb_item_result(bool);
void cb_item_failure(const char *);
void cb_management_shown_locked(const char *);
void cb_management_record_complete_locked(void);
void cb_management_cancel_locked(void);
bool cb_management_active(void);

void cb_management_target_locked(cJSON *);

void cb_network_retry_status(cJSON *out);

/* Local maintenance command; never used as an OTA progress receipt. */
cJSON *cb_display_update_command(const char *json);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_update_back_locked(void);
#endif

void cb_recorder_capture_fault(void);
