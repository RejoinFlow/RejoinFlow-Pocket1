/* Compile the real board adapter and portable UC8279 driver. The fake panel
   captures its RAM stream for independent decoding in each physical mounting. */
void cb_recording_indicator_error(void);
#define CB_NO_TF
#include "../main/shared_spi.c"
#define cb_cloud_ui_shown_locked test_cloud_ui_shown_locked
#define cb_live_text_expected test_live_text_expected
#define cb_live_preview_ready test_live_preview_ready
#define cb_live_preview_frame test_live_preview_frame
#define cb_live_preview_shown test_live_preview_shown
#define cb_live_feedback test_live_feedback
#define cb_tools_view test_tools_view
#define cb_tools_frame test_tools_frame
#ifdef CB_BOARD_V3_NON_TOUCH
#define cb_ota_frame test_ota_frame
#define cb_ota_frame_shown test_ota_frame_shown
#endif
#include "../main/display.c"
static bool legacy_cache_header;
bool cb_cache_legacy_tabs_locked(void){return legacy_cache_header;}
#undef cb_cloud_ui_shown_locked
#undef cb_live_text_expected
#undef cb_live_preview_ready
#undef cb_live_preview_frame
#undef cb_live_preview_shown
#undef cb_live_feedback
#undef cb_tools_view
#undef cb_tools_frame
#undef cb_ota_frame
#undef cb_ota_frame_shown
#include <tools-ui.generated.h>
#include "bitmap_rle.h"
#include <assert.h>
atomic_bool cb_reconfiguring;
#include <setjmp.h>
#include <stdio.h>
#ifdef CB_REAL_READER
#include "reader-display-fixture.h"
bool cb_tools_shake_allowed_locked(void){return false;}
#endif

enum test_case { HOME_IMAGE, THREAD_TEXT, LOCAL_NOTICE, PAGE_NOTICE, REPEAT_FRAME, READ_FAILURE, REFRESH_FAILURE, OFFLINE_INSPIRATION, OFFLINE_THINKING, OFFLINE_OC,
    GC_LIMIT_DU, GC_LIMIT_UNCHANGED, TOTAL_LIMIT_UNCHANGED, GC_LIMIT_GC, TOTAL_LIMIT_DU, IDLE_RESTART, RECORDING_RESTART, WARM_READ_FAILURE, RECORDING_FEEDBACK, SAVED_FEEDBACK, NAVIGATION_HINT, SPARSE_CHANGE, CLOCK_IDLE, QUIET_RELEASE, STANDBY_KEYS, STANDBY_ACTION, STANDBY_RACE, STANDBY_RECORD, STANDBY_SPECIAL, STANDBY_FAILURE, STANDBY_CLEANUP_RACE };
static enum test_case test_case;
#ifdef CB_BOARD_V3_NON_TOUCH
static const char *usb_update_case;
static bool early_update_back;
extern unsigned workflow_ota_success_replacements;
#endif
extern unsigned cb_test_handoffs;
static const char *wake_key="back";
static unsigned opened;
static bool custom_cover,broken_cover,home_cover;
static bool stale_capture_failure;
static bool offline_home,release_write,ask_release,release_injected,save_write,save_injected;
static bool dictation_footer;
static unsigned dictation_view;
atomic_bool cb_rec_pressed;
#ifdef CB_REJECTION_DISPLAY
static bool rejection_case,rejection_panel;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool rejection_from_standby;
#endif
static unsigned rejected_haptics,rejected_captures,rejection_panel_paints,rejection_panel_shown,rejection_panel_cancels;
char cb_record_id[CB_ID];
bool cb_live_busy(void){return false;}
void cb_live_prepare(void){}
void cb_tools_dictation_started_locked(void){}
void cb_live_choice_voice_context_locked(cb_context_t *out){(void)out;}
void cb_haptic_rejected(void){assert(!cb_record_active&&!cb_rec_pressed);rejected_haptics++;}
void cb_record_begin(void){rejected_captures++;cb_record_active=true;}
void cb_notify(const char *text){snprintf(cb_notice,sizeof(cb_notice),"%s",text);cb_display_requested=cb_selected;}
bool cb_panel_active(void){return rejection_panel;}
unsigned cb_panel_revision(void){return rejection_panel?1:0;}
unsigned cb_panel_frame(uint8_t *out){if(!rejection_panel)return 0;memset(out,0,sizeof(uint8_t)*CB_FRAME_BYTES);rejection_panel_paints++;return 1;}
void cb_panel_shown_locked(unsigned rev){if(rejection_panel&&rev==1)rejection_panel_shown++;}
void cb_panel_cancel(void){rejection_panel=false;rejection_panel_cancels++;}
#endif
unsigned test_tools_view(void){return dictation_view;}
void test_tools_frame(uint8_t *out,unsigned view){assert(view==CB_DICTATION_RECORDING);assert(cb_bitmap_rle(out+680*66,112*66,cb_tools_footer[view-1].data,cb_tools_footer[view-1].size));}
static const char *retain_case,*prepare_case,*ai_late_case;
#if defined(CB_REAL_READER) && defined(CB_BOARD_V3_NON_TOUCH)
static const char *reader_review;
#ifdef CB_TEST_LOCKS
static const char *reader_back_case;
static bool reader_shelf_race,reader_shelf_loading;
static bool reader_fs_busy,reader_fs_locked,reader_back_injected,reader_fs_timeout;
static bool reader_fs_handoff;
static unsigned reader_back_sequence,reader_fs_waits,reader_fs_timeouts,reader_state_depth,reader_hw_depth;
static int reader_fs_token,reader_state_token,reader_hw_token;
#endif
#endif
static bool live_expected,live_ready,prepare_injected,shutting_down;
extern bool workflow_audio_sampling;
static unsigned live_feedback,live_frames,live_shown,preparation_activations,preparation_receipts;
static uint8_t first_text_ram[CB_FRAME_BYTES];
static uint8_t live_pixels[CB_FRAME_BYTES];
bool test_live_text_expected(void){return live_expected;}
bool test_live_preview_ready(void){return live_ready;}
bool test_live_preview_frame(uint8_t *out,const char *id){
    if(!live_ready){
        if(prepare_case&&!strcmp(prepare_case,"compose-race")&&!cb_record_active){live_ready=true;live_feedback=4;cb_record_ui_preview_changed_locked();}
        return false;
    }
#if defined(CB_REAL_READER) && defined(CB_BOARD_V3_NON_TOUCH)
    if(reader_review){
        assert(!strcmp(id,"book-note"));
        cb_ui_ascii_text(out,"A note from the last page.",52,234);
        live_frames++;
        return true;
    }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!strcmp(id,"explore-voice")){
        cb_ui_ascii_text(out,"MY POINT OF VIEW",52,234);
        live_frames++;
        return true;
    }
    if(!strcmp(id,"home-save")){
        cb_ui_ascii_text(out,"FIRST WORDS",52,190);
        live_frames++;
        return true;
    }
#endif
    assert(!strcmp(id,"prepare-rec"));memcpy(out,live_pixels,CB_FRAME_BYTES);live_frames++;return true;
}
void test_live_preview_shown(bool okay){assert(okay);live_shown++;}
unsigned test_live_feedback(void){return live_feedback;}
static unsigned shown_receipts,retained_refreshes,retained_receipts;
static uint8_t retained_ram[CB_FRAME_BYTES];
static bool retained_valid,retained_context,retained_menu;
void test_cloud_ui_shown_locked(unsigned version,const cb_page_t *page,const char *revision){(void)version;(void)page;(void)revision;shown_receipts++;}
extern bool status_fake_power;
extern uint8_t status_fake_source,status_fake_direction;
bool cb_item_request(const cb_item_command_t *command){(void)command;return false;}
void cb_panel_input_status_locked(cJSON *out){(void)out;}
atomic_bool cb_home_after_record;
void cb_action_request(const cb_page_t *page,const char *operation_id){(void)operation_id;assert(page);opened++;}
static jmp_buf finished;
static uint64_t clock_ms;
static unsigned loops,reads,refreshes,ram_bytes,busy_reads;
static unsigned window_x,window_y,window_width=99,window_height=528;
static unsigned first_refreshes,error_indications,rail_on,rail_off,device_removed,first_rail_off;
static int gpio_levels[64];
static uint8_t canonical[CB_FRAME_BYTES],original[CB_FRAME_BYTES],expected[CB_FRAME_BYTES],ram[CB_FRAME_BYTES];
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_REAL_LOCAL_SPARK_VIEW)
unsigned cb_pm_physical_input_generation(void){return 0;}
static const uint8_t *workspace_header_fixture;
#ifndef CB_REAL_READER
const uint8_t *cb_books_workspace_tabs_locked(uint8_t *scratch){
    (void)scratch;
    return strcmp(cb_bundle.revision,"tabs-current")?NULL:workspace_header_fixture;
}
#endif
#endif
static void retained_preview(const char *name);
#ifdef CB_BOARD_V3_NON_TOUCH
static bool first_ota_refresh_test;
bool cb_network_owner(char out[65]){out[0]='\0';return false;}
static bool v3_home_cover_test,v3_home_wake_rec,v3_wake_rec_injected,v3_home_clock_budget;
static bool v3_home_motion_wake;
static bool v3_pocket_home;
static bool v3_explore_recording_test;
extern bool workflow_standby;
extern bool workflow_imu_display_parked;
static const char *v3_home_wake_key;
static bool v3_home_repaint,v3_home_left_awake;
static const char *v3_home_save_test;
static bool v3_home_reminder_test,reminder_single_item,v3_home_dashboard_test,v3_home_spark_detail_test;
#ifndef CB_REAL_READER
extern void (*workflow_home_book_paint)(uint8_t *,unsigned);
static void home_sample_book(uint8_t *frame,unsigned y){
    cb_ui_ascii_text(frame,"Continue",40,y);
    cb_ui_ascii_text(frame,"Sample Author",40,y+32);
    cb_ui_ascii_text(frame,"13 / 36",376,y+73);
    memset(frame+(y+86)*66+5,0,27);
    memset(frame+(y+85)*66+5,0,10);
    memset(frame+(y+87)*66+5,0,10);
}
#endif
static uint32_t workflow_cover_duration_ms;
static bool workflow_saved_spark,workflow_synced_spark,workflow_result_sparks;
#include "local_sparks_storage.h"
#include "spark_list_layout.h"
static uint8_t workflow_spark_title[CB_SPARK_TITLE_HEIGHT*CB_SPARK_TITLE_ROW_BYTES];
static uint8_t workflow_spark_excerpt[CB_SPARK_EXCERPT_HEIGHT*CB_SPARK_TITLE_ROW_BYTES];
static bool workflow_spark_title_loaded;
static const char *workflow_spark_created_at;
unsigned cb_local_spark_recent_revision;
#ifndef CB_REAL_READER
void cb_settings_record_owner(char out[65]){out[0]=0;}
#endif
static bool v3_home_discovery_test;
bool cb_local_spark_reminder_ink_locked(const char owner[65],unsigned rotation,const char *after,
                                        const uint8_t **title,const uint8_t **excerpt,char id[CB_ID]){
    static uint8_t title_ink[CB_SPARK_TITLE_HEIGHT*CB_SPARK_TITLE_ROW_BYTES];
    static uint8_t excerpt_ink[CB_SPARK_EXCERPT_HEIGHT*CB_SPARK_TITLE_ROW_BYTES];
    if(owner[0]||!(v3_home_reminder_test||v3_home_dashboard_test))return false;
    memset(title_ink,255,sizeof(title_ink));memset(excerpt_ink,255,sizeof(excerpt_ink));
    const unsigned item=reminder_single_item?0:
        after&&after[0]?!strcmp(after,"spark-one"):rotation%2;
    for(unsigned y=4;y<20;y++){
        title_ink[y*CB_SPARK_TITLE_ROW_BYTES+2+4*item]=0;
        excerpt_ink[y*CB_SPARK_TITLE_ROW_BYTES+6+4*item]=0;
    }
    if(v3_home_dashboard_test){
        static uint8_t sample[CB_FRAME_BYTES];
        memset(sample,0xff,sizeof(sample));
        cb_ui_ascii_text(sample,v3_home_discovery_test&&item?"Library notes":"Reading in the park",40,2);
        for(unsigned y=0;y<CB_SPARK_TITLE_HEIGHT;y++)
            memcpy(title_ink+y*CB_SPARK_TITLE_ROW_BYTES,sample+y*66+5,CB_SPARK_TITLE_ROW_BYTES);
        memset(sample,0xff,sizeof(sample));
        cb_ui_ascii_text(sample,v3_home_discovery_test&&item?"Keep one useful quote":"Save the best ideas",40,5);
        for(unsigned y=0;y<CB_SPARK_EXCERPT_HEIGHT;y++)
            memcpy(excerpt_ink+y*CB_SPARK_TITLE_ROW_BYTES,sample+y*66+5,CB_SPARK_TITLE_ROW_BYTES);
    }
    if(v3_home_spark_detail_test){
        memcpy(workflow_spark_title,title_ink,sizeof(workflow_spark_title));
        memcpy(workflow_spark_excerpt,excerpt_ink,sizeof(workflow_spark_excerpt));
    }
    if(id)strcpy(id,v3_home_spark_detail_test?"older-spark":item?"spark-two":"spark-one");
    *title=title_ink;*excerpt=excerpt_ink;
    return true;
}
bool cb_local_spark_nth_locked(const char owner[65],unsigned n,bool include_history,cb_local_spark_t *out){
    (void)include_history;
    if(workflow_result_sparks){
        if(owner[0]||n>=6)return false;
        *out=(cb_local_spark_t){.duration_ms=4000,.awaiting_text=true};
        snprintf(out->recording_id,sizeof(out->recording_id),"example-%u",n);
        if(workflow_spark_created_at)strcpy(out->created_at,workflow_spark_created_at);
        else snprintf(out->created_at,sizeof(out->created_at),"2026-11-23T08:49:%02uZ",n+1);
        return true;
    }
    if(owner[0]||n>(unsigned)workflow_saved_spark)return false;
    *out=(cb_local_spark_t){.duration_ms=n?3168:1000};
    strcpy(out->recording_id,n?"home-save":"older-spark");
    if(workflow_synced_spark){
        if(!include_history)return false;
        strcpy(out->message_id,"verified-message");
        strcpy(out->created_at,"2026-11-22T06:25:00Z");
        out->duration_ms=4576;
    }
    return true;
}
bool cb_local_spark_find_locked(const char owner[65],const char *id,bool include_history,cb_local_spark_t *out){
    for(unsigned i=0;cb_local_spark_nth_locked(owner,i,include_history,out);i++)if(!strcmp(id,out->recording_id))return true;
    return false;
}
bool cb_local_spark_rank_locked(const char owner[65],const char *id,bool history,unsigned *rank){
    cb_local_spark_t row;
    for(unsigned i=0;cb_local_spark_nth_locked(owner,i,history,&row);i++)
        if(!strcmp(id,row.recording_id)){*rank=i;return true;}
    return false;
}
bool cb_local_spark_step_locked(const char owner[65],const char *id,int direction,bool include_history,cb_local_spark_t *out){
    return cb_local_spark_nth_locked(owner,!strcmp(id,"older-spark")&&direction>0?1:0,include_history,out);
}
unsigned cb_local_spark_count_locked(const char owner[65],bool include_history){
    (void)include_history;
    if(owner[0])return 0;
    return workflow_result_sparks?6:1+workflow_saved_spark;
}
bool cb_local_spark_pending_thread_locked(const char owner[65],const char *id){(void)owner;(void)id;return false;}
bool cb_local_spark_zhihu_locked(const char owner[65],const char *id,char *question){(void)owner;(void)id;(void)question;return false;}
int cb_local_spark_cached_detail_locked(const char owner[65],const char *id){(void)owner;(void)id;return -1;}
unsigned cb_local_spark_list_window_locked(const char owner[65],const char *id,
        cb_local_spark_t rows[CB_LOCAL_SPARK_LIST_ROWS],unsigned *start,unsigned *rank){
    unsigned total=cb_local_spark_count_locked(owner,true);
    *rank=0;
    cb_local_spark_rank_locked(owner,id,true,rank);
    *start=*rank/CB_LOCAL_SPARK_LIST_ROWS*CB_LOCAL_SPARK_LIST_ROWS;
    unsigned last=total>CB_LOCAL_SPARK_LIST_ROWS?total-CB_LOCAL_SPARK_LIST_ROWS:0;
    if(*start>last)*start=last;
    for(unsigned n=0;n<CB_LOCAL_SPARK_LIST_ROWS&&*start+n<total;n++)
        assert(cb_local_spark_nth_locked(owner,*start+n,true,&rows[n]));
    return total;
}
bool cb_local_spark_delete_pending_locked(const char owner[65],const char *id){(void)owner;(void)id;return false;}
bool cb_network_media_try_lock(void){return true;}
void cb_network_media_unlock(bool changed){(void)changed;}
const uint8_t *cb_local_spark_excerpt_locked(const char owner[65],const cb_local_spark_t *row){
    return !owner[0]&&v3_home_spark_detail_test&&!strcmp(row->recording_id,"older-spark")?workflow_spark_excerpt:NULL;
}
const uint8_t *cb_local_spark_title_locked(const char owner[65],const cb_local_spark_t *row){
    if(!owner[0]&&v3_home_spark_detail_test&&!strcmp(row->recording_id,"older-spark"))return workflow_spark_title;
    return !owner[0]&&workflow_spark_title_loaded&&!strcmp(row->recording_id,"example-0")?workflow_spark_title:NULL;
}
bool cb_live_spark_text_seen(const char owner[65],const char *id){
    (void)owner;(void)id;return false;
}
bool cb_local_spark_preview_frame_locked(uint8_t *frame,unsigned top,const char owner[65],const char *id){
    (void)frame;(void)top;(void)owner;(void)id;return false;
}
cb_local_spark_result_t cb_local_spark_result_locked(const char owner[65],const cb_local_spark_t *row){
    (void)owner;
    if(workflow_result_sparks){
        if(!strcmp(row->recording_id,"example-0"))return CB_SPARK_READY;
        if(!strcmp(row->recording_id,"example-1"))return workflow_spark_title_loaded?CB_SPARK_SILENT:CB_SPARK_RUNNING;
        if(!strcmp(row->recording_id,"example-2"))return CB_SPARK_FAILED;
    }
    return CB_SPARK_UNVERIFIED;
}
bool cb_local_spark_recent_locked(const char owner[65],uint32_t *out){
    *out=workflow_cover_duration_ms;return !owner[0]&&*out!=0;
}
extern bool workflow_upload_allowed;
static unsigned ota_revision=1,ota_shown_revision;
enum v3_display_case { V3_DISPLAY_DEFAULT, V3_WAKE_CLEAN, V3_BUSY_RECOVER, V3_SPI_RECOVER_MOUNTED,
    V3_BUSY_STUCK, V3_ACTIVATION_FAIL, V3_RECOVERY_REPLACED, V3_WAKE_TF, V3_WAKE_TF_HINT,
    V3_FAULT_KEY_RETRY, V3_FAULT_KEY_RETRY_FAIL, V3_WAKE_REC_STATUS, V3_WAKE_TF_LONG, V3_WAKE_TF_EXPIRY_KEY };
static enum v3_display_case v3_display_case;
static bool v3_workspace_rotate,v3_workspace_rotate_retry;
static unsigned fail_landscape_allocation;
extern unsigned workflow_wake_lights;
#ifdef CB_BOARD_V3_NON_TOUCH
extern unsigned workflow_focus_opens;
#endif
static bool expected_wake_hint;
bool test_ota_frame(uint8_t *out,unsigned *revision){
    *revision=first_ota_refresh_test?ota_revision:0;
    if(first_ota_refresh_test&&out)memcpy(out,canonical,sizeof(canonical));
    return first_ota_refresh_test;
}
void test_ota_frame_shown(unsigned revision){
    assert(first_ota_refresh_test&&revision==ota_revision);
    ota_shown_revision=revision;
}
#endif
static unsigned expected_appearance;
static uint8_t last_command;
static char reported_error[160];
SemaphoreHandle_t cb_lock,cb_hw_lock;
#if defined(CB_REAL_READER) && defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_TEST_LOCKS)
SemaphoreHandle_t cb_fs_lock=&reader_fs_token;
int xSemaphoreTake(SemaphoreHandle_t lock,unsigned ticks){
    if(lock==cb_fs_lock){
        if(reader_fs_busy){
            if(!ticks)return 0;
            assert(ticks==pdMS_TO_TICKS(50));
            assert(!reader_state_depth&&reader_hw_depth==1);
            if(reader_fs_timeout){reader_fs_timeouts++;return 0;}
            assert(reader_fs_handoff);
            reader_fs_busy=reader_fs_handoff=false;
            reader_fs_waits++;
        }
        assert(!reader_fs_locked);reader_fs_locked=true;
    }else if(lock==&reader_state_token)reader_state_depth++;
    else if(lock==&reader_hw_token)reader_hw_depth++;
    return pdTRUE;
}
void xSemaphoreGive(SemaphoreHandle_t lock){
    if(lock==cb_fs_lock){assert(reader_fs_locked);reader_fs_locked=false;}
    else if(lock==&reader_state_token){assert(reader_state_depth);reader_state_depth--;}
    else if(lock==&reader_hw_token){assert(reader_hw_depth);reader_hw_depth--;}
}
#else
SemaphoreHandle_t cb_fs_lock;
#endif
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_safe,cb_storage_ready,cb_memory_ok;
cb_mode_t cb_mode;
atomic_uint cb_pending;
static cb_connection_state_t fake_network=CB_CONNECTION_UNCONFIGURED;
static bool network_sleep_test;
cb_connection_state_t cb_network_connection_state(void){return fake_network;}
cb_bundle_t cb_bundle;
cb_page_t cb_displayed;
char cb_display_revision[CB_REVISION],cb_notice[40];
bool cb_display_valid,cb_display_context_valid;
int cb_selected=-1,cb_display_requested=-1;

bool cb_power_shutting_down(void){return shutting_down;}
uint64_t cb_now(void){return clock_ms;}
void cb_recording_indicator_error(void){
#ifdef CB_REJECTION_DISPLAY
    if(rejection_case){assert(cb_safe&&!cb_record_active);error_indications++;return;}
#endif
    assert(cb_safe&&!cb_record_active&&!powered&&!spi&&!bus_ready);error_indications++;
}
void cb_error(const char *message){snprintf(reported_error,sizeof(reported_error),"%s",message);}
bool cb_pin(int pin,int level){assert(pin>=0&&pin<64);gpio_levels[pin]=level;return true;}
bool cb_rail(unsigned rail,bool on){assert(rail==2);if(on)rail_on++;else rail_off++;return true;}
bool cb_frame_read(int index,uint8_t *out){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(v3_home_dashboard_test&&index>0&&index<(int)cb_bundle.count){
        assert(!cb_record_active);reads++;
        memset(out,0xff,CB_FRAME_BYTES);
        if(v3_home_discovery_test&&cb_home_zhihu_page(&cb_bundle.pages[index])){
            const unsigned article=(unsigned)(index-7);
            const char *directory=getenv("CB_HOME_ARTICLE_FIXTURES");
            if(directory){
                char path[1024],magic[8];
                const int bytes=snprintf(path,sizeof(path),"%s/zhihu-render-%u.ctf2",directory,article);
                assert(bytes>0&&(size_t)bytes<sizeof(path));
                FILE *f=fopen(path,"rb");assert(f);
                assert(fread(magic,1,sizeof(magic),f)==sizeof(magic)&&!memcmp(magic,"CTF2",4));
                assert(fread(out,1,CB_FRAME_BYTES,f)==CB_FRAME_BYTES);assert(!fclose(f));
            }else{
                cb_ui_ascii_text(out,article?"Zhihu second article":"Zhihu first article",40,CB_HOME_ZHIHU_TOP);
                cb_ui_ascii_text(out,"Tap phone to read",40,CB_HOME_ZHIHU_TOP+45);
            }
            return true;
        }
        if(index==3||index==5||(v3_home_discovery_test&&index==9)){
            unsigned top=index==3?314:168;
            for(unsigned y=top;y<top+118;y++)out[y*66+4]&=0x1f;
            if(index==3)cb_ui_ascii_text(out,"Wrong first row",40,201);
            const char *title=index==3?"Review chapter notes":index==9?"Kanshan question":
                v3_home_discovery_test?"Next reading question":"AI reply";
            cb_ui_ascii_text(out,title,40,top+33);
            if(index==3)cb_ui_ascii_text(out,"Check the outline",40,top+60);
            else if(v3_home_discovery_test)cb_ui_ascii_text(out,"What changed your mind?",40,top+60);
        }else cb_ui_ascii_text(out,"Cached item detail",40,180);
        return true;
    }
    if((v3_home_left_awake&&index==1)||(v3_workspace_rotate&&index>=0&&index<=2)){
        assert(!cb_record_active);reads++;
        memcpy(out,canonical,sizeof(canonical));return true;
    }
#endif
    assert((index==0||((custom_cover||ai_late_case)&&index==1))&&!cb_record_active);reads++;
    if(ai_late_case&&index==1){memcpy(out,live_pixels,sizeof(live_pixels));return true;}
    if(index==1){if(broken_cover)return false;memset(out,0xff,CB_FRAME_BYTES);memset(out+400*66,0,(420-400)*66);return true;}
    if(test_case==READ_FAILURE||(test_case==WARM_READ_FAILURE&&loops>=2))return false;
    memcpy(out,canonical,sizeof(canonical));return true;
}
void *heap_caps_malloc(size_t n,unsigned caps){
    (void)caps;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(n==CB_FRAME_BYTES&&fail_landscape_allocation){fail_landscape_allocation--;return NULL;}
#endif
    return malloc(n);
}
void vTaskDelete(void *task){(void)task;assert(false);}
static void diagnostics(const char *mode,bool cold,const char *reason,int diff,unsigned activations){
    cJSON *status=cJSON_CreateObject();assert(status);cb_display_usb_status(status);
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(status,"displayLastMode")),mode));
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(status,"displayLastColdStart"))==cold);
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(status,"displayLastColdReason")),reason));
    assert(cJSON_GetObjectItemCaseSensitive(status,"displayLastChangedBytes")->valueint==diff);
    assert(cJSON_GetObjectItemCaseSensitive(status,"displayLastActivationAttempts")->valueint==(int)activations);
    assert(cJSON_GetObjectItemCaseSensitive(status,"displayLastDurationMs")->valuedouble>=0);
    cJSON_Delete(status);
}
static void set_expected(void){
    expected_appearance=0;
    memcpy(original,canonical,sizeof(original));memcpy(expected,canonical,sizeof(expected));
    cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
}
static void compare_physical_pixels(void);
#ifdef CB_BOARD_V3_NON_TOUCH
static void assert_glass_orientation(const char *expected_orientation){
    cJSON *status=cJSON_CreateObject();
    cb_display_orientation_usb_status(status);
    const char *actual=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(status,"displayOrientation"));
    assert(actual&&!strcmp(actual,expected_orientation));
    cJSON_Delete(status);
}
static void v3_workspace_rotate_steps(void){
    static uint8_t portrait_ram[sizeof(ram)];
    static unsigned initial_reads,initial_refreshes;
    const double sideways[3]={-.54,.06,-.88},upright[3]={.02,-.52,-.91};
    const double flat[3]={-.22,.01,-.97},quiet[3]={0,0,0};
    if(loops==1)return;
    assert(cb_display_context_valid&&!cb_display_busy&&!fault&&cb_display_requested==-1);
    assert(!strcmp(cb_display_revision,"stable-revision"));
    if(loops==2){
        assert(cb_selected==0&&cb_displayed.page==CB_AI);
        assert_glass_orientation("portrait");
        memcpy(portrait_ram,ram,sizeof(ram));
        retained_preview("v3-workspace-portrait");
        initial_reads=reads;initial_refreshes=refreshes;
        for(unsigned n=0;n<6;n++)
            assert(!cb_display_orientation_sample(flat,quiet,(uint32_t)(clock_ms+=100)));
        for(unsigned n=0;n<4;n++)
            assert(cb_display_orientation_sample(sideways,quiet,(uint32_t)(clock_ms+=180))==(n==3));
        assert(cb_display_requested==-1&&requested_orientation==CB_ORIENTATION_RIGHT);
        assert_glass_orientation("portrait"); /* request is not a panel receipt */
        if(v3_workspace_rotate_retry)fail_landscape_allocation=1;
        return;
    }
    if(v3_workspace_rotate_retry){
        assert(cb_selected==0&&cb_displayed.page==CB_AI&&reads==initial_reads);
        if(loops==3){
            assert(!orientation_source&&!fail_landscape_allocation&&clock_ms<orientation_retry_at);
            assert_glass_orientation("portrait");
            clock_ms=orientation_retry_at-250;
        }else if(loops==4){
            assert(!orientation_source&&clock_ms<orientation_retry_at);
            assert_glass_orientation("portrait");
            clock_ms=orientation_retry_at;
        }else{
            assert(loops==5&&orientation_source);
            assert_glass_orientation("landscape-right");
            puts("PASS V3 workspace resumes rotation after a temporary PSRAM allocation failure and bounded backoff");
            longjmp(finished,1);
        }
        return;
    }
    if(loops==3){
        assert(cb_selected==0&&cb_displayed.page==CB_AI&&reads==initial_reads);
        assert(refreshes==initial_refreshes+1&&!memcmp(canvas+98*66,canonical+98*66,694*66));
        assert(memcmp(portrait_ram,ram,sizeof(ram))&&!strcmp(last_gc_reason,"transition"));
        assert_glass_orientation("landscape-right");
        retained_preview("v3-workspace-landscape-right");
        cb_selected=1;cb_display_requested=1;return;
    }
    if(loops==4){
        assert(cb_selected==1&&cb_displayed.page==CB_THINKING&&reads==initial_reads+1);
        assert_glass_orientation("landscape-right");
        cb_selected=2;cb_display_requested=2;return;
    }
    if(loops==5){
        assert(cb_selected==2&&cb_displayed.page==CB_OC&&reads==initial_reads+2);
        assert_glass_orientation("landscape-right");
        for(unsigned n=0;n<6;n++)
            assert(cb_display_orientation_sample(upright,quiet,(uint32_t)(clock_ms+=100))==(n==5));
        assert(cb_display_requested==-1&&requested_orientation==CB_ORIENTATION_PORTRAIT);
        return;
    }
    assert(loops==6&&cb_selected==2&&cb_displayed.page==CB_OC&&reads==initial_reads+2);
    assert_glass_orientation("portrait");
    assert(!memcmp(portrait_ram,ram,sizeof(ram)));
    puts("PASS V3 workspace tilt rotates the shown AI, Action and OC frames, preserving item, footer, canonical pixels and input context");
    longjmp(finished,1);
}
static void v3_display_steps(void){
    if(loops==1)return;
    const bool expiry_key=v3_display_case==V3_WAKE_TF_EXPIRY_KEY;
    const bool tf_long=expiry_key||v3_display_case==V3_WAKE_TF_LONG;
    if(loops==2){
        assert(!fault&&powered&&refreshes==3&&cb_display_valid&&cb_display_context_valid);
        if(v3_display_case==V3_WAKE_TF||v3_display_case==V3_WAKE_TF_HINT||tf_long){
            card_mounted=card_healthy=true;card_state="ready";clock_ms+=120000;return;
        }
        if(v3_display_case==V3_WAKE_CLEAN){clock_ms+=120000;return;}
        if(v3_display_case==V3_WAKE_REC_STATUS){
            cb_record_t previous={.id="previous-rec",.context={.kind="reply",.thread_id="frozen-thread",.frame_id="record-oc"}};
            cb_record_ui_begin_locked(&previous,"old-message");
            clock_ms+=120001;return;
        }
        if(v3_display_case==V3_SPI_RECOVER_MOUNTED){card_mounted=card_healthy=true;card_state="ready";}
        canonical[400*66+10]^=1;set_expected();cb_display_requested=0;return;
    }
    if(v3_display_case==V3_WAKE_REC_STATUS){
        if(loops==3){
            assert(standby_retained&&!powered&&refreshes==3);
            cb_record_t next={.id="wake-rec-status",.context={.kind="reply",.thread_id="frozen-thread",.frame_id="record-oc"}};
            cb_record_active=true;cb_record_ui_begin_locked(&next,"resume-message");
            assert(cb_record_ui_snapshot().continuation);
            cb_display_record_activity(next.id);
            assert(wake_requested&&!strcmp(record_wake_id,next.id)&&!key_wake_pending);
            live_expected=true;live_ready=false;
            return;
        }
        assert(!fault&&powered&&last_frame_special&&!wake_requested&&!cb_display_valid&&!cb_display_context_valid&&live_shown==0);
        if(loops==4){
            assert(refreshes==4&&!strcmp(record_wake_id,"wake-rec-status"));
            cb_record_ui_t own=cb_record_ui_snapshot();
            assert(own.phase==CB_UI_STARTING&&own.ask&&own.card&&own.continuation&&!live_ready);
            cb_record_ui_capturing();return;
        }
        if(loops==5){
            assert(refreshes==5&&cb_record_ui_snapshot().phase==CB_UI_RECORDING);
            cb_record_active=false;cb_record_ui_state_locked("saving");return;
        }
        assert(loops==6&&refreshes==6&&!record_wake_id[0]&&cb_record_ui_snapshot().phase==CB_UI_SAVING);
        longjmp(finished,1);
    }
    if(v3_display_case==V3_FAULT_KEY_RETRY||v3_display_case==V3_FAULT_KEY_RETRY_FAIL){
        if(loops==3){
            assert(fault&&fault_retry_armed&&!fault_retry_requested&&!powered&&!spi&&cb_safe);
            assert(!cb_display_valid&&!cb_display_context_valid&&refreshes==4&&error_indications==1);
            assert(last_duration_ms>=30000&&last_activation_attempts==1);
            cb_display_requested=0;assert(!cb_display_activity());return;
        }
        if(loops==4){
            assert(fault&&fault_retry_armed&&!fault_retry_requested&&!powered&&refreshes==4);
            assert(cb_display_key_activity()&&fault_retry_requested);return;
        }
        if(v3_display_case==V3_FAULT_KEY_RETRY_FAIL){
            assert(fault&&!fault_retry_armed&&!fault_retry_requested&&fault_retry_used&&!powered&&cb_safe);
            assert(!cb_display_valid&&!cb_display_context_valid&&refreshes==5&&error_indications==2);
            if(loops==5){
                unsigned prior=rail_on;(void)cb_display_key_activity();
                assert(!fault_retry_requested&&rail_on==prior);
                return;
            }
            assert(loops==6&&rail_on==2);
        }else{
            assert(loops==5&&!fault&&!fault_retry_used&&!fault_retry_armed&&powered&&refreshes==7);
            assert(cb_display_valid&&cb_display_context_valid&&shown_receipts==2&&error_indications==1);
            diagnostics("gc",true,"failure",-1,3);
            compare_physical_pixels();
        }
        longjmp(finished,1);
    }
    if(tf_long){
        if(loops==3){
            assert(retained_warm_until>clock_ms);
            assert(retained_warm_until-clock_ms<=CB_DISPLAY_TF_WARM_MS&&
                   retained_warm_until-clock_ms>=CB_DISPLAY_TF_WARM_MS-100);
            assert(standby_retained&&powered&&driver.baseline_valid&&refreshes==3);
            clock_ms=retained_warm_until-1;
            return;
        }
        if(loops==4){
            assert(standby_retained&&powered&&!device_removed&&refreshes==3);
            clock_ms=retained_warm_until;
            if(expiry_key)assert(cb_display_key_activity());
            return;
        }
        if(loops==5){
            assert(standby_retained&&standby_asleep&&!retained_warm_until&&!powered&&idle_ink_verified);
            assert(!fault&&cb_safe&&refreshes==3&&device_removed==1&&rail_on==1&&rail_off==1);
            assert(bus_ready&&cb_spi_card_ready()&&!strcmp(failure_stage,"none"));
            if(expiry_key)assert(wake_requested&&key_wake_pending);
            else {
                assert(!wake_requested&&!key_wake_pending);
                assert(cb_display_key_activity());
            }
            return;
        }
        assert(loops==6&&powered&&!fault&&!standby_asleep&&!wake_requested&&workflow_wake_lights==1);
        assert(bus_ready&&cb_spi_card_ready()&&rail_on==1&&rail_off==1&&device_removed==1);
        assert(refreshes==4&&reads==1&&last_changed_bytes==-1&&!strcmp(last_gc_reason,"retained"));
        diagnostics("gc",true,"idle",-1,1);
        expected_wake_hint=true;compare_physical_pixels();
        longjmp(finished,1);
    }
    if(v3_display_case==V3_WAKE_TF){
        if(loops==3){
            assert(standby_retained&&standby_asleep&&powered&&driver.baseline_valid&&!driver.analog_on);
            assert(refreshes==3&&!device_removed&&cb_display_key_activity());
            canonical[400*66+10]^=1;set_expected();cb_display_requested=0;return;
        }
        assert(loops==4&&!standby_asleep&&powered&&!fault&&refreshes==4&&!device_removed);
        diagnostics("du",false,"none",1,1);
        compare_physical_pixels();longjmp(finished,1);
    }
    if(v3_display_case==V3_WAKE_TF_HINT){
        if(loops==3){
            assert(standby_retained&&standby_asleep&&powered&&driver.baseline_valid&&!driver.analog_on);
            assert(refreshes==3&&!device_removed&&cb_display_key_activity());
            assert(workflow_wake_lights==1&&cb_display_key_activity()&&workflow_wake_lights==1);
            return;
        }
        if(loops==4){
            assert(!standby_asleep&&powered&&!fault&&refreshes==4&&!device_removed);
            assert(wake_hint_until>clock_ms&&!key_wake_pending);
            assert(last_changed_bytes>0&&last_changed_bytes<=24*12);
            diagnostics("du",false,"none",last_changed_bytes,1);
            expected_wake_hint=true;compare_physical_pixels();expected_wake_hint=false;
            clock_ms=wake_hint_until;return;
        }
        if(loops==5){
            assert(refreshes==5&&wake_hint_until==0);
            diagnostics("du",false,"none",last_changed_bytes,1);
            compare_physical_pixels();
            clock_ms+=120000;return;
        }
        if(loops==6){
            assert(standby_asleep&&refreshes==5&&cb_display_activity());return;
        }
        assert(loops==7&&!standby_asleep&&refreshes==5&&wake_hint_until==0&&workflow_wake_lights==1);
        diagnostics("unchanged",false,"none",0,0);
        compare_physical_pixels();longjmp(finished,1);
    }
    if(v3_display_case==V3_WAKE_CLEAN&&loops==3){
        assert(standby_retained&&standby_asleep&&!powered&&idle_ink_verified&&refreshes==3);
        assert(cb_display_requested==-1&&cb_display_activity());
        return;
    }
    if(v3_display_case==V3_RECOVERY_REPLACED&&loops==3){
        assert(!fault&&powered&&refreshes==5&&cb_display_requested==0);
        assert(!cb_display_valid&&!cb_display_context_valid&&shown_receipts==1);
        return;
    }
    if(v3_display_case==V3_BUSY_STUCK||v3_display_case==V3_ACTIVATION_FAIL){
        assert(fault&&!powered&&!cb_display_valid&&refreshes==3&&error_indications==1);
        if(v3_display_case==V3_BUSY_STUCK){
            assert(rail_on==2&&device_removed==2&&last_duration_ms>=55000&&last_duration_ms<55100);
            diagnostics("failed",true,"failure",1,0);
        }else{
            assert(rail_on==1&&device_removed==1);
            diagnostics("failed",false,"none",1,1);
        }
        if(loops==3){cb_display_requested=0;return;}
        assert(loops==4&&cb_display_requested==0);
    }else{
        assert(!fault&&powered&&cb_display_valid&&cb_display_context_valid&&!error_indications);
        assert(refreshes==(v3_display_case==V3_WAKE_CLEAN?4:6)&&device_removed==1&&shown_receipts==2);
        if(v3_display_case==V3_WAKE_CLEAN){
            assert(loops==4&&rail_on==2&&!standby_asleep&&!wake_requested&&reads==1);
            diagnostics("gc",true,"idle",-1,1);
        }else if(v3_display_case==V3_RECOVERY_REPLACED){
            assert(loops==4&&rail_on==2);
            diagnostics("gc",false,"none",-1,1);
        }else{
            assert(loops==3);
            if(v3_display_case==V3_SPI_RECOVER_MOUNTED)assert(rail_on==1&&cb_spi_card_ready());
            else assert(rail_on==2&&last_duration_ms>=30000);
            diagnostics("gc",true,"failure",1,3);
        }
        compare_physical_pixels();
    }
    longjmp(finished,1);
}
#endif
#ifdef CB_REAL_READER
static void reader_display_steps(void);
#endif
#ifdef CB_REJECTION_DISPLAY
static void rejection_steps(void){
    if(loops==1)return;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(rejection_from_standby){
        if(loops==2){assert(cb_display_valid&&!fault);clock_ms+=120001;return;}
        if(loops==3){
            assert(standby_retained&&standby_asleep&&!wake_requested);
            cb_action_dictation_double();
            assert(wake_requested&&key_wake_pending&&workflow_wake_lights==1);
            assert(!cb_record_active&&!rejected_captures&&rejected_haptics==1&&error_indications==1);
            assert(!strcmp(cb_notice,"COMPUTER NOT READY"));
            memcpy(expected,canonical,sizeof(expected));cb_feedback_frame(expected,cb_notice);
            cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});return;
        }
        assert(loops==4&&!standby_asleep&&!standby_retained&&!fault&&!last_frame_special);
        compare_physical_pixels();retained_preview("dictation-rejected-wake");longjmp(finished,1);
    }
#endif
    if(loops==2){
        assert(cb_display_valid&&!fault);rejection_panel=true;cb_display_requested=0;return;
    }
    if(loops==3){
        assert(rejection_panel_paints&&rejection_panel_shown);
        /* A previous released recording card may still own special rendering.
         * The rejected new attempt must retire both idle surfaces. */
        cb_record_t previous={0};strcpy(previous.id,"previous-saved");
        cb_record_ui_begin_locked(&previous,"old-message");cb_record_ui_state_locked("board_saved");
        assert(cb_record_ui_snapshot().card);
        cb_action_dictation_double();
        assert(!rejection_panel&&rejection_panel_cancels==1&&!cb_record_ui_snapshot().card);
        assert(!cb_record_active&&!rejected_captures&&rejected_haptics==1&&error_indications==1);
        assert(!strcmp(cb_notice,"COMPUTER NOT READY"));
        memcpy(expected,canonical,sizeof(expected));cb_feedback_frame(expected,cb_notice);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});return;
    }
    assert(loops==4&&!last_frame_special&&!fault&&!rejection_panel);
    assert(rejection_panel_paints==1&&rejection_panel_shown==1&&!cb_record_active&&!rejected_captures);
    compare_physical_pixels();retained_preview("dictation-rejected");longjmp(finished,1);
}
#endif
static bool offline_return,offline_append,receiver_wait_case,online_wait_case;
static bool home_spark;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool manual_lock_test,action_lock_test;
#endif
static void assert_spark_ink(const char *stage){
    cJSON *report=cJSON_CreateObject();assert(report);cb_display_spark_usb_status(report);
    const cJSON *ink=cJSON_GetObjectItemCaseSensitive(report,"sparkScreen");
    if(!stage)assert(!ink);
    else{
        assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ink,"recordingId")),"prepare-rec"));
        assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ink,"stage")),stage));
    }
    cJSON_Delete(report);
}
static void home_spark_steps(void){
    cb_record_ui_t ui=cb_record_ui_snapshot();
    if(loops==1)return;
    if(loops==2){
        assert(cb_display_home_shown_locked()&&cb_display_home_capture_locked());assert_spark_ink(NULL);
        cb_display_requested=0;assert(cb_display_home_capture_locked());
        cb_record_t record={0};strcpy(record.context.kind,"inspiration");strcpy(record.id,"prepare-rec");
        cb_record_active=true;cb_record_ui_begin_locked(&record,"spark-message");cb_record_ui_capturing();return;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(manual_lock_test){
        if(loops==3){cb_record_ui_lock_feedback_locked(true,false);return;}
        if(loops==4||loops==5){
            assert(last_frame_special&&ui.phase==CB_UI_RECORDING&&ui.lock_available==(loops==4)&&ui.user_locked==(loops==5));
            cb_record_ui_capture_base(expected);cb_record_ui_frame(expected,&ui,false);
            if(ui.lock_available)cb_record_ui_user_lock_frame(expected,&ui);
            compare_physical_pixels();
            retained_preview(ui.user_locked?"recording-locked":"recording-lock-available");
            if(!ui.user_locked){cb_record_ui_lock_feedback_locked(false,true);return;}
            cb_record_active=false;cb_record_ui_state_locked("saving");return;
        }
        assert(loops==6&&!ui.user_locked&&!ui.lock_available&&ui.phase==CB_UI_SAVING);
        cb_record_ui_list_frame(expected,&ui,0);compare_physical_pixels();
        longjmp(finished,1);
    }
#endif
    if(loops==3){
        assert(ui.new_spark&&last_frame_special&&!cb_display_home_capture_locked());assert_spark_ink("recording");
        cb_record_ui_capture_base(expected);cb_record_ui_frame(expected,&ui,false);compare_physical_pixels();
        retained_preview("home-spark-recording");
        cb_record_active=false;cb_record_ui_state_locked("saving");return;
    }
    if(loops==4){
        cb_record_ui_list_frame(expected,&ui,0);compare_physical_pixels();assert_spark_ink("waiting_text");retained_preview("home-spark-wait");
        cb_record_ui_state_locked("board_saved");clock_ms+=9000;return;
    }
    if(loops==5){
        assert(ui.card&&ui.focused&&!ui.offline_notice);compare_physical_pixels();
        clock_ms+=121000;return;
    }
    if(loops==6){
        assert(standby_retained&&ui.card);assert_spark_ink("waiting_text");cb_record_ui_state_locked("desktop_received");
        assert(cb_record_ui_card_current_locked("prepare-rec","spark-message"));
        cb_record_ui_native_locked();cb_record_ui_preview_changed_locked();
        live_ready=true;memset(live_pixels,255,sizeof(live_pixels));memset(live_pixels+256*66+9,0,12);return;
    }
    if(loops==7){
        assert(!standby_retained&&live_shown&&ui.native_card&&ui.focused);assert_spark_ink("text");
        memcpy(expected,live_pixels,sizeof(expected));cb_record_ui_card_header(expected,false,false);
        cb_record_ui_append_wait(expected,&ui,true);compare_physical_pixels();
        live_ready=false;cb_key("back",false);return;
    }
    assert(loops==8&&cb_display_home_shown_locked());assert_spark_ink(NULL);longjmp(finished,1);
}
static void offline_return_steps(void){
    static unsigned rendered;
    static uint8_t before_ink[CB_FRAME_BYTES];
    if(loops==1)return;
    if(loops==2){
        assert(cb_display_valid && cb_display_context_valid);
        memcpy(before_ink,ram,sizeof(ram));
        cb_record_t record={0};strcpy(record.id,"offline-turn");
        if(offline_append)strcpy(record.context.thread_id,"frozen-thread");
        cb_record_active=true;cb_record_ui_begin_locked(&record,NULL);cb_record_ui_capturing();return;
    }
    if(loops==3){
        assert(last_frame_special);cb_record_active=false;cb_record_ui_state_locked("saving");
        rendered=refreshes;return;
    }
    if(loops==4){
        assert(!cb_record_ui_snapshot().offline_notice);
        if(!receiver_wait_case)assert(refreshes==rendered);
        else {assert(refreshes==rendered+1);rendered=refreshes;clock_ms+=online_wait_case?8000:3000;}
        cb_record_ui_state_locked("board_saved");
        if(online_wait_case)cb_record_ui_state_locked("desktop_received");
        return;
    }
    if(loops==5){
        assert(cb_record_ui_snapshot().offline_notice==(online_wait_case?CB_TRANSCRIPT_PENDING:receiver_wait_case?CB_OFFLINE_RECEIVER:CB_OFFLINE_QUEUED) && refreshes==rendered+1);
        assert(cb_display_home_capture_locked()==!offline_append);
        retained_preview(offline_append?"offline-append-saved":"offline-home-saved");
        clock_ms+=1000;return;
    }
    if(loops==6){
        assert(cb_record_ui_snapshot().card && refreshes==rendered+1);
        clock_ms+=1100;return;
    }
    assert(loops==7 && !last_frame_special && cb_record_ui_snapshot().follow && !cb_record_ui_snapshot().focused && cb_selected==0);
    assert(cb_display_valid && cb_display_context_valid && !memcmp(ram,before_ink,sizeof(ram)));
    assert(cb_displayed.page==(offline_append?CB_INSPIRATION:CB_HOME));
    longjmp(finished,1);
}
/* Inspect the display controller RAM during a slow question, an automatic
   idle interval, and delivery of a matching native or cached answer. */
static void ai_late_steps(void){
    static unsigned notice_refreshes;
    static uint8_t before_ink[CB_FRAME_BYTES];
    bool receiver=!strcmp(ai_late_case,"receiver");
    bool cached=!strcmp(ai_late_case,"cached");
    bool cancelled=strcmp(ai_late_case,"offline")&&strcmp(ai_late_case,"receiver")&&strcmp(ai_late_case,"oc")&&!cached;
    cb_record_ui_t ui=cb_record_ui_snapshot();
    if(loops==1)return;
    if(loops==2){
        assert(cb_display_valid&&cb_display_context_valid);
        memcpy(before_ink,ram,sizeof(ram));
        cb_record_t record={0};strcpy(record.id,"prepare-rec");
        strcpy(record.context.thread_id,"frozen-thread");
        strcpy(record.context.frame_id,!strcmp(ai_late_case,"oc")?"action-oc":"action-ai");
        cb_record_active=true;cb_record_ui_begin_locked(&record,NULL);cb_record_ui_capturing();return;
    }
    if(loops==3){assert(last_frame_special&&ui.ask);cb_record_active=false;cb_record_ui_state_locked("saving");return;}
    if(loops==4){
        assert(!ui.offline_notice);if(receiver)clock_ms+=3000;
        cb_record_ui_state_locked("board_saved");return;
    }
    if(loops==5){
        assert(ui.card&&ui.offline_notice==(receiver?CB_OFFLINE_RECEIVER:CB_OFFLINE_QUEUED));
        cb_record_ui_list_frame(expected,&ui,0);
        cb_record_ui_ai_wait(expected,&ui);
        cb_record_ui_offline_frame(expected,ui.offline_notice);
        if(ui.oc)cb_record_ui_tabs(expected,CB_OC);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
        compare_physical_pixels();
        if(!strcmp(ai_late_case,"offline"))retained_preview("ai-wait-offline");
        notice_refreshes=refreshes;assert(!live_shown);clock_ms+=1000;return;
    }
    if(loops==6){
        assert(ui.card&&refreshes==notice_refreshes);
        if(cached){
            cJSON *manifest=cJSON_Parse("{\"pages\":[{\"recordingResults\":[{\"recordingId\":\"prepare-rec\",\"messageId\":\"question-message\",\"resultVersion\":1,\"state\":\"done\",\"visible\":true}]}]}");
            assert(manifest&&cb_record_ui_identity_locked("prepare-rec","question-message"));
            /* A background cache commit selects its new Home even though the
               current foreground is a waiting question. Posting the refresh
               must neither paint Home nor accept the question as its answer. */
            strcpy(cb_bundle.revision,"refreshed-home");
            assert(cb_record_ui_bind_results_locked(manifest,&cb_bundle)<0);
            assert(cb_record_ui_bind_locked(&cb_bundle)<0);
            cb_display_requested=cb_selected=0;cJSON_Delete(manifest);
        }
        if(!strcmp(ai_late_case,"back-before"))cb_key("back",false);
        clock_ms+=1100;return;
    }
    if(loops==7){
        if(!strcmp(ai_late_case,"back-before")){
            assert(!last_frame_special&&!ui.card&&!ui.focused&&!ui.follow);
            assert(cb_display_valid&&cb_display_context_valid&&!memcmp(ram,before_ink,sizeof(ram)));
        }else{
            assert(last_frame_special&&ui.card&&ui.focused&&ui.follow);
            assert(!cb_display_valid&&!cb_display_context_valid&&refreshes==notice_refreshes);
            compare_physical_pixels();
        }
        if(!strcmp(ai_late_case,"back"))cb_key("back",false);
        else if(!strcmp(ai_late_case,"left"))cb_key("left",false);
        else if(!strcmp(ai_late_case,"right"))cb_key("right",false);
        else if(!strcmp(ai_late_case,"home"))cb_key("home",false);
        else if(!strcmp(ai_late_case,"failed"))cb_record_ui_state_locked("failed");
        else if(!strcmp(ai_late_case,"new-record")){
            cb_record_t next={0};strcpy(next.id,"new-recording");cb_record_ui_begin_locked(&next,NULL);
        }
        return;
    }
    if(loops==8){
        /* Neither the old 8-second threshold nor retained idle is a cancellation. */
        clock_ms+=540000;return;
    }
    if(loops==9){
        if(!cancelled)assert(standby_retained&&!live_shown);
        fake_network=CB_CONNECTION_ONLINE;
        cJSON *receipt=cJSON_Parse("{\"threadId\":\"frozen-thread\",\"messageId\":\"question-message\"}");assert(receipt);
        assert(!cb_record_ui_saved_locked("different-recording",receipt));
        bool bound=cb_record_ui_saved_locked("prepare-rec",receipt);cJSON_Delete(receipt);assert(bound==!cancelled);
        if(bound)cb_record_ui_state_locked("desktop_received");
        cJSON *result=cJSON_Parse("{\"recordingId\":\"prepare-rec\",\"messageId\":\"question-message\",\"resultVersion\":1,\"state\":\"ready\",\"ai\":{\"state\":\"done\",\"messageId\":\"answer-message\"},\"frames\":[{\"bundleRevision\":\"answer-revision\",\"frameId\":\"answer-frame\"}]}");assert(result);
        assert(cb_record_ui_result_locked(result)==!cancelled);
        assert(!cb_record_ui_card_current_locked("different-recording","question-message"));
        assert(!cb_record_ui_card_current_locked("prepare-rec","different-message"));
        assert(cb_record_ui_card_current_locked("prepare-rec","question-message")==!cancelled);
        assert(!live_shown);
        if(!cancelled){
            memset(live_pixels,255,sizeof(live_pixels));memset(live_pixels+256*66+9,0,12);
            if(cached){
                assert(cb_record_ui_cached_result_locked(result,&cb_bundle)==-1);
                cb_bundle.count=2;strcpy(cb_bundle.revision,"answer-revision");
                cb_bundle.pages[1]=(cb_page_t){.page=CB_AI,.detail=0};
                strcpy(cb_bundle.pages[1].id,"answer-frame");strcpy(cb_bundle.pages[1].thread_id,"frozen-thread");
                int answer=cb_record_ui_cached_result_locked(result,&cb_bundle);assert(answer==1);
                cb_selected=cb_display_requested=answer;
            }else{cb_record_ui_native_locked();cb_record_ui_preview_changed_locked();live_ready=true;}
        }
        cJSON_Delete(result);
        return;
    }
    assert(loops==10&&!fault);
    if(cancelled){assert(!live_shown&&!cb_record_ui_card_current_locked("prepare-rec","question-message"));}
    else if(cached){
        assert(!live_shown&&!last_frame_special&&!ui.card&&!ui.follow);
        assert(cb_display_valid&&cb_display_context_valid&&!strcmp(cb_displayed.id,"answer-frame"));
        memcpy(expected,live_pixels,sizeof(expected));
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});compare_physical_pixels();
    }else{
        assert(live_shown==1&&last_frame_special&&ui.native_card&&ui.focused&&ui.follow&&!ui.ai_pending);
        assert(!cb_display_valid&&!cb_display_context_valid); /* Native ink is not cached-page proof. */
        memcpy(expected,live_pixels,sizeof(expected));cb_record_ui_card_header(expected,ui.ask,ui.oc);
        cb_record_ui_append_wait(expected,&ui,true);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});compare_physical_pixels();
    }
    longjmp(finished,1);
}
static void quiet_release_steps(void){
    unsigned settled=release_write?4:5;
    static uint64_t released_at;static unsigned release_revision;
    if(loops==1)return;
    if(loops==2){
        assert(cb_display_valid&&cb_display_context_valid&&refreshes==3&&!fault);
        cb_record_t record={0};strcpy(record.id,"quiet-release");strcpy(record.context.thread_id,"frozen-thread");if(ask_release)strcpy(record.context.frame_id,"action-ai");
        if(dictation_footer){record.context.thread_id[0]=0;strcpy(record.context.frame_id,"action-dictation");dictation_view=CB_DICTATION_RECORDING;}
        cb_record_active=true;cb_record_ui_begin_locked(&record,"message");cb_record_ui_capturing();cb_display_requested=-1;
        cb_record_ui_t ui=cb_record_ui_snapshot();memcpy(expected,canonical,sizeof(expected));
        cb_record_ui_frame(expected,&ui,false);
        cb_record_ui_ai_wait(expected,&ui);
        if(dictation_footer)test_tools_frame(expected,dictation_view);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});return;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(action_lock_test){
        cb_record_ui_t ui=cb_record_ui_snapshot();
        assert(ui.ask&&last_frame_special);
        if(loops==3){
            assert(ui.phase==CB_UI_RECORDING&&!ui.lock_available&&!ui.user_locked);
            cb_record_ui_action_lock_feedback_locked(true,false);return;
        }
        if(loops==4||loops==5){
            assert(ui.phase==CB_UI_RECORDING&&ui.action_lock&&ui.lock_available==(loops==4)&&ui.user_locked==(loops==5));
            cb_record_ui_list_frame(expected,&ui,0);
            cb_record_ui_frame(expected,&ui,false);
            cb_record_ui_user_lock_frame(expected,&ui);
            cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
            compare_physical_pixels();
            retained_preview(ui.user_locked?"action-capture-locked":"action-capture-lock-available");
            if(!ui.user_locked){cb_record_ui_action_lock_feedback_locked(false,true);return;}
            cb_record_active=false;cb_record_ui_state_locked("saving");return;
        }
        assert(loops==6&&ui.phase==CB_UI_SAVING&&!ui.action_lock&&!ui.lock_available&&!ui.user_locked);
        cb_record_ui_list_frame(expected,&ui,0);
        cb_record_ui_ai_wait(expected,&ui);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
        compare_physical_pixels();
        longjmp(finished,1);
    }
#endif
    if(loops==3){
        if(release_write){assert(release_injected&&refreshes==3&&!last_frame_special&&!fault&&driver.baseline_valid);}
        else{assert(refreshes==4&&last_frame_special);compare_physical_pixels();retained_preview("recording");}
        cb_record_active=false;dictation_view=0;cb_record_ui_state_locked("saving");released_at=clock_ms;
        cb_record_ui_t ui=cb_record_ui_snapshot();assert(ui.card&&!ui.wait_elapsed);release_revision=ui.revision;
        memcpy(expected,canonical,sizeof(expected));cb_record_ui_card_header(expected,ui.ask,ui.oc);
        if(ui.append_note)cb_record_ui_append_wait(expected,&ui,false);else cb_record_ui_list_frame(expected,&ui,0);
        uint8_t choices[CB_FRAME_BYTES];memset(choices,255,sizeof(choices));/* Normal completion has no tutorial or success footer. */assert(!memcmp(expected+680*66,choices+680*66,112*66));
        cb_record_ui_ai_wait(expected,&ui);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});return;
    }
    if(loops==4){
        /* This compares actual controller RAM after the old recording footer
           was erased, before the wait threshold can cause another refresh. */
        assert(clock_ms-released_at<1500&&refreshes==settled&&!cb_record_ui_snapshot().wait_elapsed);compare_physical_pixels();retained_preview("released");
        cb_record_ui_state_locked("board_saved");assert(cb_record_ui_snapshot().revision==release_revision+(ask_release?1u:0u));release_revision=cb_record_ui_snapshot().revision;return;
    }
    if(loops==5){
        assert(refreshes==settled+(ask_release?1u:0u));cb_record_ui_state_locked("desktop_received");assert(cb_record_ui_snapshot().revision==release_revision+(ask_release?1u:0u));release_revision=cb_record_ui_snapshot().revision;return;
    }
    if(loops==6){assert(refreshes==settled+(ask_release?2u:0u));clock_ms=released_at+1479;return;}
    if(loops==7){
        assert(clock_ms>=released_at+1499&&clock_ms<released_at+1550&&refreshes==settled+(ask_release?2u:0u)&&!cb_record_ui_snapshot().wait_elapsed);clock_ms++;
        cb_record_ui_t ui=cb_record_ui_snapshot();assert(!ui.wait_elapsed&&ui.revision==release_revision);
        memcpy(expected,canonical,sizeof(expected));cb_record_ui_card_header(expected,ui.ask,ui.oc);
        if(ui.append_note)cb_record_ui_append_wait(expected,&ui,false);else cb_record_ui_list_frame(expected,&ui,0);
        cb_record_ui_ai_wait(expected,&ui);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});return;
    }
    assert(refreshes==settled+(ask_release?2u:0u)&&cb_record_ui_snapshot().revision==release_revision);compare_physical_pixels();
    if(loops==8)return;
    assert(loops==9);longjmp(finished,1);
}
static void retained_preview(const char *name){
    const char *directory=getenv("CB_RETAINED_PREVIEW");if(!directory)return;
    char path[1024];assert(snprintf(path,sizeof(path),"%s/%s.pgm",directory,name)>0);
    FILE *out=fopen(path,"wb");assert(out);fprintf(out,"P5\n528 792\n255\n");
    for(unsigned y=0;y<792;y++)for(unsigned x=0;x<528;x++){
#ifdef CB_BOARD_V3_NON_TOUCH
        unsigned ram_x=791-y,ram_y=527-x;
#else
        unsigned ram_x=y,ram_y=x;
#endif
        fputc(ram[ram_y*99+ram_x/8]&(0x80u>>(ram_x%8))?255:0,out);
    }
    assert(fclose(out)==0);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void expect_cover(const char *preview){
    assert(home_ink&&canvas_native_home&&!cb_display_context_valid&&!cb_display_valid&&!cb_displayed.id[0]);
    cb_record_ui_home_cover(expected,false);
    memcpy(expected+CB_HOME_REMINDER_TOP*66,canvas+CB_HOME_REMINDER_TOP*66,CB_HOME_REMINDER_ROWS*66);
    memcpy(expected+CB_HOME_BOOK_TOP*66,canvas+CB_HOME_BOOK_TOP*66,CB_HOME_BOOK_ROWS*66);
    memcpy(expected+CB_HOME_NEXT_TOP*66,canvas+CB_HOME_NEXT_TOP*66,CB_HOME_NEXT_PREVIEW_ROWS*66);
    for(unsigned y=690;y<792;y++)for(unsigned byte=47;byte<61;byte++)
        assert(canvas[y*66+byte]==0xff);
    cb_record_ui_home_rails(expected,shown_home_choice.slot);
    cb_zhihu_explore_home_frame(expected,shown_home_choice.explore_pin[0],
                                shown_home_choice.slot==CB_HOME_SLOT_EXPLORE);
    cb_record_ui_focus_home(expected,shown_home_choice.slot==CB_HOME_SLOT_FOCUS);
    expected_appearance=0;
    compare_physical_pixels();
    if(preview)retained_preview(preview);
}
static void home_reminder_steps(void){
    enum { HALF_HOUR=30*60*1000 };
    const unsigned offset=(CB_HOME_REMINDER_TOP+4)*66+5;
    if(loops==1)return;
    if(loops==2){
        assert(home_ink&&canvas_native_home&&!cb_display_valid&&!cb_display_context_valid);
        assert(canvas[offset+2]==0&&canvas[offset+6]==255);
        retained_refreshes=refreshes;
        clock_ms+=120000;
        return;
    }
    if(loops==3){
        assert(standby_retained&&standby_asleep&&!wake_requested);
        assert(refreshes==retained_refreshes&&canvas[offset+2]==0);
        clock_ms=HALF_HOUR-100;
        return;
    }
    if(loops==4){
        assert(standby_retained&&!powered&&refreshes==retained_refreshes&&canvas[offset+2]==0);
        clock_ms=HALF_HOUR;
        return;
    }
    if(loops==5){
        assert(standby_retained&&standby_asleep&&!wake_requested&&home_ink);
        assert(canvas[offset+2]==255&&canvas[offset+6]==0&&refreshes>retained_refreshes);
        assert(cb_selected==CB_BUILTIN_HOME&&cb_display_requested==-1&&!cb_display_context_valid);
        retained_refreshes=refreshes;
        reminder_single_item=true;
        /* Slot three resolves to the only available note,
           which is the same card already on the glass after we make it stable. */
        clock_ms=2*HALF_HOUR-20;
        return;
    }
    if(loops==6){
        assert(standby_retained&&!powered&&refreshes==retained_refreshes);
        return;
    }
    if(loops==7){
        assert(canvas[offset+2]==0&&canvas[offset+6]==255&&refreshes>retained_refreshes);
        retained_refreshes=refreshes;
        clock_ms=3*HALF_HOUR-20;
        return;
    }
    if(loops<=9){
        assert(standby_retained&&!powered&&refreshes==retained_refreshes&&canvas[offset+2]==0);
        if(loops==8)return;
        cb_display_standby();
        return;
    }
    if(loops==10){
        assert(standby_notice&&manual_standby);
        retained_refreshes=refreshes;
        clock_ms=4*HALF_HOUR;
        return;
    }
    assert(standby_notice&&refreshes==retained_refreshes);
    longjmp(finished,1);
}
static void assert_home_zhihu_report(const char *expected_id){
    cJSON *status=cJSON_CreateObject();
    assert(status);
    cb_display_home_zhihu_status_locked(status);
    const cJSON *report=cJSON_GetObjectItemCaseSensitive(status,"homeZhihuDisplay");
    if(!expected_id)assert(!report);
    else{
        assert(report&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(report,"frameId")),expected_id));
        assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(report,"bundleRevision")),"home-fixture"));
    }
    cJSON_Delete(status);
}
static void home_discovery_steps(void){
    if(loops==1)return;
    assert(home_ink&&canvas_native_home&&cb_selected==CB_BUILTIN_HOME&&cb_display_requested==-1);
    assert(shown_home_choice.slot==CB_HOME_SLOT_READING);
    if(loops==2){
        assert(shown_home_choice.book_id[0]&&shown_home_choice.next_page==CB_INSPIRATION&&
               !strcmp(shown_home_choice.next_id,"ks-question-detail"));
        assert(!strcmp(shown_home_choice.spark_id,"spark-one"));
        assert_home_zhihu_report(NULL);
        retained_preview("v3-home-discovery-before");
    }else if(loops==3){
        assert_home_zhihu_report("home-zhihu-0");
        assert(!shown_home_choice.book_id[0]&&shown_home_choice.next_page==CB_THINKING&&
               !strcmp(shown_home_choice.next_id,"todo-detail"));
        assert(!strcmp(shown_home_choice.spark_id,"spark-two"));
        retained_preview("v3-home-discovery-after");
        cb_key("action",false);
        assert(cb_selected==CB_BUILTIN_HOME&&cb_display_requested==-1);
        cb_bundle.revision[0]='x';assert_home_zhihu_report(NULL);cb_bundle.revision[0]='h';
        cb_rec_pressed=true;assert_home_zhihu_report(NULL);cb_rec_pressed=false;
        cb_display_requested=CB_BUILTIN_AI;assert_home_zhihu_report(NULL);cb_display_requested=-1;
    }else if(loops==4){
        assert_home_zhihu_report("home-zhihu-1");
        assert(!shown_home_choice.book_id[0]&&shown_home_choice.next_page==CB_AI&&
               !strcmp(shown_home_choice.next_id,"ai-detail"));
        assert(!strcmp(shown_home_choice.spark_id,"spark-one"));
        retained_preview("v3-home-discovery-second");
    }else{
        assert(loops==5&&shown_home_choice.book_id[0]&&shown_home_choice.next_page==CB_INSPIRATION&&
               !strcmp(shown_home_choice.next_id,"ks-question-detail"));
        assert_home_zhihu_report(NULL);
        puts("PASS V3 Home shake commits exact Spark, Action and Zhihu choices together, verifies displayed receipt, and cycles back to the book");
        longjmp(finished,1);
    }
    assert(cb_display_home_shuffle_locked());
    assert_home_zhihu_report(NULL);
    assert(!cb_display_home_shuffle_locked());
}
static void home_dashboard_steps(void){
    if(v3_home_discovery_test){home_discovery_steps();return;}
    if(loops==1)return;
    cb_home_choice_t choice={0};
    if(loops==2){
        assert(home_ink&&canvas_native_home&&!cb_display_home_choice_locked(&choice));
        assert(canvas[CB_HOME_SPARK_RULE*66+30]==0&&canvas[CB_HOME_BOOK_RULE*66+30]==0);
        assert(canvas[(CB_HOME_SPARK_RULE-1)*66+30]==0xff&&canvas[(CB_HOME_BOOK_RULE+1)*66+30]==0xff);
        memset(expected,0xff,sizeof(expected));
        cb_ui_ascii_text(expected,"Action",40,CB_HOME_NEXT_LABEL_TOP);
        for(unsigned y=CB_HOME_NEXT_LABEL_TOP;y<CB_HOME_NEXT_LABEL_TOP+24;y++)
            assert(!memcmp(expected+y*66+5,canvas+y*66+5,12));
        cb_ui_ascii_text(expected,"Review chapter notes",40,CB_HOME_NEXT_TOP);
        cb_ui_ascii_text(expected,"Check the outline",40,CB_HOME_NEXT_TOP+CB_HOME_NEXT_TITLE_ROWS);
        for(unsigned y=CB_HOME_NEXT_TOP;y<CB_HOME_NEXT_TOP+CB_HOME_NEXT_PREVIEW_ROWS;y++)
            assert(!memcmp(expected+y*66+5,canvas+y*66+5,CB_HOME_NEXT_PREVIEW_STRIDE));
        cb_key("right",false);
        assert(cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_NONE);
        cb_key("action",false);
        assert(cb_selected==CB_BUILTIN_HOME);
        return;
    }
    if(loops==3){
        assert(cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_SPARKS&&choice.spark_id[0]);
        if(v3_pocket_home){
            assert(cb_display_home_can_standby());
            retained_refreshes=refreshes;workflow_standby=true;clock_ms+=20000;return;
        }
        if(v3_home_spark_detail_test){
            cb_key("action",false);
            assert(cb_selected==CB_LOCAL_SPARK_LIST&&!strcmp(cb_local_spark_selection,"older-spark"));
            return;
        }
        cb_key("right",false);return;
    }
    if(v3_pocket_home){
        if(loops==4){
            assert(cb_display_retained_home_locked()&&!powered&&!workflow_imu_display_parked);
            assert(!cb_display_motion_wake()&&refreshes==retained_refreshes);
            clock_ms+=30*60*1000;return;
        }
        if(loops==5){
            assert(!cb_display_motion_wake()&&refreshes==retained_refreshes);
            workflow_standby=false; /* Debounced key already woke the network. */
            cb_key("action",false);
            assert(cb_selected==CB_LOCAL_SPARK_LIST&&!strcmp(cb_local_spark_selection,"older-spark"));return;
        }
        assert(loops==6&&!home_ink&&!standby_asleep);
        puts("PASS V3 battery Home parks the controller, ignores pocket motion and reminder repaint, first Action opens the shown Spark");
        longjmp(finished,1);
    }
    if(v3_home_spark_detail_test){
        if(loops==4){
            assert(!strcmp(cb_displayed.id,"local-spark-list"));
            cb_key("action",false);
            assert(cb_selected==CB_LOCAL_SPARK);
            return;
        }
        assert(!home_ink&&!strcmp(cb_displayed.id,"local-spark"));
        if(loops==5){
            memset(expected,0xff,sizeof(expected));
            cb_ui_ascii_text(expected,"Sparks",40,CB_SPARK_DETAIL_HEADER);
            cb_ui_ascii_text(expected,"11/22 14:25",200,CB_SPARK_DETAIL_TIME);
            cb_ui_ascii_text(expected,"00:05",200,CB_SPARK_DETAIL_AUDIO);
            for(unsigned dy=0;dy<26;dy++){
                assert(!memcmp(expected+(CB_SPARK_DETAIL_HEADER+dy)*66+5,canvas+(CB_SPARK_DETAIL_HEADER+dy)*66+5,12));
                assert(!memcmp(expected+(CB_SPARK_DETAIL_TIME+dy)*66+25,canvas+(CB_SPARK_DETAIL_TIME+dy)*66+25,22));
                assert(!memcmp(expected+(CB_SPARK_DETAIL_AUDIO+dy)*66+25,canvas+(CB_SPARK_DETAIL_AUDIO+dy)*66+25,10));
            }
            unsigned title_ink=0,body_ink=0;
            for(unsigned y=CB_SPARK_DETAIL_TITLE;y<CB_SPARK_DETAIL_BODY+CB_SPARK_EXCERPT_HEIGHT;y++)
                for(unsigned x=5;x<61;x++){
                    if(y<CB_SPARK_DETAIL_TITLE+CB_SPARK_TITLE_HEIGHT)title_ink+=canvas[y*66+x]!=0xff;
                    else if(y>=CB_SPARK_DETAIL_BODY)body_ink+=canvas[y*66+x]!=0xff;
                    else assert(canvas[y*66+x]==0xff);
                }
            assert(title_ink&&body_ink);
            retained_preview("v3-home-spark-detail-portrait");
            const double right[3]={-0.50,0.08,-0.91},quiet[3]={0,0,0};
            for(unsigned n=0;n<6;n++)cb_display_orientation_sample(right,quiet,(uint32_t)(clock_ms+=100));
            return;
        }
        assert(loops==6&&shown_orientation==CB_ORIENTATION_RIGHT);
        retained_preview("v3-home-spark-detail-landscape");
        puts("PASS V3 Home opens the selected Spark with a complete header, separate text and metadata in both orientations");
        longjmp(finished,1);
    }
    if(loops==4){
        assert(cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_READING);
        assert(!strcmp(choice.book_id,"sample-book")&&!strcmp(choice.book_version,"sample-edition"));
        memset(expected,0xff,sizeof(expected));
        cb_ui_ascii_text(expected,"Sample Author",40,CB_HOME_BOOK_TOP+32);
        for(unsigned y=CB_HOME_BOOK_TOP+32;y<CB_HOME_BOOK_TOP+56;y++)
            assert(!memcmp(expected+y*66+5,canvas+y*66+5,26));
        retained_preview("v3-home-dashboard-portrait");
        const double right[3]={-0.50,0.08,-0.91},quiet[3]={0,0,0};
        for(unsigned n=0;n<6;n++)cb_display_orientation_sample(right,quiet,(uint32_t)(clock_ms+=100));
        return;
    }
    if(loops==5){
        assert(shown_orientation==CB_ORIENTATION_RIGHT);
        assert(cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_READING);
        retained_preview("v3-home-dashboard-landscape");
        cb_key("right",false);return;
    }
    if(loops==6){
        assert(cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_NEXT);
        assert(choice.next_page==CB_THINKING&&!strcmp(choice.next_id,"todo-detail"));
        assert(!strcmp(choice.next_revision,"home-fixture"));
        cb_key("action",false);assert(cb_selected==4);return;
    }
    if(loops==7){
        assert(!home_ink&&!strcmp(cb_displayed.id,"todo-detail"));
        cb_bundle.pages[3].appearance=CB_TASK_COMPLETED;
        cb_bundle.pages[4].appearance=CB_TASK_COMPLETED;
        cb_key("top-home",false);return;
    }
    if(loops==8){
        assert(home_ink);
        cb_key("left",false);assert(home_selection==CB_HOME_SLOT_FOCUS);
        assert(cb_display_home_move_locked(-1));return;
    }
    if(loops==9){
        assert(cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_NEXT);
        assert(choice.next_page==CB_AI&&!strcmp(choice.next_id,"ai-detail"));
        cb_key("action",false);assert(cb_selected==6);return;
    }
    if(loops==10){
        assert(!home_ink&&!strcmp(cb_displayed.id,"ai-detail"));
        cb_bundle.pages[3]=(cb_page_t){.id="ks-question",.thread_id="question",.page=CB_INSPIRATION,.detail=-1};
        cb_bundle.pages[4]=(cb_page_t){.id="question-detail",.thread_id="question",.page=CB_INSPIRATION,.detail=0};
        cb_key("top-home",false);return;
    }
    if(loops==11){
        assert(home_ink);
        cb_key("left",false);assert(home_selection==CB_HOME_SLOT_FOCUS);
        assert(cb_display_home_move_locked(-1));return;
    }
    if(loops==12){
        assert(cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_NEXT);
        assert(choice.next_page==CB_INSPIRATION&&!strcmp(choice.next_id,"question-detail"));
        cb_key("action",false);assert(cb_selected==4);return;
    }
    assert(loops==13&&!home_ink&&!strcmp(cb_displayed.id,"question-detail"));
    puts("PASS V3 dashboard opens the shown Action, AI or owner-pinned question detail");
    longjmp(finished,1);
}
static void gc_diagnostics(const char *reason,unsigned count){
    cJSON *status=cJSON_CreateObject();assert(status);cb_display_usb_status(status);
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(status,"displayLastGcReason")),reason));
    assert(cJSON_GetObjectItemCaseSensitive(status,"displayDuSinceGc")->valueint==(int)count);
    cJSON_Delete(status);
}
static void explore_recording_steps(void){
    if(loops==1)return;
    if(loops==2){
        assert(!strcmp(cb_displayed.id,"zhihu-explore-list"));
        cb_key("action",false);
        return;
    }
    if(loops==3){
        assert(!strcmp(cb_displayed.id,"zhihu-explore-detail"));
        cb_record_t capture={.id="explore-voice",.context={.kind="inspiration"}};
        assert(cb_zhihu_explore_capture_locked(&capture.context));
        assert(!strcmp(capture.context.frame_id,"zhihu-question-2111846080329543938"));
        assert(!capture.context.thread_id[0]);
        retained_preview("explore-before-record");
        memcpy(original,ram,CB_FRAME_BYTES);
        cb_record_active=true;
        cb_record_ui_begin_locked(&capture,"explore-voice-text");
        cb_record_ui_keep_reading_locked();
        cb_record_ui_capturing();
        return;
    }
    if(loops==4){
        assert(cb_selected==CB_BUILTIN_EXPLORE&&last_frame_special);
        live_ready=true;
        cb_record_ui_reading_text_locked("explore-voice");
        cb_record_ui_preview_changed_locked();
        cb_record_active=false;
        cb_record_ui_state_locked("board_saved");
        return;
    }
    if(loops==5){
        assert(reading_review_ink&&reading_split_ink&&live_frames&&live_shown);
        assert(cb_selected==CB_BUILTIN_EXPLORE);
        unsigned title_ink=0,transcript_ink=0;
        /* The V3 header compactor lifts the logical body by 66 rows. */
        for(unsigned y=249-66;y<319-66;y++)for(unsigned x=40;x<488;x++){
            const unsigned ram_x=791-y,ram_y=527-x;
            const bool want=!(original[ram_y*99+ram_x/8]&(0x80u>>(ram_x%8)));
            const bool shown=!(ram[ram_y*99+ram_x/8]&(0x80u>>(ram_x%8)));
            if(want!=shown)fprintf(stderr,"Question pixels changed at %u,%u in orientation %d\n",x,y,shown_orientation);
            assert(want==shown);
            title_ink+=shown;
        }
        for(unsigned y=514-66;y<547-66;y++)for(unsigned x=40;x<488;x++){
            const unsigned ram_x=791-y,ram_y=527-x;
            transcript_ink+=!(ram[ram_y*99+ram_x/8]&(0x80u>>(ram_x%8)));
        }
        retained_preview("explore-after-record");
        if(title_ink<=40||transcript_ink<=40)fprintf(stderr,"Explore title ink %u and transcript ink %u\n",title_ink,transcript_ink);
        assert(title_ink>40&&transcript_ink>40);
        cb_key("back",false);
        return;
    }
    assert(loops==6&&cb_selected==CB_BUILTIN_EXPLORE&&!last_frame_special);
    assert(!strcmp(cb_displayed.id,"zhihu-explore-detail"));
    puts("PASS a Zhihu recording retains the exact question, draws the transcript underneath, and closes to the same detail");
    longjmp(finished,1);
}
static void home_cover_steps(void){
    if(loops==1)return;
    if(loops==2){
        assert(!reads&&refreshes==3);expect_cover("v3-173-home-waiting");gc_diagnostics("cold",0);
        cb_bundle.count=2;
        cb_bundle.pages[1]=(cb_page_t){.id="action-one",.thread_id="thread-one",.page=CB_THINKING,.detail=-1};
        memcpy(retained_ram,ram,sizeof(ram));
        workflow_cover_duration_ms=6700;cb_local_spark_recent_revision++;
        return;
    }
    if(loops==3){
        assert(!reads&&refreshes==3&&!memcmp(retained_ram,ram,sizeof(ram)));
        cb_time_known=true;cb_unix_ms=1795243200000;cb_sync_ms=clock_ms;
        return;
    }
    if(loops==4){
        assert(refreshes==3&&!memcmp(retained_ram,ram,sizeof(ram)));
        expect_cover("v3-236-home-awaiting-local-time");
        cb_utc_offset_known=true;cb_utc_offset_minutes=480;return;
    }
    if(loops==5){
        assert(refreshes==4);expect_cover("v3-173-home-local-offline");
        if(v3_home_clock_budget){
            gc_diagnostics("cold",1);
            driver.du_since_gc=UC8279_MAX_DU;
            memcpy(retained_ram,ram,sizeof(ram));
        }
        clock_ms+=60000;return;
    }
    if(v3_home_clock_budget&&loops==6){
        assert(refreshes==4&&cb_status_bar_due()&&cb_status_bar_clock_only_locked());
        assert(!memcmp(retained_ram,ram,sizeof(ram)));gc_diagnostics("cold",1);
        status_fake_power=true;status_fake_source=0x28;status_fake_direction=0x20;
        clock_ms+=10001;return;
    }
    if(v3_home_clock_budget&&loops==7){
        assert(refreshes==5&&!cb_status_bar_due());expect_cover(NULL);
        gc_diagnostics("periodic",0);
        puts("PASS V3 native Home defers a clock-only periodic GC but paints the next charging change");
        longjmp(finished,1);
    }
    if(loops==6){
        assert(refreshes==5);expect_cover(NULL);
        if(v3_home_wake_key){
            unsigned before=workflow_wake_lights;
            assert(!cb_display_activity()&&workflow_wake_lights==before);
            assert(!cb_display_key_activity()&&workflow_wake_lights==before);
            assert(!cb_display_top_key_activity()&&workflow_wake_lights==before+1);
        }
        fake_network=CB_CONNECTION_ONLINE;return;
    }
    if(loops==7){clock_ms+=6000;return;}
    if(loops==8){
        assert(!reads&&!cb_display_valid);
        expect_cover("v3-173-home-local");
        if(v3_home_left_awake){
            const int home=cb_selected;
            const unsigned before=refreshes;
            cb_bundle.version=CB_SECTIONS_CACHE|CB_THINKING;
            assert(cb_display_requested==-1);
            cb_key_remote("left",false);
            assert(cb_selected==home&&cb_display_requested==-1);
            cb_display_requested=1;
            cb_key("left",false);
            assert(cb_selected==home&&cb_display_requested==1);
            cb_display_requested=-1;
            cb_audio_unsaved=true;
            cb_key("left",false);
            cb_audio_unsaved=false;
            assert(cb_selected==home&&cb_display_requested==-1);
            cb_key("left",false);
            assert(cb_selected==home&&cb_display_requested==home&&refreshes==before);
            retained_refreshes=before;
            return;
        }
        if(v3_home_wake_key&&strcmp(v3_home_wake_key,"top-home"))
            cb_bundle.count=1; /* No cached content chapter: enter offline Sparks. */
        memcpy(retained_ram,ram,sizeof(ram));retained_refreshes=refreshes;
        clock_ms+=120001;
        return;
    }
    if(loops==9&&v3_home_left_awake){
        cb_home_choice_t choice={0};
        assert(home_ink&&!fault&&cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_FOCUS);
        assert(refreshes>retained_refreshes);
        expect_cover(NULL);
        assert(!workflow_focus_opens);
        cb_key("action",false);
        assert(workflow_focus_opens==1);
        puts("PASS V3 Home visibly selects Warm Light and Focus and opens it with Action");
        longjmp(finished,1);
    }
    if(loops==9){
        assert(standby_retained&&!powered&&refreshes==retained_refreshes);
        gc_diagnostics("cold",3);
        assert(!memcmp(retained_ram,ram,sizeof(ram)));
        clock_ms+=60000;return;
    }
    if(loops==10){
        assert(standby_retained&&!powered&&refreshes==retained_refreshes);
        assert(!memcmp(retained_ram,ram,sizeof(ram)));
        if(v3_home_motion_wake){
            assert(workflow_imu_display_parked&&!cb_pm_standby());
            shutting_down=true;
            assert(!cb_display_motion_wake());
            shutting_down=false;
            const int selected=cb_selected;
            assert(cb_display_motion_wake()&&wake_requested&&!workflow_imu_display_parked);
            assert(!cb_display_motion_wake()&&cb_selected==selected&&!key_wake_pending&&!cb_record_active);
        }else if(v3_home_wake_key){
            assert(cb_display_home_shown_locked());
            if(v3_home_repaint){
                cb_display_requested=CB_BUILTIN_HOME;cb_display_busy=true;
                assert(!cb_display_home_shown_locked()&&cb_display_home_navigation_locked());
            }
            cb_key(v3_home_wake_key,false);
            if(v3_home_repaint)cb_display_busy=false;
            assert(wake_requested);
            if(!strcmp(v3_home_wake_key,"top-back"))assert(cb_selected==CB_LOCAL_SPARK_LIST);
            else assert(cb_selected==0||cb_selected==CB_BUILTIN_HOME);
            assert(!cb_display_valid&&!cb_display_context_valid);
        }else assert(cb_display_activity());
        return;
    }
    if(v3_home_motion_wake&&loops>=11){
        if(loops==11){
            assert(home_ink&&!standby_asleep&&!wake_requested&&!workflow_imu_display_parked);
            assert(!cb_display_motion_wake());
            cb_display_standby();
            return;
        }
        if(loops==12){
            assert(standby_notice&&standby_asleep&&manual_standby&&workflow_imu_display_parked);
            assert(cb_display_motion_wake()&&wake_requested&&!workflow_imu_display_parked);
            return;
        }
        assert(loops==13&&home_ink&&!standby_asleep&&!manual_standby&&!wake_requested);
        puts("PASS V3 motion restores the same Home from retained ink and manual standby without MCU battery standby");
        longjmp(finished,1);
    }
    if(v3_home_wake_rec){
        if(loops==11){
            /* The superseded wake must never put a white or stale frame on glass. */
            assert(v3_wake_rec_injected&&cb_record_active&&!fault&&refreshes==retained_refreshes);
            return;
        }
        assert(loops==12&&!fault&&refreshes==retained_refreshes+1&&last_activation_attempts==1);
        assert(spark_ink_stage&&!strcmp(spark_ink_stage,"recording")&&!strcmp(spark_ink_id,"wake-rec"));
        assert(cb_record_ui_snapshot().home_spark);
        cb_record_active=false;
        longjmp(finished,1);
    }
    if(loops==11){
        if(v3_home_wake_key&&!strcmp(v3_home_wake_key,"right")){
            cb_home_choice_t choice={0};
            assert(home_ink&&!standby_asleep&&cb_display_home_choice_locked(&choice)&&choice.slot==CB_HOME_SLOT_SPARKS);
            puts("PASS V3 short lower side key wakes Home and highlights Sparks");
            longjmp(finished,1);
        }
        if(v3_home_wake_key){
            if(strcmp(v3_home_wake_key,"top-home")){
                assert(!fault&&powered&&!standby_asleep&&!wake_requested&&!home_ink);
                assert(cb_displayed.page==CB_INSPIRATION&&refreshes==retained_refreshes+1);
                assert(!cb_record_active&&!key_wake_pending);
                if(!strcmp(v3_home_wake_key,"top-back"))retained_preview("v3-204-home-entry");
                printf("PASS V3 %s wakes Home and displays Sparks in one gesture\n",v3_home_wake_key);
                longjmp(finished,1);
            }
            assert(!fault&&powered&&!standby_asleep&&!wake_requested&&home_ink);
            assert(cb_displayed.page==CB_HOME&&refreshes==retained_refreshes+1);
            assert(!cb_display_valid&&!cb_display_context_valid&&!cb_record_active);
            assert(wake_hint_until>clock_ms&&!key_wake_pending);
            expected_wake_hint=true;expect_cover("v3-201-home-awake");expected_wake_hint=false;
            puts("PASS V3 classified top key visibly wakes retained Home without entering another tab");
            longjmp(finished,1);
        }
        expect_cover("v3-173-home-resumed");
        cb_bundle.pages[0].appearance=CB_THEME_IMAGE;
        cb_display_requested=0;return;
    }
    assert(loops==12&&reads==1&&!canvas_native_home&&cb_display_valid);
    assert(cb_displayed.appearance==CB_THEME_IMAGE);
    const int home=cb_selected;
    cb_key("right",false);
    assert(cb_selected==home&&cb_display_requested==-1);
    longjmp(finished,1);
}
static void home_save_steps(void){
    const cb_record_ui_t ui=cb_record_ui_snapshot();
    bool sparks=!strncmp(v3_home_save_test,"home-save-sparks",16);
    bool local=!strcmp(v3_home_save_test,"home-save-sparks-local");
    bool discard=!strcmp(v3_home_save_test,"home-save-sparks-discard");
    int origin=local?CB_LOCAL_SPARK:sparks?CB_BUILTIN_INSPIRATION:CB_BUILTIN_HOME;
    bool paused=!strcmp(v3_home_save_test,"home-save-paused");
    bool failed=!strcmp(v3_home_save_test,"home-save-failed");
    bool unverified=!strcmp(v3_home_save_test,"home-save-unverified");
    bool text=!strcmp(v3_home_save_test,"home-save-text");
    bool silent=!strcmp(v3_home_save_test,"home-save-silent");
    bool provider_error=!strcmp(v3_home_save_test,"home-save-provider-error");
    bool browse=!strcmp(v3_home_save_test,"home-save-browse");
    bool transient=!strcmp(v3_home_save_test,"home-save-transient");
    bool late_text=local||!strcmp(v3_home_save_test,"home-save-late-text")||!strcmp(v3_home_save_test,"home-save-sparks");
    if(loops==1)return;
    if(loops==2){
        if(sparks){
            assert(!cb_display_home_shown_locked()&&cb_displayed.page==CB_INSPIRATION&&cb_selected==origin);
            assert(cb_display_sparks_capture_locked());
            cb_display_requested=CB_BUILTIN_HOME;
            assert(!cb_display_sparks_capture_locked());
            cb_display_requested=-1;
        }else assert(cb_display_home_shown_locked());
        if(paused)workflow_upload_allowed=false;
        if(paused||transient||late_text||!strcmp(v3_home_save_test,"home-save-online"))fake_network=CB_CONNECTION_ONLINE;
        cb_record_t record={0};strcpy(record.id,"home-save");strcpy(record.context.kind,"inspiration");
        cb_record_active=true;cb_record_ui_begin_locked(&record,"home-message");cb_record_ui_capturing();return;
    }
    if(loops==3){
        assert(ui.new_spark&&ui.home_spark&&last_frame_special);
        cb_record_active=false;
        if(discard)cb_record_ui_discard_locked();else cb_record_ui_state_locked("saving");
        return;
    }
    if(loops==4){
        assert(!ui.offline_notice&&cb_selected==origin);
        if(discard){
            assert(!ui.id[0]&&!ui.card&&!ui.follow&&!spark_ink_stage&&cb_displayed.page==CB_INSPIRATION);
            longjmp(finished,1);
        }
        assert(ui.phase==CB_UI_SAVING&&ui.card);
        assert(spark_ink_stage&&!strcmp(spark_ink_stage,"waiting_text")&&!strcmp(spark_ink_id,"home-save"));
        if(!strcmp(v3_home_save_test,"home-save-online"))retained_preview("v3-193-spark-saving");
        if(failed){cb_audio_unsaved=true;cb_record_ui_state_locked("failed");return;}
        if(browse)assert(cb_record_ui_browse_locked());
        if(!unverified&&!transient){workflow_saved_spark=true;workflow_cover_duration_ms=3168;cb_local_spark_recent_revision++;}
        cb_record_ui_state_locked("board_saved");
        if(text||silent||provider_error){
            cJSON *result=cJSON_CreateObject();
            cJSON_AddStringToObject(result,"recordingId","home-save");
            cJSON_AddStringToObject(result,"messageId","home-message");
            cJSON_AddStringToObject(result,"state",provider_error?"failed":"ready");
            cJSON_AddNumberToObject(result,"resultVersion",1);
            if(silent)cJSON_AddBoolToObject(result,"noSpeech",true);
            assert(result&&cb_record_ui_result_locked(result));cJSON_Delete(result);
        }
        return;
    }
    if(transient&&loops==5){
        assert(cb_selected==CB_BUILTIN_HOME&&!cb_local_spark_selection[0]&&!ui.home_local);
        workflow_saved_spark=true;clock_ms+=260;
        return;
    }
    if(loops==(transient?6:5)){
        if(failed||unverified||text||browse){
            assert(cb_selected==CB_BUILTIN_HOME&&!cb_local_spark_selection[0]);
            assert(ui.phase==(failed?CB_UI_FAILED:text?CB_UI_TEXT_READY:CB_UI_SAVED));
            longjmp(finished,1);
        }
        assert(!ui.card&&!ui.offline_notice&&!ui.follow&&!last_frame_special);
        assert(cb_selected==CB_LOCAL_SPARK_LIST&&!strcmp(cb_local_spark_selection,"home-save"));
        assert(!strcmp(canvas_page.id,"local-spark-list")&&!strcmp(canvas_page.context.frame_id,"home-save"));
        assert(!ui.home_local&&!ui.focused&&!cb_record_ui_card_current_locked("home-save","home-message"));
        cb_context_t next_capture;
        assert(!cb_record_ui_context_locked(&next_capture));
        if(!strcmp(v3_home_save_test,"home-save-offline"))retained_preview("sparks-list");
        if(transient){longjmp(finished,1);}
        /* Even exact late text refreshes the list/cache path, not detail. */
        cJSON *result=cJSON_Parse("{\"recordingId\":\"home-save\",\"messageId\":\"home-message\",\"state\":\"ready\",\"resultVersion\":1}");
        assert(result&&!cb_record_ui_result_locked(result));cJSON_Delete(result);
        if(late_text){
            live_ready=true;live_feedback=4;cb_record_ui_home_live_locked("home-save");
            cb_record_ui_preview_changed_locked();
            assert(!cb_record_ui_snapshot().card);
        }
        return;
    }
    if(loops==6){
        assert(cb_selected==CB_LOCAL_SPARK_LIST&&!ui.card&&!ui.follow);
        assert(cb_local_spark_navigate("back",false));
        return;
    }
    assert(loops==7&&cb_selected==CB_BUILTIN_HOME&&cb_display_home_shown_locked());
    expect_cover(!strcmp(v3_home_save_test,"home-save-offline")?"v3-171-home-recent":NULL);
    longjmp(finished,1);
}
#endif
/* A new REC may win the race with the queued Home refresh. An error body
 * belonging to the previous capture must not become the new capture canvas. */
static void stale_failure_steps(void){
    if(loops==1)return;
    if(loops==2){
        cb_record_t previous={0};strcpy(previous.id,"failed-previous");
        cb_record_ui_begin_locked(&previous,"previous-message");cb_record_ui_state_locked("failed");
        cb_display_requested=-1;return;
    }
    if(loops==3){
        assert(last_frame_special&&cb_record_ui_snapshot().phase==CB_UI_FAILED);
        memcpy(expected,canonical,sizeof(expected));cb_record_ui_t previous_ui=cb_record_ui_snapshot();
        cb_record_ui_list_frame(expected,&previous_ui,0);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
        compare_physical_pixels();retained_preview("previous-capture-failure");
        cb_record_ui_browse_locked();cb_display_requested=0;
        cb_record_t next={0};strcpy(next.id,"new-home-recording");
        cb_record_active=true;cb_record_ui_begin_locked(&next,"new-message");cb_record_ui_capturing();
        memcpy(expected,canonical,sizeof(expected));cb_record_ui_t ui=cb_record_ui_snapshot();
        cb_record_ui_frame(expected,&ui,false);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});return;
    }
    assert(last_frame_special&&!fault&&!cb_record_ui_snapshot().failure);
    compare_physical_pixels();
    if(loops==4){
        retained_preview("new-capture-before-text");
        cb_record_active=false;cb_record_ui_state_locked("saving");
        memcpy(expected,canonical,sizeof(expected));cb_record_ui_t ui=cb_record_ui_snapshot();
        assert(!ui.append_note);cb_record_ui_list_frame(expected,&ui,0);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});return;
    }
    assert(loops==5);retained_preview("released-before-text");longjmp(finished,1);
}
static void retained_record_begin(void){
    assert(cb_display_activity());assert(!cb_display_busy);
    cb_context_t context={0};if(cb_display_context_valid)context=cb_displayed.context;
    assert(!strcmp(context.thread_id,"frozen-thread"));
    cb_record_t record={0};record.context=context;strcpy(record.id,"retained-rec");
    cb_record_active=true;cb_record_ui_begin_locked(&record,"message");cb_record_ui_capturing();
}
static void retained_steps(void){
    if(loops==1)return;
    if(loops==2){
        assert(refreshes==3&&cb_display_valid&&cb_display_context_valid);
        cb_display_requested=-1;
        if(!strcmp(retain_case,"preview")){
            cb_record_t record={0};strcpy(record.id,"temporary-preview");
            cb_record_ui_begin_locked(&record,"message");cb_record_ui_state_locked("board_saved");clock_ms+=2000;return;
        }
        if(!strcmp(retain_case,"menu")){cb_key("action",false);return;}
    }
    unsigned ready=(!strcmp(retain_case,"preview")||!strcmp(retain_case,"menu"))?3:2;
    if(loops==ready){
        retained_refreshes=refreshes;retained_receipts=shown_receipts;
        retained_valid=cb_display_valid;retained_context=cb_display_context_valid;retained_menu=cb_management_active();
        if(!strcmp(retain_case,"preview"))assert(!retained_valid);
        /* Action detail now opens the destination panel, whose frame keeps its frozen context. */
        memcpy(retained_ram,ram,sizeof(ram));retained_preview("retained-before");clock_ms+=120001;return;
    }
    if(loops==ready+1){
        assert(!powered&&standby_retained&&standby_asleep&&!standby_notice&&!fault);
        assert(refreshes==retained_refreshes&&shown_receipts==retained_receipts);
        assert(!memcmp(retained_ram,ram,sizeof(ram)));retained_preview("retained-after");
        assert(cb_display_valid==retained_valid&&cb_display_context_valid==retained_context);
        assert(!strcmp(cb_displayed.id,"stable-frame")&&!strcmp(cb_display_revision,"stable-revision"));
        if(!strcmp(retain_case,"cleanup-race")||!strcmp(retain_case,"record-cleanup")){assert(wake_requested);return;}
        if(!strcmp(retain_case,"background")){
            strcpy(cb_bundle.revision,"unshown-revision");strcpy(cb_bundle.pages[0].context.thread_id,"unshown-thread");
            cb_display_requested=0;fake_network=CB_CONNECTION_ONLINE;
            status_fake_power=true;status_fake_source=0x28;status_fake_direction=0x20;clock_ms+=30001;return;
        }
        if(!strcmp(retain_case,"record")){retained_record_begin();return;}
        cb_key("action",false);assert(!opened&&cb_management_active()==retained_menu);return;
    }
    assert(loops==ready+2);
    if(!strcmp(retain_case,"background")){
        assert(!powered&&standby_retained&&standby_asleep&&!wake_requested);
        assert(cb_display_requested==0&&cb_status_bar_due());
        assert(cb_display_valid&&cb_display_context_valid&&!strcmp(cb_displayed.context.thread_id,"frozen-thread"));
        assert(!strcmp(cb_display_revision,"stable-revision"));
    }else{
        assert(!standby_retained&&!standby_asleep&&!standby_notice&&!wake_requested);
        if(!strcmp(retain_case,"record")||!strcmp(retain_case,"record-cleanup")){
            cb_record_ui_t ui=cb_record_ui_snapshot();assert(!strcmp(ui.thread,"frozen-thread")&&last_frame_special);
            assert(!cb_display_valid&&!cb_display_context_valid&&refreshes>retained_refreshes);longjmp(finished,1);
        }
        assert(cb_display_valid==retained_valid&&cb_display_context_valid==retained_context);
        assert(!opened&&cb_management_active()==retained_menu);
    }
    if(!strcmp(retain_case,"preview")){
        /* Wake may repaint the retained recording card. The key must never
           activate the old menu or dispatch a resume while waking. */
        assert(!cb_record_ui_snapshot().actions&&!opened);
        longjmp(finished,1);
    }
    assert(refreshes==retained_refreshes&&shown_receipts==retained_receipts);
    assert(!memcmp(retained_ram,ram,sizeof(ram)));longjmp(finished,1);
}
static unsigned prepare_admission(void){return !strcmp(prepare_case,"cold")?1:!strcmp(prepare_case,"warm")||!strcmp(prepare_case,"lan")?2:3;}
static void prepare_record_begin(void){
    cb_display_activity();assert(!cb_display_busy);
    cb_record_t record={0};strcpy(record.id,"prepare-rec");
    if(cb_display_context_valid)record.context=cb_displayed.context;
    cb_record_active=true;cb_record_ui_begin_locked(&record,"message");cb_display_requested=-1;
    live_expected=strcmp(prepare_case,"lan")!=0;live_feedback=live_expected?3:0;
}
static void prepare_unchanged(void){
    assert(refreshes==retained_refreshes&&shown_receipts==retained_receipts);
    assert(!memcmp(retained_ram,ram,sizeof(ram)));
    assert(cb_display_valid==retained_valid&&cb_display_context_valid==retained_context);
    assert(!live_frames&&!live_shown&&!cb_display_busy);
}
static void prepare_diagnostics(bool attempted){
    cJSON *status=cJSON_CreateObject();cb_display_usb_status(status);
    cJSON *preparation=cJSON_GetObjectItemCaseSensitive(status,"displayPrepare");assert(cJSON_IsObject(preparation));
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(preparation,"state")),attempted?"ready":"not_attempted"));
    if(attempted){
        assert(cJSON_GetObjectItemCaseSensitive(preparation,"durationMs")->valuedouble>=110);
        assert(cJSON_GetObjectItemCaseSensitive(preparation,"waveformBusyMs")->valuedouble==0);
        assert(cJSON_GetObjectItemCaseSensitive(preparation,"frameWriteMs")->valuedouble==0);
        assert(cJSON_GetObjectItemCaseSensitive(preparation,"powerOffMs")->valuedouble>=5);
    }else assert(!cJSON_GetObjectItemCaseSensitive(preparation,"durationMs"));
    cJSON_Delete(status);
}
static void first_text_body_unchanged(void){
    /* Compact status moves logical rows 98..791 upward by 66 pixels; compare
     * only the physical text body, not the recording footer that must clear. */
    for(unsigned x=0;x<528;x++)for(unsigned y=154-66;y<680-66;y++)
        assert((ram[x*99+y/8]&(0x80u>>(y%8)))==(first_text_ram[x*99+y/8]&(0x80u>>(y%8))));
}
static void preparation_steps(void){
    static uint64_t released_at;static unsigned parked_writes;
    unsigned admission=prepare_admission();
    if(loops==1&&admission!=1)return;
    if(loops==2&&admission==3){
        assert(refreshes==3&&cb_display_valid&&cb_display_context_valid&&!fault);
        retained_refreshes=refreshes;retained_receipts=shown_receipts;
        retained_valid=cb_display_valid;retained_context=cb_display_context_valid;
        memcpy(retained_ram,ram,sizeof(ram));retained_preview("preparation-before");
        cb_display_requested=-1;clock_ms+=120001;return;
    }
    if(loops==admission){
        if(admission==3){assert(!powered&&idle_ink_verified&&standby_retained);prepare_unchanged();}
        else{
            retained_refreshes=refreshes;retained_receipts=shown_receipts;
            retained_valid=cb_display_valid;retained_context=cb_display_context_valid;memcpy(retained_ram,ram,sizeof(ram));
        }
        prepare_record_begin();return;
    }
    unsigned check=admission+1;
    if(loops==check){
        if(!strcmp(prepare_case,"lan")){
            assert(refreshes==retained_refreshes+1&&last_frame_special&&!strcmp(prepare_state,"not_attempted"));
            assert(live_frames==0&&live_shown==0);longjmp(finished,1);
        }
        if(!strcmp(prepare_case,"failure")){
            assert(prepare_injected&&fault&&!powered&&!spi&&!bus_ready&&!driver.baseline_valid);
            assert(refreshes==retained_refreshes&&shown_receipts==retained_receipts&&!live_shown);
            assert(cb_record_active&&!cb_display_busy&&!strcmp(prepare_state,"failed"));
            assert(!cb_display_valid&&!cb_display_context_valid);longjmp(finished,1);
        }
        prepare_unchanged();preparation_activations=refreshes-retained_refreshes;preparation_receipts=shown_receipts-retained_receipts;retained_preview("preparation-after");
        if(!strcmp(prepare_case,"cancel")||!strcmp(prepare_case,"power")||!strcmp(prepare_case,"shutdown")){
            assert(prepare_injected&&!fault&&!powered&&!spi&&!bus_ready&&!driver.baseline_valid);
            assert(idle_ink_verified&&!strcmp(prepare_state,"cancelled"));
            if(!strcmp(prepare_case,"power")){assert(manual_standby);return;}
            longjmp(finished,1);
        }
        prepare_diagnostics(admission==3);
        if(admission==3)assert(powered&&driver.initialized&&driver.retained_prepared&&!driver.baseline_valid&&!driver.analog_on);
        else if(admission==2)assert(powered&&driver.baseline_valid&&!driver.retained_prepared&&!driver.analog_on);
        else assert(!powered&&!driver.initialized&&!driver.baseline_valid&&!idle_ink_verified);
        parked_writes=rail_on;
        cb_record_ui_capturing();
        if(!strcmp(prepare_case,"error")){live_expected=false;live_feedback=6;return;}
        if(!strcmp(prepare_case,"release")||!strcmp(prepare_case,"compose-race")){cb_record_active=false;cb_record_ui_state_locked("saving");released_at=clock_ms;return;}
        return;
    }
    if(!strcmp(prepare_case,"power")){
        assert(loops==check+1&&refreshes==retained_refreshes+1&&standby_notice&&standby_asleep&&!powered&&!fault);
        assert(!cb_display_valid&&!cb_display_context_valid&&!live_shown);longjmp(finished,1);
    }
    if(!strcmp(prepare_case,"error")){
        assert(loops==check+1&&refreshes==retained_refreshes+1&&last_frame_special&&!live_frames&&!live_shown&&!fault);longjmp(finished,1);
    }
    if(!strcmp(prepare_case,"release")||!strcmp(prepare_case,"compose-race")){
        if(!strcmp(prepare_case,"compose-race")&&loops==check+1){
            /* New text during composition supersedes the empty card before
               activation. The next frame must contain the actual text. */
            prepare_unchanged();return;
        }
        if(!strcmp(prepare_case,"compose-race")&&loops==check+2){
            assert(refreshes==retained_refreshes+1&&live_frames==1&&live_shown==1);
            memcpy(expected,live_pixels,sizeof(expected));cb_record_ui_t ui=cb_record_ui_snapshot();
            cb_record_ui_card_header(expected,ui.ask,ui.oc);cb_record_ui_append_wait(expected,&ui,true);
            cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
            compare_physical_pixels();longjmp(finished,1);
        }
        if(loops==check+1){
            assert(refreshes==retained_refreshes+1&&!live_frames&&!live_shown);
            assert(!cb_display_valid&&!cb_display_context_valid&&last_frame_special);
            cb_record_ui_t ui=cb_record_ui_snapshot();assert(ui.card);
            memcpy(expected,canonical,sizeof(expected));cb_record_ui_card_header(expected,ui.ask,ui.oc);
            if(ui.append_note)cb_record_ui_append_wait(expected,&ui,false);else cb_record_ui_list_frame(expected,&ui,0);
            cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
            compare_physical_pixels();retained_preview("immediate-release-card");cb_record_ui_state_locked("board_saved");return;
        }
        if(loops<=check+5){
            assert(refreshes==retained_refreshes+1&&!live_frames&&!live_shown);compare_physical_pixels();
            if(loops==check+2){cb_record_ui_state_locked("desktop_received");clock_ms=released_at+1479;}
            if(loops==check+3){assert(clock_ms==released_at+1499);clock_ms++;}
            if(loops==check+5){live_ready=true;live_feedback=4;cb_record_ui_preview_changed_locked();}
            return;
        }
        assert(loops==check+6&&refreshes==retained_refreshes+2&&live_frames==1&&live_shown==1);longjmp(finished,1);
    }
    if(loops==check+1&&!strcmp(prepare_case,"first-during")){
        assert(prepare_injected&&!fault&&refreshes==retained_refreshes+1&&live_frames==1&&live_shown==1);
        assert(last_activation_attempts==1&&!last_cold_start&&!strcmp(last_mode,"gc"));longjmp(finished,1);
    }
    if(loops==check+1){
        assert(!fault&&last_frame_special&&refreshes==retained_refreshes+(admission==1?3:1));
        assert(admission==1||rail_on==parked_writes);
        memcpy(expected,canonical,sizeof(expected));cb_record_ui_t ui=cb_record_ui_snapshot();cb_record_ui_frame(expected,&ui,false);
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
        if(admission!=1)compare_physical_pixels();
        live_ready=true;live_feedback=4;cb_record_ui_preview_changed_locked();return;
    }
    if(loops>=check+3&&!strcmp(prepare_case,"segment-release")){
        first_text_body_unchanged();assert(live_frames==1&&live_shown==1&&!strcmp(ink_live_turn,"prepare-rec"));
        if(loops==check+3){
            assert(refreshes==retained_refreshes+3&&!cb_record_ui_snapshot().wait_elapsed);
            assert(memcmp(first_text_ram,ram,sizeof(ram))); /* recording footer cleared */
            cb_record_ui_state_locked("board_saved");clock_ms=released_at+1479;return;
        }
        if(loops==check+4){assert(clock_ms==released_at+1499&&refreshes==retained_refreshes+3);clock_ms++;return;}
        if(loops==check+5){assert(!cb_record_ui_snapshot().wait_elapsed&&refreshes==retained_refreshes+3);return;}
        assert(loops==check+6&&refreshes==retained_refreshes+3);longjmp(finished,1);
    }
    if(loops==check+3&&!strcmp(prepare_case,"segment-error")){
        first_text_body_unchanged();assert(refreshes==retained_refreshes+2&&live_frames==1&&live_shown==1); /* A preview interruption never repaints the visible words. */
        assert(!strcmp(ink_live_turn,"prepare-rec")&&!cb_display_context_valid);longjmp(finished,1);
    }
    if(loops>=check+3&&!strcmp(prepare_case,"newturn")){
        assert(live_frames==1&&live_shown==1);
        if(loops==check+3){
            assert(refreshes==retained_refreshes+2);first_text_body_unchanged();
            cb_record_active=false;cb_record_ui_state_locked("saving");released_at=clock_ms;return;
        }
        if(loops==check+4){
            assert(refreshes==retained_refreshes+3);cb_record_ui_t ui=cb_record_ui_snapshot();assert(!ui.append_note);
            memcpy(expected,canonical,sizeof(expected));cb_record_ui_list_frame(expected,&ui,0);
            cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
            compare_physical_pixels();clock_ms=released_at+1500;return;
        }
        assert(loops==check+5&&refreshes==retained_refreshes+3);
        compare_physical_pixels();assert(!cb_display_context_valid);longjmp(finished,1);
    }
    if(loops==check+3&&!strcmp(prepare_case,"segment")){
        assert(refreshes==retained_refreshes+2&&shown_receipts==retained_receipts+3&&live_frames==1&&live_shown==1);
        assert(!memcmp(first_text_ram,ram,sizeof(ram)));longjmp(finished,1);
    }
    assert(loops==check+2&&!fault&&live_frames==1&&live_shown==1&&last_frame_special);
    assert(refreshes==retained_refreshes+(admission==1?4:2)&&shown_receipts==retained_receipts+2);
    assert(driver.baseline_valid&&!driver.retained_prepared&&!driver.analog_on&&!cb_display_valid&&!cb_display_context_valid);
    if(admission==3){assert(last_activation_attempts==1&&!last_cold_start&&(!strcmp(last_mode,"gc")||!strcmp(last_mode,"du")));assert(last_phases.reset_registers_ms==0&&last_phases.baseline_write_ms==0);}
    memcpy(expected,live_pixels,sizeof(expected));
    cb_record_ui_t text_ui=cb_record_ui_snapshot();cb_record_ui_card_header(expected,text_ui.ask,text_ui.oc);
    if(text_ui.card)cb_record_ui_append_wait(expected,&text_ui,true);else cb_record_ui_frame(expected,&text_ui,false);
    cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
    compare_physical_pixels();
    retained_preview("preparation-first-text");
    const char *directory=getenv("CB_RETAINED_PREVIEW");
    if(directory){
        char path[1024];assert(snprintf(path,sizeof(path),"%s/preparation-verification.json",directory)>0);
        cJSON *evidence=cJSON_CreateObject();cb_display_usb_status(evidence);
        cJSON_AddStringToObject(evidence,"evidenceKind","host simulation: real C fixture and board adapter/driver; not a hardware photo or physical timing measurement");
        cJSON_AddNumberToObject(evidence,"prepareActivationAttempts",preparation_activations);
        cJSON_AddNumberToObject(evidence,"prepareShownReceipts",preparation_receipts);
        cJSON_AddNumberToObject(evidence,"firstContentActivationAttempts",last_activation_attempts);
        char *json=cJSON_Print(evidence);assert(json);FILE *out=fopen(path,"wb");assert(out);
        assert(fwrite(json,1,strlen(json),out)==strlen(json)&&fclose(out)==0);free(json);cJSON_Delete(evidence);
    }
    if(!strncmp(prepare_case,"segment",7)||!strcmp(prepare_case,"newturn")){
        memcpy(first_text_ram,ram,sizeof(ram));live_ready=false;cb_record_ui_preview_changed_locked();
        if(!strcmp(prepare_case,"segment-release")){cb_record_active=false;cb_record_ui_state_locked("saving");released_at=clock_ms;}
        if(!strcmp(prepare_case,"segment-error")){live_expected=false;live_feedback=6;}
        if(!strcmp(prepare_case,"newturn")){
            cb_record_t next={0};strcpy(next.id,"next-turn");cb_record_ui_begin_locked(&next,"next-message");
        }
        return;
    }
    longjmp(finished,1);
}
static void standby_steps(void){
    if(network_sleep_test&&loops>=4){
        if(loops==4||loops==6){clock_ms+=6000;return;}
        assert(!powered&&standby_notice&&standby_asleep&&!fault);
        assert(connection.shown.state==fake_network);
        memset(expected,0xff,CB_FRAME_BYTES);cb_standby_frame(expected);expected_appearance=CB_THEME_CLOCK|CB_THEME_PERCENT|CB_THEME_COVER;cb_status_bar_theme(expected,expected_appearance);compare_physical_pixels();
        if(loops==5){fake_network=CB_CONNECTION_WIFI_CONNECTING;return;}
        assert(loops==7);longjmp(finished,1);
    }
    if(loops==1)return;
    if(loops==2){
        assert(powered&&!fault&&refreshes==3);first_refreshes=refreshes;first_rail_off=rail_off;
        cb_display_requested=-1;
        if(test_case==STANDBY_SPECIAL){
            cb_record_t record={0};strcpy(record.id,"saved-before-sleep");
            cb_record_ui_begin_locked(&record,"message");cb_record_ui_state_locked("board_saved");clock_ms+=2000;return;
        }
        /* Exercise explicit standby independently from physical Power gestures. */
        cb_display_standby();assert(manual_standby);return;
    }
    if(test_case==STANDBY_SPECIAL&&loops==3){assert(powered&&last_frame_special);cb_display_standby();return;}
    unsigned sleep_loop=test_case==STANDBY_SPECIAL?4:3;
    if(loops==sleep_loop){
        if(test_case==STANDBY_FAILURE){assert(fault&&!powered&&!standby_asleep&&!cb_display_valid);longjmp(finished,1);}
        if(test_case==STANDBY_RACE){assert(powered&&!standby_asleep&&wake_requested);set_expected();return;}
        assert(!powered&&standby_notice&&standby_asleep&&!fault);
        /* The persistent hint was sent to physical RAM before rail-off. */
        if(test_case==STANDBY_SPECIAL){cb_record_ui_t ui=cb_record_ui_snapshot();cb_record_ui_frame(expected,&ui,false);}
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
        if(custom_cover&&!broken_cover){memset(expected,0xff,CB_FRAME_BYTES);memset(expected+400*66,0,20*66);}else cb_standby_frame(expected);expected_appearance=CB_THEME_CLOCK|CB_THEME_PERCENT|(home_cover?0:CB_THEME_COVER);cb_status_bar_theme(expected,expected_appearance);cb_status_bar_connection(expected,CB_CONNECTION_UNCONFIGURED,4);compare_physical_pixels();set_expected();
        cJSON *status=cJSON_CreateObject();cb_display_usb_status(status);const cJSON *shown=cJSON_GetObjectItemCaseSensitive(status,"displayPreview");
        if(custom_cover&&!broken_cover){assert(shown);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(shown,"role")),"standby"));assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(shown,"frameId")),"hidden-cover"));assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(shown,"bundleRevision")),"stable-revision"));}
        else assert(!shown);
        assert(!cb_display_valid&&!cb_display_context_valid);cJSON_Delete(status);
        if(network_sleep_test){fake_network=CB_CONNECTION_ONLINE;return;}
        if(test_case==STANDBY_RECORD){
            assert(cb_display_activity());
            cb_record_t record={0};strcpy(record.id,"wake-and-record");
            cb_record_active=true;cb_record_ui_begin_locked(&record,"message");cb_record_ui_capturing();
            /* Actual REC keeps the return page queued while wake_requested is
               true. That old page must not starve the special recording frame. */
            cb_display_requested=0;
            cb_record_ui_t ui=cb_record_ui_snapshot();cb_record_ui_frame(expected,&ui,false);
        }else if(test_case!=STANDBY_CLEANUP_RACE){
            cb_key(wake_key,false);
            if(!strcmp(wake_key,"left")||!strcmp(wake_key,"right"))cb_navigation_hint_frame(expected);
        }
        assert(!powered&&wake_requested&&opened==0);return;
    }
    assert(powered&&!fault&&!standby_asleep&&!standby_notice&&!wake_requested);
    if(test_case==STANDBY_ACTION){cb_key("action",false);assert(opened==0&&cb_test_handoffs==1&&!cb_management_active());}
    longjmp(finished,1);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void usb_update_steps(void){
    bool preparing=!strcmp(usb_update_case,"usb-prepare-back");
    bool failed=test_case==REFRESH_FAILURE;
    cb_selected=CB_BUILTIN_HOME;cb_display_requested=-1;
    const char *prepare="{\"operationId\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"stage\":\"prepare\"}";
    const char *complete="{\"operationId\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"stage\":\"complete\"}";
    cJSON *reply=cb_display_update_command(preparing?prepare:complete);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(reply,"shown"))==!failed);
    assert((cJSON_GetObjectItem(reply,"error")!=NULL)==failed);
    cJSON_Delete(reply);
    assert(!powered&&!bus_ready&&!spi&&!cb_display_busy);
    assert(workflow_ota_success_replacements==(unsigned)(!preparing&&!failed));
    if(preparing){
        cb_key("top-back",false);
        assert(maintenance_stage==MAINTENANCE_PREPARE&&cb_reconfiguring&&!maintenance_exit_requested);
    }else{
        if(!early_update_back){
            assert(maintenance_stage==MAINTENANCE_COMPLETE&&cb_reconfiguring);
            cb_key("top-back",true);
            cb_key("top-home",false);
            assert(maintenance_stage==MAINTENANCE_COMPLETE&&cb_reconfiguring);
            cb_key("top-back",false);
        }
        assert(!maintenance_stage&&!cb_reconfiguring&&!maintenance_exit_requested);
        assert(cb_selected==CB_BUILTIN_HOME&&cb_display_requested==CB_BUILTIN_HOME);
    }
    longjmp(finished,1);
}
#endif
void vTaskDelay(uint32_t ticks){
    clock_ms+=ticks;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(v3_pocket_home&&workflow_standby&&ticks==1000){loops++;home_dashboard_steps();return;}
#endif
    if(ticks!=20)return;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(usb_update_case&&maintenance_pending){assert(maintenance_poll());return;}
#endif
    loops++;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(usb_update_case){usb_update_steps();return;}
    if(v3_home_cover_test){home_cover_steps();return;}
    if(v3_home_reminder_test){home_reminder_steps();return;}
    if(v3_home_dashboard_test){home_dashboard_steps();return;}
    if(v3_explore_recording_test){explore_recording_steps();return;}
    if(v3_home_save_test){home_save_steps();return;}
    if(v3_workspace_rotate){v3_workspace_rotate_steps();return;}
    if(v3_display_case){v3_display_steps();return;}
    if(first_ota_refresh_test){
        if(loops==1){assert(!cb_display_first_refresh_confirmed());return;}
        if(test_case==REFRESH_FAILURE){
            assert(loops==2&&fault&&!ota_shown_revision&&!cb_display_first_refresh_confirmed());
        }else if(loops==2){
            assert(!fault&&refreshes==3&&ota_shown_revision==1&&cb_display_first_refresh_confirmed());
            /* Isolate the no-op path with already-matching controller RAM
               but without an earlier confirmation on this test boot. */
            atomic_store(&first_refresh_confirmed,false);
            ota_revision=2;
            return;
        }else{
            assert(loops==3&&!fault&&refreshes==3&&ota_shown_revision==2);
            assert(!cb_display_first_refresh_confirmed());
        }
        longjmp(finished,1);
    }
#endif
#ifdef CB_REJECTION_DISPLAY
    if(rejection_case){rejection_steps();return;}
#endif
#ifdef CB_REAL_READER
    reader_display_steps();return;
#endif
    if(stale_capture_failure){stale_failure_steps();return;}
    if(prepare_case){preparation_steps();return;}
    if(retain_case){retained_steps();return;}
    if(home_spark){home_spark_steps();return;}
    if(ai_late_case){ai_late_steps();return;}
    if(offline_return){offline_return_steps();return;}
    if(test_case==QUIET_RELEASE){quiet_release_steps();return;}
    if(test_case>=STANDBY_KEYS){standby_steps();return;}
    bool multi=test_case==REPEAT_FRAME||test_case>=GC_LIMIT_DU;
    if(test_case==CLOCK_IDLE&&loops==3){assert(powered&&last_use<1000&&refreshes==4);clock_ms=121000;return;}
    if(test_case==CLOCK_IDLE&&loops==4){assert(!powered);set_expected();cb_display_activity();cb_display_requested=0;return;}
    if(loops==2&&multi){
        assert(cb_display_valid&&cb_display_context_valid&&!fault);
        diagnostics("gc",true,"boot",-1,3);
#ifdef CB_BOARD_V3_NON_TOUCH
        assert(cb_display_first_refresh_confirmed());
        if(test_case==REPEAT_FRAME)atomic_store(&first_refresh_confirmed,false);
#endif
        first_refreshes=refreshes;first_rail_off=rail_off;
        if(test_case==IDLE_RESTART){clock_ms+=120000;return;}
        if(test_case==GC_LIMIT_DU||test_case==GC_LIMIT_UNCHANGED||test_case==GC_LIMIT_GC){driver.full_activations=6;driver.activations=6;}
        if(test_case==TOTAL_LIMIT_UNCHANGED||test_case==TOTAL_LIMIT_DU)driver.activations=24;
        if(test_case==GC_LIMIT_DU||test_case==TOTAL_LIMIT_DU)canonical[10000]^=1;
        if(test_case==GC_LIMIT_GC){for(unsigned i=0;i<CB_FRAME_BYTES/4+1;i++)canonical[98*66+i]^=0xff;}
        if(test_case==RECORDING_RESTART){cb_record_active=true;cb_display_off();cb_record_active=false;}
        set_expected();cb_display_requested=0;
        if(test_case==CLOCK_IDLE){clock_ms=61000;cb_display_requested=-1;return;}
        if(test_case==SPARSE_CHANGE){for(unsigned i=2000;i<CB_FRAME_BYTES;i++)canonical[i]^=1;set_expected();}
        if(test_case==RECORDING_FEEDBACK||test_case==SAVED_FEEDBACK){
            cb_record_t recording={0};strcpy(recording.id,"abc12345-recording");strcpy(recording.created_at,"2026-10-19T02:30:00.000Z");
            cb_record_ui_begin_locked(&recording,"message");cb_record_ui_capturing();
            cb_record_active=test_case==RECORDING_FEEDBACK;
            if(test_case==SAVED_FEEDBACK)cb_record_ui_state_locked("board_saved");
            cb_record_ui_t ui=cb_record_ui_snapshot();if(ui.card)cb_record_ui_list_frame(expected,&ui,0);else cb_record_ui_frame(expected,&ui,false);cb_display_requested=-1;
        }
        if(test_case==NAVIGATION_HINT){strcpy(cb_notice,"HOLD TO CHANGE PAGE");cb_navigation_hint_frame(expected);}
        cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
        return;
    }
    if(test_case==IDLE_RESTART&&loops==3){assert(!powered&&rail_off>first_rail_off);cb_display_requested=0;return;}
    if(test_case==IDLE_RESTART&&loops==4){assert(!powered&&standby_asleep&&cb_display_requested==0);cb_display_activity();return;}
    unsigned end=test_case==CLOCK_IDLE||test_case==IDLE_RESTART?5u:multi?3u:2u;
    if(loops==end)longjmp(finished,1);
}
esp_err_t gpio_config(const gpio_config_t *config){(void)config;return ESP_OK;}
esp_err_t gpio_set_level(int pin,uint32_t level){gpio_levels[pin]=(int)level;return ESP_OK;}
int gpio_get_level(int pin){
    assert(pin==HT_GPIO_EPD_BUSY);
#ifdef CB_BOARD_V3_NON_TOUCH
    if((loops==2&&refreshes==4&&(v3_display_case==V3_FAULT_KEY_RETRY||v3_display_case==V3_FAULT_KEY_RETRY_FAIL))||
       (loops==4&&refreshes==5&&v3_display_case==V3_FAULT_KEY_RETRY_FAIL))return 0;
    if(loops==2&&(v3_display_case==V3_BUSY_STUCK||
        (v3_display_case==V3_BUSY_RECOVER&&!device_removed)))return 0;
#endif
    if(busy_reads){busy_reads--;return 0;}return 1;
}
esp_err_t gpio_set_direction(int pin,gpio_mode_t mode){(void)pin;(void)mode;return ESP_OK;}
int spi_bus_initialize(int host,const spi_bus_config_t *config,int dma){
    assert(host==SPI2_HOST&&dma==SPI_DMA_CH_AUTO&&config->max_transfer_sz==4096);
    assert(config->mosi_io_num==HT_GPIO_SPI_MOSI&&config->sclk_io_num==HT_GPIO_SPI_SCLK);return ESP_OK;
}
int spi_bus_add_device(int host,const spi_device_interface_config_t *config,spi_device_handle_t *out){
    assert(host==SPI2_HOST&&config->clock_speed_hz==1000000&&config->mode==0);*out=(void *)1;return ESP_OK;
}
int spi_bus_remove_device(spi_device_handle_t handle){assert(handle);device_removed++;return ESP_OK;}
int spi_bus_free(int host){assert(host==SPI2_HOST);return ESP_OK;}
int spi_device_polling_transmit(spi_device_handle_t handle,spi_transaction_t *transaction){
    assert(handle&&transaction->length&&transaction->length<=1024*8&&transaction->length%8==0);
    assert(gpio_levels[HT_GPIO_EPD_CS_N]==0);
    const uint8_t *bytes=transaction->tx_buffer;size_t count=transaction->length/8;
    if(!gpio_levels[HT_GPIO_EPD_DC]){
        assert(count==1);last_command=bytes[0];
#ifdef CB_BOARD_V3_NON_TOUCH
        if(loops==2&&last_command==0x90&&!device_removed&&
            (v3_display_case==V3_SPI_RECOVER_MOUNTED||v3_display_case==V3_RECOVERY_REPLACED))return ESP_FAIL;
        if(v3_home_wake_rec&&loops==10&&last_command==0x10&&!v3_wake_rec_injected){
            assert(cb_display_home_capture_locked()&&cb_display_busy&&!cb_record_active);
            cb_record_t record={.id="wake-rec",.context={.kind="inspiration"}};
            v3_wake_rec_injected=true;
            cb_record_active=true;
            (void)cb_display_activity();
            cb_record_ui_begin_locked(&record,NULL);
            cb_record_ui_capturing();
        }
#endif
        if(prepare_case&&loops==prepare_admission()&&last_command==0x10&&!prepare_injected){
            if(!strcmp(prepare_case,"first-during")){
                prepare_injected=true;assert(!cb_display_busy&&cb_record_active);
                cb_record_ui_capturing();live_ready=true;live_feedback=4;cb_record_ui_preview_changed_locked();
            }
            if(!strcmp(prepare_case,"failure")){prepare_injected=true;return ESP_FAIL;}
            if(!strcmp(prepare_case,"cancel")||!strcmp(prepare_case,"power")||!strcmp(prepare_case,"shutdown")){
                prepare_injected=true;assert(!cb_display_busy&&cb_record_active);
                /* Sampling feedback can advance while display owns its hardware lock. */
                cb_record_ui_capturing();cb_record_active=false;cb_record_ui_discard_locked();cb_display_activity();
                if(!strcmp(prepare_case,"power"))cb_display_standby();
                if(!strcmp(prepare_case,"shutdown"))shutting_down=true;
            }
        }
        if(last_command==0x13)ram_bytes=0;
        if(retain_case&&!strcmp(retain_case,"cleanup-race")&&last_command==0x07)cb_key("action",false);
        if(retain_case&&!strcmp(retain_case,"record-cleanup")&&standby_pending&&last_command==0x07)retained_record_begin();
        if(test_case==STANDBY_CLEANUP_RACE&&last_command==0x07&&refreshes==4)cb_key("back",false);
        if(last_command==0x12){
#if defined(CB_REAL_READER) && defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_TEST_LOCKS)
            if(reader_back_case&&!strcmp(reader_back_case,"in-flight")&&loops==6&&!reader_back_injected){
                reader_back_injected=true;
                cb_key("top-back",false);
                assert(!cb_books_reading_text()&&cb_display_requested==CB_READING);
            }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
            if(maintenance_pending&&usb_update_case&&strstr(usb_update_case,"early")&&!early_update_back){
                cb_key("top-back",false);
                assert(maintenance_stage==MAINTENANCE_COMPLETE&&cb_reconfiguring);
                assert(maintenance_exit_requested&&!maintenance_shown&&cb_display_busy);
                early_update_back=true;
            }
            if(loops==2&&v3_display_case==V3_ACTIVATION_FAIL)return ESP_FAIL;
            if(loops==2&&v3_display_case==V3_RECOVERY_REPLACED&&refreshes==3){
                canonical[401*66+10]^=1;set_expected();cb_display_requested=0;
            }
#endif
            if(test_case==REFRESH_FAILURE||(test_case==STANDBY_FAILURE&&refreshes==3))return ESP_FAIL;
            if(test_case==STANDBY_RACE&&refreshes==3)cb_key("back",false);
            refreshes++;busy_reads=2;
        }
    }else if(last_command==0x90){
        assert(count==9);window_x=(bytes[0]*256+bytes[1])/8;window_width=(bytes[2]*256+bytes[3]+1)/8-window_x;
        window_y=bytes[4]*256+bytes[5];window_height=bytes[6]*256+bytes[7]+1-window_y;
        assert(window_width&&window_x+window_width<=99&&window_height&&window_y+window_height<=528);
    }else if(last_command==0x13){
        assert(ram_bytes+count<=window_width*window_height);
        for(size_t i=0;i<count;i++){unsigned at=ram_bytes+i;ram[(window_y+at/window_width)*99+window_x+at%window_width]=bytes[i];}ram_bytes+=(unsigned)count;
        if(save_write&&loops==3&&ram_bytes>window_width*window_height/2&&!save_injected){
            save_injected=true;unsigned generation=activity_generation;
            cb_record_ui_state_locked("board_saved");cb_display_record_complete();
            assert(activity_generation==generation);
        }
        if(release_write&&loops==2&&ram_bytes>window_width*window_height/2&&!release_injected){
            release_injected=true;cb_record_active=false;cb_record_ui_state_locked("saving");
        }
    }
    return ESP_OK;
}
static void black_pixel(unsigned x,unsigned y){
    assert(x<528&&y<792);canonical[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
}
static void block(unsigned x,unsigned y,unsigned w,unsigned h){
    for(unsigned yy=y;yy<y+h;yy++)for(unsigned xx=x;xx<x+w;xx++)black_pixel(xx,yy);
}
static void make_logical_fixture(bool text){
    memset(canonical,0xff,sizeof(canonical));
    /* Unequal markers at every corner reveal vertical/horizontal reflection,
       rotation and byte-bit reversal, including both screen boundary bits. */
    black_pixel(0,0);black_pixel(527,791);black_pixel(527,0);black_pixel(0,791);
    block(3,5,9,11);block(501,9,17,5);block(7,754,5,27);block(489,763,31,3);
    if(text){
        /* A non-palindromic F, L and stepped body lines in canonical top-down
           coordinates; they must preserve left-to-right order and top bars. */
        block(32,60,4,40);block(32,60,25,4);block(32,76,18,4);
        block(72,60,4,40);block(72,96,25,4);
        for(unsigned i=0;i<6;i++)block(32,150+i*47,260-i*23,3);
    }else{
        /* Home-photo-like asymmetric bitmap spanning the image region. */
        for(unsigned y=100;y<340;y++)for(unsigned x=32;x<496;x++)
            if(((x*13u+y*7u)^(x>>3))%23u<7u)black_pixel(x,y);
        block(237,390,7,90);
        for(unsigned i=0;i<22;i++)block(218+i,390-i,45-i*2,1);
    }
}
static void compare_physical_pixels(void){
    assert(ram_bytes>0&&ram_bytes<=CB_FRAME_BYTES);
    uint8_t presented[CB_FRAME_BYTES];memcpy(presented,expected,CB_FRAME_BYTES);
    if(legacy_cache_header)cb_record_ui_tabs(presented,CB_THINKING);
    bool storage_ready=home_spark;
#ifdef CB_BOARD_V3_NON_TOUCH
    storage_ready=storage_ready||v3_home_cover_test||v3_home_save_test;
#endif
    cb_status_bar_compact(presented,fake_network,storage_ready?0:4,expected_appearance);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(expected_wake_hint)cb_status_bar_wake_hint(presented);
#endif
    for(unsigned y=0;y<792;y++)for(unsigned x=0;x<528;x++){
        bool want=(presented[y*66+x/8]&(0x80u>>(x%8)))!=0;
        /* The FPC-at-top panel reverses both legacy RAM axes. */
#ifdef CB_BOARD_V3_NON_TOUCH
        unsigned ram_x=791-y,ram_y=527-x;
#else
        unsigned ram_x=y,ram_y=x;
#endif
        bool got=(ram[ram_y*99+ram_x/8]&(0x80u>>(ram_x%8)))!=0;
        if(want!=got){fprintf(stderr,"Physical pixel mismatch at (%u,%u)\n",x,y);assert(false);}
    }
}
int main(int argc,char **argv){
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_REAL_LOCAL_SPARK_VIEW)
    if(argc==2&&!strcmp(argv[1],"v3-selection-only")){
        workflow_result_sparks=true;
        cb_page_t page={0};
        assert(xSemaphoreTake(cb_fs_lock,portMAX_DELAY)==pdTRUE);
        assert(cb_local_spark_list_frame_locked(original,"example-0",&page));
        cb_status_bar_compact_content(original);frame_for_panel(original);
        for(unsigned i=1;i<6;i++){
            char id[12];snprintf(id,sizeof(id),"example-%u",i);
            assert(cb_local_spark_list_frame_locked(expected,id,&page));
            cb_status_bar_compact_content(expected);frame_for_panel(expected);
            bool same_sheet=i<4;
            assert(only_spark_selection_moved(original,expected)==same_sheet);
            assert(only_spark_selection_moved(expected,original)==same_sheet);
            if(same_sheet){
                expected[0]^=1; /* Status, contents, or a damaged stripe all require complete banks. */
                assert(!only_spark_selection_moved(original,expected));expected[0]^=1;
                expected[320*66+18]^=1;
                assert(!only_spark_selection_moved(original,expected));expected[320*66+18]^=1;
                unsigned stripe=(CB_SPARK_LIST_FIRST_ROW-66)*66+65-CB_SPARK_MARK_BYTE;
                expected[stripe]=original[stripe];
                assert(!only_spark_selection_moved(original,expected));
            }
        }
        xSemaphoreGive(cb_fs_lock);
        assert(!only_spark_selection_moved(original,original));
        puts("PASS exact native selection-only delta in both directions; footer, body, stripe and sheet changes rejected");
        return 0;
    }
    if(argc==2&&!strcmp(argv[1],"list-refresh-surfaces")){
        const cb_page_t cloud_list={.id="inspiration-list-2",.page=CB_INSPIRATION,.detail=-1};
        const cb_page_t local_list={.id="local-spark-list",.page=CB_INSPIRATION,.detail=-1};
        const cb_page_t local_detail={.id="local-spark",.page=CB_INSPIRATION,.detail=-1};
        const cb_page_t cloud_detail={.id="inspiration-note",.page=CB_INSPIRATION,.detail=0};
        const cb_page_t shelf={.id="shelf_sample",.page=CB_HOME,.detail=-1};
        const cb_page_t loading={.id="reading_shelf_loading",.page=CB_HOME,.detail=-1};
        const cb_page_t reading={.id="book_sample_12",.page=CB_HOME,.detail=12};
        assert(list_surface(&cloud_list)==LIST_SURFACE_SPARKS&&list_surface(&local_list)==LIST_SURFACE_SPARKS);
        assert(list_surface(&local_detail)==LIST_SURFACE_NONE&&list_surface(&cloud_detail)==LIST_SURFACE_NONE);
        assert(list_surface(&shelf)==LIST_SURFACE_BOOKS&&list_surface(&loading)==LIST_SURFACE_BOOKS);
        assert(list_surface(&reading)==LIST_SURFACE_NONE);
        puts("PASS V3 list refresh surfaces distinguish shelves, Sparks lists and selected content");
        return 0;
    }
    if(argc==2&&!strcmp(argv[1],"recording-header")){
        const unsigned offset=98*66,glyph_bytes=40*66,underline_bytes=2*66,strip_bytes=56*66;
        const int tabs[]={CB_INSPIRATION,CB_THINKING,CB_AI,CB_OC,CB_READING};
        const char *proof=getenv("CB_SHELF_TABS_PROOF");
        FILE *proof_file=proof?fopen(proof,"wb"):NULL;
        assert(!proof||proof_file);
        memset(expected,0x55,sizeof(expected));
        cb_record_ui_home_tabs(expected);
        for(unsigned i=0;i<5;i++){
            memset(canonical,0x55,sizeof(canonical));
            if(i==4)cb_record_ui_reading_tab(canonical,0,NULL);
            else cb_record_ui_tabs(canonical,tabs[i]);
            assert(!memcmp(canonical,expected,offset+glyph_bytes));
            assert(!memcmp(canonical+offset+glyph_bytes+underline_bytes,expected+offset+glyph_bytes+underline_bytes,
                           sizeof(canonical)-(offset+glyph_bytes+underline_bytes)));
            for(int x=0;x<528;x++){
                int center=40+(int)((448*(2*i+1)+5)/10);
                bool ink=x>=center-16&&x<center+16;
                for(unsigned y=138;y<140;y++)assert(ink==!(canonical[y*66+x/8]&(128u>>(x%8))));
            }
            if(proof_file)assert(fwrite(canonical+offset,1,strip_bytes,proof_file)==strip_bytes);
        }
        if(proof_file)assert(!fclose(proof_file));
        uint8_t source[56*66];memset(source,255,sizeof(source));
        /* Verified, renamed and reordered columns carry through for every tab.
           Arbitrary pixels in the list body are outside the header. */
        for(unsigned x=99;x<131;x++)source[40*66+x/8]&=(uint8_t)~(128u>>(x%8));
        source[8*66+14]=0x55;source[9*66+33]=0x55;source[10*66+52]=0x55;
        cb_bundle.version=CB_SECTIONS_CACHE|(CB_INSPIRATION<<4)|CB_AI;
        strcpy(cb_bundle.revision,"tabs-current");
        workspace_header_fixture=source;
        recording_tabs(canonical,CB_INSPIRATION);
        cb_record_ui_reading_tab(expected,cb_bundle.version,source);
        assert(!memcmp(canonical+offset,expected+offset,glyph_bytes));
        assert(canonical[106*66+14]==0x55&&canonical[107*66+33]==0x55&&canonical[108*66+52]==0x55);
        assert(canonical[138*66+14]==255&&canonical[138*66+33]==0&&canonical[138*66+51]==255);
        assert(expected[138*66+14]==255&&expected[138*66+33]==255&&expected[138*66+51]==0);
        strcpy(cb_bundle.revision,"tabs-next");
        cb_record_ui_workspace_tabs(expected,cb_bundle.version,NULL,CB_INSPIRATION);
        recording_tabs(canonical,CB_INSPIRATION);
        assert(!memcmp(canonical+offset,expected+offset,strip_bytes));
        puts("PASS V3 workspace headers: five selection underlines, stable labels and body, custom layout, and stale-cache fallback");
        return 0;
    }
    if(argc==2&&!strcmp(argv[1],"local-spark-deferred-result")){
        cb_selected=CB_LOCAL_SPARK_LIST;
        cb_display_requested=-1;
        cb_safe=true;
        strcpy(cb_local_spark_selection,"saved-spark");
        assert(xSemaphoreTake(cb_lock,portMAX_DELAY)==pdTRUE);
        cb_display_busy=true;
        assert(cb_display_spark_result_locked(cb_selected,true)&&spark_repaint.pending);
        assert(cb_display_spark_result_locked(cb_selected,false)&&spark_repaint.terminal);
        assert(cb_display_requested==-1);
        flush_spark_repaint_locked();
        assert(spark_repaint.pending&&cb_display_requested==-1);
        cb_display_busy=false;
        flush_spark_repaint_locked();
        assert(!spark_repaint.pending&&cb_display_requested==CB_LOCAL_SPARK_LIST);
        cb_display_requested=-1;
        flush_spark_repaint_locked();
        assert(cb_display_requested==-1);

        cb_display_busy=true;
        assert(cb_display_spark_result_locked(cb_selected,true));
        cb_display_motion_activity_locked();
        cb_display_busy=false;
        flush_spark_repaint_locked();
        assert(!spark_repaint.pending&&cb_display_requested==-1);
        cb_display_busy=true;
        assert(cb_display_spark_result_locked(cb_selected,true));
        strcpy(cb_local_spark_selection,"different-spark");
        cb_display_requested=CB_BUILTIN_THINKING;
        cb_display_busy=false;
        flush_spark_repaint_locked();
        assert(!spark_repaint.pending&&cb_display_requested==CB_BUILTIN_THINKING);

        cb_display_requested=-1;
        cb_display_busy=true;
        assert(cb_display_spark_result_locked(cb_selected,true));
        cb_rec_pressed=true;
        cb_display_busy=false;
        flush_spark_repaint_locked();
        assert(!spark_repaint.pending&&cb_display_requested==-1);
        cb_rec_pressed=false;
        cb_display_busy=true;
        assert(cb_display_spark_result_locked(cb_selected,true));
        manual_standby=true;
        cb_display_busy=false;
        flush_spark_repaint_locked();
        assert(!spark_repaint.pending&&cb_display_requested==-1&&!wake_requested);
        xSemaphoreGive(cb_lock);
        puts("PASS V3 Spark result redraw drains once after a busy paint and never follows new navigation, REC or manual sleep");
        return 0;
    }
    if(argc==2&&!strcmp(argv[1],"local-spark-busy-tab")){
        cb_selected=CB_LOCAL_SPARK;
        strcpy(cb_local_spark_selection,"home-save");
        assert(xSemaphoreTake(cb_fs_lock,portMAX_DELAY)==pdTRUE);
        assert(cb_local_spark_navigate("right",true));
        xSemaphoreGive(cb_fs_lock);
        assert(cb_selected==CB_BUILTIN_THINKING&&cb_display_requested==CB_BUILTIN_THINKING);
        puts("PASS V3 local Spark column navigation while storage is held");
        return 0;
    }
    if(argc==3&&(!strcmp(argv[1],"v3-sync-preview")||!strcmp(argv[1],"v3-history-preview")||
                !strcmp(argv[1],"v3-spark-delete-preview"))){
        extern unsigned workflow_upload_percent;
        bool deletion=!strcmp(argv[1],"v3-spark-delete-preview");
        workflow_synced_spark=!strcmp(argv[1],"v3-history-preview");
        workflow_upload_percent=workflow_synced_spark||deletion?0:50;
        cb_page_t page={0};
        const char *notice=deletion?"DELETE CONFIRM":"";
        assert(xSemaphoreTake(cb_fs_lock,portMAX_DELAY)==pdTRUE);
        assert(cb_local_spark_frame_locked(expected,"older-spark",&page,notice));
        if(deletion){
            assert(!strcmp(page.context.frame_id,"older-spark")&&page.context.monotonic_ms==2);
            cb_feedback_frame(expected,notice);
        }
        xSemaphoreGive(cb_fs_lock);
        FILE *output=fopen(argv[2],"wb");
        assert(output&&fwrite(expected,1,sizeof(expected),output)==sizeof(expected)&&!fclose(output));
        puts(deletion?"PASS production V3 Local Spark delete confirmation raster":
             workflow_synced_spark?"PASS production V3 Local Spark raster from a synthetic synced index":
             "PASS production V3 Local Spark raster with synthetic verified progress");
        return 0;
    }
    if((argc==3||argc==4)&&!strcmp(argv[1],"v3-spark-result-preview")){
        workflow_result_sparks=true;
        const struct { const char *utc,*local; int offset; bool known; } times[]={
            {"2024-02-28T22:45:42.500Z","02/29 04:15",330,true},
            {"2024-03-01T00:15:00Z","02/29 23:15",-60,true},
            {"2025-01-01T00:10:00Z","12/31 16:10",-480,true},
            {"2026-12-31T23:50:00Z","01/01 00:05",15,true},
            {"2026-11-23T08:49:06Z","",0,false},
            {"","",480,true},
            {"2026-02-29T08:49:06Z","",480,true},
            {"2026-11-23T08:49:06+08:00","11/23 08:49",480,true},
            {"2026-11-23T08:49:06-05:30","11/23 22:19",480,true},
            {"2026-12-31T23:50:00-14:00","01/02 03:50",840,true},
            {"2026-11-23T08:49:06","",480,true},
            {"2026-11-23T08:49:06+14:15","",480,true},
            {"2026-11-23T08:49:96Z","",480,true},
        };
        for(unsigned i=0;i<sizeof(times)/sizeof(*times);i++){
            workflow_spark_created_at=times[i].utc;
            cb_utc_offset_known=times[i].known;cb_utc_offset_minutes=times[i].offset;
            cb_page_t sample={0};
            assert(xSemaphoreTake(cb_fs_lock,portMAX_DELAY)==pdTRUE);
            assert(cb_local_spark_list_frame_locked(expected,"example-0",&sample));
            memset(retained_ram,255,sizeof(retained_ram));
            cb_ui_ascii_text(retained_ram,times[i].local,40,268);
            cb_ui_ascii_text(retained_ram,"00:04",232,268);
            cb_ui_ascii_text(retained_ram,"01",456,268);
            for(unsigned y=268;y<294;y++)assert(!memcmp(expected+y*66+5,retained_ram+y*66+5,56));
            assert(cb_local_spark_frame_locked(expected,"example-0",NULL,NULL));
            cb_local_spark_t record;
            const char owner[65]={0};
            assert(cb_local_spark_find_locked(owner,"example-0",true,&record));
            assert(!strcmp(record.created_at,times[i].utc));
            xSemaphoreGive(cb_fs_lock);
            memset(retained_ram,255,sizeof(retained_ram));
            cb_ui_ascii_text(retained_ram,times[i].local,200,CB_SPARK_DETAIL_TIME);
            cb_ui_ascii_text(retained_ram,"00:04",200,CB_SPARK_DETAIL_AUDIO);
            for(unsigned dy=0;dy<26;dy++){
                assert(!memcmp(expected+(CB_SPARK_DETAIL_TIME+dy)*66+25,retained_ram+(CB_SPARK_DETAIL_TIME+dy)*66+25,22));
                assert(!memcmp(expected+(CB_SPARK_DETAIL_AUDIO+dy)*66+25,retained_ram+(CB_SPARK_DETAIL_AUDIO+dy)*66+25,10));
            }
        }
        workflow_spark_created_at=NULL;
        cb_utc_offset_known=true;cb_utc_offset_minutes=480;
        if(argc==4){
            FILE *title=fopen(argv[3],"rb");
            assert(title&&fread(workflow_spark_title,1,sizeof(workflow_spark_title),title)==sizeof(workflow_spark_title));
            assert(fgetc(title)==EOF&&!fclose(title));
            workflow_spark_title_loaded=true;
        }
        cb_page_t page={0};
        assert(xSemaphoreTake(cb_fs_lock,portMAX_DELAY)==pdTRUE);
        assert(cb_local_spark_list_frame_locked(expected,"example-0",&page));
        xSemaphoreGive(cb_fs_lock);
        assert(!strcmp(page.context.frame_id,"example-0"));
        if(workflow_spark_title_loaded){
            unsigned strengthened=0;
            for(unsigned y=0;y<CB_SPARK_TITLE_HEIGHT;y++){
                const uint8_t *source=workflow_spark_title+y*CB_SPARK_TITLE_ROW_BYTES;
                const uint8_t *out=expected+(172+y)*66+5;
                for(unsigned x=0;x<CB_SPARK_TITLE_ROW_BYTES*8;x++){
                    const unsigned bit=0x80u>>(x%8);
                    const bool white=(source[x/8]&bit)!=0;
                    const bool left=x==0||(source[(x-1)/8]&(0x80u>>((x-1)%8)));
                    const bool right=x+1==CB_SPARK_TITLE_ROW_BYTES*8||(source[(x+1)/8]&(0x80u>>((x+1)%8)));
                    const bool vertical=y&&y+1<CB_SPARK_TITLE_HEIGHT&&
                        !(workflow_spark_title[(y-1)*CB_SPARK_TITLE_ROW_BYTES+x/8]&bit)&&
                        (workflow_spark_title[(y+1)*CB_SPARK_TITLE_ROW_BYTES+x/8]&bit);
                    const bool grow=white&&((!left&&right)||vertical);
                    assert(((out[x/8]&bit)!=0)==(white&&!grow));
                    strengthened+=grow;
                }
            }
            assert(strengthened);
        }
        memset(retained_ram,255,sizeof(retained_ram));
        cb_ui_ascii_text(retained_ram,"01",456,268);
        cb_ui_ascii_text(retained_ram,"02",456,414);
        cb_ui_ascii_text(retained_ram,"03",456,560);
        cb_ui_ascii_text(retained_ram,"04",456,706);
        for(unsigned row=268;row<=706;row+=146)
            for(unsigned y=row;y<row+26;y++)
                assert(!memcmp(expected+y*66+57,retained_ram+y*66+57,4));
        cb_ui_ascii_text(retained_ram,"6",472,743);
        for(unsigned y=743;y<769;y++)
            assert(!memcmp(expected+y*66+51,retained_ram+y*66+51,10));
        memcpy(original,expected,sizeof(original));
        assert(xSemaphoreTake(cb_fs_lock,portMAX_DELAY)==pdTRUE);
        assert(cb_local_spark_list_frame_locked(expected,"example-3",&page));
        assert(!strcmp(page.context.frame_id,"example-3")&&expected[606*66+4]==0x0f);
        for(unsigned line=0;line<118;line++){
            original[(168+line)*66+4]=0xff;
            original[(606+line)*66+4]=0x0f;
        }
        assert(!memcmp(expected,original,sizeof(expected)));
        assert(cb_local_spark_list_frame_locked(expected,"example-5",&page));
        xSemaphoreGive(cb_fs_lock);
        assert(!strcmp(page.context.frame_id,"example-5")&&expected[606*66+4]==0x0f);
        memset(retained_ram,255,sizeof(retained_ram));
        cb_ui_ascii_text(retained_ram,"03",456,268);
        cb_ui_ascii_text(retained_ram,"04",456,414);
        cb_ui_ascii_text(retained_ram,"05",456,560);
        cb_ui_ascii_text(retained_ram,"06",456,706);
        for(unsigned row=268;row<=706;row+=146)
            for(unsigned y=row;y<row+26;y++)
                assert(!memcmp(expected+y*66+57,retained_ram+y*66+57,4));
        cb_ui_ascii_text(retained_ram,"6",472,743);
        for(unsigned y=743;y<769;y++)
            assert(!memcmp(expected+y*66+51,retained_ram+y*66+51,10));
        cb_status_bar_compact(expected,CB_CONNECTION_ONLINE,0,0);
        FILE *output=fopen(argv[2],"wb");
        assert(output&&fprintf(output,"P5\n528 792\n255\n")>0);
        for(size_t i=0;i<sizeof(expected);i++)for(unsigned bit=0;bit<8;bit++)
            fputc(expected[i]&(0x80u>>bit)?255:0,output);
        assert(!fclose(output));
        puts("PASS V3 Spark list raster with four numbered rows, a fixed total and selection-only changes within a page");
        return 0;
    }
#endif
    if(argc!=2)return 3;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!strcmp(argv[1],"workspace-latest-request")){
        cb_bundle.count=3;
        cb_display_requested=1;
        refresh_guard_t guard={.generation=activity_generation,.requested_page=1};
        assert(cb_display_page_pending()&&refresh_current(&guard));
        cb_display_requested=2;
        assert(cb_display_page_pending()&&!refresh_current(&guard)); /* Even before another activity tick. */
        standby_retained=true;
        assert(!cb_display_page_pending());
        wake_requested=true;
        assert(cb_display_page_pending());
        cb_display_requested=-1;
        assert(!cb_display_page_pending()&&refresh_current(&guard));
        /* A second input can already have incremented activity_generation by the
           time the display owns TF. Its new Spark target is published later. */
        guard.requested_page=CB_LOCAL_SPARK_LIST;
        guard.spark_id="first-row";
        cb_display_requested=CB_LOCAL_SPARK_LIST;
        strcpy(cb_local_spark_selection,"first-row");
        assert(refresh_current(&guard));
        strcpy(cb_local_spark_selection,"second-row");
        assert(!refresh_current(&guard));
        cb_display_requested=-1;
        assert(refresh_current(&guard));
        strcpy(cb_local_spark_selection,"first-row");
        cb_display_requested=CB_LOCAL_SPARK;
        assert(!refresh_current(&guard));
        guard.requested_page=CB_LOCAL_SPARK;
        assert(refresh_current(&guard));
        cb_display_requested=CB_LOCAL_SPARK_LIST;
        assert(!refresh_current(&guard));
        cb_display_requested=CB_BUILTIN_HOME;
        assert(!refresh_current(&guard));
        guard.requested_page=-1;guard.spark_id=NULL;
        assert(refresh_current(&guard)); /* A special card keeps its queued return. */
        puts("PASS V3 latest workspace and local Spark target owns the next refresh");
        return 0;
    }
    const char *v3_cases[]={"wake-clean","busy-recover","spi-recover-mounted","busy-stuck","activation-fail","recovery-replaced","wake-tf","wake-tf-hint","fault-key-retry","fault-key-retry-fail","wake-rec-status","wake-tf-long","wake-tf-expiry-key"};
    for(unsigned i=0;i<sizeof(v3_cases)/sizeof(*v3_cases);i++){
        if(!strcmp(argv[1],v3_cases[i]))v3_display_case=(enum v3_display_case)(i+1);
    }
    if(!strcmp(argv[1],"workspace-rotate")||!strcmp(argv[1],"workspace-rotate-retry")){
        v3_workspace_rotate=true;v3_workspace_rotate_retry=!strcmp(argv[1],"workspace-rotate-retry");
        test_case=THREAD_TEXT;
    }
    else if(v3_display_case){test_case=THREAD_TEXT;}
    else if(!strcmp(argv[1],"v3-home-reminder")){v3_home_reminder_test=true;test_case=HOME_IMAGE;}
    else if(!strcmp(argv[1],"v3-explore-recording")){v3_explore_recording_test=true;test_case=HOME_IMAGE;}
    else if(!strcmp(argv[1],"v3-home-dashboard")||!strcmp(argv[1],"v3-home-spark-detail")||
            !strcmp(argv[1],"v3-pocket-home")||!strcmp(argv[1],"v3-home-discovery")){
        v3_home_dashboard_test=true;test_case=HOME_IMAGE;
        v3_home_discovery_test=!strcmp(argv[1],"v3-home-discovery");
        v3_pocket_home=!strcmp(argv[1],"v3-pocket-home");
        v3_home_spark_detail_test=v3_pocket_home||!strcmp(argv[1],"v3-home-spark-detail");
        workflow_synced_spark=v3_home_spark_detail_test;
    }
    else if(!strcmp(argv[1],"home-cover")||!strcmp(argv[1],"home-cover-power-back")||
            !strcmp(argv[1],"home-cover-power-home")||!strcmp(argv[1],"home-cover-wake-rec")||
            !strcmp(argv[1],"home-cover-clock-budget")||!strcmp(argv[1],"home-cover-power-repaint")||
            !strcmp(argv[1],"home-cover-motion-wake")||
            !strcmp(argv[1],"home-cover-short-left")||!strcmp(argv[1],"home-cover-short-right")){
        v3_home_cover_test=true;
        v3_home_motion_wake=!strcmp(argv[1],"home-cover-motion-wake");
        v3_home_left_awake=!strcmp(argv[1],"home-cover-short-left");
        bool side_wake=!strcmp(argv[1],"home-cover-short-right");
        v3_home_repaint=side_wake||!strcmp(argv[1],"home-cover-power-repaint");
        if(side_wake)v3_home_wake_key="right";
        else if(v3_home_repaint||!strcmp(argv[1],"home-cover-power-back"))v3_home_wake_key="top-back";
        else if(!strcmp(argv[1],"home-cover-power-home"))v3_home_wake_key="top-home";
        v3_home_wake_rec=!strcmp(argv[1],"home-cover-wake-rec");
        v3_home_clock_budget=!strcmp(argv[1],"home-cover-clock-budget");test_case=HOME_IMAGE;
    }
    else if(!strncmp(argv[1],"home-save-",10)){
        v3_home_save_test=argv[1];test_case=HOME_IMAGE;
    }
    else if(!strcmp(argv[1],"home-image")){test_case=HOME_IMAGE;fake_network=CB_CONNECTION_ONLINE;}
    else if(!strcmp(argv[1],"first-ota-refresh")||!strcmp(argv[1],"first-ota-failure")){
        first_ota_refresh_test=true;
        test_case=strcmp(argv[1],"first-ota-refresh")?REFRESH_FAILURE:HOME_IMAGE;
    }else if(!strncmp(argv[1],"usb-",4)){
        usb_update_case=argv[1];test_case=strstr(usb_update_case,"failure")?REFRESH_FAILURE:HOME_IMAGE;
    }else
#endif
#ifdef CB_REJECTION_DISPLAY
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!strcmp(argv[1],"dictation-rejected-wake")){rejection_case=rejection_from_standby=true;test_case=HOME_IMAGE;}
    else
#endif
    if(!strcmp(argv[1],"dictation-rejected")){rejection_case=true;test_case=HOME_IMAGE;}
    else
#endif
    if(!strncmp(argv[1],"prepare-",8)){prepare_case=argv[1]+8;test_case=THREAD_TEXT;}
    else if(!strncmp(argv[1],"retain-",7)){retain_case=argv[1]+7;test_case=THREAD_TEXT;}
    else if(!strncmp(argv[1],"standby-",8)){
        wake_key=argv[1]+8;test_case=STANDBY_KEYS;network_sleep_test=!strcmp(wake_key,"network");
        if(!strcmp(wake_key,"home")){custom_cover=true;home_cover=true;wake_key="back";}
        if(!strcmp(wake_key,"cover")||!strcmp(wake_key,"broken-cover")){custom_cover=true;broken_cover=!strcmp(wake_key,"broken-cover");wake_key="back";}
        if(!strcmp(wake_key,"action"))test_case=STANDBY_ACTION;
        else if(!strcmp(wake_key,"race"))test_case=STANDBY_RACE;
        else if(!strcmp(wake_key,"record"))test_case=STANDBY_RECORD;
        else if(!strcmp(wake_key,"special")){test_case=STANDBY_SPECIAL;wake_key="back";}
        else if(!strcmp(wake_key,"failure"))test_case=STANDBY_FAILURE;
        else if(!strcmp(wake_key,"cleanup-race"))test_case=STANDBY_CLEANUP_RACE;
    }
    else if(!strcmp(argv[1],"stale-capture-failure")){stale_capture_failure=true;test_case=HOME_IMAGE;}
    else if(!strcmp(argv[1],"home-spark-wait")){home_spark=true;cb_storage_ready=cb_memory_ok=true;fake_network=CB_CONNECTION_WAITING;test_case=HOME_IMAGE;}
#ifdef CB_BOARD_V3_NON_TOUCH
    else if(!strcmp(argv[1],"action-capture-lock")){action_lock_test=ask_release=true;test_case=QUIET_RELEASE;}
    else if(!strcmp(argv[1],"recording-manual-lock")){
        home_spark=manual_lock_test=true;cb_storage_ready=cb_memory_ok=true;
        fake_network=CB_CONNECTION_WAITING;test_case=HOME_IMAGE;
    }
#endif
    else if(!strncmp(argv[1],"ai-late-",8)){ai_late_case=argv[1]+8;fake_network=!strcmp(ai_late_case,"receiver")?CB_CONNECTION_WAITING:CB_CONNECTION_UNCONFIGURED;test_case=HOME_IMAGE;}
    else if(!strcmp(argv[1],"online-return")){offline_return=receiver_wait_case=online_wait_case=true;fake_network=CB_CONNECTION_ONLINE;test_case=HOME_IMAGE;}
    else if(!strcmp(argv[1],"receiver-return")){offline_return=receiver_wait_case=true;fake_network=CB_CONNECTION_WAITING;test_case=HOME_IMAGE;}
    else if(!strcmp(argv[1],"offline-return-home")||!strcmp(argv[1],"offline-return-append")){
        offline_return=true;offline_append=!strcmp(argv[1],"offline-return-append");test_case=HOME_IMAGE;
    }
    else if(!strcmp(argv[1],"home-image"))test_case=HOME_IMAGE;
    else if(!strcmp(argv[1],"offline-home")){test_case=HOME_IMAGE;offline_home=true;}
    else if(!strcmp(argv[1],"thread-text")||!strcmp(argv[1],"legacy-tab-strip")){
        legacy_cache_header=!strcmp(argv[1],"legacy-tab-strip");test_case=THREAD_TEXT;
    }
    else if(!strcmp(argv[1],"local-notice"))test_case=LOCAL_NOTICE;
    else if(!strcmp(argv[1],"page-notice"))test_case=PAGE_NOTICE;
    else if(!strcmp(argv[1],"repeat-frame"))test_case=REPEAT_FRAME;
    else if(!strcmp(argv[1],"read-failure"))test_case=READ_FAILURE;
    else if(!strcmp(argv[1],"refresh-failure"))test_case=REFRESH_FAILURE;
    else if(!strcmp(argv[1],"offline-inspiration"))test_case=OFFLINE_INSPIRATION;
    else if(!strcmp(argv[1],"offline-thinking"))test_case=OFFLINE_THINKING;
    else if(!strcmp(argv[1],"offline-oc"))test_case=OFFLINE_OC;
    else if(!strcmp(argv[1],"gc-limit-du"))test_case=GC_LIMIT_DU;
    else if(!strcmp(argv[1],"gc-limit-unchanged"))test_case=GC_LIMIT_UNCHANGED;
    else if(!strcmp(argv[1],"total-limit-unchanged"))test_case=TOTAL_LIMIT_UNCHANGED;
    else if(!strcmp(argv[1],"gc-limit-gc"))test_case=GC_LIMIT_GC;
    else if(!strcmp(argv[1],"total-limit-du"))test_case=TOTAL_LIMIT_DU;
    else if(!strcmp(argv[1],"idle-restart"))test_case=IDLE_RESTART;
    else if(!strcmp(argv[1],"recording-restart"))test_case=RECORDING_RESTART;
    else if(!strcmp(argv[1],"warm-read-failure"))test_case=WARM_READ_FAILURE;
    else if(!strcmp(argv[1],"recording-feedback"))test_case=RECORDING_FEEDBACK;
    else if(!strcmp(argv[1],"saved-feedback"))test_case=SAVED_FEEDBACK;
    else if(!strcmp(argv[1],"action-notice"))test_case=PAGE_NOTICE;
    else if(!strcmp(argv[1],"navigation-hint"))test_case=NAVIGATION_HINT;
    else if(!strcmp(argv[1],"sparse-change"))test_case=SPARSE_CHANGE;
    else if(!strcmp(argv[1],"clock-idle"))test_case=CLOCK_IDLE;
    else if(!strcmp(argv[1],"quiet-release"))test_case=QUIET_RELEASE;
    else if(!strcmp(argv[1],"release-write")||!strcmp(argv[1],"action-release-write")){test_case=QUIET_RELEASE;release_write=true;ask_release=argv[1][0]=='a';}
    else if(!strcmp(argv[1],"action-feedback")){test_case=QUIET_RELEASE;ask_release=true;}
    else if(!strcmp(argv[1],"dictation-feedback")){test_case=QUIET_RELEASE;dictation_footer=true;}
    else if(!strcmp(argv[1],"save-during-release")){test_case=QUIET_RELEASE;save_write=true;}
    else return 3;
    /* These cases exercise an available transport, even when the server reply is delayed. */
    if(stale_capture_failure||test_case==QUIET_RELEASE||test_case==SAVED_FEEDBACK||test_case==STANDBY_SPECIAL||prepare_case||(retain_case&&!strcmp(retain_case,"preview")))
        fake_network=CB_CONNECTION_ONLINE;
    if(test_case==CLOCK_IDLE){cb_time_known=true;cb_unix_ms=1792368000000ULL;cb_utc_offset_known=true;cb_utc_offset_minutes=480;}
    cb_safe=true;make_logical_fixture(test_case==THREAD_TEXT||test_case==PAGE_NOTICE);
    if((retain_case||prepare_case||test_case==QUIET_RELEASE)&&getenv("CB_RETAINED_INPUT")){
        FILE *in=fopen(getenv("CB_RETAINED_INPUT"),"rb");assert(in);
        assert(fread(canonical,1,sizeof(canonical),in)==sizeof(canonical)&&fgetc(in)==EOF);fclose(in);
        cb_storage_ready=cb_memory_ok=true;fake_network=CB_CONNECTION_ONLINE;
    }
    memcpy(live_pixels,canonical,sizeof(live_pixels));live_pixels[200*66+10]^=1;
    if(prepare_case&&getenv("CB_PREPARE_INPUT")){
        FILE *in=fopen(getenv("CB_PREPARE_INPUT"),"rb");assert(in);
        assert(fread(live_pixels,1,sizeof(live_pixels),in)==sizeof(live_pixels)&&fgetc(in)==EOF);fclose(in);
    }
    if(stale_capture_failure&&getenv("CB_STALE_INPUT")){
        FILE *in=fopen(getenv("CB_STALE_INPUT"),"rb");assert(in);
        assert(fread(canonical,1,sizeof(canonical),in)==sizeof(canonical)&&fgetc(in)==EOF);fclose(in);
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(v3_workspace_rotate&&getenv("CB_ORIENTATION_INPUT")){
        FILE *file=fopen(getenv("CB_ORIENTATION_INPUT"),"rb");
        assert(file&&fread(canonical,1,sizeof(canonical),file)==sizeof(canonical)&&fgetc(file)==EOF);
        assert(!fclose(file));
    }
#endif
    memcpy(original,canonical,sizeof(original));memcpy(expected,canonical,sizeof(expected));
    cb_bundle.count=1;strcpy(cb_bundle.revision,"stable-revision");strcpy(cb_bundle.pages[0].id,"stable-frame");
    cb_bundle.pages[0].page=test_case==HOME_IMAGE?CB_HOME:CB_THINKING;
    cb_bundle.pages[0].detail=2;strcpy(cb_bundle.pages[0].context.kind,"reply");
    strcpy(cb_bundle.pages[0].context.thread_id,"frozen-thread");strcpy(cb_bundle.pages[0].context.frame_id,"stable-frame");
    if(offline_return){
        cb_bundle.pages[0].page=offline_append?CB_INSPIRATION:CB_HOME;
        cb_bundle.pages[0].detail=offline_append?2:-1;
        if(offline_append)strcpy(cb_bundle.pages[0].thread_id,"frozen-thread");
    }
    if(test_case==STANDBY_ACTION||retain_case||prepare_case){cb_bundle.pages[0].detail=0;strcpy(cb_bundle.pages[0].thread_id,"frozen-thread");}
    if(test_case==STANDBY_KEYS&&!strcmp(wake_key,"power")){strcpy(cb_bundle.home_id,"stable-frame");}
    if(custom_cover){cb_bundle.count=2;cb_bundle.pages[1]=(cb_page_t){.id="hidden-cover",.page=CB_HOME,.detail=-1,.appearance=CB_THEME_CLOCK|CB_THEME_PERCENT|CB_THEME_COVER};}
    if(home_cover)cb_bundle.pages[1].appearance&=~CB_THEME_COVER;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(v3_workspace_rotate){
        cb_bundle.count=3;
        cb_bundle.pages[0].page=CB_AI;
        cb_bundle.pages[1]=cb_bundle.pages[2]=cb_bundle.pages[0];
        cb_bundle.pages[1].page=CB_THINKING;
        cb_bundle.pages[2].page=CB_OC;
        strcpy(cb_bundle.pages[1].id,"stable-action");
        strcpy(cb_bundle.pages[2].id,"stable-oc");
    }
#endif
    cb_display_requested=0;cb_selected=0;
    if(test_case==LOCAL_NOTICE||test_case==PAGE_NOTICE){
        strcpy(cb_notice,!strcmp(argv[1],"action-notice")?"ACTION WAIT":"OUTBOX FULL");
        if(test_case==LOCAL_NOTICE){cb_bundle.count=0;cb_display_requested=CB_BUILTIN_HOME;cb_record_ui_native_home(expected,0,&cb_bundle);}
        cb_feedback_frame(expected,cb_notice);
    }
    bool offline=test_case==OFFLINE_INSPIRATION||test_case==OFFLINE_THINKING||test_case==OFFLINE_OC;
    if(offline){
        cb_bundle.count=0;cb_display_requested=test_case==OFFLINE_OC?CB_BUILTIN_OC:test_case==OFFLINE_INSPIRATION?CB_BUILTIN_INSPIRATION:CB_BUILTIN_THINKING;
        cb_selected=cb_display_requested;cb_builtin_frame(expected,cb_builtin_kind(cb_selected),(cb_connection_view_t){.pending=4});
    }
#ifdef CB_REAL_READER
    cb_books_init_locked();cb_bundle.pages[0].page=CB_HOME;cb_bundle.pages[0].detail=-1;
#ifdef CB_BOARD_V3_NON_TOUCH
     reader_review=getenv("CB_READER_REVIEW");
#ifdef CB_TEST_LOCKS
     reader_back_case=getenv("CB_READER_BACK_CASE");
     reader_shelf_race=getenv("CB_READER_SHELF_RACE")!=NULL;
     reader_shelf_loading=getenv("CB_READER_SHELF_LOADING")!=NULL;
#endif
     if(!reader_review)fake_network=CB_CONNECTION_WAITING;
#endif
    if(offline_home){cb_bundle.count=0;cb_selected=CB_BUILTIN_HOME;cb_display_requested=CB_BUILTIN_HOME;cb_storage_ready=true;cb_memory_ok=true;}
#endif
    cb_connection_frame(expected,(cb_connection_view_t){.state=fake_network,.pending=4});
#ifdef CB_BOARD_V3_NON_TOUCH
    if(v3_home_cover_test){
        strcpy(cb_bundle.pages[0].id,"v2-home");
        strcpy(cb_bundle.home_id,"v2-home");
        cb_bundle.pages[0].detail=-1;cb_storage_ready=cb_memory_ok=true;
    }
    if(v3_home_dashboard_test){
#ifndef CB_REAL_READER
        workflow_home_book_paint=home_sample_book;
#endif
        cb_storage_ready=cb_memory_ok=true;
        cb_selected=cb_display_requested=CB_BUILTIN_HOME;
        strcpy(cb_bundle.revision,"home-fixture");cb_bundle.count=7;
        cb_bundle.pages[1]=(cb_page_t){.id="done-list",.thread_id="done",.page=CB_THINKING,.detail=-1,.appearance=CB_TASK_COMPLETED};
        cb_bundle.pages[2]=(cb_page_t){.id="done-detail",.thread_id="done",.page=CB_THINKING,.detail=0,.appearance=CB_TASK_COMPLETED};
        cb_bundle.pages[3]=(cb_page_t){.id="todo-list",.thread_id="todo",.page=CB_THINKING,.detail=-1};
        cb_bundle.pages[4]=(cb_page_t){.id="todo-detail",.thread_id="todo",.page=CB_THINKING,.detail=0};
        cb_bundle.pages[5]=(cb_page_t){.id="ai-list",.thread_id="ai",.page=CB_AI,.detail=-1};
        cb_bundle.pages[6]=(cb_page_t){.id="ai-detail",.thread_id="ai",.page=CB_AI,.detail=0};
        if(v3_home_discovery_test){
            home_selection=CB_HOME_SLOT_READING;
            cb_bundle.count=11;
            cb_bundle.pages[7]=(cb_page_t){.id="home-zhihu-0",.page=CB_HOME,.detail=-1};
            cb_bundle.pages[8]=(cb_page_t){.id="home-zhihu-1",.page=CB_HOME,.detail=-1};
            cb_bundle.pages[9]=(cb_page_t){.id="ks-question",.thread_id="question",.page=CB_INSPIRATION,.detail=-1};
            cb_bundle.pages[10]=(cb_page_t){.id="ks-question-detail",.thread_id="question",.page=CB_INSPIRATION,.detail=0};
        }
        fake_network=CB_CONNECTION_ONLINE;
        cb_time_known=cb_utc_offset_known=true;
        cb_unix_ms=1796136180000;cb_sync_ms=clock_ms;cb_utc_offset_minutes=480;
    }
    if(v3_explore_recording_test){
        cb_storage_ready=cb_memory_ok=true;
        cb_workspace_layout_set(CB_SECTIONS_CACHE|0x3721u);
        cb_selected=cb_display_requested=CB_BUILTIN_EXPLORE;
    }
    if(v3_home_reminder_test){
        cb_bundle.count=0;cb_storage_ready=cb_memory_ok=true;
        cb_selected=cb_display_requested=CB_BUILTIN_HOME;
    }
    if(v3_home_save_test){
        cb_bundle.count=0;cb_storage_ready=cb_memory_ok=true;
        cb_selected=CB_BUILTIN_HOME;
        if(!strncmp(v3_home_save_test,"home-save-sparks",16))cb_selected=CB_BUILTIN_INSPIRATION;
        if(!strcmp(v3_home_save_test,"home-save-sparks-local")){
            cb_selected=CB_LOCAL_SPARK;
            strcpy(cb_local_spark_selection,"older-spark");
        }
        cb_display_requested=cb_selected;
    }
    assert(!cb_display_first_refresh_confirmed());
#endif
    void *cold_boot=NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(first_ota_refresh_test)cold_boot=(void *)(uintptr_t)1;
#endif
    if(!setjmp(finished))cb_display_task(cold_boot);
    assert(!cb_display_busy);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(v3_home_cover_test){
        cb_display_off();free(baseline);free(frame);free(canvas);
        puts("PASS V3 Home cover: local time, minute paint, offline Home without QR, retained ink, explicit theme");return 0;
    }
    if(v3_home_dashboard_test){cb_display_off();free(baseline);free(frame);free(canvas);free(orientation_source);return 0;}
    if(v3_explore_recording_test){cb_display_off();free(baseline);free(frame);free(canvas);return 0;}
    if(v3_home_reminder_test){
        cb_display_off();free(baseline);free(frame);free(canvas);
        puts("PASS V3 Home reminder rotates at 30 minutes in automatic standby, skips duplicate ink, and leaves the manual cover intact");
        return 0;
    }
    if(v3_home_save_test){
        cb_display_off();free(baseline);free(frame);free(canvas);
        printf("PASS V3 Home save: %s\n",v3_home_save_test);return 0;
    }
    if(v3_workspace_rotate||v3_display_case||first_ota_refresh_test||usb_update_case){
        cb_display_off();free(baseline);free(frame);free(canvas);
        printf("PASS V3 display adapter and driver: %s\n",argv[1]);return 0;
    }
    if(!strcmp(argv[1],"home-image")||!strcmp(argv[1],"thread-text"))assert(cb_display_first_refresh_confirmed());
    if(test_case==REPEAT_FRAME||test_case==READ_FAILURE||test_case==REFRESH_FAILURE)assert(!cb_display_first_refresh_confirmed());
#endif
#ifdef CB_REJECTION_DISPLAY
    if(rejection_case){cb_display_off();free(baseline);free(frame);free(canvas);puts("PASS actual dictation admission/display: idle picker and old record card cannot cover refusal; no capture/start cue, error-only feedback and controller RAM pixels verified");return 0;}
#endif
    if(home_spark){cb_display_off();free(baseline);free(frame);free(canvas);puts("PASS Home REC: own Spark during recording, release, receiver delay, automatic idle and late transcript");return 0;}
    if(ai_late_case){cb_display_off();free(baseline);free(frame);free(canvas);printf("PASS AI stays on question until answer or explicit exit: %s; exact receipt, retained idle and controller pixels verified\n",ai_late_case);return 0;}
    if(offline_return){
        if(test_case==OFFLINE_OC){assert(cb_displayed.page==CB_OC&&cb_display_oc_shown_locked());cb_display_requested=CB_BUILTIN_HOME;assert(!cb_display_oc_shown_locked());}
    if(test_case==THREAD_TEXT){
        uint8_t snapshot[CB_FRAME_BYTES];cb_page_t source=cb_displayed;
        assert(cb_display_copy_handoff_locked(snapshot,&source,cb_display_revision));
        assert(!memcmp(snapshot+98*66,canonical+98*66,694*66));
        strcpy(source.thread_id,"different-note");assert(!cb_display_copy_handoff_locked(snapshot,&source,cb_display_revision));
        source=cb_displayed;assert(!cb_display_copy_handoff_locked(snapshot,&source,"different-revision"));
        cb_display_busy=true;assert(!cb_display_copy_handoff_locked(snapshot,&source,cb_display_revision));cb_display_busy=false;
        standby_notice=true;assert(!cb_display_copy_handoff_locked(snapshot,&source,cb_display_revision));standby_notice=false;
    }
    cb_display_off();free(baseline);free(frame);free(canvas);
        puts("PASS offline recording: saved notice is visible for 2 seconds and restores the original page pixels");return 0;
    }
    if(stale_capture_failure){cb_record_active=false;cb_display_off();free(baseline);free(frame);free(canvas);puts("PASS new Home REC clears previous capture failure before text");return 0;}
    if(prepare_case){cb_record_active=false;cb_display_off();free(baseline);free(frame);free(canvas);printf("PASS REC preparation: %s; actual driver commands, retained ink, first text and receipts checked\n",prepare_case);return 0;}
    if(retain_case){cb_display_off();free(baseline);free(frame);free(canvas);printf("PASS automatic retained ink: %s; actual controller RAM, receipts and frozen context verified\n",retain_case);return 0;}
    if(network_sleep_test){assert(!powered&&standby_asleep);puts("PASS standby: Wi-Fi connect/disconnect updates actual panel RAM then returns to rail-off without navigation");return 0;}
#ifdef CB_REAL_READER
    assert(!fault&&cb_safe&&!error_indications&&opened==0);
    if(offline_home){assert(reads==0);puts("PASS offline startup: no Wi-Fi configuration, no desktop cache, local home -> Action shelf -> bundled book -> Back; real decoder/display/driver");}
    if(test_case==OFFLINE_OC){
        assert(cb_displayed.page==CB_OC&&cb_display_oc_shown_locked());
        cb_display_requested=cb_selected;cb_display_busy=true;assert(cb_display_oc_shown_locked());
        cb_display_requested=CB_BUILTIN_HOME;assert(!cb_display_oc_shown_locked());
        cb_display_busy=false;
    }
    cb_display_off();free(baseline);free(frame);free(canvas);
    puts(getenv("CB_READER_FAIL_DECODE")?"PASS real reader display: injected decode failure shows independent error, no shown-book receipt, Back to shelf":"PASS real key/navigation/books/tinfl/display/driver: Home, independent shelf, book, shown receipt, Back");return 0;
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
    if(action_lock_test){
        assert(!fault&&!error_indications);
        cb_display_off();free(baseline);free(frame);free(canvas);
        puts("PASS V3 Action capture lock: upper/lower key cues reach controller RAM and clear on save");return 0;
    }
#endif
    if(test_case==QUIET_RELEASE){
        if(save_write)assert(save_injected);
        assert(reads==1&&refreshes==(release_write?4u:5u)+(ask_release?2u:0u)&&!fault&&!cb_display_valid&&!cb_display_context_valid&&!error_indications&&cb_display_requested==-1);
        assert(!memcmp(original,canonical,sizeof(original)));cb_display_off();free(baseline);free(frame);free(canvas);
        puts(dictation_footer?"PASS production dictation display: actual recording footer pixels reach controller RAM, single stop clears tools view and erases footer before 1500ms":"PASS real recording release: footer erased before 1500ms; AI labels follow durable delivery stages, ordinary note success and elapsed seconds add no refresh");return 0;
    }
    if(test_case==STANDBY_ACTION){assert(cb_test_handoffs==1&&!cb_management_active());}
    else if(test_case==STANDBY_RECORD)assert(cb_display_requested==0); /* deferred return page */
    else assert(cb_display_requested==-1);
    assert(!memcmp(original,canonical,sizeof(original))); /* cached transport/hash bytes never change */
    if(test_case==READ_FAILURE||test_case==REFRESH_FAILURE||test_case==WARM_READ_FAILURE||test_case==STANDBY_FAILURE){
        assert(fault&&!cb_display_valid&&!cb_display_context_valid&&!powered&&!spi&&!bus_ready&&error_indications==1);
#ifdef CB_BOARD_V3_NON_TOUCH
        assert(!strcmp(reported_error,"EPD update failed; screen unconfirmed"));
#else
        assert(!strcmp(reported_error,"EPD update failed; screen unconfirmed until reboot"));
#endif
        if(test_case==STANDBY_FAILURE){diagnostics("failed",false,"none",last_changed_bytes,1);assert(refreshes==3);}
        else if(test_case==WARM_READ_FAILURE){diagnostics("failed",false,"none",-1,0);assert(refreshes==3&&rail_on==1);}
        else diagnostics("failed",true,"boot",-1,test_case==REFRESH_FAILURE?1:0);
    }else{
        compare_physical_pixels();assert(!fault&&cb_safe&&!reported_error[0]&&error_indications==0);
        if(test_case>=STANDBY_KEYS){
            assert(opened==0);
            if(test_case==STANDBY_RACE){assert(refreshes==5&&rail_on==1&&device_removed==0);}
            else {assert(refreshes==(test_case==STANDBY_SPECIAL?6u:5u)&&rail_on==2&&device_removed==1);}
        }
        else if(test_case==CLOCK_IDLE){assert(refreshes==5&&rail_on==2&&device_removed==1);diagnostics("gc",true,"idle",-1,1);}
        else if(test_case>=RECORDING_FEEDBACK){
            assert(refreshes==4&&rail_on==1&&rail_off==first_rail_off&&device_removed==0);
            assert(last_activation_attempts==1&&!last_cold_start&&!strcmp(last_mode,"du"));
        }else if(test_case==GC_LIMIT_DU){
            assert(refreshes==4&&driver.activations==7&&driver.full_activations==6&&rail_on==1&&rail_off==first_rail_off&&device_removed==0);
            assert(ram_bytes<CB_FRAME_BYTES);
            diagnostics("du",false,"none",1,1);
        }else if(test_case==GC_LIMIT_UNCHANGED||test_case==TOTAL_LIMIT_UNCHANGED){
            assert(refreshes==3&&driver.activations==(test_case==GC_LIMIT_UNCHANGED?6u:24u)&&rail_on==1&&rail_off==first_rail_off&&device_removed==0);
            diagnostics("unchanged",false,"none",0,0);
        }else if(test_case==GC_LIMIT_GC||test_case==TOTAL_LIMIT_DU){
            assert(refreshes==4&&rail_on==1&&device_removed==0&&!last_cold_start&&last_activation_attempts==1);
            assert(driver.activations==(test_case==GC_LIMIT_GC?7u:25u));
            diagnostics(test_case==GC_LIMIT_GC?"gc":"du",false,"none",test_case==GC_LIMIT_GC?CB_FRAME_BYTES/4+1:1,1);
        }else if(test_case==IDLE_RESTART||test_case==RECORDING_RESTART){
            assert(refreshes==(test_case==IDLE_RESTART?4u:6u)&&driver.activations==(test_case==IDLE_RESTART?1u:3u)&&driver.full_activations==(test_case==IDLE_RESTART?1u:3u)&&rail_on==2&&rail_off>first_rail_off&&device_removed==1);
            diagnostics("gc",true,test_case==IDLE_RESTART?"idle":"recording",-1,test_case==IDLE_RESTART?1:3);
        }else{
            assert(refreshes==3&&driver.activations==3);
            diagnostics(test_case==REPEAT_FRAME?"unchanged":"gc",test_case!=REPEAT_FRAME,test_case==REPEAT_FRAME?"none":"boot",test_case==REPEAT_FRAME?0:-1,test_case==REPEAT_FRAME?0:3);
        }
        if(test_case==RECORDING_FEEDBACK||test_case==SAVED_FEEDBACK||test_case==STANDBY_RECORD){assert(reads==1&&!cb_display_valid&&!cb_display_context_valid);}
        else if(test_case==LOCAL_NOTICE||offline){assert(reads==0&&!cb_display_valid&&!cb_display_context_valid&&!cb_displayed.context.thread_id[0]&&!cb_displayed.id[0]);}
        else{
            assert(cb_display_context_valid);
            assert(cb_display_valid==(test_case!=PAGE_NOTICE&&test_case!=NAVIGATION_HINT&&!(test_case==STANDBY_KEYS&&(!strcmp(wake_key,"left")||!strcmp(wake_key,"right")))));
            assert(!strcmp(cb_displayed.id,"stable-frame")&&!strcmp(cb_display_revision,"stable-revision"));
            assert(!strcmp(cb_displayed.context.thread_id,"frozen-thread"));
        }
        if(test_case>=STANDBY_KEYS){assert(reads>=1&&reads<=(custom_cover?3u:2u));}
        else if(test_case==RECORDING_FEEDBACK||test_case==SAVED_FEEDBACK){assert(reads==1&&first_refreshes==3);}
        else if(test_case==REPEAT_FRAME||test_case>=GC_LIMIT_DU){assert(reads==2&&first_refreshes==3);}
        else if(test_case!=LOCAL_NOTICE&&!offline)assert(reads==1);
    }
    if(test_case==OFFLINE_OC){assert(cb_displayed.page==CB_OC&&cb_display_oc_shown_locked());cb_display_requested=CB_BUILTIN_HOME;assert(!cb_display_oc_shown_locked());}
    cb_display_off();free(baseline);free(frame);free(canvas);
    printf("PASS real display adapter/driver orientation: %s\n",argv[1]);return 0;
}

int spi_device_acquire_bus(spi_device_handle_t handle,uint32_t timeout){(void)handle;(void)timeout;return ESP_OK;}
void spi_device_release_bus(spi_device_handle_t handle){(void)handle;}

#ifdef CB_REAL_READER
#ifdef CB_BOARD_V3_NON_TOUCH
static bool reader_panel_ink(const uint8_t *pixels,cb_orientation_t orientation,unsigned x,unsigned y){
 unsigned ram_x=orientation==CB_ORIENTATION_RIGHT?x:791-x;
 unsigned ram_y=orientation==CB_ORIENTATION_RIGHT?527-y:y;
 return !(pixels[ram_y*99+ram_x/8]&(0x80u>>(ram_x%8)));
}

static unsigned reader_panel_ink_count(cb_orientation_t orientation,unsigned left,unsigned top,
                                       unsigned right,unsigned bottom){
 unsigned count=0;
 for(unsigned y=top;y<bottom;y++)for(unsigned x=left;x<right;x++)
  count+=reader_panel_ink(ram,orientation,x,y);
 return count;
}

static void reader_assert_page(unsigned index,cb_orientation_t orientation,bool fullscreen){
 assert(cb_displayed.detail==(int)index&&shown_orientation==orientation&&
        cb_books_fullscreen()==fullscreen&&cb_display_requested==-1);
 cb_record_extra_t held={0};cb_books_context_locked(&held);
 assert(held.book_page==index&&!strcmp(held.book_id,"continue_novel")&&
        !strcmp(held.book_version,cb_display_revision));
}

static bool reader_portrait_footer_ink(void){
 for(unsigned y=700;y<792;y++)for(unsigned x=0;x<528;x++){
    const unsigned ram_x=791-y;
    if(!(ram[(527-x)*99+ram_x/8]&(0x80u>>(ram_x%8))))return true;
 }
 return false;
}

static void reader_immersive_steps(void){
 static unsigned stage,idle_passes;
 switch(stage){
 case 0:
    reader_assert_page(1,CB_ORIENTATION_PORTRAIT,false);
    clock_ms+=4000;
    cb_key("right",false);
    break;
 case 1:
    reader_assert_page(2,CB_ORIENTATION_PORTRAIT,false);
    assert(reader_portrait_footer_ink());
    memcpy(retained_ram,ram,sizeof(ram));
    clock_ms+=4100;
    break;
 case 2:
    if(!cb_books_fullscreen()||reader_portrait_footer_ink()){
        assert(++idle_passes<6);
        return;
    }
    reader_assert_page(2,CB_ORIENTATION_PORTRAIT,true);
    assert(memcmp(retained_ram,ram,sizeof(ram)));
    retained_preview("v3-reader-immersive-auto");
    cb_key("right",false);
    break;
 case 3:
    reader_assert_page(3,CB_ORIENTATION_PORTRAIT,true);
    assert(!reader_portrait_footer_ink());
    cb_key("left",false);
    break;
 case 4:
    reader_assert_page(2,CB_ORIENTATION_PORTRAIT,true);
    assert(!reader_portrait_footer_ink());
    cb_key("action",false);
    break;
 case 5:
    assert(!strcmp(cb_displayed.id,"reading_menu")&&!cb_books_fullscreen());
    cb_key("top-back",false);
    break;
 case 6:
    reader_assert_page(2,CB_ORIENTATION_PORTRAIT,false);
    assert(reader_portrait_footer_ink()&&!memcmp(retained_ram,ram,sizeof(ram)));
    clock_ms+=8100;
    idle_passes=0;
    break;
 case 7: {
    if(!cb_books_fullscreen()||reader_portrait_footer_ink()){
        assert(++idle_passes<6);
        return;
    }
    reader_assert_page(2,CB_ORIENTATION_PORTRAIT,true);
    cb_record_extra_t anchor={0};
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_books_immersive_input_locked(); /* The physical REC press, before recording admission. */
    cb_books_frozen_context_locked(&anchor,NULL);
    xSemaphoreGive(cb_lock);
    assert(!cb_books_fullscreen()&&anchor.book_page==2&&!strcmp(anchor.book_id,"continue_novel")&&
           !strcmp(anchor.book_version,cb_display_revision));
    idle_passes=0;
    break;
 }
 case 8:
    if(!reader_portrait_footer_ink()){
        assert(++idle_passes<6);
        clock_ms+=100;
        return;
    }
    reader_assert_page(2,CB_ORIENTATION_PORTRAIT,false);
    clock_ms+=8100;
    idle_passes=0;
    break;
 case 9:
    if(!cb_books_fullscreen()||reader_portrait_footer_ink()){
        assert(++idle_passes<6);
        return;
    }
    reader_assert_page(2,CB_ORIENTATION_PORTRAIT,true);
    cb_key("top-back",false);
    break;
 default:
    assert(!strcmp(cb_displayed.id,"shelf_continue_novel")&&!cb_books_fullscreen());
    puts("PASS V3 reader enters immersive reading across page turns, exits on Action, REC or Back, and preserves the confirmed REC anchor");
    longjmp(finished,1);
 }
 stage++;
}

static bool reader_fallback_ink(const uint8_t *pixels,cb_orientation_t orientation,unsigned x,unsigned y){
 if(orientation==CB_ORIENTATION_RIGHT)return cb_landscape_portrait_ink(pixels,y,791-x);
 return cb_landscape_portrait_ink(pixels,527-y,x);
}

static void reader_assert_landscape_fallback(bool fullscreen){
 const unsigned body_top=fullscreen?110:50,body_middle=fullscreen?430:330;
 const unsigned body_end=fullscreen?792:634;
 static uint8_t rotated_left[CB_FRAME_BYTES];
 memset(expected,255,CB_FRAME_BYTES);
 for(unsigned y=body_top;y<body_top+20;y++)memset(expected+y*66+6,0,52);
 for(unsigned y=body_middle;y<body_middle+20;y++)memset(expected+y*66+6,0,52);
 for(unsigned y=body_end-28;y<body_end;y++)memset(expected+y*66+6,0,16);
 expected[(body_end-1)*66+65]&=0xfe; /* Last source pixel in both axes. */
 expected[(fullscreen?108:42)*66+1]=0;
 if(!fullscreen){
  expected[650*66+44]=0; /* Right-aligned page count. */
  expected[690*66+6]=0; /* Book name, distinct from chapter. */
  expected[690*66+43]=0;
  expected[760*66+5]=0; /* Device status below the reading footer. */
 }
 cb_landscape_content(retained_ram,expected,CB_ORIENTATION_RIGHT,true,true,fullscreen,false);
 cb_landscape_content(rotated_left,expected,CB_ORIENTATION_LEFT,true,true,fullscreen,false);
 unsigned bands=0,last_row=0;
 bool previous=false;
 for(unsigned y=20;y<(fullscreen?525:444);y++){
  bool ink=reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,56,y);
  if(ink&&!previous)bands++;
  if(ink)last_row=y;
  previous=ink;
  assert(!reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,394,y));
 }
 /* Includes the narrow last row even at the final source scan line. */
 assert(bands==3&&last_row>390);
 bool edge_ink=false;
 for(unsigned x=320;x<394;x++)edge_ink|=reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,x,last_row);
 assert(edge_ink);
 assert(reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,10,26));
 if(!fullscreen){
  assert(reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,632,449));
  assert(reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,32,454));
  assert(reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,408,454));
  assert(reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,24,501));
 }
 for(unsigned y=0;y<528;y++)for(unsigned x=0;x<792;x++)
  assert(reader_fallback_ink(retained_ram,CB_ORIENTATION_RIGHT,x,y)==
         reader_fallback_ink(rotated_left,CB_ORIENTATION_LEFT,x,y));
}
#endif

static void reader_display_steps(void){
 if(loops==1)return;
 if(loops==2){
  assert(cb_displayed.page==CB_HOME);
  if(offline_home){
   assert(reads==0&&cb_bundle.count==0&&cb_network_connection_state()==CB_CONNECTION_UNCONFIGURED);
   assert(!cb_display_busy&&!fault&&cb_display_home_shown_locked()&&!cb_displayed.id[0]);
   retained_preview("v2-native-home");
   cb_key("action",false);assert(cb_selected==CB_BUILTIN_INSPIRATION);
   cb_key("home",false);assert(cb_selected==CB_BUILTIN_HOME);
  }
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_TEST_LOCKS)
  if(reader_shelf_loading)reader_fs_busy=true;
#endif
  cb_key("left",true);assert(cb_selected==CB_READING);return;
 }
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_TEST_LOCKS)
 if(reader_shelf_loading){
  static unsigned loading_refreshes;
  if(loops==3){
   assert(!strcmp(cb_displayed.id,"reading_shelf_loading")&&reader_fs_busy&&!reader_fs_locked);
   assert(cb_books_shelf_refresh_pending_locked()&&cb_display_requested==-1);
   loading_refreshes=refreshes;
   cb_key("action",false);
   assert(!cb_books_reading_text()&&cb_display_requested==-1);
  }else if(loops==4){
   assert(!strcmp(cb_displayed.id,"reading_shelf_loading")&&refreshes==loading_refreshes);
   reader_fs_busy=false;
  }else if(loops==5){
   assert(!strcmp(cb_displayed.id,"shelf_continue_novel")&&!cb_books_shelf_refresh_pending_locked());
   reader_fs_busy=true;
   cb_key("top-back",false);
   assert(cb_display_requested==CB_BUILTIN_HOME&&!reader_fs_locked);
  }else{
   assert(loops==6&&cb_display_home_shown_locked()&&reader_fs_busy&&!reader_fs_locked&&!reader_fs_waits);
   puts("PASS V3 shows a single loading frame without the filesystem, publishes the shelf later and returns Home while storage is busy");
   longjmp(finished,1);
  }
  return;
 }
 if(reader_shelf_race){
  if(loops==3){
   assert(!strcmp(cb_displayed.id,"shelf_continue_novel"));
   reader_fs_busy=true;
   cb_key("right",false);cb_key("left",false);cb_key("right",false);
   cb_key("action",false);
   assert(!cb_books_reading_text()&&!reader_fs_locked&&cb_display_requested==CB_READING);
   reader_fs_busy=false;
  }else if(loops==4){
   assert(!strcmp(cb_displayed.id,"shelf_host_extra"));
   cb_books_shelf_changed();cb_key("action",false);
   assert(!cb_books_reading_text()&&cb_display_requested==CB_READING);
  }else if(loops==5){
   assert(!strcmp(cb_displayed.id,"shelf_host_extra"));
   cb_key("left",false);cb_key("action",false);
   assert(!cb_books_reading_text()&&cb_display_requested==CB_READING);
  }else if(loops==6){
   assert(!strcmp(cb_displayed.id,"shelf_continue_novel"));
   cb_key("action",false);assert(cb_books_reading_text());
  }else if(loops==7){
   assert(!strcmp(cb_displayed.id,"book_continue_novel_0"));
   cb_lock=&reader_state_token;cb_hw_lock=&reader_hw_token;
   reader_fs_busy=true;
   cb_key("left",false);cb_key("right",false);cb_key("right",false);cb_key("right",false);cb_key("left",false);
   assert(cb_books_reading_text()&&!reader_fs_locked&&cb_display_requested==CB_READING);
   reader_fs_handoff=true;
  }else if(loops==8){
   assert(!strcmp(cb_displayed.id,"book_continue_novel_2")&&reader_fs_waits==1);
   reader_fs_busy=true; /* No explicit request needs storage this time. */
  }else if(loops==9){
   assert(!strcmp(cb_displayed.id,"book_continue_novel_2")&&reader_fs_waits==1);
    cb_key("left",false);
    assert(cb_display_requested==CB_READING);
    reader_fs_timeout=true;
   }else if(loops==10){
    assert(cb_display_requested==CB_READING&&reader_fs_timeouts==1);
    clock_ms+=120001;
   }else if(loops==11){
    assert(!strcmp(cb_displayed.id,"book_continue_novel_2")&&reader_fs_timeouts==2);
    assert(cb_display_requested==CB_READING&&!standby_retained);
    reader_fs_timeout=false;reader_fs_handoff=true;
   }else if(loops==12){
    assert(!strcmp(cb_displayed.id,"book_continue_novel_1")&&reader_fs_waits==2);
    assert(cb_display_requested==-1);
   }else if(loops==13){
    assert(standby_retained);
    cb_display_requested=CB_READING; /* A background repaint of the same page. */
   }else if(loops==14){
    assert(standby_retained&&cb_display_requested==CB_READING);
    assert(!strcmp(cb_displayed.id,"book_continue_novel_1"));
   cb_key("home",false);
   assert(cb_display_requested==CB_BUILTIN_HOME);
   reader_fs_busy=reader_fs_handoff=true;
  }else{
    assert(loops==15&&cb_display_home_shown_locked()&&reader_fs_waits==3);
   assert(!reader_fs_locked&&!reader_state_depth&&!reader_hw_depth);
    puts("PASS V3 pending turns replay after the idle threshold; a background repaint leaves retained ink alone");
   longjmp(finished,1);
  }
  return;
 }
#endif
 if(loops==3){
  extern bool reader_fail_decode;reader_fail_decode=getenv("CB_READER_FAIL_DECODE")!=NULL;
  assert(!strncmp(cb_displayed.id,"shelf_",6));
  retained_preview("v2-reading-shelf");
  cJSON *d=cJSON_CreateObject();cb_books_diagnostics(d);assert(cJSON_GetObjectItemCaseSensitive(d,"readerShownSequence")->valueint==0);cJSON_Delete(d);
  cb_key("action",false);return;
 }
 if(loops==4){
  extern bool reader_fail_decode;
  if(reader_fail_decode){
   assert(!strcmp(cb_displayed.id,"reading_error")&&!fault&&cb_safe);
   cJSON *d=cJSON_CreateObject();cb_books_diagnostics(d);assert(cJSON_GetObjectItemCaseSensitive(d,"readerShownSequence")->valueint==0);cJSON_Delete(d);
   reader_fail_decode=false;cb_key("back",false);return;
  }
  assert(!strncmp(cb_displayed.id,"book_",5)&&cb_displayed.detail==0);
  cJSON *d=cJSON_CreateObject();cb_books_diagnostics(d);
  assert(cJSON_GetObjectItemCaseSensitive(d,"readerShownSequence")->valueint==1);
  assert(cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(d,"readerShownNotes")));
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(d,"readerDecodeStage")),"done"));cJSON_Delete(d);
  assert(refreshes>=5&&last_activation_attempts==1);
  wake_requested=true;return;
 }
 if(loops==5&&!getenv("CB_READER_FAIL_DECODE")){
  assert(cb_displayed.detail==0&&!cb_display_home_shown_locked());
  cJSON *d=cJSON_CreateObject();cb_books_diagnostics(d);
  assert(cJSON_GetObjectItemCaseSensitive(d,"readerShownPage")->valueint==0);
  assert(cJSON_GetObjectItemCaseSensitive(d,"readerShownSequence")->valueint==1);
  assert(cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(d,"readerShownPage")));cJSON_Delete(d);
  cb_key("right",false);return;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(getenv("CB_READER_IMMERSIVE")&&loops>=6){reader_immersive_steps();return;}
 if(getenv("CB_READER_FULLSCREEN")&&loops>=6){
  static uint8_t full_ram[sizeof(ram)];
  const bool rotate=getenv("CB_READER_LANDSCAPE")!=NULL;
  if(rotate&&loops>=10){
   const double quiet[3]={0,0,0},left[3]={0.53,0.07,-0.90},upright[3]={0.02,-0.50,-0.98};
   const double right[3]={-0.50,0.08,-0.91};
   enum { PENULTIMATE_PAGE=34, FINAL_PAGE=35 };
#ifdef CB_TEST_LOCKS
   if(loops==10&&reader_fs_busy){
    reader_assert_page(1,CB_ORIENTATION_PORTRAIT,true);
    assert(requested_orientation==CB_ORIENTATION_RIGHT&&!memcmp(full_ram,ram,sizeof(ram)));
    assert(!reader_fs_locked&&!reader_state_depth&&!reader_hw_depth);
    reader_fs_busy=false;
    loops--; /* Retry this stage after the first rotation can render. */
    return;
   }
#endif
   if(loops==10){
    reader_assert_page(1,CB_ORIENTATION_RIGHT,true);
    assert(memcmp(full_ram,ram,sizeof(ram)));
    assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,560,20,768,440)>40);
    memcpy(retained_ram,ram,sizeof(ram));
    retained_preview("v3-reader-landscape-right");
    const double face_up[3]={0.1,0.1,0.98};
    for(unsigned n=0;n<6;n++)cb_display_orientation_sample(face_up,quiet,(uint32_t)(clock_ms+=100));
    assert(cb_display_requested==-1&&shown_orientation==CB_ORIENTATION_RIGHT);
    for(unsigned n=0;n<6;n++)cb_display_orientation_sample(left,quiet,(uint32_t)(clock_ms+=100));
    assert(cb_display_requested==-1&&requested_orientation==CB_ORIENTATION_LEFT);return;
   }
   if(loops==11){
    reader_assert_page(1,CB_ORIENTATION_LEFT,true);
    for(unsigned y=0;y<528;y++)for(unsigned x=0;x<792;x++)
     assert(reader_panel_ink(retained_ram,CB_ORIENTATION_RIGHT,x,y)==
            reader_panel_ink(ram,CB_ORIENTATION_LEFT,x,y));
    retained_preview("v3-reader-landscape-left");
    for(unsigned n=0;n<6;n++)cb_display_orientation_sample(upright,quiet,(uint32_t)(clock_ms+=100));
    assert(cb_display_requested==-1&&requested_orientation==CB_ORIENTATION_PORTRAIT);return;
   }
   if(loops==12){
    reader_assert_page(1,CB_ORIENTATION_PORTRAIT,true);
    assert(!memcmp(full_ram,ram,sizeof(ram)));
    for(unsigned n=0;n<6;n++)cb_display_orientation_sample(right,quiet,(uint32_t)(clock_ms+=100));
    assert(requested_orientation==CB_ORIENTATION_RIGHT);
    for(unsigned index=1;index<PENULTIMATE_PAGE;index++)cb_key("right",false);
    return;
   }
   if(loops==13){
    reader_assert_page(PENULTIMATE_PAGE,CB_ORIENTATION_RIGHT,true);
    assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,600,20,768,440)>40);
    memcpy(retained_ram,ram,sizeof(ram));
    cb_key("right",false);return;
   }
   if(loops==14){
    reader_assert_page(FINAL_PAGE,CB_ORIENTATION_RIGHT,true);
    assert(memcmp(retained_ram,ram,sizeof(ram)));
    assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,600,20,768,440)>40);
    retained_preview("v3-reader-landscape-final");
    cb_key("right",false); /* No page or display request beyond the end. */
    assert(cb_display_requested==-1);
    cb_key("left",false);return;
   }
   if(loops==15){
    reader_assert_page(PENULTIMATE_PAGE,CB_ORIENTATION_RIGHT,true);
    assert(!memcmp(retained_ram,ram,sizeof(ram)));
    cb_key("action",false);return;
   }
   if(loops==16){
    assert(!strcmp(cb_displayed.id,"reading_menu")&&!cb_books_fullscreen());
    cb_key("top-back",false);
    return;
   }
   assert(loops==17);
   reader_assert_page(PENULTIMATE_PAGE,CB_ORIENTATION_RIGHT,false);
   assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,600,20,768,440)>40);
   assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,24,447,176,479)>20);
   assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,400,447,552,479)>20);
   assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,608,447,768,479)>20);
   assert(reader_panel_ink_count(CB_ORIENTATION_RIGHT,24,484,768,485)==744);
   retained_preview("v3-reader-landscape-page-35");
   reader_assert_landscape_fallback(false);
   reader_assert_landscape_fallback(true);
   puts("PASS V3 real reader: full-width text in both rotations, final page reachable and reversible, separate reading and status footers");
   puts("PASS V3 bitmap reader fallback: intact source bands through the last row, one column and identical pixels in both rotations");
   longjmp(finished,1);
  }
  if(loops==6){
   assert(cb_displayed.detail==1&&!cb_books_fullscreen());
   /* Reader footer is above the independent, physical PMIC status bar. */
   unsigned label_ink[3]={0};
   for(unsigned y=683;y<715;y++)for(unsigned x=40;x<488;x++){
    unsigned ram_x=791-y;
    if(!(ram[(527-x)*99+ram_x/8]&(0x80u>>(ram_x%8))))
     label_ink[x<192?0:x<336?1:2]++;
   }
   assert(label_ink[0]&&label_ink[1]&&label_ink[2]);
   unsigned track=791-659,status=791-744;
   assert(!(ram[(527-40)*99+track/8]&(0x80u>>(track%8))));
   assert(ram[(527-300)*99+track/8]&(0x80u>>(track%8)));
   assert(!(ram[(527-40)*99+status/8]&(0x80u>>(status%8))));
   unsigned fraction_top=792,fraction_bottom=0;
   for(unsigned y=642;y<679;y++)for(unsigned x=312;x<488;x++){
    unsigned ram_x=791-y;
    if(!(ram[(527-x)*99+ram_x/8]&(0x80u>>(ram_x%8)))){
     if(y<fraction_top)fraction_top=y;
     fraction_bottom=y;
    }
   }
   assert(fraction_top<fraction_bottom&&fraction_top+fraction_bottom==2*659);
   for(unsigned y=54;y<86;y++)for(unsigned x=32;x<496;x++){
    unsigned ram_x=791-y;
    assert(ram[(527-x)*99+ram_x/8]&(0x80u>>(ram_x%8)));
   }
   memcpy(retained_ram,ram,sizeof(ram));retained_preview("v3-reader-footer");
   cb_key("action",false);return;
  }
  if(loops==7){
   assert(!strcmp(cb_displayed.id,"reading_menu"));
   cb_key("left",false);return;
  }
  if(loops==8){
   assert(!strcmp(cb_displayed.id,"reading_menu")&&cb_displayed.context.monotonic_ms==6);
   retained_preview("v3-reader-fullscreen-menu");
   cb_key("action",false);return;
  }
  if(loops==10){
   assert(!strcmp(cb_displayed.id,"reading_menu")&&!cb_books_fullscreen());
   cb_key("top-back",false);return;
  }
  assert(cb_displayed.detail==1&&cb_books_reading_text());
  cb_record_extra_t anchor={0};
  cb_books_context_locked(&anchor);
  assert(anchor.book_page==1&&!strcmp(anchor.book_id,cb_displayed.thread_id)&&!strcmp(anchor.book_version,cb_display_revision));
  if(loops==9){
   assert(cb_books_fullscreen());
   /* Full screen uses the source pixels directly; compact reader chrome's
      66-row translation is absent. The actual footer area is now artwork. */
   for(unsigned y=32;y<634;y++)for(unsigned x=0;x<528;x++){
    unsigned row=(527-x)*99,normal_x=791-y,full_x=normal_x-66;
    assert(!!(retained_ram[row+normal_x/8]&(0x80u>>(normal_x%8)))==
           !!(ram[row+full_x/8]&(0x80u>>(full_x%8))));
   }
   for(unsigned y=700;y<792;y++)for(unsigned x=0;x<528;x++){
    unsigned ram_x=791-y,offset=(527-x)*99+ram_x/8;
    assert(ram[offset]&(0x80u>>(ram_x%8)));
   }
   retained_preview("v3-reader-fullscreen");
   if(rotate){
    memcpy(full_ram,ram,sizeof(ram));
    const double right[3]={-0.5,0.08,-0.91},moving[3]={45,0,0},quiet[3]={0,0,0};
    for(unsigned n=0;n<6;n++)cb_display_orientation_sample(right,moving,(uint32_t)(clock_ms+=100));
    assert(cb_display_requested==-1&&shown_orientation==CB_ORIENTATION_PORTRAIT);
    for(unsigned n=0;n<5;n++)cb_display_orientation_sample(right,quiet,(uint32_t)(clock_ms+=100));
    assert(cb_display_requested==-1);
    cb_display_orientation_sample(right,quiet,(uint32_t)(clock_ms+=100));
    assert(cb_display_requested==-1&&requested_orientation==CB_ORIENTATION_RIGHT);
#ifdef CB_TEST_LOCKS
    reader_fs_busy=true;
#endif
    return;
   }
   cb_key("action",false);return;
  }
  assert(loops==11&&!cb_books_fullscreen()&&!memcmp(retained_ram,ram,sizeof(ram)));
  puts("PASS V3 full screen removes both footers and restores the identical page and anchor");
  longjmp(finished,1);
 }
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_TEST_LOCKS)
 if(reader_back_case&&loops>=6){
  if(loops==6){
   assert(cb_displayed.detail==1);
   cJSON *d=cJSON_CreateObject();cb_books_diagnostics(d);
   reader_back_sequence=(unsigned)cJSON_GetObjectItemCaseSensitive(d,"readerShownSequence")->valueint;cJSON_Delete(d);
   if(!strcmp(reader_back_case,"in-flight"))cb_key("right",false);
   else {
    cb_record_t note={.id="back-note",.context={.kind="inspiration"}};
    cb_record_ui_begin_locked(&note,"back-message");cb_record_ui_keep_reading_locked();
    cb_record_ui_state_locked("board_saved");cb_record_ui_state_locked("desktop_received");
    assert(cb_record_ui_snapshot_locked().phase==CB_UI_RECEIVED);
    if(cb_record_ui_snapshot_locked().card)cb_key("top-back",false);
    assert(cb_books_reading_text()&&!cb_record_ui_snapshot_locked().card);
    reader_fs_busy=true;cb_key("top-back",false);
    assert(!cb_books_reading_text()&&cb_display_requested==CB_READING);
   }
   return;
  }
  if(loops==7){
   cJSON *d=cJSON_CreateObject();cb_books_diagnostics(d);
   assert(reader_back_sequence==(unsigned)cJSON_GetObjectItemCaseSensitive(d,"readerShownSequence")->valueint);
   assert(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(d,"readerShownPage")));cJSON_Delete(d);
   if(!strcmp(reader_back_case,"in-flight")){assert(reader_back_injected&&cb_displayed.detail==1);return;}
   assert(reader_fs_busy&&!reader_fs_locked&&!strncmp(cb_displayed.id,"shelf_",6)&&!last_frame_special);
   puts("PASS V3 top Back paints the checked shelf while storage is busy and annotation transcribes");
   longjmp(finished,1);
  }
  if(loops==8){assert(!strncmp(cb_displayed.id,"shelf_",6));cb_key("action",false);return;}
  assert(loops==9&&cb_displayed.detail==1);
  puts("PASS V3 top Back during panel activation leaves the last confirmed book position intact");
  longjmp(finished,1);
 }
#endif
 if(loops==6){
  assert(cb_displayed.detail==1);retained_preview("v2-reader-page");
   cb_record_extra_t anchor={0};
   cb_books_context_locked(&anchor);
   assert(anchor.book_page==1&&!strcmp(anchor.book_id,cb_displayed.thread_id)&&!strcmp(anchor.book_version,cb_display_revision));
  cb_record_t note={.id="book-note",.context={.kind="inspiration"}};
   cb_record_ui_begin_locked(&note,"book-message");cb_record_ui_keep_reading_locked();cb_record_active=true;cb_record_ui_capturing();
  memcpy(retained_ram,ram,sizeof(ram));return;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(loops==7){
  assert(last_frame_special&&!spark_ink_stage&&!cb_record_ui_snapshot_locked().card);
  workflow_audio_sampling=true;
  retained_preview("v3-reader-recording");
  cb_record_ui_reading_text_locked("another-recording");
  assert(!cb_record_ui_snapshot_locked().card);
  if(reader_review){
   live_ready=true;
   cb_record_ui_reading_text_locked("book-note");
   cb_record_ui_preview_changed_locked();
   assert(cb_record_ui_snapshot_locked().card);
  }
  return;
 }
 if(loops==8){
  assert(last_frame_special&&cb_selected==CB_READING);
  if(reader_review){
   assert(live_frames&&live_shown&&cb_record_ui_snapshot_locked().card&&reading_split_ink);
   memcpy(expected,baseline,CB_FRAME_BYTES);frame_for_panel(expected);cb_status_bar_restore_canvas(expected);
   assert(!memcmp(expected,canvas,ANNOTATION_DIVIDER*66));
   bool transcript=false;
   for(unsigned i=ANNOTATION_TEXT*66;i<ANNOTATION_END*66;i++)if(expected[i]!=0xff){transcript=true;break;}
   assert(transcript);
   retained_preview("v3-reader-annotation-live");
   if(!strcmp(reader_review,"shelf-refresh"))cb_books_shelf_changed();
   cb_key("right",true); /* Live text has not been durably saved. */
   assert(!cb_record_ui_snapshot_locked().reading_full_review);
   cb_key("top-back",false);
   assert(cb_record_active&&cb_record_ui_snapshot_locked().card);
   if(!strcmp(reader_review,"preview"))live_ready=false;
  }
  cb_record_ui_state_locked("saving");
  return;
 }
 if(loops==9){
  assert(last_frame_special&&cb_record_ui_snapshot_locked().card&&cb_selected==CB_READING);
  if(reader_review&&!strcmp(reader_review,"shelf-refresh")){
   assert(reading_split_ink);
   memcpy(expected,baseline,CB_FRAME_BYTES);frame_for_panel(expected);cb_status_bar_restore_canvas(expected);
   assert(!memcmp(expected,canvas,ANNOTATION_DIVIDER*66));
   cb_books_shelf_changed();
  }
  if(reader_review&&!strcmp(reader_review,"preview")){
   assert(!strcmp(ink_live_turn,"book-note"));live_ready=true;
  }
  cb_record_stop=true;
  cb_key("top-back",false);
  assert(cb_record_ui_snapshot_locked().card); /* The microphone still samples. */
  workflow_audio_sampling=false;
  bool late=reader_review&&!strcmp(reader_review,"late");
  if(late){
   cb_key("top-back",false);
   assert(!cb_record_ui_snapshot_locked().card&&cb_selected==CB_READING);
   assert(cb_record_active); /* Persistence still draining. */
   live_ready=false;
  }else{
   cb_record_active=false;
   cb_key("action",false);
   assert(cb_record_ui_snapshot_locked().card);
   cb_record_ui_state_locked("board_saved");
   assert(cb_books_return_after_capture_locked());
  }
  if(reader_review&&strcmp(reader_review,"preview")){
   cJSON *result=cJSON_Parse("{\"recordingId\":\"wrong-note\",\"messageId\":\"book-message\",\"state\":\"ready\",\"resultVersion\":1}");
   assert(result&&!cb_record_ui_result_locked(result));
   assert(cJSON_ReplaceItemInObjectCaseSensitive(result,"recordingId",cJSON_CreateString("book-note")));
   assert(cb_record_ui_result_locked(result)==!late);
   if(!late){
    cb_record_ui_native_locked();
    cb_key("right",true); /* A saved result must be physically shown before expansion. */
    assert(!cb_record_ui_snapshot_locked().reading_full_review);
   }
   cJSON_Delete(result);
  }
  return;
 }
 if(loops==10){
  bool late=reader_review&&!strcmp(reader_review,"late");
  if(!late){
   cb_record_ui_t review=cb_record_ui_snapshot_locked();
   assert(last_frame_special&&review.card&&review.reading&&cb_selected==CB_READING);
   assert(review.phase>=CB_UI_SAVED&&!cb_record_ui_following_locked());
   assert(!cb_record_ui_handoff_locked(&(cb_page_t){0},(char[CB_REVISION]){0}));
   cb_record_extra_t continuation={0};
   cb_books_context_locked(&continuation);
   assert(continuation.book_id[0]&&continuation.book_page==1);
   assert(reading_split_ink);
   if(reader_review&&!strcmp(reader_review,"shelf-refresh")){
     assert(review.native_card&&!review.home_spark&&review.phase==CB_UI_TEXT_READY);
     memcpy(expected,baseline,CB_FRAME_BYTES);frame_for_panel(expected);cb_status_bar_restore_canvas(expected);
     assert(!memcmp(expected,canvas,ANNOTATION_DIVIDER*66));
     cb_key("left",false);cb_key("right",false);
     assert(!cb_record_ui_snapshot_locked().reading_full_review);
     cb_record_extra_t repeat_anchor={0};cb_books_context_locked(&repeat_anchor);
     assert(!strcmp(repeat_anchor.book_id,continuation.book_id)&&
       !strcmp(repeat_anchor.book_version,continuation.book_version)&&repeat_anchor.book_page==continuation.book_page);
     cb_record_t next={.id="book-second-inline",.context={.kind="inspiration"}};
     cb_record_ui_begin_locked(&next,"book-second-inline-message");cb_record_ui_keep_reading_locked();
     cb_record_active=true;cb_record_ui_capturing();
     return;
   }
   if(reader_review&&!strncmp(reader_review,"repeat-",7)){
     if(!strcmp(reader_review,"repeat-excluded")){
       cJSON *excluded=cJSON_Parse("{\"recordingId\":\"book-note\",\"messageId\":\"book-message\",\"state\":\"excluded\",\"resultVersion\":2}");
       assert(excluded&&cb_record_ui_result_locked(excluded));cJSON_Delete(excluded);
     }else cb_key("top-back",false);
     assert(!cb_record_ui_reading_continue_locked()&&!cb_record_ui_snapshot_locked().card&&reading_split_ink);
     cb_books_shelf_changed(); /* Unrelated shelf metadata does not change the reading target. */
     cb_record_extra_t second_anchor={0};cb_books_context_locked(&second_anchor);
     assert(!strcmp(second_anchor.book_id,continuation.book_id)&&
       !strcmp(second_anchor.book_version,continuation.book_version)&&second_anchor.book_page==continuation.book_page);
     if(!strcmp(reader_review,"repeat-navigation")){
       cb_key("right",false); /* Real page intent invalidates the previous split before new ink. */
       cb_record_extra_t stale={0};cb_books_context_locked(&stale);assert(!stale.book_id[0]);
       cb_key("home",false);cb_books_context_locked(&stale);assert(!stale.book_id[0]);
     }else{
       /* Same freeze and record UI admission as a new independent REC. */
       cb_record_t repeat={.id="book-repeat",.context={.kind="inspiration"}};
       cb_record_ui_begin_locked(&repeat,"book-repeat-message");
       if(second_anchor.book_id[0])cb_record_ui_keep_reading_locked();
       cb_record_ui_t second=cb_record_ui_snapshot_locked();
       assert(second.reading&&!second.new_spark&&!strcmp(second.id,"book-repeat"));
     }
     printf("PASS V3 repeat REC uses the exact split reading receipt: %s\n",reader_review);
     longjmp(finished,1);
   }
   if(review.native_card)retained_preview("v3-reader-annotation-done");
   if(!reader_review)retained_preview("v3-reader-annotation-offline");
   if(reader_review&&!strcmp(reader_review,"expand")){
     cb_key("left",false);cb_key("right",false);
     assert(!cb_record_ui_snapshot_locked().reading_full_review);
     cb_key("right",true);
     assert(cb_record_ui_snapshot_locked().reading_full_review);
     assert(cb_record_ui_key_locked("right",false)); /* The full page is still unshown. */
     return;
   }
   cb_key(reader_review&&!strcmp(reader_review,"action")?"action":"back",false);
   assert(!cb_record_ui_snapshot_locked().card&&cb_selected==CB_READING);
   live_ready=false;
  }else{
   cb_record_extra_t original={0};
   cb_books_context_locked(&original);
   assert(original.book_id[0]&&original.book_page==1&&cb_record_active&&!cb_record_ui_snapshot_locked().card);
   cb_record_active=false;
   cb_record_ui_state_locked("board_saved");
   assert(cb_books_return_after_capture_locked()&&!cb_record_ui_snapshot_locked().card);
  }
#ifdef CB_TEST_LOCKS
  reader_fs_busy=true;
#endif
  return;
 }
 if(reader_review&&!strcmp(reader_review,"shelf-refresh")&&loops==11){
   cb_record_ui_t second=cb_record_ui_snapshot_locked();
   assert(last_frame_special&&second.reading&&!second.card&&!second.new_spark&&!second.home_spark&&
       !strcmp(second.id,"book-second-inline")&&cb_selected==CB_READING);
   memcpy(expected,baseline,CB_FRAME_BYTES);frame_for_panel(expected);cb_status_bar_restore_canvas(expected);
   assert(!memcmp(expected,canvas,ANNOTATION_DIVIDER*66));
   puts("PASS V3 keeps checked book pixels through background shelf changes, save, final text, and another inline REC");
   longjmp(finished,1);
 }
 const bool expanded=reader_review&&!strcmp(reader_review,"expand");
 if(expanded&&loops==11){
   assert(reading_review_ink&&!reading_split_ink&&last_frame_special);
   assert(!cb_record_ui_key_locked("right",false)); /* Full text may handle the short pager key. */
   cb_key("right",true);
   assert(cb_record_ui_snapshot_locked().card&&cb_selected==CB_READING);
   retained_preview("v3-reader-annotation-full");
   cb_key("top-back",false);
   assert(!cb_record_ui_snapshot_locked().card&&cb_selected==CB_READING);
   live_ready=false;
   return;
 }
 assert(loops==(expanded?12:11)&&!last_frame_special&&cb_displayed.detail==1&&!reading_review_ink);
 assert(!memcmp(ram,retained_ram,CB_FRAME_BYTES));
 retained_preview("v3-reader-annotation-return");
 puts("PASS V3 reading annotation automatically previews, keeps its exact page, and dismisses safely");
 longjmp(finished,1);
#else
 if(loops==7||loops==8){
  assert(last_frame_special&&!spark_ink_stage);
  /* Compact status moves canonical rows 764..791 to physical rows 698..725. */
  for(unsigned x=0;x<528;x++)for(unsigned y=0;y<792;y++){
   if(y>=698&&y<726)continue;
#ifdef CB_BOARD_V3_NON_TOUCH
    unsigned ram_x=791-y,ram_y=527-x;
#else
    unsigned ram_x=y,ram_y=x;
#endif
    unsigned offset=ram_y*99+ram_x/8;uint8_t mask=0x80u>>(ram_x%8);
   assert(!((retained_ram[offset]^ram[offset])&mask));
  }
  assert(memcmp(retained_ram,ram,sizeof(ram)));
  cJSON *d=cJSON_CreateObject();cb_books_diagnostics(d);
  assert(cJSON_GetObjectItemCaseSensitive(d,"readerShownPage")->valueint==1);
  assert(cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(d,"readerShownNotes")));cJSON_Delete(d);
  if(loops==7){retained_preview("v2-reader-recording");cb_record_ui_state_locked("saving");return;}
  cb_record_ui_state_locked("board_saved");cb_record_active=false;assert(cb_books_return_after_capture_locked());strcpy(cb_notice,"READING SAVED");return;
 }
 if(loops==9){assert(cb_displayed.detail==1&&!last_frame_special);cb_key("left",false);return;}
 if(loops==10){assert(cb_displayed.detail==0);cb_key("back",false);return;}
 assert(!strncmp(cb_displayed.id,"shelf_",6));cJSON *j=cJSON_CreateObject();cb_books_diagnostics(j);assert(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(j,"readerShownPage")));assert(!cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"readerShownBookId"))[0]);cJSON_Delete(j);longjmp(finished,1);
#endif
}
#endif
