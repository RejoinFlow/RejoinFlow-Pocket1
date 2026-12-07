/* Actual production scanner, key_state, wake rearm and chord policy.
   GPIO/IRQ service and queue acceptance are injected; no hardware acceptance. */
#include "app.h"
#include "key_scanner.h"
#include "action_input.h"
#include "action_gesture.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
SemaphoreHandle_t cb_lock=(void *)1,cb_fs_lock=(void *)2;
atomic_bool cb_record_active,cb_rec_pressed,cb_audio_unsaved,cb_display_busy,cb_reconfiguring;
static uint64_t clock_ms;
uint64_t cb_now(void){return clock_ms;}
unsigned cb_dictation_tool_locked(void){return 0;}
bool cb_action_dictation_preparing_locked(void){return false;}
bool cb_dictation_lease_locked(void){return false;}
bool cb_dictation_select_locked(void){return false;}
void cb_dictation_exit_locked(void){}
bool cb_pm_standby(void){return false;}
bool cb_pm_standby_pending(void){return false;}
void cb_pm_activity(void){}
bool cb_display_is_standby_locked(void){return false;}
bool cb_power_shutting_down(void){return false;}
bool cb_books_reading_text(void){return false;}
unsigned cb_books_gesture_page(void){return 0;}
bool cb_books_gesture_turn(unsigned shown,int direction){(void)shown;(void)direction;return false;}
void cb_imu_cancel_gesture(void){}
bool cb_navigation_send(const char *key,bool held){(void)key;(void)held;assert(false);return false;}
bool cb_navigation_remote(const char *key,bool held){return cb_navigation_send(key,held);}
int nvs_open(const char *name,int mode,nvs_handle_t *h){(void)name;(void)mode;(void)h;assert(false);return ESP_FAIL;}
int nvs_get_u32(nvs_handle_t h,const char *key,uint32_t *v){(void)h;(void)key;(void)v;assert(false);return ESP_FAIL;}
int nvs_set_u32(nvs_handle_t h,const char *key,uint32_t v){(void)h;(void)key;(void)v;assert(false);return ESP_FAIL;}
int nvs_commit(nvs_handle_t h){(void)h;assert(false);return ESP_FAIL;}
void nvs_close(nvs_handle_t h){(void)h;assert(false);}
static const int pins[6]={1,5,16,15,2,0};
static unsigned raw,registered,add_calls,queue_calls,held_calls,queued_side[2],held_side[2];
static bool accepts=true;
static int install_result,add_failure=-1,type_failure=-1,wake_failure=-1;
static gpio_isr_t handlers[6];static void *arguments[6];
static unsigned index_of(int pin){for(unsigned i=0;i<6;i++)if(pins[i]==pin)return i;assert(false);return 0;}
int gpio_get_level(int pin){return !(raw&(1u<<index_of(pin)));}
int gpio_install_isr_service(int flags){assert(flags==ESP_INTR_FLAG_IRAM);return install_result;}
int gpio_isr_handler_add(int pin,gpio_isr_t handler,void *argument){unsigned i=index_of(pin);add_calls++;if((int)i==add_failure)return ESP_FAIL;handlers[i]=handler;arguments[i]=argument;registered|=1u<<i;return ESP_OK;}
int gpio_set_intr_type(int pin,gpio_int_type_t type){(void)type;return (int)index_of(pin)==type_failure?ESP_FAIL:ESP_OK;}
int gpio_intr_disable(int pin){(void)index_of(pin);return ESP_OK;}
int gpio_intr_enable(int pin){(void)index_of(pin);return ESP_OK;}
int gpio_wakeup_enable(int pin,gpio_int_type_t type){(void)type;return (int)index_of(pin)==wake_failure?ESP_FAIL:ESP_OK;}
static cb_key_scanner_t scanner;
static cb_action_input_t action_input;
static cb_action_gesture_t action_gesture;
static unsigned action_events[CB_ACTION_STOP+1];
static bool action_recording;
static void interrupt(void *argument){unsigned i=index_of((int)(uintptr_t)argument);cb_key_wakeup_mask(pins[i]);cb_key_scanner_irq(&scanner,i);}
static bool queue(const char *name,bool held){assert(!strcmp(name,"left")||!strcmp(name,"right"));unsigned side=!strcmp(name,"right");queue_calls++;queued_side[side]++;if(held){held_calls++;held_side[side]++;}return accepts;}
static void setup(unsigned boot){
 raw=boot;registered=add_calls=queue_calls=held_calls=0;accepts=true;install_result=ESP_OK;add_failure=type_failure=wake_failure=-1;clock_ms=0;
 action_gesture=(cb_action_gesture_t){0};action_recording=false;
 memset(action_events,0,sizeof(action_events));
 memset(queued_side,0,sizeof(queued_side));memset(held_side,0,sizeof(held_side));
 memset(handlers,0,sizeof(handlers));memset(arguments,0,sizeof(arguments));cb_key_scanner_init(&scanner,raw,0,CB_SIDE_LONG_MS,CB_LONG_MS);
 /* Initialize from the actual boot levels. Never invent a release to arm a
    stuck side: that previously hid the production boot-held failure. */
 cb_action_input_init(&action_input,boot);
}
static void step(unsigned mask,uint32_t now,bool awake){
 raw=mask;clock_ms=now;
 cb_key_scanner_observe(&scanner,cb_key_scanner_raw(pins),now,awake);
 const unsigned previous_stable=atomic_load(&scanner.stable);
 key_event_t events[5];for(unsigned i=0;i<5;i++)events[i]=cb_key_scanner_update(&scanner,i,now);
 cb_rec_pressed=scanner.keys[4].stable_pressed;
 const unsigned stable=atomic_load(&scanner.stable);
 const cb_action_input_sample_t action=cb_action_input_sample(&action_input,stable,now);
 const bool record_input=((raw|stable)&16u)!=0;
 const bool blocked=record_input&&!action_recording;
 const unsigned suppressed=cb_action_input_page_mask(&action_input,action.suppressed,
     raw,stable,previous_stable,record_input&&!action_recording);
 const cb_action_event_t event=cb_action_input_step(&action_input,&action_gesture,action.pressed,raw,blocked,now);
 if(event!=CB_ACTION_NONE)action_events[event]++;
 for(unsigned i=0;i<2;i++)cb_key_scanner_side(&scanner,i,events[i],!!(suppressed&(1u<<i)),queue);
 cb_key_scanner_arm(&scanner,pins);
}
static void tap(unsigned milliseconds){
 for(unsigned t=0;t<=milliseconds+90;t+=cb_key_scanner_wait(&scanner,false,false,false,false))step(t>=10&&t<10+milliseconds?2:0,t,true);
 assert(queue_calls==1&&!held_calls&&atomic_load(&scanner.raw_changes[1])==2&&atomic_load(&scanner.events[1])==1&&atomic_load(&scanner.enqueued[1])==1&&!atomic_load(&scanner.stable));
}
static void old_tap(unsigned milliseconds){key_state_t key;key_state_init(&key,false,false,true,0,30,CB_SIDE_LONG_MS);unsigned events=0;for(unsigned t=0;t<400;t+=100)events+=key_state_update(&key,t>=10&&t<10+milliseconds,t)!=KEY_EVENT_NONE;assert(!events);}
static void boot_held_healthy(unsigned old,bool both_at_boot){
 unsigned held=1u<<old,healthy=1u<<(1-old);setup(both_at_boot?3:held);
 for(unsigned t=0;t<=1400;t+=10)step(held|((t>=100&&t<180)||(t>=400&&t<900)?healthy:0),t,true);
 assert(!queued_side[old]&&queued_side[1-old]==2&&held_side[1-old]==1);
 assert(!atomic_load(&scanner.suppressed[0])&&!atomic_load(&scanner.suppressed[1])&&!action_events[CB_ACTION_START]&&!action_events[CB_ACTION_SINGLE]);
}
static void stale_unilateral(unsigned old){
 unsigned held=1u<<old,healthy=1u<<(1-old);setup(0);
 for(unsigned t=0;t<=1500;t+=10)step((t>=10?held:0)|((t>=500&&t<580)||(t>=800&&t<1300)?healthy:0),t,true);
 assert(queued_side[old]==1&&held_side[old]==1&&queued_side[1-old]==2&&held_side[1-old]==1);
 assert(!atomic_load(&scanner.suppressed[0])&&!atomic_load(&scanner.suppressed[1])&&!action_events[CB_ACTION_START]&&!action_events[CB_ACTION_SINGLE]);
}
static void chord_then_healthy(unsigned old,bool complete){
 unsigned held=1u<<old,healthy=1u<<(1-old),release=complete?1000:200;setup(0);
 for(unsigned t=0;t<=release+1300;t+=10){
  bool next=(t>=release+150&&t<release+230)||(t>=release+400&&t<release+900);
  unsigned mask=(t>=10?held:0)|((t>=100&&t<release)||next?healthy:0);step(mask,t,true);
 }
 assert(!queued_side[old]&&queued_side[1-old]==2&&held_side[1-old]==1);
 assert(atomic_load(&scanner.suppressed[0])==1&&atomic_load(&scanner.suppressed[1])==1);
 assert(action_events[CB_ACTION_SINGLE]==!complete&&action_events[CB_ACTION_START]==complete&&action_events[CB_ACTION_STOP]==complete);
}
static void join_boundary(unsigned first,unsigned gap){
 unsigned side=1u<<first;setup(0);step(0,0,true);step(side,10,true);step(side,40,true);
 step(3,10+gap,true);if(gap>=350)step(3,390,true);step(3,40+gap,true);
 if(gap<350)step(3,390,true);
 step(3,40+gap+350,true);step(3,40+gap+800,true);
 if(gap<=350){assert(!queue_calls&&atomic_load(&scanner.suppressed[0])==1&&atomic_load(&scanner.suppressed[1])==1&&action_events[CB_ACTION_START]==1);}
 else assert(queue_calls==2&&held_calls==2&&!action_events[CB_ACTION_START]&&!atomic_load(&scanner.suppressed[0])&&!atomic_load(&scanner.suppressed[1]));
}
static void long_hold_then_healthy(unsigned old){
 unsigned held=1u<<old,healthy=1u<<(1-old);setup(0);step(0,0,true);step(3,10,true);step(3,40,true);step(3,6000,true);
 assert(!queue_calls&&atomic_load(&scanner.suppressed[0])==1&&atomic_load(&scanner.suppressed[1])==1&&action_events[CB_ACTION_START]==1&&!action_events[CB_ACTION_STOP]);
 for(unsigned t=6010;t<=6500;t+=10)step(held|(t>=6200&&t<6280?healthy:0),t,true);
 assert(!queued_side[old]&&queued_side[1-old]==1&&!held_calls&&action_events[CB_ACTION_STOP]==1&&!action_events[CB_ACTION_SINGLE]);
}
static void short_chord_tail(unsigned first_release){
 setup(0);unsigned remaining=1u<<(1-first_release);
 for(unsigned t=0;t<=500;t+=10)step(t<10?0:t<100?3:t<170?remaining:0,t,true);
 assert(!queue_calls&&atomic_load(&scanner.suppressed[0])==1&&atomic_load(&scanner.suppressed[1])==1&&action_events[CB_ACTION_SINGLE]==1);
 assert(action_input.tap_source==CB_ACTION_SOURCE_PAGE_KEYS);
 for(unsigned t=510;t<=1500;t+=10)step(t>=520&&t<1450?3:0,t,true);
 assert(!queue_calls&&action_events[CB_ACTION_START]==1&&action_events[CB_ACTION_STOP]==1&&atomic_load(&scanner.suppressed[0])==2&&atomic_load(&scanner.suppressed[1])==2);
}
static void tap_source_survives_a_new_press(void){
 setup(0);step(0,0,true);step(3,10,true);step(3,40,true);step(0,100,true);step(0,130,true);
 assert(!action_events[CB_ACTION_SINGLE]&&action_input.source==CB_ACTION_SOURCE_NONE);
 /* Wake after the deadline with a different source already debounced down. */
 step(4,490,true);step(4,520,true);
 assert(action_events[CB_ACTION_SINGLE]==1&&action_input.tap_source==CB_ACTION_SOURCE_PAGE_KEYS&&
        action_input.source==CB_ACTION_SOURCE_PHYSICAL);
 step(0,580,true);step(0,610,true);step(0,960,true);
 assert(action_events[CB_ACTION_SINGLE]==2&&action_input.tap_source==CB_ACTION_SOURCE_PHYSICAL&&!queue_calls);

 setup(0);step(0,0,true);step(3,10,true);step(3,40,true);step(0,100,true);step(0,130,true);
 step(4,150,true);step(4,180,true);step(0,210,true);step(0,240,true);
 assert(action_events[CB_ACTION_DOUBLE]==1&&!action_events[CB_ACTION_SINGLE]&&!queue_calls);
}
static void simultaneous_rec_action(bool hold,unsigned action_mask){
 setup(0);
 for(unsigned t=0;t<=1800;t+=10){
  bool pressed=(hold?(t>=10&&t<950):((t>=10&&t<80)||(t>=150&&t<220)))||
      (t>=1200&&t<1270);
  /* REC begins as Action would qualify. REC releases while the first
     Action is still held in the long case. Nothing may replay afterward. */
  bool record=t>=(hold?590u:220u)&&t<750;
  step((pressed?action_mask:0u)|(record?16u:0u),t,true);
 }
 assert(action_events[CB_ACTION_SINGLE]==1&&!action_events[CB_ACTION_DOUBLE]&&
        !action_events[CB_ACTION_START]&&!action_events[CB_ACTION_STOP]&&!queue_calls);
}
static void release_during_long_threshold(unsigned action_mask){
 setup(0);
 for(unsigned t=0;t<=1100;t+=10)step(t>=10&&t<580?action_mask:0u,t,true);
 assert(!action_events[CB_ACTION_START]&&!action_events[CB_ACTION_STOP]&&
        action_events[CB_ACTION_SINGLE]==1&&!queue_calls);
}
static void release_existing_action_over_rec(unsigned action_mask){
 setup(0);
 for(unsigned t=0;t<=1100;t+=10){
  if(t==600)action_recording=true;
  step((t>=10&&t<850?action_mask:0u)|(t>=740&&t<950?16u:0u),t,true);
 }
 assert(action_events[CB_ACTION_START]==1&&action_events[CB_ACTION_STOP]==1);
}
static void rec_precedes_side_release(void){
 setup(0);
 for(unsigned t=0;t<=880;t+=10){
  /* REC goes down exactly when the right release becomes stable.
     Left starts with REC held and releases after REC. Only fresh Right acts. */
  unsigned held=(t>=10&&t<80?2u:0u)|(t>=110&&t<240?16u:0u)|
                (t>=120&&t<450?1u:0u)|(t>=500&&t<570?2u:0u);
  step(held,t,true);
 }
 assert(queue_calls==1&&queued_side[1]==1&&atomic_load(&scanner.suppressed[0])==1&&
        atomic_load(&scanner.suppressed[1])==1);
}
static void repeated_input_after_full_queue(void){
 setup(0);
 for(unsigned key=0;key<24;key++){
  accepts=key>=16;
  for(unsigned dt=0;dt<100;dt+=10)step(dt>=10&&dt<60?2u:0u,key*100+dt,true);
 }
 assert(atomic_load(&scanner.queue_failures[1])==16&&atomic_load(&scanner.enqueued[1])==8&&
        !atomic_load(&scanner.raw)&&!atomic_load(&scanner.stable));
}
static void boot_held_action_and_latched_recording(void){
 setup(4);
 for(unsigned t=0;t<=600;t+=10){
  const bool chord=(t>=10&&t<80)||(t>=170&&t<240);
  step(4u|(chord?3u:0u),t,true);
 }
 assert(action_events[CB_ACTION_DOUBLE]==1&&!action_events[CB_ACTION_SINGLE]&&!queue_calls);
 cb_record_active=true;
 for(unsigned t=610;t<=1300;t+=10)step(t>=700&&t<770?7:4,t,true);
 assert(action_events[CB_ACTION_SINGLE]==1&&!action_events[CB_ACTION_START]&&!queue_calls);
 cb_record_active=false;
 for(unsigned t=1310;t<=2100;t+=10)step(t>=1400&&t<1500?4:0,t,true);
 assert(action_events[CB_ACTION_SINGLE]==2&&action_events[CB_ACTION_DOUBLE]==1&&!queue_calls);
}
static void overlapping_action_sources(unsigned owner,unsigned overlap){
 setup(0);
 for(unsigned t=0;t<=1000;t+=10){
  unsigned mask=(t>=10&&t<100?owner:0u)|(t>=50&&t<780?overlap:0u);
  step(mask,t,true);
 }
 assert(action_events[CB_ACTION_SINGLE]==1&&!action_events[CB_ACTION_DOUBLE]&&!action_events[CB_ACTION_START]&&!queue_calls);
}
int main(void){
 const int v3_pins[]={1,5,16,-1,2,0};
 setup(0);cb_key_scanner_install(&scanner,v3_pins,interrupt);assert(registered==0x37&&add_calls==5);
 raw=1u<<3;assert(cb_key_scanner_raw(v3_pins)==0);cb_key_scanner_arm(&scanner,v3_pins);
 assert(cb_key_scanner_wait(&scanner,true,false,false,false)==2000);

 old_tap(70);old_tap(160);
 setup(0);install_result=ESP_ERR_INVALID_STATE;cb_key_scanner_install(&scanner,pins,interrupt);assert(add_calls==6&&registered==63&&atomic_load(&scanner.handlers)==63&&atomic_load(&scanner.isr_result)==ESP_ERR_INVALID_STATE);handlers[1](arguments[1]);assert(atomic_load(&scanner.irqs[1])==1);tap(70);
 setup(0);install_result=ESP_FAIL;cb_key_scanner_install(&scanner,pins,interrupt);assert(!add_calls&&!atomic_load(&scanner.handlers)&&cb_key_scanner_wait(&scanner,true,false,false,false)==10);tap(160);
 setup(0);add_failure=1;cb_key_scanner_install(&scanner,pins,interrupt);assert(add_calls==6&&atomic_load(&scanner.handlers)==61);tap(70);
 setup(0);type_failure=1;cb_key_scanner_install(&scanner,pins,interrupt);assert(add_calls==5&&atomic_load(&scanner.handlers)==61);type_failure=-1;tap(70);
 setup(0);cb_key_scanner_install(&scanner,pins,interrupt);wake_failure=1;step(0,10,true);assert(atomic_load(&scanner.arm_failures)==2&&cb_key_scanner_wait(&scanner,true,false,false,false)==10);wake_failure=-1;step(0,20,true);assert(atomic_load(&scanner.arm_failures)==2&&cb_key_scanner_wait(&scanner,true,false,false,false)==2000);assert(cb_key_scanner_wait(&scanner,false,false,false,false)==10&&cb_key_scanner_wait(&scanner,true,true,false,false)==10);
 setup(0);for(unsigned t=0;t<=170;t+=10){unsigned mask=(t==10||t==30||(t>=50&&t<110))?2:0;step(mask,t,true);}assert(queue_calls==1&&atomic_load(&scanner.events[1])==1);
 setup(2);for(unsigned t=0;t<CB_SIDE_LONG_MS+100;t+=10)step(2,t,true);assert(!queue_calls);for(unsigned t=1000;t<1100;t+=10)step(0,t,true);for(unsigned t=1100;t<1300;t+=10)step(t<1170?2:0,t,true);assert(queue_calls==1&&!held_calls);
 setup(0);for(unsigned t=0;t<CB_SIDE_LONG_MS+500;t+=10)step(t>=10?2:0,t,true);for(unsigned t=2000;t<2100;t+=10)step(0,t,true);assert(queue_calls==1&&held_calls==1&&atomic_load(&scanner.events[1])==1);
 setup(0);for(unsigned t=0;t<1100;t+=10)step(t>=10&&t<1000?3:0,t,true);assert(!queue_calls&&atomic_load(&scanner.suppressed[0])==1&&atomic_load(&scanner.suppressed[1])==1);
 setup(0);accepts=false;for(unsigned t=0;t<180;t+=10)step(t>=10&&t<80?2:0,t,true);assert(queue_calls==1&&atomic_load(&scanner.events[1])==1&&!atomic_load(&scanner.enqueued[1])&&atomic_load(&scanner.queue_failures[1])==1);
 setup(0);step(0,10,true);step(0,20,true);step(0,2000,false);step(0,5000,true);step(0,5040,true);assert(atomic_load(&scanner.max_awake_gap)==40);atomic_store(&scanner.irqs[1],UINT32_MAX);cb_key_scanner_irq(&scanner,1);assert(atomic_load(&scanner.irqs[1])==UINT32_MAX);
 setup(0);step(0,UINT32_MAX-5,true);step(0,5,true);assert(atomic_load(&scanner.max_awake_gap)==11);
 setup(0);cb_key_scanner_install(&scanner,pins,interrupt);for(unsigned t=0;t<=40;t+=10)step(2,t,true);assert(atomic_load(&scanner.raw)==2&&atomic_load(&scanner.stable)==2&&cb_key_scanner_wait(&scanner,true,false,false,false)==10);cJSON *report=cJSON_CreateObject();cb_key_scanner_status(&scanner,report);cJSON *diagnostic=cJSON_GetObjectItemCaseSensitive(report,"keyScanner");assert(cJSON_GetArraySize(diagnostic)==15&&cJSON_GetObjectItemCaseSensitive(diagnostic,"rawMask")->valuedouble==2&&cJSON_GetObjectItemCaseSensitive(diagnostic,"stableMask")->valuedouble==2);const char *arrays[]={"sideRawChanges","sideEvents","sideEnqueued","sideQueueFailures","sideSuppressed","sideIrqs"};for(unsigned i=0;i<6;i++){cJSON *a=cJSON_GetObjectItemCaseSensitive(diagnostic,arrays[i]);assert(cJSON_IsArray(a)&&cJSON_GetArraySize(a)==2);for(unsigned side=0;side<2;side++)assert(cJSON_IsNumber(cJSON_GetArrayItem(a,side))&&cJSON_GetArrayItem(a,side)->valuedouble>=0);}assert(!cJSON_GetObjectItemCaseSensitive(report,"text")&&!cJSON_GetObjectItemCaseSensitive(diagnostic,"history"));cJSON_Delete(report);
 setup(0);
 for(unsigned t=0;t<=140;t+=10)step(t>=20&&t<90?16u:0u,t,true);
 report=cJSON_CreateObject();cb_key_scanner_status(&scanner,report);
 diagnostic=cJSON_GetObjectItemCaseSensitive(report,"keyScanner");
 assert(cJSON_GetObjectItemCaseSensitive(diagnostic,"recPresses")->valueint==1);
 assert(cJSON_GetObjectItemCaseSensitive(diagnostic,"recReleases")->valueint==1);
 cJSON_Delete(report);
 for(unsigned side=0;side<2;side++){
  boot_held_healthy(side,false);boot_held_healthy(side,true);stale_unilateral(side);
  chord_then_healthy(side,false);chord_then_healthy(side,true);long_hold_then_healthy(side);short_chord_tail(side);
  for(unsigned gap=349;gap<=351;gap++)join_boundary(side,gap);
 }
 simultaneous_rec_action(false,4);simultaneous_rec_action(true,4);
 tap_source_survives_a_new_press();
 simultaneous_rec_action(false,3);simultaneous_rec_action(true,3);
 release_during_long_threshold(4);release_during_long_threshold(3);
 release_existing_action_over_rec(4);release_existing_action_over_rec(3);
 rec_precedes_side_release();repeated_input_after_full_queue();
 boot_held_action_and_latched_recording();overlapping_action_sources(4,3);overlapping_action_sources(3,4);
 puts("PASS production scanner: boot-held keys, 349/350/351ms join, raw release guard, overlapping REC/Action/page sources, fresh repress and full queue recovery");return 0;
}
