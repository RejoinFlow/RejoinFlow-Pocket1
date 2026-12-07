#include "action_dictation.h"
#include "peripherals.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
SemaphoreHandle_t cb_lock;
bool cb_display_context_valid;atomic_bool cb_display_busy;cb_page_t cb_displayed;
atomic_bool cb_record_active,cb_audio_unsaved,cb_rec_pressed,cb_record_discard,cb_record_provisional,cb_record_latched,cb_record_stop;
char cb_record_id[CB_ID];
static bool live_busy,shutting,oc,question_context=true;
static unsigned prewarms,cleared_confirmations,panels_cancelled,old_cards_closed,rejected_lights,rejected_haptics;
static bool old_card;
static char last_notice[40];
#ifdef CB_BOARD_V3_NON_TOUCH
static bool power_standby,display_standby,lock_available,user_locked;
void cb_record_ui_action_lock_feedback_locked(bool available,bool locked){
 assert(!(available&&locked));lock_available=available;user_locked=locked;
}
static unsigned power_wakes,key_wakes,display_wakes,network_wakes;
void cb_pm_activity(void){power_wakes++;power_standby=false;}
bool cb_display_key_activity(void){bool waking=display_standby;key_wakes++;display_standby=false;return waking;}
void cb_display_notify(void){display_wakes++;}
void cb_network_wake(void){network_wakes++;}
#endif
void cb_panel_cancel(void){panels_cancelled++;}
bool cb_record_ui_browse_locked(void){old_cards_closed++;bool visible=old_card;old_card=false;return visible;}
void cb_recording_indicator_error(void){assert(!cb_record_active&&!cb_rec_pressed);rejected_lights++;}
void cb_haptic_rejected(void){assert(!cb_record_active&&!cb_rec_pressed);rejected_haptics++;}
void cb_live_prepare(void){prewarms++;live_busy=true;}
void cb_tools_dictation_started_locked(void){cleared_confirmations++;}
static bool choice_voice,use_start_context;
static cb_context_t start_context;
void cb_live_choice_voice_context_locked(cb_context_t *c){if(choice_voice&&!strncmp(c->revision,"msq_",4))strcat(c->revision,"~00000001");}
bool cb_record_ui_oc_locked(void){return oc;}
bool cb_display_oc_shown_locked(void){return oc;}
bool cb_display_kanshan_shown_locked(void){return false;}
bool cb_id_valid(const char *v){return v&&v[0];}
bool cb_power_shutting_down(void){return shutting;}
bool cb_live_busy(void){return live_busy;}
static unsigned released_ui,status_wakes;
void cb_network_dictation_status_wake(void){status_wakes++;}
void cb_record_ui_state_locked(const char *state){assert(!strcmp(state,"saving"));released_ui++;}
static uint64_t now;static unsigned starts,notices;static cb_record_t saved;
uint64_t cb_now(void){return now;}
void cb_notify(const char *text){assert(text[0]);snprintf(last_notice,sizeof(last_notice),"%s",text);notices++;}
void cb_record_begin(void){starts++;cb_record_active=true;cb_record_stop=false;memset(&saved,0,sizeof(saved));snprintf(saved.id,sizeof(saved.id),"r%u",starts);strcpy(cb_record_id,saved.id);if(use_start_context)saved.context=start_context;else strcpy(saved.context.thread_id,"unrelated-thread");cb_action_dictation_started_locked(&saved);}
static const char *question_revision="";
static const char *question_thread="current-note";
bool cb_record_ui_ai_context_locked(cb_context_t *out){if(!question_context)return false;strcpy(out->kind,"reply");strcpy(out->thread_id,question_thread);strcpy(out->revision,question_revision);return true;}
static void lease(const char *session,int ms,const char *done){cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"session",session);cJSON_AddNumberToObject(j,"leaseMs",ms);cJSON_AddStringToObject(j,"completedId",done);cb_action_dictation_config(j);cJSON_Delete(j);}
static void check(const char *expected){cJSON *o=cJSON_CreateObject();cb_action_dictation_status_locked(o);const cJSON *d=cJSON_GetObjectItem(o,"dictation");assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d,"state")),expected));cJSON_Delete(o);}
static void finish_ask(void){cb_action_dictation_release();cb_action_dictation_finished_locked(false);cb_record_active=false;check("idle");}
#ifdef CB_BOARD_V3_NON_TOUCH
static void physical_action_lock(void){
 enum {UPPER=1, LOWER=2, ACTION=4};
 cb_action_hold_input_t input;

 cb_action_ai_start();
 assert(!strcmp(saved.context.frame_id,"action-ai"));
 input=cb_action_hold_keys(false,true,ACTION|UPPER,ACTION|UPPER,ACTION);
 assert(!input.pages&&!input.locked&&!lock_available&&!user_locked);
 input=cb_action_hold_keys(true,false,ACTION|UPPER,ACTION|UPPER,ACTION);
 assert(input.pages==UPPER&&!input.locked&&!lock_available);
 input=cb_action_hold_keys(true,true,ACTION|UPPER,ACTION|UPPER,ACTION|UPPER);
 assert(input.pages==UPPER&&!input.locked&&lock_available);
 input=cb_action_hold_keys(true,true,UPPER,ACTION|UPPER,ACTION);
 assert(input.pages==UPPER&&!input.locked&&!lock_available&&!cb_record_stop);
 input=cb_action_hold_keys(true,true,ACTION|UPPER|LOWER,ACTION|UPPER,ACTION);
 assert(input.pages==(UPPER|LOWER)&&input.locked&&user_locked&&!lock_available);
 assert(!cb_record_latched&&!cb_record_stop&&!cb_dictation_tool_locked());
 input=cb_action_hold_keys(true,true,ACTION|UPPER|LOWER,ACTION|UPPER|LOWER,ACTION|UPPER);
 assert(input.locked&&!cb_record_stop);
 cb_action_dictation_release();
 assert(!cb_record_stop);check("recording");
 input=cb_action_hold_keys(false,true,0,0,UPPER|LOWER);
 assert(input.locked&&!input.pages&&!cb_record_stop);
 input=cb_action_hold_keys(false,true,LOWER,LOWER,0);
 assert(input.pages==LOWER&&input.locked&&cb_record_stop&&!cb_record_discard);
 check("released");finish_ask();

 oc=true;
 cb_action_ai_start();
 assert(!strcmp(saved.context.frame_id,"action-oc")&&!saved.context.thread_id[0]);
 input=cb_action_hold_keys(true,true,ACTION|UPPER,ACTION|UPPER,ACTION);
 assert(input.locked&&!cb_record_stop);
 input=cb_action_hold_keys(true,true,ACTION|UPPER|LOWER,ACTION|UPPER|LOWER,ACTION|UPPER);
 assert(input.locked&&cb_record_stop&&!cb_record_discard);
 finish_ask();oc=false;

 cb_action_ai_start();
 input=cb_action_hold_keys(true,true,ACTION|UPPER,ACTION|UPPER,ACTION);
 assert(input.locked&&!cb_record_stop);
 cb_action_dictation_release();
 now+=59999;cb_action_dictation_tick();assert(!cb_record_stop);
 now++;cb_action_dictation_tick();assert(cb_record_stop&&!cb_record_discard);
 check("released");finish_ask();

 cb_action_ai_start();
 input=cb_action_hold_keys(true,true,ACTION|UPPER,ACTION|UPPER,ACTION);
 assert(input.locked&&!cb_record_stop);
 shutting=true;cb_action_dictation_tick();
 assert(cb_record_stop&&cb_record_discard);
 finish_ask();shutting=false;cb_record_discard=false;

 lease("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",5000,"");
 cb_action_dictation_double();
 assert(!strcmp(saved.context.frame_id,"action-dictation"));
 input=cb_action_hold_keys(true,true,ACTION|UPPER,ACTION|UPPER,ACTION);
 assert(!input.pages&&!input.locked&&!cb_record_stop);
 assert(cb_action_dictation_action(CB_ACTION_SINGLE)&&cb_record_stop);
 cb_action_dictation_finished_locked(false);cb_record_active=false;
 puts("PASS V3 physical Action AI/OC lock: real sampling, fresh upper/lower, safe overlaps, held/released stop, timeout and existing dictation");
}
#endif
static void check_oc_action(const char *thread,const char *revision){
 assert(!strcmp(saved.context.frame_id,"action-oc"));
#ifdef CB_BOARD_V3_NON_TOUCH
 (void)thread;(void)revision;
 assert(!strcmp(saved.context.kind,"inspiration")&&!saved.context.thread_id[0]&&
        !saved.context.reply_id[0]&&!saved.context.revision[0]);
#else
 assert(!strcmp(saved.context.thread_id,thread)&&!strcmp(saved.context.revision,revision));
#endif
}
int main(void){
 const char *s="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
 cb_action_capture_prepare(false);assert(prewarms==1&&live_busy);live_busy=false;
 lease(s,5000,"");cb_action_capture_prepare(false);assert(prewarms==1&&!live_busy);
 cb_action_capture_prepare(true);assert(prewarms==2&&live_busy);live_busy=false;lease("",0,"");
 cb_action_dictation_start();assert(starts==1&&cb_action_dictation_recording());assert(!strcmp(saved.context.frame_id,"device-assistant")&&!saved.context.thread_id[0]);
 assert(!status_wakes);
 cb_action_dictation_cancel();assert(cb_record_discard&&cb_record_stop);cb_action_dictation_finished_locked(false);cb_record_active=false;starts=0;cb_record_discard=false;check("idle");
 lease(s,5000,"");live_busy=true;cb_action_dictation_start();assert(starts==0);live_busy=false;cb_rec_pressed=true;cb_action_dictation_start();assert(starts==0);cb_rec_pressed=false;
 cb_action_dictation_start();assert(starts==1&&cb_action_dictation_recording());assert(!strcmp(saved.context.frame_id,"action-dictation")&&!strcmp(saved.context.revision,s)&&!saved.context.thread_id[0]);check("recording");
 cb_action_dictation_start();assert(starts==1);now=100;cb_action_dictation_release();assert(released_ui>0);assert(cb_record_stop);check("released");cb_action_dictation_finished_locked(false);cb_record_active=false;
 cb_action_dictation_start();assert(starts==1);lease(s,5000,"r1");check("idle");
 cb_action_dictation_start();assert(starts==2);cb_action_dictation_cancel();check("cancelled");assert(cb_record_stop);cb_action_dictation_finished_locked(false);cb_record_active=false;
 // Old Action metadata must never stop a later normal REC recording.
 strcpy(cb_record_id,"ordinary-rec");cb_record_active=true;cb_record_stop=false;cb_action_dictation_cancel();now=6000;cb_action_dictation_tick();assert(!cb_record_stop);
 cb_record_active=false;
 lease(s,5000,"");cb_action_dictation_start();assert(starts==3);now=11000;cb_action_dictation_tick();assert(cb_record_stop);check("cancelled");cb_action_dictation_finished_locked(false);cb_record_active=false;
 lease(s,5000,"r3");cb_action_dictation_start();assert(starts==4);lease("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",5000,"");cb_action_dictation_tick();assert(cb_record_stop);check("cancelled");
 cb_action_dictation_finished_locked(false);cb_record_active=false;lease(s,5000,"r4");cb_action_dictation_start();assert(starts==5);shutting=true;cb_action_dictation_tick();assert(cb_record_stop);check("cancelled");
 shutting=false;cb_action_dictation_finished_locked(false);cb_record_active=false;lease(s,5000,"");
 live_busy=true;cb_action_ai_start();assert(starts==6&&cb_action_dictation_recording());
 assert(!strcmp(saved.context.frame_id,"action-ai")&&!strcmp(saved.context.thread_id,"current-note")&&!strcmp(saved.context.kind,"reply")&&!saved.context.revision[0]);
 cb_action_dictation_release();assert(released_ui>0);assert(cb_record_stop);cb_action_dictation_finished_locked(false);cb_record_active=false;check("idle");
 question_revision="msq_0123456789abcdef0123456789abcdef0123456789abcdef";
 cb_action_ai_start();assert(!strcmp(saved.context.revision,question_revision));cb_action_dictation_release();cb_action_dictation_finished_locked(false);cb_record_active=false;question_revision="";
 question_revision="vtq_0123456789abcdef0123456789abcdef0123456789abcdef";
 cb_action_ai_start();assert(!strcmp(saved.context.revision,question_revision));cb_action_dictation_release();cb_action_dictation_finished_locked(false);cb_record_active=false;question_revision="";
 oc=true;
 cb_action_ai_start();check_oc_action("current-note","");finish_ask();
 cb_record_t rec={0};assert(cb_oc_record_context_locked(&rec));assert(!strcmp(rec.context.frame_id,"record-oc")&&!strcmp(rec.context.thread_id,"current-note"));
 question_revision="msq_0123456789abcdef0123456789abcdef0123456789abcdef";
 assert(cb_oc_record_context_locked(&rec)&&!strcmp(rec.context.revision,question_revision));question_revision="";
 question_context=false;memset(&rec,0,sizeof(rec));assert(cb_oc_record_context_locked(&rec)&&!rec.context.thread_id[0]&&!rec.context.revision[0]);
 cb_display_context_valid=true;cb_display_busy=true;cb_displayed.page=CB_OC;strcpy(cb_displayed.thread_id,"oc-thread");strcpy(cb_displayed.context.kind,"reply");strcpy(cb_displayed.context.thread_id,"oc-thread");
 assert(cb_oc_record_context_locked(&rec)&&!strcmp(rec.context.thread_id,"oc-thread"));
 cb_action_ai_start();check_oc_action("oc-thread","");finish_ask();
 cb_display_context_valid=false;cb_display_busy=false;
 question_context=true;oc=false;assert(!cb_oc_record_context_locked(&rec));
 // A read-only Task carries a real page revision but has no reply parent.
 // Model main.c copying that displayed context before the Action hook runs.
 const char *page_revision="0123456789abcdef01234567";
 const char *pending_parent="0123456789abcdef0123456789abcdef";
 memset(&cb_displayed,0,sizeof(cb_displayed));cb_display_context_valid=true;cb_display_busy=false;cb_displayed.page=CB_THINKING;
 strcpy(cb_displayed.thread_id,"readonly-task-thread");strcpy(cb_displayed.context.kind,"inspiration");strcpy(cb_displayed.context.revision,page_revision);
 start_context=cb_displayed.context;use_start_context=true;question_context=false;
 cb_action_ai_start();assert(!strcmp(saved.context.frame_id,"action-ai")&&!saved.context.thread_id[0]&&!saved.context.revision[0]&&!strcmp(saved.context.kind,"inspiration"));finish_ask();
 // The same absent reply target keeps a genuine unresolved recording parent
 // only when the active recording UI explicitly supplies that context.
 question_context=true;question_thread="";question_revision=pending_parent;
 cb_action_ai_start();assert(!saved.context.thread_id[0]&&!strcmp(saved.context.revision,pending_parent));finish_ask();
 question_thread="real-reply-thread";question_revision=page_revision;
 cb_action_ai_start();assert(!strcmp(saved.context.thread_id,"real-reply-thread")&&!saved.context.revision[0]&&!strcmp(saved.context.kind,"reply"));finish_ask();
 // Question tokens are independent of pending-parent provenance. Voice choice
 // may append an MS mask; Task question proof keeps its exact token.
 question_thread="";choice_voice=true;
 question_revision="msq_0123456789abcdef0123456789abcdef0123456789abcdef";
 cb_action_ai_start();assert(!strcmp(saved.context.revision,"msq_0123456789abcdef0123456789abcdef0123456789abcdef~00000001"));finish_ask();
 question_revision="vtq_0123456789abcdef0123456789abcdef0123456789abcdef";
 cb_action_ai_start();assert(!strcmp(saved.context.revision,question_revision));finish_ask();
 question_context=false;choice_voice=false;
 // A displayed ordinary reply still retains its exact thread/message while
 // its page revision is not repurposed as a recording parent.
 strcpy(cb_displayed.context.kind,"reply");strcpy(cb_displayed.context.thread_id,"displayed-reply");strcpy(cb_displayed.context.reply_id,"original-message");
 start_context=cb_displayed.context;
 cb_action_ai_start();assert(!strcmp(saved.context.thread_id,"displayed-reply")&&!strcmp(saved.context.reply_id,"original-message")&&!saved.context.revision[0]);finish_ask();
 // OC REC and long Action use the same provenance rule, including while an
 // OC page is still completing a display refresh.
 oc=true;cb_displayed.page=CB_OC;cb_display_busy=true;memset(&cb_displayed.context,0,sizeof(cb_displayed.context));strcpy(cb_displayed.context.kind,"inspiration");strcpy(cb_displayed.context.revision,page_revision);start_context=cb_displayed.context;
 memset(&rec,0,sizeof(rec));assert(cb_oc_record_context_locked(&rec)&&!rec.context.thread_id[0]&&!rec.context.revision[0]&&!strcmp(rec.context.frame_id,"record-oc"));
 cb_action_ai_start();assert(!saved.context.thread_id[0]&&!saved.context.revision[0]&&!strcmp(saved.context.frame_id,"action-oc"));finish_ask();
 question_context=true;question_thread="";question_revision=pending_parent;
 assert(cb_oc_record_context_locked(&rec)&&!rec.context.thread_id[0]&&!strcmp(rec.context.revision,pending_parent));
 cb_action_ai_start();check_oc_action("",pending_parent);finish_ask();
 choice_voice=true;question_revision="msq_0123456789abcdef0123456789abcdef0123456789abcdef";
 assert(cb_oc_record_context_locked(&rec)&&!strcmp(rec.context.revision,"msq_0123456789abcdef0123456789abcdef0123456789abcdef~00000001"));
 cb_action_ai_start();check_oc_action("","msq_0123456789abcdef0123456789abcdef0123456789abcdef~00000001");finish_ask();
 question_revision="vtq_0123456789abcdef0123456789abcdef0123456789abcdef";
 assert(cb_oc_record_context_locked(&rec)&&!strcmp(rec.context.revision,question_revision));
 choice_voice=false;question_context=false;strcpy(cb_displayed.context.kind,"reply");strcpy(cb_displayed.context.thread_id,"oc-exact-reply");strcpy(cb_displayed.context.reply_id,"oc-message");
 assert(cb_oc_record_context_locked(&rec)&&!strcmp(rec.context.thread_id,"oc-exact-reply")&&!strcmp(rec.context.reply_id,"oc-message")&&!rec.context.revision[0]);
 start_context=cb_displayed.context;
 cb_action_ai_start();check_oc_action("oc-exact-reply","");finish_ask();
 cb_display_context_valid=false;cb_display_busy=false;use_start_context=false;question_context=true;question_thread="current-note";question_revision="";oc=false;
 unsigned previous=starts;live_busy=false;lease(s,5000,"");
 assert(cb_dictation_select_locked()&&cb_dictation_tool_locked()==CB_DICTATION_READY);
 cb_dictation_tool_record();assert(starts==previous+1&&!strcmp(saved.context.frame_id,"action-dictation"));
 cb_action_dictation_cancel();cb_action_dictation_finished_locked(false);cb_record_active=false;
 assert(cb_dictation_select_locked());
 lease("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",5000,"");
 assert(cb_dictation_tool_locked()==CB_DICTATION_PAUSED);
 cb_dictation_tool_record();assert(starts==previous+1);
 cb_dictation_exit_locked();assert(!cb_dictation_tool_locked());
 // A double is explicit computer input. It must never fall back to AI.
 previous=starts;now+=10000;lease("",0,"");old_card=true;
 unsigned refusals=rejected_lights,closed=panels_cancelled;
#ifdef CB_BOARD_V3_NON_TOUCH
 power_standby=display_standby=true;
 unsigned awake_before=power_wakes,key_before=key_wakes,display_before=display_wakes,network_before=network_wakes;
#endif
 cb_action_dictation_double();assert(starts==previous&&!cb_record_active);
 assert(!strcmp(last_notice,"COMPUTER NOT READY")&&!old_card&&panels_cancelled==closed+1&&old_cards_closed);
 assert(rejected_lights==refusals+1&&rejected_haptics==rejected_lights);
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(!power_standby&&!display_standby&&power_wakes==awake_before+1&&key_wakes==key_before+1);
 assert(display_wakes==display_before+1&&network_wakes==network_before+1);
#endif
 /* The missing receiver remains the cause even if the key's speculative AI
  * preconnect is still busy. Never claim that the microphone has started. */
 live_busy=true;cb_action_dictation_double();assert(!strcmp(last_notice,"COMPUTER NOT READY")&&starts==previous);live_busy=false;
 lease(s,5000,"");cb_audio_unsaved=true;cb_action_dictation_double();assert(!strcmp(last_notice,"AUDIO UNSAVED")&&starts==previous);cb_audio_unsaved=false;
 refusals=rejected_lights;closed=panels_cancelled;old_card=true;cb_record_stop=false;cb_record_active=true;
 cb_action_dictation_double();assert(!strcmp(last_notice,"RECORDING BUSY")&&old_card&&panels_cancelled==closed&&rejected_lights==refusals);
 assert(cb_record_active&&!cb_record_stop);cb_record_active=false;old_card=false;
 lease(s,5000,"");cb_action_capture_prepare(false);assert(!live_busy&&prewarms==2);
 live_busy=true;cb_action_dictation_double();assert(starts==previous);live_busy=false;
 cb_rec_pressed=true;cb_action_dictation_double();assert(starts==previous);cb_rec_pressed=false;
 cb_action_gesture_t gesture={0};assert(cb_action_step(&gesture,false,now)==CB_ACTION_NONE);
 assert(cb_action_step(&gesture,true,now+10)==CB_ACTION_NONE);assert(cb_action_step(&gesture,false,now+70)==CB_ACTION_NONE);
 assert(cb_action_step(&gesture,true,now+170)==CB_ACTION_NONE);assert(cb_action_step(&gesture,false,now+230)==CB_ACTION_DOUBLE);
 unsigned wake_before=status_wakes;
#ifdef CB_BOARD_V3_NON_TOUCH
 power_standby=display_standby=true;
 awake_before=power_wakes;key_before=key_wakes;display_before=display_wakes;network_before=network_wakes;
#endif
 now+=230;cb_action_dictation_double();assert(starts==++previous&&cb_dictation_tool_locked()==CB_DICTATION_RECORDING&&cleared_confirmations==1);
 assert(status_wakes==wake_before); /* Admitting the key alone does not wake status. */
 assert(!strcmp(saved.context.frame_id,"action-dictation")&&!strcmp(saved.context.revision,s));
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(!power_standby&&!display_standby&&power_wakes==awake_before+1&&key_wakes==key_before+1);
 assert(display_wakes==display_before+1&&network_wakes==network_before+1);
 assert(!cb_action_dictation_waiting_locked(saved.id));
#endif
 cb_action_dictation_release();assert(!cb_record_stop);check("recording");
 for(unsigned i=0;i<3;i++){cb_action_event_t event=i==0?CB_ACTION_DOUBLE:i==1?CB_ACTION_START:CB_ACTION_STOP;assert(cb_action_dictation_action(event));assert(starts==previous&&!cb_record_stop);}
 assert(cb_action_step(&gesture,true,now+100)==CB_ACTION_NONE);assert(cb_action_step(&gesture,false,now+160)==CB_ACTION_NONE);
 assert(cb_action_step(&gesture,false,now+509)==CB_ACTION_NONE);
 cb_action_event_t stop=cb_action_step(&gesture,false,now+510);assert(stop==CB_ACTION_SINGLE&&cb_action_dictation_action(stop));
 assert(cb_record_stop&&!cb_dictation_tool_locked());check("released");assert(status_wakes==wake_before+1);
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(power_wakes==awake_before+1&&key_wakes==key_before+1);
 assert(display_wakes==display_before+2&&network_wakes==network_before+2);
 assert(!cb_action_dictation_waiting_locked(saved.id));
 lease(s,5000,saved.id);check("released");assert(display_wakes==display_before+2);
#endif
 cb_action_dictation_finished_locked(false);assert(status_wakes==wake_before+1);cb_record_active=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(cb_action_dictation_waiting_locked(saved.id));
 assert(!cb_action_dictation_waiting_locked(NULL)&&!cb_action_dictation_waiting_locked("different-recording"));
 lease(s,5000,"different-recording");assert(cb_action_dictation_waiting_locked(saved.id)&&display_wakes==display_before+2);
#endif
 lease(s,5000,saved.id);assert(!cb_action_dictation_action(CB_ACTION_STOP));assert(starts==previous);check("idle");
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(!cb_action_dictation_waiting_locked(saved.id)&&display_wakes==display_before+3&&network_wakes==network_before+2);
 puts("PASS V3 double Action wakes on refusal and acceptance; single stop wakes status and only the matching released microphone-closed turn waits for acknowledgment");
#endif
 // Legacy explicit tools support tap toggle and keep hold/release compatible.
 assert(cb_dictation_select_locked());
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_audio_unsaved=true;refusals=rejected_haptics;unsigned lights_before_tap=rejected_lights;
 assert(cb_action_dictation_action(CB_ACTION_SINGLE)&&starts==previous);
 assert(rejected_haptics==refusals&&rejected_lights==lights_before_tap+1);
 cb_audio_unsaved=false;
#endif
 assert(cb_action_dictation_action(CB_ACTION_SINGLE));assert(starts==++previous);
 cb_action_dictation_release();assert(!cb_record_stop);assert(cb_action_dictation_action(CB_ACTION_SINGLE)&&cb_record_stop);
 cb_action_dictation_finished_locked(false);cb_record_active=false;lease(s,5000,saved.id);assert(cb_dictation_tool_locked()==CB_DICTATION_READY);
 cb_dictation_tool_record();assert(starts==++previous);assert(cb_action_dictation_action(CB_ACTION_STOP)&&cb_record_stop);
 cb_action_dictation_finished_locked(false);cb_record_active=false;lease(s,5000,saved.id);cb_dictation_exit_locked();
 // Receiver replacement and Back/Home cancellation retain original dictation intent.
 cb_action_dictation_double();assert(starts==++previous);lease("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",5000,"");cb_action_dictation_tick();
 assert(cb_record_stop&&!cb_record_discard&&!cb_dictation_tool_locked());check("cancelled");cb_action_dictation_finished_locked(false);cb_record_active=false;
 lease(s,5000,saved.id);wake_before=status_wakes;
 cb_action_dictation_double();assert(starts==++previous);cb_action_dictation_cancel();assert(cb_record_stop&&!cb_dictation_tool_locked());
 assert(status_wakes==wake_before+1);cb_action_dictation_cancel();assert(status_wakes==wake_before+1);
 cb_action_dictation_finished_locked(false);cb_record_active=false;lease(s,5000,saved.id);
 cb_action_dictation_double();assert(starts==++previous);now+=5001;cb_action_dictation_tick();assert(cb_record_stop);check("cancelled");
 cb_action_dictation_finished_locked(false);cb_record_active=false;lease(s,5000,saved.id);
 // Refresh the receiver just before the 60s capture bound, then stop without continuation.
 cb_action_dictation_double();assert(starts==++previous);
 for(unsigned i=0;i<14;i++){now+=4000;lease(s,5000,"");cb_action_dictation_tick();assert(!cb_record_stop);}
 now+=3999;lease(s,5000,"");cb_action_dictation_tick();assert(!cb_record_stop);
 now++;cb_action_dictation_tick();assert(cb_record_stop&&!cb_dictation_tool_locked());check("released");
 cb_action_dictation_finished_locked(false);cb_record_active=false;lease(s,5000,saved.id);
 cb_action_ai_start();assert(starts==previous+1&&!strcmp(saved.context.frame_id,"action-ai"));assert(!cb_action_dictation_action(CB_ACTION_START));finish_ask();
#ifdef CB_BOARD_V3_NON_TOUCH
 physical_action_lock();
#endif
 puts("PASS double Action hands-free dictation: release keeps capture, single finishes once, active gestures isolated, live receiver required, expiry/replacement/cancel/60s bound, legacy toggle and PTT, long AI unchanged");
 puts("PASS refused dictation: real no-receiver/busy/unsaved cause, idle panel and old card retired, error feedback without capture, active sampling untouched");
 puts("PASS Action preconnect: live dictation receiver skips self-prewarm, REC/no receiver still prewarm, real previous-turn busy remains blocked");
 puts("PASS explicit cloud dictation: action selects the original caret session, replacement cannot start another recording");
 puts("PASS Action defaults to AI despite a caret lease, preserves note context, admits while previous live finishes, release submits once");
 puts("PASS Action/OC capture context: read-only page revision clears, active UI parent remains, exact reply and MS/Task voice-question tokens stay bound");
 puts("PASS real Action recorder: lease, REC exclusion, persistent intent, release/ACK, cancel, expiry, session replacement, unrelated REC intact");
}
