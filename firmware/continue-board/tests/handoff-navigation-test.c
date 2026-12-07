/* Production dispatch + panel + recording UI, with an injected HTTP peer.
 * No RF, account, timer, filesystem or actual terminal is operated here. */
#define CB_TEST_LOCKS 1
#include "../main/device_panel.c"
#include "../main/navigation.c"
#include "../main/record_ui.c"
#include "../main/action_gesture.h"
#include "../../../bringup/main/key_state.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "uc8279_driver.h"
#include "nvs.h"
#endif
#include <assert.h>
#include <setjmp.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
SemaphoreHandle_t cb_lock=(void *)1,cb_fs_lock=(void *)2,cb_hw_lock=(void *)3;
atomic_bool cb_record_active,cb_record_stop,cb_home_after_record,cb_audio_unsaved,cb_reconfiguring,cb_display_busy,cb_rec_pressed,cb_wifi_ready;
atomic_bool cb_record_discard;
atomic_bool cb_storage_ready;
atomic_uint cb_pending;
cb_page_t cb_displayed;cb_bundle_t cb_bundle;
bool cb_display_valid,cb_display_context_valid,cb_time_known;uint64_t cb_unix_ms,cb_sync_ms;
int cb_selected,cb_display_requested=-1;
char cb_hardware_id[33]="001122334455",cb_display_revision[CB_REVISION],cb_notice[40];
static uint64_t now=1000;static unsigned locked,requests,preparations,sends,identity,phone_begins,settings_writes,bookshelf_opens;
static uint8_t *test_source_pixels;
bool cb_display_copy_handoff_locked(uint8_t *out,const cb_page_t *source,const char *rev){
 assert(locked&&source&&rev);if(!test_source_pixels)return false;
 memcpy(out,test_source_pixels,CB_FRAME_BYTES);return true;
}
static bool settings_pause,settings_local,settings_persist,settings_readback_error;
static bool settings_saved_pause,settings_saved_local,settings_fault;
static int http_status=200;static unsigned target_count=2;static bool omit_frame,foreign_note,real_codec;
static const char *result_state="delivered",*result_location;
static unsigned list_posts,confirm_posts,result_reads;
static bool test_waking,test_home_shown,test_shutting_down;
static int test_home_focus=-1;
static void (*worker_fn)(void *),(*during_request)(void);
static jmp_buf stopped;static bool running;static unsigned worker_ticks;
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){(void)ticks;assert(h==cb_lock&&!locked);locked=1;return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){assert(h==cb_lock&&locked);locked=0;}
uint64_t cb_now(void){return now;}
void cb_id(char out[33]){snprintf(out,33,"%032u",++identity);}
#ifdef CB_BOARD_V3_NON_TOUCH
static int home_remap=-1;
static bool test_home_dashboard,test_home_choice_available,test_home_book_available;
static cb_home_choice_t test_home_choice;
static int test_home_move_direction;
static unsigned test_home_move_count,test_home_book_count,test_home_reset_count;
#endif
void cb_pm_activity(void){
#ifdef CB_BOARD_V3_NON_TOUCH
 if(home_remap>=0){cb_selected=cb_display_requested=home_remap;home_remap=-1;}
#endif
}
bool cb_pm_idle(void){return false;}
bool cb_display_activity(void){bool value=test_waking;test_waking=false;return value;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_key_activity(void){return cb_display_activity();}
bool cb_display_top_key_activity(void){return cb_display_activity();}
bool cb_display_update_back_locked(void){assert(locked);return false;}
bool cb_display_home_navigation_locked(void){
 assert(locked);
 return test_home_shown&&(cb_display_requested==-1||cb_display_requested==CB_BUILTIN_HOME||
    (cb_display_requested>=0&&(unsigned)cb_display_requested<cb_bundle.count&&
     cb_bundle.pages[cb_display_requested].page==CB_HOME));
}
bool cb_display_default_home_navigation_locked(void){return cb_display_home_navigation_locked();}
bool cb_display_retained_home_locked(void){return false;}
bool cb_display_home_move_locked(int direction){
 assert(locked);if(!test_home_dashboard)return false;
 test_home_move_direction=direction;test_home_move_count++;
 cb_display_requested=cb_selected;return true;
}
bool cb_display_home_choice_locked(cb_home_choice_t *result){
 assert(locked);if(!test_home_dashboard||!test_home_choice_available)return false;
 *result=test_home_choice;return true;
}
void cb_display_home_reset_locked(void){assert(locked);test_home_reset_count++;test_home_choice_available=false;}
static unsigned navigation_wakes,network_wakes;
void cb_display_notify(void){assert(!locked);navigation_wakes++;}
void cb_network_wake(void){assert(!locked);network_wakes++;}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool test_kanshan_shown,test_kanshan_retained;
static unsigned kanshan_requests;
static char kanshan_thread[CB_ID];
bool cb_display_kanshan_shown_locked(void){assert(locked);return test_kanshan_shown&&cb_display_requested==-1;}
bool cb_display_kanshan_retained_locked(void){assert(locked);return test_kanshan_retained;}
void cb_network_kanshan_open_locked(const char *thread){
 assert(locked);strcpy(kanshan_thread,thread);kanshan_requests++;
}
static unsigned reading_level;
unsigned cb_ambient_reading_level(void){return reading_level;}
void cb_ambient_set_reading(unsigned level){reading_level=level;}
bool cb_display_explore_shown_locked(void){return false;}
int nvs_open(const char *name,int mode,nvs_handle_t *handle){
 (void)name;(void)mode;(void)handle;return ESP_FAIL;
}
int nvs_get_blob(nvs_handle_t handle,const char *key,void *value,size_t *length){
 (void)handle;(void)key;(void)value;(void)length;return ESP_ERR_NVS_NOT_FOUND;
}
int nvs_set_blob(nvs_handle_t handle,const char *key,const void *value,size_t length){
 (void)handle;(void)key;(void)value;(void)length;return ESP_FAIL;
}
int nvs_commit(nvs_handle_t handle){(void)handle;return ESP_FAIL;}
void nvs_close(nvs_handle_t handle){(void)handle;}
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned oc_list_wakes;
void cb_network_oc_list_changed(void){assert(locked);oc_list_wakes++;}
#endif

/* Exercise the production window and both RAM banks with the real menu rasters. */
typedef struct {
 uint8_t command;
 unsigned new_bytes,old_bytes,activations;
 bool busy_asserted;
} settings_panel_t;
static bool settings_panel_write(void *context,bool data,const uint8_t *payload,size_t length){
 settings_panel_t *panel=context;
 if(!data){
  assert(length==1);
  panel->command=payload[0];
  if(panel->command==0x12){panel->activations++;panel->busy_asserted=true;}
 }else if(panel->command==0x13)panel->new_bytes+=(unsigned)length;
 else if(panel->command==0x10)panel->old_bytes+=(unsigned)length;
 return true;
}
static bool settings_panel_reset(void *context,bool high){(void)context;(void)high;assert(false);return false;}
static int settings_panel_busy(void *context){
 settings_panel_t *panel=context;
 if(panel->busy_asserted){panel->busy_asserted=false;return 0;}
 return 1;
}
static uint64_t settings_panel_now(void *context){(void)context;return now;}
static void settings_panel_delay(void *context,unsigned ms){(void)context;now+=ms;}
static void settings_cursor_delta(const uint8_t *before,const uint8_t *after,unsigned from,unsigned to,
                                  unsigned expected_payload){
 const unsigned marker_first=171,row_spacing=44,marker_height=24;
 const unsigned from_y=marker_first+from*row_spacing,to_y=marker_first+to*row_spacing;
 for(unsigned y=0;y<UC8279_HEIGHT;y++){
  const bool old_marker=from_y<=y&&y<from_y+marker_height;
  const bool new_marker=to_y<=y&&y<to_y+marker_height;
  for(unsigned x=0;x<UC8279_STRIDE;x++){
   const unsigned at=y*UC8279_STRIDE+x;
   if(x==3&&(old_marker||new_marker)){
    assert(before[at]==(old_marker?0xf0:0xff));
    assert(after[at]==(new_marker?0xf0:0xff));
   }else assert(before[at]==after[at]);
  }
 }
 /* The native V3 x-mirror preserves window dimensions and byte alignment. */
 static uint8_t driver_baseline[UC8279_FRAME_BYTES];
 memcpy(driver_baseline,before,sizeof(driver_baseline));
 settings_panel_t panel={0};
 uc8279_driver_t driver;
 uc8279_construct(&driver,(uc8279_io_t){.context=&panel,.write=settings_panel_write,
    .reset=settings_panel_reset,.busy=settings_panel_busy,.now_ms=settings_panel_now,
    .delay_ms=settings_panel_delay},driver_baseline);
 driver.initialized=driver.baseline_valid=driver.continuous_session=true;
 driver.pixel_change_threshold=driver.partial_window_updates=driver.power_off_after_update=true;
 assert(uc8279_plan(&driver,after,UC8279_FRAME_BYTES).changed_bytes==48);
 assert(uc8279_display(&driver,after,UC8279_FRAME_BYTES)==UC8279_DU);
 assert(driver.timings.frame_write_bytes==expected_payload&&panel.activations==1);
 assert(panel.new_bytes==expected_payload/2&&panel.old_bytes==expected_payload/2);
 assert(!memcmp(driver_baseline,after,sizeof(driver_baseline)));
}
#endif
bool cb_display_home_shown_locked(void){return test_home_shown&&!cb_display_busy&&cb_display_requested==-1;}
bool cb_display_home_capture_locked(void){return test_home_shown;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_display_sparks_capture_locked(void){return false;}
#endif
static unsigned diagnostic_actions;
void cb_diagnostics_action_locked(cb_diag_row_t action){assert(locked&&action==CB_DIAG_LIGHT);diagnostic_actions++;}
void cb_diagnostics_view_locked(cb_diag_storage_t *storage,cb_diag_light_t *light,cb_diag_result_t *result){
 assert(locked);*storage=(cb_diag_storage_t){"ready","ready",1048576,12582912};
 *light=(cb_diag_light_t){.color=0xff0000,.brightness=25};*result=CB_DIAG_NONE;
}
static double diagnostic_accel;
void cb_imu_view_locked(cb_imu_view_t *view){
 assert(locked);*view=(cb_imu_view_t){.state="ready",.ready=true,.accel={diagnostic_accel}};
}
int cb_display_local_home_focus_locked(int direction){(void)direction;return test_home_focus;}
bool cb_display_oc_shown_locked(void){return cb_display_valid&&cb_displayed.page==CB_OC;}
bool cb_power_shutting_down(void){return test_shutting_down;}
bool cb_haptic_sampling(void){return cb_record_active&&!cb_record_stop;}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_live_prepare_sparks(void){}
#ifdef CB_BOARD_V3_NON_TOUCH
char cb_local_spark_selection[CB_ID];
#endif
bool cb_local_spark_navigate(const char *key,bool held){(void)key;(void)held;return false;}
void cb_local_spark_home_open(const char *id){
 assert(!locked&&(!id[0]||!strcmp(id,"home-spark")));
 cb_selected=cb_display_requested=id[0]?CB_LOCAL_SPARK:CB_LOCAL_SPARK_LIST;
}
#endif
bool cb_cloud_enabled(void){return true;}
const cb_cloud_config_t *cb_cloud_config(void){static cb_cloud_config_t c={.token="test-credential"};return &c;}
bool cb_network_owner(char out[65]){strcpy(out,"test-owner");return true;}
cb_connection_state_t cb_network_connection_state(void){return CB_CONNECTION_ONLINE;}
static unsigned dictation_cancels;
void cb_action_dictation_cancel(void){dictation_cancels++;}
void cb_tools_exit(void){}
bool cb_tools_key(const char *k,bool h){(void)k;(void)h;return false;}
bool cb_tools_controller_active(void){return false;}
bool cb_books_key(const char *k,bool h){if(strcmp(k,"books")&&strcmp(k,"read-tab"))return false;assert(!locked&&!h);bookshelf_opens++;cb_selected=cb_display_requested=CB_READING;return true;}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_books_immersive_input_locked(void){assert(locked);}
bool cb_books_home_open(const char *id,const char *version){
 assert(!locked&&!strcmp(id,"home-book")&&!strcmp(version,"edition-a"));
 test_home_book_count++;
 if(test_home_book_available)cb_selected=cb_display_requested=CB_READING;
 return test_home_book_available;
}
#endif
bool cb_capture_routing_key(const char *k,bool h){(void)k;(void)h;return false;}
bool cb_live_choice_key(const char *k,bool h){(void)k;(void)h;return false;}
bool cb_live_preview_key(const char *k,bool h){(void)k;(void)h;return false;}
bool cb_item_request(const cb_item_command_t *c){(void)c;sends++;return true;}
void cb_action_request(const cb_page_t *p,const char *operation_id){(void)operation_id;(void)p;assert(!"cloud handoff must not use legacy LAN open");}
void esp_restart(void){assert(!"test never reboots");}
void vTaskDelay(uint32_t ms){now+=ms;if(running&&++worker_ticks>1)longjmp(stopped,1);}
int xTaskCreate(void (*fn)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **handle){(void)name;(void)stack;(void)arg;(void)priority;worker_fn=fn;*handle=(void *)1;return 1;}
bool cb_settings_local_only(void){return settings_saved_local;}
bool cb_settings_upload_paused(void){return settings_saved_pause;}
bool cb_settings_policy_fault(void){return settings_fault;}
const char *cb_settings_set(bool p,bool l){
 settings_writes++;settings_pause=p;settings_local=l;
 if(settings_readback_error){settings_fault=settings_saved_local=settings_saved_pause=true;return "persistence_failed";}
 if(!settings_persist)return "test";
 settings_saved_pause=p;settings_saved_local=l;settings_fault=false;
 return NULL;
}
const char *cb_settings_receiver(bool c){(void)c;assert(false);return "test";}
bool cb_phone_setup_active(void){return false;}
bool cb_phone_setup_confirmable_locked(void){return false;}
bool cb_phone_setup_restart_ready(void){return false;}
unsigned cb_phone_setup_revision(void){return 0;}
void cb_phone_setup_tick(void){}
void cb_phone_setup_end(void){}
const char *cb_phone_setup_begin(void){phone_begins++;return "test";}
const char *cb_phone_setup_commit(unsigned r){(void)r;assert(false);return "test";}
unsigned cb_phone_setup_frame(uint8_t *f){(void)f;return 0;}
int mbedtls_sha256(const unsigned char *i,size_t n,unsigned char *out,int mode){
 (void)mode;if(!real_codec){memset(out,0,32);return 0;}
 BCRYPT_ALG_HANDLE alg=NULL;BCRYPT_HASH_HANDLE hash=NULL;DWORD size=0,got=0;uint8_t *object=NULL;int result=-1;
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,NULL,0))goto done;
 if(BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,(PUCHAR)&size,sizeof(size),&got,0))goto done;
 object=malloc(size);if(!object||BCryptCreateHash(alg,&hash,object,size,NULL,0,0))goto done;
 if(!BCryptHashData(hash,(PUCHAR)i,(ULONG)n,0)&&!BCryptFinishHash(hash,out,32,0))result=0;
done:
 if(hash)BCryptDestroyHash(hash);
 free(object);if(alg)BCryptCloseAlgorithmProvider(alg,0);return result;
}
int mbedtls_base64_decode(unsigned char *out,size_t cap,size_t *n,const unsigned char *in,size_t len){
 DWORD bytes=(DWORD)cap;
 if(!CryptStringToBinaryA((const char *)in,(DWORD)len,CRYPT_STRING_BASE64,out,&bytes,NULL,NULL))return -1;
 *n=bytes;return 0;
}
static cJSON *frame(unsigned number){
 unsigned char packed[16+2*((CB_FRAME_BYTES+254)/255)];size_t at=0;
 const unsigned char header[]={'C','T','F','2',0,0,0,0};
 for(unsigned i=0;i<8;i++){packed[at++]=1;packed[at++]=header[i];}
 for(size_t left=CB_FRAME_BYTES;left;){unsigned take=left>255?255:(unsigned)left;packed[at++]=(uint8_t)take;packed[at++]=255;left-=take;}
 char encoded[4*((sizeof(packed)+2)/3)+1];DWORD n=sizeof(encoded);
 assert(CryptBinaryToStringA(packed,(DWORD)at,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded,&n));
 cJSON *j=cJSON_CreateObject();cJSON_AddNumberToObject(j,"page",number);cJSON_AddStringToObject(j,"frame",encoded);
 cJSON_AddStringToObject(j,"frameEncoding","rle-v1");char hash[65];memset(hash,'0',64);hash[64]=0;
 cJSON_AddStringToObject(j,"sha256",hash);return j;
}
cJSON *cb_status(void){cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"frameId",cb_displayed.id);return j;}
cJSON *cb_network_ui_request(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){
 (void)method;(void)cap;assert(!locked);requests++;now+=12000;
 if(strstr(path,"/preview"))list_posts++;
 if(strstr(path,"/confirm"))confirm_posts++;
 if(strstr(path,"/results/"))result_reads++;
 char id[33],note[CB_ID];const cJSON *requested=cJSON_GetObjectItemCaseSensitive(body,"selection");
 const char *request_id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(requested,"id")),*request_note=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(requested,"threadId"));
 strcpy(id,request_id?request_id:selection);strcpy(note,request_note?request_note:thread);
 if(during_request){void (*callback)(void)=during_request;during_request=NULL;callback();}
 *status=http_status;if(http_status!=200)return NULL;
 cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"id",id);cJSON_AddStringToObject(j,"threadId",note);
 if(strstr(path,"preview")){const cJSON *s=cJSON_GetObjectItemCaseSensitive(body,"selection");assert(s&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(s,"hardwareId")),cb_hardware_id));cJSON *a=cJSON_AddArrayToObject(j,"choices");for(unsigned i=0;i<target_count;i++){char terminal[32];snprintf(terminal,sizeof(terminal),"terminal-%u",i);cJSON *v=cJSON_CreateObject();cJSON_AddStringToObject(v,"id",i<2?(i?"terminal-b":"terminal-a"):terminal);cJSON_AddBoolToObject(v,"online",true);cJSON_AddItemToArray(a,v);}if(!omit_frame)cJSON_AddItemToObject(j,"firstFrame",frame(0));if(foreign_note)cJSON_ReplaceItemInObjectCaseSensitive(j,"threadId",cJSON_CreateString("foreign-note"));}
 else if(strstr(path,"/frame")){unsigned number;assert(sscanf(strstr(path,"?page="),"?page=%u",&number)==1);cJSON_Delete(j);j=frame(number);}
 else{cJSON_AddStringToObject(j,"targetId",chosen[0]?chosen:"terminal-a");cJSON_AddStringToObject(j,"state",result_state);if(result_location)cJSON_AddStringToObject(j,"locationState",result_location);}
 return j;
}
cJSON *cb_network_ui_prepare(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){
 assert(!strcmp(path,"/handoff/preview")&&!cJSON_GetObjectItemCaseSensitive(body,"openIfSingle"));preparations++;
 return cb_network_ui_request(method,path,body,cap,status);
}
static void turn(void){worker_ticks=0;running=true;if(!setjmp(stopped))worker_fn(NULL);running=false;assert(!locked);}
static void paint(void){uint8_t pixels[CB_FRAME_BYTES];unsigned rev=cb_panel_frame(pixels);assert(rev);if(job==LIST){unsigned ink=0;for(unsigned i=0;i<CB_FRAME_BYTES;i++)if(pixels[i]!=255)ink++;assert(ink>100);}xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(rev);xSemaphoreGive(cb_lock);}
#ifdef CB_BOARD_V3_NON_TOUCH
static void paint_upload_policy(upload_policy_t policy){
 uint8_t drawn[CB_FRAME_BYTES],expected[CB_FRAME_BYTES];
 unsigned y=100+choice*44,rev=cb_panel_frame(drawn);
 assert(rev);
 memset(expected,255,sizeof(expected));
 ui_row(expected,CB_PANEL_UI_UPLOAD_ENABLED+policy,y+4);
 diagnostics_rect(expected,28,y+5,4,24);
 assert(!memcmp(drawn+(y+66)*66,expected+(y+66)*66,40*66));
 xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(rev);xSemaphoreGive(cb_lock);
}
#endif
static void setup(void){
 cb_bundle.count=6;strcpy(cb_bundle.home_id,"home");strcpy(cb_bundle.revision,"bundle-a");
 const cb_page_kind_t kinds[]={CB_HOME,CB_INSPIRATION,CB_INSPIRATION,CB_THINKING,CB_AI,CB_OC};
 for(unsigned i=0;i<6;i++){snprintf(cb_bundle.pages[i].id,CB_ID,"frame-%u",i);cb_bundle.pages[i].page=kinds[i];cb_bundle.pages[i].detail=i==2?0:-1;}
 strcpy(cb_bundle.pages[0].id,"home");strcpy(cb_bundle.pages[1].thread_id,"note-a");strcpy(cb_bundle.pages[2].thread_id,"note-a");strcpy(cb_bundle.pages[3].thread_id,"task-a");cb_bundle.pages[3].appearance=CB_TASK|CB_TASK_RUNNING;
 cb_displayed=cb_bundle.pages[2];cb_display_valid=cb_display_context_valid=true;cb_selected=2;strcpy(cb_display_revision,"bundle-a");assert(cb_panel_start());
}
static void handoff(void){cb_panel_handoff(&cb_displayed,cb_display_revision);assert(mode==2&&job==LIST);}
static void hold_side(const char *side){key_state_t key;key_state_init(&key,false,false,true,0,30,CB_SIDE_LONG_MS);unsigned emitted=0;const bool pressed[]={true,true,true,true,false,false};const uint32_t at[]={10,40,390,900,910,940};for(unsigned i=0;i<6;i++){key_event_t event=key_state_update(&key,pressed[i],at[i]);if(event==KEY_EVENT_LONG||event==KEY_EVENT_SHORT){assert(event==KEY_EVENT_LONG);emitted++;cb_key(side,event==KEY_EVENT_LONG);}}assert(emitted==1);}
static void leave_long(void){hold_side("right");assert(!cb_panel_active()&&cb_selected==3);}
static void leave_back(void){cb_key("back",false);assert(!cb_panel_active());}
static void replace_handoff(void){leave_long();cb_displayed=cb_bundle.pages[3];cb_panel_handoff(&cb_displayed,cb_display_revision);assert(mode==2&&job==LIST);}
static void home_card(void){cb_selected=0;strcpy(cb_bundle.pages[0].thread_id,"note-a");cb_displayed=cb_bundle.pages[0];cb_display_requested=-1;}
int main(int argc,char **argv){
 assert(argc>=2);setup();const char *test=argv[1];
 if(!strcmp(test,"receipt-frame")){
  assert(argc==5);test_source_pixels=malloc(CB_FRAME_BYTES);assert(test_source_pixels);
  FILE *input=fopen(argv[2],"rb");assert(input&&fread(test_source_pixels,1,CB_FRAME_BYTES,input)==CB_FRAME_BYTES);fclose(input);
  handoff();assert(source_ready);label=!strcmp(argv[3],"opened")?12:!strcmp(argv[3],"located")?LOCATED:!strcmp(argv[3],"delivered")?11:!strcmp(argv[3],"changed")?POSITION_CHANGED:NETWORK_WAIT;
  uint8_t drawn[CB_FRAME_BYTES];assert(cb_panel_frame(drawn));assert(!memcmp(drawn,test_source_pixels,740*66));
  FILE *output=fopen(argv[4],"wb");assert(output&&fwrite(drawn,1,sizeof(drawn),output)==sizeof(drawn));fclose(output);
  cb_panel_cancel();assert(!source_ready);free(test_source_pixels);puts("PASS exact source card retained, only footer changed; injected receipt, no hardware acceptance");return 0;
 }
 if(argc==3&&!strncmp(test,"ui-",3)){
  home_card();if(!strcmp(test,"ui-settings"))cb_display_context_valid=false;
  cb_key("back",false);assert(mode==4&&home_has_original==(strcmp(test,"ui-settings")!=0));
  if(!strcmp(test,"ui-phone")){paint();cb_key("right",false);assert(choice==1);}
  uint8_t drawn[CB_FRAME_BYTES];assert(cb_panel_frame(drawn));FILE *output=fopen(argv[2],"wb");assert(output&&fwrite(drawn,1,sizeof(drawn),output)==sizeof(drawn));fclose(output);puts("PASS synthetic productionC panel frame; no hardware acceptance");return 0;
 }
 if(!strcmp(test,"real-frame")){assert(argc==4);FILE *input=fopen(argv[2],"rb");assert(input&&!fseek(input,0,SEEK_END));long n=ftell(input);assert(n>0&&n<1000000);rewind(input);char *raw=calloc((size_t)n+1,1);assert(raw&&fread(raw,1,(size_t)n,input)==(size_t)n);fclose(input);cJSON *reply=cJSON_Parse(raw);assert(reply);const cJSON *first=cJSON_GetObjectItemCaseSensitive(reply,"firstFrame");if(!first)first=reply;real_codec=true;handoff();assert(decode_frame(first,0,pixels));unsigned ink=0;for(unsigned i=0;i<CB_FRAME_BYTES;i++)if(pixels[i]!=255)ink++;assert(ink>100);mode=2;cloud_route=frame_ready=true;label=0;count=2;uint8_t drawn[CB_FRAME_BYTES];assert(cb_panel_frame(drawn));FILE *output=fopen(argv[3],"wb");assert(output&&fwrite(drawn,1,sizeof(drawn),output)==sizeof(drawn));fclose(output);cJSON_Delete(reply);free(raw);printf("PASS real firstFrame: base64/RLE/CTF2/pixel SHA verified, %u ink bytes; production picker frame exported privately\n",ink);return 0;}
#ifdef CB_BOARD_V3_NON_TOUCH
 if(argc==3&&!strncmp(test,"v3-upload-preview-",18)){
  const char *state=test+18;
  settings_saved_pause=!strcmp(state,"paused");
  settings_saved_local=!strcmp(state,"local");
  settings_fault=!strcmp(state,"fault");
  assert(settings_saved_pause||settings_saved_local||settings_fault||!strcmp(state,"enabled"));
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);
  assert(mode==4&&!home_has_original);
  for(unsigned i=0;i<3;i++)cb_key("right",false);
  assert(choice==3);
  cb_storage_ready=true;cb_pending=12;
  uint8_t drawn[CB_FRAME_BYTES];assert(cb_panel_frame(drawn));
  FILE *output=fopen(argv[2],"wb");
  assert(output&&fwrite(drawn,1,sizeof(drawn),output)==sizeof(drawn)&&!fclose(output));
  puts("PASS V3 dynamic upload policy production C raster");
  return 0;
 }
 if(argc==3&&(!strcmp(test,"v3-menu-preview-phone")||!strcmp(test,"v3-menu-preview-books")||!strcmp(test,"v3-menu-preview-queue"))){
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);assert(mode==4&&!home_has_original);
  if(!strcmp(test,"v3-menu-preview-books"))
   for(unsigned i=0;i<5;i++)cb_key("right",false);
  if(!strcmp(test,"v3-menu-preview-queue")){cb_storage_ready=true;cb_pending=12;}
  uint8_t drawn[CB_FRAME_BYTES];assert(cb_panel_frame(drawn));
  FILE *output=fopen(argv[2],"wb");
  assert(output&&fwrite(drawn,1,sizeof(drawn),output)==sizeof(drawn)&&!fclose(output));
  puts("PASS actual V3 Home quick menu C raster");return 0;
 }
#endif
 assert(argc==2);
 if(!strcmp(test,"recording-back")){
  home_card();cb_selected=2;cb_display_requested=-1;
  cb_record_active=true;
  cb_key_remote("back",false);
  assert(!cb_record_stop&&!cb_record_discard&&cb_selected==2&&cb_display_requested==-1);
  cb_key("back",false);
  assert(!cb_record_stop&&!cb_record_discard&&cb_selected==2&&cb_display_requested==-1);
#ifdef CB_BOARD_V3_NON_TOUCH
  cb_reconfiguring=true;cb_key("top-back",false);cb_reconfiguring=false;
  assert(!cb_record_stop&&!cb_record_discard);
  test_shutting_down=true;cb_key("top-back",false);test_shutting_down=false;
  assert(!cb_record_stop&&!cb_record_discard);
  cb_key("top-back",true);
  assert(!cb_record_stop&&!cb_record_discard);
  cb_key("top-back",false);
  assert(!cb_record_stop&&!cb_record_discard&&cb_selected==2&&cb_display_requested==-1&&!cb_home_after_record);
  cb_record_stop=true; /* An ordinary REC release has already entered save. */
  cb_key("top-back",false);
  assert(cb_record_stop&&!cb_record_discard&&cb_selected==2&&cb_display_requested==-1);
  puts("PASS V3 queued and remote Back respect active capture, save, shutdown and reconfiguration guards");
#else
  puts("PASS legacy Back preserves its active REC shortcut behavior");
#endif
  return 0;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(!strcmp(test,"v3-home-dashboard-routes")){
  home_card();test_home_shown=test_home_dashboard=true;
  cb_key_remote("right",false);
  assert(!test_home_move_count&&cb_selected==0);
  cb_key("left",false);assert(test_home_move_direction==-1&&test_home_move_count==1&&cb_selected==0);
  cb_key("right",false);assert(test_home_move_direction==1&&test_home_move_count==2&&cb_selected==0);
  test_home_choice_available=true; /* The moved focus has not painted yet. */
  cb_key("action",false);assert(cb_selected==0&&!mode&&!test_home_book_count&&!bookshelf_opens);

  home_card();test_home_choice.slot=CB_HOME_SLOT_READING;
  strcpy(test_home_choice.book_id,"home-book");strcpy(test_home_choice.book_version,"edition-a");
  test_home_book_available=true;
  cb_key_remote("action-chord",false);assert(!mode&&!test_home_book_count&&cb_selected==0);
  cb_key("action-chord",false);
  assert(mode==4&&cb_selected==0&&!test_home_book_count&&!strcmp(physical_keys[physical_key],"action"));
  paint();cb_key("top-back",false);assert(!mode&&cb_selected==0);
  home_card();
  cb_key("action",false);assert(cb_selected==CB_READING&&test_home_book_count==1&&!bookshelf_opens);
  home_card();test_home_book_available=false;
  cb_key("action",false);assert(cb_selected==CB_READING&&test_home_book_count==2&&bookshelf_opens==1);

  home_card();test_home_choice.slot=CB_HOME_SLOT_SPARKS;
  strcpy(test_home_choice.spark_id,"home-spark");
  cb_key("action",false);assert(cb_selected==CB_LOCAL_SPARK);
  home_card();test_home_choice.spark_id[0]=0;
  cb_key("action",false);assert(cb_selected==CB_LOCAL_SPARK_LIST);

  home_card();test_home_choice.slot=CB_HOME_SLOT_NEXT;test_home_choice.next_page=CB_THINKING;
  cb_bundle.pages[6]=cb_bundle.pages[3];cb_bundle.pages[6].detail=0;cb_bundle.count=7;
  strcpy(cb_bundle.pages[6].id,"shown-home-task");strcpy(test_home_choice.next_id,"shown-home-task");
  strcpy(test_home_choice.next_revision,cb_bundle.revision);
  cb_key("action",false);assert(cb_selected==6&&cb_display_requested==6&&!sends&&!requests);
  home_card();strcpy(test_home_choice.next_revision,"older-home-revision");
  cb_key("action",false);assert(cb_selected==3&&cb_display_requested==3&&!sends&&!requests);

  home_card();test_home_choice.next_page=CB_INSPIRATION;
  cb_bundle.pages[6].page=CB_INSPIRATION;strcpy(cb_bundle.pages[6].id,"question-detail");
  strcpy(test_home_choice.next_id,"question-detail");strcpy(test_home_choice.next_revision,cb_bundle.revision);
  cb_key("action",false);assert(cb_selected==6&&!sends&&!requests);
  home_card();strcpy(test_home_choice.next_revision,"stale-question");
  cb_key("action",false);assert(cb_selected==CB_BUILTIN_HOME&&!sends&&!requests);
  cb_key("top-home",false);assert(cb_selected==0&&test_home_reset_count==1&&!test_home_choice_available);
  home_card();cb_key("action",false);assert(mode==4&&cb_selected==0);
  puts("PASS V3 Home selection routes the shown book, Spark and exact Next item, preserves settings, and falls back for stale sources");
  return 0;
 }
 if(!strcmp(test,"v3-power-content")){
  home_card();test_home_shown=false;
  cb_display_busy=true;
  cb_key("top-back",false);
  assert(!mode&&cb_selected==0&&cb_display_requested==-1);
  test_home_shown=true;
  cb_display_requested=0;
  cb_key("top-back",false);
  cb_display_busy=false;
  assert(!mode&&cb_selected==1&&cb_display_requested==1&&!strcmp(physical_keys[physical_key],"back"));
  test_home_shown=false;cb_key("right",true);assert(cb_selected==3);
  cb_key("right",true);assert(cb_selected==4);cb_key("right",true);assert(cb_selected==5);
  cb_key("right",true);assert(cb_selected==CB_READING&&bookshelf_opens==1);
  cb_key("top-home",false);
  assert(cb_selected==0&&cb_display_requested==0&&!cb_display_valid&&!cb_display_context_valid);
  assert(!strcmp(physical_keys[physical_key],"home"));
  cb_selected=2;cb_displayed=cb_bundle.pages[2];cb_display_valid=cb_display_context_valid=true;
  cb_key("top-back",false);assert(cb_selected==1&&cb_display_requested==1);
  cb_key("top-back",false);assert(cb_selected==0&&cb_display_requested==0);
  cb_bundle.count=0;cb_bundle.version=0;cb_selected=CB_BUILTIN_HOME;
  cb_display_requested=-1;test_home_shown=true;test_waking=true;
  cb_key("top-back",false);
  assert(!test_waking&&cb_selected==CB_BUILTIN_INSPIRATION&&cb_display_requested==CB_BUILTIN_INSPIRATION);
  assert(!requests&&!sends);
  return 0;
 }
 if(!strcmp(test,"v3-power-home-remap")){
  home_card();test_home_shown=true;
  const unsigned remap=cb_bundle.count++;
  cb_bundle.pages[remap]=cb_bundle.pages[0];
  home_remap=(int)remap;cb_display_busy=true;cb_display_requested=0;
  cb_key("top-back",false);
  assert(home_remap==-1&&cb_selected==1&&cb_display_requested==1&&!mode);
  home_card();cb_display_requested=1;
  cb_key("top-back",false);
  assert(cb_selected==0&&cb_display_requested==1&&!mode);
  assert(!requests&&!sends);
  return 0;
 }
 if(!strcmp(test,"v3-power-saving-spark-back")){
  cb_record_t spark={0};strcpy(spark.id,"local-spark");strcpy(spark.context.kind,"inspiration");
  cb_record_ui_begin_locked(&spark,NULL);cb_record_active=true;cb_record_ui_capturing();
  cb_key("top-back",false);
  assert(!current.back_after_save&&current.follow&&cb_record_active&&!cb_record_stop&&!cb_record_discard);
  /* A physical short press resolves cancellation in the power-key worker. */
  xSemaphoreTake(cb_lock,1);
  const bool cancelled=cb_recorder_cancel_active_locked();
  xSemaphoreGive(cb_lock);
  assert(cancelled);
  assert(!current.back_after_save&&current.follow&&cb_record_active&&cb_record_stop&&cb_record_discard);
  cb_record_ui_discard_locked();cb_record_active=false;cb_record_stop=cb_record_discard=false;

  strcpy(spark.id,"saving-spark");
  cb_record_ui_begin_locked(&spark,NULL);cb_record_active=true;cb_record_ui_capturing();
  cb_record_stop=true;cb_record_ui_state_locked("saving");
  cb_key_remote("back",false);cb_key("top-back",true);
  assert(!current.back_after_save&&current.card);
  cb_key("top-back",false);cb_key("top-back",false);
  assert(current.back_after_save&&current.card&&cb_record_active&&!cb_home_after_record);
  cb_record_ui_state_locked("board_saved");cb_record_ui_state_locked("desktop_received");
  assert(current.card&&current.back_after_save);
  cb_record_active=false;
  assert(cb_record_ui_finish_back_locked(true));
  const unsigned after=current.revision;
  assert(!current.card&&!current.follow&&!current.back_after_save);
  assert(!cb_record_ui_finish_back_locked(true)&&current.revision==after);

  cb_record_ui_begin_locked(&spark,NULL);cb_record_active=true;cb_record_stop=true;cb_record_ui_state_locked("saving");
  cb_key("top-back",false);assert(current.back_after_save&&current.card);
  cb_audio_unsaved=true;cb_record_ui_state_locked("failed");cb_record_active=false;
  assert(!cb_record_ui_finish_back_locked(false)&&current.card&&!current.back_after_save);
  cb_audio_unsaved=false;cb_record_ui_state_locked("board_saved");
  assert(!cb_record_ui_finish_back_locked(true)&&current.card);

  cb_record_ui_begin_locked(&spark,NULL);cb_record_active=true;cb_record_stop=true;cb_record_ui_state_locked("saving");
  cb_key("top-back",false);assert(current.back_after_save);
  cb_record_ui_discard_locked();cb_record_active=false;
  assert(!cb_record_ui_finish_back_locked(false)&&!current.card);

  const char *special[]={"action-ai","action-oc","action-dictation","device-assistant"};
  for(unsigned i=0;i<sizeof(special)/sizeof(special[0]);i++){
   strcpy(spark.context.frame_id,special[i]);
   cb_record_ui_begin_locked(&spark,NULL);cb_record_active=true;cb_record_stop=true;cb_record_ui_state_locked("saving");
   cb_key("top-back",false);assert(!current.back_after_save&&current.card);
   cb_record_ui_state_locked("board_saved");cb_record_active=false;
   assert(!cb_record_ui_finish_back_locked(true)&&current.card);
  }
  spark.context.frame_id[0]=0;cb_selected=CB_READING;
  cb_record_ui_begin_locked(&spark,NULL);cb_record_ui_keep_reading_locked();
  cb_record_active=true;cb_record_stop=true;cb_record_ui_state_locked("saving");assert(current.card&&current.reading);
  cb_key("top-back",false);
  assert(!current.card&&!current.back_after_save&&cb_record_active);
  return 0;
 }
 if(!strcmp(test,"v3-power-guards")){
  home_card();test_home_shown=true;
  cb_key("action",false);assert(mode==4);
  paint();cb_key("top-back",false);assert(cb_selected==0&&!mode);
  cb_selected=2;cb_display_requested=-1;
  unsigned cancels=dictation_cancels;
  cb_audio_unsaved=true;
  cb_key("top-back",false);cb_key("top-home",false);
  assert(cb_selected==2&&cb_display_requested==-1&&dictation_cancels==cancels);
  cb_audio_unsaved=false;
  cb_reconfiguring=true;
  cb_key("top-back",false);cb_key("top-home",false);
  assert(cb_selected==2&&cb_display_requested==-1&&dictation_cancels==cancels);
  cb_reconfiguring=false;
  cb_rec_pressed=true;
  cb_key("top-back",false);
  assert(cb_selected==2&&cb_display_requested==-1&&dictation_cancels==cancels);
  cb_rec_pressed=false;
  cb_record_active=true;
  cb_key("top-back",false);
  assert(!cb_home_after_record&&!cb_record_stop&&!cb_record_discard&&cb_selected==2&&cb_display_requested==-1);
  assert(dictation_cancels==cancels);
  cb_key("top-home",false);
  assert(cb_home_after_record&&cb_record_stop&&!cb_record_discard&&cb_selected==2&&cb_display_requested==-1);
  assert(dictation_cancels==cancels);
  cb_record_active=false;
  cb_key("home",false);assert(cb_selected==0&&cb_display_requested==0&&dictation_cancels==cancels+1);
  cb_display_requested=-1;
  cb_key("back",false);assert(cb_selected==0&&!mode&&dictation_cancels==cancels+2);
  assert(!requests&&!sends&&!bookshelf_opens);
  return 0;
 }
 if(!strcmp(test,"v3-home-multifunction")){
  home_card();test_home_focus=1;
  cb_key("action",false);assert(!mode&&cb_selected==0);
  test_home_shown=true;
  cb_key("back",false);assert(!mode&&cb_selected==0);
  test_waking=true;
  cb_key("action",false);assert(!mode&&cb_selected==0);
  cb_key("action",false);assert(mode==4&&home_has_original&&choice==0&&cb_selected==0&&job==NONE);
  cb_key("action",false);assert(mode==4&&cb_selected==0); /* Wait for the displayed menu. */
  paint();cb_key("action",false);assert(!mode&&cb_selected==2&&cb_display_requested==2);
  assert(!requests&&!sends&&!bookshelf_opens);
  return 0;
 }
 if(!strcmp(test,"v3-home-settings-books")){
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);assert(mode==4&&!home_has_original&&choice==0);
  paint();cb_key("back",false);assert(!mode&&cb_selected==0);
  cb_display_requested=-1;
  cb_key("action",false);assert(mode==4);
  for(unsigned i=0;i<5;i++){paint();cb_key("right",false);}
  assert(choice==5);
  paint();cb_key("action",false);assert(!mode&&bookshelf_opens==1&&cb_selected==CB_READING);
  assert(!requests&&!sends);
  return 0;
 }
 if(!strcmp(test,"v3-upload-policy")){
  home_card();test_home_shown=true;cb_display_context_valid=false;
  settings_persist=true;
  cb_key("action",false);assert(mode==4&&choice==0);
  for(unsigned i=0;i<3;i++)cb_key("right",false);
  assert(choice==3);
  cb_key("action",false);assert(!job&&!settings_writes);
  paint_upload_policy(UPLOAD_ENABLED);
  uint8_t before[CB_FRAME_BYTES],during[CB_FRAME_BYTES];
  unsigned enabled=cb_panel_frame(before);
  cb_display_requested=-1;
  cb_key("action",false);assert(job==UPLOAD_POLICY&&!settings_writes&&cb_display_requested==-1);
  assert(cb_panel_frame(during)==enabled&&!memcmp(before,during,sizeof(before)));
  cb_key("action",false);assert(job==UPLOAD_POLICY&&!settings_writes);
  turn();assert(settings_writes==1&&settings_saved_pause&&!settings_saved_local&&revision==enabled+1&&label==17);
  cb_key("action",false);assert(!job&&settings_writes==1);
  paint_upload_policy(UPLOAD_PAUSED);
  unsigned paused=revision;
  cb_key("action",false);assert(job==UPLOAD_POLICY&&revision==paused);
  turn();assert(settings_writes==2&&!settings_saved_pause&&!settings_saved_local&&revision==paused+1&&label==17);

  paint_upload_policy(UPLOAD_ENABLED);
  unsigned stale=revision;
  settings_saved_local=true;
  cb_key("action",false);assert(!job&&settings_writes==2&&revision==stale+1);
  paint_upload_policy(UPLOAD_LOCAL);
  unsigned local=revision;
  cb_key("action",false);assert(!job&&settings_writes==2&&revision==local);

  settings_fault=true;assert(cb_panel_revision()==local+1);
  paint_upload_policy(UPLOAD_FAULT);
  unsigned fault=revision;
  cb_key("action",false);assert(!job&&settings_writes==2&&revision==fault);

  settings_fault=settings_saved_local=false;
  assert(cb_panel_revision()==fault+1);
  paint_upload_policy(UPLOAD_ENABLED);
  settings_readback_error=true;
  cb_key("action",false);assert(job==UPLOAD_POLICY);
  turn();assert(settings_writes==3&&settings_fault&&label!=17);
  paint_upload_policy(UPLOAD_FAULT);
  assert(!requests&&!sends&&choice==3);
  return 0;
 }
 if(!strcmp(test,"v3-sync-count")){
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);assert(mode==4&&choice==0);
  uint8_t drawn[CB_FRAME_BYTES],expected[CB_FRAME_BYTES];
  static const unsigned number_rows=26,number_x=45,number_width=6;
  unsigned shown_revision=cb_panel_frame(drawn);
  for(unsigned y=118;y<118+number_rows;y++)for(unsigned x=0;x<number_width;x++)
   assert(drawn[y*66+number_x+x]==255);
  xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(shown_revision);xSemaphoreGive(cb_lock);
  cb_storage_ready=true;assert(cb_panel_revision()==shown_revision+1);
  shown_revision=cb_panel_frame(drawn);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(shown_revision);xSemaphoreGive(cb_lock);
  memset(expected,255,sizeof(expected));cb_ui_ascii_text(expected,"0",360,118);
  for(unsigned y=118;y<118+number_rows;y++)assert(!memcmp(drawn+y*66+number_x,expected+y*66+number_x,number_width));
  cb_pending=21;assert(cb_panel_revision()==shown_revision+1);
  shown_revision=cb_panel_frame(drawn);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(shown_revision);xSemaphoreGive(cb_lock);
  memset(expected,255,sizeof(expected));cb_ui_ascii_text(expected,"21",360,118);
  for(unsigned y=118;y<118+number_rows;y++)assert(!memcmp(drawn+y*66+number_x,expected+y*66+number_x,number_width));
  assert(cb_panel_revision()==shown_revision&&!requests&&!sends&&choice==0);
  return 0;
 }
 if(!strcmp(test,"v3-quick-menu-rapid")){
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);assert(mode==4&&!home_has_original&&choice==0);
  paint();const unsigned start=shown;
  cb_display_requested=-1;cb_display_busy=true;
  cb_key("left",false);assert(choice==SETTINGS_ROWS-1);
  cb_key("right",false);assert(choice==0);
  cb_key("right",false);assert(choice==1);
  uint8_t pending_pixels[CB_FRAME_BYTES];
  unsigned stale=cb_panel_frame(pending_pixels);
  assert(stale==start+3&&shown==start);
  for(unsigned i=0;i<4;i++)cb_key("right",false);
  assert(choice==5&&revision==start+7&&cb_display_requested==-1);
  cb_key_remote("right",false);assert(choice==5&&revision==start+7);
  xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(stale);xSemaphoreGive(cb_lock);
  assert(shown==start);
  cb_key("action",false);assert(!bookshelf_opens&&mode==4&&job==NONE);
  cb_display_busy=false;cb_key("action",false);assert(!bookshelf_opens&&mode==4&&job==NONE);
  paint();assert(shown==revision);
  cb_display_busy=true;cb_key("action",false);assert(!bookshelf_opens&&mode==4&&job==NONE);
  cb_display_busy=false;cb_key("action",false);
  assert(bookshelf_opens==1&&!mode&&cb_selected==CB_READING&&!requests&&!sends);
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);assert(mode==4);
  paint();job=WIFI;cb_display_busy=true;
  const unsigned busy_revision=revision;
  cb_key("right",false);assert(choice==0&&revision==busy_revision&&job==WIFI);
  cb_key("back",false);assert(!mode);
  cb_display_busy=false;cb_display_requested=-1;
  cb_key("action",false);assert(mode==4);
  cb_display_busy=true;cb_key("right",true);assert(!mode);
  return 0;
 }
 if(!strcmp(test,"v3-settings-cursor")||!strcmp(test,"v3-settings-cursor-original")){
  const bool original=!strcmp(test,"v3-settings-cursor-original");
  home_card();test_home_shown=true;
  if(!original)cb_display_context_valid=false;
  cb_storage_ready=true;cb_pending=12;
  cb_key("action",false);assert(mode==4&&home_has_original==original&&choice==0);

  static uint8_t first_pixels[CB_FRAME_BYTES],second_pixels[CB_FRAME_BYTES],wrap_pixels[CB_FRAME_BYTES];
  unsigned first=cb_panel_frame(first_pixels);
  memset(second_pixels,0xff,sizeof(second_pixels));
  ui_row(second_pixels,CB_PANEL_UI_RESTART_DESC,SETTINGS_RESTART_Y);ui_row(second_pixels,CB_PANEL_UI_DIAG_FOOTER,692);
  assert(!memcmp(first_pixels+(SETTINGS_RESTART_Y+66)*66,second_pixels+(SETTINGS_RESTART_Y+66)*66,32*66));
  assert(!memcmp(first_pixels+(692+66)*66,second_pixels+(692+66)*66,27*66));
  unsigned footer_ink=0;
  for(unsigned i=(692+66)*66;i<(692+66+27)*66;i++)footer_ink+=first_pixels[i]!=0xff;
  assert(footer_ink>0);
  xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(first);xSemaphoreGive(cb_lock);
  assert(shown==first);
  cb_display_busy=true;
  unsigned notifications=navigation_wakes;
  cb_key("right",false);
  assert(choice==1&&revision==first+1&&shown==first&&navigation_wakes==notifications+1);
  unsigned second=cb_panel_frame(second_pixels);
  settings_cursor_delta(first_pixels,second_pixels,0,1,144);
  cb_key("action",false);assert(mode==4&&!job&&!phone_begins&&!settings_writes&&!sends);

  cb_key("left",false);assert(choice==0);
  cb_key("left",false);
  unsigned last=SETTINGS_ROWS+(unsigned)original-1;
  assert(choice==last&&revision==first+3&&shown==first);
  cb_display_busy=false;
  xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(second);xSemaphoreGive(cb_lock);
  assert(shown==first);
  cb_key("action",false);assert(mode==4&&!job&&!phone_begins&&!settings_writes&&!sends);

  assert(cb_panel_frame(wrap_pixels)==revision);
  const unsigned wrap_payload=original?944:848;
  settings_cursor_delta(first_pixels,wrap_pixels,0,last,wrap_payload);
  cb_key("right",false);assert(choice==0);
  assert(cb_panel_frame(second_pixels)==revision&&!memcmp(first_pixels,second_pixels,CB_FRAME_BYTES));
  settings_cursor_delta(wrap_pixels,second_pixels,last,0,wrap_payload);

  cb_key("left",false);assert(choice==last);paint();assert(shown==revision);
  cb_key_remote("action",false);assert(mode==4);
  cb_key("action",false);assert(!mode&&!job&&!requests&&!sends&&cb_selected==0);
  printf("PASS V3 settings cursor: fixed text, two-bank adjacent=%u B, wrap=%u B, confirmed Action only (original=%u)\n",
         144u,wrap_payload,(unsigned)original);
  return 0;
 }
 if(!strcmp(test,"v3-home-key-guide")){
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);assert(mode==4&&!home_has_original);
  cb_key("left",false);cb_key("left",false);
  assert(choice==KEY_GUIDE_ENTRY);
  cb_key("action",false);assert(mode==4); /* Action waits for the selected row to be shown. */
  paint();cb_key("action",false);assert(mode==KEY_GUIDE_PANEL);
  paint();cb_key("right",false);assert(mode==KEY_GUIDE_PANEL);
  cb_key("top-back",false);assert(mode==4&&choice==KEY_GUIDE_ENTRY);
  cb_key("back",false);assert(!mode&&!requests&&!sends);
  return 0;
 }
 if(!strcmp(test,"v3-home-diagnostics")){
  home_card();test_home_shown=true;cb_display_context_valid=false;
  cb_key("action",false);assert(mode==4&&!home_has_original);
  for(unsigned i=0;i<HARDWARE_ENTRY;i++){paint();cb_key("right",false);}
  assert(choice==HARDWARE_ENTRY);paint();cb_key("action",false);
  assert(mode==HARDWARE_PANEL&&choice==CB_DIAG_IMU);
  uint8_t *old_pixels=malloc(CB_FRAME_BYTES),*latest_pixels=malloc(CB_FRAME_BYTES);
  assert(old_pixels&&latest_pixels);
  unsigned first=cb_panel_frame(old_pixels);
  xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(first);xSemaphoreGive(cb_lock);
  cb_display_requested=-1;
  cb_display_busy=true;
  now+=DIAGNOSTICS_IMU_PERIOD_MS;
  diagnostic_accel=0.7;
  cb_key("right",false);cb_key("right",false);
  assert(choice==CB_DIAG_COLOR&&revision==first+2&&shown==first&&cb_display_requested==-1);
  cb_key("left",true);assert(choice==CB_DIAG_COLOR);
  cb_key("left",false);assert(choice==CB_DIAG_LIGHT);
  cb_display_busy=false;
  cb_key("action",false);assert(!diagnostic_actions); /* The latest choice has not reached the glass. */
  xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(first+2);xSemaphoreGive(cb_lock);
  assert(shown==first);
  unsigned latest=cb_panel_frame(latest_pixels),changed=0;
  for(unsigned i=0;i<CB_FRAME_BYTES;i++)if(old_pixels[i]!=latest_pixels[i]){
   assert(i%66==3);
   changed++;
  }
  assert(changed==48);
  xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(latest);xSemaphoreGive(cb_lock);
  cb_key("action",false);assert(diagnostic_actions==1);
  paint();cb_display_requested=-1;
  latest=revision;now+=DIAGNOSTICS_INPUT_QUIET_MS-1;
  assert(cb_panel_revision()==latest&&drawn_imu.accel[0]==0.0);
  now++;cb_display_busy=true;
  assert(cb_panel_revision()==latest);
  cb_display_busy=false;
  assert(cb_panel_revision()==latest+1&&drawn_imu.accel[0]==0.7&&cb_display_requested==-1&&choice==CB_DIAG_LIGHT);
  paint();
  diagnostic_accel=1.0;
  now+=DIAGNOSTICS_OTHER_PERIOD_MS-1;
  assert(cb_panel_revision()==latest+1);
  now++;
  assert(cb_panel_revision()==latest+2&&drawn_imu.accel[0]==1.0&&choice==CB_DIAG_LIGHT);
  paint();cb_key("left",false);assert(choice==CB_DIAG_IMU);
  paint();cb_display_requested=-1;
  diagnostic_accel=0.4;
  now=next_imu_view;
  assert(cb_panel_revision()==latest+4&&drawn_imu.accel[0]==0.4);
  assert(next_imu_view==now+DIAGNOSTICS_IMU_PERIOD_MS);
  free(old_pixels);free(latest_pixels);
  paint();cb_key("back",false);assert(mode==4&&choice==HARDWARE_ENTRY);
  assert(!requests&&!sends);return 0;
 }
 if(!strcmp(test,"v3-detail-menu")){
  cb_key("action",false);assert(mode==0&&menu.creative&&menu.phase==CB_MENU_SELECT);
  cb_key("action",false);assert(mode==0&&!requests&&!sends);
  xSemaphoreTake(cb_lock,1);cb_management_shown_locked(cb_notice);xSemaphoreGive(cb_lock);
  cb_key("action",false);assert(mode==2&&job==LIST&&!strcmp(thread,"note-a")&&!requests);
  return 0;
 }
 if(!strcmp(test,"kanshan-cached-open")){
  cb_bundle.count=7;
  for(unsigned i=5;i<7;i++){
   cb_page_t *page=&cb_bundle.pages[i];
   snprintf(page->id,CB_ID,"look-frame-%u",i);
   page->page=CB_AI;page->detail=(int)i-6;
   strcpy(page->thread_id,"same-question");
  }
  cb_selected=5;cb_displayed=cb_bundle.pages[5];test_kanshan_shown=true;
  cb_key("action",false);
  assert(cb_selected==6&&cb_display_requested==6&&navigation_wakes==1);
  assert(kanshan_requests==1&&network_wakes==1&&!strcmp(kanshan_thread,"same-question"));
  cb_displayed=cb_bundle.pages[6];cb_display_requested=-1;
  test_waking=true;test_kanshan_retained=true;
  cb_key("action",false);
  assert(kanshan_requests==2&&network_wakes==2&&!strcmp(kanshan_thread,"same-question"));
  strcpy(cb_displayed.id,"different-frame");
  test_waking=true;test_kanshan_retained=false;
  cb_key("action",false);
  assert(kanshan_requests==2&&!requests&&!sends);
  return 0;
 }
 if(!strcmp(test,"oc-history")){
  cb_bundle.count=9;
  for(unsigned i=5;i<9;i++){
   cb_page_t *page=&cb_bundle.pages[i];
   snprintf(page->id,CB_ID,"oc-frame-%u",i);
   page->page=CB_OC;page->detail=i>=7?0:-1;
   strcpy(page->thread_id,i%2==0?"story-2":"story-1");
   strcpy(page->context.kind,"reply");strcpy(page->context.thread_id,page->thread_id);
  }
  cb_selected=5;cb_displayed=cb_bundle.pages[5];
  cb_key("right",false);assert(cb_selected==6&&cb_display_requested==6&&navigation_wakes==1);
  cb_key("action",false);assert(cb_selected==6&&!cb_record_ui_snapshot().actions&&navigation_wakes==1);
  cb_displayed=cb_bundle.pages[6];cb_display_requested=-1;
  strcpy(cb_display_revision,"stale-bundle");
  cb_key("action",false);assert(cb_selected==6&&navigation_wakes==1);
  strcpy(cb_display_revision,cb_bundle.revision);
  cb_display_busy=true;cb_key("action",false);cb_display_busy=false;
  assert(cb_selected==6&&navigation_wakes==1);
  current.follow=true; /* A late response from prior foreground work. */
  cb_key("action",false);
  assert(cb_selected==8&&cb_display_requested==8&&navigation_wakes==2&&!cb_record_ui_snapshot().follow);
  cb_key("action",false);assert(cb_selected==8&&!cb_record_ui_snapshot().actions&&navigation_wakes==2);
  cb_displayed=cb_bundle.pages[8];cb_display_requested=-1;
  for(unsigned i=0;i<2;i++)cb_key("action",false);
  assert(cb_selected==8&&cb_display_requested==-1&&!cb_record_ui_snapshot().actions&&network_wakes==2);
  /* Start from the OC answer itself, with only its final cached page. The
     generic footer would cover its page number and prevent online recovery. */
  cb_key("left",false);
  assert(cb_selected==8&&cb_display_requested==-1&&!cb_notice[0]&&network_wakes==3);
  assert(cb_display_valid&&cb_display_context_valid&&cb_display_oc_shown_locked());
  cb_record_ui_resume_oc_locked(&cb_displayed.context,"old-recording","old-message");
  cb_key("right",false);
  assert(cb_selected==8&&cb_display_requested==-1&&!cb_notice[0]&&network_wakes==4);
  assert(cb_record_ui_snapshot().restored_oc&&cb_record_ui_snapshot().follow);

  /* A temporary native card owns the glass separately from a cached answer. */
  current.card=true;cb_display_context_valid=false;
  cb_key("right",false);
  assert(!cb_record_ui_snapshot().card&&cb_display_requested==8&&navigation_wakes==3&&network_wakes==4);
  cb_display_context_valid=true;cb_display_requested=-1;

  /* A verified cache refill provides a neighboring page for both directions. */
  cb_bundle.pages[9]=cb_bundle.pages[8];strcpy(cb_bundle.pages[9].id,"oc-frame-9");
  cb_bundle.pages[9].detail=1;cb_bundle.count=10;
  cb_key("right",false);assert(cb_selected==9&&cb_display_requested==9&&navigation_wakes==4&&network_wakes==4);
  cb_displayed=cb_bundle.pages[9];cb_display_requested=-1;
  cb_key("left",false);assert(cb_selected==8&&cb_display_requested==8&&navigation_wakes==5&&network_wakes==4);
  cb_displayed=cb_bundle.pages[8];cb_display_requested=-1;
  current.restored_oc=current.oc=current.ask=current.card=true;
  cb_key("back",false);assert(cb_selected==6&&cb_display_requested==6&&navigation_wakes==6);
  assert(!cb_record_ui_snapshot().card&&!requests&&!sends);
  assert(oc_list_wakes==1);
  cb_record_ui_resume_oc_locked(&cb_displayed.context,"new-recording","new-message");
  cb_selected=6;current.card=true;
  cb_key("back",false);
  assert(cb_selected==6&&!current.follow&&oc_list_wakes==2);
  cb_selected=CB_LOCAL_SPARK;
  strcpy(cb_local_spark_selection,"spark-id");
  cb_record_ui_resume_spark_locked("spark-id","spark-message","spark-thread");
  assert(current.spark_history && !current.ask && !current.oc && !current.card);
  cb_record_ui_native_locked();
  cb_key("back",false);
  assert(cb_selected==CB_LOCAL_SPARK_LIST && !current.follow && !current.spark_history &&
         !strcmp(cb_local_spark_selection,"spark-id") && oc_list_wakes==2);

  return 0;
 }
#endif
 if(!strcmp(test,"oc-new")){
  cb_displayed.page=CB_OC;strcpy(cb_displayed.context.kind,"reply");strcpy(cb_displayed.context.thread_id,"note-a");
  cb_key("back",true);
  cb_record_ui_t ui=cb_record_ui_snapshot();assert(ui.oc&&ui.actions&&!requests);
  cb_key("action",false);assert(cb_record_ui_snapshot().actions);
  xSemaphoreTake(cb_lock,1);cb_record_ui_actions_shown_locked(&ui);xSemaphoreGive(cb_lock);
  cb_key("action",false);ui=cb_record_ui_snapshot();assert(ui.new_oc&&!ui.thread[0]&&!ui.follow&&!requests&&!sends);
  cb_context_t context={0};xSemaphoreTake(cb_lock,1);assert(cb_record_ui_ai_context_locked(&context));xSemaphoreGive(cb_lock);
  assert(!context.thread_id[0]&&!context.revision[0]);
  cb_key("back",false);assert(!cb_record_ui_snapshot().card&&!requests);return 0;
 }
 if(!strcmp(test,"resume-home")||!strcmp(test,"resume-detail")){
  if(!strcmp(test,"resume-home"))home_card();
  cb_key("action",false);assert(mode==2&&job==LIST&&!strcmp(thread,"note-a")&&!requests);return 0;
 }
 if(!strcmp(test,"resume-native")){
  cb_record_t record={0};strcpy(record.id,"01234567890123456789012345678901");strcpy(record.context.kind,"inspiration");
  cb_record_ui_begin_locked(&record,NULL);cb_record_ui_state_locked("board_saved");
  cb_page_t frozen;char revision[CB_REVISION];assert(!cb_record_ui_handoff_locked(&frozen,revision));
  cJSON *receipt=cJSON_Parse("{\"threadId\":\"note-b\",\"messageId\":\"message-b\"}");
  assert(cb_record_ui_saved_locked(record.id,receipt));cJSON_Delete(receipt);
  cb_record_ui_note_glass_locked("wrong-record");assert(!cb_record_ui_handoff_locked(&frozen,revision));
  cb_record_ui_note_glass_locked(record.id);assert(cb_record_ui_handoff_locked(&frozen,revision));
  cJSON *s=cJSON_CreateObject();cb_record_ui_note_status_locked(s);
  const cJSON *proof=cJSON_GetObjectItemCaseSensitive(s,"nativeNoteDisplay");
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(proof,"messageId")),"message-b"));cJSON_Delete(s);
  cb_key("action",false);assert(mode==2&&!strcmp(thread,"note-b")&&!strcmp(source_frame,"native-note")&&!strcmp(source_revision,record.id));
  s=cJSON_CreateObject();cb_record_ui_note_status_locked(s);assert(!cJSON_GetObjectItem(s,"nativeNoteDisplay"));cJSON_Delete(s);return 0;
 }
 if(!strcmp(test,"recover-preview")||!strcmp(test,"recover-confirm")){
  bool confirm=!strcmp(test,"recover-confirm");handoff();paint();char id[33];strcpy(id,selection);
  if(confirm){turn();paint();cb_key("action",false);assert(job==CONFIRM);}
  http_status=-1;turn();assert(retry_job==VERIFY);paint();cb_key("action",false);assert(job==VERIFY);
  result_state="opened";result_location=confirm?"located":"changed";http_status=200;turn();
  assert(!strcmp(id,selection)&&job==NONE&&retry_job==NONE&&label==(confirm?LOCATED:POSITION_CHANGED));
  assert(list_posts==1&&confirm_posts==(unsigned)confirm&&result_reads==1);return 0;
 }
 if(!strcmp(test,"overlay")){cb_record_t r={0};strcpy(r.id,"record-a");strcpy(r.context.thread_id,"note-a");cb_record_ui_begin_locked(&r,"message-a");cb_record_ui_state_locked("desktop_received");assert(current.card&&current.follow);handoff();assert(!current.card&&!current.follow);paint();}
 else if(!strcmp(test,"loading")){handoff();turn();assert(requests==1&&mode==2&&frame_ready&&count==2);cb_key("action",false);assert(job==NONE&&!confirm_posts);paint();cb_key("action",false);assert(job==CONFIRM);}
 else if(!strcmp(test,"long-exit")){handoff();leave_long();assert(!sends);}
 else if(!strcmp(test,"failure")){handoff();char frozen[33];strcpy(frozen,selection);paint();http_status=503;turn();assert(requests==1&&job==NONE&&retry_job==VERIFY);paint();cb_key("action",false);assert(job==VERIFY&&!strcmp(selection,frozen));http_status=404;turn();assert(job==LIST&&!strcmp(selection,frozen));paint();http_status=200;turn();assert(requests==3&&count==2&&frame_ready&&!strcmp(selection,frozen));}
 else if(!strcmp(test,"menu")){cb_menu_open(&menu,false);menu.creative=true;cb_notice[0]=0;cb_key("right",true);assert(menu.phase==CB_MENU_IDLE&&cb_selected==3&&!sends);}
 else if(!strcmp(test,"home-feed")){
  cb_bundle.pages[6]=cb_bundle.pages[0];strcpy(cb_bundle.pages[6].id,"home-second");cb_bundle.count=7;
  cb_selected=0;cb_displayed=cb_bundle.pages[0];
  cb_key("left",false);assert(cb_selected==0);
  cb_key("right",false);assert(cb_selected==6);
  cb_key("right",false);assert(cb_selected==6);
  cb_key("left",false);assert(cb_selected==0);
  hold_side("right");assert(cb_selected==1);
  cb_key("back",false);assert(cb_selected==0);
  hold_side("left");assert(cb_selected==CB_READING&&bookshelf_opens==1&&!sends);
  cb_selected=CB_BUILTIN_HOME;hold_side("right");assert(cb_selected==1&&!sends);
  home_card();strcpy(cb_bundle.pages[0].id,"v2-home");strcpy(cb_bundle.home_id,"v2-home");
  cb_displayed=cb_bundle.pages[0];test_home_shown=true;
  cb_key("action",false);assert(cb_selected==2&&bookshelf_opens==1&&!sends&&!requests);
 }
 else if(!strcmp(test,"stale")){handoff();paint();during_request=leave_long;turn();assert(!cb_panel_active()&&cb_selected==3&&!frame_ready&&!sends);}
 else if(!strcmp(test,"stale-new")){handoff();paint();char old_id[33];strcpy(old_id,selection);during_request=replace_handoff;turn();assert(mode==2&&job==LIST&&!frame_ready&&!count&&strcmp(old_id,selection)&&!strcmp(thread,"task-a")&&!sends);}
 else if(!strcmp(test,"back")){handoff();paint();during_request=leave_back;turn();assert(!cb_panel_active()&&!sends);}
 else if(!strcmp(test,"cancel-fallback")){handoff();paint();http_status=404;during_request=leave_back;turn();assert(!cb_panel_active()&&requests==1&&!sends);}
 else if(!strcmp(test,"empty")){handoff();paint();target_count=0;omit_frame=true;turn();assert(job==NONE&&label==15&&!count&&requests==1);leave_long();}
 else if(!strcmp(test,"foreign")){handoff();paint();foreign_note=true;turn();assert(job==NONE&&retry_job==VERIFY&&!frame_ready&&!count);leave_back();}
 else if(!strcmp(test,"frame-retry")){handoff();paint();omit_frame=true;turn();assert(job==FRAME&&count==2&&!frame_ready);paint();http_status=-1;turn();assert(job==NONE&&retry_job==FRAME);paint();cb_key("action",false);assert(job==FRAME);paint();http_status=200;turn();assert(frame_ready&&job==NONE&&requests==3);}
 else if(!strcmp(test,"targets")){handoff();paint();turn();assert(count==2&&frame_ready);cb_key("action",false);assert(job==NONE);paint();cb_key("right",false);paint();cb_key("action",false);assert(job==CONFIRM&&!strcmp(chosen,"terminal-b"));turn();assert(job==RESULT&&label==11);assert(!sends);}
 else if(!strcmp(test,"late-page")){target_count=9;handoff();paint();turn();assert(count==9&&frame_ready);paint();now=deadline+1;for(unsigned i=0;i<8;i++){cb_key("right",false);paint();}assert(choice==8&&page==1&&job==FRAME);turn();assert(frame_ready&&job==NONE&&!label&&requests==2);paint();cb_key("action",false);assert(job==CONFIRM&&!strcmp(chosen,"terminal-8")&&!sends);}
 else if(!strcmp(test,"completed")){cb_record_t r={0};strcpy(r.context.thread_id,"note-a");for(unsigned i=0;i<20;i++){cb_selected=2;snprintf(r.id,CB_ID,"append-%u",i);cb_record_ui_begin_locked(&r,"message-a");cb_record_ui_state_locked("desktop_received");if(i%2)cb_record_ui_native_locked();hold_side("right");assert(!current.card&&!current.follow&&!current.focused&&cb_selected==3&&!sends);hold_side("left");assert(cb_selected==1&&cb_bundle.pages[3].appearance==(CB_TASK|CB_TASK_RUNNING));}}
 else if(!strcmp(test,"result-deadline")){handoff();paint();turn();paint();cb_key("action",false);turn();assert(job==RESULT&&label==11);now=deadline+1;turn();assert(job==NONE&&retry_job==VERIFY&&label==UNCONFIRMED&&requests==2&&!sends);}
 else if(!strcmp(test,"task-preheat")){cb_wifi_ready=true;cb_selected=3;cb_bundle.pages[3].detail=0;cb_displayed=cb_bundle.pages[3];turn();assert(!requests&&!prepared->valid_until);cb_key("action",false);assert(menu.task&&menu.running&&menu.phase==CB_MENU_SELECT&&!strcmp(cb_notice,"MENU TASK PAUSE 0")&&!requests&&!sends);}
 else if(!strcmp(test,"projection-preheat")||!strcmp(test,"local-projection-preheat")){cb_wifi_ready=true;const char *prefix=!strcmp(test,"local-projection-preheat")?"local_focus_":"focus_";size_t n=strlen(prefix);strcpy(cb_displayed.thread_id,prefix);memset(cb_displayed.thread_id+n,'a',48);cb_displayed.thread_id[n+48]=0;cb_displayed.appearance=0;turn();assert(!requests&&!prepared->valid_until);}
 else if(!strcmp(test,"spark-preheat")||!strcmp(test,"prefix-preheat")){cb_wifi_ready=true;if(!strcmp(test,"prefix-preheat"))strcpy(cb_displayed.thread_id,"focus_short-real-note");turn();assert(requests==1&&preparations==1&&prepared->count==2&&prepared->valid_until>now);cb_panel_handoff(&cb_displayed,cb_display_revision);assert(mode==2&&job==NONE&&frame_ready&&count==2&&requests==1&&!sends);paint();}
 else if(!strcmp(test,"preheat-cooldown")){cb_wifi_ready=true;http_status=503;uint64_t start=now;turn();assert(requests==1&&preparations==1&&next_prepare==start+200+30000);now=next_prepare-401;turn();assert(requests==1);now=next_prepare;turn();assert(requests==2&&preparations==2&&!sends);}
 else if(!strcmp(test,"scope")){cb_selected=0;cb_displayed=cb_bundle.pages[0];cb_key("action",false);assert(mode==4&&!home_has_original);cb_key("right",true);assert(!mode);mode=3;cb_key("left",true);assert(mode==3&&!sends);}
 else if(!strcmp(test,"home-open")){home_card();cb_key("back",false);assert(mode==4&&!requests&&!sends);cb_context_t context;assert(!cb_panel_capture_context(&context));cb_key("action",false);assert(mode==4&&cb_selected==0);paint();cb_key("action",false);assert(!mode&&cb_selected==2&&cb_display_requested==2&&!requests&&!sends);}
 else if(!strcmp(test,"home-settings")){home_card();cb_key("back",false);paint();cb_key("right",false);assert(mode==4&&choice==1);cb_key("action",false);assert(mode==4&&job==NONE);paint();cb_key("action",false);assert(mode==4&&choice==1&&job==WIFI&&!requests&&!sends);turn();assert(phone_begins==1&&mode==4&&job==NONE&&label==18);}
 else if(!strcmp(test,"home-busy")||!strcmp(test,"home-pending")){home_card();if(!strcmp(test,"home-busy"))cb_display_busy=true;else cb_display_requested=0;cb_key("action",false);assert(!mode&&cb_selected==0&&!requests&&!sends);}
 else if(!strcmp(test,"home-unreadable")){home_card();cb_display_context_valid=false;cb_key("action",false);assert(mode==4&&!home_has_original&&choice==0&&!requests&&!sends);}
 else if(!strcmp(test,"home-no-detail")){home_card();strcpy(cb_bundle.pages[2].thread_id,"different-note");cb_key("action",false);assert(mode==4&&!home_has_original&&choice==0&&!requests&&!sends);}
 else if(!strcmp(test,"home-eight")||!strcmp(test,"home-seven")){home_card();bool original=!strcmp(test,"home-eight");if(!original)cb_display_context_valid=false;cb_key("back",false);unsigned size=SETTINGS_ROWS+(unsigned)original;assert(mode==4&&home_has_original==original);for(unsigned i=0;i<size;i++){assert(choice==i);paint();cb_key("right",false);}assert(!choice);paint();cb_key("left",false);assert(choice==size-1);paint();cb_key("action",false);assert(!mode&&!requests&&!sends);}
 else if(!strcmp(test,"home-books")||!strcmp(test,"home-books-no-original")){home_card();bool original=!strcmp(test,"home-books");if(!original)cb_display_context_valid=false;cb_key("back",false);unsigned book_choice=5+(unsigned)original;for(unsigned i=0;i<book_choice;i++){paint();cb_key("right",false);}assert(mode==4&&choice==book_choice);cb_key("action",false);assert(!bookshelf_opens&&mode==4);paint();cb_key_remote("action",false);assert(!bookshelf_opens&&mode==4);cb_key("action",false);assert(bookshelf_opens==1&&!mode&&cb_selected==CB_READING&&!requests&&!sends);}
 else if(!strcmp(test,"home-overlay")){home_card();cb_key("back",false);paint();current.card=current.actions=true;unsigned rev=revision;cb_key("right",false);assert(mode==4&&choice==1&&revision>rev&&current.card&&current.actions&&!sends&&!requests);}
 else if(!strcmp(test,"home-pixels")){home_card();cb_key("back",false);uint8_t before[CB_FRAME_BYTES],after[CB_FRAME_BYTES];unsigned rev=cb_panel_frame(before);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(rev);xSemaphoreGive(cb_lock);cb_key("right",false);assert(choice==1&&revision>rev);assert(cb_panel_frame(after)==revision&&memcmp(before,after,sizeof(before)));for(unsigned row=0;row<2;row++)for(unsigned y=166+row*44;y<206+row*44;y++)for(unsigned x=5;x<61;x++)assert((before[y*66+x]^after[y*66+x])==255);for(unsigned row=2;row<9;row++)assert(!memcmp(before+(166+row*44)*66,after+(166+row*44)*66,40*66));assert(!requests&&!sends);}
 else if(!strcmp(test,"home-input")){home_card();cb_key("back",false);unsigned seq=physical_sequence;paint();unsigned old=revision;cb_key("right",false);now+=17;cJSON *j=cJSON_CreateObject();cb_navigation_input_status(j);cJSON *n=cJSON_GetObjectItemCaseSensitive(j,"navigationInput");assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(n,"key")),"right"));assert(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(n,"held")));assert(cJSON_GetObjectItemCaseSensitive(n,"sequence")->valuedouble==seq+1&&cJSON_GetObjectItemCaseSensitive(n,"ageMs")->valuedouble==17);assert(cJSON_GetObjectItemCaseSensitive(n,"panelMode")->valuedouble==4&&cJSON_GetObjectItemCaseSensitive(n,"choice")->valuedouble==1&&cJSON_GetObjectItemCaseSensitive(n,"revision")->valuedouble==revision&&cJSON_GetObjectItemCaseSensitive(n,"shownRevision")->valuedouble==old);cJSON_Delete(j);seq=physical_sequence;cb_key_remote("right",false);assert(physical_sequence==seq&&choice==1&&!requests&&!sends);paint();assert(shown==revision);}
 else if(!strcmp(test,"home-pause")||!strcmp(test,"home-storage")){home_card();cb_key("back",false);unsigned selected=!strcmp(test,"home-pause")?4:5;for(unsigned i=0;i<selected;i++){paint();cb_key("right",false);}paint();cb_key("action",false);assert(job==POLICY&&mode==4);turn();assert(settings_writes==1&&settings_pause==(selected==4)&&settings_local==(selected==5)&&!requests&&!sends);}
 else if(!strcmp(test,"home-six-long")){home_card();cb_display_context_valid=false;cb_key("back",false);assert(!home_has_original);hold_side("right");assert(!mode&&cb_selected==1&&!requests&&!sends);}
 else if(!strcmp(test,"home-missing")){home_card();cb_key("back",false);paint();strcpy(cb_bundle.pages[2].thread_id,"different-note");cb_key("action",false);assert(mode==4&&label==35&&cb_selected==0&&!requests&&!sends);}
 else if(!strcmp(test,"home-exact")){home_card();cb_key("back",false);paint();strcpy(cb_bundle.pages[1].thread_id,"different-note");cb_bundle.pages[1].detail=0;strcpy(cb_bundle.revision,"new-cache");cb_key("action",false);assert(!mode&&cb_selected==2&&!requests&&!sends);}
 else if(!strcmp(test,"home-task-read")){home_card();strcpy(cb_bundle.pages[0].thread_id,"task-a");cb_displayed=cb_bundle.pages[0];cb_bundle.pages[3].detail=0;cb_key("action",false);paint();cb_key("action",false);assert(!mode&&cb_selected==3&&cb_bundle.pages[3].appearance==(CB_TASK|CB_TASK_RUNNING)&&!requests&&!sends);}
 else if(!strcmp(test,"home-long")){home_card();cb_key("back",false);hold_side("right");assert(!mode&&cb_selected==1&&!requests&&!sends);}
 else if(!strcmp(test,"home-back")){home_card();cb_key("back",false);paint();cb_key("back",false);assert(!mode&&cb_selected==0&&!requests&&!sends);}
 else if(!strcmp(test,"home-standby")){home_card();test_waking=true;cb_key("action",false);assert(!mode&&!requests&&!sends);cb_key("action",false);assert(mode==2&&job==LIST&&!requests&&!sends);}
 else assert(false);
 printf("PASS real dispatch/panel/recording UI: %s (injected HTTP; no hardware acceptance)\n",test);return 0;
}

/* Fixture has no updater or alternate boot slots. */
bool cb_ota_key(const char *key,bool held,bool remote){(void)key;(void)held;(void)remote;return false;}
const char *cb_ota_start(const char *url){(void)url;return NULL;}
