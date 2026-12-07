#include "app.h"
#include "board_ota.h"
#include "action_dictation.h"
#include "device_panel.h"
#include "device_tools.h"
#include "books.h"
#include "capture_routing.h"
#include "power_idle.h"
#include "power_control.h"
#include "peripherals.h"
#include "record_ui.h"
#include "live_pcm.h"
#include "connection_feedback.h"
#include <string.h>
#include "item_menu.h"
#include "network_status.h"
#include "local_spark_view.h"
#include "cloud_config.h"
#include "home_dashboard.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "nvs.h"
#include "zhihu_explore.h"
#endif
static cb_menu_t menu;
static cb_item_command_t target;
static cb_page_t creative_page;
static const char *const physical_keys[]={"none","left","right","action","back","home","power","manage"};
static unsigned physical_key,physical_sequence;
static bool physical_held;
static uint64_t physical_at;
static void task_menu(const cb_page_t *page){menu.task=!!(page->appearance&CB_TASK);menu.running=!!(page->appearance&CB_TASK_RUNNING);menu.completed=!!(page->appearance&CB_TASK_COMPLETED);menu.on_break=!!(page->appearance&CB_TASK_BREAK);}
void cb_management_target_locked(cJSON *report){
    if(menu.phase!=CB_MENU_WAIT||!target.action[0])return;
    cJSON *proof=cJSON_AddObjectToObject(report,"managementTarget");
    cJSON_AddStringToObject(proof,"threadId",target.thread);cJSON_AddStringToObject(proof,"frameId",target.frame);
    cJSON_AddStringToObject(proof,"bundleRevision",target.revision);cJSON_AddStringToObject(proof,"action",target.action);
}
void cb_management_cancel_locked(void){menu.phase=CB_MENU_IDLE;}
void cb_management_record_complete_locked(void){
 if(cb_record_active||!cb_display_valid||!cb_id_valid(cb_displayed.thread_id))return;
 /* Consume the completed recording once its text is physically shown. Keep
    the text readable; Action opens the same menu as any other note. */
 (void)cb_record_ui_completion_locked(&cb_displayed,cb_display_revision);
}
bool cb_management_active(void){xSemaphoreTake(cb_lock,portMAX_DELAY);bool active=menu.phase!=CB_MENU_IDLE;xSemaphoreGive(cb_lock);return active;}
void cb_management_shown_locked(const char *notice){if(menu.phase!=CB_MENU_IDLE&&!strcmp(notice,cb_menu_notice(&menu)))menu.shown=true;}
void cb_item_result(bool applied){xSemaphoreTake(cb_lock,portMAX_DELAY);if(menu.phase==CB_MENU_WAIT){if(applied&&(!strcmp(target.action,"ai_start")||!strcmp(target.action,"ai_inbox"))){for(unsigned i=0;i<cb_bundle.count;i++)if(!strcmp(cb_bundle.pages[i].thread_id,target.thread)&&cb_bundle.pages[i].detail==0){cb_selected=(int)i;break;}}menu.phase=CB_MENU_IDLE;if(applied)cb_notice[0]=0;else strcpy(cb_notice,menu.creative?"CREATE FAILED":"MANAGE FAILED");cb_display_requested=cb_selected;}xSemaphoreGive(cb_lock);}
void cb_item_failure(const char *reason){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(!strcmp(cb_notice,"CREATE FAILED")){
  if(!strcmp(reason,"ai_disabled"))strcpy(cb_notice,"AI SETUP");
  else if(!strcmp(reason,"research_question_required"))strcpy(cb_notice,"RESEARCH QUESTION");
  cb_display_requested=cb_selected;
 }
 xSemaphoreGive(cb_lock);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned explore_row;
static cb_explore_mode_t explore_mode;
static bool explore_pin_failed;
static char explore_qr_question[CB_ZHIHU_ID],explore_qr_frame[CB_ID];
typedef struct { char owner[65],id[CB_ZHIHU_ID]; } explore_pin_t;
static explore_pin_t explore_pin;

void cb_zhihu_explore_init(const char *owner){
    strcpy(explore_pin.owner,owner);
    nvs_handle_t handle;
    if(!owner[0]||nvs_open("cb_cloud",NVS_READONLY,&handle)!=ESP_OK)return;
    explore_pin_t saved={0};
    size_t bytes=sizeof(saved);
    const bool loaded=nvs_get_blob(handle,"explore_pin",&saved,&bytes)==ESP_OK;
    nvs_close(handle);
    if(loaded&&bytes==sizeof(saved)&&!saved.owner[sizeof(saved.owner)-1]&&
       !saved.id[sizeof(saved.id)-1]&&!strcmp(saved.owner,owner)&&cb_zhihu_question_id(saved.id))
        strcpy(explore_pin.id,saved.id);
}

static const char *cached_explore_question(const cb_page_t *page){
    if(page->page!=CB_CUSTOM1||strncmp(page->thread_id,"zhx_",4))return NULL;
    const char *id=page->thread_id+4;
    return cb_zhihu_question_id(id)?id:NULL;
}

static const char *selected_explore_detail_locked(void){
    if(!cb_workspace_explore(cb_workspace_layout(&cb_bundle)))return NULL;
    if(cb_selected==CB_BUILTIN_EXPLORE)
        return explore_mode==CB_EXPLORE_DETAIL?cb_zhihu_explore_snapshot_id(explore_row):NULL;
    if(cb_selected<0||(unsigned)cb_selected>=cb_bundle.count)return NULL;
    return cb_zhihu_explore_detail_id(&cb_bundle.pages[cb_selected]);
}

bool cb_zhihu_explore_annotation_locked(const cb_page_t *page){
    const char *shown=cb_zhihu_explore_detail_id(page),*selected=selected_explore_detail_locked();
    return shown&&selected&&!strcmp(shown,selected)&&cb_record_ui_zhihu_current_locked(shown);
}

bool cb_zhihu_explore_capture_locked(cb_context_t *context){
    const char *shown=cb_zhihu_explore_detail_id(&cb_displayed),*selected=selected_explore_detail_locked();
    if(!shown||!selected||strcmp(shown,selected)||cb_display_busy||cb_display_requested!=-1||
       !cb_display_explore_shown_locked())return false;
    if(cb_selected==CB_BUILTIN_EXPLORE){
        if(strcmp(cb_displayed.id,cb_zhihu_explore_frame_id(CB_EXPLORE_DETAIL)))return false;
    }else if((!cb_display_valid||!cb_display_context_valid||strcmp(cb_display_revision,cb_bundle.revision)||
              strcmp(cb_displayed.id,cb_bundle.pages[cb_selected].id))&&!cb_zhihu_explore_annotation_locked(&cb_displayed)){
        return false;
    }
    strcpy(context->frame_id,CB_ZHIHU_QUESTION_PREFIX);
    strcat(context->frame_id,shown);
    return true;
}

int cb_zhihu_explore_cached_page_locked(const char *id,bool detail){
    for(unsigned i=0;i<cb_bundle.count;i++){
        const cb_page_t *page=&cb_bundle.pages[i];
        if(page->detail!=(detail?0:-1)||page->appearance&CB_THEME_COVER)continue;
        const char *question=cached_explore_question(page);
        if(question&&!strcmp(id,question))return (int)i;
    }
    return -1;
}

static int snapshot_row(const char *id){
    for(unsigned i=0;i<cb_zhihu_explore_snapshot_count();i++)
        if(!strcmp(cb_zhihu_explore_snapshot_id(i),id))return (int)i;
    return -1;
}

const char *cb_zhihu_explore_pin_locked(void){
    if(!explore_pin.id[0]||!cb_workspace_explore(cb_workspace_layout(&cb_bundle)))return "";
    if(snapshot_row(explore_pin.id)>=0||cb_zhihu_explore_cached_page_locked(explore_pin.id,true)>=0)
        return explore_pin.id;
    return "";
}

cb_explore_view_t cb_zhihu_explore_view_locked(void){
    cb_explore_view_t view={.mode=explore_mode,.row=explore_row,.pin_failed=explore_pin_failed};
    strcpy(view.question,explore_mode==CB_EXPLORE_QR?explore_qr_question:cb_zhihu_explore_snapshot_id(explore_row));
    view.pinned=!strcmp(view.question,cb_zhihu_explore_pin_locked());
    return view;
}

static void explore_list_locked(void){
    explore_mode=CB_EXPLORE_LIST;
    explore_pin_failed=false;
}

static int open_home_explore_locked(const char *id){
    if(!id[0]||strcmp(id,cb_zhihu_explore_pin_locked()))return CB_BUILTIN_HOME;
    explore_pin_failed=false;
    const int cached=cb_zhihu_explore_cached_page_locked(id,true);
    if(cached>=0)return cached;
    const int row=snapshot_row(id);
    if(row<0)return CB_BUILTIN_HOME;
    explore_row=(unsigned)row;
    explore_mode=CB_EXPLORE_DETAIL;
    return CB_BUILTIN_EXPLORE;
}

static void save_explore_pin(const explore_pin_t *next){
    bool saved=false;
    nvs_handle_t handle;
    if(next->owner[0]&&nvs_open("cb_cloud",NVS_READWRITE,&handle)==ESP_OK){
        saved=nvs_set_blob(handle,"explore_pin",next,sizeof(*next))==ESP_OK&&nvs_commit(handle)==ESP_OK;
        nvs_close(handle);
    }
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(!strcmp(next->owner,explore_pin.owner)){
        if(saved)explore_pin=*next;
        explore_pin_failed=!saved;
        if(cb_selected==CB_BUILTIN_EXPLORE||
           (cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&
            cb_bundle.pages[cb_selected].page==CB_CUSTOM1))
            cb_display_requested=cb_selected;
    }
    xSemaphoreGive(cb_lock);
    cb_display_notify();
}

static bool explore_key(const char *key,bool held,bool remote){
    if(held||remote)return false;
    const bool action=!strcmp(key,"action"),back=!strcmp(key,"back");
    const int side=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
    if(!action&&!back&&!side)return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool native=cb_selected==CB_BUILTIN_EXPLORE;
    const cb_page_t *selected=cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count?
        &cb_bundle.pages[cb_selected]:NULL;
    const char *cached=selected?cached_explore_question(selected):NULL;
    if((!native&&!cached)||!cb_workspace_explore(cb_workspace_layout(&cb_bundle))){
        xSemaphoreGive(cb_lock);return false;
    }
    const cb_explore_view_t view=cb_zhihu_explore_view_locked();
    const bool shown=native?
        !strcmp(cb_displayed.id,cb_zhihu_explore_frame_id(view.mode))&&!strcmp(cb_displayed.message_id,view.question):
        cb_display_valid&&cb_display_context_valid&&!strcmp(cb_displayed.id,selected->id)&&
        !strcmp(cb_display_revision,cb_bundle.revision);
    if(!shown||cb_display_busy||cb_display_requested!=-1||cb_record_active||cb_audio_unsaved){
        xSemaphoreGive(cb_lock);return true;
    }
    if(!native&&selected->detail<0){xSemaphoreGive(cb_lock);return false;}
    const char *id=native?view.question:cached;
    int target=cb_selected;
    explore_pin_failed=false;
    if(native&&view.mode==CB_EXPLORE_LIST){
        if(action)explore_mode=CB_EXPLORE_DETAIL;
        else if(back){
            target=cb_bundle_home(&cb_bundle);
            if(target==-1)target=CB_BUILTIN_HOME;
        }else{
            unsigned count=cb_zhihu_explore_snapshot_count();
            explore_row=(explore_row+count+(side>0?1u:count-1))%count;
        }
    }else if(native&&view.mode==CB_EXPLORE_QR){
        if(action){xSemaphoreGive(cb_lock);return true;}
        target=cb_page_find(&cb_bundle,explore_qr_frame);
        if(target<0||cb_bundle.pages[target].detail<0||
           !cached_explore_question(&cb_bundle.pages[target])||
           strcmp(cached_explore_question(&cb_bundle.pages[target]),id)){
            target=cb_zhihu_explore_cached_page_locked(id,true);
            if(target<0){
                const int row=snapshot_row(id);
                if(row>=0){explore_row=(unsigned)row;explore_mode=CB_EXPLORE_DETAIL;}
                else explore_list_locked();
                target=CB_BUILTIN_EXPLORE;
            }
        }
    }else if(action){
        explore_pin_t next=explore_pin;
        if(!strcmp(next.id,id))next.id[0]=0;
        else strcpy(next.id,id);
        xSemaphoreGive(cb_lock);
        save_explore_pin(&next);
        return true;
    }else if(side){
        if(!native&&cb_navigate(&cb_bundle,cb_selected,key,false)!=cb_selected){
            xSemaphoreGive(cb_lock);return false;
        }
        strcpy(explore_qr_question,id);
        strcpy(explore_qr_frame,native?"":selected->id);
        explore_mode=CB_EXPLORE_QR;target=CB_BUILTIN_EXPLORE;
    }else if(native)explore_list_locked();
    else {xSemaphoreGive(cb_lock);return false;}
    cb_record_ui_browse_locked();
    cb_notice[0]=0;cb_selected=cb_display_requested=target;
    xSemaphoreGive(cb_lock);
    cb_display_notify();
    return true;
}

static bool standalone_home_locked(void){
    return cb_selected==CB_BUILTIN_HOME||cb_selected==-1||
        (cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_HOME);
}
static bool home_entry_allowed_locked(bool page_tap){
    return standalone_home_locked()&&menu.phase==CB_MENU_IDLE&&!cb_panel_active()&&
        !cb_record_ui_snapshot_locked().card&&!cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&
        !cb_reconfiguring&&!cb_power_shutting_down()&&
        (page_tap?cb_display_default_home_navigation_locked():cb_display_home_navigation_locked());
}

static int home_next_target_locked(const cb_home_choice_t *choice){
    const cb_page_kind_t kind=choice->next_page;
    if(choice->next_id[0]&&!strcmp(choice->next_revision,cb_bundle.revision)){
        const int exact=cb_page_find(&cb_bundle,choice->next_id);
        if(exact>=0&&cb_bundle.pages[exact].page==kind&&cb_bundle.pages[exact].detail>=0&&
           !(cb_bundle.pages[exact].appearance&(CB_THEME_COVER|CB_TASK_COMPLETED)))return exact;
    }
    /* A removed home question must never open another note. Repaint Home. */
    if(kind==CB_INSPIRATION)return CB_BUILTIN_HOME;
    for(unsigned i=0;i<cb_bundle.count;i++){
        const cb_page_t *page=&cb_bundle.pages[i];
        if(page->page==kind&&page->detail<0&&!(page->appearance&CB_THEME_COVER))return (int)i;
    }
    return kind==CB_AI?CB_BUILTIN_AI:CB_BUILTIN_THINKING;
}

static bool __attribute__((noinline)) home_dashboard_key(const char *key,bool held,bool remote){
    const int direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
    if(held||remote||(!direction&&strcmp(key,"action")))return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(!home_entry_allowed_locked(true)){xSemaphoreGive(cb_lock);return false;}
    if(direction){
        const bool moved=cb_display_home_move_locked(direction);
        xSemaphoreGive(cb_lock);
        if(moved)cb_display_notify();
        return moved;
    }
    cb_home_choice_t choice={0};
    const bool consumed=cb_display_home_choice_locked(&choice);
    if(consumed&&choice.slot==CB_HOME_SLOT_NEXT){
        cb_record_ui_browse_locked();cb_notice[0]=0;
        cb_selected=cb_display_requested=home_next_target_locked(&choice);
    }else if(consumed&&choice.slot==CB_HOME_SLOT_EXPLORE){
        cb_record_ui_browse_locked();cb_notice[0]=0;
        cb_selected=cb_display_requested=open_home_explore_locked(choice.explore_pin);
    }
    xSemaphoreGive(cb_lock);
    if(!consumed)return false;
    if(choice.slot==CB_HOME_SLOT_SPARKS)cb_local_spark_home_open(choice.spark_id);
    else if(choice.slot==CB_HOME_SLOT_READING&&!choice.zhihu_id[0]){
        if(!choice.book_id[0]||!cb_books_home_open(choice.book_id,choice.book_version))
            (void)cb_books_key("read-tab",false);
    }else if(choice.slot==CB_HOME_SLOT_NEXT||choice.slot==CB_HOME_SLOT_EXPLORE)cb_display_notify();
    else if(choice.slot==CB_HOME_SLOT_FOCUS)cb_panel_focus_open();
    return true;
}
#endif
/* Menu state and full page snapshots are unnecessary on the local
   Sparks and reading paths, which already call down into storage. */
static void __attribute__((noinline)) dispatch_cached_page(const char *key,bool held,bool remote);
static void key_dispatch(const char *key,bool held,bool remote,bool top_power,bool action_chord){
    const bool back=!strcmp(key,"back");
    if(!remote&&!top_power&&(back||!strcmp(key,"power")||!strcmp(key,"home")))cb_action_dictation_cancel();
    if(remote&&(cb_record_active||cb_audio_unsaved||cb_tools_controller_active()))return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
    /* A verified USB completion is the only update maintenance page
       that admits an early exit. It owns this key, not the hidden page. */
    if(top_power&&!held&&back&&!cb_power_shutting_down()&&cb_display_update_back_locked()){
        xSemaphoreGive(cb_lock);cb_pm_activity();cb_display_notify();return;
    }
    /* Active-take cancellation belongs to the immediate PMIC press handler.
       A delayed Back may arrive after a different recording has started. */
#endif
    /* Single Back may close a reading review after sampling stops. Its
       writer continues independently, as with any ordinary release. */
    bool reading_draining=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(top_power&&back&&cb_record_active){
        const cb_record_ui_t ui=cb_record_ui_snapshot_locked();
        reading_draining=cb_record_ui_reading_draining(&ui,cb_record_stop,cb_haptic_sampling());
        if(!held&&!cb_power_shutting_down()&&!cb_reconfiguring&&cb_record_ui_defer_back_locked()){
            xSemaphoreGive(cb_lock);return;
        }
    }
#endif
    if(top_power&&(cb_power_shutting_down()||cb_reconfiguring||
                   (cb_audio_unsaved&&!cb_record_active)||
                   (back&&(cb_record_active||cb_rec_pressed)&&!reading_draining))){
        xSemaphoreGive(cb_lock);return;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Remember already shown Home before waking the display worker. */
    const bool power_tap=top_power&&!held&&!strcmp(key,"back");
    const bool enter_home=power_tap&&home_entry_allowed_locked(false);
    const bool retained_action=!remote&&!held&&!action_chord&&!strcmp(key,"action")&&
        cb_display_retained_home_locked()&&home_entry_allowed_locked(true);
    const bool retained_kanshan=!remote&&!held&&!strcmp(key,"action")&&cb_display_kanshan_retained_locked();
#endif
    cb_record_ui_navigation_intent_locked();
    xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Dispatch the confirmed choice before the wake repaint can replace it. */
    if(retained_action){
        cb_pm_activity();
        if(home_dashboard_key(key,false,false)||cb_panel_key(key,false,false)){
            cb_display_key_activity();return;
        }
    }
#endif
    if(!remote&&(!strcmp(key,"power")||!strcmp(key,"home"))){
        cb_panel_cancel();
        if(cb_power_shutting_down())return;
        if(cb_record_active){cb_home_after_record=true;cb_record_stop=true;return;}
        cb_tools_exit();cb_capture_routing_key("power",true);
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_management_cancel_locked();
        xSemaphoreGive(cb_lock);
        cb_pm_activity();
#ifndef CB_BOARD_V3_NON_TOUCH
        cb_display_activity();
#endif
        cb_books_key("power",false);
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_record_ui_browse_locked();cb_notice[0]=0;
        /* Apply navigation intent before ink refresh so REC cannot append to
         * the previously displayed note. */
        cb_display_valid=cb_display_context_valid=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        cb_display_home_reset_locked();
#endif
        cb_selected=cb_bundle_home(&cb_bundle);
        if(cb_selected<0)cb_selected=CB_BUILTIN_HOME;
        cb_display_requested=cb_selected;
        xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Queue the destination before waking retained ink. */
        if(top_power)cb_display_top_key_activity();
        else cb_display_activity();
#endif
        return;
    }
    cb_pm_activity();
    if(cb_power_shutting_down())return;
#ifdef CB_BOARD_V3_NON_TOUCH
    bool waking=remote?cb_display_activity():top_power?cb_display_top_key_activity():cb_display_key_activity();
#else
    bool waking=cb_display_activity();
#endif
    if(cb_ota_key(key,held,remote))return;
    if(!remote&&!waking&&held&&!strcmp(key,"back")&&!cb_record_active&&!cb_audio_unsaved&&!cb_panel_active()){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool oc=cb_record_ui_oc_locked()||cb_display_oc_shown_locked();
        if(oc){cb_record_ui_oc_menu_locked(cb_display_context_valid?&cb_displayed.context:NULL);cb_display_requested=cb_selected;}
        xSemaphoreGive(cb_lock);
        if(oc)return;
    }
    /* The visible physical panel owns its keys before hidden record/live/tool
       layers. Its long-side exit still follows the existing column route. */
    if(!remote&&!cb_record_active&&cb_panel_active()){
        if(waking&&!strcmp(key,"action"))return;
        if(cb_panel_key(key,held,false))return;
    }
    if(!remote&&!cb_record_active&&cb_tools_key(key,held))return;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!remote&&!waking&&!held&&!strcmp(key,"action")&&!cb_management_active()){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        const bool spark=!cb_record_active&&(cb_selected==CB_LOCAL_SPARK_LIST||cb_selected==CB_LOCAL_SPARK);
        const cb_record_ui_t ui=cb_record_ui_snapshot_locked();
        xSemaphoreGive(cb_lock);
        if(spark&&(!ui.card||ui.home_local)&&cb_local_spark_navigate(key,held))return;
    }
#endif
    if(!remote&&!waking&&cb_live_choice_key(key,held))return;
    /* A released turn can own the glass while cb_selected still points at Home.
       Intercept its keys before wake routing, books and cached-page commands. */
    if(!remote){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_page_t native_note;
        char native_revision[CB_REVISION];
        if(!held&&!waking&&!strcmp(key,"action")&&!cb_record_active&&!cb_display_busy&&
           cb_cloud_enabled()&&cb_record_ui_handoff_locked(&native_note,native_revision)){
            xSemaphoreGive(cb_lock);cb_panel_handoff(&native_note,native_revision);return;
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        bool leave_spark_history=!held&&!strcmp(key,"back")&&cb_record_ui_snapshot_locked().spark_history;
        bool leave_oc_history=!held&&!strcmp(key,"back")&&cb_record_ui_snapshot_locked().restored_oc;
#endif
        bool consumed=!(waking&&!strcmp(key,"action"))&&cb_record_ui_key_locked(key,held);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(!consumed&&!held&&(!waking||retained_kanshan)&&!strcmp(key,"action")&&!cb_panel_active()&&menu.phase==CB_MENU_IDLE){
            const cb_page_t *selected=cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count?
                &cb_bundle.pages[cb_selected]:NULL;
            if(!cb_record_active&&!cb_audio_unsaved&&cb_display_kanshan_shown_locked()&&
               (!selected||(cb_display_context_valid&&selected->page==CB_AI&&
                !strcmp(cb_displayed.id,selected->id)&&!strcmp(cb_display_revision,cb_bundle.revision)))){
                const char *thread=selected&&cb_id_valid(selected->thread_id)?selected->thread_id:"";
                if(selected&&selected->detail<0&&thread[0]){
                    int next=cb_navigate(&cb_bundle,cb_selected,"action",false);
                    if(next>=0&&(unsigned)next<cb_bundle.count&&next!=cb_selected&&
                       cb_bundle.pages[next].detail>=0&&!strcmp(cb_bundle.pages[next].thread_id,thread)){
                        cb_record_ui_browse_locked();
                        cb_selected=cb_display_requested=next;
                        cb_notice[0]=0;
                    }
                }
                const bool paint=cb_display_requested!=-1;
                cb_network_kanshan_open_locked(thread);
                xSemaphoreGive(cb_lock);
                if(paint)cb_display_notify();
                cb_network_wake();
                return;
            }
            if(!waking&&selected&&selected->page==CB_OC){
                /* Action opens the exact OC row on the glass. Rapid Action
                   while scrolling cannot open a different, unshown row. */
                bool checked=cb_display_context_valid&&cb_display_requested==-1&&
                    !cb_display_busy&&cb_display_oc_shown_locked()&&
                    !strcmp(cb_display_revision,cb_bundle.revision)&&!strcmp(cb_displayed.id,selected->id)&&
                    !strcmp(cb_displayed.thread_id,selected->thread_id);
                if(checked&&!cb_record_active&&!cb_audio_unsaved&&selected->detail>=0){
                    xSemaphoreGive(cb_lock);cb_network_wake();return;
                }
                if(checked&&!cb_record_active&&!cb_audio_unsaved&&selected->detail<0){
                    int next=cb_navigate(&cb_bundle,cb_selected,"action",false);
                    if(next!=cb_selected){
                        cb_record_ui_browse_locked();
                        cb_selected=cb_display_requested=next;
                        cb_notice[0]=0;
                        xSemaphoreGive(cb_lock);cb_display_notify();return;
                    }
                }
                xSemaphoreGive(cb_lock);return;
            }
            if(!waking&&!cb_record_active&&!cb_audio_unsaved&&!cb_display_busy&&cb_selected==CB_BUILTIN_OC&&
               cb_display_oc_shown_locked()){
                cb_record_ui_oc_menu_locked(NULL);
                consumed=true;
            }
        }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
        if(leave_spark_history && !cb_record_active && !cb_audio_unsaved &&
           cb_local_spark_selection[0]){
            cb_record_ui_browse_locked();
            cb_selected=cb_display_requested=CB_LOCAL_SPARK_LIST;
            cb_notice[0]=0;
            xSemaphoreGive(cb_lock);cb_display_notify();return;
        }
#endif
        if(consumed){
            if(!cb_audio_unsaved)cb_notice[0]=0;
#ifdef CB_BOARD_V3_NON_TOUCH
            if(leave_oc_history&&!cb_record_ui_snapshot_locked().card&&cb_selected>=0&&
               (unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_OC&&
               cb_bundle.pages[cb_selected].detail>=0){
                int row=cb_navigate(&cb_bundle,cb_selected,"back",false);
                cb_selected=cb_display_requested=row>=0?row:CB_BUILTIN_OC;
                xSemaphoreGive(cb_lock);cb_display_notify();return;
            }
#endif
            if(cb_record_ui_snapshot_locked().new_oc){
                cb_selected=CB_BUILTIN_OC;
                for(unsigned i=0;i<cb_bundle.count;i++)if(cb_bundle.pages[i].page==CB_OC&&cb_bundle.pages[i].detail<0){cb_selected=(int)i;break;}
            }
            cb_display_requested=cb_selected;
        }
        bool capturing=cb_record_active;
        xSemaphoreGive(cb_lock);
        if(consumed||(capturing&&!strcmp(key,"action")))return;
    }
    if(waking&&!strcmp(key,"action")){
        /* Action requires a second press on the restored, confirmed page. */
        return;
    }
    if(!remote&&cb_live_preview_key(key,held))return;
    if(cb_record_active){
        if(!strcmp(key,"power")){cb_home_after_record=true;cb_record_stop=true;}
        return;
    }
    if(!strcmp(key,"manage")){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(menu.phase==CB_MENU_WAIT){xSemaphoreGive(cb_lock);return;}
        if((cb_display_valid||(cb_display_context_valid&&cb_action_notice(cb_notice)))&&!cb_display_busy&&cb_id_valid(cb_displayed.thread_id)){
            cb_record_ui_browse_locked();memset(&target,0,sizeof(target));strcpy(target.thread,cb_displayed.thread_id);strcpy(target.frame,cb_displayed.id);strcpy(target.revision,cb_display_revision);
            cb_menu_open(&menu,cb_displayed.page==CB_THINKING);task_menu(&cb_displayed);cb_selected=cb_page_find(&cb_bundle,cb_displayed.id);strcpy(cb_notice,cb_menu_notice(&menu));cb_display_requested=cb_selected;
        }
        xSemaphoreGive(cb_lock);return;
    }
    bool home_action=!strcmp(key,"action");
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!action_chord&&home_dashboard_key(key,held,remote))return;
    /* Neutral Home keeps settings on the multifunction key. */
    if(home_action&&!held&&!remote&&cb_panel_key(key,false,false))return;
#else
    (void)action_chord;
    int home_direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
    if(!remote&&!held&&(home_action||home_direction)){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool home_selected=cb_selected==CB_BUILTIN_HOME||(cb_selected==-1&&!cb_bundle.count)||(cb_selected>=0&&
            (unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_HOME);
        int focus=home_selected?cb_display_local_home_focus_locked(home_direction):-1;
        if(focus>=0){
            if(home_direction){cb_notice[0]=0;cb_display_requested=cb_selected==-1?CB_BUILTIN_HOME:cb_selected;}
            bool open=home_action&&cb_display_home_shown_locked();
            if(open){
                cb_page_kind_t kind=focus==0?CB_INSPIRATION:CB_THINKING;
                int next=focus==0?CB_BUILTIN_INSPIRATION:CB_BUILTIN_THINKING;
                for(unsigned i=0;i<cb_bundle.count;i++){
                    const cb_page_t *page=&cb_bundle.pages[i];
                    if(page->page==kind&&page->detail<0&&!(page->appearance&CB_THEME_COVER)){next=(int)i;break;}
                }
                cb_record_ui_browse_locked();cb_notice[0]=0;
                cb_selected=cb_display_requested=next;
            }
            xSemaphoreGive(cb_lock);
            return;
        }
        xSemaphoreGive(cb_lock);
    }
#endif
    if(!remote&&!held&&!strcmp(key,"action")){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool dashboard=cb_display_home_shown_locked()&&!strncmp(cb_displayed.id,"v2-home",7);
        if(dashboard){
            bool has_target=cb_id_valid(cb_displayed.thread_id);
            int next=cb_navigate(&cb_bundle,cb_selected,key,false);
            if(next>=0&&(unsigned)next<cb_bundle.count&&next!=cb_selected&&
               !strcmp(cb_display_revision,cb_bundle.revision)&&
               (!has_target||!strcmp(cb_bundle.pages[next].thread_id,cb_displayed.thread_id))){
                cb_record_ui_browse_locked();cb_selected=next;cb_notice[0]=0;cb_display_requested=next;
            }
        }
        xSemaphoreGive(cb_lock);
        if(dashboard)return;
    }
    if(cb_panel_key(key,held,remote))return;
    if(cb_capture_routing_key(key,held))return;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(enter_home){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        /* An installed bundle may move Home to a different cache index. */
        const bool still_home=home_entry_allowed_locked(false);
        xSemaphoreGive(cb_lock);
        if(!still_home)return;
        /* Use the same entry as the existing forward section navigation. */
        key="right";held=true;
    }
#endif
    if(cb_books_key(key,held))return;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!remote&&!cb_management_active()&&cb_local_spark_navigate(key,held))return;
    if(!cb_management_active()&&explore_key(key,held,remote))return;
#endif
    dispatch_cached_page(key,held,remote);
}

static void dispatch_cached_page(const char *key,bool held,bool remote){
    cb_page_t action={0};bool open=false;
    bool online=cb_network_connection_state()==CB_CONNECTION_ONLINE;
    cb_item_command_t command={0};bool submit=false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    /* Column navigation dismisses an old action menu, including one whose
       notice was replaced by a recording/result. Browsing sends no command. */
    if(held&&(!strcmp(key,"left")||!strcmp(key,"right"))&&menu.phase!=CB_MENU_IDLE){menu.phase=CB_MENU_IDLE;cb_notice[0]=0;}
    if(!strcmp(key,"action")&&cb_record_ui_action_locked()){xSemaphoreGive(cb_lock);return;}
    if(menu.phase!=CB_MENU_IDLE){
        if(strcmp(cb_notice,cb_menu_notice(&menu)))menu.shown=false;
        cb_menu_event_t event=cb_menu_key(&menu,key,held,cb_display_busy);
        if(event==CB_MENU_SUBMIT){
            command=target;strcpy(command.action,cb_menu_action(&menu));
            if(menu.completion&&!strcmp(command.action,"dismiss")){
                menu.phase=CB_MENU_IDLE;cb_notice[0]=0;cb_record_ui_browse_locked();
                cb_selected=cb_bundle_home(&cb_bundle);if(cb_selected==-1)cb_selected=CB_BUILTIN_HOME;
            }else if(menu.completion&&!strcmp(command.action,"read")){
                menu.phase=CB_MENU_IDLE;cb_notice[0]=0;cb_selected=cb_page_find(&cb_bundle,target.frame);
                if(cb_selected<0)cb_selected=CB_BUILTIN_HOME;
            }else if(menu.task&&!strcmp(command.action,"read")){
                menu.phase=CB_MENU_IDLE;cb_notice[0]=0;
            }else if(menu.creative&&!strcmp(command.action,"read")){
                menu.phase=CB_MENU_IDLE;cb_notice[0]=0;
                for(unsigned i=0;i<cb_bundle.count;i++)if(!strcmp(cb_bundle.pages[i].thread_id,target.thread)&&cb_bundle.pages[i].detail==0){cb_selected=(int)i;break;}
            }else if(menu.creative&&!strcmp(command.action,"new")){
                /* Explicitly starting a new idea must not inherit the old note
                   if REC arrives before the home frame finishes refreshing. */
                cb_display_valid=false;cb_display_context_valid=false;
                menu.phase=CB_MENU_IDLE;cb_selected=cb_bundle_home(&cb_bundle);
                if(cb_selected<0)cb_selected=CB_BUILTIN_HOME;
                cb_notice[0]=0;
            }else if(menu.creative&&(!strcmp(command.action,"open")||!strcmp(command.action,"ai_handoff"))){
                if(remote){xSemaphoreGive(cb_lock);return;}
                menu.phase=CB_MENU_IDLE;action=creative_page;open=true;strcpy(cb_notice,"ACTION WAIT");
            }else if(online){strcpy(target.action,command.action);menu.phase=CB_MENU_WAIT;submit=true;strcpy(cb_notice,"MANAGE WAIT");}
            else{menu.phase=CB_MENU_IDLE;strcpy(cb_notice,menu.creative?"CREATE OFFLINE":"MANAGE OFFLINE");}
            cb_display_requested=cb_selected;
        }else if(event==CB_MENU_REDRAW){strcpy(cb_notice,cb_menu_notice(&menu));cb_display_requested=cb_selected;}
        else if(event==CB_MENU_EXIT){cb_notice[0]=0;cb_display_requested=cb_selected;}
        if(strcmp(key,"power")){xSemaphoreGive(cb_lock);if(submit&&!cb_item_request(&command))cb_item_result(false);if(open)cb_panel_handoff(&action,target.revision);return;}
    }
#ifndef CB_BOARD_V3_NON_TOUCH
    if(!remote&&!held&&!strcmp(key,"action")&&cb_display_valid&&cb_display_context_valid&&!cb_display_busy&&cb_display_requested==-1&&
       cb_id_valid(cb_displayed.thread_id)&&cb_panel_note_source(&cb_displayed)&&
       (cb_displayed.detail>=0||(!strncmp(cb_displayed.id,"r-",2)&&cb_displayed.detail==-1))){
        action=cb_displayed;char revision[sizeof(cb_display_revision)];strcpy(revision,cb_display_revision);cb_record_ui_browse_locked();xSemaphoreGive(cb_lock);cb_panel_handoff(&action,revision);return;
    }
#endif
    if(!strcmp(key,"action")&&cb_has_sections(&cb_bundle)&&cb_displayed.page==CB_CUSTOM1&&cb_displayed.detail>=0){
        xSemaphoreGive(cb_lock);return;
    }
    if(!strcmp(key,"action")&&held){
        if((cb_display_valid||(cb_display_context_valid&&cb_action_notice(cb_notice)))&&!cb_display_busy&&cb_id_valid(cb_displayed.thread_id)){
            cb_record_ui_browse_locked();memset(&target,0,sizeof(target));
            strcpy(target.thread,cb_displayed.thread_id);strcpy(target.frame,cb_displayed.id);strcpy(target.revision,cb_display_revision);
            cb_menu_open(&menu,cb_displayed.page==CB_THINKING);task_menu(&cb_displayed);
            cb_selected=cb_page_find(&cb_bundle,cb_displayed.id);
            strcpy(cb_notice,cb_menu_notice(&menu));cb_display_requested=cb_selected;
        }
        xSemaphoreGive(cb_lock);return;
    }
    if(!strcmp(key,"action")&&cb_display_busy&&cb_action_notice(cb_notice)){xSemaphoreGive(cb_lock);return;}
    bool action_footer=cb_action_notice(cb_notice);
    bool note_options=!remote&&held&&!strcmp(key,"back")&&cb_panel_note_source(&cb_displayed);
    bool page_requested=false;
    if((!strcmp(key,"action")||note_options)&&(cb_display_valid||(action_footer&&cb_display_context_valid))&&
       cb_display_requested==-1&&!cb_display_busy&&(cb_displayed.detail>=0||
       (cb_displayed.detail==-1&&!strncmp(cb_displayed.id,"r-",2)&&cb_id_valid(cb_displayed.thread_id)))){
        cb_record_ui_browse_locked();
        creative_page=cb_displayed;memset(&target,0,sizeof(target));
        strcpy(target.thread,cb_displayed.thread_id);strcpy(target.frame,cb_displayed.id);strcpy(target.revision,cb_display_revision);
        cb_menu_open(&menu,cb_displayed.page==CB_THINKING);task_menu(&cb_displayed);menu.creative=!menu.task;menu.cloud=cb_cloud_enabled();
        cb_selected=cb_page_find(&cb_bundle,cb_displayed.id);
        strcpy(cb_notice,cb_menu_notice(&menu));cb_display_requested=cb_selected;
    }else{
        int next=remote?cb_navigate(&cb_bundle,cb_selected,key,held):cb_reading_column(&cb_bundle,cb_selected,key,held);
        bool short_side=!held&&(!strcmp(key,"left")||!strcmp(key,"right"));
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Preserve the shown OC page as proof for the next history window.
           An instructional overlay would hide its page number and revoke that proof. */
        if(!remote&&short_side&&next==cb_selected&&cb_display_context_valid&&cb_selected>=0&&
           (unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_OC&&
           cb_bundle.pages[cb_selected].detail>=0){
            xSemaphoreGive(cb_lock);cb_network_wake();return;
        }
#endif
        bool had_card=cb_record_ui_browse_locked();
        bool had_notice=cb_notice[0]!=0||had_card;cb_notice[0]=0;
        if(next==CB_READING){xSemaphoreGive(cb_lock);(void)cb_books_key("read-tab",false);return;}
        if(had_card&&short_side&&!strcmp(key,"right")&&cb_selected>=0){
            cb_display_requested=cb_selected;
            page_requested=true;
        }else if(short_side&&next==cb_selected){
            /* V3 explains the controls in Settings and keeps a quiet list edge. */
#ifndef CB_BOARD_V3_NON_TOUCH
            bool home=cb_selected==CB_BUILTIN_HOME||(cb_selected>=0&&cb_bundle.pages[cb_selected].page==CB_HOME);
            if(!home)strcpy(cb_notice,"HOLD TO CHANGE PAGE");
            had_notice=had_notice||!home;
#endif
            if(had_notice){cb_display_requested=next;page_requested=next!=-1;}
        }else if((next>=0||cb_builtin_request(next))&&(next!=cb_selected||had_notice)){
#ifdef CB_BOARD_V3_NON_TOUCH
            if(next==CB_BUILTIN_EXPLORE&&next!=cb_selected)explore_list_locked();
#endif
            cb_selected=cb_display_requested=next;
            page_requested=true;
        }
    }
    xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
    /* The display may already have consumed the input-activity wake. */
    if(page_requested)cb_display_notify();
#else
    (void)page_requested;
#endif
    if(open)cb_panel_handoff(&action,target.revision);
}

void cb_key(const char *key,bool held){
    bool top_power=false,action_chord=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!strcmp(key,"top-back")){key="back";top_power=true;}
    else if(!strcmp(key,"top-home")){key="home";top_power=true;}
    else if(!strcmp(key,"action-chord")){key="action";action_chord=true;}
#endif
    unsigned observed=0;
    for(unsigned i=1;i<sizeof(physical_keys)/sizeof(*physical_keys);i++)if(!strcmp(key,physical_keys[i])){observed=i;break;}
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    physical_key=observed;physical_held=held;physical_at=cb_now();if(physical_sequence<UINT32_MAX)physical_sequence++;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(held||(strcmp(key,"left")&&strcmp(key,"right")))cb_books_immersive_input_locked();
#endif
    xSemaphoreGive(cb_lock);
    key_dispatch(key,held,false,top_power,action_chord);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(observed){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        const bool spark_list=cb_selected==CB_LOCAL_SPARK_LIST||cb_selected==CB_BUILTIN_INSPIRATION||
            (cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&
             cb_bundle.pages[cb_selected].page==CB_INSPIRATION&&cb_bundle.pages[cb_selected].detail<0);
        const bool prepare=spark_list&&!cb_record_ui_snapshot_locked().card&&!cb_panel_active();
        xSemaphoreGive(cb_lock);
        if(prepare)cb_live_prepare_sparks();
    }
#endif
}
void cb_key_remote(const char *key,bool held){key_dispatch(key,held,true,false,false);}
void cb_navigation_input_status(cJSON *out){
    cJSON *n=cJSON_AddObjectToObject(out,"navigationInput");if(!n)return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cJSON_AddNumberToObject(n,"version",1);cJSON_AddStringToObject(n,"key",physical_keys[physical_key]);
    cJSON_AddBoolToObject(n,"held",physical_held);cJSON_AddNumberToObject(n,"sequence",physical_sequence);
    cJSON_AddNumberToObject(n,"ageMs",physical_sequence?(double)(cb_now()-physical_at):0);
    cJSON_AddBoolToObject(n,"displayBusy",cb_display_busy);cJSON_AddBoolToObject(n,"displayRequestPending",cb_display_requested!=-1);
    cJSON_AddBoolToObject(n,"homeShown",cb_display_home_shown_locked());
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cb_displayed.page==CB_CUSTOM1&&!cb_display_busy&&cb_display_requested==-1&&!cb_panel_active()){
        const char *cached=cached_explore_question(&cb_displayed);
        const bool native=cb_selected==CB_BUILTIN_EXPLORE&&
            !strcmp(cb_displayed.id,cb_zhihu_explore_frame_id(explore_mode));
        if(native||(cached&&cb_display_valid)){
            cJSON *explore=cJSON_AddObjectToObject(n,"zhihuExplore");
            cJSON_AddStringToObject(explore,"view",native&&explore_mode==CB_EXPLORE_QR?"qr":cb_displayed.detail<0?"list":"detail");
            cJSON_AddStringToObject(explore,"question",native?cb_displayed.message_id:cached);
            cJSON_AddStringToObject(explore,"source",native?"snapshot":"bundle");
        }
    }
    const char *pinned=cb_zhihu_explore_pin_locked();
    if(pinned[0])cJSON_AddStringToObject(n,"pinnedZhihuQuestion",pinned);
#endif
    cb_record_ui_t ui=cb_record_ui_snapshot_locked();cJSON_AddBoolToObject(n,"recordCard",ui.card);cJSON_AddBoolToObject(n,"recordActions",ui.actions);
    cb_panel_input_status_locked(n);
    xSemaphoreGive(cb_lock);
}
