#include <string.h>
/* Optional workflow dependencies for legacy unit fixtures. Production media,
 * power policy and book-transfer behavior have their own integration tests. */
#include "app.h"
#include "books.h"
#include "card_audio.h"
#include "hardware_diagnostics.h"
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_REAL_LOCAL_SPARK_VIEW)
#include "local_spark_view.h"
char cb_local_spark_selection[CB_ID];
unsigned cb_local_spark_recent_revision;
bool cb_local_spark_navigate(const char *key,bool held){(void)key;(void)held;return false;}
unsigned workflow_auto_spark_actions;
void cb_local_spark_home_open(const char *id){(void)id;}
bool cb_local_spark_open_pending_locked(void){return false;}
void cb_local_spark_resume_open(unsigned storage_wait_ticks){(void)storage_wait_ticks;}
cb_local_spark_open_t cb_local_spark_after_save(const char *id,unsigned revision){(void)id;(void)revision;workflow_auto_spark_actions++;return CB_LOCAL_SPARK_OPENED;}
bool cb_local_spark_frame_locked(uint8_t *frame,const char *id,cb_page_t *page,const char *notice){
    (void)frame;(void)id;(void)page;(void)notice;return false;
}
bool cb_local_spark_reminder_frame_locked(uint8_t *frame,unsigned rotation,const char *after,unsigned top,unsigned rows,char id[CB_ID]){
    (void)frame;(void)rotation;(void)after;(void)top;(void)rows;if(id)id[0]=0;return false;
}
bool cb_local_spark_list_frame_locked(uint8_t *frame,const char *id,cb_page_t *page){(void)frame;(void)id;(void)page;return false;}
uint32_t workflow_cover_duration_ms;
bool cb_local_spark_cover_locked(uint32_t *duration_ms){
    *duration_ms=workflow_cover_duration_ms;
    return *duration_ms!=0;
}
#endif
#define WEAK
WEAK atomic_bool cb_audio_unsaved;
bool workflow_audio_sampling;
WEAK bool cb_haptic_sampling(void){return workflow_audio_sampling;}
WEAK uint8_t *cb_pcm_second;
WEAK void cb_pm_activity(void){}
WEAK bool cb_pm_idle(void){return false;}
bool workflow_standby;
WEAK bool cb_pm_standby(void){return workflow_standby;}
WEAK bool cb_pm_standby_pending(void){return workflow_standby;}
#ifdef CB_BOARD_V3_NON_TOUCH
unsigned workflow_wake_lights;
WEAK void cb_ambient_wake(void){workflow_wake_lights++;}
#ifndef CB_REAL_IMU
bool workflow_imu_display_parked;
uint32_t cb_imu_home_input_epoch(void){return 1;}
void cb_network_home_status_wake(void){}
void cb_imu_set_display_parked(bool parked){workflow_imu_display_parked=parked;}
#endif
WEAK void cb_network_wake(void){}
WEAK void cb_network_kanshan_open_locked(const char *thread){(void)thread;}
WEAK void cb_live_prepare(void){}
unsigned workflow_oc_list_changes;
WEAK void cb_network_oc_list_changed(void){workflow_oc_list_changes++;}
#endif
WEAK void cb_diagnostics_interrupt_light(void){}
WEAK bool cb_diagnostics_display_pending(void){return false;}
WEAK bool cb_diagnostics_display_take(bool *full){(void)full;return false;}
WEAK void cb_diagnostics_display_complete(cb_diag_result_t result){(void)result;}
WEAK void cb_pm_work_begin(void){}
WEAK void cb_pm_work_end(void){}
#ifndef CB_REAL_READER
#ifndef CB_TEST_NAV
WEAK bool cb_books_key(const char *key,bool held){(void)key;(void)held;return false;}
#endif
WEAK bool cb_books_frame_locked(uint8_t *frame,cb_page_t *page,char *revision){(void)frame;(void)page;(void)revision;return false;}
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_REAL_LOCAL_SPARK_VIEW)
WEAK const uint8_t *cb_books_workspace_tabs_locked(uint8_t *scratch){(void)scratch;return NULL;}
#endif
WEAK bool cb_books_fullscreen(void){return false;}
WEAK bool cb_books_chrome_drawing;
WEAK void cb_books_immersive_input_locked(void){}
WEAK bool cb_books_immersive_repaint_locked(bool shown_fullscreen){(void)shown_fullscreen;return false;}
#ifdef CB_BOARD_V3_NON_TOUCH
WEAK bool cb_books_sample_landscape_locked(uint8_t *frame,const cb_page_t *page,const char *revision,cb_orientation_t orientation){
    (void)frame;(void)page;(void)revision;(void)orientation;return false;
}
void (*workflow_home_book_paint)(uint8_t *,unsigned);
WEAK bool cb_books_home_frame_locked(uint8_t *frame,unsigned y,char id[CB_ID],char version[CB_REVISION]){
    if(!workflow_home_book_paint)return false;
    strcpy(id,"sample-book");strcpy(version,"sample-edition");
    workflow_home_book_paint(frame,y);
    return true;
}
WEAK bool cb_books_home_open(const char *id,const char *version){(void)id;(void)version;return false;}
WEAK bool cb_books_cached_shelf_locked(uint8_t *frame,cb_page_t *page,char *revision){(void)frame;(void)page;(void)revision;return false;}
WEAK bool cb_books_shelf_refresh_pending_locked(void){return false;}
WEAK bool cb_books_user_page_pending_locked(void){return false;}
WEAK void cb_books_cached_shelf_shown_locked(void){}
WEAK bool cb_books_reading_text(void){return false;}
WEAK bool cb_books_cached_reading_locked(const cb_page_t *page,const char *revision){(void)page;(void)revision;return false;}
WEAK void cb_books_shown_split_locked(const cb_page_t *page,const char *revision){(void)page;(void)revision;}
#endif
WEAK void cb_books_capture_discarded(void){}
WEAK void cb_books_hidden_locked(void){}
WEAK void cb_books_shown_locked(const cb_page_t *page,const char *revision){(void)page;(void)revision;}
WEAK void cb_books_restore_shown_locked(const cb_page_t *page,const char *revision){(void)page;(void)revision;}
WEAK void cb_books_note_saved(const cb_record_t *record,const cb_record_extra_t *extra){(void)record;(void)extra;}
WEAK bool cb_books_return_after_capture_locked(void){return false;}

#endif
WEAK unsigned cb_card_pending_locked(void){return 0;}
WEAK int cb_card_reserve_locked(void){return -1;}
#ifdef CB_BOARD_V3_NON_TOUCH
WEAK int cb_card_reserve_short_internal_locked(size_t minimum,size_t *max){(void)minimum;(void)max;return -1;}
#endif
WEAK int cb_card_free_slots_locked(void){return 0;}
WEAK unsigned cb_card_reserved_locked(void){return 0;}
WEAK void cb_card_cancel_locked(int slot){(void)slot;}
WEAK bool cb_card_commit_locked(int slot,const cb_record_t *r,const cb_record_extra_t *e,const uint8_t *pcm){(void)slot;(void)r;(void)e;(void)pcm;return false;}
WEAK bool cb_card_peek_locked(int *slot,cb_record_t *r){(void)slot;(void)r;return false;}
WEAK bool cb_card_extra_locked(int slot,cb_record_extra_t *e){(void)slot;(void)e;return false;}
WEAK bool cb_card_read_locked(int slot,size_t offset,uint8_t *out,size_t n){(void)slot;(void)offset;(void)out;(void)n;return false;}
WEAK bool cb_card_ack_locked(int slot,const cb_record_t *r){(void)slot;(void)r;return false;}
WEAK bool cb_card_owners_locked(const char *owner){(void)owner;return true;}
WEAK bool cb_card_discard_locked(void){return true;}
WEAK bool cb_card_handover_locked(const char *dest){(void)dest;return true;}
WEAK bool cb_card_authorized_locked(const cb_record_t *r,const char *dest){(void)r;(void)dest;return false;}

atomic_bool cb_record_latched;

atomic_bool cb_host_workflow;


#ifndef CB_REAL_READER
WEAK void cb_books_error_frame(uint8_t *frame,cb_page_t *page,char *revision){(void)frame;(void)page;(void)revision;}

#endif

#ifndef CB_REAL_ROUTING
void cb_capture_routing_tick(void){}
bool cb_capture_routing_key(const char *key,bool held){(void)key;(void)held;return false;}
uint32_t cb_capture_routing_frame(uint8_t *frame){(void)frame;return 0;}
void cb_capture_routing_shown_locked(uint32_t revision){(void)revision;}
void cb_capture_routing_settings(const cJSON *j){(void)j;}
cJSON *cb_capture_routing_next(const char *owner){(void)owner;return NULL;}
bool cb_capture_routing_ack(const cJSON *j){(void)j;return false;}
void cb_capture_routing_result(const char *id,int status){(void)id;(void)status;}
#endif

#ifndef CB_REAL_NEARBY
#include "nearby.h"
#include "nearby_media.h"
bool cb_nearby_book_title_bitmap(const cb_nearby_book_t *book,uint8_t out[CB_NEARBY_TITLE_BYTES],uint8_t digest[32]){(void)book;(void)out;(void)digest;return false;}
void cb_nearby_cancel_request(void){}
void cb_nearby_snapshot(cb_nearby_snapshot_t *state){memset(state,0,sizeof(*state));}
bool cb_nearby_copy_title(uint32_t generation,uint8_t out[1856]){(void)generation;(void)out;return false;}
bool cb_nearby_begin_send(cb_media_t media,const char *path,unsigned chapter,bool whole){(void)media;(void)path;(void)chapter;(void)whole;return false;}
bool cb_nearby_begin_receive(cb_media_t media){(void)media;return false;}
bool cb_nearby_select(unsigned candidate,uint32_t generation){(void)candidate;(void)generation;return false;}
bool cb_nearby_confirm(uint32_t generation){(void)generation;return false;}
#endif
atomic_bool cb_record_provisional,cb_record_discard;

#ifdef CB_REAL_READER
void cb_record_begin(void){}
#endif

#ifndef CB_REAL_TOOLS
bool cb_tools_controller_active(void){return false;}
bool cb_tools_key(const char *key,bool held){(void)key;(void)held;return false;}
void cb_tools_config(const cJSON *j){(void)j;}
void cb_tools_motion(const double a[3],const double g[3]){(void)a;(void)g;}
bool workflow_shake;
bool cb_tools_motion_polling(void){return workflow_shake;}
#endif

void cb_pm_cover(void){}
unsigned cb_tools_view(void){return 0;}
void cb_tools_frame(uint8_t *f,unsigned v){(void)f;(void)v;}
void cb_tools_exit(void){}
#ifndef CB_REAL_CLOUD
bool cb_cloud_enabled(void){return false;}
bool cb_cloud_faulted(void){return false;}
bool cb_cloud_ui_battery_percent(void){return true;}
unsigned cb_cloud_ui_version(void){return 0;}
void cb_cloud_ui_poll(void){}
void cb_cloud_ui_shown_locked(unsigned version,const cb_page_t *page,const char *revision){(void)version;(void)page;(void)revision;}
void cb_live_feed(const uint8_t *data,size_t bytes){(void)data;(void)bytes;}
void cb_live_preview_poll(void){}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_live_prepare_sparks(void){}
#endif
bool cb_live_preview_ready(void){return false;}
bool cb_live_text_expected(void){return false;}
bool cb_live_preview_frame(uint8_t *frame,const char *id){(void)frame;(void)id;return false;}
void cb_live_preview_shown(bool ok){(void)ok;}
void cb_live_question_hidden_locked(void){}
unsigned cb_live_feedback(void){return 0;}
#endif

bool cb_card_commit_reading_locked(int s,const cb_record_t *r,const cb_record_extra_t *e,const cb_frozen_reading_t *f,const uint8_t *p){(void)f;return cb_card_commit_locked(s,r,e,p);}
bool cb_card_reading_locked(int s,cb_frozen_reading_t *r){(void)s;memset(r,0,sizeof(*r));return false;}

#ifndef CB_REAL_PANEL
bool cb_panel_active(void){return false;}
unsigned cb_panel_revision(void){return 0;}
unsigned cb_panel_frame(uint8_t *out){(void)out;return 0;}
void cb_panel_shown_locked(unsigned revision){(void)revision;}
void cb_panel_cancel(void){}
bool cb_panel_key(const char *key,bool held,bool remote){(void)key;(void)held;(void)remote;return false;}
#ifndef CB_TEST_NAV
unsigned cb_test_handoffs;
void cb_panel_handoff(const cb_page_t *page,const char *rev){(void)rev;(void)page;cb_test_handoffs++;}
#endif
void cb_panel_recording_hint(uint8_t *out){(void)out;}
#ifdef CB_BOARD_V3_NON_TOUCH
unsigned workflow_focus_opens;
void cb_panel_focus_open(void){workflow_focus_opens++;}
#endif
#endif
#ifdef CB_TEST_EXPLORE_NO_NAV
#include "zhihu_explore.h"
cb_explore_view_t cb_zhihu_explore_view_locked(void){return (cb_explore_view_t){0};}
const char *cb_zhihu_explore_pin_locked(void){return "";}
bool cb_zhihu_explore_annotation_locked(const cb_page_t *page){(void)page;return false;}
#endif
#ifndef CB_REAL_SETTINGS
bool workflow_upload_allowed=true;
unsigned workflow_upload_percent;
#ifdef CB_REAL_LOCAL_SPARK_VIEW
atomic_bool cb_wifi_ready=true;
#endif
int cb_network_upload_percent(const char *recording_id,bool *active){
    bool known=!strcmp(recording_id,"older-spark");
    if(active)*active=known;
    return known?(int)workflow_upload_percent:-1;
}
bool cb_settings_upload_allowed(void){return workflow_upload_allowed;}
bool cb_settings_recording_allowed(void){return true;}
#endif

void cb_action_dictation_cancel(void){}
void cb_action_dictation_config(const cJSON *j){(void)j;}

bool cb_live_choice_key(const char *key,bool held){(void)key;(void)held;return false;}
bool cb_live_preview_key(const char *key,bool held){(void)key;(void)held;return false;}

unsigned workflow_live_cancels;
void cb_live_end(bool cancel){if(cancel)workflow_live_cancels++;}

unsigned workflow_capture_faults;
void cb_recorder_capture_fault(void){workflow_capture_faults++;}
unsigned cb_recorder_min_pcm_bytes(void){return 0;}

/* Fixture has no updater or alternate boot slots. */
bool cb_ota_frame(uint8_t *out,unsigned *revision){(void)out;*revision=0;return false;}
void cb_ota_frame_shown(unsigned revision){(void)revision;}
#ifdef CB_BOARD_V3_NON_TOUCH
unsigned workflow_ota_success_replacements;
void cb_ota_replace_done_locked(void){workflow_ota_success_replacements++;}
#endif
bool cb_ota_key(const char *key,bool held,bool remote){(void)key;(void)held;(void)remote;return false;}
#ifdef CB_TEST_EXPLORE_NVS
#include "nvs.h"
int nvs_open(const char *name,int mode,nvs_handle_t *handle){(void)name;(void)mode;(void)handle;return ESP_FAIL;}
int nvs_get_blob(nvs_handle_t handle,const char *key,void *out,size_t *size){(void)handle;(void)key;(void)out;(void)size;return ESP_FAIL;}
int nvs_set_blob(nvs_handle_t handle,const char *key,const void *input,size_t size){(void)handle;(void)key;(void)input;(void)size;return ESP_FAIL;}
int nvs_commit(nvs_handle_t handle){(void)handle;return ESP_FAIL;}
void nvs_close(nvs_handle_t handle){(void)handle;}
#endif
