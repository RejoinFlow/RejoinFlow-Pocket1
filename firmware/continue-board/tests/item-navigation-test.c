#include "app.h"
#include "connection_feedback.h"
#include "record_ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
SemaphoreHandle_t cb_lock;
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_home_after_record,cb_reconfiguring,cb_rec_pressed;
cb_bundle_t cb_bundle;cb_page_t cb_displayed;
char cb_display_revision[CB_REVISION],cb_notice[40];
bool cb_display_valid,cb_display_context_valid;
int cb_selected,cb_display_requested;
static bool online=true;static unsigned sent,choosers;static cb_item_command_t received;
bool cb_power_shutting_down(void){return false;}
static bool home_shown;
bool cb_display_home_shown_locked(void){return home_shown;}
int cb_display_local_home_focus_locked(int direction){(void)direction;return -1;}
bool cb_display_activity(void){return false;}
static unsigned covers;void cb_display_standby(void){covers++;}
bool cb_display_is_standby(void){return false;}
static bool local_placeholder,completion_due;
bool cb_record_ui_browse_locked(void){bool old=local_placeholder;local_placeholder=false;return old;}
static bool capture_actions;
uint64_t cb_now(void){return 1000;}
cb_record_ui_t cb_record_ui_snapshot_locked(void){return (cb_record_ui_t){.card=local_placeholder,.actions=capture_actions};}
void cb_panel_input_status_locked(cJSON *out){(void)out;}
bool cb_record_ui_key_locked(const char *key,bool held){
 if(!local_placeholder||held)return false;
 if(!strcmp(key,"action")){capture_actions=!capture_actions;return true;}
 if(!strcmp(key,"back")){local_placeholder=false;return true;}
 return false;
}
void cb_record_ui_navigation_intent_locked(void){}
bool cb_record_ui_action_locked(void){return false;}
/* OC uses the separate production-dispatch integration fixture. */
bool cb_record_ui_oc_locked(void){return false;}
bool cb_display_oc_shown_locked(void){return false;}
void cb_record_ui_oc_menu_locked(const cb_context_t *context){(void)context;assert(!"legacy item fixture must not open OC");}
bool cb_record_ui_handoff_locked(cb_page_t *source,char revision[CB_REVISION]){(void)source;(void)revision;return false;}
cb_connection_state_t cb_network_connection_state(void){return online?CB_CONNECTION_ONLINE:CB_CONNECTION_WAITING;}
void cb_action_request(const cb_page_t *p,const char *operation_id){(void)operation_id;(void)p;assert(!"navigation must show a chooser, never open directly");}
void cb_panel_handoff(const cb_page_t *p,const char *revision){assert(!strcmp(p->thread_id,"thread-a"));assert(!strcmp(revision,"shown-revision"));choosers++;}
bool cb_item_request(const cb_item_command_t *c){received=*c;sent++;return true;}
static void proof(bool exists){cJSON *r=cJSON_CreateObject();cb_management_target_locked(r);cJSON *p=cJSON_GetObjectItem(r,"managementTarget");assert((p!=NULL)==exists);if(p){assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(p,"threadId")),"thread-a"));assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(p,"action")),"delete"));}cJSON_Delete(r);}
static void shown(void){cb_management_shown_locked(cb_notice);cb_display_valid=false;}
static void open_menu(void){
 cb_management_cancel_locked();cb_display_valid=true;cb_notice[0]=0;
 cb_key("manage",false);assert(cb_management_active());assert(!strcmp(cb_notice,"MANAGE HIDE"));proof(false);
}
static void confirm_delete(void){
 cb_key("right",false);shown();cb_key("right",false);shown();
 cb_key("action",false);assert(!strcmp(cb_notice,"DELETE CANCEL"));shown();
 cb_key("right",false);assert(!strcmp(cb_notice,"DELETE CONFIRM"));proof(false);
}
static void choose_creator(unsigned choice){for(unsigned i=0;i<choice;i++){cb_key("right",false);shown();}}
static void open_creator(unsigned page){
 cb_management_cancel_locked();cb_notice[0]=0;cb_displayed=cb_bundle.pages[page];cb_selected=(int)page;cb_display_valid=cb_display_context_valid=true;
 unsigned sends=sent,opens=choosers;cb_key("back",true);assert(cb_management_active()&&!strcmp(cb_notice,"MENU MAIN 0"));
 cb_key("action",false);assert(sent==sends&&choosers==opens);shown();
}
bool cb_books_key(const char *key,bool held){
 if(held||strcmp(key,"read-tab"))return false;
 cb_selected=cb_display_requested=CB_READING;return true;
}
int main(void){
 local_placeholder=true;cb_selected=CB_BUILTIN_HOME;cb_key("action",false);
 assert(capture_actions&&local_placeholder&&cb_selected==CB_BUILTIN_HOME);
 cb_key("back",false);assert(!local_placeholder);

 cb_bundle.count=2;strcpy(cb_bundle.pages[0].id,"home");strcpy(cb_bundle.home_id,"home");
 cb_bundle.pages[1]=(cb_page_t){.page=CB_INSPIRATION,.detail=-1};
 strcpy(cb_bundle.pages[1].id,"frame-a");strcpy(cb_bundle.pages[1].thread_id,"thread-a");
 cb_displayed=cb_bundle.pages[1];strcpy(cb_display_revision,"shown-revision");cb_selected=1;
 open_menu();shown();confirm_delete();cb_key("action",false);assert(sent==0);proof(false);
 shown();cb_key("action",false);assert(sent==1&&!strcmp(received.action,"delete"));proof(true);
 assert(!strcmp(received.thread,"thread-a")&&!strcmp(received.frame,"frame-a")&&!strcmp(received.revision,"shown-revision"));
 cb_key("action",false);assert(sent==1);cb_item_result(true);assert(!cb_management_active()&&!cb_notice[0]&&cb_display_requested==cb_selected);proof(false);
 open_menu();shown();confirm_delete();shown();strcpy(cb_notice,"RECEIVED BY COMPUTER");
 cb_key("action",false);assert(sent==1);cb_key("back",false);assert(!cb_management_active());
 open_menu();shown();confirm_delete();shown();online=false;cb_key("action",false);
 assert(sent==1&&!strcmp(cb_notice,"MANAGE OFFLINE"));proof(false);
 online=true;open_menu();shown();cb_key("power",false);assert(cb_selected==0&&cb_display_requested==0&&covers==0&&!cb_management_active()&&!cb_display_valid&&!cb_display_context_valid);
 assert(choosers==0);
 cb_bundle.count=3;cb_bundle.pages[2]=cb_bundle.pages[1];cb_bundle.pages[2].detail=0;strcpy(cb_bundle.pages[2].id,"detail-a");
 /* External continuation opens the chooser only after a physically rendered
    selection; pending delivery must never become an opened/success receipt. */
 open_creator(2);cb_display_busy=true;cb_key("action",false);assert(choosers==0);cb_display_busy=false;
 cb_key("action",false);assert(choosers==1&&!cb_management_active()&&!strcmp(cb_notice,"ACTION WAIT"));
 cb_item_result(true);assert(!strcmp(cb_notice,"ACTION WAIT"));
 strcpy(cb_notice,"ACTION DELIVERED");cb_key("action",false);assert(choosers==1&&cb_management_active());cb_key("back",false);
 /* The new-idea selection clears the old note context before the home paint,
    so an immediate REC cannot append to the previous piece. */
 open_creator(2);choose_creator(1);cb_key("action",false);
 assert(cb_selected==0&&cb_display_requested==0&&!cb_management_active()&&!cb_notice[0]&&!cb_display_valid&&!cb_display_context_valid&&sent==1&&choosers==1);
 open_creator(2);choose_creator(2);online=false;cb_key("action",false);
 assert(cb_selected==2&&!cb_management_active()&&!cb_notice[0]&&sent==1&&choosers==1);online=true;
 open_creator(2);choose_creator(3);cb_key("action",false);assert(!strcmp(cb_notice,"MENU AI 0"));
 cb_key("action",false);assert(sent==1);shown();cb_key("action",false);
 assert(sent==2&&!strcmp(received.action,"ai_start")&&!strcmp(received.thread,"thread-a")&&!strcmp(received.frame,"detail-a")&&!strcmp(received.revision,"shown-revision"));
 cb_item_result(true);assert(!cb_management_active()&&!cb_notice[0]&&cb_selected==2&&cb_display_requested==2);
 open_creator(2);choose_creator(4);cb_key("action",false);assert(!strcmp(cb_notice,"MENU MORE 0"));
 shown();cb_key("action",false);assert(sent==3&&!strcmp(received.action,"ai_research"));cb_item_result(false);
 assert(!cb_management_active()&&!strcmp(cb_notice,"CREATE FAILED"));cb_item_failure("research_question_required");assert(!strcmp(cb_notice,"RESEARCH QUESTION"));
 open_creator(2);choose_creator(3);cb_key("action",false);shown();online=false;cb_key("action",false);
 assert(sent==3&&!strcmp(cb_notice,"CREATE OFFLINE"));open_creator(2);choose_creator(2);cb_key("action",false);
 assert(!cb_management_active()&&!cb_notice[0]&&sent==3&&choosers==1);online=true;
 assert(cb_action_feedback_current("ACTION WAIT","a","a",false,false));
 assert(!cb_action_feedback_current("ACTION WAIT","b","a",false,false));
 assert(!cb_action_feedback_current("SAVED ON DEVICE","a","a",false,false));
 assert(!cb_action_feedback_current("ACTION WAIT","a","a",true,false));
 assert(!cb_action_feedback_current("ACTION WAIT","a","a",false,true));
 assert(!cb_action_feedback_current("ACTION BUSY","a","a",false,false));
 /* Power remains Home even when Home is already visible. Reading is a long-key peer. */
 home_shown=true;cb_key("power",false);assert(cb_selected==0);
 cb_key("left",true);assert(cb_selected==CB_READING);
 cb_key("home",false);assert(cb_selected==0);
 unsigned saved_count=cb_bundle.count;cb_bundle.count=0;cb_key("power",false);assert(cb_selected==CB_BUILTIN_HOME);
 cb_key("left",true);assert(cb_selected==CB_READING);cb_bundle.count=saved_count;home_shown=false;
 /* Final recording text remains on screen without an automatic success menu. */
 cb_management_cancel_locked();cb_notice[0]=0;cb_displayed=cb_bundle.pages[2];cb_selected=2;cb_display_valid=true;completion_due=true;cb_display_requested=-1;
 cb_management_record_complete_locked();assert(!completion_due&&!cb_management_active()&&!cb_notice[0]&&cb_selected==2&&cb_display_requested==-1&&sent==3);
 cb_management_record_complete_locked();assert(!cb_management_active()&&!cb_notice[0]);
 open_creator(2);choose_creator(2);cb_key("action",false);assert(!cb_management_active()&&cb_selected==2&&!cb_notice[0]&&sent==3);
 open_creator(2);choose_creator(3);cb_key("action",false);shown();cb_key("action",false);
 assert(sent==4&&!strcmp(received.action,"ai_start"));completion_due=true;cb_display_valid=true;cb_display_requested=-1;cb_management_record_complete_locked();
 assert(!completion_due&&cb_management_active()&&!strcmp(cb_notice,"MANAGE WAIT")&&cb_display_requested==-1&&sent==4);cb_item_result(true);assert(!cb_notice[0]);
 /* A roaming card exposes the same creator menu and can read its local body offline. */
 cb_management_cancel_locked();cb_notice[0]=0;cb_displayed=cb_bundle.pages[1];strcpy(cb_displayed.id,"r-card-a");cb_displayed.detail=-1;cb_display_valid=cb_display_context_valid=true;
 cb_key("action",false);assert(cb_management_active()&&!strcmp(cb_notice,"MENU MAIN 0"));cb_key("action",false);assert(choosers==1);shown();choose_creator(2);
 online=false;cb_key("action",false);assert(cb_selected==2&&!cb_management_active()&&choosers==1&&sent==4);online=true;
 open_creator(2);choose_creator(1);strcpy(cb_bundle.home_id,"missing-home");cb_key("action",false);
 assert(cb_selected==CB_BUILTIN_HOME&&cb_display_requested==CB_BUILTIN_HOME&&!cb_display_context_valid&&!cb_notice[0]);
 cb_management_cancel_locked();cb_notice[0]=0;strcpy(cb_bundle.pages[2].thread_id,"thread-b");cb_bundle.pages[2].detail=-1;
 cb_selected=1;cb_display_requested=-1;local_placeholder=true;cb_key("right",false);
 assert(cb_selected==1&&cb_display_requested==1&&!cb_notice[0]&&!local_placeholder);cb_key("right",false);assert(cb_selected==2);
 /* Task cards expose explicit focus controls, with the same physical-paint gate. */
 cb_management_cancel_locked();cb_notice[0]=0;cb_displayed=cb_bundle.pages[2];strcpy(cb_displayed.thread_id,"thread-a");cb_displayed.detail=0;cb_displayed.page=CB_THINKING;cb_displayed.appearance=CB_TASK;cb_display_valid=cb_display_context_valid=true;
 unsigned task_sent=sent,task_opens=choosers;
 cb_key("action",false);assert(cb_management_active()&&!strcmp(cb_notice,"MENU TASK START 0"));
 cb_key("action",false);assert(sent==task_sent&&choosers==task_opens);shown();cb_key("action",false);
 assert(sent==task_sent+1&&!strcmp(received.action,"task_start")&&choosers==task_opens);cb_item_result(true);
 cb_displayed.appearance=CB_TASK|CB_TASK_RUNNING;cb_display_valid=cb_display_context_valid=true;cb_notice[0]=0;cb_key("action",false);
 assert(!strcmp(cb_notice,"MENU TASK PAUSE 0"));shown();cb_key("action",false);assert(!strcmp(received.action,"task_pause"));cb_item_result(true);
 cb_displayed.appearance=CB_TASK|CB_TASK_BREAK;cb_display_valid=cb_display_context_valid=true;cb_key("action",false);
 assert(!strcmp(cb_notice,"MENU TASK BREAK 0"));shown();cb_key("action",false);assert(!strcmp(received.action,"task_start"));cb_item_result(true);
 cb_displayed.appearance=CB_TASK|CB_TASK_BREAK|CB_TASK_RUNNING;cb_display_valid=cb_display_context_valid=true;cb_key("action",false);
 assert(!strcmp(cb_notice,"MENU TASK REST 0"));shown();cb_key("right",false);shown();cb_key("action",false);assert(!strcmp(received.action,"task_complete"));cb_item_result(true);
 cb_displayed.appearance=CB_TASK|CB_TASK_COMPLETED;cb_display_valid=cb_display_context_valid=true;cb_key("action",false);
 assert(!strcmp(cb_notice,"MENU TASK DONE 0"));unsigned completed_sent=sent;shown();cb_key("action",false);assert(!cb_management_active()&&sent==completed_sent);
 /* Home first/last keys clamp quietly without issuing host work or tutorial. */
 cb_management_cancel_locked();cb_notice[0]=0;cb_selected=0;cb_display_requested=-1;cb_bundle.pages[0].page=CB_HOME;
 unsigned home_sent=sent;cb_key("left",false);assert(cb_selected==0&&cb_display_requested==-1&&!cb_notice[0]&&sent==home_sent);
 /* The former double-click management is reachable from the visible More menu. */
 cb_bundle.pages[2].page=CB_INSPIRATION;cb_bundle.pages[2].detail=0;cb_bundle.pages[2].appearance=0;strcpy(cb_bundle.pages[2].thread_id,"thread-a");
 open_creator(2);choose_creator(4);cb_key("action",false);shown();choose_creator(7);
 assert(!strcmp(cb_notice,"MENU MORE 7"));unsigned before_manage=sent;
 cb_key("action",false);assert(!strcmp(cb_notice,"MANAGE HIDE")&&sent==before_manage);proof(false);
 cb_key("action",false);assert(sent==before_manage);shown();
 confirm_delete();cb_key("action",false);assert(sent==before_manage);shown();cb_key("action",false);
 assert(sent==before_manage+1&&!strcmp(received.action,"delete"));proof(true);cb_item_result(true);
 puts("Item navigation: creator handoff/new/read/AI/more, visible More management with independent delete confirmation, quiet applied results, actionable failures, frozen proof, offline local reading, direct recording text and quiet Home edge passed");
}

bool cb_record_ui_completion_locked(const cb_page_t *p,const char *r){assert(!strcmp(p->thread_id,"thread-a")&&!strcmp(r,"shown-revision"));bool due=completion_due;completion_due=false;return due;}
