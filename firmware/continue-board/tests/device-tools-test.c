#include "app.h"
#include "device_tools.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nvs.h"
SemaphoreHandle_t cb_lock=(void *)1,cb_fs_lock=(void *)2;
atomic_bool cb_record_active,cb_rec_pressed,cb_audio_unsaved,cb_display_busy,cb_reconfiguring;
static uint64_t clock_ms;static uint32_t stored;static bool persist_fail,reader=true,sleeping,display_sleeping;
static unsigned turns,page=1,physical_turns;static char last_key[12];
static unsigned motion_cancels;
void cb_imu_cancel_gesture(void){motion_cancels++;}
bool cb_action_dictation_preparing_locked(void){return false;}
uint64_t cb_now(void){return clock_ms;}
bool cb_pm_standby(void){return sleeping;}
bool cb_pm_standby_pending(void){return sleeping;}
void cb_pm_activity(void){}
bool cb_display_is_standby_locked(void){return display_sleeping;}
bool cb_power_shutting_down(void){return false;}
bool cb_books_reading_text(void){return reader;}
unsigned cb_books_gesture_page(void){return reader&&cb_tools_shake_allowed_locked()?page:0;}
bool cb_books_gesture_turn(unsigned shown,int direction){
 if(shown!=cb_books_gesture_page())return false;
 turns++;strcpy(last_key,direction>0?"right":"left");return true;
}
bool cb_navigation_send(const char *key,bool held){(void)held;(void)key;physical_turns++;return true;}
bool cb_navigation_remote(const char *key,bool held){(void)key;(void)held;turns++;return true;}
int nvs_open(const char *name,int mode,nvs_handle_t *h){(void)mode;assert(!strcmp(name,"cb_tools"));*h=1;return ESP_OK;}
int nvs_get_u32(nvs_handle_t h,const char *key,uint32_t *v){(void)h;(void)key;*v=stored;return ESP_OK;}
int nvs_set_u32(nvs_handle_t h,const char *key,uint32_t v){(void)h;(void)key;if(persist_fail)return ESP_FAIL;stored=v;return ESP_OK;}
int nvs_commit(nvs_handle_t h){(void)h;return ESP_OK;}
void nvs_close(nvs_handle_t h){(void)h;}
#include "../main/device_tools.c"
#ifdef CB_BOARD_V3_NON_TOUCH
static cb_orientation_t glass_orientation;
static bool home_visible;
static unsigned home_refreshes,home_input_epoch=1,home_generation;
uint32_t cb_imu_home_input_epoch(void){return home_input_epoch;}
unsigned cb_display_input_generation_locked(void){return home_generation;}
bool cb_display_home_shake_ready_locked(void){return home_visible;}
bool cb_display_home_shuffle_locked(void){home_refreshes++;home_generation++;return true;}
cb_orientation_t cb_display_motion_orientation_locked(void){return glass_orientation;}
static cb_record_ui_t visible_dictation;
static bool waiting_for_dictation;
cb_record_ui_t cb_record_ui_snapshot_locked(void){return visible_dictation;}
bool cb_action_dictation_waiting_locked(const char *id){return waiting_for_dictation&&!strcmp(id,"dictation-fixture");}
#endif
static void config(const char *id,int lease,int ack,bool shake){cJSON *j=cJSON_CreateObject();cJSON_AddNumberToObject(j,"version",1);cJSON_AddBoolToObject(j,"shakeEnabled",shake);cJSON_AddStringToObject(j,"controllerSession",id);cJSON_AddNumberToObject(j,"leaseMs",lease);cJSON_AddNumberToObject(j,"ackSequence",ack);cb_tools_config(j);cJSON_Delete(j);}
static void motion_axes(double x,double z,double gyro){
 const double a[]={x,0,1+z},g[]={0,gyro,0};clock_ms+=20;cb_tools_motion(a,g);
}
static void motion(double x){motion_axes(x,0,0);}
static void quiet(unsigned samples){for(unsigned i=0;i<samples;i++)motion(0);}
static void shake(int direction){quiet(7);motion(direction*.8);motion(direction*-.8);quiet(3);}
#ifdef CB_BOARD_V3_NON_TOUCH
static void landscape_sample(double x,double y){
 const double a[]={x,y,0},g[]={0,0,0};
 clock_ms+=20;cb_tools_motion(a,g);
}
static void test_home_shake(void){
 const unsigned book_turns=turns;
 reader=false;home_visible=true;config("",0,0,false);
 clock_ms+=2000;
 assert(cb_tools_motion_polling());
 shake(1);assert(home_refreshes==1&&turns==book_turns);
 shake(-1);assert(home_refreshes==1);
 clock_ms+=2000;shake(-1);assert(home_refreshes==2&&turns==book_turns);
 clock_ms+=2000;quiet(7);motion(.8);home_input_epoch++;motion(-.8);quiet(3);
 assert(home_refreshes==2);
 quiet(7);motion(.8);home_generation++;motion(-.8);quiet(3);
 assert(home_refreshes==2);
 display_sleeping=true;assert(!cb_tools_motion_polling());shake(1);
 assert(home_refreshes==2);
 display_sleeping=false;cb_record_active=true;shake(1);cb_record_active=false;
 assert(home_refreshes==2);
 home_visible=false;assert(!cb_tools_motion_polling());
 config("",0,0,true);reader=true;
 puts("PASS V3 Home shake is independent of book settings, shares cooldown, and observes input, standby and capture gates");
}
static void test_landscape_turns(void){
 unsigned before=turns;
 glass_orientation=CB_ORIENTATION_LEFT;
 clock_ms+=2000;
 for(unsigned i=0;i<7;i++)landscape_sample(1,0);
 landscape_sample(1.8,0);landscape_sample(.2,0);
 for(unsigned i=0;i<7;i++)landscape_sample(1,0);
 assert(turns==before); /* Case X is vertical on this screen. */
 landscape_sample(1,.8);landscape_sample(1,-.8);
 for(unsigned i=0;i<3;i++)landscape_sample(1,0);
 assert(turns==before+1&&!strcmp(last_key,"right"));
 glass_orientation=CB_ORIENTATION_RIGHT;
 clock_ms+=2000;
 for(unsigned i=0;i<7;i++)landscape_sample(-1,0);
 landscape_sample(-1,.8);cb_tools_motion_reset();landscape_sample(-1,-.8);
 for(unsigned i=0;i<7;i++)landscape_sample(-1,0);
 assert(turns==before+1); /* An orientation action discarded the partial shake. */
 landscape_sample(-1,.8);landscape_sample(-1,-.8);
 for(unsigned i=0;i<3;i++)landscape_sample(-1,0);
 assert(turns==before+2&&!strcmp(last_key,"left"));
 glass_orientation=CB_ORIENTATION_PORTRAIT;
 puts("PASS V3 page shake follows the physical screen horizontal axis in both landscape directions");
}
#endif
static bool caret_live,caret_selected,caret_recording;
bool cb_dictation_lease_locked(void){return caret_live;}
unsigned cb_dictation_tool_locked(void){return caret_recording?CB_DICTATION_RECORDING:caret_selected?(caret_live?CB_DICTATION_READY:CB_DICTATION_PAUSED):0;}
bool cb_dictation_select_locked(void){return caret_selected=caret_live;}
void cb_dictation_exit_locked(void){caret_selected=false;}
static void render_tools(const char *out){
 uint8_t frame[CB_FRAME_BYTES+16];
 const unsigned views[]={CB_DICTATION_READY,CB_DICTATION_CONFIRM,CB_DICTATION_PAUSED,CB_DICTATION_RECORDING,
#ifdef CB_BOARD_V3_NON_TOUCH
   CB_DICTATION_TRANSCRIBING,
#endif
 };
 for(unsigned i=0;i<sizeof(views)/sizeof(*views);i++){
  const unsigned view=views[i];
  memset(frame,0xff,sizeof(frame));cb_tools_frame(frame,view);
  for(unsigned i=0;i<680*66;i++)assert(frame[i]==0xff);
  for(unsigned i=CB_FRAME_BYTES;i<sizeof(frame);i++)assert(frame[i]==0xff);
  bool ink=false;for(unsigned i=680*66;i<CB_FRAME_BYTES;i++)if(frame[i]!=0xff)ink=true;assert(ink);
  if(out){char path[1024];int size=snprintf(path,sizeof(path),"%s/tools-%u.pbm",out,view);assert(size>0&&(size_t)size<sizeof(path));FILE *f=fopen(path,"wb");assert(f);assert(fputs("P4\n528 792\n",f)>=0);for(unsigned i=0;i<CB_FRAME_BYTES;i++)assert(fputc(frame[i]^0xff,f)!=EOF);assert(!fclose(f));}
 }
 memset(frame,0xff,sizeof(frame));cb_tools_frame(frame,1+sizeof(cb_tools_footer)/sizeof(*cb_tools_footer));
 for(unsigned i=0;i<sizeof(frame);i++)assert(frame[i]==0xff);
}
int main(int argc,char **argv){
 render_tools(argc>1?argv[1]:NULL);
 assert(!cb_tools_knock_enabled()&&!cb_tools_knock_allowed_locked());
 cb_tools_cloud_knock(true);assert(cb_tools_knock_allowed_locked()&&motion_cancels==1);
 const char *id="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",*next="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
 cb_tools_init();config(id,5000,0,false);assert(cb_tools_key("right",false));assert(cb_tools_key("action",false));assert(sequence==2&&count==2);assert(!cb_tools_key("record",false));assert(!cb_tools_key("power",false));
 assert(!cb_tools_knock_allowed_locked());
 cb_tools_cloud_knock(false);assert(!cb_tools_knock_enabled()&&motion_cancels==2);
 config(id,5000,1,false);assert(count==1&&events[0].sequence==2);config(id,5000,99,false);assert(count==1);
 assert(cb_tools_key("back",true));config(id,5000,2,false);assert(!cb_tools_key("action",false));
 config(next,5000,0,false);assert(cb_tools_key("left",false));clock_ms+=5001;assert(!cb_tools_key("left",false));config(next,5000,0,false);assert(!cb_tools_key("left",false));
 config("",0,0,true);assert(stored==1);shake(1);assert(turns==1&&!strcmp(last_key,"right"));page++;shake(1);assert(turns==1);
 clock_ms+=2000;shake(-1);assert(turns==2&&!strcmp(last_key,"left"));
 for(unsigned gate=0;gate<8;gate++){
  clock_ms+=2000;reader=gate!=0;sleeping=gate==1;cb_record_active=gate==2;cb_display_busy=gate==3;
  cb_audio_unsaved=gate==4;display_sleeping=gate==5;cb_reconfiguring=gate==6;cb_rec_pressed=gate==7;
  shake(1);assert(turns==2);reader=true;
  display_sleeping=sleeping=cb_record_active=cb_display_busy=cb_audio_unsaved=cb_reconfiguring=cb_rec_pressed=false;
 }
 clock_ms+=2000;for(unsigned i=0;i<20;i++)motion(i%2?.08:-.08);assert(turns==2);
 quiet(7);motion_axes(.8,.6,0);motion(-.8);quiet(3);assert(turns==2);
 quiet(7);motion_axes(.8,0,150);motion(-.8);quiet(3);assert(turns==2);
 quiet(7);motion(.8);clock_ms+=200;motion(-.8);quiet(3);assert(turns==2);
 quiet(7);motion(.8);page++;motion(-.8);quiet(3);assert(turns==2);
 quiet(7);motion(.8);config("",0,0,false);config("",0,0,true);motion(-.8);quiet(3);assert(turns==2);
 quiet(7);motion(.8);motion(-.8);motion(0);motion(.5);quiet(2);assert(turns==2);
 assert(!physical_turns);
#ifdef CB_BOARD_V3_NON_TOUCH
 test_landscape_turns();
 test_home_shake();
#endif
 persist_fail=true;config("",0,0,false);assert(shake_enabled);persist_fail=false;config("",0,0,false);assert(!shake_enabled);
 const char *capture="cccccccccccccccccccccccccccccccc";
 config(capture,5000,0,false);assert(cb_tools_key("left",false));
 cb_record_active=true;
 for(unsigned i=0;i<10;i++){clock_ms+=1000;config(capture,5000,1,true);assert(active_locked()&&!strcmp(session,capture));assert(count==0&&!shake_enabled&&stored==0);}
 cb_record_active=false;config(capture,5000,1,true);assert(shake_enabled&&stored==1);assert(cb_tools_key("action",false));
 config("",0,0,true);
 cJSON *remote=cJSON_Parse("{\"version\":2,\"shakeEnabled\":true,\"controllerSession\":\"\",\"leaseMs\":0,\"ackSequence\":0,\"navigation\":{\"operationId\":\"dddddddddddddddddddddddddddddddd\",\"key\":\"right\",\"held\":false}}");
 unsigned before=turns;cb_tools_config(remote);assert(turns==before+1&&!strcmp(nav_status,"queued"));cb_tools_config(remote);assert(turns==before+1);
 cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(remote,"navigation"),"operationId",cJSON_CreateString("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"));cb_record_active=true;cb_tools_config(remote);assert(turns==before+1&&!strcmp(nav_status,"busy"));cb_record_active=false;cb_tools_config(remote);assert(turns==before+1);cJSON_Delete(remote);
 config("",0,0,false);
 cb_tools_chord_init(false,false,clock_ms);
 assert(!cb_tools_chord(false,false,clock_ms));assert(cb_tools_chord(true,true,clock_ms)==3);
 assert(cb_tools_chord(true,true,clock_ms+801)==3);assert(cb_tools_view()==8);assert(cb_tools_chord(false,false,clock_ms+850)==3);
 assert(cb_tools_key("action",false));assert(dictation_request==1);assert(!cb_tools_key("action",false));
 cb_tools_exit();assert(!cb_tools_controller_active());
 caret_live=true;clock_ms+=10000;cb_tools_chord(true,true,clock_ms);cb_tools_chord(true,true,clock_ms+801);
 assert(cb_tools_view()==CB_DICTATION_CONFIRM);cb_tools_chord(false,false,clock_ms+850);
 assert(cb_tools_key("action",false)&&cb_tools_view()==CB_DICTATION_READY&&dictation_request==1);
 caret_live=false;assert(cb_tools_view()==CB_DICTATION_PAUSED);
 assert(cb_tools_key("back",false)&&!cb_tools_view());
 caret_live=true;clock_ms+=1000;cb_tools_chord(true,true,clock_ms);cb_tools_chord(true,true,clock_ms+801);cb_tools_chord(false,false,clock_ms+850);
 assert(cb_tools_view()==CB_DICTATION_CONFIRM);caret_recording=true;assert(cb_tools_view()==CB_DICTATION_RECORDING);
 cb_tools_dictation_started_locked();caret_recording=false;assert(!cb_tools_view()&&!cb_tools_key("action",false));
#ifdef CB_BOARD_V3_NON_TOUCH
 visible_dictation=(cb_record_ui_t){.follow=true,.focused=true,.id="dictation-fixture"};
 waiting_for_dictation=true;
 assert(cb_tools_view()==CB_DICTATION_TRANSCRIBING);
 caret_recording=true;assert(cb_tools_view()==CB_DICTATION_RECORDING);caret_recording=false;
 visible_dictation.focused=false;assert(!cb_tools_view());visible_dictation.focused=true;
 visible_dictation.follow=false;assert(!cb_tools_view());visible_dictation.follow=true;
 visible_dictation.failure=1;assert(!cb_tools_view());visible_dictation.failure=0;
 waiting_for_dictation=false;assert(!cb_tools_view());
 puts("PASS V3 listening and closed-microphone dictation footers use their own scoped view states");
#endif
 // A boot-held side never owns the other side. After a real chord, ownership
 // remains with only the old participating press, including each release.
 for(unsigned old=0;old<2;old++){
  bool left=old==0,right=old==1;clock_ms+=10000;cb_tools_exit();cb_tools_chord_init(left,right,clock_ms);
  assert(!cb_tools_chord(true,true,clock_ms+50));assert(!cb_tools_chord(left,right,clock_ms+150));assert(!cb_tools_view());
  assert(!cb_tools_chord(false,false,clock_ms+200));assert(cb_tools_chord(true,true,clock_ms+250)==3);
  assert(cb_tools_chord(left,right,clock_ms+350)==3);
  assert(cb_tools_chord(left,right,clock_ms+400)==(1u<<old));
  assert(cb_tools_chord(true,true,clock_ms+450)==(1u<<old));
  assert(cb_tools_chord(left,right,clock_ms+550)==(1u<<old));assert(!cb_tools_view());
  assert(cb_tools_chord(false,false,clock_ms+600)==(1u<<old));assert(!cb_tools_chord(false,false,clock_ms+650));
 }

 puts("PASS device tools: ordered ACK, physical cancel, lease expiry, REC/power untouched, capture lease renewal without NVS, persistence failure, directional shake/cooldown/reading gates");
 puts("PASS production dictation footer frames: ready/confirm/paused/hands-free recording, bounded writes and optional native frame export");
 puts("PASS successful double dictation supersedes old chord confirmation without leaving a stale confirm/request after stop");
 puts("PASS side chord masks: real boot-held levels, per-side owned release, healthy repress and fresh rearm without synthetic navigation");
}
