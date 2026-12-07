#include "device_tools.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "display_orientation.h"
#endif
#include "action_dictation.h"
#include "record_ui.h"
#include "books.h"
#include "imu.h"
#include "power_idle.h"
#include "power_control.h"
#include "shake_gesture.h"
#include "home_dashboard.h"
#include "local_spark_view.h"
#include "nvs.h"
#include <tools-ui.generated.h>
#include "bitmap_rle.h"
#include <string.h>
#include <ctype.h>
static bool shake_enabled;
static atomic_bool knock_enabled;
static char session[33],revoked[33];
static uint64_t expires;
static unsigned sequence,count,dictation_request,mode_view=1;
static uint64_t confirm_until,request_until;
static bool confirm_dictation;
static struct {unsigned sequence;const char *key;} events[8];
static cb_shake_t gesture;
static unsigned gesture_page,shake_generation,gesture_generation;
static char nav_ids[8][33];static unsigned nav_next;static char nav_last[33];static const char *nav_status="busy";
static bool active_locked(void){return session[0]&&cb_now()<expires;}
static void revoke_locked(void){strcpy(revoked,session);session[0]=0;expires=0;count=0;}
static void shake_preference_locked(bool enabled){
 if(shake_enabled!=enabled){shake_enabled=enabled;shake_generation++;}
}
void cb_tools_cloud_shake(bool enabled){xSemaphoreTake(cb_lock,portMAX_DELAY);shake_preference_locked(enabled);xSemaphoreGive(cb_lock);}
void cb_tools_cloud_knock(bool enabled){
 atomic_store(&knock_enabled,enabled);cb_imu_cancel_gesture();
}
bool cb_tools_knock_enabled(void){return atomic_load(&knock_enabled);}
bool cb_tools_knock_allowed_locked(void){
 const uint64_t now=cb_now();
 return cb_tools_knock_enabled()&&!active_locked()&&now>=confirm_until&&now>=request_until&&
        !cb_dictation_tool_locked()&&!cb_action_dictation_preparing_locked();
}
void cb_tools_init(void){nvs_handle_t h;uint32_t v=0;if(nvs_open("cb_tools",NVS_READONLY,&h)==ESP_OK){if(nvs_get_u32(h,"shake",&v)==ESP_OK)shake_enabled=v==1;nvs_close(h);}}
void cb_tools_config(const cJSON *j){
 const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,"version"),*s=cJSON_GetObjectItemCaseSensitive(j,"shakeEnabled"),*l=cJSON_GetObjectItemCaseSensitive(j,"leaseMs"),*a=cJSON_GetObjectItemCaseSensitive(j,"ackSequence");
 const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"controllerSession"));
 if(!cJSON_IsNumber(v)||(v->valuedouble!=1&&v->valuedouble!=2&&v->valuedouble!=3)||!cJSON_IsBool(s)||!id||strlen(id)>32||!cJSON_IsNumber(l)||l->valuedouble<0||l->valuedouble>5000||l->valuedouble!=l->valueint||!cJSON_IsNumber(a)||a->valuedouble<0||a->valuedouble>UINT32_MAX||a->valuedouble!=(double)(unsigned)a->valuedouble)return;
 if(id[0]){if(strlen(id)!=32)return;for(unsigned i=0;i<32;i++)if(!isxdigit((unsigned char)id[i]))return;}
 /* Capture must not write NVS, but its in-memory controller lease and ACKs
  * still need renewing. The host retries any deferred preference. */
 if(cb_power_shutting_down())return;
 bool wanted=cJSON_IsTrue(s);xSemaphoreTake(cb_lock,portMAX_DELAY);bool changed=wanted!=shake_enabled;xSemaphoreGive(cb_lock);
 bool saved=!changed;
 if(changed&&!cb_record_active&&xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
  if(!cb_record_active){
   nvs_handle_t h;if(nvs_open("cb_tools",NVS_READWRITE,&h)==ESP_OK){saved=nvs_set_u32(h,"shake",wanted?1:0)==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);}
  }
  xSemaphoreGive(cb_fs_lock);
 }
 xSemaphoreTake(cb_lock,portMAX_DELAY);if(saved)shake_preference_locked(wanted);
 if(session[0]&&!active_locked())revoke_locked();
 if(!id[0]||!l->valueint){if(session[0])revoke_locked();}
 else if(strcmp(id,revoked)){
  if(strcmp(session,id)){strcpy(session,id);sequence=0;count=0;shake_generation++;}
  expires=cb_now()+(unsigned)l->valueint;request_until=0;
  unsigned ack=(unsigned)a->valuedouble;if(ack<=sequence){unsigned drop=0;while(drop<count&&events[drop].sequence<=ack)drop++;memmove(events,events+drop,(count-drop)*sizeof(events[0]));count-=drop;}
 }
 if(v->valuedouble==3){
  const char *mode=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"controllerMode"));
  const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"inputState"));
  mode_view=mode&&!strcmp(mode,"dictation")?3:mode&&!strcmp(mode,"text")?2:1;
  if(mode_view==3&&state){if(!strcmp(state,"listening"))mode_view=4;else if(!strcmp(state,"transcribing"))mode_view=5;else if(!strcmp(state,"inserted"))mode_view=6;else if(!strcmp(state,"blocked"))mode_view=7;}
 }
 xSemaphoreGive(cb_lock);
 if(v->valuedouble>=2){
  const cJSON *n=cJSON_GetObjectItemCaseSensitive(j,"navigation"),*held=cJSON_GetObjectItemCaseSensitive(n,"held");
  const char *op=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(n,"operationId")),*key=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(n,"key")),*canonical=NULL;
  if(!op||strlen(op)!=32||!key||!cJSON_IsBool(held))return;
  for(unsigned i=0;i<32;i++)if(!isxdigit((unsigned char)op[i]))return;
  const char *keys[]={"left","right","action","back","home"};for(unsigned i=0;i<5;i++)if(!strcmp(key,keys[i]))canonical=i==4?"power":keys[i];
  if(!canonical||(cJSON_IsTrue(held)&&strcmp(key,"left")&&strcmp(key,"right")))return;
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  for(unsigned i=0;i<8;i++)if(!strcmp(nav_ids[i],op)){xSemaphoreGive(cb_lock);return;}
  strcpy(nav_ids[nav_next++%8],op);strcpy(nav_last,op);
  bool allowed=!cb_record_active&&!cb_audio_unsaved&&!active_locked();
  xSemaphoreGive(cb_lock);
  bool queued=allowed&&cb_navigation_remote(canonical,cJSON_IsTrue(held));
  xSemaphoreTake(cb_lock,portMAX_DELAY);nav_status=queued?"queued":"busy";xSemaphoreGive(cb_lock);
 }
}
bool cb_tools_key(const char *key,bool held){
 const char *canonical=NULL;const char *keys[]={"left","right","action","back"};for(unsigned i=0;i<4;i++)if(!strcmp(key,keys[i]))canonical=keys[i];if(!canonical)return false;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(confirm_until&&cb_now()<confirm_until){
  if(!held&&!strcmp(key,"action")){if(confirm_dictation){(void)cb_dictation_select_locked();}else{if(dictation_request<UINT32_MAX)dictation_request++;request_until=cb_now()+8000;}confirm_until=0;}
  else if(!strcmp(key,"back"))confirm_until=0;
  xSemaphoreGive(cb_lock);return true;
 }
 if(cb_dictation_tool_locked()){
  if(!strcmp(key,"back"))cb_dictation_exit_locked();
  xSemaphoreGive(cb_lock);return true;
 }
 if(!active_locked()){if(session[0])revoke_locked();xSemaphoreGive(cb_lock);return false;}
 if(held){if(!strcmp(key,"back"))revoke_locked();}
 else if(count==8||sequence==UINT32_MAX)revoke_locked();
 else{events[count].sequence=++sequence;events[count++].key=canonical;}
 xSemaphoreGive(cb_lock);return true;
}
void cb_tools_status(cJSON *out){
 cJSON *j=cJSON_AddObjectToObject(out,"deviceTools"),*list=cJSON_AddArrayToObject(j,"events");
 xSemaphoreTake(cb_lock,portMAX_DELAY);if(session[0]&&!active_locked())revoke_locked();
 cJSON_AddNumberToObject(j,"version",3);cJSON_AddNumberToObject(j,"dictationRequest",dictation_request);
 if(nav_last[0]){cJSON *n=cJSON_AddObjectToObject(j,"navigation");cJSON_AddStringToObject(n,"operationId",nav_last);cJSON_AddStringToObject(n,"status",nav_status);}cJSON_AddBoolToObject(j,"shakeEnabled",shake_enabled);cJSON_AddStringToObject(j,"controllerSession",session);cJSON_AddNumberToObject(j,"sequence",sequence);
 for(unsigned i=0;i<count;i++){cJSON *e=cJSON_CreateObject();cJSON_AddNumberToObject(e,"sequence",events[i].sequence);cJSON_AddStringToObject(e,"key",events[i].key);cJSON_AddItemToArray(list,e);}xSemaphoreGive(cb_lock);
}
static bool shake_idle_locked(void){
 return !active_locked()&&!cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&
        !cb_display_busy&&!cb_reconfiguring&&!cb_pm_standby_pending()&&!cb_display_is_standby_locked()&&
        !cb_power_shutting_down();
}
bool cb_tools_shake_allowed_locked(void){return shake_enabled&&shake_idle_locked();}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool home_shake_allowed_locked(void){
 const uint64_t now=cb_now();
 return shake_idle_locked()&&now>=confirm_until&&now>=request_until&&
        !cb_dictation_tool_locked()&&!cb_action_dictation_preparing_locked()&&
        cb_display_home_shake_ready_locked();
}
#endif
bool cb_tools_motion_polling(void){
 if(cb_pm_standby_pending())return false;
 const bool reading=cb_books_reading_text();
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool enabled=reading&&shake_enabled&&!active_locked()&&!cb_display_is_standby_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
 if(!reading)enabled=cb_imu_home_input_epoch()&&home_shake_allowed_locked();
#endif
 xSemaphoreGive(cb_lock);
 return enabled;
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_tools_motion_reset(void){cb_shake_reset(&gesture);}
#endif
void cb_tools_motion(const double a[3],const double g[3]){
 const unsigned shown=cb_books_gesture_page();
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 const unsigned generation=shake_generation;
#ifdef CB_BOARD_V3_NON_TOUCH
 const cb_orientation_t orientation=cb_display_motion_orientation_locked();
 const uint32_t input_epoch=cb_imu_home_input_epoch();
 const bool home=!shown&&input_epoch&&home_shake_allowed_locked();
 const unsigned home_generation=home?cb_display_input_generation_locked():0;
#endif
 xSemaphoreGive(cb_lock);
 if(shown!=gesture_page||generation!=gesture_generation)cb_shake_reset(&gesture);
 gesture_page=shown;gesture_generation=generation;
#ifdef CB_BOARD_V3_NON_TOUCH
 static bool last_home;
 static uint32_t last_input_epoch;
 static unsigned last_home_generation;
 if(home!=last_home||(home&&(input_epoch!=last_input_epoch||home_generation!=last_home_generation)))
  cb_shake_reset(&gesture);
 last_home=home;last_input_epoch=input_epoch;last_home_generation=home_generation;
 if(!shown&&!home)return;
 static cb_orientation_t last_orientation;
 if(last_orientation!=orientation){cb_shake_reset(&gesture);last_orientation=orientation;}
 double screen_accel[3],screen_gyro[3];
 cb_orientation_motion_vector(orientation,a,screen_accel);
 cb_orientation_motion_vector(orientation,g,screen_gyro);
 a=screen_accel;g=screen_gyro;
#else
 if(!shown)return;
#endif
 const int direction=cb_shake_sample(&gesture,a,g,cb_now());
 if(!direction)return;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(home){
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  const bool applied=input_epoch==cb_imu_home_input_epoch()&&home_generation==cb_display_input_generation_locked()&&
      home_shake_allowed_locked()&&cb_display_home_shuffle_locked();
  xSemaphoreGive(cb_lock);
  if(applied)cb_pm_activity();
  return;
 }
#endif
 if(cb_books_gesture_turn(shown,direction))cb_pm_activity();
}

bool cb_tools_controller_active(void){xSemaphoreTake(cb_lock,portMAX_DELAY);bool active=active_locked();xSemaphoreGive(cb_lock);return active;}

void cb_tools_exit(void){xSemaphoreTake(cb_lock,portMAX_DELAY);revoke_locked();cb_dictation_exit_locked();confirm_until=0;request_until=0;xSemaphoreGive(cb_lock);}
void cb_tools_dictation_started_locked(void){confirm_until=request_until=0;}
unsigned cb_tools_view(void){xSemaphoreTake(cb_lock,portMAX_DELAY);unsigned v=cb_dictation_tool_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
 if(!v){
  cb_record_ui_t ui=cb_record_ui_snapshot_locked();
  if(ui.follow&&ui.focused&&!ui.failure&&cb_action_dictation_waiting_locked(ui.id))v=CB_DICTATION_TRANSCRIBING;
 }
#endif
 if(v!=CB_DICTATION_RECORDING&&confirm_until>cb_now())v=confirm_dictation?CB_DICTATION_CONFIRM:8;
 else if(!v)v=active_locked()?mode_view:request_until>cb_now()?9:0;
 xSemaphoreGive(cb_lock);return v;}
void cb_tools_frame(uint8_t *frame,unsigned view){
#ifdef CB_BOARD_V3_NON_TOUCH
 enum { V3_RECORDING_FOOTER=15 };
 if(view==CB_DICTATION_RECORDING)view=V3_RECORDING_FOOTER;
#endif
 if(view>0&&view<=sizeof(cb_tools_footer)/sizeof(*cb_tools_footer))
  (void)cb_bitmap_rle(frame+680*66,112*66,cb_tools_footer[view-1].data,cb_tools_footer[view-1].size);
}
static struct {bool initialized,pressed[2],armed[2],fresh[2],engaged,fired;unsigned owned;uint64_t down[2],since;} side_chord;
void cb_tools_chord_init(bool left,bool right,uint64_t now){
 memset(&side_chord,0,sizeof(side_chord));side_chord.initialized=true;
 const bool pressed[]={left,right};for(unsigned i=0;i<2;i++){side_chord.pressed[i]=pressed[i];side_chord.armed[i]=!pressed[i];side_chord.down[i]=now;}
}
unsigned cb_tools_chord(bool left,bool right,uint64_t now){
 if(!side_chord.initialized){cb_tools_chord_init(left,right,now);return 0;}
 const bool pressed[]={left,right};unsigned released=0;
 for(unsigned i=0;i<2;i++)if(pressed[i]!=side_chord.pressed[i]){
  side_chord.pressed[i]=pressed[i];
  if(pressed[i]){side_chord.down[i]=now;side_chord.fresh[i]=side_chord.armed[i];side_chord.armed[i]=false;}
  else{released|=1u<<i;side_chord.armed[i]=true;side_chord.fresh[i]=false;}
 }
 bool both=left&&right;
 if(side_chord.engaged&&(!both||cb_record_active||now-side_chord.since>=5000)){
  side_chord.engaged=side_chord.fired=false;side_chord.fresh[0]=side_chord.fresh[1]=false;
 }
 if(cb_record_active)side_chord.fresh[0]=side_chord.fresh[1]=false;
 uint64_t gap=side_chord.down[0]>side_chord.down[1]?side_chord.down[0]-side_chord.down[1]:side_chord.down[1]-side_chord.down[0];
 if(!side_chord.engaged&&both&&!cb_record_active&&side_chord.fresh[0]&&side_chord.fresh[1]&&gap<=350){
  side_chord.engaged=true;side_chord.fired=false;side_chord.since=now;side_chord.owned=3;
  side_chord.fresh[0]=side_chord.fresh[1]=false;
 }
 if(side_chord.engaged&&!side_chord.fired&&now-side_chord.since>=800){
  side_chord.fired=true;xSemaphoreTake(cb_lock,portMAX_DELAY);if(cb_dictation_tool_locked())cb_dictation_exit_locked();
  else if(!active_locked()){confirm_dictation=cb_dictation_lease_locked();confirm_until=now+8000;}
  else revoke_locked();
  xSemaphoreGive(cb_lock);
 }
 /* Keep a released participant's SHORT suppressed in this scan. Remaining
    ownership belongs to its old press only; new healthy-side presses pass. */
 unsigned consumed=side_chord.owned;side_chord.owned&=~released;return consumed;
}
