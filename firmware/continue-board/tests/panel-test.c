#define CB_TEST_LOCKS 1
#include "../main/device_panel.c"
#include <assert.h>
SemaphoreHandle_t cb_lock=(void *)1;
atomic_bool cb_record_active,cb_reconfiguring,cb_display_busy;
cb_page_t cb_displayed;cb_bundle_t cb_bundle;bool cb_display_valid;int cb_selected=CB_BUILTIN_HOME,cb_display_requested=-1;char cb_hardware_id[33]="001122334455";
static unsigned locked;
/* This settings fixture has no painted source framebuffer. The production
 * snapshot path is covered by display-orientation and handoff-navigation. */
bool cb_display_copy_handoff_locked(uint8_t *out,const cb_page_t *source,const char *rev){
 (void)out;assert(locked&&source&&rev);return false;
}
static bool local_home_visible;
bool cb_display_home_shown_locked(void){assert(locked);return local_home_visible;}
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){(void)h;(void)ticks;assert(!locked);locked=1;return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){(void)h;assert(locked);locked=0;}
uint64_t cb_now(void){return 1000;}
void cb_imu_view_locked(cb_imu_view_t *out){assert(locked);*out=(cb_imu_view_t){.state="starting"};}
void cb_diagnostics_action_locked(cb_diag_row_t action){(void)action;assert(!"settings fixture must not activate diagnostics");}
void cb_diagnostics_view_locked(cb_diag_storage_t *storage,cb_diag_light_t *light,cb_diag_result_t *result){
 assert(locked);*storage=(cb_diag_storage_t){"unknown","unknown",0,0};
 *light=(cb_diag_light_t){0};*result=CB_DIAG_NONE;
}
void cb_id(char out[33]){memset(out,'a',32);out[32]=0;}
bool cb_network_owner(char out[65]){out[0]=0;return true;}
char cb_display_revision[CB_REVISION],cb_notice[40];
bool cb_display_context_valid;
static unsigned bookshelf_opens;
bool cb_books_key(const char *key,bool held){assert(!locked&&!strcmp(key,"books")&&!held);bookshelf_opens++;return true;}
atomic_bool cb_rec_pressed,cb_wifi_ready;
bool cb_pm_idle(void){return false;}
const cb_cloud_config_t *cb_cloud_config(void){static const cb_cloud_config_t config={0};return &config;}
bool cb_cloud_enabled(void){return false;}
bool cb_power_shutting_down(void){return false;}
void cb_pm_activity(void){}
const char *cb_ota_start(const char *url){(void)url;assert(!"settings fixture must not start an update");return NULL;}
bool cb_display_activity(void){return true;}
void vTaskDelay(uint32_t ms){(void)ms;}
int xTaskCreate(void (*fn)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **handle){(void)fn;(void)name;(void)stack;(void)arg;(void)priority;*handle=(void *)1;return 1;}
void esp_restart(void){assert(!"test never reboots");}
bool cb_settings_local_only(void){return false;}
bool cb_settings_upload_paused(void){return false;}
bool cb_record_ui_browse_locked(void){return false;}
const char *cb_settings_set(bool p,bool l){(void)p;(void)l;return "test";}
const char *cb_settings_receiver(bool c){(void)c;return "test";}
static bool test_phone_active,test_phone_confirmable,test_phone_saving;
static unsigned test_phone_revision,test_phone_writes,test_phone_closes;
bool cb_phone_setup_active(void){return test_phone_active;}
bool cb_phone_setup_confirmable_locked(void){return test_phone_active&&test_phone_confirmable;}
bool cb_phone_setup_restart_ready(void){return false;}
unsigned cb_phone_setup_revision(void){return test_phone_revision;}
void cb_phone_setup_tick(void){if(test_phone_active&&test_phone_saving){test_phone_writes++;test_phone_saving=false;}}
void cb_phone_setup_end(void){test_phone_active=false;test_phone_saving=false;test_phone_closes++;}
const char *cb_phone_setup_begin(void){return "test";}
const char *cb_phone_setup_commit(unsigned r){assert(r==test_phone_revision&&test_phone_active);test_phone_confirmable=false;return NULL;}
unsigned cb_phone_setup_frame(uint8_t *f){(void)f;return test_phone_revision;}
void cb_ui_ascii_text(uint8_t *f,const char *s,unsigned x,unsigned y){(void)f;(void)s;(void)x;(void)y;}
void cb_action_request(const cb_page_t *p,const char *operation_id){(void)operation_id;(void)p;assert(!"keys may only enqueue a selected handoff");}
cJSON *cb_status(void){return NULL;}
cJSON *cb_network_ui_request(esp_http_client_method_t m,const char *p,const cJSON *b,size_t cap,int *status){(void)m;(void)p;(void)b;(void)cap;*status=-1;return NULL;}
cJSON *cb_network_ui_prepare(esp_http_client_method_t m,const char *p,const cJSON *b,size_t cap,int *status){return cb_network_ui_request(m,p,b,cap,status);}
int mbedtls_sha256(const unsigned char *i,size_t s,unsigned char *o,int mode){(void)i;(void)s;(void)o;(void)mode;return -1;}
int mbedtls_base64_decode(unsigned char *o,size_t s,size_t *n,const unsigned char *i,size_t len){(void)o;(void)s;(void)n;(void)i;(void)len;return -1;}
int main(int argc,char **argv){
 assert(cb_panel_start());uint8_t frame[CB_FRAME_BYTES];
 cb_selected=0;local_home_visible=true;
 assert(cb_panel_key("back",false,false)&&cb_panel_active());
 assert(cb_panel_key("back",false,false)&&!cb_panel_active());
 cb_selected=CB_BUILTIN_HOME;cb_display_requested=-1;local_home_visible=false;
 assert(!cb_panel_key("action",false,true)&&!cb_panel_active());assert(cb_panel_key("action",false,false)&&cb_panel_active());
 assert(cb_panel_key("right",false,false)&&choice==0);unsigned seen=cb_panel_frame(frame);assert(seen&&frame[0]==255);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(seen);xSemaphoreGive(cb_lock);
 assert(cb_panel_key("right",false,true)&&choice==0);for(unsigned n=0;n<3;n++){cb_panel_key("right",false,false);seen=cb_panel_frame(frame);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(seen);xSemaphoreGive(cb_lock);}assert(choice==3);
 if(argc>1){FILE *out=fopen(argv[1],"wb");assert(out);assert(fwrite(frame,1,sizeof(frame),out)==sizeof(frame));fclose(out);}
 cb_display_busy=true;cb_panel_key("action",false,false);assert(job==NONE);cb_display_busy=false;cb_panel_key("action",false,false);assert(job==POLICY);cb_panel_cancel();assert(!cb_panel_active()&&job==NONE);
 /* The merged Home menu retains a visible Bookshelf and actual-paint gating. */
 cb_display_requested=-1;assert(cb_panel_key("action",false,false)&&mode==4);seen=cb_panel_frame(frame);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(seen);xSemaphoreGive(cb_lock);
 for(unsigned n=0;n<5;n++){cb_panel_key("right",false,false);if(n<4){seen=cb_panel_frame(frame);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(seen);xSemaphoreGive(cb_lock);}}
 assert(choice==5);cb_panel_key("action",false,false);assert(!bookshelf_opens&&cb_panel_active());
 seen=cb_panel_frame(frame);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(seen);xSemaphoreGive(cb_lock);
 if(argc>2){FILE *out=fopen(argv[2],"wb");assert(out);assert(fwrite(frame,1,sizeof(frame),out)==sizeof(frame));fclose(out);}
 cb_panel_key("action",false,true);assert(!bookshelf_opens&&cb_panel_active());
 cb_panel_key("action",false,false);assert(bookshelf_opens==1&&!cb_panel_active()&&job==NONE);
 cb_page_t source={.detail=0};strcpy(source.id,"frame_a");strcpy(source.thread_id,"note_a");strcpy(source.context.thread_id,"note_a");cb_panel_handoff(&source,"revision_a");assert(mode==2&&count==1&&job==LAN_OPEN);cb_context_t capture;assert(cb_panel_capture_context(&capture)&&!strcmp(capture.thread_id,"note_a")&&!strcmp(capture.frame_id,"frame_a"));
 char frozen_id[33];strcpy(frozen_id,selection);job=RESULT;
 cb_panel_lan_receipt("other-operation","opened");assert(job==RESULT);
 cb_panel_lan_receipt(frozen_id,"unknown");assert(job==NONE&&retry_job==LAN_OPEN&&label==UNCONFIRMED);
 seen=cb_panel_frame(frame);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(seen);xSemaphoreGive(cb_lock);
 cb_panel_key("action",false,true);assert(job==NONE);cb_panel_key("action",false,false);assert(job==LAN_OPEN&&!strcmp(frozen_id,selection));
 cb_panel_cancel();assert(!cb_panel_capture_context(&capture));
 /* Once the candidate is actually shown, Action accepts a trial. A Back
    already received in SAVING must be processed before its next write tick. */
 test_phone_active=test_phone_confirmable=true;test_phone_revision=7;mode=3;job=NONE;revision++;phone_shown=0;
 cb_panel_key("action",false,false);assert(job==NONE);
 seen=cb_panel_frame(frame);xSemaphoreTake(cb_lock,1);cb_panel_shown_locked(seen);xSemaphoreGive(cb_lock);
 cb_panel_key("action",false,false);assert(job==WIFI_COMMIT);assert(!cb_phone_setup_commit(phone_shown));job=NONE;
 test_phone_saving=true;cb_panel_key("back",false,false);assert(!mode);phone_step();assert(!test_phone_writes&&test_phone_closes==1&&!test_phone_active);
 test_phone_active=test_phone_saving=true;mode=3;phone_step();assert(test_phone_writes==1&&test_phone_closes==1&&test_phone_active);cb_panel_cancel();phone_step();
 puts("PASS phone panel: actual-shown Action gating; Back before SAVING tick cancels with zero writes; normal save still advances");
 puts("PASS panel: physical-only settings, actual shown revision gating, busy exclusion, chosen terminal before send, frozen REC context and cancellation; no real hardware");
}
