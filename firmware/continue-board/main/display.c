#include "app.h"
#include "board_ota.h"
#include "device_panel.h"
#include "hardware_diagnostics.h"
#include "ambient_led.h"
#include "device_settings.h"
#include "books.h"
#include "capture_routing.h"
#include "device_tools.h"
#include "display_orientation.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "home_dashboard.h"
#include "shake_gesture.h"
#include "spark_list_layout.h"
#include "display_landscape_content.h"
#include "imu.h"
#endif
#include "action_dictation.h"
#include "power_idle.h"
#include "shared_spi.h"
#include "network_status.h"
#include "power_control.h"
#include "record_ui.h"
#include "local_spark_view.h"
#include "local_sparks_storage.h"
#include "live_pcm.h"
#include "cloud_ui.h"
#include "status_bar.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "phone_qr.h"
#include "phone_setup_contract.generated.h"
#endif
#include <update_ui.generated.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "freertos/task.h"
#include "uc8279_driver.h"
static spi_device_handle_t spi;
#ifdef CB_BOARD_V3_NON_TOUCH
static _Alignas(4) uint8_t display_rows[1024];
static uint8_t home_next_preview[CB_HOME_NEXT_PREVIEW_ROWS*CB_HOME_NEXT_PREVIEW_STRIDE];
#endif
static const char *failure_stage="none";
#ifdef CB_BOARD_V3_NON_TOUCH
static const bool clean_wake=true;
#else
static const bool clean_wake=false;
#endif

static atomic_bool powered,fault;
/* cb_lock protects idle intent; hardware operations remain display-task owned. */
static bool manual_standby;
static bool standby_pending,standby_asleep,standby_notice,standby_retained,wake_requested;
static bool idle_ink_verified;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool idle_sleep_recovery,key_wake_pending;
enum { CB_DISPLAY_TF_WARM_MS=5*60*1000 };
/* Display-task owned under cb_hw_lock. The mounted TF owns the shared rail
   independently of the controller's digital session. */
static uint64_t retained_warm_until;
static char record_wake_id[CB_ID];
/* The worker arms one later cold attempt after a verified safe park. */
static bool fault_retry_armed,fault_retry_requested,fault_retry_used;
static uint64_t wake_hint_until;
#endif
static uint64_t input_at;
static unsigned activity_generation;
#ifdef CB_BOARD_V3_NON_TOUCH
unsigned cb_display_input_generation_locked(void){return activity_generation;}
#endif
static TaskHandle_t display_worker;
static bool display_request_locked(int index){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(index==CB_LOCAL_SPARK||index==CB_LOCAL_SPARK_LIST)return true;
#endif
    return (index>=0&&(unsigned)index<cb_bundle.count)||cb_builtin_request(index)||index==CB_READING;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_page_pending(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool pending=display_request_locked(cb_display_requested)&&
        (wake_requested||(!standby_retained&&!standby_notice&&!manual_standby));
    xSemaphoreGive(cb_lock);
    return pending;
}
#endif
static bool display_local_idle_locked(unsigned panel_revision,unsigned tools_view){
    bool timed_out=cb_now()-input_at>=120000;
#ifdef CB_BOARD_V3_NON_TOUCH
    timed_out=timed_out||(cb_pm_standby_pending()&&cb_display_home_navigation_locked());
#endif
    return !panel_revision&&!cb_record_active&&!cb_audio_unsaved&&!cb_reconfiguring&&!wake_requested&&
        (manual_standby||(!tools_view&&timed_out));
}
void cb_display_notify(void){if(display_worker)xTaskNotifyGive(display_worker);}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool motion_wake_ready_locked(void){
    if(!manual_standby&&cb_pm_standby_pending()&&cb_display_home_navigation_locked())return false;
    return standby_asleep&&(standby_notice||(standby_retained&&idle_ink_verified))&&
        !wake_requested&&!fault&&cb_safe&&!cb_record_active&&!cb_rec_pressed&&
        !cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down();
}
bool cb_display_motion_wake(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool accepted=motion_wake_ready_locked();
    if(accepted){
        input_at=cb_now();
        activity_generation++;
        manual_standby=false;
        wake_requested=true;
        cb_imu_set_display_parked(false);
    }
    xSemaphoreGive(cb_lock);
    if(accepted)cb_display_notify();
    return accepted;
}
#endif
static bool display_activity(bool physical_key,bool top_key,const char *recording){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    input_at=cb_now();activity_generation++;manual_standby=false;
    bool waking=standby_pending||standby_asleep||standby_notice;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(fault&&fault_retry_armed&&(physical_key||recording)&&cb_safe&&!cb_reconfiguring&&!cb_power_shutting_down()){
        fault_retry_requested=true;
        waking=true;
    }
    const bool key_cue=physical_key&&(waking||top_key)&&!key_wake_pending;
    if(waking&&physical_key)key_wake_pending=true;
    if(waking&&recording)strcpy(record_wake_id,recording);
#else
    (void)physical_key;(void)top_key;(void)recording;
#endif
    if(waking)wake_requested=true;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(waking)cb_imu_set_display_parked(false);
#endif
    xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(key_cue)cb_ambient_wake();
#endif
    cb_display_notify();
    return waking;
}
bool cb_display_activity(void){return display_activity(false,false,NULL);}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_key_activity(void){return display_activity(true,false,NULL);}
bool cb_display_top_key_activity(void){return display_activity(true,true,NULL);}
void cb_display_record_activity(const char *recording_id){(void)display_activity(false,false,recording_id);}
#endif
/* Saving the same recording is not navigation. Extend its awake window
 * without invalidating an already composed release/text frame. */
void cb_display_record_complete(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);input_at=cb_now();xSemaphoreGive(cb_lock);
    if(display_worker)xTaskNotifyGive(display_worker);
}
static void display_late_spark_locked(void){
    if(manual_standby||cb_power_shutting_down())return;
    input_at=cb_now();
#ifdef CB_BOARD_V3_NON_TOUCH
    if(idle_sleep_recovery)return;
#endif
    if(standby_retained||standby_asleep||standby_pending)wake_requested=true;
    if(display_worker)xTaskNotifyGive(display_worker);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static struct {
    bool pending,terminal;
    int selected;
    unsigned generation;
    char row[CB_ID];
} spark_repaint;

static bool spark_repaint_allowed_locked(int selected,bool terminal){
    return (selected==CB_LOCAL_SPARK_LIST||selected==CB_LOCAL_SPARK)&&cb_selected==selected&&
        !manual_standby&&!idle_sleep_recovery&&!fault&&cb_safe&&!cb_record_active&&!cb_rec_pressed&&
        !cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down()&&!cb_panel_active()&&
        !cb_record_ui_snapshot_locked().card&&
        (terminal||(!cb_display_is_standby_locked()&&!cb_pm_standby_pending()));
}
static void flush_spark_repaint_locked(void){
    if(!spark_repaint.pending)return;
    if(!spark_repaint_allowed_locked(spark_repaint.selected,spark_repaint.terminal)||
       spark_repaint.generation!=activity_generation||strcmp(spark_repaint.row,cb_local_spark_selection)||
       (cb_display_requested!=-1&&cb_display_requested!=spark_repaint.selected)){
        spark_repaint.pending=false;
        return;
    }
    if(cb_display_busy)return;
    /* A pending request for this page already includes the updated row. */
    spark_repaint.pending=false;
    cb_display_requested=spark_repaint.selected;
    if(spark_repaint.terminal)display_late_spark_locked();
}
bool cb_display_spark_result_locked(int selected,bool terminal){
    if(!spark_repaint_allowed_locked(selected,terminal)||
       (cb_display_requested!=-1&&cb_display_requested!=selected))return false;
    const bool same=spark_repaint.pending&&spark_repaint.selected==selected&&
        spark_repaint.generation==activity_generation&&!strcmp(spark_repaint.row,cb_local_spark_selection);
    spark_repaint.terminal=terminal||(same&&spark_repaint.terminal);
    spark_repaint.pending=true;
    spark_repaint.selected=selected;
    spark_repaint.generation=activity_generation;
    strcpy(spark_repaint.row,cb_local_spark_selection);
    flush_spark_repaint_locked();
    cb_display_notify();
    return true;
}
#endif
bool cb_display_is_standby_locked(void){return manual_standby||standby_pending||standby_asleep||standby_notice;}
bool cb_display_is_standby(void){xSemaphoreTake(cb_lock,portMAX_DELAY);bool value=cb_display_is_standby_locked();xSemaphoreGive(cb_lock);return value;}
void cb_display_motion_activity_locked(void){
    input_at=cb_now();activity_generation++;
    if(display_worker)xTaskNotifyGive(display_worker);
}
void cb_display_standby(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);manual_standby=true;wake_requested=false;activity_generation++;cb_display_requested=-1;
#ifdef CB_BOARD_V3_NON_TOUCH
    key_wake_pending=false;record_wake_id[0]=0;
#endif
    xSemaphoreGive(cb_lock);
    cb_diagnostics_interrupt_light();
    if(display_worker)xTaskNotifyGive(display_worker);
}
/* Once admitted under cb_hw_lock, an update drains within its original
   deadline. A Power request blocks the next frame, never cuts an active waveform. */
static unsigned shown_ui_revision,shown_tools,shown_panel;
enum { TOOLS_FOOTER_BYTES = 112 * 66 };
static bool last_frame_special,ink_record_failure;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool reading_review_ink,reading_split_ink;
static uint8_t *orientation_source;
static uint32_t canvas_tabs_layout;
enum { ORIENTATION_RETRY_MS = 5000 };
static uint64_t orientation_retry_at; /* Protected by cb_lock. */
static bool orientation_confirmed;
static cb_orientation_pose_t orientation_pose;
static cb_orientation_t requested_orientation,shown_orientation;
#endif
/* Identity of real live text in the last successful physical frame. Baseline
 * bytes outlive a live segment; they never confer a new page/context receipt. */
static char ink_live_turn[CB_ID],spark_ink_id[CB_ID];
static const char *spark_ink_stage;
static uint64_t deadline,last_use;
static uint8_t *baseline,*frame,*canvas;
static bool have_canvas,canvas_valid,canvas_context,canvas_local;
static bool canvas_reader,canvas_native_home;
#ifdef CB_BOARD_V3_NON_TOUCH
/* Called only by the IMU worker. A missed display lock delays notification,
   without restarting the stable sample window. */
bool cb_display_orientation_sample(const double a[3],const double g[3],uint32_t now){
    if(cb_record_active||cb_rec_pressed||cb_audio_unsaved||cb_reconfiguring||cb_pm_standby_pending()||cb_power_shutting_down()){
        cb_orientation_pose_interrupt(&orientation_pose);
        return false;
    }
    bool suppress_shake=cb_orientation_pose_step(&orientation_pose,a,g,now);
    if(xSemaphoreTake(cb_lock,0)==pdTRUE){
        const bool can_paint=cb_now()>=orientation_retry_at&&!cb_display_is_standby_locked();
        if(orientation_pose.stable!=requested_orientation){
            requested_orientation=orientation_pose.stable;
            if(can_paint)cb_display_notify();
        }
        suppress_shake=can_paint&&requested_orientation!=shown_orientation;
        xSemaphoreGive(cb_lock);
    }
    /* A fleeting side sample can be part of a lateral shake. Block only
       after confirming the new orientation, until its frame is shown. */
    return suppress_shake;
}
cb_orientation_t cb_display_motion_orientation_locked(void){return shown_orientation;}
void cb_display_orientation_usb_status(cJSON *out){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(orientation_confirmed&&!fault&&!cb_display_busy){
        const char *state=shown_orientation==CB_ORIENTATION_LEFT?"landscape-left":
            shown_orientation==CB_ORIENTATION_RIGHT?"landscape-right":"portrait";
        cJSON_AddStringToObject(out,"displayOrientation",state);
    }
    xSemaphoreGive(cb_lock);
}
#endif
static unsigned local_home_focus;
static bool home_ink,oc_ink,home_notice_ink;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool kanshan_ink;
static atomic_bool first_refresh_confirmed;
bool cb_display_first_refresh_confirmed(void){return atomic_load(&first_refresh_confirmed);}
bool cb_display_kanshan_shown_locked(void){
    if(fault||!cb_safe||cb_display_busy||cb_display_requested!=-1||
       !cb_workspace_explore(cb_workspace_layout(&cb_bundle)))return false;
    bool selected=cb_selected==CB_BUILTIN_AI||(cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&
        cb_bundle.pages[cb_selected].page==CB_AI);
    return (selected&&kanshan_ink)||(last_frame_special&&cb_record_ui_kanshan_locked());
}
bool cb_display_kanshan_retained_locked(void){
    return standby_retained&&idle_ink_verified&&!manual_standby&&!standby_notice&&
        cb_display_kanshan_shown_locked();
}
#endif
bool cb_display_oc_shown_locked(void){
    bool selected=cb_selected==CB_BUILTIN_OC||(cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_OC);
    return oc_ink&&selected&&(cb_display_requested==-1||cb_display_requested==cb_selected);
}
bool cb_display_home_capture_locked(void){return home_ink||home_notice_ink;}
bool cb_display_home_shown_locked(void){return home_ink&&!cb_display_busy&&cb_display_requested==-1;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_home_navigation_locked(void){
    if(!home_ink||fault||!cb_safe)return false;
    const int target=cb_display_requested;
    /* A paint of the same semantic Home has no bearing on the existing
       Home pixels. Pending navigation to another page still owns the glass. */
    return target==-1||target==CB_BUILTIN_HOME||
        (target>=0&&(unsigned)target<cb_bundle.count&&cb_bundle.pages[target].page==CB_HOME&&
         !(cb_bundle.pages[target].appearance&CB_THEME_COVER));
}
bool cb_display_default_home_navigation_locked(void){
    return canvas_native_home&&cb_display_home_navigation_locked();
}

bool cb_display_home_can_standby(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool home=cb_display_home_navigation_locked()&&!cb_notice[0]&&
        !shown_panel&&!shown_tools&&!cb_panel_active()&&!cb_record_ui_snapshot_locked().card&&
        !cb_rec_pressed&&!wake_requested;
    xSemaphoreGive(cb_lock);
    return home;
}

bool cb_display_retained_home_locked(void){
    return standby_retained&&idle_ink_verified&&!manual_standby&&!standby_notice&&
        cb_display_home_shown_locked()&&cb_display_default_home_navigation_locked();
}

static cb_home_slot_t home_selection;
static cb_home_choice_t shown_home_choice;
static struct {uint64_t deadline; unsigned generation; uint32_t input_epoch;} home_shuffle;

static int home_destination_locked(void){
    if(!cb_display_default_home_navigation_locked()||manual_standby||standby_notice||
       last_frame_special||shown_panel||shown_tools||cb_notice[0])return -1;
    if(cb_selected==CB_BUILTIN_HOME||(cb_selected==-1&&!cb_bundle.count))return CB_BUILTIN_HOME;
    if(cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count){
        const cb_page_t *page=&cb_bundle.pages[cb_selected];
        if(page->page==CB_HOME&&page->detail<0&&!page->appearance)return cb_selected;
    }
    return -1;
}

bool cb_display_home_shake_ready_locked(void){
    return home_destination_locked()!=-1&&!cb_display_busy&&cb_display_requested==-1&&
        !wake_requested&&!cb_display_is_standby_locked()&&!cb_panel_active()&&!cb_cloud_ui_pending()&&
        !cb_record_ui_snapshot_locked().card;
}

bool cb_display_home_shuffle_locked(void){
    if(home_shuffle.deadline||!cb_display_home_shake_ready_locked())return false;
    cb_display_motion_activity_locked();
    home_shuffle.deadline=cb_now()+CB_SHAKE_COOLDOWN_MS;
    home_shuffle.generation=activity_generation;
    home_shuffle.input_epoch=cb_imu_home_input_epoch();
    return true;
}

void cb_display_home_zhihu_status_locked(cJSON *out){
    if(home_destination_locked()==-1||!cb_display_home_shown_locked()||home_shuffle.deadline||
       cb_panel_active()||cb_cloud_ui_pending()||cb_record_active||cb_rec_pressed||cb_audio_unsaved||
       cb_reconfiguring||cb_power_shutting_down()||!shown_home_choice.zhihu_id[0]||
       strcmp(shown_home_choice.zhihu_revision,cb_bundle.revision))return;
    const int index=cb_page_find(&cb_bundle,shown_home_choice.zhihu_id);
    if(index<0||!cb_home_zhihu_page(&cb_bundle.pages[index]))return;
    cJSON *proof=cJSON_AddObjectToObject(out,"homeZhihuDisplay");
    if(proof){
        cJSON_AddStringToObject(proof,"frameId",shown_home_choice.zhihu_id);
        cJSON_AddStringToObject(proof,"bundleRevision",shown_home_choice.zhihu_revision);
    }
}

static bool home_shuffle_due_locked(bool ready){
    if(!home_shuffle.deadline)return false;
    if(!ready||cb_now()>=home_shuffle.deadline||home_shuffle.generation!=activity_generation||
       !home_shuffle.input_epoch||home_shuffle.input_epoch!=cb_imu_home_input_epoch()){
        home_shuffle.deadline=0;
        return false;
    }
    return true;
}

static void clear_home_card(uint8_t *pixels,unsigned top,unsigned rows){
    for(unsigned y=0;y<rows;y++)memset(pixels+(top+y)*66+5,0xff,CB_HOME_NEXT_PREVIEW_STRIDE);
}

static bool home_zhihu_card_locked(uint8_t *pixels,uint8_t *scratch,cb_home_choice_t *choice,
                                  const cb_home_choice_t *previous,bool shuffle){
    _Static_assert(CB_HOME_ZHIHU_TOP==CB_HOME_BOOK_TOP&&CB_HOME_ZHIHU_ROWS==CB_HOME_BOOK_ROWS,
                   "Zhihu card must use the existing Reading slot");
    const bool same=!strcmp(previous->zhihu_revision,cb_bundle.revision);
    const size_t prefix=sizeof(CB_HOME_ZHIHU_FRAME_PREFIX)-1;
    const int prior=same&&previous->zhihu_id[0]?previous->zhihu_id[prefix]-'0':-1;
    const unsigned start=shuffle?(unsigned)(prior+1):prior>=0?(unsigned)prior:CB_HOME_ZHIHU_LIMIT;
    for(unsigned slot=start;slot<CB_HOME_ZHIHU_LIMIT;slot++){
        char id[]=CB_HOME_ZHIHU_FRAME_PREFIX "0";
        id[prefix]+=(char)slot;
        const int i=cb_page_find(&cb_bundle,id);
        if(i<0||!cb_home_zhihu_page(&cb_bundle.pages[i])||!cb_frame_read(i,scratch))continue;
        bool has_ink=false;
        for(unsigned y=0;y<CB_HOME_ZHIHU_ROWS&&!has_ink;y++){
            const uint8_t *row=scratch+(CB_HOME_ZHIHU_TOP+y)*66+5;
            for(unsigned x=0;x<CB_HOME_NEXT_PREVIEW_STRIDE;x++)has_ink|=row[x]!=0xff;
        }
        if(!has_ink)continue;
        for(unsigned y=0;y<CB_HOME_ZHIHU_ROWS;y++){
            const unsigned offset=(CB_HOME_ZHIHU_TOP+y)*66+5;
            memcpy(pixels+offset,scratch+offset,CB_HOME_NEXT_PREVIEW_STRIDE);
        }
        strcpy(choice->zhihu_id,id);
        strcpy(choice->zhihu_revision,cb_bundle.revision);
        return true;
    }
    return false;
}

static void draw_home_next_label(uint8_t *pixels,cb_page_kind_t kind){
    if(kind==CB_AI)cb_ui_ascii_text(pixels,"AI",456,CB_HOME_NEXT_LABEL_TOP);
    if(kind==CB_INSPIRATION)cb_ui_ascii_text(pixels,"Kanshan",352,CB_HOME_NEXT_LABEL_TOP);
}

static void draw_home_other_cards_locked(uint8_t *pixels,cb_home_choice_t *choice,
                                         const cb_home_choice_t *previous,bool shuffle,bool current_home){
    static uint8_t *scratch;
    if(!scratch)scratch=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!scratch)return;
    choice->book_id[0]=choice->book_version[0]=0;
    choice->zhihu_id[0]=choice->zhihu_revision[0]=0;
    if(!home_zhihu_card_locked(pixels,scratch,choice,previous,shuffle)){
        clear_home_card(pixels,CB_HOME_BOOK_TOP,CB_HOME_BOOK_ROWS);
        if(!cb_books_home_frame_locked(pixels,CB_HOME_BOOK_TOP,choice->book_id,choice->book_version))
            cb_record_ui_home_fallback(pixels,CB_HOME_SLOT_READING);
    }
    clear_home_card(pixels,CB_HOME_NEXT_TOP,CB_HOME_NEXT_PREVIEW_ROWS);
    if(cb_home_next_preview_locked(scratch,home_next_preview,choice,current_home?previous:NULL,shuffle)){
        for(unsigned y=0;y<CB_HOME_NEXT_PREVIEW_ROWS;y++)
            memcpy(pixels+(CB_HOME_NEXT_TOP+y)*66+5,home_next_preview+y*CB_HOME_NEXT_PREVIEW_STRIDE,
                   CB_HOME_NEXT_PREVIEW_STRIDE);
    }else cb_record_ui_home_fallback(pixels,CB_HOME_SLOT_NEXT);
    for(unsigned y=0;y<28;y++)memset(pixels+(CB_HOME_NEXT_LABEL_TOP+y)*66+44,0xff,18);
    draw_home_next_label(pixels,choice->next_page);
}

bool cb_display_home_move_locked(int direction){
    const int target=home_destination_locked();
    if(!direction||target==-1)return false;
    home_selection=(home_selection+CB_HOME_SLOT_COUNT+(direction>0?1:-1))%CB_HOME_SLOT_COUNT;
    if(home_selection==CB_HOME_SLOT_EXPLORE&&!shown_home_choice.explore_pin[0])
        home_selection=direction>0?CB_HOME_SLOT_FOCUS:CB_HOME_SLOT_NEXT;
    activity_generation++;
    cb_display_requested=target;
    return true;
}

bool cb_display_home_choice_locked(cb_home_choice_t *choice){
    if(home_destination_locked()==-1)return false;
    *choice=(cb_home_choice_t){.next_page=CB_THINKING};
    if(!home_selection&&!shown_home_choice.slot)return false;
    if(!cb_display_busy&&cb_display_requested==-1&&(!cb_display_is_standby_locked()||cb_display_retained_home_locked())&&
       home_selection==shown_home_choice.slot)*choice=shown_home_choice;
    return true;
}

void cb_display_home_reset_locked(void){home_selection=CB_HOME_SLOT_NONE;}
#endif
int cb_display_local_home_focus_locked(int direction){
    if(!home_ink||!canvas_native_home)return -1;
    if(direction)local_home_focus=1-local_home_focus;
    return (int)local_home_focus;
}
static cb_page_kind_t canvas_builtin=CB_HOME;
static char canvas_notice[40];
static cb_page_t canvas_page;
static char canvas_revision[CB_REVISION];
static uc8279_driver_t driver;
#ifdef CB_BOARD_V3_NON_TOUCH
typedef enum { LIST_SURFACE_NONE, LIST_SURFACE_SPARKS, LIST_SURFACE_BOOKS } list_surface_t;
static list_surface_t list_surface(const cb_page_t *page){
    if(!strncmp(page->id,"shelf_",6)||!strcmp(page->id,"reading_shelf_loading"))return LIST_SURFACE_BOOKS;
    if(page->page==CB_INSPIRATION&&page->detail<0&&strcmp(page->id,"local-spark"))return LIST_SURFACE_SPARKS;
    return LIST_SURFACE_NONE;
}
bool cb_display_spark_detail_shown_locked(void){
    return have_canvas&&driver.baseline_valid&&!last_frame_special&&!shown_panel&&!shown_tools&&!fault&&
        !cb_display_is_standby_locked()&&!idle_sleep_recovery&&!strcmp(canvas_page.id,"local-spark")&&
        canvas_page.context.frame_id[0];
}
bool cb_display_explore_shown_locked(void){
    return have_canvas&&driver.baseline_valid&&!shown_panel&&!shown_tools&&!fault&&
        !cb_display_is_standby_locked()&&!idle_sleep_recovery&&canvas_page.page==CB_CUSTOM1;
}
bool cb_display_sparks_capture_locked(void){
    if(last_frame_special||cb_display_busy||cb_display_requested!=-1||shown_panel||shown_tools||
       standby_notice||!have_canvas||canvas_notice[0]||canvas_page.page!=CB_INSPIRATION||canvas_page.detail>=0)return false;
    if(cb_selected==CB_LOCAL_SPARK)return !strcmp(canvas_page.id,"local-spark");
    if(cb_selected==CB_LOCAL_SPARK_LIST)return !strcmp(canvas_page.id,"local-spark-list");
    if(cb_selected==CB_BUILTIN_INSPIRATION)return canvas_local&&!canvas_page.id[0];
    return cb_display_valid&&cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&
        !strcmp(canvas_page.id,cb_bundle.pages[cb_selected].id)&&!strcmp(canvas_revision,cb_bundle.revision);
}
bool cb_display_spark_list_shown_locked(void){
    return cb_selected==CB_LOCAL_SPARK_LIST&&!fault&&!idle_sleep_recovery&&have_canvas&&driver.baseline_valid&&
        !cb_display_busy&&!last_frame_special&&!shown_panel&&!shown_tools&&!cb_display_is_standby_locked()&&
        (cb_display_requested==-1||cb_display_requested==CB_LOCAL_SPARK_LIST)&&!canvas_notice[0]&&
        !strcmp(canvas_page.id,"local-spark-list");
}
#endif
static cb_connection_tracker_t connection;
/* A transient recording card uses the verified header for its own tab.
 * Storage contention must never stall live text or display an old layout. */
static void recording_tabs(uint8_t *pixels,cb_page_kind_t kind){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
    uint32_t layout=cb_workspace_layout(&cb_bundle);
    bool configured=layout!=0;
    const uint8_t *tabs=layout==cb_bundle.version?cb_books_workspace_tabs_locked(NULL):NULL;
    xSemaphoreGive(cb_lock);
    if(configured)cb_record_ui_workspace_tabs(pixels,layout,tabs,kind);
    else if(kind==CB_OC)cb_record_ui_tabs(pixels,kind);
#else
    bool configured=cb_has_sections(&cb_bundle);
    bool same_header=configured&&have_canvas&&canvas_valid&&canvas_page.page==kind&&canvas_page.detail<0&&
        !strcmp(canvas_revision,cb_bundle.revision);
    xSemaphoreGive(cb_lock);
    if(!configured){if(kind==CB_OC)cb_record_ui_tabs(pixels,kind);return;}
    uint8_t *strip=pixels+98*66;
    if(same_header){memcpy(strip,canvas+98*66,56*66);return;}
    cb_record_ui_tabs(pixels,kind);
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
    int match=-1;
    for(unsigned i=0;i<cb_bundle.count;i++)
        if(cb_bundle.pages[i].page==kind&&cb_bundle.pages[i].detail<0){match=(int)i;break;}
    if(match>=0){
        uint8_t *source=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(source&&cb_frame_read(match,source))memcpy(strip,source+98*66,56*66);
        free(source);
    }
    xSemaphoreGive(cb_fs_lock);
#endif
}
/* Published under cb_lock; diagnostics describe commands and BUSY completion,
   never the number of optical flashes seen by a person. */
static const char *next_cold_reason="boot",*last_cold_reason="none",*last_mode="none";
static uint64_t last_duration_ms;
static unsigned last_activation_attempts;
static int last_changed_bytes=-1;
static bool last_cold_start,have_last_phases;
static uc8279_timings_t last_phases,prepare_phases;
#ifdef CB_BOARD_V3_NON_TOUCH
static const char *last_gc_reason="none";
static unsigned display_du_since_gc;
#endif

static uc8279_result_t display_frame_oriented(cb_orientation_t orientation){
    uc8279_result_t result=uc8279_display(&driver,frame,CB_FRAME_BYTES);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(result==UC8279_FULL||result==UC8279_DU||result==UC8279_UNCHANGED){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        shown_orientation=orientation;
        orientation_confirmed=true;
        if(result==UC8279_FULL){
            static const char *const reasons[]={
                [UC8279_GC_NONE]="none",[UC8279_GC_COLD]="cold",
                [UC8279_GC_RETAINED]="retained",[UC8279_GC_PERIODIC]="periodic",
                [UC8279_GC_LARGE_CHANGE]="large_change",[UC8279_GC_EXPLICIT]="explicit",
                [UC8279_GC_TRANSITION]="transition",
            };
            last_gc_reason=reasons[driver.timings.gc_reason];
            display_du_since_gc=0;
        }else if(result==UC8279_DU&&display_du_since_gc<UINT32_MAX)display_du_since_gc++;
        xSemaphoreGive(cb_lock);
    }
#else
    (void)orientation;
#endif
    return result;
}

static uc8279_result_t display_frame(void){
    return display_frame_oriented(CB_ORIENTATION_PORTRAIT);
}

static const char *prepare_state="not_attempted";
static uint64_t prepare_duration_ms;
static void phase_status(cJSON *out,const uc8279_timings_t *phases){
    cJSON_AddNumberToObject(out,"resetRegistersMs",(double)phases->reset_registers_ms);
    cJSON_AddNumberToObject(out,"baselineWriteMs",(double)phases->baseline_write_ms);
    cJSON_AddNumberToObject(out,"frameWriteMs",(double)phases->frame_write_ms);
    cJSON_AddNumberToObject(out,"frameWriteBytes",phases->frame_write_bytes);
    cJSON_AddNumberToObject(out,"powerOnMs",(double)phases->power_on_ms);
    cJSON_AddNumberToObject(out,"waveformBusyMs",(double)phases->waveform_busy_ms);
    cJSON_AddNumberToObject(out,"powerOffMs",(double)phases->power_off_ms);
}
static char preview_id[CB_ID],preview_revision[CB_REVISION];
static bool preview_standby;
void cb_display_spark_usb_status(cJSON *out){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(spark_ink_stage){
        cJSON *view=cJSON_AddObjectToObject(out,"sparkScreen");
        if(view){
            cJSON_AddStringToObject(view,"recordingId",spark_ink_id);
            cJSON_AddStringToObject(view,"stage",spark_ink_stage);
        }
    }
    xSemaphoreGive(cb_lock);
}
void cb_display_usb_status(cJSON *out){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_status_bar_usb_locked(out);
    if(preview_id[0]&&!fault&&!cb_record_active){cJSON *p=cJSON_AddObjectToObject(out,"displayPreview");cJSON_AddStringToObject(p,"role",preview_standby?"standby":"home");cJSON_AddStringToObject(p,"frameId",preview_id);cJSON_AddStringToObject(p,"bundleRevision",preview_revision);}
    cJSON_AddStringToObject(out,"displayPowerState",fault?"fault":wake_requested?"waking":standby_pending?"standby_pending":standby_asleep?"standby":powered?"awake":"off");
    cJSON_AddBoolToObject(out,"ocTabSelected",cb_display_oc_shown_locked());
    cJSON_AddStringToObject(out,"displayLastMode",last_mode);
#ifdef CB_BOARD_V3_NON_TOUCH
    cJSON_AddStringToObject(out,"displayLastGcReason",last_gc_reason);
    cJSON_AddNumberToObject(out,"displayDuSinceGc",display_du_since_gc);
#endif
    cJSON_AddStringToObject(out,"displayFailureStage",failure_stage);
    if(display_worker)cJSON_AddNumberToObject(out,"displayStackFreeBytes",uxTaskGetStackHighWaterMark(display_worker));
    cJSON_AddNumberToObject(out,"displayLastDurationMs",(double)last_duration_ms);
    cJSON_AddBoolToObject(out,"displayLastColdStart",last_cold_start);
    cJSON_AddNumberToObject(out,"displayLastActivationAttempts",last_activation_attempts);
    cJSON_AddNumberToObject(out,"displayLastChangedBytes",last_changed_bytes);
    cJSON_AddStringToObject(out,"displayLastColdReason",last_cold_reason);
    if(have_last_phases)phase_status(cJSON_AddObjectToObject(out,"displayLastPhases"),&last_phases);
    cJSON *preparation=cJSON_AddObjectToObject(out,"displayPrepare");
    cJSON_AddStringToObject(preparation,"state",prepare_state);
    if(strcmp(prepare_state,"not_attempted")){
        cJSON_AddNumberToObject(preparation,"durationMs",(double)prepare_duration_ms);phase_status(preparation,&prepare_phases);
    }
    xSemaphoreGive(cb_lock);
}
typedef struct {
    cb_record_ui_t ui;
    unsigned generation;
    bool special,status_only,live,recovering,reader_chrome,reader_fullscreen;
    int requested_page;
    const char *spark_id;
} refresh_guard_t;
static bool newer_page_locked(int page,const char *spark_id){
    if(cb_display_requested==-1)return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Every row shares the same list page index. Navigation may publish the
       target after input activity was observed, while composition owned TF. */
    if(spark_id)return cb_display_requested!=page||strcmp(spark_id,cb_local_spark_selection)!=0;
#else
    (void)spark_id;
#endif
    return page>=0&&cb_display_requested!=page;
}
static bool released_new_spark(const cb_record_ui_t *ui){
#ifdef CB_BOARD_V3_NON_TOUCH
    return ui->new_spark&&ui->card&&ui->follow&&ui->phase>=CB_UI_SAVING&&ui->phase<=CB_UI_RECEIVED;
#else
    (void)ui;return false;
#endif
}
static bool refresh_current(void *context){
    refresh_guard_t *guard=context;
    if(guard->recovering&&(cb_record_active||cb_audio_unsaved||cb_reconfiguring||cb_power_shutting_down()))return false;
    cb_record_ui_t latest=cb_record_ui_snapshot();
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool fresh=guard->generation==activity_generation&&
        !(!guard->special&&(guard->status_only||guard->recovering||guard->reader_chrome)&&cb_display_requested!=-1)&&
        !(guard->reader_chrome&&cb_books_fullscreen()!=guard->reader_fullscreen)&&
        !newer_page_locked(guard->requested_page,guard->spark_id)&&
        !(guard->special&&cb_record_ui_frame_superseded(&guard->ui,&latest));
    xSemaphoreGive(cb_lock);
    return fresh&&!(guard->special&&!guard->live&&guard->ui.follow&&!guard->ui.actions&&
                   !guard->ui.reading&&!released_new_spark(&guard->ui)&&cb_live_preview_ready());
}
static bool allowed(void){
    return cb_safe&&cb_now()<deadline;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static uint8_t reverse_bits(uint8_t byte){
    byte=(uint8_t)((byte>>4)|(byte<<4));
    byte=(uint8_t)(((byte&0xcc)>>2)|((byte&0x33)<<2));
    return (uint8_t)(((byte&0xaa)>>1)|((byte&0x55)<<1));
}
#endif

#ifdef CB_BOARD_V3_NON_TOUCH
enum {ANNOTATION_DIVIDER=450, ANNOTATION_TEXT=514, ANNOTATION_END=718, ANNOTATION_LINES=6};
static void reading_split_frame(uint8_t *pixels,const uint8_t *book,unsigned index,
                                const cb_record_ui_t *ui,bool live,bool retained){
    if(live){
        /* The native card keeps its complete page. Keep a bounded excerpt here;
           older bitmap previews use the original body coordinates. */
        const bool normal_native=ui->native_card&&!ui->compact_text;
        const unsigned body=234,leading=normal_native?34:30;
        const unsigned page_rows=normal_native?11:16;
        unsigned first=0,total=0;
        for(unsigned y=body;y<body+page_rows*leading;y++){
            for(unsigned x=6;x<60;x++)if(pixels[y*66+x]!=0xff){total=(y-body)/leading+1;break;}
        }
        if(!ui->native_card&&total>ANNOTATION_LINES)first=total-ANNOTATION_LINES;
        unsigned rows=(total-first)<ANNOTATION_LINES?(total-first):ANNOTATION_LINES;
        memmove(pixels+ANNOTATION_TEXT*66,pixels+(body+first*leading)*66,rows*leading*66);
        memset(pixels+(ANNOTATION_TEXT+rows*leading)*66,0xff,(ANNOTATION_END-ANNOTATION_TEXT-rows*leading)*66);
    }else if(!retained)memset(pixels+ANNOTATION_TEXT*66,0xff,(ANNOTATION_END-ANNOTATION_TEXT)*66);
    memcpy(pixels,book,ANNOTATION_DIVIDER*66);
    memset(pixels+ANNOTATION_DIVIDER*66,0xff,(ANNOTATION_TEXT-ANNOTATION_DIVIDER)*66);
    memset(pixels+ANNOTATION_END*66,0xff,(792-ANNOTATION_END)*66);
    memset(pixels+ANNOTATION_DIVIDER*66+5,0,56);
    if(ui->zhihu)cb_zhihu_explore_viewpoint(pixels,452);
    else{
        char number[22];
        snprintf(number,sizeof(number),"P %u",index+1);
        cb_ui_ascii_text(pixels,number,40,456);
    }
}
#endif

/* Keep CTF2/cache pixels logical top-down. Legacy has the FPC at the bottom
   and flips Y before the UC8279 rotates clockwise. V3 has the FPC at the top,
   so flipping X instead rotates the legacy output by 180 degrees. Apply after
   compositing overlays. Both transforms reverse themselves for canvas recovery. */
static void frame_for_panel(uint8_t *pixels){
    _Static_assert((int)CB_FRAME_BYTES==(int)UC8279_FRAME_BYTES,"Review board frame geometry");
#ifdef CB_BOARD_V3_NON_TOUCH
    _Static_assert(UC8279_WIDTH%8==0,"V3 mirror requires whole pixel bytes");
    for(unsigned y=0;y<UC8279_HEIGHT;y++){
        uint8_t *row=pixels+y*UC8279_STRIDE;
        for(unsigned left=0;left<(UC8279_STRIDE+1)/2;left++){
            unsigned right=UC8279_STRIDE-1-left;
            uint8_t first=reverse_bits(row[left]);
            row[left]=reverse_bits(row[right]);
            row[right]=first;
        }
    }
#else
    uint8_t row[UC8279_STRIDE];
    for(unsigned y=0;y<UC8279_HEIGHT/2;y++){
        uint8_t *top=pixels+y*UC8279_STRIDE;
        uint8_t *bottom=pixels+(UC8279_HEIGHT-1-y)*UC8279_STRIDE;
        memcpy(row,top,sizeof(row));memcpy(top,bottom,sizeof(row));memcpy(bottom,row,sizeof(row));
    }
#endif
}
#ifdef CB_BOARD_V3_NON_TOUCH
/* Compare the exact frames after all overlays, compact layout and the V3 X
   mirror. Only two complete opposite marker runs may differ anywhere. */
static bool only_spark_selection_moved(const uint8_t *old,const uint8_t *next){
    const size_t column=UC8279_STRIDE-1-CB_SPARK_MARK_BYTE;
    const uint8_t ink=reverse_bits(CB_SPARK_MARK_INK);
    unsigned added=0,removed=0,added_end=0,removed_end=0;
    for(unsigned y=0;y<UC8279_HEIGHT;y++,old+=UC8279_STRIDE,next+=UC8279_STRIDE){
        if(!memcmp(old,next,UC8279_STRIDE))continue;
        if(memcmp(old,next,column)||memcmp(old+column+1,next+column+1,UC8279_STRIDE-column-1))return false;
        if(old[column]==0xff&&next[column]==ink){
            if(added&&y!=added_end)return false;
            added++;added_end=y+1;
        }else if(old[column]==ink&&next[column]==0xff){
            if(removed&&y!=removed_end)return false;
            removed++;removed_end=y+1;
        }else return false;
    }
    return added==CB_SPARK_MARK_HEIGHT&&removed==CB_SPARK_MARK_HEIGHT;
}
#endif
/* A UI-only copy of the verified physical source; never a fresh read receipt.
 * Called under cb_lock before the handoff hides native-note evidence. */
bool cb_display_copy_handoff_locked(uint8_t *out,const cb_page_t *source,const char *rev){
    if(!out||!source||!rev||!baseline||cb_display_busy||fault||standby_notice||
       (!driver.baseline_valid&&!driver.retained_prepared))return false;
    bool exact=cb_display_context_valid&&!strcmp(cb_displayed.id,source->id)&&
       !strcmp(cb_displayed.thread_id,source->thread_id)&&!strcmp(cb_display_revision,rev);
    if(!exact){
        cb_page_t native;char native_rev[CB_REVISION];
        exact=cb_record_ui_handoff_locked(&native,native_rev)&&!strcmp(native.id,source->id)&&
           !strcmp(native.thread_id,source->thread_id)&&!strcmp(native_rev,rev);
    }
    if(!exact)return false;
    memcpy(out,baseline,CB_FRAME_BYTES);frame_for_panel(out);cb_status_bar_restore_canvas(out);return true;
}
static void display_off(bool idle_park,bool shutdown){
    idle_ink_verified=false;
    bool ok=true;
#ifdef CB_BOARD_V3_NON_TOUCH
    bool recover_sleep=false;
    retained_warm_until=0;
#else
    (void)idle_park;
#endif
    /* Called only while owning cb_hw_lock. Healthy controller cleanup receives
       its own bounded window even after a shutdown request; an uncertain/faulted
       controller is never sent more commands. Rail/IO cleanup runs regardless. */
    if(powered&&spi&&driver.initialized&&!driver.fault){
        uint64_t original_deadline=deadline;deadline=cb_now()+5000;
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool safe_to_rearm=idle_park&&!fault&&!idle_sleep_recovery&&
            driver.baseline_valid&&!driver.analog_on&&cb_safe&&!cb_power_shutting_down();
#endif
        if(!uc8279_sleep(&driver)){
#ifdef CB_BOARD_V3_NON_TOUCH
            failure_stage="sleep";
            recover_sleep=safe_to_rearm;
            if(!recover_sleep)fault=true;
#else
            fault=true;
#endif
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            cb_display_valid=false;cb_display_context_valid=false;
#ifdef CB_BOARD_V3_NON_TOUCH
            home_ink=oc_ink=home_notice_ink=false;
            have_canvas=canvas_reader=canvas_native_home=false;
            canvas_valid=canvas_context=false;
            preview_id[0]=ink_live_turn[0]=0;spark_ink_stage=NULL;
            last_frame_special=false;
            cb_books_hidden_locked();cb_record_ui_note_glass_locked(NULL);
#endif
            xSemaphoreGive(cb_lock);
            cb_error("EPD sleep unconfirmed; parking display controls");
        }
        deadline=original_deadline;
    }
    if(spi){if(spi_bus_remove_device(spi)==ESP_OK)spi=NULL;else ok=false;}
#ifdef CB_BOARD_V3_NON_TOUCH
    bool pins=ok&&(shutdown?cb_spi_shutdown():cb_spi_display_release());
#else
    bool pins=shutdown?cb_spi_shutdown():cb_spi_display_release();
#endif
    powered=false;uc8279_invalidate(&driver);
    next_cold_reason=cb_power_shutting_down()?"shutdown":cb_record_active?"recording":"failure";
    if(!ok||!pins){fault=true;cb_safe=false;cb_error("EPD cleanup unverified; remove all board power");}
#ifdef CB_BOARD_V3_NON_TOUCH
    if(recover_sleep){
        idle_sleep_recovery=!fault&&cb_safe&&!cb_power_shutting_down();
        if(!idle_sleep_recovery)fault=true;
    }
#endif
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_display_off(void){display_off(false,false);}
/* Only the power worker calls this with both hardware and storage locked. */
void cb_display_shutdown_off(void){display_off(false,true);}
#else
void cb_display_off(void){display_off(false,cb_power_shutting_down());}
#endif
static bool transfer(void *ctx,bool data,const uint8_t *bytes,size_t count){
    (void)ctx;if(!allowed()||!spi||!bytes||!count)return false;
    if(spi_device_acquire_bus(spi,portMAX_DELAY)!=ESP_OK)return false;
    if(gpio_set_level(HT_GPIO_EPD_DC,data)!=ESP_OK||gpio_set_level(HT_GPIO_EPD_CS_N,0)!=ESP_OK){spi_device_release_bus(spi);return false;}
    bool ok=true;
    while(count&&ok){size_t n=count>1024?1024:count;if(!allowed()){ok=false;break;}
        spi_transaction_t t={.length=n*8,.tx_buffer=bytes};
        ok=spi_device_polling_transmit(spi,&t)==ESP_OK;count-=n;bytes+=n;
    }
    ok=gpio_set_level(HT_GPIO_EPD_CS_N,1)==ESP_OK&&ok&&allowed();
    spi_device_release_bus(spi);if(!ok)failure_stage="transfer";return ok;
}
static bool reset(void *c,bool high){(void)c;return allowed()&&gpio_set_level(HT_GPIO_EPD_RES,high)==ESP_OK;}
static int busy(void *c){(void)c;return allowed()?gpio_get_level(HT_GPIO_EPD_BUSY):-1;}
static uint64_t now(void *c){(void)c;return cb_now();}
static void delay(void *c,unsigned ms){(void)c;uint64_t until=cb_now()+ms;while(cb_now()<until&&allowed())vTaskDelay(1);}
static bool start(void){
    if(fault||!allowed())return false;
    failure_stage="bus_start";if(!cb_spi_start())return false;
    gpio_config_t b={.pin_bit_mask=UINT64_C(1)<<HT_GPIO_EPD_BUSY,.mode=GPIO_MODE_INPUT};
    if(gpio_config(&b)!=ESP_OK)return false;
    powered=true;
    spi_device_interface_config_t device={.clock_speed_hz=1000000,.mode=0,.spics_io_num=-1,.queue_size=1};
    failure_stage="add_device";if(spi_bus_add_device(SPI2_HOST,&device,&spi)!=ESP_OK)return false;
    failure_stage="none";
    uc8279_io_t io={.write=transfer,.reset=reset,.busy=busy,.now_ms=now,.delay_ms=delay};
    uc8279_construct(&driver,io,baseline);
#ifdef CB_BOARD_V3_NON_TOUCH
    driver.row_buffer=display_rows;driver.row_buffer_bytes=sizeof(display_rows);
#endif
    driver.retained_ink=idle_ink_verified;idle_ink_verified=false;driver.continuous_session=true;driver.pixel_change_threshold=true;driver.power_off_after_update=true;driver.partial_window_updates=true;return true;
}
/* Called only by the display worker while holding cb_hw_lock. Preparing RAM
 * never blocks the PDM reader, changes pixels or creates a shown/context receipt.
 * A key arriving during admitted I/O drains that segment, then parks the rail. */
static void prepare_recording(const cb_record_ui_t *ui,unsigned generation){
    cb_pm_work_begin();uint64_t started=cb_now();deadline=started+5000;
    memset(&driver.timings,0,sizeof(driver.timings));
    bool ready=start()&&uc8279_prepare_retained(&driver)&&allowed();
    uc8279_timings_t phases=driver.timings;
    cb_record_ui_t latest=cb_record_ui_snapshot();
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool cancelled=cb_power_shutting_down()||manual_standby||generation!=activity_generation||
        !cb_record_active||!latest.follow||strcmp(latest.id,ui->id);
    xSemaphoreGive(cb_lock);
    if(!ready){
        /* A partial register/RAM/POF write has no valid controller baseline.
         * Cleanup still follows the existing pin/rail ordering, with no retry. */
        if(!strcmp(failure_stage,"none"))failure_stage="prepare";
        driver.fault=true;uc8279_invalidate(&driver);fault=true;cb_display_off();
        cb_error("EPD preparation failed; screen unconfirmed until reboot");
    }else if(cancelled){
        bool retain=driver.retained_prepared;
        cb_display_off();idle_ink_verified=retain&&!fault&&cb_safe;next_cold_reason="idle";
    }
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    prepare_state=!ready||fault?"failed":cancelled?"cancelled":"ready";
    prepare_duration_ms=cb_now()-started;prepare_phases=phases;
    if(!ready||fault){cb_display_valid=false;cb_display_context_valid=false;}
    xSemaphoreGive(cb_lock);cb_pm_work_end();
}
/* USB update ink is held while the ROM/stub owns the processor. The reply is
   sent only after BUSY has completed and the panel rail is safely off. */
static char maintenance_id[33];
enum { MAINTENANCE_PREPARE=1, MAINTENANCE_COMPLETE };
static unsigned maintenance_stage;
static bool maintenance_pending,maintenance_shown,maintenance_exit_requested;
static uint64_t maintenance_until;
static void maintenance_release_locked(void){
    maintenance_stage=0;maintenance_pending=false;maintenance_exit_requested=false;cb_reconfiguring=false;
    cb_display_requested=cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING?cb_selected:CB_BUILTIN_HOME;
    input_at=cb_now();activity_generation++;wake_requested=true;
    cb_pm_work_end();
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_update_back_locked(void){
    if(maintenance_stage!=MAINTENANCE_COMPLETE)return false;
    if(maintenance_pending)maintenance_exit_requested=true;
    else maintenance_release_locked();
    return true;
}
#endif
cJSON *cb_display_update_command(const char *json){
    cJSON *request=cJSON_Parse(json),*out=cJSON_CreateObject();
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItem(request,"operationId"));
    const char *stage=cJSON_GetStringValue(cJSON_GetObjectItem(request,"stage"));
    bool valid=id&&strlen(id)==32&&strspn(id,"0123456789abcdef")==32&&stage&&(!strcmp(stage,"prepare")||!strcmp(stage,"complete")||!strcmp(stage,"cancel"));
    if(!out){cJSON_Delete(request);return NULL;}
    cJSON_AddStringToObject(out,"type","update-screen");cJSON_AddNumberToObject(out,"version",1);
    cJSON_AddStringToObject(out,"operationId",valid?id:"");cJSON_AddStringToObject(out,"stage",valid?stage:"");
    const char *error=valid?NULL:"invalid";bool shown=false,wait=false;
    if(valid){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(!strcmp(stage,"cancel")){
            if(maintenance_stage&&strcmp(id,maintenance_id))error="identity_mismatch";
            else if(maintenance_stage)maintenance_release_locked();
        }else if(maintenance_stage){
            if(strcmp(id,maintenance_id)||maintenance_stage!=(unsigned)(!strcmp(stage,"prepare")?MAINTENANCE_PREPARE:MAINTENANCE_COMPLETE))error="busy";
            else shown=maintenance_shown;
        }else if(!display_worker||!cb_safe||fault||cb_record_active||cb_audio_unsaved||cb_reconfiguring||cb_display_busy||cb_power_shutting_down())error="busy";
        else{
            cb_reconfiguring=true;maintenance_stage=!strcmp(stage,"prepare")?MAINTENANCE_PREPARE:MAINTENANCE_COMPLETE;
            strcpy(maintenance_id,id);maintenance_pending=true;maintenance_shown=false;
            maintenance_until=cb_now()+600000;cb_pm_work_begin();wait=true;
        }
        xSemaphoreGive(cb_lock);
        if(wait){
            xTaskNotifyGive(display_worker);uint64_t end=cb_now()+62000;
            while(cb_now()<end){
                xSemaphoreTake(cb_lock,portMAX_DELAY);bool pending=maintenance_pending;shown=maintenance_shown;xSemaphoreGive(cb_lock);
                if(!pending)break;
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            if(!shown)error="display_unconfirmed";
        }
    }
    cJSON_AddBoolToObject(out,"shown",shown);if(error)cJSON_AddStringToObject(out,"error",error);
    cJSON_Delete(request);return out;
}
static bool ota_poll(void){
    static unsigned drawn;
    unsigned rev;
    if(!cb_ota_frame(NULL,&rev))return false;
    if(rev==drawn||!cb_safe||fault||cb_power_shutting_down()||xSemaphoreTake(cb_hw_lock,0)!=pdTRUE)return true;
    if(!cb_ota_frame(frame,&rev)){xSemaphoreGive(cb_hw_lock);return false;}
    cb_pm_work_begin();cb_display_busy=true;deadline=cb_now()+55000;
    frame_for_panel(frame);
    if(powered&&uc8279_plan(&driver,frame,CB_FRAME_BYTES).turnover_required)cb_display_off();
    bool ready=allowed()&&(powered||start());
    uc8279_result_t result=ready?display_frame():UC8279_FAILED;
    if(result==UC8279_FAILED&&ready){driver.fault=true;fault=true;cb_display_off();}
    if(result==UC8279_FULL||result==UC8279_DU||result==UC8279_UNCHANGED){
        drawn=rev;
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_display_valid=cb_display_context_valid=false;
        standby_pending=standby_asleep=standby_notice=standby_retained=false;
        home_ink=oc_ink=home_notice_ink=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        cb_books_hidden_locked();
#endif
        xSemaphoreGive(cb_lock);
        cb_ota_frame_shown(rev);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(result!=UC8279_UNCHANGED)atomic_store(&first_refresh_confirmed,true);
#endif
    }
    cb_display_busy=false;cb_pm_work_end();xSemaphoreGive(cb_hw_lock);return true;
}
static bool decode_maintenance_frame(const uint8_t *src,size_t length){
    size_t used=0,pos=0;
    while(pos<length&&used<CB_FRAME_BYTES){
        unsigned tag=src[pos++],n=(tag&127)+1;
        if(n>CB_FRAME_BYTES-used||(tag&128?1:n)>length-pos)return false;
        if(tag&128){memset(frame+used,src[pos++],n);}else{memcpy(frame+used,src+pos,n);pos+=n;}
        used+=n;
    }
    if(used!=CB_FRAME_BYTES||pos!=length)return false;
    frame_for_panel(frame);
    return true;
}
static bool maintenance_poll(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(maintenance_stage&&!maintenance_pending&&(cb_now()>=maintenance_until||cb_power_shutting_down()))maintenance_release_locked();
    unsigned stage=maintenance_stage;bool pending=maintenance_pending;
    xSemaphoreGive(cb_lock);
    if(!stage)return false;
    if(!pending||xSemaphoreTake(cb_hw_lock,0)!=pdTRUE)return true;
    cb_display_busy=true;deadline=cb_now()+55000;
    /* Start a fresh bounded controller session, even if normal reading was warm. */
    cb_display_off();deadline=cb_now()+55000;
    const bool preparing=stage==MAINTENANCE_PREPARE;
    const uint8_t *src=preparing?cb_update_prepare:cb_update_complete;
    size_t length=preparing?sizeof(cb_update_prepare):sizeof(cb_update_complete);
    bool decoded=decode_maintenance_frame(src,length);
    bool prepared=decoded&&!cb_power_shutting_down()&&allowed()&&!fault&&start();
    uc8279_result_t result=prepared?display_frame():UC8279_FAILED;
    bool ok=result!=UC8279_FAILED&&allowed();
    if(!ok&&prepared){driver.fault=true;uc8279_invalidate(&driver);fault=true;}
    cb_display_off();ok=ok&&!fault&&cb_safe;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_display_valid=false;cb_display_context_valid=false;preview_id[0]=0;
    have_canvas=canvas_reader=canvas_native_home=false;last_frame_special=false;ink_live_turn[0]=0;spark_ink_stage=NULL;home_ink=oc_ink=home_notice_ink=false;standby_pending=standby_asleep=standby_notice=standby_retained=false;
    maintenance_shown=ok;maintenance_pending=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(ok&&!preparing)cb_ota_replace_done_locked();
#endif
    if(!ok||maintenance_exit_requested)maintenance_release_locked();
    else if(!preparing)maintenance_until=cb_now()+4000;
    cb_display_busy=false;
    xSemaphoreGive(cb_lock);xSemaphoreGive(cb_hw_lock);
    return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
enum { POWER_GUIDE_REFRESH_MS = 8000, STARTUP_GUIDE_HOLD_MS = 1600 };
static bool shutdown_frame_pending,shutdown_frame_shown;
static uint64_t shutdown_frame_until;

static void compose_power_guide(bool booting){
    cb_record_ui_power_cover(frame,booting);
    (void)cb_phone_app_download_qr_draw(frame,296,576,172);
}
static bool startup_guide_idle(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool idle=!activity_generation&&!cb_record_active&&!cb_audio_unsaved&&!cb_reconfiguring;
    xSemaphoreGive(cb_lock);
    return idle&&cb_safe&&!fault&&!cb_power_shutting_down();
}
static uint64_t show_startup_guide(void){
    if(!startup_guide_idle()||xSemaphoreTake(cb_hw_lock,0)!=pdTRUE)return 0;
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE){xSemaphoreGive(cb_hw_lock);return 0;}
    uint64_t until=0;
    if(startup_guide_idle()){
        cb_pm_work_begin();cb_display_busy=true;deadline=cb_now()+POWER_GUIDE_REFRESH_MS;
        compose_power_guide(true);frame_for_panel(frame);
        bool ready=allowed()&&!cb_power_shutting_down()&&(powered||start());
        uc8279_result_t result=ready?display_frame():UC8279_FAILED;
        if(result==UC8279_FULL&&allowed()){
            /* This confirms working glass, not a Home or REC context. */
            atomic_store(&first_refresh_confirmed,true);
            until=cb_now()+STARTUP_GUIDE_HOLD_MS;
            puts("CB_STARTUP_GUIDE shown");
        }else{
            if(ready){
                driver.fault=true;
                if(driver.activations){fault=true;cb_error("EPD startup refresh failed; screen unconfirmed until reboot");}
            }
            cb_display_off();
        }
        cb_display_busy=false;cb_pm_work_end();
    }
    xSemaphoreGive(cb_fs_lock);xSemaphoreGive(cb_hw_lock);
    return until;
}

/* Power holds both locks when handing off; it drops them before the display
   worker acquires them and before waiting for the bounded request. */
bool cb_display_shutdown_request(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool accepted=display_worker&&frame&&cb_safe&&!fault;
    shutdown_frame_pending=accepted;
    if(accepted){
        shutdown_frame_until=cb_now()+POWER_GUIDE_REFRESH_MS;
        cb_imu_set_display_parked(false);
    }
    xSemaphoreGive(cb_lock);
    if(accepted)xTaskNotifyGive(display_worker);
    return accepted;
}
bool cb_display_shutdown_pending(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool pending=shutdown_frame_pending&&cb_now()<shutdown_frame_until;
    xSemaphoreGive(cb_lock);
    return pending;
}
void cb_display_shutdown_restore(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool restore=shutdown_frame_shown&&cb_safe&&!fault;
    shutdown_frame_pending=shutdown_frame_shown=false;
    if(restore){
        manual_standby=standby_pending=standby_asleep=standby_notice=standby_retained=false;
        wake_requested=true;input_at=cb_now();activity_generation++;
    }
    xSemaphoreGive(cb_lock);
    if(restore&&display_worker)xTaskNotifyGive(display_worker);
}
/* The worker holds cb_fs_lock through selection and hash-verified read. An
   ordinary standby frame can include tasks and is never shutdown artwork. */
static bool shutdown_cover_read(void){
    char owner[65];
    if(!cb_network_owner(owner)||!owner[0])return false;
    const unsigned flags=CB_THEME_COVER|CB_THEME_IMAGE;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    int index=cb_page_find(&cb_bundle,CB_SHUTDOWN_ARTWORK_FRAME_ID);
    bool custom=index>=0&&(cb_bundle.pages[index].appearance&flags)==flags;
    xSemaphoreGive(cb_lock);
    return custom&&cb_frame_read(index,frame);
}
static bool shutdown_frame_poll(void){
    if(!cb_display_shutdown_pending())return false;
    if(xSemaphoreTake(cb_hw_lock,0)!=pdTRUE)return true;
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE){xSemaphoreGive(cb_hw_lock);return true;}

    xSemaphoreTake(cb_lock,portMAX_DELAY);
    uint64_t until=shutdown_frame_until;
    bool admitted=shutdown_frame_pending&&cb_now()<until&&cb_power_shutting_down()&&
        cb_safe&&!fault&&!cb_record_active&&!cb_audio_unsaved&&!cb_reconfiguring;
    xSemaphoreGive(cb_lock);
    bool shown=false;
    if(admitted){
        cb_pm_work_begin();cb_display_busy=true;deadline=until;
        if(shutdown_cover_read()){
            cb_record_ui_shutdown_hint(frame);
        }else{
            compose_power_guide(false);
        }
        frame_for_panel(frame);
        bool ready=allowed()&&(powered||start());
        if(ready){
            driver.clean_transition=true;
            uc8279_result_t result=display_frame();
            driver.clean_transition=false;
            shown=result!=UC8279_FAILED&&result!=UC8279_SUPERSEDED&&allowed();
            if(!shown){driver.fault=true;fault=true;uc8279_invalidate(&driver);}
        }
        cb_display_busy=false;cb_pm_work_end();
    }
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    shutdown_frame_pending=false;
    shutdown_frame_shown=shown;
    if(shown||fault){
        cb_display_valid=cb_display_context_valid=false;
        home_ink=oc_ink=home_notice_ink=false;
        preview_id[0]=ink_live_turn[0]=0;spark_ink_stage=NULL;
        cb_books_hidden_locked();cb_record_ui_note_glass_locked(NULL);
    }
    xSemaphoreGive(cb_lock);
    xSemaphoreGive(cb_fs_lock);xSemaphoreGive(cb_hw_lock);
    if(shown&&!cb_power_shutting_down())cb_display_shutdown_restore();
    return true;
}
#endif
static bool diagnostics_refresh_current(void *unused){
    (void)unused;
    return !cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&!cb_reconfiguring&&
        !cb_pm_standby_pending()&&!cb_power_shutting_down();
}
static void diagnostics_mark(uint8_t *pixels){
    /* Keep the invert inside the physical margin. Applying twice restores the
       displayed image without replacing its navigation or reading context. */
    for(unsigned y=120;y<136;y++)for(unsigned x=62;x<64;x++)pixels[y*UC8279_STRIDE+x]^=255;
}
static cb_diag_result_t diagnostics_refresh(bool full){
    if(fault||!diagnostics_refresh_current(NULL))return fault?CB_DIAG_UNAVAILABLE:CB_DIAG_BUSY;
    if(!full&&(!powered||!driver.baseline_valid||!driver.partial_window_updates||
       driver.window_dirty||driver.du_since_gc+2>UC8279_MAX_DU))return CB_DIAG_FULL_REQUIRED;
    if(full&&!driver.baseline_valid&&!driver.retained_prepared&&!idle_ink_verified)return CB_DIAG_UNAVAILABLE;
    memcpy(frame,baseline,CB_FRAME_BYTES);
    cb_pm_work_begin();cb_display_busy=true;deadline=cb_now()+17000;
    uc8279_result_t result=UC8279_FAILED;
    if(allowed()&&(powered||start())){
        driver.force_full=full;
        driver.refresh_current=diagnostics_refresh_current;
        if(!full)diagnostics_mark(frame);
#ifdef CB_BOARD_V3_NON_TOUCH
        const cb_orientation_t orientation=shown_orientation;
#else
        const cb_orientation_t orientation=CB_ORIENTATION_PORTRAIT;
#endif
        result=display_frame_oriented(orientation);
        driver.force_full=false;driver.refresh_current=NULL;
        if(!full&&result==UC8279_DU){
            vTaskDelay(pdMS_TO_TICKS(180));
            diagnostics_mark(frame);
            result=display_frame_oriented(orientation);
        }
    }
    cb_diag_result_t outcome=CB_DIAG_DRIVER_ERROR;
    if(result==(full?UC8279_FULL:UC8279_DU))outcome=CB_DIAG_APPLIED;
    else if(result==UC8279_SUPERSEDED)outcome=CB_DIAG_BUSY;
    else if(result==UC8279_FAILED){
        driver.fault=true;fault=true;cb_display_off();
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_display_valid=cb_display_context_valid=false;
        cb_books_hidden_locked();
        xSemaphoreGive(cb_lock);
        cb_error("EPD diagnostic refresh failed; screen unconfirmed until reboot");
    }
    cb_display_busy=false;cb_pm_work_end();
    return outcome;
}
static bool diagnostics_poll(void){
    if(!cb_diagnostics_display_pending()||xSemaphoreTake(cb_hw_lock,0)!=pdTRUE)return false;
    bool full;
    bool pending=cb_diagnostics_display_take(&full);
    if(pending)cb_diagnostics_display_complete(diagnostics_refresh(full));
    xSemaphoreGive(cb_hw_lock);
    return pending;
}
void cb_display_task(void *cold_boot){
    (void)cold_boot;display_worker=xTaskGetCurrentTaskHandle();
    baseline=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    frame=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    canvas=heap_caps_malloc(CB_FRAME_BYTES+TOOLS_FOOTER_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!baseline||!frame||!canvas){free(baseline);free(frame);free(canvas);baseline=frame=canvas=NULL;display_worker=NULL;cb_error("EPD PSRAM frame allocation failed");vTaskDelete(NULL);return;}
    /* Footer snapshots are copied by this task; scanout only uses the frame bytes. */
    uint8_t *tools_footer_base=canvas+CB_FRAME_BYTES;
    memset(tools_footer_base,0,TOOLS_FOOTER_BYTES);
    bool canvas_reader_fullscreen=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    char saved_spark_id[CB_ID]={0};
    unsigned saved_revision=0;
    enum { SPARK_RETRY_MS=250, SPARK_RETRY_WINDOW_MS=2500 };
    unsigned home_save_revision=0;
    unsigned reminder_shown=UINT32_MAX;
    uint64_t saved_spark_retry=0,saved_spark_until=0;
    bool startup_guide=cold_boot!=NULL;
    uint64_t startup_until=0;
#endif
    for(;;){
#ifdef CB_BOARD_V3_NON_TOUCH
        if(cb_books_chrome_drawing){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            cb_books_chrome_drawing=false;
            xSemaphoreGive(cb_lock);
        }
#endif
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(cb_pm_standby()?1000:cb_pm_idle()?100:20));
#ifdef CB_BOARD_V3_NON_TOUCH
        if(shutdown_frame_poll()){startup_guide=false;startup_until=0;continue;}
#endif
        bool reserved=maintenance_poll();
        if(!reserved){cb_status_bar_poll();reserved=ota_poll()||diagnostics_poll();}
        if(reserved){
#ifdef CB_BOARD_V3_NON_TOUCH
            startup_guide=false;startup_until=0;
#endif
            continue;
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        if(startup_guide){startup_guide=false;startup_until=show_startup_guide();}
        if(startup_until){
            if(cb_now()<startup_until&&startup_guide_idle())continue;
            startup_until=0;
        }
#endif
        cb_live_preview_poll();cb_cloud_ui_poll();
        cb_connection_view_t view={.state=cb_network_connection_state(),.pending=cb_storage_ready?0:4};
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(cb_record_ui_take_late_wake_locked())display_late_spark_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
        cb_imu_set_display_parked(motion_wake_ready_locked());
        const bool resume_spark_open=cb_local_spark_open_pending_locked();
#endif
        view.recording_ready=cb_safe&&cb_storage_ready&&cb_memory_ok;view.toggle=cb_mode==CB_TOGGLE;
        xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(resume_spark_open)cb_local_spark_resume_open(pdMS_TO_TICKS(20));
#endif
        cb_connection_observe(&connection,view,cb_now());
        unsigned tools_view=cb_tools_view();
        unsigned panel_revision=cb_panel_revision();
        if(tools_view&&!shown_tools)cb_display_activity();
        cb_record_ui_t ui=cb_record_ui_snapshot();
        if(!cb_record_active&&!cb_audio_unsaved){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            int returned=cb_record_ui_note_return_locked(&cb_bundle);
            if(returned>=0){cb_selected=returned;cb_display_requested=returned;}
            xSemaphoreGive(cb_lock);ui=cb_record_ui_snapshot();
        }
        if(cb_record_active&&ui.phase==CB_UI_RECORDING&&tools_view>=3&&tools_view<=7)tools_view=4;
        bool disconnected=view.state==CB_CONNECTION_WIFI_CONNECTING||view.state==CB_CONNECTION_UNCONFIGURED;
        bool ink_has_live_text=ui.id[0]&&!strcmp(ink_live_turn,ui.id);
        bool allow_new_spark_wait=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        allow_new_spark_wait=true;
        if(ui.reading&&ui.follow&&!ui.card&&!cb_record_active&&ui.phase>=CB_UI_SAVED&&cb_live_preview_ready()){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            cb_record_ui_reading_text_locked(ui.id);
            xSemaphoreGive(cb_lock);
        }
        const uint64_t spark_now=cb_now();
        if(ui.home_spark&&ui.card&&ui.focused&&ui.follow&&!ui.actions&&!tools_view&&!panel_revision&&
           !cb_record_active&&!cb_audio_unsaved&&home_save_revision!=ui.revision&&
           (ui.phase==CB_UI_SAVED||ui.phase==CB_UI_RECEIVED)&&!ink_has_live_text&&!cb_live_preview_ready()){
            home_save_revision=saved_revision=ui.revision;
            strcpy(saved_spark_id,ui.id);
            saved_spark_retry=spark_now;saved_spark_until=spark_now+SPARK_RETRY_WINDOW_MS;
        }
        if(saved_spark_id[0]&&spark_now>=saved_spark_retry){
            if(spark_now>saved_spark_until)saved_spark_id[0]=0;
            else {
                cb_local_spark_open_t outcome=cb_local_spark_after_save(saved_spark_id,saved_revision);
                if(outcome==CB_LOCAL_SPARK_RETRY)saved_spark_retry=spark_now+SPARK_RETRY_MS;
                else saved_spark_id[0]=0;
                if(outcome==CB_LOCAL_SPARK_OPENED)ui=cb_record_ui_snapshot();
            }
        }
#endif
        bool receiver_wait=(allow_new_spark_wait||!ui.new_spark) && ui.phase==CB_UI_SAVED && view.state!=CB_CONNECTION_ONLINE && !disconnected &&
                           cb_now()-ui.released_at>=3000;
        bool pending_text=(allow_new_spark_wait||!ui.new_spark)&&!ui.ask&&!ui.oc&&(ui.phase==CB_UI_SAVED||ui.phase==CB_UI_RECEIVED) &&
                          cb_now()-ui.released_at>=8000;
        bool local_home_saved=ui.home_spark&&ui.phase==CB_UI_SAVED&&!cb_settings_upload_allowed();
        if(ui.card && (ui.offline_notice || pending_text || receiver_wait || local_home_saved || (disconnected && (ui.phase==CB_UI_SAVED || ui.phase==CB_UI_RECEIVED))) && !tools_view){
            bool has_text=ink_has_live_text||cb_live_preview_ready();
            cb_offline_notice_t notice=CB_OFFLINE_NONE;
            if(local_home_saved)notice=CB_OFFLINE_LOCAL;
            else if(disconnected)notice=cb_settings_upload_allowed()?CB_OFFLINE_QUEUED:CB_OFFLINE_LOCAL;
            else if(receiver_wait && cb_settings_upload_allowed())notice=CB_OFFLINE_RECEIVER;
            else if(pending_text && cb_settings_upload_allowed())notice=CB_TRANSCRIPT_PENDING;
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(cb_record_ui_offline_locked(ui.id,notice,has_text,cb_audio_unsaved)){
#ifdef CB_BOARD_V3_NON_TOUCH
                if(ui.new_spark&&!ui.writing_requested){
                    strcpy(saved_spark_id,ui.id);
                    saved_revision=cb_record_ui_snapshot_locked().revision;
                    saved_spark_retry=cb_now();saved_spark_until=saved_spark_retry+SPARK_RETRY_WINDOW_MS;
                }
#endif
                /* Temporary REC overlays never replace the underlying page selection. */
                if(ui.append_note && ui.thread[0] && cb_selected!=CB_READING &&
                   !(cb_selected>=0 && (unsigned)cb_selected<cb_bundle.count && cb_bundle.pages[cb_selected].detail>=0 &&
                     !strcmp(cb_bundle.pages[cb_selected].thread_id,ui.thread))){
                    for(unsigned i=0;i<cb_bundle.count;i++)
                        if(cb_bundle.pages[i].detail==0 && !strcmp(cb_bundle.pages[i].thread_id,ui.thread)){
                            cb_selected=(int)i;break;
                        }
                }
                if(cb_selected==CB_READING)cb_books_capture_discarded();
                cb_display_requested=cb_selected;
            }
            xSemaphoreGive(cb_lock);
            ui=cb_record_ui_snapshot();
        }
        bool capturing=cb_record_active&&(ui.phase==CB_UI_STARTING||ui.phase==CB_UI_RECORDING);
        if(ui.card&&ui.phase==CB_UI_FAILED){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(cb_record_ui_expire_locked(ui.id,cb_audio_unsaved)){
                if(!strcmp(cb_notice,"OUTBOX FULL")||!strcmp(cb_notice,"RECORDING FAILED"))cb_notice[0]=0;
                cb_display_requested=cb_selected;
            }
            xSemaphoreGive(cb_lock);ui=cb_record_ui_snapshot();
        }
        bool reading_capture=ui.reading&&cb_record_active&&!ui.card;
        bool special=capturing||ui.card||reading_capture;
        /* Capability is known before the live handshake. LAN/bitmap, offline,
         * paused uploads and provider/storage failures keep their feedback. */
        bool quiet_text=ui.follow&&!ui.reading&&!ui.failure&&cb_settings_upload_allowed()&&
            cb_live_text_expected()&&!cb_live_preview_ready();
        bool offline_saving=disconnected && ui.card && !ui.reading && ui.phase==CB_UI_SAVING &&
            !ui.actions && !ui.failure && !tools_view && !ink_has_live_text && !cb_live_preview_ready()&&
            !released_new_spark(&ui);
        bool continuation_wait=ui.continuation&&ui.follow&&!ui.failure&&!ui.actions&&!cb_live_preview_ready();
        if(cb_power_shutting_down()||!cb_safe||(cb_record_active&&!special))continue;
#ifndef CB_BOARD_V3_NON_TOUCH
        if(fault)continue;
#endif
        if(xSemaphoreTake(cb_hw_lock,0)!=pdTRUE)continue;
        if(cb_power_shutting_down()){xSemaphoreGive(cb_hw_lock);continue;}
#ifdef CB_BOARD_V3_NON_TOUCH
        if(fault){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            bool retry=fault_retry_armed&&fault_retry_requested&&cb_safe&&!cb_reconfiguring;
            if(retry){
                fault_retry_armed=fault_retry_requested=false;
                fault_retry_used=true;fault=false;
                if(!special&&cb_display_requested==-1)
                    cb_display_requested=cb_selected==-1?CB_BUILTIN_HOME:cb_selected;
            }
            xSemaphoreGive(cb_lock);
            if(!retry){xSemaphoreGive(cb_hw_lock);continue;}
        }
#endif
        /* Recording cards, cached shelves and explicit built-in frames can
           paint from memory. File-backed pages still need the filesystem. */
        bool filesystem_locked=!special&&xSemaphoreTake(cb_fs_lock,0)==pdTRUE;
        xSemaphoreTake(cb_lock,portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
        flush_spark_repaint_locked();
#endif
        int index=cb_display_requested;
        bool reader_chrome=false;
        bool reader_fullscreen=false;
        bool cached_shelf=false,cached_annotation=false,builtin_awake=false,orientation_cached=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        const cb_orientation_t desired_orientation=requested_orientation;
        const bool orientation_ready=cb_now()>=orientation_retry_at;
        if(index==-1&&filesystem_locked&&have_canvas&&canvas_reader&&!last_frame_special&&
           !panel_revision&&!tools_view&&!wake_requested&&!idle_sleep_recovery&&
           !cb_display_is_standby_locked()&&!cb_pm_standby_pending()&&!cb_display_busy&&
           !cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&!cb_reconfiguring&&
           !display_local_idle_locked(panel_revision,tools_view)&&
           cb_books_immersive_repaint_locked(canvas_reader_fullscreen)){
            index=CB_READING;
            reader_chrome=true;
            reader_fullscreen=cb_books_fullscreen();
        }
        const bool orientation_due=have_canvas&&orientation_ready&&!special&&!panel_revision&&!tools_view&&
            !cb_display_is_standby_locked()&&!cb_pm_standby_pending()&&!idle_sleep_recovery&&
            !cb_record_active&&!cb_audio_unsaved&&!cb_rec_pressed&&!cb_reconfiguring&&desired_orientation!=shown_orientation;
        /* A built-in text page needs the shared glyph decoder before it can
           rotate into the wider layout. Retry without repainting stale pixels. */
        const bool reflow_needed=canvas_reader&&canvas_page.detail>0&&
            desired_orientation!=CB_ORIENTATION_PORTRAIT&&!strcmp(canvas_page.thread_id,"continue_novel");
        orientation_cached=orientation_due&&index==-1&&!wake_requested&&(!reflow_needed||filesystem_locked);
#else
        const bool orientation_due=false;
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
        if(index==-1&&filesystem_locked&&cb_books_shelf_refresh_pending_locked())
            index=cb_display_requested=CB_READING;
        cached_shelf=!special&&!filesystem_locked&&index==CB_READING&&cb_books_cached_shelf_locked(NULL,NULL,NULL);
        cached_annotation=!special&&!filesystem_locked&&index==CB_READING&&ui.reading&&!ui.follow&&
            last_frame_special&&canvas_reader&&have_canvas&&cb_books_cached_reading_locked(&canvas_page,canvas_revision);
        builtin_awake=!special&&cb_builtin_request(index)&&!wake_requested&&!manual_standby&&
            !standby_retained&&!standby_asleep&&!standby_notice&&!idle_sleep_recovery&&
            !display_local_idle_locked(panel_revision,tools_view);
#endif
        if(!special&&!filesystem_locked&&!cached_shelf&&!cached_annotation&&!builtin_awake&&!orientation_cached){
#ifdef CB_BOARD_V3_NON_TOUCH
            const bool visible=wake_requested||(!manual_standby&&cb_books_user_page_pending_locked())||
                (!idle_sleep_recovery&&!manual_standby&&!standby_asleep&&
                !standby_retained&&!standby_notice&&
                !display_local_idle_locked(panel_revision,tools_view));
            if(visible&&display_request_locked(index)){
                /* Queue for the next storage handoff instead of probing only
                   between scheduled display iterations. Keep HW → FS order. */
                xSemaphoreGive(cb_lock);
                filesystem_locked=xSemaphoreTake(cb_fs_lock,pdMS_TO_TICKS(50))==pdTRUE;
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                index=cb_display_requested;
                if(filesystem_locked&&(cb_power_shutting_down()||!cb_safe||cb_record_active||
                   cb_record_ui_snapshot_locked().card||!display_request_locked(index))){
                    xSemaphoreGive(cb_fs_lock);filesystem_locked=false;
                }
            }
#endif
            if(!filesystem_locked){xSemaphoreGive(cb_lock);xSemaphoreGive(cb_hw_lock);continue;}
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        /* A page already requested by the reader can outlive the idle clock
           while storage is busy. Its retry resumes after the handoff. */
        const bool reader_page_wait=!special&&!manual_standby&&cb_books_user_page_pending_locked();
        if(reader_page_wait&&(idle_sleep_recovery||standby_retained||standby_asleep||standby_notice))
            wake_requested=true;
        if(idle_sleep_recovery){
            if(!wake_requested){
                xSemaphoreGive(cb_lock);
                if(filesystem_locked)xSemaphoreGive(cb_fs_lock);
                xSemaphoreGive(cb_hw_lock);continue;
            }
            if(index==-1&&!special)
                index=cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING||
                    cb_selected==CB_LOCAL_SPARK||cb_selected==CB_LOCAL_SPARK_LIST?cb_selected:CB_BUILTIN_HOME;
        }
#endif
        bool local_idle=display_local_idle_locked(panel_revision,tools_view);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(reader_page_wait)local_idle=false;
#endif
        /* The retained Home reminder is a status-only repaint of the same
           canvas. Automatic idle otherwise preserves the current ink. */
        bool reminder_due=false,reminder_idle=false,shuffle_due=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        const unsigned reminder_slot=cb_now()/(30*60*1000);
        const bool pocket_home=cb_pm_standby_pending()&&cb_display_home_navigation_locked()&&!manual_standby;
        shuffle_due=home_shuffle_due_locked(!pocket_home&&index==-1&&!special&&!panel_revision&&!tools_view&&
            cb_display_home_shake_ready_locked())&&filesystem_locked;
        reminder_due=!pocket_home&&filesystem_locked&&reminder_slot!=reminder_shown&&home_ink&&canvas_native_home&&
            index==-1&&!special&&!panel_revision&&!tools_view&&!manual_standby&&!standby_notice&&
            !cb_notice[0]&&!cb_rec_pressed&&!cb_audio_unsaved&&!cb_reconfiguring;
        reminder_idle=reminder_due&&standby_retained&&!wake_requested;
#endif
        bool retain_idle=!wake_requested&&!manual_standby&&!standby_notice&&(standby_retained||local_idle);
        bool expire_warm=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        expire_warm=standby_retained&&retained_warm_until&&(pocket_home||cb_now()>=retained_warm_until);
#endif
        if((retain_idle&&!reminder_idle)||(wake_requested&&!manual_standby&&expire_warm)){
            bool first_park=!standby_retained;
            bool park=first_park||expire_warm;standby_pending=park;
            /* No pixels are changing: REC may still freeze the confirmed
               page during parking. A wake racing expiry remains pending. */
            if(park)cb_pm_work_begin();
            if(first_park)cb_record_ui_idle_locked();
            xSemaphoreGive(cb_lock);
            if(filesystem_locked)xSemaphoreGive(cb_fs_lock);
            if(park){
                bool retain=driver.initialized&&(driver.baseline_valid||driver.retained_prepared)&&!driver.fault;
#ifdef CB_BOARD_V3_NON_TOUCH
                /* Short revisits may use verified controller RAM. At expiry
                   sleep/detach only the display; the TF keeps its lease/rail. */
                bool warm=!pocket_home&&!expire_warm&&powered&&retain&&driver.baseline_valid&&!driver.analog_on&&
                    !driver.window_dirty&&!idle_sleep_recovery&&cb_safe&&cb_spi_card_ready();
                if(warm)retained_warm_until=cb_now()+CB_DISPLAY_TF_WARM_MS;
                else display_off(true,false);
                retain=retain&&!idle_sleep_recovery;
#else
                display_off(true,cb_power_shutting_down());
#endif
                idle_ink_verified=retain&&!fault&&cb_safe;next_cold_reason="idle";
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                standby_retained=standby_asleep=!fault;standby_pending=false;
#ifdef CB_BOARD_V3_NON_TOUCH
                cb_imu_set_display_parked(motion_wake_ready_locked());
#endif
                xSemaphoreGive(cb_lock);
                cb_pm_work_end();
            }
            xSemaphoreGive(cb_hw_lock);continue;
        }
        /* V3 retains ink while asleep, then cleans it on the first repaint.
           Other boards can resume their retained canvas without a refresh. */
        if(standby_retained&&wake_requested){
            standby_retained=false;
#ifdef CB_BOARD_V3_NON_TOUCH
            retained_warm_until=0;
#endif
            if(!clean_wake)standby_asleep=wake_requested=false;
        }
        bool show_waking_record=false,immediate_question=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        show_waking_record=record_wake_id[0]&&!strcmp(record_wake_id,ui.id);
        immediate_question=ui.ask;
#endif
        bool hold_without_text=!ui.repeat&&!immediate_question&&((quiet_text&&capturing&&ui.phase==CB_UI_STARTING) ||
            (!show_waking_record&&(continuation_wait||(offline_saving&&cb_now()-ui.released_at<650))));
        if(hold_without_text&&!manual_standby){
            bool prepare=capturing&&!powered&&idle_ink_verified;
            unsigned generation=activity_generation;
            xSemaphoreGive(cb_lock);
            if(filesystem_locked)xSemaphoreGive(cb_fs_lock);
            if(prepare)prepare_recording(&ui,generation);
            xSemaphoreGive(cb_hw_lock);continue;
        }
        // A background bundle may update the cache, but cannot dismiss the cover.
        if(local_idle||(standby_notice&&!wake_requested))index=-1;
        if(!local_idle&&!standby_notice&&last_frame_special&&!special&&index==-1){
            if(cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING
#ifdef CB_BOARD_V3_NON_TOUCH
                ||cb_selected==CB_LOCAL_SPARK||cb_selected==CB_LOCAL_SPARK_LIST
#endif
                )index=cb_selected;
            else index=CB_BUILTIN_HOME;
        }
        bool connection_due=cb_connection_due(&connection,cb_now());
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Redraw only the visible Home. Do not interrupt a modal, retained ink,
           temporary notice, or a pending navigation request. */
        if(index==-1&&!special&&!local_idle&&!standby_notice&&!panel_revision&&!tools_view&&
           have_canvas&&canvas_page.page==CB_HOME&&!canvas_page.appearance&&!canvas_notice[0]){
            if(canvas_native_home&&(connection_due||wake_requested)){
                if(cb_selected==CB_BUILTIN_HOME||(cb_selected==-1&&!cb_bundle.count))index=CB_BUILTIN_HOME;
                else if(cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count){
                    const cb_page_t *home=&cb_bundle.pages[cb_selected];
                    if(home->page==CB_HOME&&!home->appearance&&
                       (canvas_native_home||!strcmp(home->id,canvas_page.id)))index=cb_selected;
                }
            }
        }
#endif
        cb_page_t page={0};char revision[CB_REVISION]={0},notice[40]={0};
        strcpy(notice,cb_notice);
        bool standard=index>=0&&(unsigned)index<cb_bundle.count;
        bool reading=index==CB_READING;
        bool local_spark=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        char local_spark_id[CB_ID];
        local_spark=index==CB_LOCAL_SPARK||index==CB_LOCAL_SPARK_LIST;
        if(local_spark)strcpy(local_spark_id,cb_local_spark_selection);
#endif
        bool explicit_request=!special&&display_request_locked(index);
        int requested_page=-1;
        const char *requested_spark_id=NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(explicit_request&&(standard||local_spark)){
            requested_page=index;
            if(local_spark)requested_spark_id=local_spark_id;
        }
#endif
        uint64_t active_at=input_at;
        bool restoring=wake_requested;
        bool wake_hint_due=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        bool physical_wake=restoring&&key_wake_pending;
        bool show_wake_hint=false;
        wake_hint_due=wake_hint_until&&cb_now()>=wake_hint_until&&!local_idle&&!standby_notice&&!special;
#endif
        bool idle_due=(powered||manual_standby)&&local_idle&&!explicit_request&&!restoring&&!reminder_idle;
        bool standby_frame=!cb_record_active&&!explicit_request&&!restoring&&(idle_due||standby_notice);
        bool standby_refresh=idle_due&&!standby_notice;
        bool ambient_due=powered&&!cb_record_active&&!standby_frame&&cb_now()-active_at<120000&&cb_status_bar_due();
        const bool other_status_due=(panel_revision!=shown_panel&&!standby_frame)||
            (tools_view!=shown_tools&&!standby_frame)||connection_due||restoring||standby_refresh||
            wake_hint_due||orientation_due||reminder_due||shuffle_due||(standby_notice&&cb_status_bar_cover_due());
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Defer only an ordinary Home clock tick. Keep the prior shown time
           until a real content/status repaint can carry the new clock. */
        if(ambient_due&&!other_status_due&&!explicit_request&&!special&&!panel_revision&&!tools_view&&
           have_canvas&&canvas_native_home&&!notice[0]&&!canvas_notice[0]&&driver.baseline_valid&&
           driver.du_since_gc>=UC8279_MAX_DU&&cb_status_bar_clock_only_locked()&&
           !cb_record_ui_completion_hint_locked(&canvas_page,canvas_revision))
            ambient_due=false;
#endif
        bool status_only=!explicit_request&&(other_status_due||ambient_due);
        bool first_local_home=!have_canvas&&status_only&&index==-1&&cb_selected<0&&!cb_bundle.count&&!standby_frame;
        bool native_home=!special&&(first_local_home||(explicit_request&&(index==CB_BUILTIN_HOME||
            (standard&&!cb_has_sections(&cb_bundle)&&cb_bundle.pages[index].page==CB_HOME&&!cb_bundle.pages[index].appearance&&
             (!strcmp(cb_bundle.pages[index].id,"home")||!strncmp(cb_bundle.pages[index].id,"home-roam-",10))))));
#ifdef CB_BOARD_V3_NON_TOUCH
        if(explicit_request&&standard&&cb_bundle.pages[index].page==CB_HOME&&
           cb_bundle.pages[index].detail<0&&!cb_bundle.pages[index].appearance)
            native_home=true;
        const bool current_home=have_canvas&&home_ink&&canvas_native_home;
        cb_home_choice_t home_choice=native_home&&!current_home?(cb_home_choice_t){.next_page=CB_THINKING}:shown_home_choice;
        if(native_home){
            strcpy(home_choice.explore_pin,cb_zhihu_explore_pin_locked());
            if(!home_choice.explore_pin[0]&&home_selection==CB_HOME_SLOT_EXPLORE)home_selection=CB_HOME_SLOT_NONE;
            home_choice.slot=home_selection;
        }
        const bool retain_home_cards=native_home&&current_home;
        const bool draw_spark_reminder=shuffle_due||reminder_due||(native_home&&!current_home);
        const bool draw_other_home_cards=shuffle_due||(native_home&&filesystem_locked);
#endif
        if(native_home&&!canvas_native_home)local_home_focus=0;
#ifndef CB_BOARD_V3_NON_TOUCH
        unsigned home_focus=local_home_focus;
#endif
        bool requested=standby_frame?status_only:special?(!last_frame_special||shown_ui_revision!=ui.revision||status_only):explicit_request||status_only;
        unsigned frame_generation=activity_generation;
        cb_page_kind_t builtin_kind=status_only&&have_canvas?canvas_builtin:local_spark?CB_INSPIRATION:cb_builtin_kind(index);
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool paint_tabs=requested&&!special&&!status_only&&!standby_frame&&!reading_capture;
        uint32_t tabs_layout=paint_tabs?cb_workspace_layout(&cb_bundle):0;
        const bool matching_tab_art=tabs_layout==cb_bundle.version||
            (!tabs_layout&&!cb_has_sections(&cb_bundle));
        const uint8_t *workspace_tabs=paint_tabs&&matching_tab_art?cb_books_workspace_tabs_locked(NULL):NULL;
        cb_explore_view_t explore={0};
        const bool native_explore=paint_tabs&&index==CB_BUILTIN_EXPLORE;
        const bool explore_enabled=cb_workspace_explore(tabs_layout);
        if(native_explore)explore=cb_zhihu_explore_view_locked();
        else if(explore_enabled&&standard&&cb_bundle.pages[index].page==CB_CUSTOM1&&
                cb_bundle.pages[index].detail>=0&&!strncmp(cb_bundle.pages[index].thread_id,"zhx_",4)){
            const char *id=cb_bundle.pages[index].thread_id+4;
            if(cb_zhihu_question_id(id)){
                explore=cb_zhihu_explore_view_locked();
                strcpy(explore.question,id);
                explore.pinned=!strcmp(id,cb_zhihu_explore_pin_locked());
            }
        }
#endif
        if(requested){
            if(special||status_only){
                if(have_canvas){page=canvas_page;strcpy(revision,canvas_revision);}
                else {page.page=CB_HOME;page.detail=-1;}
                if(!special)cb_connection_attempt(&connection,cb_now());
            }else{
                if(standard){page=cb_bundle.pages[index];strcpy(revision,cb_bundle.revision);}
                else {page.page=builtin_kind;page.detail=-1;}
                cb_display_requested=-1;
            }
            standby_pending=standby_frame;
#ifdef CB_BOARD_V3_NON_TOUCH
            cb_books_chrome_drawing=reader_chrome;
            if(shuffle_due)home_shuffle.deadline=0;
#endif
            cb_pm_work_begin();cb_display_busy=true;
        }
        xSemaphoreGive(cb_lock);
        bool read_ok=true,theme_cover=false,live_preview=false,retained_live=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        bool local_spark_drawn=false,reading_split=false;
#endif
        unsigned cloud_version=cb_cloud_ui_version();unsigned appearance=0;
        char candidate_id[CB_ID]={0},candidate_revision[CB_REVISION]={0};
        if(requested){
#ifdef CB_BOARD_V3_NON_TOUCH
            /* The filesystem lock keeps the captured layout and verified first list
               in the same cache revision. A cached repaint needs neither read. */
            if(paint_tabs&&matching_tab_art&&!workspace_tabs&&filesystem_locked)
                workspace_tabs=cb_books_workspace_tabs_locked(frame);
#endif
            if(reading_capture){
                bool cached_reading=have_canvas&&canvas_page.detail>=0;
#ifdef CB_BOARD_V3_NON_TOUCH
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                cached_reading=cached_reading&&(ui.zhihu?cb_zhihu_explore_annotation_locked(&canvas_page):
                    canvas_reader&&cb_books_cached_reading_locked(&canvas_page,canvas_revision));
                xSemaphoreGive(cb_lock);
#else
                cached_reading=cached_reading&&canvas_reader;
#endif
                if(cached_reading){
                    memcpy(frame,canvas,CB_FRAME_BYTES);
                }else{
                    /* The annotation menu covered the page. Read the same book
                       page without waiting behind the audio writer. */
                    bool locked=!ui.zhihu&&xSemaphoreTake(cb_fs_lock,0)==pdTRUE;
                    bool loaded=locked&&cb_books_frame_locked(frame,&page,revision)&&page.detail>=0;
                    if(locked)xSemaphoreGive(cb_fs_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
                    xSemaphoreTake(cb_lock,portMAX_DELAY);
                    loaded=loaded&&cb_books_cached_reading_locked(&page,revision);
                    xSemaphoreGive(cb_lock);
#endif
                    if(!loaded){
                        cb_display_busy=false;cb_pm_work_end();xSemaphoreGive(cb_hw_lock);continue;
                    }
#ifdef CB_BOARD_V3_NON_TOUCH
                    /* The actual body can restore even if the annotation
                       was entered from a menu that covered the prior page. */
                    memcpy(canvas,frame,CB_FRAME_BYTES);
                    canvas_page=page;strcpy(canvas_revision,revision);
                    have_canvas=canvas_reader=true;
                    canvas_valid=canvas_context=canvas_local=canvas_native_home=false;
                    canvas_notice[0]=0;
#endif
                }
#ifdef CB_BOARD_V3_NON_TOUCH
                reading_split=have_canvas&&(canvas_reader||ui.zhihu)&&page.detail>=0;
                if(reading_split)reading_split_frame(frame,canvas,(unsigned)page.detail,&ui,false,false);
#endif
                cb_record_ui_reading_capture(frame,ui.phase,cb_record_latched);
#ifdef CB_BOARD_V3_NON_TOUCH
                if(ui.phase==CB_UI_RECORDING&&(ui.lock_available||ui.user_locked))
                    cb_record_ui_user_lock_frame(frame,&ui);
            }else if(special&&ui.reading&&ui.card){
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                reading_split=!ui.reading_full_review&&have_canvas&&
                    (ui.zhihu?cb_zhihu_explore_annotation_locked(&canvas_page):
                     canvas_reader&&cb_books_cached_reading_locked(&canvas_page,canvas_revision));
                xSemaphoreGive(cb_lock);
                memset(frame,0xff,CB_FRAME_BYTES);
                live_preview=cb_live_preview_frame(frame,ui.id);
                if(!live_preview&&ink_has_live_text&&reading_split==reading_split_ink&&
                   !ui.failure&&ui.phase!=CB_UI_FAILED&&(driver.baseline_valid||driver.retained_prepared)){
                    memcpy(frame,baseline,CB_FRAME_BYTES);frame_for_panel(frame);
                    cb_status_bar_restore_canvas(frame);retained_live=true;
                }
                if(reading_split)reading_split_frame(frame,canvas,(unsigned)page.detail,&ui,live_preview,retained_live);
                cb_record_ui_reading_review(frame,&ui,cb_settings_upload_allowed(),!disconnected,reading_split,live_preview||retained_live);
                if(ui.phase==CB_UI_RECORDING){
                    cb_record_ui_reading_capture(frame,ui.phase,cb_record_latched);
                    if(ui.lock_available||ui.user_locked)
                        cb_record_ui_user_lock_frame(frame,&ui);
                }
#endif
            }else if(special){
                /* Error bodies are temporary overlays, never a new capture's
                 * background (Home may still be queued behind this REC). */
                if(last_frame_special&&(!ink_record_failure||ui.phase==CB_UI_FAILED||ui.failure)&&(driver.baseline_valid||driver.retained_prepared)){
                    memcpy(frame,baseline,CB_FRAME_BYTES);frame_for_panel(frame);cb_status_bar_restore_canvas(frame);
                }else if(have_canvas)memcpy(frame,canvas,CB_FRAME_BYTES);else cb_record_ui_list_frame(frame,&ui,0);
                if(ui.new_spark&&!ui.actions)cb_record_ui_capture_base(frame);
                live_preview=ui.follow&&cb_live_preview_frame(frame,ui.id);
                if(!live_preview&&ink_has_live_text){
                    /* A 60s segment rollover clears the live transport cache,
                     * not the text already on glass. Recover those exact pixels
                     * for the same turn before updating only its status/footer. */
                    memcpy(frame,baseline,CB_FRAME_BYTES);frame_for_panel(frame);cb_status_bar_restore_canvas(frame);retained_live=true;
                }
                bool visible_text=live_preview||retained_live;
                if(visible_text||ui.card)cb_record_ui_card_header(frame,ui.ask,ui.oc);
                if(ui.card&&!capturing){
                    if(!visible_text&&(ui.phase==CB_UI_FAILED||ui.failure||!ui.append_note))cb_record_ui_list_frame(frame,&ui,0);
                    else cb_record_ui_append_wait(frame,&ui,visible_text);
                    if(ui.phase==CB_UI_FAILED&&(!strcmp(notice,"OUTBOX FULL")||!strcmp(notice,"AUDIO UNSAVED")))cb_feedback_frame(frame,notice);
                    if(!cb_settings_upload_allowed()&&ui.phase!=CB_UI_FAILED&&!ui.failure)cb_panel_recording_hint(frame);
                }else {
#ifdef CB_BOARD_V3_NON_TOUCH
                    if(ui.ask&&!visible_text)cb_record_ui_list_frame(frame,&ui,0);
#endif
                    cb_record_ui_frame(frame,&ui,cb_record_latched);
                    if(!cb_settings_upload_allowed())cb_panel_recording_hint(frame);
                }
            }else{
                if(status_only&&have_canvas&&(!canvas_local||canvas_native_home||
                   canvas_page.page==CB_CUSTOM1||!strcmp(canvas_page.id,"local-spark")||
                   !strcmp(canvas_page.id,"local-spark-list")))memcpy(frame,canvas,CB_FRAME_BYTES);
#ifdef CB_BOARD_V3_NON_TOUCH
                else if(native_explore)cb_zhihu_explore_frame(frame,&page,&explore);
                else if(local_spark){
                    if(index==CB_LOCAL_SPARK_LIST){
                        if(!cb_local_spark_list_frame_locked(frame,local_spark_id,&page))
                            cb_builtin_frame(frame,CB_INSPIRATION,view);
                    }else{
                        local_spark_drawn=cb_local_spark_frame_locked(frame,local_spark_id,&page,notice);
                        if(local_spark_drawn)strcpy(page.id,"local-spark");
                        else cb_builtin_frame(frame,CB_INSPIRATION,view);
                    }
                }
#endif
                else if(native_home){
#ifdef CB_BOARD_V3_NON_TOUCH
                    cb_record_ui_home_cover(frame,explore_enabled);
                    if(retain_home_cards){
                        memcpy(frame+CB_HOME_REMINDER_TOP*66,canvas+CB_HOME_REMINDER_TOP*66,CB_HOME_REMINDER_ROWS*66);
                        memcpy(frame+CB_HOME_BOOK_TOP*66,canvas+CB_HOME_BOOK_TOP*66,CB_HOME_BOOK_ROWS*66);
                        memcpy(frame+CB_HOME_NEXT_TOP*66,canvas+CB_HOME_NEXT_TOP*66,CB_HOME_NEXT_PREVIEW_ROWS*66);
                        draw_home_next_label(frame,home_choice.next_page);
                    }
                    cb_record_ui_home_rails(frame,home_choice.slot);
                    cb_zhihu_explore_home_frame(frame,home_choice.explore_pin[0],home_choice.slot==CB_HOME_SLOT_EXPLORE);
                    cb_record_ui_focus_home(frame,home_choice.slot==CB_HOME_SLOT_FOCUS);
#else
                    cb_record_ui_native_home(frame,home_focus,&cb_bundle);
#endif
                    memset(&page,0,sizeof(page));page.page=CB_HOME;page.detail=-1;
                    revision[0]=0;
                }
                else if(reading){
#ifdef CB_BOARD_V3_NON_TOUCH
                    if(cached_annotation){
                        memcpy(frame,canvas,CB_FRAME_BYTES);
                        page=canvas_page;strcpy(revision,canvas_revision);
                    }else if(cached_shelf){
                        xSemaphoreTake(cb_lock,portMAX_DELAY);
                        read_ok=cb_books_cached_shelf_locked(frame,&page,revision);
                        if(!read_ok&&cb_display_requested==-1)cb_display_requested=cb_selected;
                        xSemaphoreGive(cb_lock);
                        if(!read_ok){cb_display_busy=false;cb_pm_work_end();xSemaphoreGive(cb_hw_lock);continue;}
                    }else
#endif
                    {
                        read_ok=cb_books_frame_locked(frame,&page,revision);
                        if(!read_ok){cb_books_error_frame(frame,&page,revision);read_ok=true;}
                    }
                }
                else if(standard){
                    read_ok=cb_frame_read(index,frame);
                    bool stock_cache=!strncmp(page.id,"f-",2)||!strncmp(page.id,"r-",2);
#ifdef CB_BOARD_V3_NON_TOUCH
                    if(read_ok&&(page.page==CB_INSPIRATION||page.page==CB_THINKING||page.page==CB_AI||page.page==CB_OC||
                       (page.page==CB_CUSTOM1&&cb_has_sections(&cb_bundle)))){
                        if(paint_tabs&&(tabs_layout||stock_cache||cb_cache_legacy_tabs_locked()))
                            cb_record_ui_workspace_tabs(frame,tabs_layout,workspace_tabs,page.page);
                        if(page.detail<0)cb_cloud_list_title_first(frame,CB_CLOUD_LIST_FIRST_ROW);
                        else if(page.page==CB_CUSTOM1&&explore_enabled&&explore.question[0])
                            cb_zhihu_explore_footer(frame,explore.pinned,explore.pin_failed);
                    }
#else
                    if(read_ok&&!cb_has_sections(&cb_bundle)&&(stock_cache||cb_cache_legacy_tabs_locked()))cb_record_ui_tabs(frame,page.page);
#endif
                }
                else cb_builtin_frame(frame,builtin_kind,view);
#ifdef CB_BOARD_V3_NON_TOUCH
                if(read_ok&&paint_tabs){
                    if(local_spark){
                        if(index==CB_LOCAL_SPARK_LIST||!local_spark_drawn)
                            cb_record_ui_workspace_tabs(frame,tabs_layout,workspace_tabs,CB_INSPIRATION);
                    }else if(reading&&page.detail<0&&(!strncmp(page.id,"shelf_",6)||!strcmp(page.id,"reading_shelf_loading"))){
                        cb_record_ui_workspace_tabs(frame,tabs_layout,workspace_tabs,CB_READING);
                    }else if(native_explore)cb_record_ui_workspace_tabs(frame,tabs_layout,workspace_tabs,CB_CUSTOM1);
                    else if(!standard&&!reading&&!native_home&&
                             (builtin_kind==CB_INSPIRATION||builtin_kind==CB_THINKING||builtin_kind==CB_AI||builtin_kind==CB_OC)){
                        cb_record_ui_workspace_tabs(frame,tabs_layout,workspace_tabs,builtin_kind);
                        if(builtin_kind==CB_AI&&explore_enabled)cb_record_ui_kanshan_frame(frame,true);
                    }
                }
#endif
                if(read_ok&&!status_only&&standard&&!cb_has_sections(&cb_bundle)&&
                   page.page==CB_HOME&&!strncmp(page.id,"v2-home",7))cb_record_ui_home_tabs(frame);
                if(read_ok&&!status_only&&notice[0]){
#ifndef CB_BOARD_V3_NON_TOUCH
                    if(!strcmp(notice,"HOLD TO CHANGE PAGE"))cb_navigation_hint_frame(frame);
                    else
#endif
                    if(reading&&!strcmp(notice,"READING SAVED")){
#ifdef CB_BOARD_V3_NON_TOUCH
                        cb_record_ui_reading_delivery(frame,&ui,cb_settings_upload_allowed(),!disconnected);
#else
                        cb_record_ui_reading_saved(frame,cb_pending&&cb_settings_upload_allowed());
#endif
                    }
                    else cb_feedback_frame(frame,notice);
                }
                if(read_ok&&status_only&&canvas_local&&canvas_notice[0]){
#ifndef CB_BOARD_V3_NON_TOUCH
                    if(!strcmp(canvas_notice,"HOLD TO CHANGE PAGE"))cb_navigation_hint_frame(frame);
                    else
#endif
                    cb_feedback_frame(frame,canvas_notice);
                }
            }
        }
        if(requested&&(!special||standby_frame)){
            appearance=page.appearance;
            if(standby_frame){
                bool cover_locked=filesystem_locked||(special&&xSemaphoreTake(cb_fs_lock,0)==pdTRUE);
                int cover=-1;xSemaphoreTake(cb_lock,portMAX_DELAY);
                for(unsigned i=0;i<cb_bundle.count;i++)if(cb_bundle.pages[i].appearance&CB_THEME_COVER){cover=(int)i;break;}
                if(cover<0)for(unsigned i=0;i<cb_bundle.count;i++)if(cb_bundle.pages[i].page==CB_HOME){cover=(int)i;break;}
                if(cover>=0){appearance=cb_bundle.pages[cover].appearance;strcpy(candidate_id,cb_bundle.pages[cover].id);strcpy(candidate_revision,cb_bundle.revision);}
                xSemaphoreGive(cb_lock);
                theme_cover=cover_locked&&cover>=0&&cb_frame_read(cover,frame);
                if(special&&cover_locked)xSemaphoreGive(cb_fs_lock);
                if(!theme_cover){candidate_id[0]=0;appearance=CB_THEME_CLOCK|CB_THEME_PERCENT|CB_THEME_COVER;cb_standby_frame(frame);}
                read_ok=true;
            }
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool home_cards_paint=filesystem_locked&&requested&&read_ok&&!special&&!standby_frame&&
            !panel_revision&&!tools_view&&!notice[0]&&(native_home||(status_only&&canvas_native_home));
        if(home_cards_paint&&draw_other_home_cards)
            draw_home_other_cards_locked(frame,&home_choice,&shown_home_choice,shuffle_due,current_home);
        const bool reminder_painted=home_cards_paint&&draw_spark_reminder;
        if(reminder_painted){
            const unsigned offset=CB_HOME_REMINDER_TOP*66;
            const unsigned length=CB_HOME_REMINDER_ROWS*66;
            for(unsigned y=0;y<CB_HOME_REMINDER_ROWS;y++)memset(frame+offset+y*66+5,0xff,56);
            const char *after=shuffle_due?shown_home_choice.spark_id:NULL;
            if(!cb_local_spark_reminder_frame_locked(frame,reminder_slot,after,CB_HOME_REMINDER_TOP,
                                                    CB_HOME_REMINDER_ROWS,home_choice.spark_id))
                cb_record_ui_home_fallback(frame,CB_HOME_SLOT_SPARKS);
            if(reminder_idle&&!memcmp(frame+offset,canvas+offset,length)){
                reminder_shown=reminder_slot;
                xSemaphoreGive(cb_fs_lock);
                cb_display_busy=false;cb_pm_work_end();
                xSemaphoreGive(cb_hw_lock);continue;
            }
        }
        bool landscape_sample=false;
        if(filesystem_locked&&requested&&read_ok&&!special&&!standby_frame&&!tools_view&&
           (reading||(status_only&&canvas_reader))&&page.detail>0&&
           orientation_ready&&desired_orientation!=CB_ORIENTATION_PORTRAIT&&
           !strcmp(page.thread_id,"continue_novel")){
            if(!orientation_source)
                orientation_source=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if(orientation_source)
                landscape_sample=cb_books_sample_landscape_locked(orientation_source,&page,revision,desired_orientation);
        }
#endif
        if(filesystem_locked)xSemaphoreGive(cb_fs_lock);
        if(!requested){xSemaphoreGive(cb_hw_lock);continue;}
        bool offline_painted=false,writing_painted=false;
        if(special && !live_preview && !retained_live && !ui.actions && (ui.offline_notice || offline_saving)){
            if(ui.ask){
                cb_record_ui_list_frame(frame,&ui,0);
                cb_record_ui_ai_wait(frame,&ui);
            }else if(have_canvas)memcpy(frame,canvas,CB_FRAME_BYTES);
            else cb_builtin_frame(frame,CB_HOME,view);
            cb_record_ui_offline_frame(frame,ui.offline_notice);
            offline_painted=ui.offline_notice!=CB_OFFLINE_NONE;
        }else if(special&&!reading_capture){if(ui.actions){cb_record_ui_actions_frame(frame,ui.ask,ui.oc);live_preview=false;retained_live=false;}else if(ui.new_oc){cb_record_ui_list_frame(frame,&ui,0);live_preview=false;retained_live=false;}else cb_record_ui_ai_wait(frame,&ui);}
        if(special&&!standby_frame&&!capturing&&ui.repeat&&ui.phase!=CB_UI_FAILED&&!ui.failure&&!ui.actions){
            cb_feedback_frame(frame,ui.repeat==CB_REC_REPEAT_WAIT?"REC HOLD TO START":"REC TRY AGAIN");
            offline_painted=false;
        }
        if(special&&ui.card&&!ui.reading&&!ui.actions&&!standby_frame){
            recording_tabs(frame,ui.oc?CB_OC:ui.ask?CB_AI:CB_INSPIRATION);
            if((live_preview||retained_live)&&ui.native_card&&!ui.failure&&ui.writing_state!=CB_WRITE_NONE){
                cb_record_ui_writing_frame(frame,&ui);writing_painted=true;
            }
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        if(capturing&&!ui.reading&&!tools_view&&!standby_frame&&(ui.lock_available||(ui.user_locked&&(ui.card||ui.action_lock))))
            cb_record_ui_user_lock_frame(frame,&ui);
#endif
        cb_record_ui_t latest_ui=cb_record_ui_snapshot();
        /* First words can arrive after composition. Skip the stale waiting
         * waveform; the next pass composes the now-published text directly. */
        bool text_arrived=special&&!live_preview&&ui.follow&&!ui.actions&&!ui.reading&&
            !released_new_spark(&ui)&&cb_live_preview_ready();
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool superseded=text_arrived||frame_generation!=activity_generation||
            /* REC owns the temporary canvas. Its intentionally queued return
               page is not a newer request that may cancel every wake/preview. */
            (!special&&(status_only||reading)&&cb_display_requested!=-1)||
            newer_page_locked(requested_page,requested_spark_id)||
            (reader_chrome&&cb_books_fullscreen()!=reader_fullscreen)||
            (special&&cb_record_ui_frame_superseded(&ui,&latest_ui));
        if(superseded){standby_pending=false;if(explicit_request&&!reader_chrome&&cb_display_requested==-1)cb_display_requested=cb_selected;}
        xSemaphoreGive(cb_lock);
        if(superseded){cb_display_busy=false;cb_pm_work_end();xSemaphoreGive(cb_hw_lock);continue;}
        unsigned routing_revision=read_ok&&!standby_frame?cb_capture_routing_frame(frame):0;
        uint64_t attempt_started=cb_now();
        if(read_ok&&!standby_frame&&(!cb_record_active||(ui.phase==CB_UI_RECORDING&&(tools_view==4||tools_view==CB_DICTATION_RECORDING)))){
            if(tools_view){
                if(!shown_tools||!status_only||special)memcpy(tools_footer_base,frame+680*66,TOOLS_FOOTER_BYTES);
                cb_tools_frame(frame,tools_view);
            }else if(shown_tools&&status_only&&!special)memcpy(frame+680*66,tools_footer_base,TOOLS_FOOTER_BYTES);
        }
        if(read_ok&&!special&&!standby_frame){
            xSemaphoreTake(cb_lock,portMAX_DELAY);const char *hint=cb_record_ui_completion_hint_locked(&page,revision);xSemaphoreGive(cb_lock);
            if(hint&&!strcmp(hint,"SPARK APPENDED"))cb_record_ui_after_hint(frame,7,true);
            else if(hint&&!strcmp(hint,"SPARK SAVED"))cb_record_ui_after_hint(frame,8,true);
            else if(hint)cb_feedback_frame(frame,hint);
        }
        unsigned footer=appearance;
        unsigned panel_drawn=read_ok&&!standby_frame&&!cb_record_active?cb_panel_frame(frame):0;
        const bool reader_content=read_ok&&!standby_frame&&!panel_drawn&&!tools_view&&!special&&
            page.detail>=0&&(reading||(status_only&&canvas_reader));
        const bool fullscreen_reader=reader_content&&
            (status_only?canvas_reader_fullscreen:cb_books_fullscreen());
        cb_orientation_t frame_orientation=CB_ORIENTATION_PORTRAIT;
        if(read_ok){
            if(!fullscreen_reader){
                cb_connection_frame(frame,view);
                if(standby_frame&&!theme_cover)cb_standby_frame(frame);
                if(appearance){cb_status_bar_theme(frame,appearance);cb_status_bar_connection(frame,view.state,view.pending);}
                cb_status_bar_compact(frame,view.state,view.pending,panel_drawn?appearance:footer);
            }
#ifdef CB_BOARD_V3_NON_TOUCH
            if(!special&&!standby_frame&&!panel_drawn&&!routing_revision&&!tools_view&&!fullscreen_reader){
                /* Compare the previous body, not the compact footer. Native Home
                   can have a fresh clock while still being the same destination. */
                bool same_content=physical_wake&&have_canvas&&!last_frame_special&&
                    ((canvas_native_home&&(native_home||status_only))||
                     !memcmp(frame+32*66,canvas+98*66,694*66));
                bool keep_hint=status_only&&!restoring&&wake_hint_until&&cb_now()<wake_hint_until;
                show_wake_hint=same_content||keep_hint;
                if(show_wake_hint)cb_status_bar_wake_hint(frame);
            }
            const cb_orientation_t target_orientation=reminder_idle?shown_orientation:desired_orientation;
            if(!special&&!standby_frame&&!panel_drawn&&!routing_revision&&!tools_view&&
               !cb_reconfiguring&&(orientation_ready||reminder_idle)&&target_orientation!=CB_ORIENTATION_PORTRAIT){
                if(!orientation_source)
                    orientation_source=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
                if(orientation_source){
                    frame_orientation=target_orientation;
                    const uint32_t layout=status_only?canvas_tabs_layout:tabs_layout;
                    const bool shelf=page.detail<0&&
                        (!strncmp(page.id,"shelf_",6)||!strcmp(page.id,"reading_shelf_loading"));
                    const bool spark_list=!strcmp(page.id,"local-spark-list");
                    const bool spark_detail=!strcmp(page.id,"local-spark");
                    const bool section_list=page.detail<0&&!spark_detail&&
                        (page.page==CB_INSPIRATION||page.page==CB_THINKING||page.page==CB_AI||page.page==CB_OC||
                         (page.page==CB_CUSTOM1&&cb_has_sections(&cb_bundle)));
                    if(reader_content&&landscape_sample){
                        cb_landscape_reading_chrome(orientation_source,frame,frame_orientation,true,fullscreen_reader);
                        /* Retain the canonical portrait source for rotation and recording. */
                        uint8_t *portrait=frame;
                        frame=orientation_source;
                        orientation_source=portrait;
                    }else{
                        memcpy(orientation_source,frame,CB_FRAME_BYTES);
                        if(shelf||spark_list||section_list){
                            const cb_landscape_workspace_t mode=shelf?CB_LANDSCAPE_SHELF:
                                spark_list?CB_LANDSCAPE_SPARKS:CB_LANDSCAPE_LIST;
                            cb_landscape_workspace(frame,orientation_source,frame_orientation,mode,layout);
                        }else if(spark_detail){
                            cb_landscape_spark_detail(frame,orientation_source,frame_orientation);
                        }else if(native_home||(status_only&&canvas_native_home)){
                            cb_landscape_home(frame,orientation_source,frame_orientation);
                        }else{
                            const bool text_page=reader_content&&page.organization_version&&
                                (page.detail>0||strcmp(page.thread_id,"continue_novel"));
                            cb_landscape_content(frame,orientation_source,frame_orientation,
                                                 reader_content,text_page,fullscreen_reader,
                                                 !reader_content&&page.detail>=0);
                        }
                    }
                }else{
                    xSemaphoreTake(cb_lock,portMAX_DELAY);
                    orientation_retry_at=cb_now()+ORIENTATION_RETRY_MS;
                    xSemaphoreGive(cb_lock);
                }
            }
#endif
            frame_for_panel(frame);
        }
        /* Existing driver limits apply per powered session. Reinitialization
           follows verified rail-off, never a counter reset on a live panel. */
        deadline=cb_now()+55000;
#ifndef CB_BOARD_V3_NON_TOUCH
        static bool was_picker;
        bool picker=panel_drawn&&cb_panel_picker(panel_drawn);
        bool next_shelf=!special&&!standby_frame&&!panel_drawn&&!strncmp(page.id,"shelf_",6);
        bool previous_shelf=have_canvas&&!strncmp(canvas_page.id,"shelf_",6);
        bool leaving_section_for_home=have_canvas&&canvas_page.page!=CB_HOME&&
            !reading&&!special&&!panel_drawn&&page.page==CB_HOME;
        driver.clean_transition=(picker&&!was_picker)||
            (explicit_request&&!panel_drawn&&!standby_frame&&(next_shelf!=previous_shelf||leaving_section_for_home));
#else
        /* Only full review put transcript ink in the book's upper region. */
        driver.clean_transition=reading_review_ink&&!reading_split_ink&&!special&&!standby_frame&&
            !panel_drawn&&reading&&page.detail>=0;
        if(!special&&!standby_frame&&!panel_drawn&&!status_only){
            const list_surface_t next_list=list_surface(&page);
            const bool previous_page=have_canvas&&!last_frame_special;
            /* A changed list body must synchronize both complete RAM banks.
               A moving selection on otherwise identical confirmed ink can use
               the ordinary dual-bank DU window used for a status indicator. */
            bool marker_only=explicit_request&&local_spark&&index==CB_LOCAL_SPARK_LIST&&
                previous_page&&!strcmp(canvas_page.id,"local-spark-list")&&!strcmp(page.id,"local-spark-list")&&
                canvas_page.context.frame_id[0]&&page.context.frame_id[0]&&
                strcmp(canvas_page.context.frame_id,page.context.frame_id)&&
                orientation_confirmed&&shown_orientation==CB_ORIENTATION_PORTRAIT&&frame_orientation==shown_orientation&&
                driver.initialized&&driver.baseline_valid&&!driver.window_dirty&&only_spark_selection_moved(baseline,frame);
            driver.full_window_du=next_list!=LIST_SURFACE_NONE&&!marker_only;
            if(explicit_request&&previous_page&&next_list!=list_surface(&canvas_page))
                driver.clean_transition=true;
        }
        if(frame_orientation!=shown_orientation)driver.clean_transition=true;
#endif
        uc8279_plan_t plan=read_ok&&powered?uc8279_plan(&driver,frame,CB_FRAME_BYTES):
            (uc8279_plan_t){.mode=UC8279_FAILED,.changed_bytes=-1};
        int changed=plan.changed_bytes;
        if(powered&&plan.turnover_required){
            cb_display_off();next_cold_reason="budget";
        }
        bool cold=!powered||!driver.initialized;
        const char *cold_reason=cold?next_cold_reason:"none";
        uint64_t prepare_at=cb_now();
        bool prepared=false,parked=false;
        uint64_t refresh_at=prepare_at;
        unsigned activation_attempts=0;
        refresh_guard_t guard={.ui=ui,.generation=frame_generation,.special=special,.status_only=status_only,
                               .live=live_preview,.reader_chrome=reader_chrome,.reader_fullscreen=reader_fullscreen,
                               .requested_page=requested_page,.spark_id=requested_spark_id};
        uc8279_result_t result=UC8279_FAILED;
        for(unsigned attempt=0;attempt<2;attempt++){
            parked=false;
            prepared=read_ok&&!cb_power_shutting_down()&&allowed()&&(powered||start());
            if(!attempt)refresh_at=cb_now();
            unsigned activations_before=prepared?driver.activations:0;
            driver.refresh_current=refresh_current;driver.refresh_context=&guard;
            result=prepared?display_frame_oriented(frame_orientation):UC8279_FAILED;
            driver.clean_transition=false;
            driver.full_window_du=false;
            driver.refresh_current=NULL;driver.refresh_context=NULL;
            activation_attempts=prepared?driver.activations-activations_before:0;
            if(attempt||!clean_wake||result!=UC8279_FAILED||!prepared||cold||activation_attempts||
                special||standby_frame)break;

            /* No waveform was attempted. Discard uncertain controller RAM,
               verify park, then allow one reset under the original deadline. */
            driver.fault=true;
            cb_display_off();parked=true;
            if(fault||!allowed())break;
            guard.recovering=true;
            if(!refresh_current(&guard)){
                result=UC8279_SUPERSEDED;break;
            }
            cold=true;cold_reason=next_cold_reason;
        }
#ifndef CB_BOARD_V3_NON_TOUCH
        if(result==UC8279_UNCHANGED||result==UC8279_DU||result==UC8279_FULL)was_picker=picker;
#endif
        if(result==UC8279_SUPERSEDED){
#ifdef CB_BOARD_V3_NON_TOUCH
            if(idle_sleep_recovery){
                cb_display_off();
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                standby_asleep=standby_retained=true;
                /* Keep a newer wake intent received during this attempted
                   refresh or its safe park. Never repeat the old attempt. */
                wake_requested=wake_requested&&activity_generation!=frame_generation;
                if(!fault)failure_stage="sleep";
                xSemaphoreGive(cb_lock);
            }
#endif
            /* A warm cancellation keeps the previous picture. Cold setup may
               already have cleared the panel, so retire its physical receipt. */
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(activation_attempts){
                cb_display_valid=cb_display_context_valid=false;
                home_ink=oc_ink=home_notice_ink=false;
                preview_id[0]=ink_live_turn[0]=0;spark_ink_stage=NULL;
                cb_books_hidden_locked();cb_record_ui_note_glass_locked(NULL);
            }
            standby_pending=false;
            if(explicit_request&&!reader_chrome&&cb_display_requested==-1)cb_display_requested=cb_selected;
            xSemaphoreGive(cb_lock);
            cb_display_busy=false;cb_pm_work_end();xSemaphoreGive(cb_hw_lock);continue;
        }
        uint64_t refresh_end=cb_now();
        uc8279_timings_t phases=prepared?driver.timings:(uc8279_timings_t){0};
        bool ok=result!=UC8279_FAILED&&allowed();
#ifdef CB_BOARD_V3_NON_TOUCH
        if(ok&&!standby_frame&&(result==UC8279_FULL||result==UC8279_DU)){
            idle_sleep_recovery=false;fault_retry_used=false;
            atomic_store(&first_refresh_confirmed,true);
        }
#endif
        bool interrupted=!prepared&&cb_power_shutting_down();
        if(live_preview)cb_live_preview_shown(ok);
        else {xSemaphoreTake(cb_lock,portMAX_DELAY);cb_live_question_hidden_locked();xSemaphoreGive(cb_lock);}
        if(!ok){
            /* A faulted controller receives pin/rail cleanup without more SPI. */
            if(prepared){if(!strcmp(failure_stage,"none"))failure_stage="driver";driver.fault=true;uc8279_invalidate(&driver);}
            if(!parked)cb_display_off();
            if(!interrupted&&!fault){
                fault=true;
#ifdef CB_BOARD_V3_NON_TOUCH
                cb_error("EPD update failed; screen unconfirmed");
#else
                cb_error("EPD update failed; screen unconfirmed until reboot");
#endif
                if(cb_safe)cb_recording_indicator_error();
            }
        }
        xSemaphoreTake(cb_lock,portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(!ok){
            fault_retry_requested=false;
            fault_retry_armed=!interrupted&&fault&&cb_safe&&!spi&&!powered&&!idle_sleep_recovery&&!fault_retry_used;
        }
#endif
        last_mode=ok?(result==UC8279_DU?"du":result==UC8279_FULL?"gc":"unchanged"):(interrupted?"interrupted":"failed");
        last_cold_start=cold;last_cold_reason=cold_reason;
        have_last_phases=prepared;if(prepared)last_phases=phases;
        last_changed_bytes=changed;last_activation_attempts=activation_attempts;
        last_duration_ms=cb_now()-attempt_started;
#ifdef CB_BOARD_V3_NON_TOUCH
        /* The controller completed the old pixels. Keep its actual timing
           and RAM baseline, while declining a receipt for the page we left. */
        if(ok&&!special&&reading&&page.detail>=0&&!cb_books_reading_text()){
            ok=false;
            if(cb_display_requested==-1)cb_display_requested=cb_selected;
        }
#endif
        preview_id[0]=0;
        if(ok&&special&&(live_preview||retained_live))strcpy(ink_live_turn,ui.id);else ink_live_turn[0]=0;
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool local_spark_ink=ok&&!special&&!standby_frame&&!panel_drawn&&!tools_view&&!notice[0]&&
            !strcmp(page.id,"local-spark");
        if(!(local_spark_ink&&status_only))spark_ink_stage=NULL;
        if(local_spark_ink&&local_spark_drawn&&ui.home_local&&cb_settings_upload_allowed()&&
           !strcmp(ui.id,local_spark_id)){
            spark_ink_stage="waiting_text";strcpy(spark_ink_id,local_spark_id);
        }
#else
        spark_ink_stage=NULL;
#endif
        if(ok&&special&&ui.new_spark&&!ui.actions&&!ui.failure&&ui.phase<CB_UI_FAILED&&
           !offline_painted&&!offline_saving&&!standby_frame&&!panel_drawn&&!tools_view){
            if(live_preview||retained_live)spark_ink_stage="text";
            else if(capturing&&ui.phase==CB_UI_RECORDING)spark_ink_stage="recording";
            else if(ui.card&&ui.phase>=CB_UI_SAVING)spark_ink_stage="waiting_text";
            if(spark_ink_stage)strcpy(spark_ink_id,ui.id);
        }
        if(ok&&standby_frame&&candidate_id[0]){strcpy(preview_id,candidate_id);strcpy(preview_revision,candidate_revision);preview_standby=true;}
        else if(ok&&!special&&!reading&&!notice[0]&&page.page==CB_HOME&&page.id[0]){strcpy(preview_id,page.id);strcpy(preview_revision,revision);preview_standby=false;}
        if(ok){
            cb_cloud_ui_shown_locked(cloud_version,special||standby_frame||panel_drawn||native_home||
                (status_only&&canvas_native_home)?NULL:&page,revision);
            shown_tools=tools_view;
            if(!panel_drawn)cb_capture_routing_shown_locked(routing_revision);
            cb_status_bar_shown_locked();
            bool reader_visible=!special&&!standby_frame&&!panel_drawn&&!tools_view;
            if(reading_capture&&!ui.zhihu&&!standby_frame&&!panel_drawn&&!tools_view)cb_books_restore_shown_locked(&page,revision);
            else if(reader_visible&&reading){
#ifdef CB_BOARD_V3_NON_TOUCH
                if(cached_annotation)cb_books_restore_shown_locked(&page,revision);
                else
#endif
                cb_books_shown_locked(&page,revision);
            }
            else if(reader_visible&&status_only&&canvas_reader)cb_books_restore_shown_locked(&page,revision);
            else cb_books_hidden_locked();
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        else cb_books_hidden_locked();
#endif
        bool note_shown=ok&&special&&!standby_frame&&!panel_drawn&&!routing_revision&&!tools_view&&
            !ui.actions&&!offline_painted&&!offline_saving&&(live_preview||retained_live);
        cb_record_ui_note_glass_locked(note_shown?ui.id:NULL);
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool reading_review_shown=ok&&special&&ui.reading&&ui.card&&
            !standby_frame&&!panel_drawn&&!routing_revision&&!tools_view;
        if(ok){
            reading_review_ink=reading_review_shown;
            reading_split_ink=reading_review_shown&&reading_split;
        }
        const bool confirmed_split=reading_review_shown&&reading_split&&
            (ui.zhihu?cb_zhihu_explore_annotation_locked(&page):cb_books_cached_reading_locked(&page,revision));
        const bool current_review=reading_review_shown&&(!reading_split||confirmed_split);
        cb_record_ui_reading_review_shown_locked(current_review?&ui:NULL,confirmed_split,live_preview||retained_live);
        if(confirmed_split&&!ui.zhihu)cb_books_shown_split_locked(&page,revision);
#endif
        if(ok&&special){
            if(!standby_frame&&!panel_drawn&&!routing_revision&&!tools_view){
                cb_record_ui_actions_shown_locked(&ui);
                if(writing_painted)cb_record_ui_writing_shown_locked(&ui);
            }
            if(offline_painted&&!standby_frame&&!panel_drawn&&!routing_revision&&!tools_view)
                cb_record_ui_offline_shown_locked(&ui);
            ink_record_failure=ui.phase==CB_UI_FAILED||ui.failure;
            cb_display_valid=false;cb_display_context_valid=false;
            if(!standby_frame&&(!last_frame_special||shown_ui_revision!=ui.revision||restoring))last_use=cb_now();
            last_frame_special=true;shown_ui_revision=ui.revision;
            cb_connection_shown(&connection,view);
        }else if(ok){
            if(!status_only)cb_management_shown_locked(notice);
            last_frame_special=false;ink_record_failure=false;
            /* Status-only updates redraw the last successful logical canvas,
               never an unshown selection/new cache generation. Context changes
               only after a successful refresh of those exact pixels. */
            if(!status_only||first_local_home){
                canvas_reader=reading;canvas_native_home=native_home;
                canvas_reader_fullscreen=fullscreen_reader;
#ifdef CB_BOARD_V3_NON_TOUCH
                canvas_tabs_layout=tabs_layout;
#endif
                canvas_valid=standard&&!native_home&&!notice[0];canvas_context=standard&&!native_home;
                canvas_local=native_home||(!standard&&!reading);canvas_builtin=builtin_kind;strcpy(canvas_notice,notice);
            }
            else if(!have_canvas){canvas_local=true;canvas_builtin=CB_HOME;}
            cb_displayed=page;strcpy(cb_display_revision,revision);
            cb_display_valid=!standby_frame&&canvas_valid;cb_display_context_valid=!standby_frame&&canvas_context;if(!status_only||restoring)last_use=cb_now();
            /* Retain the original footer for wake; standby text is only an overlay. */
            if(!standby_frame){
#ifdef CB_BOARD_V3_NON_TOUCH
                if(frame_orientation!=CB_ORIENTATION_PORTRAIT)memcpy(canvas,orientation_source,CB_FRAME_BYTES);
                else
#endif
                {memcpy(canvas,frame,CB_FRAME_BYTES);frame_for_panel(canvas);}
                if(!fullscreen_reader)cb_status_bar_restore_canvas(canvas);
                have_canvas=true;
            }
            canvas_page=page;strcpy(canvas_revision,revision);
            cb_connection_shown(&connection,view);
            if(!status_only&&!standby_frame&&!panel_drawn&&!notice[0])cb_management_record_complete_locked();
        }else {cb_display_valid=false;cb_display_context_valid=false;}
        /* A recorder refusal is a footer on the same OC page. Its next REC
           still belongs to OC, including before the network refreshes it. */
        oc_ink=ok&&!special&&!standby_frame&&!panel_drawn&&!tools_view&&!reading&&page.page==CB_OC&&
            (!notice[0]||cb_recording_refusal_notice(notice))&&(canvas_context||canvas_local);
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool prior_kanshan=kanshan_ink;
        kanshan_ink=explore_enabled&&ok&&!special&&!standby_frame&&!panel_drawn&&!tools_view&&!reading&&page.page==CB_AI&&
            (!notice[0]||cb_recording_refusal_notice(notice))&&(canvas_context||canvas_local);
        const bool open_kanshan=kanshan_ink&&!prior_kanshan;
#endif
        /* The saved-offline footer overlays a real Home canvas. A fresh REC
           on those pixels starts a new note while Power keeps its normal routing. */
        home_notice_ink=ok&&special&&!standby_frame&&!panel_drawn&&!tools_view&&!ui.actions&&
            !live_preview&&!retained_live&&(offline_painted||offline_saving)&&(!have_canvas||canvas_page.page==CB_HOME);
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool previous_article=home_ink&&shown_home_choice.zhihu_id[0];
#endif
        home_ink=ok&&!special&&!standby_frame&&!panel_drawn&&!tools_view&&!reading&&!canvas_reader&&!notice[0]&&page.page==CB_HOME&&(canvas_valid||canvas_local);
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool new_home=home_ink&&canvas_native_home&&!routing_revision;
        const bool article=new_home&&home_choice.zhihu_id[0];
        const bool article_changed=previous_article!=article||(article&&
            (strcmp(home_choice.zhihu_id,shown_home_choice.zhihu_id)||
             strcmp(home_choice.zhihu_revision,shown_home_choice.zhihu_revision)));
        if(new_home)shown_home_choice=home_choice;
#endif
        if(ok){shown_panel=panel_drawn;cb_panel_shown_locked(panel_drawn);if(panel_drawn){cb_display_valid=false;cb_display_context_valid=false;}}
        bool enter_standby=ok&&standby_frame&&frame_generation==activity_generation&&!cb_record_active&&(special||local_idle||cb_display_requested==-1)&&!cb_power_shutting_down();
        if(ok){
            standby_notice=standby_frame;
#ifdef CB_BOARD_V3_NON_TOUCH
            if(reminder_painted&&!panel_drawn&&!routing_revision)reminder_shown=reminder_slot;
            else if(native_home&&!panel_drawn&&!retain_home_cards)reminder_shown=UINT32_MAX;
            if(!show_wake_hint)wake_hint_until=0;
            else if(physical_wake)wake_hint_until=refresh_end+1800;
#endif
            if(standby_frame&&!enter_standby)wake_requested=true;
            else if(!standby_frame&&!reminder_idle&&frame_generation==activity_generation){
                wake_requested=false;standby_asleep=false;
#ifdef CB_BOARD_V3_NON_TOUCH
                key_wake_pending=false;
                if(!special||ui.phase>=CB_UI_SAVING||live_preview)record_wake_id[0]=0;
#endif
            }
        }
        standby_pending=false;
        xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(open_kanshan)cb_live_prepare();
#endif
        printf("CB_METRIC {\"v\":1,\"kind\":\"display\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"mode\":\"%s\",\"coldReason\":\"%s\",\"compositionMs\":%llu,\"prepareMs\":%llu,\"refreshMs\":%llu,\"totalMs\":%llu,\"changedBytes\":%d,\"frameWriteBytes\":%u,\"activations\":%u,\"special\":%s,\"standby\":%s}\n",(unsigned long long)cb_now(),special?ui.id:"",last_mode,cold_reason,(unsigned long long)(prepare_at-attempt_started),(unsigned long long)(refresh_at-prepare_at),(unsigned long long)(refresh_end-refresh_at),(unsigned long long)last_duration_ms,changed,driver.timings.frame_write_bytes,activation_attempts,special?"true":"false",standby_frame?"true":"false");
        if(reminder_idle&&powered){
#ifdef CB_BOARD_V3_NON_TOUCH
            /* Reuse the retained-ink park without resetting the idle clock. */
            retained_warm_until=cb_now();
#endif
        }
        if(enter_standby){
            /* Key events during this bounded cleanup remain queued for the next
               iteration. Never hold cb_lock across I2C/SPI or wait for a key. */
            bool retain=driver.initialized&&(driver.baseline_valid||driver.retained_prepared)&&!driver.fault;
#ifdef CB_BOARD_V3_NON_TOUCH
            display_off(true,false);
#else
            display_off(true,cb_power_shutting_down());
#endif
            idle_ink_verified=!clean_wake&&retain&&!fault&&cb_safe;next_cold_reason="idle";
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            standby_asleep=!fault;
#ifdef CB_BOARD_V3_NON_TOUCH
            cb_imu_set_display_parked(motion_wake_ready_locked());
#endif
            xSemaphoreGive(cb_lock);
        }
        cb_display_busy=false;cb_pm_work_end();
        xSemaphoreGive(cb_hw_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(article_changed)cb_network_home_status_wake();
#endif
    }
}
