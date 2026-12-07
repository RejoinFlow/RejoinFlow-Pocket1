#include "local_spark_view.h"
#include "local_sparks_storage.h"
#include "books.h"
#include "zhihu_explore.h"
#include "cloud_config.h"
#include "connection_feedback.h"
#include "device_panel.h"
#include "device_settings.h"
#include "power_control.h"
#include "power_idle.h"
#include "record_ui.h"
#if defined(ESP_PLATFORM) || defined(CB_BOARD_V3_NON_TOUCH)
#include "live_pcm.h"
#endif
#include <stdio.h>
#include <string.h>
#ifdef CB_BOARD_V3_NON_TOUCH
#include <spark_list.generated.h>
#include "spark_list_layout.h"
#endif

char cb_local_spark_selection[CB_ID];

static bool cached_spark(int index)
{
    return index >= 0 && (unsigned)index < cb_bundle.count &&
           cb_bundle.pages[index].page == CB_INSPIRATION &&
           !(cb_bundle.pages[index].appearance & CB_THEME_COVER);
}

static bool spark_row(int index)
{
    if (index == CB_BUILTIN_INSPIRATION) return true;
    return cached_spark(index) && cb_bundle.pages[index].detail < 0;
}

static bool visible_spark_row(int index, const char owner[65])
{
    return spark_row(index) && (index < 0 ||
        !cb_local_spark_pending_thread_locked(owner, cb_bundle.pages[index].thread_id));
}

static bool needs_spark_index_locked(const char *key, bool held)
{
    const int current = cb_selected;
    if (current == CB_LOCAL_SPARK || current == CB_LOCAL_SPARK_LIST) return true;
    if (!held && !strcmp(key, "back")) return cached_spark(current);
    const bool current_spark = spark_row(current);
    if (!held && current_spark) return true;
    const int target = cb_reading_column(&cb_bundle, current, key, held);
    return target == CB_LOCAL_SPARK || (!current_spark && spark_row(target));
}

static void select_locked(int index, const char *recording_id)
{
    cb_local_spark_selection[0] = 0;
    if (recording_id) strcpy(cb_local_spark_selection, recording_id);
    cb_selected = cb_display_requested = index;
    cb_notice[0] = 0;
}

#ifdef CB_BOARD_V3_NON_TOUCH
static struct {
    int page;
    char revision[CB_REVISION],owner[65],recording[CB_ID];
} opened_detail;

static void cb_local_spark_open_row_locked(const char owner[65],const cb_local_spark_t *row){
    int page=cb_local_spark_cached_detail_locked(owner,row->recording_id);
    if(page>=0){
        opened_detail.page=page;
        strcpy(opened_detail.revision,cb_bundle.revision);
        strcpy(opened_detail.owner,owner);
        strcpy(opened_detail.recording,row->recording_id);
    }
    select_locked(page>=0?page:CB_LOCAL_SPARK,row->recording_id);
#ifdef ESP_PLATFORM
    /* The immediate fallback remains readable offline. Even a verified bitmap
       can represent only part of this note in a full 32-frame bundle. */
    if(cb_id_valid(row->message_id)&&cb_id_valid(row->thread_id))
        cb_live_request_spark_locked(owner,row->recording_id,row->message_id,row->thread_id);
#endif
}

static bool cb_local_spark_return_row_locked(const char owner[65]){
    if(!opened_detail.recording[0]||cb_selected!=opened_detail.page||!cached_spark(cb_selected)||
       strcmp(cb_bundle.revision,opened_detail.revision)||strcmp(owner,opened_detail.owner)||
       strcmp(cb_local_spark_selection,opened_detail.recording))return false;
    cb_record_ui_browse_locked();
    select_locked(CB_LOCAL_SPARK_LIST,opened_detail.recording);
    opened_detail.recording[0]=0;
    return true;
}

bool cb_local_spark_list_target_locked(int index)
{
    return spark_row(index);
}

bool cb_local_spark_select_primary_locked(int index, const char owner[65])
{
    if (!spark_row(index) && !cached_spark(index)) return false;
    cb_local_spark_t row;
    const bool exact = index==cb_selected && cached_spark(index) && cb_local_spark_selection[0] &&
        cb_local_spark_find_locked(owner, cb_local_spark_selection, true, &row) &&
        row.thread_id[0] && !strcmp(row.thread_id, cb_bundle.pages[index].thread_id);
    if (!exact && !cb_local_spark_nth_locked(owner, 0, true, &row)) return false;
    cb_record_ui_browse_locked();
    select_locked(CB_LOCAL_SPARK_LIST, row.recording_id);
    return true;
}

void cb_local_spark_home_open(const char *recording_id)
{
    if(xSemaphoreTake(cb_fs_lock,portMAX_DELAY)!=pdTRUE)return;
    char owner[65];
    cb_settings_record_owner(owner);
    cb_local_spark_t row;
    const bool list=(cb_id_valid(recording_id)&&cb_local_spark_find_locked(owner,recording_id,true,&row))||
        cb_local_spark_nth_locked(owner,0,true,&row);
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool home=cb_selected==CB_BUILTIN_HOME||cb_selected==-1||
        (cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_HOME);
    const bool ready=home&&cb_display_default_home_navigation_locked()&&!cb_panel_active()&&
        !cb_record_ui_snapshot_locked().card&&!cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&
        !cb_reconfiguring&&!cb_power_shutting_down();
    if(ready){
        cb_record_ui_browse_locked();
        if(list)select_locked(CB_LOCAL_SPARK_LIST,row.recording_id);
        else{
            int fallback=CB_BUILTIN_INSPIRATION;
            for(unsigned i=0;i<cb_bundle.count;i++){
                if(visible_spark_row((int)i,owner)){fallback=(int)i;break;}
            }
            select_locked(fallback,NULL);
        }
    }
    xSemaphoreGive(cb_lock);
    xSemaphoreGive(cb_fs_lock);
    if(ready)cb_display_notify();
}

enum { SPARK_DELETE_ENTRY, SPARK_DELETE_CANCEL, SPARK_DELETE_CONFIRM };
static const char *const spark_delete_notices[]={"", "DELETE CANCEL", "DELETE CONFIRM"};
static const char spark_delete_failed[]="LOCAL DELETE FAILED";

static unsigned spark_delete_choice(const char *notice){
    if(notice&&!strcmp(notice,spark_delete_notices[SPARK_DELETE_CANCEL]))return SPARK_DELETE_CANCEL;
    if(notice&&!strcmp(notice,spark_delete_notices[SPARK_DELETE_CONFIRM]))return SPARK_DELETE_CONFIRM;
    return SPARK_DELETE_ENTRY;
}

static bool spark_delete_shown_locked(unsigned choice){
    return cb_selected==CB_LOCAL_SPARK&&!cb_record_active&&!cb_audio_unsaved&&!cb_reconfiguring&&
        !cb_power_shutting_down()&&!cb_panel_active()&&!cb_display_busy&&cb_display_requested==-1&&
        cb_display_spark_detail_shown_locked()&&
        !strcmp(cb_displayed.id,"local-spark")&&cb_local_spark_selection[0]&&
        !strcmp(cb_displayed.context.frame_id,cb_local_spark_selection)&&
        cb_displayed.context.monotonic_ms==choice&&spark_delete_choice(cb_notice)==choice;
}

static void spark_delete_selected(const char *id){
    bool locked=cb_network_media_try_lock();
    bool matched=false,deleted=false,remaining=false;
    cb_local_spark_t row;
    int next=CB_BUILTIN_INSPIRATION;
    if(locked){
        xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
        char owner[65]; cb_settings_record_owner(owner);
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        matched=spark_delete_shown_locked(SPARK_DELETE_CONFIRM)&&!strcmp(cb_local_spark_selection,id);
        xSemaphoreGive(cb_lock);
        if(matched){
            deleted=cb_local_spark_delete_pending_locked(owner,id);
            if(deleted){
                remaining=cb_local_spark_nth_locked(owner,0,true,&row);
                if(!remaining)for(unsigned i=0;i<cb_bundle.count;i++)if(visible_spark_row((int)i,owner)){
                    next=(int)i;break;
                }
            }
        }
        xSemaphoreGive(cb_fs_lock);
        /* A failed multi-segment delete can still have retired a continuation. */
        cb_network_media_unlock(matched);
    }
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool current=cb_selected==CB_LOCAL_SPARK&&!strcmp(cb_local_spark_selection,id)&&
        spark_delete_choice(cb_notice)==SPARK_DELETE_CONFIRM;
    if(current){
        if(deleted){
            cb_record_ui_browse_locked();
            select_locked(remaining?CB_LOCAL_SPARK_LIST:next,remaining?row.recording_id:NULL);
        }else{
            strcpy(cb_notice,spark_delete_failed);
            cb_display_requested=cb_selected;
        }
    }
    xSemaphoreGive(cb_lock);
    if(current)cb_display_notify();
}

static bool spark_delete_key(const char *key,bool held){
    const bool action=!held&&!strcmp(key,"action");
    const bool manage=held&&!strcmp(key,"back");
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const unsigned choice=spark_delete_choice(cb_notice);
    bool shown=spark_delete_shown_locked(choice);
    if(cb_selected!=CB_LOCAL_SPARK||(!choice&&!(manage&&shown))){
        xSemaphoreGive(cb_lock);return false;
    }
    bool redraw=false,confirm=false;
    if(!held&&!strcmp(key,"back")){
        cb_notice[0]=0;redraw=true;
    }else if(!held&&choice&&(!strcmp(key,"left")||!strcmp(key,"right"))){
        strcpy(cb_notice,spark_delete_notices[SPARK_DELETE_CANCEL+SPARK_DELETE_CONFIRM-choice]);
        redraw=true;
    }else if((action||manage)&&shown){
        if(choice==SPARK_DELETE_CONFIRM)confirm=true;
        else{
            strcpy(cb_notice,spark_delete_notices[choice==SPARK_DELETE_CANCEL?SPARK_DELETE_ENTRY:SPARK_DELETE_CANCEL]);
            redraw=true;
        }
    }
    if(redraw)cb_display_requested=cb_selected;
    char id[CB_ID];if(confirm)strcpy(id,cb_local_spark_selection);
    xSemaphoreGive(cb_lock);
    if(confirm)spark_delete_selected(id);
    else if(redraw)cb_display_notify();
    return true;
}

enum { SPARK_OPTION_SEND, SPARK_OPTION_RETRY, SPARK_OPTION_DELETE, SPARK_OPTION_BACK, SPARK_OPTION_COUNT };
static const char *const spark_options[]={"SPARK OPTIONS 0","SPARK OPTIONS 1","SPARK OPTIONS 2","SPARK OPTIONS 3"};
static int spark_option(const char *notice){
    for(unsigned i=0;notice&&i<SPARK_OPTION_COUNT;i++)
        if(!strcmp(notice,spark_options[i]))return (int)i;
    return -1;
}
static bool spark_option_shown_locked(const char *id,int option){
    return cb_selected==CB_LOCAL_SPARK&&!strcmp(id,cb_local_spark_selection)&&
        !cb_record_active&&!cb_audio_unsaved&&!cb_display_busy&&!cb_panel_active()&&
        cb_display_requested==-1&&cb_display_spark_detail_shown_locked()&&
        !strcmp(cb_displayed.context.frame_id,id)&&
        (option<0||cb_displayed.context.monotonic_ms==(uint64_t)(option+4));
}
static bool spark_menu_key(const char *key,bool held){
    const bool action=!strcmp(key,"action"),back=!strcmp(key,"back");
    const int side=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
    char id[CB_ID];
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const int option=spark_option(cb_notice);
    if(cb_selected!=CB_LOCAL_SPARK||(option<0&&(!action||held))){xSemaphoreGive(cb_lock);return false;}
    strcpy(id,cb_local_spark_selection);
    if(held){
        if(side)cb_notice[0]=0;
        xSemaphoreGive(cb_lock);
        return !side;
    }
    if(!spark_option_shown_locked(id,option)){xSemaphoreGive(cb_lock);return true;}
    if(option<0||back||side||!action||option==SPARK_OPTION_BACK||option==SPARK_OPTION_RETRY){
        const bool retry=action&&option==SPARK_OPTION_RETRY;
        if(option<0)strcpy(cb_notice,spark_options[0]);
        else if(side)strcpy(cb_notice,spark_options[(option+SPARK_OPTION_COUNT+side)%SPARK_OPTION_COUNT]);
        else if(back||action)cb_notice[0]=0;
        cb_display_requested=cb_selected;
        xSemaphoreGive(cb_lock);
        if(retry)cb_network_wake();
        cb_display_notify();
        return true;
    }
    xSemaphoreGive(cb_lock);

    if(xSemaphoreTake(cb_fs_lock,pdMS_TO_TICKS(40))!=pdTRUE)return true;
    char owner[65];cb_settings_record_owner(owner);
    cb_local_spark_t row;
    const bool found=cb_local_spark_find_locked(owner,id,true,&row);
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool shown=found&&spark_option(cb_notice)==option&&spark_option_shown_locked(id,option);
    const bool ready=shown&&option==SPARK_OPTION_SEND&&cb_cloud_enabled()&&
        cb_id_valid(row.thread_id)&&cb_id_valid(row.message_id);
    const bool remove=shown&&option==SPARK_OPTION_DELETE&&!row.message_id[0]&&!row.awaiting_text;
    if(ready)cb_notice[0]=0;
    if(remove){
        strcpy(cb_notice,spark_delete_notices[SPARK_DELETE_CANCEL]);
        cb_display_requested=CB_LOCAL_SPARK;
    }
    xSemaphoreGive(cb_lock);xSemaphoreGive(cb_fs_lock);
    if(ready){
        cb_page_t source={.page=CB_INSPIRATION,.detail=0};
        strcpy(source.id,"native-note");
        strcpy(source.thread_id,row.thread_id);strcpy(source.message_id,row.message_id);
        cb_panel_handoff(&source,id);
    }
    if(remove)cb_display_notify();
    return true;
}
#endif

#ifdef CB_BOARD_V3_NON_TOUCH
static struct {
    char id[CB_ID], owner[65];
    unsigned generation, physical_generation;
} pending_open;

bool cb_local_spark_open_pending_locked(void)
{
    if (!pending_open.id[0]) return false;
    if (cb_display_input_generation_locked() != pending_open.generation ||
        cb_pm_physical_input_generation() != pending_open.physical_generation ||
        cb_selected != CB_LOCAL_SPARK_LIST || strcmp(cb_local_spark_selection, pending_open.id) ||
        cb_record_active || cb_rec_pressed || cb_audio_unsaved || cb_reconfiguring ||
        cb_power_shutting_down() || cb_panel_active() || cb_record_ui_snapshot_locked().card ||
        cb_display_is_standby_locked() || cb_notice[0]) {
        pending_open.id[0] = 0;
        return false;
    }
    return true;
}

void cb_local_spark_resume_open(unsigned storage_wait_ticks)
{
    if (xSemaphoreTake(cb_fs_lock, storage_wait_ticks) != pdTRUE) return;
    char owner[65];
    cb_settings_record_owner(owner);
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    if (cb_local_spark_open_pending_locked() && !cb_display_busy) {
        cb_local_spark_t row;
        if (cb_display_spark_list_shown_locked() && !strcmp(cb_displayed.context.frame_id, pending_open.id)) {
            if (!strcmp(owner, pending_open.owner) && cb_local_spark_find_locked(owner, pending_open.id, true, &row)) {
                cb_record_ui_browse_locked();
                cb_local_spark_open_row_locked(owner, &row);
            }
            pending_open.id[0] = 0;
        } else if (cb_display_requested != CB_LOCAL_SPARK_LIST) {
            pending_open.id[0] = 0;
        }
    }
    xSemaphoreGive(cb_lock);
    xSemaphoreGive(cb_fs_lock);
}
#endif

bool cb_local_spark_navigate(const char *key, bool held)
{
#ifdef CB_BOARD_V3_NON_TOUCH
    if(spark_delete_key(key,held)||spark_menu_key(key,held))return true;
#endif
    const bool back = !held && !strcmp(key, "back");
    if (back) {
#ifdef CB_BOARD_V3_NON_TOUCH
        char back_owner[65];
        cb_settings_record_owner(back_owner);
#endif
        xSemaphoreTake(cb_lock, portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
        if (cb_local_spark_return_row_locked(back_owner)) {
            xSemaphoreGive(cb_lock);
            cb_display_notify();
            return true;
        }
#endif
        bool selected = cb_selected == CB_LOCAL_SPARK || cb_selected == CB_LOCAL_SPARK_LIST;
        if (selected) {
            cb_record_ui_browse_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
            if (cb_selected == CB_LOCAL_SPARK) {
                char id[CB_ID]; strcpy(id, cb_local_spark_selection);
                select_locked(CB_LOCAL_SPARK_LIST, id);
            } else
#endif
            {
                int home = cb_reading_column(&cb_bundle, CB_BUILTIN_INSPIRATION, key, false);
                select_locked(home >= 0 ? home : CB_BUILTIN_HOME, NULL);
            }
        }
        const bool cached_back = cached_spark(cb_selected);
        xSemaphoreGive(cb_lock);
        if (selected) cb_display_notify();
        if (selected || !cached_back) return selected;
    }
    const int direction = !strcmp(key, "left") ? -1 : !strcmp(key, "right") ? 1 : 0;
#ifdef CB_BOARD_V3_NON_TOUCH
    if (!held && !strcmp(key, "action")) {
        char owner[65];
        cb_settings_record_owner(owner);
        xSemaphoreTake(cb_lock, portMAX_DELAY);
        if (cb_selected != CB_LOCAL_SPARK_LIST) { xSemaphoreGive(cb_lock); return false; }
        const bool painting = cb_display_busy || cb_display_requested == CB_LOCAL_SPARK_LIST;
        /* A settled list can have fallen back to its first visible row if
           the stored selection disappeared. Only trust that exact frame. */
        if (!painting && cb_display_spark_list_shown_locked())
            strcpy(cb_local_spark_selection, cb_displayed.context.frame_id);
        strcpy(pending_open.id, cb_local_spark_selection);
        strcpy(pending_open.owner, owner);
        pending_open.generation = cb_display_input_generation_locked();
        pending_open.physical_generation = cb_pm_physical_input_generation();
        xSemaphoreGive(cb_lock);
        if (!painting) cb_local_spark_resume_open(0);
        cb_display_notify();
        return true;
    }
#endif
    if (!direction && !back) return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if (held) {
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if (cb_selected == CB_LOCAL_SPARK || cb_selected == CB_LOCAL_SPARK_LIST) {
            int target = cb_reading_column(&cb_bundle,CB_BUILTIN_INSPIRATION,key,true);
            cb_record_ui_browse_locked();
            bool changed = target != CB_READING && !spark_row(target);
            if (changed) select_locked(target == -1 ? CB_BUILTIN_HOME : target,NULL);
            xSemaphoreGive(cb_lock);
            if (target == CB_READING) (void)cb_books_key("read-tab",false);
            else if (changed) cb_display_notify();
            return true;
        }
        xSemaphoreGive(cb_lock);
    }
#endif
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    bool needs_index = needs_spark_index_locked(key, held);
    xSemaphoreGive(cb_lock);
    if (!needs_index) return false;

    /* This runs in the navigation worker: keep a physical press pending across
       storage operations without blocking the separate GPIO and REC scanner. */
    if (xSemaphoreTake(cb_fs_lock, portMAX_DELAY) != pdTRUE) return false;
    char owner[65];
    cb_settings_record_owner(owner);
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    bool interrupted = cb_record_active || cb_reconfiguring || cb_power_shutting_down();
    needs_index = needs_spark_index_locked(key, held);
    if (interrupted || !needs_index) {
        xSemaphoreGive(cb_lock);
        xSemaphoreGive(cb_fs_lock);
        return interrupted;
    }
    int current = cb_selected;
    bool local = current == CB_LOCAL_SPARK;
#ifdef CB_BOARD_V3_NON_TOUCH
    const bool include_history = true;
    if (current == CB_LOCAL_SPARK_LIST) {
        cb_local_spark_t row;
        bool painted = !cb_display_busy && cb_display_requested == -1 &&
            !strcmp(cb_displayed.id, "local-spark-list") && cb_displayed.context.frame_id[0];
        const char *anchor = painted ? cb_displayed.context.frame_id : cb_local_spark_selection;
        bool ready = cb_local_spark_step_locked(owner, anchor, direction, include_history, &row);
        if (!ready && !cb_local_spark_find_locked(owner, anchor, include_history, &row))
            ready = cb_local_spark_nth_locked(owner, 0, include_history, &row);
        if (ready) {
            cb_record_ui_browse_locked();
            select_locked(CB_LOCAL_SPARK_LIST, row.recording_id);
        }
        xSemaphoreGive(cb_lock);
        xSemaphoreGive(cb_fs_lock);
        if (ready) cb_display_notify();
        return true;
    }
    /* A cached detail can be opened explicitly or replace an exact local
       detail after sync. Its Back returns to Sparks' primary browsing list. */
    if (back || (!held && direction && spark_row(current))) {
        const bool primary = cb_local_spark_select_primary_locked(current, owner);
        if (primary || back) {
            xSemaphoreGive(cb_lock);
            xSemaphoreGive(cb_fs_lock);
            if (primary) cb_display_notify();
            return primary;
        }
    }
#else
    const bool include_history = false;
#endif
    int first = -1, last = -1;
    for (unsigned i = 0; i < cb_bundle.count; i++) {
        if (!visible_spark_row((int)i, owner)) continue;
        if (first < 0) first = (int)i;
        last = (int)i;
    }
    int base = local ? (first >= 0 ? first : CB_BUILTIN_INSPIRATION) : current;
    int target = cb_reading_column(&cb_bundle, base, key, held);
    cb_local_spark_t recording;
    bool selected = false, read = false;
    bool short_row_navigation = !held && direction && current >= 0 && spark_row(current);
    if (short_row_navigation && spark_row(target) && !visible_spark_row(target, owner)) {
        for (int i=current+direction; i>=0 && (unsigned)i<cb_bundle.count; i+=direction) {
            if (!visible_spark_row(i, owner)) continue;
            cb_record_ui_browse_locked();
            select_locked(i, NULL);
            selected=true;
            break;
        }
        if(!selected)target=CB_LOCAL_SPARK;
    }

    if (local) {
        selected = true;
        if (!held && direction) {
            if (cb_local_spark_step_locked(owner, cb_local_spark_selection, direction, include_history, &recording)) {
                cb_record_ui_browse_locked();
                select_locked(CB_LOCAL_SPARK, recording.recording_id);
            } else if (first >= 0) {
                cb_record_ui_browse_locked();
                select_locked(direction > 0 ? first : last, NULL);
            }
        } else if (held && direction) {
            cb_record_ui_browse_locked();
            if (target == CB_READING) read = true;
            else if (!spark_row(target)) select_locked(target == -1 ? CB_BUILTIN_HOME : target, NULL);
        }
    } else if (!selected && (target==CB_LOCAL_SPARK||(!spark_row(current) && spark_row(target)) ||
               (!held && direction && (current == CB_BUILTIN_INSPIRATION ||
                   (direction < 0 && first >= 0 && current == first) ||
                   (direction > 0 && last >= 0 && current == last))))) {
        unsigned count = direction < 0 && spark_row(current) ? cb_local_spark_count_locked(owner, include_history) : 0;
        bool found = direction < 0 && spark_row(current)
            ? count && cb_local_spark_nth_locked(owner, count-1, include_history, &recording)
            : cb_local_spark_nth_locked(owner, 0, include_history, &recording);
        if (found) {
            cb_record_ui_browse_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
            select_locked(CB_LOCAL_SPARK_LIST, recording.recording_id);
#else
            select_locked(CB_LOCAL_SPARK, recording.recording_id);
#endif
            selected = true;
        }
    }
    bool refresh = selected && cb_display_requested != -1;
    xSemaphoreGive(cb_lock);
    xSemaphoreGive(cb_fs_lock);
    if (read) (void)cb_books_key("read-tab", false);
    else if (refresh) cb_display_notify();
    return selected;
}

cb_local_spark_open_t cb_local_spark_after_save(const char *recording_id, unsigned ui_revision)
{
    if (xSemaphoreTake(cb_fs_lock, 0) != pdTRUE) return CB_LOCAL_SPARK_RETRY;
    char owner[65];
    cb_settings_record_owner(owner);
    cb_local_spark_t recording;
    bool found = cb_local_spark_find_locked(owner, recording_id, false, &recording);
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    cb_record_ui_t ui = cb_record_ui_snapshot_locked();
    cb_local_spark_open_t outcome = CB_LOCAL_SPARK_STALE;
    if (!cb_record_active && !cb_audio_unsaved && !cb_reconfiguring &&
        ui.revision == ui_revision && !strcmp(ui.id, recording_id) &&
        !cb_power_shutting_down() && !cb_panel_active()) {
        if (!found) outcome = CB_LOCAL_SPARK_RETRY;
#ifdef CB_BOARD_V3_NON_TOUCH
        else if (cb_record_ui_open_saved_local_locked() || !ui.card) {
#else
        else if (!ui.card) {
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
            /* Only the list follows a saved recording without visible text. */
            cb_record_ui_browse_locked();
            select_locked(CB_LOCAL_SPARK_LIST, recording.recording_id);
#else
            select_locked(CB_LOCAL_SPARK, recording.recording_id);
#endif
            outcome = CB_LOCAL_SPARK_OPENED;
        }
    }
    xSemaphoreGive(cb_lock);
    xSemaphoreGive(cb_fs_lock);
    return outcome;
}

#ifdef CB_BOARD_V3_NON_TOUCH
enum {
    SPARK_LIST_TOTAL, SPARK_LIST_UPLOAD, SPARK_LIST_CHECK, SPARK_LIST_LOCAL, SPARK_LIST_SYNCED,
    SPARK_LIST_QUEUED, SPARK_LIST_RUNNING, SPARK_LIST_READY, SPARK_LIST_SILENT, SPARK_LIST_FAILED,
    SPARK_LIST_WAIT_MODEL, SPARK_LIST_EXCLUDED, SPARK_DETAIL_DELETE, SPARK_DETAIL_DELETE_FAILED,
    SPARK_DETAIL_TIME, SPARK_DETAIL_TIME_UNKNOWN, SPARK_DETAIL_DURATION, SPARK_DETAIL_SYNCED, SPARK_DETAIL_UPLOADING,
    SPARK_LIST_NEEDS_WIFI, SPARK_LIST_TEXT_SEEN, SPARK_DETAIL_SEND, SPARK_DETAIL_SEND_WAIT,
    SPARK_LIST_ROWS=4
};
static void list_label(uint8_t *frame,unsigned y,unsigned index);

static bool spark_live_text(uint8_t *frame,unsigned top,const char owner[65],const char *id){
#ifdef ESP_PLATFORM
    if(cb_live_spark_excerpt(frame,top,owner,id))return true;
#endif
    return cb_local_spark_preview_frame_locked(frame,top,owner,id);
}

static unsigned spark_month_days(unsigned year,unsigned month){
    static const uint8_t days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    /* Recorded wall times are limited to 2020–2099 by the device clock. */
    return days[month-1]+(month==2&&(year&3u)==0);
}

static int spark_display_offset(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    int offset=cb_utc_offset_known?cb_utc_offset_minutes:1440;
    xSemaphoreGive(cb_lock);
    return offset;
}

static unsigned spark_time_pair(const char *value){
    return value[0]>='0'&&value[0]<='9'&&value[1]>='0'&&value[1]<='9'?
        (unsigned)(value[0]-'0')*10+(unsigned)(value[1]-'0'):100;
}

static bool spark_local_stamp(const char *value,int offset,char stamp[12]){
    if(offset< -840||offset>840||strlen(value)<20||value[4]!='-'||value[7]!='-'||
       value[10]!='T'||value[13]!=':'||value[16]!=':')return false;
    unsigned century=spark_time_pair(value),year_tail=spark_time_pair(value+2);
    unsigned year=century*100+year_tail,month=spark_time_pair(value+5),day=spark_time_pair(value+8);
    unsigned hour=spark_time_pair(value+11),minute=spark_time_pair(value+14);
    if(century!=20||year_tail<20||year_tail>99||month<1||month>12||
       day<1||day>spark_month_days(year,month)||hour>=24||minute>=60||spark_time_pair(value+17)>=60)return false;

    const char *zone=value+19;
    if(*zone=='.'){
        const char *fraction=++zone;
        while(*zone>='0'&&*zone<='9')zone++;
        if(zone==fraction)return false;
    }
    int source_offset=0;
    if(strcmp(zone,"Z")){
        if(strlen(zone)!=6||(*zone!='+'&&*zone!='-')||zone[3]!=':')return false;
        unsigned hours=spark_time_pair(zone+1),minutes=spark_time_pair(zone+4);
        if(hours>14||minutes>=60||(hours==14&&minutes))return false;
        source_offset=(int)(hours*60+minutes);
        if(*zone=='-')source_offset=-source_offset;
    }

    int local=(int)(hour*60+minute)+offset-source_offset;
    while(local<0){
        local+=1440;
        if(--day==0){
            if(--month==0){month=12;year--;}
            day=spark_month_days(year,month);
        }
    }
    while(local>=1440){
        local-=1440;
        if(++day>spark_month_days(year,month)){
            day=1;
            if(++month>12){month=1;year++;}
        }
    }
    const unsigned local_hour=(unsigned)local/60,local_minute=(unsigned)local%60;
    snprintf(stamp,12,"%02u/%02u %02u:%02u",month%100,day%100,local_hour%100,local_minute%100);
    return true;
}

static void spark_metadata(uint8_t *frame,const cb_local_spark_t *row,unsigned y,unsigned ordinal,int offset){
    char stamp[12],duration[12];
    const bool has_stamp=spark_local_stamp(row->created_at,offset,stamp);
    const unsigned seconds=row->duration_ms/1000u+(row->duration_ms%1000u>=500u);
    snprintf(duration,sizeof(duration),"%02u:%02u",seconds/60u,seconds%60u);
    if(ordinal){
        char number[12];
        snprintf(number,sizeof(number),"%02u",ordinal);
        if(has_stamp)cb_ui_ascii_text(frame,stamp,40,y);
        cb_ui_ascii_text(frame,duration,232,y);
        cb_ui_ascii_text(frame,number,488-16*(unsigned)strlen(number),y);
    }else{
        list_label(frame,CB_SPARK_DETAIL_TIME,has_stamp?SPARK_DETAIL_TIME:SPARK_DETAIL_TIME_UNKNOWN);
        if(has_stamp)cb_ui_ascii_text(frame,stamp,200,CB_SPARK_DETAIL_TIME);
        list_label(frame,CB_SPARK_DETAIL_AUDIO,SPARK_DETAIL_DURATION);
        cb_ui_ascii_text(frame,duration,200,CB_SPARK_DETAIL_AUDIO);
    }
}

static void spark_bitmap(uint8_t *frame,unsigned y,const uint8_t *pixels,unsigned height,bool title){
    if(!pixels)return;
    for(unsigned row=0;row<height;row++){
        const uint8_t *ink=pixels+row*CB_SPARK_TITLE_ROW_BYTES;
        const bool reinforce=title&&row>0&&row+1<height;
        uint8_t *out=frame+(y+row)*66+5,previous=0xff;
        for(unsigned x=0;x<CB_SPARK_TITLE_ROW_BYTES;x++){
            const uint8_t here=ink[x],next=x+1<CB_SPARK_TITLE_ROW_BYTES?ink[x+1]:0xff;
            const uint8_t left=(uint8_t)((here>>1)|(previous<<7));
            const uint8_t right=(uint8_t)((here<<1)|(next>>7));
            /* Strengthen the right edge by one dot, retaining one-dot white gaps. */
            out[x]=(uint8_t)(here&(left|~right));
            /* Titles also gain a vertical edge, without closing a one-dot gap. */
            if(reinforce)out[x]&=(uint8_t)((ink-CB_SPARK_TITLE_ROW_BYTES)[x]|~ink[x+CB_SPARK_TITLE_ROW_BYTES]);
            previous=here;
        }
    }
}
bool cb_local_spark_reminder_frame_locked(uint8_t *frame,unsigned rotation,const char *after,unsigned top,unsigned rows,
                                        char id[CB_ID]){
    enum { EXCERPT_OFFSET=CB_SPARK_TITLE_HEIGHT+8 };
    if(id)id[0]=0;
    if(rows<EXCERPT_OFFSET+CB_SPARK_EXCERPT_HEIGHT||
       top>CB_FRAME_BYTES/66-EXCERPT_OFFSET-CB_SPARK_EXCERPT_HEIGHT)return false;
    char owner[65];
    cb_settings_record_owner(owner);
    const uint8_t *title,*excerpt;
    if(!cb_local_spark_reminder_ink_locked(owner,rotation,after,&title,&excerpt,id))return false;
    spark_bitmap(frame,top,title,CB_SPARK_TITLE_HEIGHT,true);
    spark_bitmap(frame,top+EXCERPT_OFFSET,excerpt,CB_SPARK_EXCERPT_HEIGHT,false);
    return true;
}
static unsigned verified_label(const char owner[65],const cb_local_spark_t *row){
    static const unsigned labels[]={
        [CB_SPARK_UNVERIFIED]=SPARK_LIST_CHECK,[CB_SPARK_QUEUED]=SPARK_LIST_QUEUED,
        [CB_SPARK_RUNNING]=SPARK_LIST_RUNNING,[CB_SPARK_READY]=SPARK_LIST_READY,
        [CB_SPARK_SILENT]=SPARK_LIST_SILENT,[CB_SPARK_FAILED]=SPARK_LIST_FAILED,
        [CB_SPARK_WAIT_MODEL]=SPARK_LIST_WAIT_MODEL,[CB_SPARK_EXCLUDED]=SPARK_LIST_EXCLUDED,
    };
    return labels[cb_local_spark_result_locked(owner,row)];
}
static void spark_status_label(uint8_t *frame,unsigned y,const char owner[65],
                               const cb_local_spark_t *row,bool has_excerpt){
    unsigned label;
    int percent=-1;
    if(row->message_id[0])label=verified_label(owner,row);
    else{
        bool active=false;
        percent=cb_network_upload_percent(row->recording_id,&active);
        if(!cb_settings_upload_allowed())label=SPARK_LIST_LOCAL;
        else if(cb_live_spark_text_seen(owner,row->recording_id))label=SPARK_LIST_TEXT_SEEN;
        else if(!cb_wifi_ready)label=SPARK_LIST_NEEDS_WIFI;
        else label=active&&percent>=0&&percent<100?SPARK_DETAIL_UPLOADING:SPARK_LIST_UPLOAD;
    }
    if(has_excerpt&&label==SPARK_LIST_READY)label=SPARK_DETAIL_SYNCED;
    list_label(frame,y,label);
    if(percent>=0){
        char progress[12];
        snprintf(progress,sizeof(progress),"%d%%",percent);
        cb_ui_ascii_text(frame,progress,392,y);
    }
}
#ifdef ESP_PLATFORM
static char visible_owner[65],visible_selection[CB_ID],visible_rows[SPARK_LIST_ROWS][CB_ID];
bool cb_local_spark_visible_pending_locked(const char owner[65],const char *selected,bool list){
    if(cb_local_spark_result_pending_locked(owner,selected))return true;
    if(!list||strcmp(owner,visible_owner)||strcmp(selected,visible_selection))return false;
    for(unsigned i=0;i<SPARK_LIST_ROWS;i++)
        if(cb_local_spark_result_pending_locked(owner,visible_rows[i]))return true;
    return false;
}
static bool spark_row_due(const char owner[65],const char *id,bool pending_only,uint64_t now){
    return (!pending_only||cb_local_spark_result_pending_locked(owner,id))&&cb_local_spark_probe_locked(owner,id,now);
}
bool cb_local_spark_visible_probe_locked(const char owner[65],const char *selected,bool list,
                                        bool pending_only,uint64_t now,char id[CB_ID]){
    if(spark_row_due(owner,selected,pending_only,now)){
        strcpy(id,selected);
        return true;
    }
    if(!list||strcmp(owner,visible_owner)||strcmp(selected,visible_selection))return false;
    for(unsigned i=0;i<SPARK_LIST_ROWS;i++)
        if(spark_row_due(owner,visible_rows[i],pending_only,now)){
            strcpy(id,visible_rows[i]);
            return true;
        }
    return false;
}
#endif
#endif

bool cb_local_spark_frame_locked(uint8_t *frame, const char *recording_id, cb_page_t *page, const char *notice)
{
    char owner[65];
    cb_settings_record_owner(owner);
    cb_local_spark_t recording;
    /* Render the exact selected ID even if the verified cache just arrived. */
#ifdef CB_BOARD_V3_NON_TOUCH
    const bool include_history = true;
#else
    (void)page;(void)notice;
    const bool include_history = false;
#endif
    if (!cb_local_spark_find_locked(owner, recording_id, include_history, &recording)) return false;

#ifdef CB_BOARD_V3_NON_TOUCH
    memset(frame,0xff,CB_FRAME_BYTES);
    cb_ui_ascii_text(frame,"Sparks",40,CB_SPARK_DETAIL_HEADER);
    memset(frame+149*66+5,0,56);
    const uint8_t *title=cb_local_spark_title_locked(owner,&recording);
    const uint8_t *excerpt=cb_local_spark_excerpt_locked(owner,&recording);
    char question[CB_ZHIHU_ID];
    const bool quote=!title&&cb_local_spark_zhihu_locked(owner,recording_id,question);
    if(title)spark_bitmap(frame,CB_SPARK_DETAIL_TITLE,title,CB_SPARK_TITLE_HEIGHT,true);
    else if(quote)(void)cb_zhihu_explore_note_title(frame,CB_SPARK_DETAIL_TITLE,question);
    const unsigned body=quote?CB_SPARK_DETAIL_TITLE+76:title?CB_SPARK_DETAIL_BODY:CB_SPARK_DETAIL_TITLE;
    const bool has_text=excerpt||spark_live_text(frame,body,owner,recording_id);
    if(excerpt)spark_bitmap(frame,body,excerpt,CB_SPARK_EXCERPT_HEIGHT,false);
    memset(frame+367*66+5,0,56);
    spark_metadata(frame,&recording,0,0,spark_display_offset());
    if(!has_text||recording.message_id[0])
        spark_status_label(frame,CB_SPARK_DETAIL_STATUS,owner,&recording,has_text);
    if(page)strcpy(page->context.frame_id,recording_id);
    list_label(frame,CB_SPARK_DETAIL_ACTION,
        cb_id_valid(recording.message_id)&&cb_id_valid(recording.thread_id)?SPARK_DETAIL_SEND:SPARK_DETAIL_SEND_WAIT);
    if(!recording.message_id[0]&&!recording.awaiting_text){
        if(page){
            strcpy(page->context.frame_id,recording_id);
            page->context.monotonic_ms=spark_delete_choice(notice);
        }
        if(notice&&(!strcmp(notice,spark_delete_failed)||spark_delete_choice(notice)))
            list_label(frame,CB_SPARK_DETAIL_ACTION,!strcmp(notice,spark_delete_failed)?SPARK_DETAIL_DELETE_FAILED:SPARK_DETAIL_DELETE);
    }
    const int option=spark_option(notice);
    if(option>=0){
        if(page)page->context.monotonic_ms=(uint64_t)(option+4);
        cb_record_ui_local_spark_menu(frame,(unsigned)option,
            cb_id_valid(recording.message_id)&&cb_id_valid(recording.thread_id),
            !recording.message_id[0]&&!recording.awaiting_text);
    }
#else
    cb_record_ui_capture_base(frame);
    cb_record_ui_tabs(frame, CB_INSPIRATION);
    unsigned seconds=(recording.duration_ms+500u)/1000u;
    char duration[20];
    snprintf(duration,sizeof(duration),"REC  %02u:%02u",seconds/60u,seconds%60u);
    cb_ui_ascii_text(frame,duration,42,248);
    if(recording.created_at[0])cb_ui_ascii_text(frame,recording.created_at,42,310);
    if(recording.awaiting_text){
        cb_record_ui_after_hint(frame,0,true);
    }
    else if(recording.message_id[0])cb_record_ui_after_hint(frame,10,true);
    else if(cb_settings_upload_allowed())cb_record_ui_after_hint(frame,9,true);
    else cb_record_ui_offline_frame(frame,CB_OFFLINE_LOCAL);
#endif
    return true;
}

#ifdef CB_BOARD_V3_NON_TOUCH
static void list_label(uint8_t *frame, unsigned y, unsigned index)
{
    const unsigned char *data = cb_ui_spark_list[index];
    unsigned at = 0;
    uint8_t *out = frame + y * 66;
    memset(out,0xff,50*66);
    for (unsigned i = 0; i < cb_ui_spark_list_size[index];) {
        unsigned tag = data[i++], count = (tag & 127u) + 1;
        if (tag == 128u) {
            count = (data[i++] & 127u) + 1;
            memset(out + at, data[i++], count);
        } else if (!(tag & 128u)) { memcpy(out + at, data + i, count); i += count; }
        at += count;
    }
}

bool cb_local_spark_list_frame_locked(uint8_t *frame, const char *selected_id, cb_page_t *page)
{
    char owner[65];
    cb_settings_record_owner(owner);
    const bool include_history = true;

    unsigned rank = 0;
    if (selected_id[0]) (void)cb_local_spark_rank_locked(owner, selected_id, include_history, &rank);
    unsigned total = cb_local_spark_count_locked(owner, include_history);
    unsigned start = rank / SPARK_LIST_ROWS * SPARK_LIST_ROWS;
    unsigned last_full_start = total > SPARK_LIST_ROWS ? total - SPARK_LIST_ROWS : 0;
    if (start > last_full_start) start = last_full_start;
    cb_local_spark_t row;
#ifdef ESP_PLATFORM
    strcpy(visible_owner,owner);
    strcpy(visible_selection,selected_id);
    memset(visible_rows,0,sizeof(visible_rows));
#endif
    if (!cb_local_spark_nth_locked(owner, start, include_history, &row)) return false;
    memset(frame, 0xff, CB_FRAME_BYTES);
    cb_record_ui_tabs(frame, CB_INSPIRATION);
    strcpy(page->id, "local-spark-list");
    const int offset=spark_display_offset();
    for (unsigned n = 0; n < SPARK_LIST_ROWS; n++) {
        if (n && !cb_local_spark_nth_locked(owner, start + n, include_history, &row)) break;
#ifdef ESP_PLATFORM
        strcpy(visible_rows[n],row.recording_id);
#endif
        const unsigned y=CB_SPARK_LIST_FIRST_ROW+CB_SPARK_LIST_ROW_HEIGHT*n;
        const uint8_t *title=cb_local_spark_title_locked(owner,&row);
        const uint8_t *excerpt=cb_local_spark_excerpt_locked(owner,&row);
        if(title)spark_bitmap(frame,y+4,title,CB_SPARK_TITLE_HEIGHT,true);
        if(excerpt)spark_bitmap(frame,y+(title?40:4),excerpt,CB_SPARK_EXCERPT_HEIGHT,false);
        else if(!spark_live_text(frame,y+(title?38:4),owner,row.recording_id)){
            if(row.message_id[0])spark_status_label(frame,y+(title?42:4),owner,&row,false);
            else cb_record_ui_spark_wait(frame,y+4,cb_wifi_ready);
        }
        spark_metadata(frame,&row,y+CB_SPARK_LIST_METADATA_Y,start+n+1,offset);
        if (rank == start + n) {
            strcpy(page->context.frame_id, row.recording_id);
            for (unsigned line = y; line < y + CB_SPARK_MARK_HEIGHT; line++)
                frame[line * 66 + CB_SPARK_MARK_BYTE] = CB_SPARK_MARK_INK;
        }
        memset(frame + (y + 130) * 66 + 5, 0, 56);
    }
    /* The thumb follows the visible window. Moving within one window
       still changes only the selection marker on the e-paper panel. */
    if(total>SPARK_LIST_ROWS){
        unsigned width=160*SPARK_LIST_ROWS/total;
        if(width<8)width=8;
        unsigned left=184+(160-width)*start/last_full_start;
        memset(frame+750*66+23,0,20);
        for(unsigned y=747;y<754;y++)for(unsigned x=left;x<left+width;x++)
            frame[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
    }
    char count[12];
    snprintf(count,sizeof(count),"%u",total);
    cb_ui_ascii_text(frame,count,488-16*(unsigned)strlen(count),743);
    return true;
}
#endif

bool cb_local_spark_cover_locked(uint32_t *duration_ms)
{
    char owner[65];
    cb_settings_record_owner(owner);
#ifdef CB_BOARD_V3_NON_TOUCH
    return cb_local_spark_recent_locked(owner,duration_ms);
#else
    cb_local_spark_t recording;
    if(!cb_local_spark_nth_locked(owner,0,false,&recording))return false;
    *duration_ms=recording.duration_ms;
    return true;
#endif
}
