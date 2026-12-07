/* Production provisioning endpoint/state controller with injected RF, transport
 * and persistence outcomes.
 * No radio or credential fixture here can claim physical BLE acceptance. */
#define CB_TEST_LOCKS 1
#include "../main/phone_setup.c"
#include <assert.h>
SemaphoreHandle_t cb_lock=(void *)1;
atomic_bool cb_record_active,cb_rec_pressed,cb_audio_unsaved,cb_reconfiguring,cb_display_busy;
char cb_hardware_id[33]="001122334455",cb_boot_id[33]="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
int protocomm_security1;
static uint64_t now=1000;
static unsigned trial_calls,restore_calls,profile_writes,transport_stops,ids,work_count;
static uint32_t stored_revision=4;
static bool radio_ok=true,restore_ok=true,ap_ready;
static bool start_radio_ok=true,ble_start_ok=true,qr_ok=true;
static const char *persist_error;
static protocomm_t pc;
static wifi_ap_record_t actual_ap;
static esp_netif_t station={0};static esp_netif_ip_info_t actual_ip;
static phone_handler_t handler;
static bool ui_locked,mutate_qr,checking_ble;
static unsigned qr_draws;
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned guide_draws;
#endif
static unsigned scan_prepares;
static char drawn_text[4096];
static unsigned render(void);
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){(void)ticks;assert(h==cb_lock&&!ui_locked);ui_locked=true;return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){assert(h==cb_lock&&ui_locked);ui_locked=false;}
uint64_t cb_now(void){return now;}
bool cb_power_shutting_down(void){return false;}
bool cb_nearby_active(void){return false;}
void cb_error(const char *text){(void)text;}
void cb_pm_work_begin(void){work_count++;}
void cb_pm_work_end(void){assert(work_count);work_count--;}
void cb_pm_activity(void){}
void esp_fill_random(void *target,size_t size){memset(target,++ids,size);}
bool cb_nearby_radio_begin_phone(void){return start_radio_ok;}
bool cb_nearby_radio_end(bool resume){(void)resume;return restore_ok;}
bool cb_nearby_radio_scan_ready(void){scan_prepares++;return radio_ok;}
bool cb_nearby_radio_trial_restore(void){restore_calls++;ap_ready=false;actual_ip.ip.addr=0;return restore_ok;}
bool cb_nearby_radio_trial(const char *ssid,const char *password){assert(!strcmp(password,"test-password"));trial_calls++;memset(&actual_ap,0,sizeof(actual_ap));strcpy((char *)actual_ap.ssid,ssid);memset(actual_ap.bssid,1,6);ap_ready=false;actual_ip.ip.addr=0;return radio_ok;}
const char *cb_wifi_profiles_preflight(const char *ssid,const char *password,uint32_t expected){if(expected!=stored_revision)return "profile_revision_conflict";return !ssid[0]||strlen(ssid)>32||strlen(password)<8?"invalid_configuration":NULL;}
static bool saved_profile_available;
bool cb_wifi_profiles_load(cb_wifi_profiles_t *p){
 memset(p,0,sizeof(*p));p->revision=stored_revision;
 if(saved_profile_available){
  p->count=1;strcpy(p->profiles[0].ssid,"Hotspot-A");strcpy(p->profiles[0].password,"test-password");
 }
 return true;
}
const char *cb_wifi_profiles_upsert(const char *ssid,const char *password,uint32_t expected,uint32_t *out,int *index){assert(!strcmp(ssid,(char *)actual_ap.ssid)&&!strcmp(password,"test-password"));assert(phase==SAVING&&has_ip&&actual_ip.ip.addr&&expected==stored_revision);profile_writes++;if(persist_error){if(!strcmp(persist_error,"persistence_uncertain"))cb_reconfiguring=true;return persist_error;}*out=++stored_revision;*index=1;return NULL;}
const char *cb_wifi_scan_collect(cb_wifi_network_t *out,size_t capacity,size_t *count,bool (*cancel)(void *),void *ctx){assert(capacity==20&&!cancel(ctx));memset(out,0,sizeof(*out));strcpy(out[0].ssid,"Hotspot-A");out[0].rssi=-40;out[0].security="personal";*count=1;return NULL;}
int esp_wifi_sta_get_ap_info(wifi_ap_record_t *out){if(!ap_ready)return ESP_FAIL;*out=actual_ap;return ESP_OK;}
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key){assert(!strcmp(key,"WIFI_STA_DEF"));return &station;}
int esp_netif_get_ip_info(esp_netif_t *n,esp_netif_ip_info_t *out){assert(n==&station);*out=actual_ip;return ESP_OK;}
int esp_event_handler_instance_register(esp_event_base_t b,int32_t id,void (*fn)(void *,esp_event_base_t,int32_t,void *),void *arg,esp_event_handler_instance_t *out){assert((b==WIFI_EVENT||b==IP_EVENT)&&id==ESP_EVENT_ANY_ID&&fn==wifi_event&&!arg);*out=(void *)1;return ESP_OK;}
int esp_event_handler_instance_unregister(esp_event_base_t b,int32_t id,esp_event_handler_instance_t h){(void)b;(void)id;assert(h);return ESP_OK;}
protocomm_t *protocomm_new(void){return &pc;}
void protocomm_delete(protocomm_t *p){assert(p==&pc);}
int protocomm_set_security(protocomm_t *p,const char *name,const void *security,const void *cfg){(void)security;assert(p==&pc&&!strcmp(name,"prov-session")&&cfg);return ESP_OK;}
int protocomm_add_endpoint(protocomm_t *p,const char *name,phone_handler_t fn,void *arg){assert(p==&pc&&!strcmp(name,"continue-config")&&!arg);handler=fn;return ESP_OK;}
int protocomm_ble_start(protocomm_t *p,const protocomm_ble_config_t *cfg){assert(p==&pc&&cfg->nu_lookup_count==2);return ble_start_ok?ESP_OK:ESP_FAIL;}
int protocomm_ble_stop(protocomm_t *p){assert(p==&pc);transport_stops++;return ESP_OK;}
int protocomm_httpd_stop(protocomm_t *p){(void)p;return ESP_OK;}
bool cb_phone_qr_encode(const char *hardware,const char *proof,uint8_t out[CB_PHONE_QR_BYTES]){assert(!strcmp(hardware,cb_hardware_id)&&strlen(proof)==32);memset(out,1,CB_PHONE_QR_BYTES);return qr_ok;}
void cb_phone_qr_draw(uint8_t *frame,const uint8_t *qr){assert(!ui_locked&&qr[0]==1);qr_draws++;frame[252*66]&=0x7f;if(mutate_qr){mutate_qr=false;xSemaphoreTake(cb_lock,1);phase=AWAITING;revision++;memset(setup_qr,0,sizeof(setup_qr));xSemaphoreGive(cb_lock);}assert(qr[0]==1);}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_phone_wifi_guide_qr_draw(uint8_t *frame,unsigned x,unsigned y,unsigned side){
 assert(!ui_locked&&x>=320&&y>=252+320&&x+side<=528&&y+side<=690+66);
 guide_draws++;frame[y*66+x/8]&=0x7f;return true;
}
#endif
void cb_ui_ascii_text(uint8_t *frame,const char *text,unsigned x,unsigned y){(void)frame;assert(!ui_locked&&x+strlen(text)*16<=528&&y<792);if(checking_ble){assert(!strstr(text,"test-password"));char prefix[17];memcpy(prefix,pop,16);prefix[16]=0;assert(!prefix[0]||!strstr(text,prefix));}assert(strlen(drawn_text)+strlen(text)+2<sizeof(drawn_text));strcat(drawn_text,text);strcat(drawn_text,"\n");}
static cJSON *request(const char *json){uint8_t *out=NULL;ssize_t size=0;assert(handler(0,(const uint8_t *)json,(ssize_t)strlen(json),&out,&size,NULL)==ESP_OK&&out&&size<=512);cJSON *value=cJSON_Parse((char *)out);assert(value);assert(!strstr((char *)out,"test-password"));free(out);return value;}
static void close_setup(void){now+=1001;cb_phone_setup_end();assert(!cb_phone_setup_active()&&!channel&&!work_count);uncertain=false;cb_reconfiguring=false;}
static void reset(void){if(active||channel||ending)close_setup();now+=1000;trial_calls=restore_calls=profile_writes=transport_stops=scan_prepares=0;radio_ok=restore_ok=start_radio_ok=ble_start_ok=qr_ok=true;persist_error=NULL;ap_ready=false;stored_revision=4;cb_rec_pressed=cb_record_active=cb_audio_unsaved=cb_display_busy=false;cb_reconfiguring=false;assert(!cb_phone_setup_begin());}
static unsigned stage_network(void){cJSON *reply=request("{\"op\":\"stage\",\"hardwareId\":\"001122334455\",\"ssid\":\"Hotspot-A\",\"password\":\"test-password\"}");assert(!cJSON_HasObjectItem(reply,"error")&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(reply,"phase")),"awaiting_confirmation"));assert(strlen(cJSON_GetStringValue(cJSON_GetObjectItem(reply,"attemptId")))==32);cJSON_Delete(reply);return render();}
static void connected_event(void){wifi_event_sta_connected_t e={.ssid_len=9};memcpy(e.ssid,"Hotspot-A",9);memset(e.bssid,1,6);ap_ready=true;wifi_event(NULL,WIFI_EVENT,WIFI_EVENT_STA_CONNECTED,&e);}
static void ip_event(uint32_t address){ip_event_got_ip_t e={.esp_netif=&station};e.ip_info.ip.addr=address;wifi_event(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,&e);}
static void fresh_ip(void){wifi_event(NULL,WIFI_EVENT,WIFI_EVENT_STA_START,NULL);connected_event();actual_ip.ip.addr=123;ip_event(123);}
static unsigned render(void){uint8_t *guarded=malloc(CB_FRAME_BYTES+32);assert(guarded);memset(guarded,0xa5,CB_FRAME_BYTES+32);drawn_text[0]=0;checking_ble=ble_started;unsigned result=cb_phone_setup_frame(guarded+16);for(unsigned i=0;i<16;i++)assert(guarded[i]==0xa5&&guarded[16+CB_FRAME_BYTES+i]==0xa5);unsigned ink=0;for(unsigned i=0;i<CB_FRAME_BYTES;i++)if(guarded[16+i]!=255)ink++;assert(ink);free(guarded);checking_ble=false;return result;}
static void frame_tests(void){
 reset();unsigned before=qr_draws;
 for(unsigned p=READY;p<=RESTARTING;p++){
  phase=p;uncertain=p==FAILED;strcpy(candidate_ssid,"Hotspot-A");unsigned expected=++revision;
#ifdef CB_BOARD_V3_NON_TOUCH
  unsigned guide_before=guide_draws;
#endif
  assert(render()==expected&&phase==p&&revision==expected&&!profile_writes&&!trial_calls);
#ifdef CB_BOARD_V3_NON_TOUCH
  assert(guide_draws==guide_before+(p==READY));
#endif
 }
 assert(qr_draws==before+1);
 phase=READY;unsigned expected=++revision;mutate_qr=true;assert(render()==expected&&revision==expected+1&&phase==AWAITING);close_setup();
 reset();phase=AWAITING;strcpy(candidate_ssid,"网络网络网络网络网络xy");assert(strlen(candidate_ssid)==32);char expected_hex[65];for(unsigned i=0;i<32;i++)snprintf(expected_hex+2*i,3,"%02x",(unsigned char)candidate_ssid[i]);render();for(unsigned offset=0;offset<64;offset+=28){char part[29];snprintf(part,sizeof(part),"%.28s",expected_hex+offset);assert(strstr(drawn_text,part));}close_setup();
 puts("PASS phone view: seven phases render outside UI lock, opaque QR snapshot survives a concurrent revision, bounds hold, no plaintext proof/password, complete 32-byte SSID hex confirmation");
}
static void startup_diagnostics(void){
 const char *stages[]={"radio","ble","qr"};
 for(unsigned i=0;i<3;i++){
  reset();close_setup();start_radio_ok=i!=0;ble_start_ok=i!=1;qr_ok=i!=2;
  assert(cb_phone_setup_begin()&&!active&&!channel&&!work_count&&!pop[0]&&!candidate_password[0]);
  cJSON *out=cJSON_CreateObject();cb_phone_setup_usb_status(out);const cJSON *value=cJSON_GetObjectItem(out,"phoneSetup");
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(value,"stage")),stages[i]));
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(value,"lastResult")),"failed"));
  assert(!cJSON_IsTrue(cJSON_GetObjectItem(value,"active"))&&cJSON_GetObjectItem(value,"attempts")->valueint>0);
  assert(cJSON_GetArraySize(value)==5);cJSON_Delete(out);
 }
 reset();close_setup();cJSON *out=cJSON_CreateObject();cb_phone_setup_usb_status(out);
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(out,"phoneSetup"),"lastResult")),"ready"));cJSON_Delete(out);
 puts("PASS startup diagnostics: radio/BLE/QR failure retained after secret scrubbing and lease cleanup, successful start retained separately from active/display proof");
}
int main(void){
 frame_tests();
 startup_diagnostics();
 reset();
 cJSON *saved_retry=request("{\"op\":\"reconnect_saved\"}");
 assert(phase==READY&&cJSON_IsTrue(cJSON_GetObjectItem(saved_retry,"reconnectSaved")));
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(saved_retry,"failureReason")),"no_saved_network"));
 cJSON_Delete(saved_retry);
 saved_profile_available=true;
 saved_retry=request("{\"op\":\"reconnect_saved\"}");
 assert(phase==AWAITING&&!trial_calls&&!profile_writes);
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(saved_retry,"ssidHex")),"486f7473706f742d41"));
 cJSON_Delete(saved_retry);
 unsigned saved_visible=render();
 assert(cb_phone_setup_commit(saved_visible-1)&&!trial_calls);
 assert(!cb_phone_setup_commit(saved_visible)&&trial_calls==1);
 fresh_ip();cb_phone_setup_tick();cb_phone_setup_tick();
 assert(phase==CONNECTED&&saved&&profile_writes==1&&!candidate_password[0]);
 saved_profile_available=false;close_setup();
 puts("PASS saved Wi-Fi reconnect: no plaintext, no trial until physical confirmation, verified IP and persisted result");
 reset();cJSON *lazy=request("{\"op\":\"status\"}");cJSON_Delete(lazy);assert(!scan_prepares&&!trial_calls&&!profile_writes);
 unsigned manual=stage_network();assert(!scan_prepares&&!trial_calls&&!profile_writes);assert(!cb_phone_setup_commit(manual)&&trial_calls==1);close_setup();
 reset();radio_ok=false;lazy=request("{\"op\":\"scan\"}");assert(scan_prepares==1&&phase==READY&&!trial_calls&&!profile_writes&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(lazy,"failureReason")),"scan_failed"));cJSON_Delete(lazy);close_setup();
 puts("PASS lazy Wi-Fi admission: status/QR/manual candidate do not scan or connect; only actual phone scan or shown physical trial; scan failure preserves BLE ready and stored profiles");
 reset();cJSON *r=request("{\"op\":\"scan\"}");assert(cJSON_GetArraySize(cJSON_GetObjectItem(r,"networks"))==1&&cJSON_GetObjectItem(r,"provisioningVersion")->valueint==2);cJSON_Delete(r);
 unsigned visible=stage_network();assert(cb_phone_setup_commit(visible-1)&&!trial_calls&&!profile_writes);assert(!cb_phone_setup_commit(visible)&&trial_calls==1&&phase==CONNECTING&&!cb_phone_setup_restart_ready());
 // Old lease, old/missing CONNECTED, mismatched AP and mismatched GOT_IP cannot commit.
 actual_ip.ip.addr=123;ip_event(123);cb_phone_setup_tick();assert(!profile_writes);
 connected_event();ip_event(123);cb_phone_setup_tick();assert(!profile_writes);
 wifi_event(NULL,WIFI_EVENT,WIFI_EVENT_STA_START,NULL);connected_event();ip_event(456);cb_phone_setup_tick();assert(!profile_writes);
 fresh_ip();unsigned rev=revision;cb_phone_setup_tick();assert(phase==SAVING&&revision==rev+1&&!profile_writes);cb_display_busy=true;cb_phone_setup_tick();assert(!profile_writes);cb_display_busy=false;cb_phone_setup_tick();assert(phase==CONNECTED&&saved&&profile_writes==1&&profile_revision==5&&profile_index==1&&!candidate_password[0]);
 r=request("{\"op\":\"status\"}");assert(cJSON_IsTrue(cJSON_GetObjectItem(r,"saved"))&&cJSON_IsTrue(cJSON_GetObjectItem(r,"hasIpv4")));cJSON_Delete(r);
 assert(!cb_phone_setup_restart_ready());now+=14999;assert(!cb_phone_setup_restart_ready());now++;assert(!cb_phone_setup_restart_ready()&&phase==RESTARTING);now+=1001;assert(cb_phone_setup_restart_ready());close_setup();
 puts("PASS phone trial: shown-only Action, no immediate reboot, old IP/AP events rejected, display-busy save deferral, readback then 15s result grace");
 reset();visible=stage_network();assert(!cb_phone_setup_commit(visible));wifi_event(NULL,WIFI_EVENT,WIFI_EVENT_STA_START,NULL);wifi_event_sta_disconnected_t d={.reason=202};wifi_event(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,&d);cb_phone_setup_tick();assert(phase==FAILED&&!saved&&!profile_writes&&restore_calls==1&&!candidate_password[0]);
 r=request("{\"op\":\"status\"}");assert(!cJSON_HasObjectItem(r,"error")&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"failureReason")),"connection_failed"));cJSON_Delete(r);char old_attempt[33];strcpy(old_attempt,attempt);r=request("{\"op\":\"retry\"}");assert(phase==READY&&!attempt[0]&&!candidate_ssid[0]);cJSON_Delete(r);stage_network();assert(strcmp(old_attempt,attempt));close_setup();
 reset();visible=stage_network();stored_revision++;assert(!cb_phone_setup_commit(visible));assert(phase==FAILED&&!trial_calls&&!profile_writes&&!cb_reconfiguring);close_setup();
 reset();visible=stage_network();now=setup_until-1;assert(!cb_phone_setup_commit(visible));now+=45000;cb_phone_setup_tick();assert(active&&phase==FAILED&&!saved&&!profile_writes);r=request("{\"op\":\"finish\"}");assert(phase==RESTARTING&&!cJSON_IsTrue(cJSON_GetObjectItem(r,"saved")));cJSON_Delete(r);now+=1001;cb_phone_setup_tick();assert(!active&&!channel&&!cb_phone_setup_restart_ready());
 puts("PASS phone failure: auth/disconnect restores old radio, fresh retry/attempt, profile CAS, late Action gets bounded trial result, failed finish cannot mean saved");
 reset();visible=stage_network();assert(!cb_phone_setup_commit(visible));fresh_ip();cb_phone_setup_tick();now=trial_until-1;cb_phone_setup_tick();assert(saved&&phase==CONNECTED);now=trial_until+15000;cb_phone_setup_tick();assert(active);assert(!cb_phone_setup_restart_ready()&&phase==RESTARTING);now+=1001;cb_phone_setup_tick();assert(cb_phone_setup_restart_ready());close_setup();
 reset();visible=stage_network();assert(!cb_phone_setup_commit(visible));wifi_event(NULL,WIFI_EVENT,WIFI_EVENT_STA_START,NULL);wifi_event(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,&d);cb_phone_setup_tick();radio_ok=false;r=request("{\"op\":\"retry\"}");assert(phase==FAILED&&uncertain&&cb_reconfiguring&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"failureReason")),"radio_restore_failed"));cJSON_Delete(r);r=request("{\"op\":\"finish\"}");cJSON_Delete(r);now+=1001;assert(cb_phone_setup_restart_ready());close_setup();
 puts("PASS terminal edges: save at trial deadline still reboots after polling grace; failed retry radio requires restart and blocks further capture");
 reset();visible=stage_network();assert(!cb_phone_setup_commit(visible));fresh_ip();cb_phone_setup_tick();assert(phase==SAVING&&!profile_writes);cb_phone_setup_end();cb_phone_setup_tick();assert(!active&&!profile_writes&&!candidate_password[0]);now+=1000;cb_phone_setup_tick();assert(!channel&&!work_count);
 puts("PASS phone cancellation: ending a SAVING attempt before its write tick preserves profiles and scrubs candidate credentials");
 reset();visible=stage_network();assert(!cb_phone_setup_commit(visible));fresh_ip();cb_phone_setup_tick();persist_error="persistence_uncertain";cb_phone_setup_tick();assert(phase==FAILED&&uncertain&&cb_reconfiguring&&!saved);r=request("{\"op\":\"retry\"}");assert(cJSON_HasObjectItem(r,"error"));cJSON_Delete(r);r=request("{\"op\":\"finish\"}");assert(phase==RESTARTING&&!saved);cJSON_Delete(r);now+=1001;assert(cb_phone_setup_restart_ready());close_setup();
 reset();visible=stage_network();assert(!cb_phone_setup_commit(visible));cb_record_active=true;cb_phone_setup_tick();assert(!active&&!pop[0]&&!candidate_password[0]);now+=1000;cb_phone_setup_tick();assert(!channel&&!work_count);cb_record_active=false;
 reset();r=request("{\"op\":\"stage\",\"hardwareId\":\"001122334455\",\"ssid\":\"Hotspot-A\\u0000other\",\"password\":\"test-password\"}");assert(cJSON_HasObjectItem(r,"error")&&phase==READY);cJSON_Delete(r);close_setup();
 puts("PASS phone safety: uncertain persistence locks capture until reboot; REC cancels and scrubs secrets; decoded-NUL cannot change exact SSID");return 0;
}
