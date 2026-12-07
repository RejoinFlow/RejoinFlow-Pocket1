#include "action_dictation.h"
#include "live_pcm.h"
#include "record_ui.h"
#include "power_control.h"
#include "power_idle.h"
#include "device_tools.h"
#include "device_panel.h"
#include "peripherals.h"
#include <string.h>
static char lease[33],session[33],recording[CB_ID];
static uint64_t expires,started;
static char selected_lease[33];
static bool preparing,held,assistant,question,latched,temporary;
static bool action_user_locked;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool stop_key_ready;
#endif
enum { DICTATION_IDLE, DICTATION_RECORDING, DICTATION_RELEASED, DICTATION_CANCELLED };
static const char *const state_names[]={"idle","recording","released","cancelled"};
static unsigned state;
static bool owns_recording(void){return cb_record_active&&recording[0]&&!strcmp(recording,cb_record_id);}
static void report_capture_end_locked(unsigned next){
 if(state==next)return;
 state=next;action_user_locked=false;
 if(!assistant&&recording[0])cb_network_dictation_status_wake();
}
bool cb_dictation_lease_locked(void){return lease[0]&&cb_now()<expires;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_action_dictation_waiting_locked(const char *visible_id){
 return visible_id&&recording[0]&&!assistant&&!cb_record_active&&state==DICTATION_RELEASED&&!strcmp(visible_id,recording);
}
static void dictation_feedback_wake(void){
 cb_display_notify();
 cb_network_wake();
}
#endif
unsigned cb_dictation_tool_locked(void){
 if(latched&&owns_recording()&&state==DICTATION_RECORDING)return CB_DICTATION_RECORDING;
 if(!selected_lease[0])return 0;
 return cb_dictation_lease_locked()&&!strcmp(selected_lease,lease)?CB_DICTATION_READY:CB_DICTATION_PAUSED;
}
bool cb_dictation_select_locked(void){
 if(!cb_dictation_lease_locked())return false;
 strcpy(selected_lease,lease);return true;
}
void cb_dictation_exit_locked(void){selected_lease[0]=0;}
bool cb_oc_record_context_locked(cb_record_t *record){
 if(!cb_record_ui_oc_locked()&&!cb_display_oc_shown_locked())return false;
 cb_context_t context={0};strcpy(context.kind,"inspiration");
 bool inherited_ui=cb_record_ui_ai_context_locked(&context);
 if(!inherited_ui&&cb_display_context_valid&&cb_displayed.page==CB_OC&&cb_id_valid(cb_displayed.thread_id))context=cb_displayed.context;
 bool question_token=!strncmp(context.revision,"msq_",4)||!strncmp(context.revision,"vtq_",4);
 bool pending=inherited_ui&&!context.thread_id[0]&&cb_id_valid(context.revision)&&!question_token;
 strcpy(context.frame_id,"record-oc");if(!pending&&!question_token)context.revision[0]=0;
 cb_live_choice_voice_context_locked(&context);record->context=context;return true;
}
bool cb_action_dictation_recording(void){xSemaphoreTake(cb_lock,portMAX_DELAY);bool active=owns_recording();xSemaphoreGive(cb_lock);return active;}
void cb_action_capture_prepare(bool record){
 /* A live receiver makes a short Action sequence a possible dictation start.
  * Its own AI TLS preconnect must not trip the real previous-turn busy guard. */
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool preconnect=record||!cb_dictation_lease_locked();xSemaphoreGive(cb_lock);
 if(preconnect)cb_live_prepare();
}
void cb_action_dictation_config(const cJSON *j){
 const char *s=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"session"));
 const char *done=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"completedId"));
 const cJSON *ms=cJSON_GetObjectItemCaseSensitive(j,"leaseMs");
 if(!s||strlen(s)>32||!cJSON_IsNumber(ms)||ms->valuedouble<0||ms->valuedouble>5000)return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 strcpy(lease,s);expires=cb_now()+(uint64_t)ms->valuedouble;
 bool finished=done&&recording[0]&&!strcmp(done,recording)&&!cb_record_active;
 if(finished){recording[0]=0;state=DICTATION_IDLE;latched=temporary=false;}
 xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(finished)cb_display_notify();
#endif
}
void cb_action_dictation_status_locked(cJSON *out){
 cJSON *d=cJSON_AddObjectToObject(out,"dictation");cJSON_AddNumberToObject(d,"version",1);
 cJSON_AddStringToObject(d,"session",session);cJSON_AddStringToObject(d,"recordingId",recording);cJSON_AddStringToObject(d,"state",state_names[state]);
 cJSON_AddNumberToObject(d,"ageMs",recording[0]?(double)(cb_now()-started):0);
}
bool cb_action_dictation_preparing_locked(void){return preparing;}
void cb_action_dictation_started_locked(cb_record_t *record){
 if(!preparing)return;
 if(question){
  bool oc=cb_record_ui_oc_locked()||cb_display_oc_shown_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
  if(cb_display_kanshan_shown_locked()){
   memset(&record->context,0,sizeof(record->context));
   strcpy(record->context.kind,"inspiration");
   strcpy(record->context.frame_id,CB_KANSHAN_CAPTURE_FRAME);
  }else if(oc){
   /* Held Action is a new OC conversation. Only REC can inherit the old
      thread or its explicitly selected voice-answer proof on this board. */
   memset(&record->context,0,sizeof(record->context));
   strcpy(record->context.kind,"inspiration");
   strcpy(record->context.frame_id,"action-oc");
  }else
#endif
  {
  cb_context_t context=record->context;
  bool inherited_ui=cb_record_ui_ai_context_locked(&context);
  if(!inherited_ui&&cb_display_context_valid&&cb_displayed.page!=CB_HOME&&(!cb_display_busy||(oc&&cb_displayed.page==CB_OC))&&cb_id_valid(cb_displayed.thread_id))context=cb_displayed.context;
  cb_live_choice_voice_context_locked(&context);record->context=context;
  bool question_token=!strncmp(context.revision,"msq_",4)||!strncmp(context.revision,"vtq_",4);
  bool pending=inherited_ui&&!context.thread_id[0]&&cb_id_valid(context.revision)&&!question_token;
  strcpy(record->context.frame_id,oc?"action-oc":"action-ai");if(!pending&&!question_token)record->context.revision[0]=0;
  }
 }else{memset(&record->context,0,sizeof(record->context));strcpy(record->context.kind,"inspiration");strcpy(record->context.frame_id,assistant?"device-assistant":"action-dictation");if(!assistant)strcpy(record->context.revision,session);}
 strcpy(recording,record->id);started=cb_now();state=DICTATION_RECORDING;preparing=false;
 if(latched)cb_tools_dictation_started_locked();
}
static void start_recording(bool ask,bool selected,cb_action_event_t event){
 bool latch=event!=CB_ACTION_START;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool receiver_ready=(!(selected||latch)||cb_dictation_lease_locked())&&(!selected||cb_dictation_tool_locked()==CB_DICTATION_READY);
 bool occupied=cb_record_active||cb_rec_pressed||(recording[0]&&state!=DICTATION_CANCELLED);
 bool ready=receiver_ready&&(ask||!cb_live_busy())&&!occupied&&!cb_audio_unsaved;
 const char *refusal=cb_audio_unsaved?"AUDIO UNSAVED":occupied?"RECORDING BUSY":!receiver_ready?"COMPUTER NOT READY":"RECORDING BUSY";
 bool idle=!cb_record_active&&!cb_rec_pressed;
 if(ready){
  question=ask;assistant=ask||!cb_dictation_lease_locked();if(assistant)session[0]=0;else strcpy(session,lease);recording[0]=0;preparing=true;held=!latch;latched=latch;temporary=latch&&!selected;
 }
 xSemaphoreGive(cb_lock);
 if(!ready){
  /* A refusal never entered cb_record_begin, whose normal admission closes the
   * picker. Retire idle overlays here or they would paint over the real cause. */
  if(idle){
   cb_panel_cancel();
   xSemaphoreTake(cb_lock,portMAX_DELAY);
   if(!cb_record_active&&!cb_rec_pressed)cb_record_ui_browse_locked();
   xSemaphoreGive(cb_lock);
  }
  cb_notify(refusal);
  if(idle){
   cb_recording_indicator_error();
#ifdef CB_BOARD_V3_NON_TOUCH
   if(event!=CB_ACTION_SINGLE)
#endif
   cb_haptic_rejected();
  }
  return;
 }
 cb_record_discard=false;cb_record_provisional=false;cb_record_latched=false;cb_record_begin();
 xSemaphoreTake(cb_lock,portMAX_DELAY);preparing=false;if(!cb_record_active){held=latched=temporary=false;report_capture_end_locked(DICTATION_CANCELLED);}xSemaphoreGive(cb_lock);
}
void cb_action_dictation_start(void){start_recording(false,false,CB_ACTION_START);}
void cb_dictation_tool_record(void){start_recording(false,true,CB_ACTION_START);}
void cb_action_ai_start(void){start_recording(true,false,CB_ACTION_START);}
void cb_action_dictation_double(void){
#ifdef CB_BOARD_V3_NON_TOUCH
 /* The double is dispatched directly from the scanner, bypassing the
    navigation wake that a normal Action tap receives. */
 if(!cb_power_shutting_down()){
  cb_pm_activity();
  cb_display_key_activity();
 }
#endif
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool selected=selected_lease[0]!=0;xSemaphoreGive(cb_lock);
 start_recording(false,selected,CB_ACTION_DOUBLE);
#ifdef CB_BOARD_V3_NON_TOUCH
 dictation_feedback_wake();
#endif
}
static void stop_locked(void){
 held=latched=false;if(temporary){temporary=false;cb_dictation_exit_locked();}
 if(owns_recording()&&state==DICTATION_RECORDING&&!cb_record_discard){cb_record_stop=true;cb_record_ui_state_locked("saving");report_capture_end_locked(DICTATION_RELEASED);}
}
bool cb_action_dictation_action(cb_action_event_t event){
 if(event==CB_ACTION_NONE)return false;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool active=!assistant&&owns_recording();
 if(active){
  bool stopping=(latched&&event==CB_ACTION_SINGLE)||(!latched&&held&&event==CB_ACTION_STOP);
  if(stopping)stop_locked();
  xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
  if(stopping)dictation_feedback_wake();
#endif
  return true;
 }
 bool toggle=event==CB_ACTION_SINGLE&&selected_lease[0];
 xSemaphoreGive(cb_lock);
 if(toggle)start_recording(false,true,event);
 return toggle;
}
#ifdef CB_BOARD_V3_NON_TOUCH
cb_action_hold_input_t cb_action_hold_keys(bool physical,bool sampling,
                                          unsigned raw,unsigned stable,unsigned prior){
 enum {UPPER=1u, LOWER=2u, ACTION=4u};
 cb_action_hold_input_t result={0};
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(question&&owns_recording()&&state==DICTATION_RECORDING&&!cb_record_stop&&
    (action_user_locked||(held&&physical))){
  const unsigned down=raw|stable;
  const unsigned pressed=stable&~prior&raw;
  bool available=!action_user_locked&&sampling&&(raw&ACTION)&&!cb_power_shutting_down();
  result.pages=down&(UPPER|LOWER);
  if(action_user_locked){
   result.locked=true;
   if(!(down&LOWER))stop_key_ready=true;
   else if(stop_key_ready&&(pressed&LOWER)&&!cb_power_shutting_down())stop_locked();
  }else if(available&&(pressed&UPPER)){
   held=false;action_user_locked=result.locked=true;
   /* A lower press overlapping the lock must be released before it can stop. */
   stop_key_ready=!(down&LOWER);
  }
  if(!cb_record_stop)
   cb_record_ui_action_lock_feedback_locked(available&&!action_user_locked,action_user_locked);
 }
 xSemaphoreGive(cb_lock);
 return result;
}
#endif
void cb_action_dictation_release(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);if(held)stop_locked();xSemaphoreGive(cb_lock);
}
void cb_action_dictation_cancel(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);if(recording[0]&&state!=DICTATION_IDLE){report_capture_end_locked(DICTATION_CANCELLED);held=latched=temporary=false;if(!assistant)cb_dictation_exit_locked();if(owns_recording()){if(assistant)cb_record_discard=true;cb_record_stop=true;}}xSemaphoreGive(cb_lock);
}
void cb_action_dictation_finished_locked(bool failed){if(recording[0]&&!strcmp(recording,cb_record_id)){held=latched=temporary=false;if(failed)report_capture_end_locked(DICTATION_CANCELLED);else if(state==DICTATION_RECORDING)report_capture_end_locked(DICTATION_RELEASED);if(assistant){recording[0]=0;state=DICTATION_IDLE;}}}
void cb_action_dictation_tick(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(recording[0]&&state!=DICTATION_IDLE&&state!=DICTATION_CANCELLED&&(cb_power_shutting_down()||(!assistant&&(cb_now()>=expires||strcmp(lease,session)))||cb_now()-started>=180000)){report_capture_end_locked(DICTATION_CANCELLED);if(owns_recording()){if(assistant)cb_record_discard=true;cb_record_stop=true;}held=latched=temporary=false;if(!assistant)cb_dictation_exit_locked();}
 if((held||latched||action_user_locked)&&cb_now()-started>=60000)stop_locked();
 xSemaphoreGive(cb_lock);
}
