/* Temporary encrypted provisioning. Candidate credentials stay RAM-only until
 * a fresh matching AP/IP event and a verified profile commit both complete. */
#include "phone_setup.h"
#include "nearby_radio.h"
#include "nearby.h"
#include "power_control.h"
#include "power_idle.h"
#include "network_config.h"
#include "network_profiles.h"
#include "wifi_scan.h"
#include "wifi_json.h"
#include "record_ui.h"
#include "protocomm.h"
#include "protocomm_httpd.h"
#include "protocomm_security1.h"
#include "sdkconfig.h"
#include "phone_setup_contract.generated.h"
#include "phone_qr.h"
#include "phone_setup_view.h"
#include "phone_boot_trace.h"
#if CONFIG_BT_NIMBLE_ENABLED
#include "protocomm_ble.h"
#endif
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_random.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_system.h"
#endif

enum {READY,AWAITING,CONNECTING,SAVING,CONNECTED,FAILED,RESTARTING};
static const char *phases[]={"ready","awaiting_confirmation","connecting","saving","connected","failed","restarting"};
static protocomm_t *channel;
static bool leased,http_started,ble_started,work,events_wifi,events_ip,ending;
static atomic_bool active;
static atomic_uint in_flight;
static unsigned revision,phase,generation;
static uint64_t until,setup_until,trial_until,restart_at,close_at,last_endpoint;
static char ap_name[33],ap_password[65],pop[33],candidate_ssid[33],candidate_password[65],ssid_hex[65],attempt[33];
static bool saved,has_ip,saw_start,saw_connected,got_ip,trial_failed,uncertain;
static uint8_t trial_bssid[6];
static uint32_t profile_revision;static int profile_index=-1;
static const char *failure_reason;
static protocomm_security1_params_t params;
static esp_event_handler_instance_t wifi_handler,ip_handler;
static cb_wifi_network_t scan_rows[20];static size_t scan_count;
static uint8_t setup_qr[CB_PHONE_QR_BYTES];
static _Atomic(const char *) startup_stage="idle";
static atomic_uint startup_attempts,startup_result;
static const char *const startup_stages[]={"idle","admission","busy","unsaved_audio","radio","wifi_event","ip_event","channel","ble","qr","security","endpoint","ready"};
_Static_assert(sizeof(startup_stages)/sizeof(*startup_stages)==CB_PHONE_BOOT_STAGES,"RTC stage layout");
static cb_phone_boot_trace_t previous_startup;
#ifdef ESP_PLATFORM
RTC_NOINIT_ATTR static cb_phone_boot_trace_t retained_startup;
#endif
void cb_phone_setup_boot_diagnostics_init(void){
#ifdef ESP_PLATFORM
 static bool loaded;if(loaded)return;loaded=true;
 esp_reset_reason_t reason=esp_reset_reason();
 if((reason==ESP_RST_INT_WDT||reason==ESP_RST_TASK_WDT||reason==ESP_RST_PANIC||reason==ESP_RST_WDT)&&cb_phone_boot_valid(&retained_startup))previous_startup=retained_startup;
 __atomic_store_n(&retained_startup.check,0,__ATOMIC_RELEASE);
#endif
}
static void startup_step(const char *stage){
 startup_stage=stage;
#ifdef ESP_PLATFORM
 cb_phone_boot_trace_t trace={0};
 for(unsigned i=1;i<CB_PHONE_BOOT_STAGES;i++)if(!strcmp(stage,startup_stages[i])){trace.stage=i;break;}
 trace.internal_free=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
 trace.dma_free=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
 trace.dma_largest=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
 __atomic_store_n(&retained_startup.check,0,__ATOMIC_RELEASE);
 retained_startup.stage=trace.stage;retained_startup.internal_free=trace.internal_free;
 retained_startup.dma_free=trace.dma_free;retained_startup.dma_largest=trace.dma_largest;
 __atomic_store_n(&retained_startup.check,cb_phone_boot_checksum(&trace),__ATOMIC_RELEASE);
#endif
}
void cb_phone_setup_usb_status(cJSON *out){
 static const char *results[]={"idle","starting","ready","failed"};
 cJSON *value=cJSON_AddObjectToObject(out,"phoneSetup");
 cJSON_AddNumberToObject(value,"version",1);cJSON_AddNumberToObject(value,"attempts",atomic_load(&startup_attempts));
 cJSON_AddStringToObject(value,"stage",atomic_load(&startup_stage));
 cJSON_AddStringToObject(value,"lastResult",results[atomic_load(&startup_result)]);cJSON_AddBoolToObject(value,"active",active);
 if(cb_phone_boot_valid(&previous_startup)){
  cJSON *previous=cJSON_AddObjectToObject(value,"previousBoot");cJSON_AddStringToObject(previous,"stage",startup_stages[previous_startup.stage]);
  cJSON_AddNumberToObject(previous,"internalFreeBytes",previous_startup.internal_free);cJSON_AddNumberToObject(previous,"dmaFreeBytes",previous_startup.dma_free);cJSON_AddNumberToObject(previous,"dmaLargestBlock",previous_startup.dma_largest);
 }
}
static void memory_trace(const char *stage){
#ifdef ESP_PLATFORM
 printf("CB_PHONE_MEMORY stage=%s internalFree=%u dmaFree=%u dmaLargest=%u\n",stage,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
 fflush(stdout);
#else
 (void)stage;
#endif
}
static void random_hex(char *s,unsigned n){uint8_t bytes[32];esp_fill_random(bytes,sizeof(bytes));for(unsigned i=0;i<n;i++)snprintf(s+2*i,3,"%02x",bytes[i]);memset(bytes,0,sizeof(bytes));}
static void set_phase(unsigned value){if(phase!=value){phase=value;revision++;}}
static bool fields(const cJSON *j,const char *const *names,unsigned count){unsigned seen=0;const cJSON *v=NULL;cJSON_ArrayForEach(v,j){unsigned i;for(i=0;i<count;i++)if(v->string&&!strcmp(v->string,names[i]))break;if(i==count||(seen&(1u<<i)))return false;seen|=1u<<i;}return seen==((1u<<count)-1);}
static void clear_candidate(void){memset(candidate_ssid,0,sizeof(candidate_ssid));memset(candidate_password,0,sizeof(candidate_password));memset(ssid_hex,0,sizeof(ssid_hex));memset(attempt,0,sizeof(attempt));profile_index=-1;}
static const char *profile_failure(const char *error){return !strcmp(error,"profile_revision_conflict")?"profile_changed":!strcmp(error,"wifi_profiles_full")?"profile_capacity":!strcmp(error,"persistence_uncertain")?"persistence_uncertain":"persistence_failed";}
static bool scan_cancel(void *unused){(void)unused;return !active||cb_record_active||cb_audio_unsaved||cb_power_shutting_down()||cb_now()>=until;}
static cJSON *scan_page(unsigned offset){
 cJSON *out=cJSON_CreateObject(),*list=cJSON_AddArrayToObject(out,"networks");
 if(!offset){scan_count=0;memset(scan_rows,0,sizeof(scan_rows));if(!cb_nearby_radio_scan_ready()){cJSON_AddStringToObject(out,"failureReason","scan_failed");return out;}const char *error=cb_wifi_scan_collect(scan_rows,20,&scan_count,scan_cancel,NULL);if(error)cJSON_AddStringToObject(out,"failureReason",!strcmp(error,"cancelled")?"cancelled":"scan_failed");}
 for(size_t i=offset;i<scan_count;i++){
  const cb_wifi_network_t *saved_row=&scan_rows[i];cJSON *r=cJSON_CreateObject();cJSON_AddStringToObject(r,"ssid",saved_row->ssid);cJSON_AddNumberToObject(r,"rssi",saved_row->rssi);
  bool supported=strcmp(saved_row->security,"unsupported")!=0;
  cJSON_AddBoolToObject(r,"supported",supported);cJSON_AddBoolToObject(r,"secured",strcmp(saved_row->security,"open")!=0);cJSON_AddItemToArray(list,r);if(ble_started)break;
 }
 if(ble_started)cJSON_AddNumberToObject(out,"nextOffset",offset+1<scan_count?(int)offset+1:-1);
 return out;
}
static bool matching_ap(const char *ssid,const uint8_t *bssid){wifi_ap_record_t ap={0};size_t n=strlen(ssid);return esp_wifi_sta_get_ap_info(&ap)==ESP_OK&&n&&n<=32&&!memcmp(ap.ssid,ssid,n)&&ap.ssid[n]==0&&(!bssid||!memcmp(ap.bssid,bssid,6));}
static void wifi_event(void *unused,esp_event_base_t base,int32_t id,void *data){
 (void)unused;char ssid[33];uint8_t bssid[6];unsigned gen;bool eligible,linked;
 xSemaphoreTake(cb_lock,portMAX_DELAY);eligible=active&&(phase==CONNECTING||phase==SAVING||phase==CONNECTED);gen=generation;strcpy(ssid,candidate_ssid);memcpy(bssid,trial_bssid,6);linked=saw_connected;xSemaphoreGive(cb_lock);
 if(!eligible)return;
 if(base==WIFI_EVENT&&(id==WIFI_EVENT_STA_STOP||id==WIFI_EVENT_STA_START)){
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(active&&phase==CONNECTING&&generation==gen){saw_start=id==WIFI_EVENT_STA_START;saw_connected=got_ip=has_ip=false;}xSemaphoreGive(cb_lock);return;
 }
 if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_CONNECTED){
  wifi_event_sta_connected_t *e=data;if(!e||e->ssid_len!=strlen(ssid)||memcmp(e->ssid,ssid,e->ssid_len)||!matching_ap(ssid,e->bssid))return;
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(active&&phase==CONNECTING&&generation==gen&&saw_start){memcpy(trial_bssid,e->bssid,6);saw_connected=true;got_ip=has_ip=false;}xSemaphoreGive(cb_lock);return;
 }
 if(base==IP_EVENT&&id==IP_EVENT_STA_GOT_IP){
  ip_event_got_ip_t *e=data;esp_netif_t *sta=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");esp_netif_ip_info_t current={0};
  if(!linked||!e||e->esp_netif!=sta||!e->ip_info.ip.addr||!matching_ap(ssid,bssid)||esp_netif_get_ip_info(sta,&current)!=ESP_OK||current.ip.addr!=e->ip_info.ip.addr)return;
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(active&&phase==CONNECTING&&generation==gen&&saw_start&&saw_connected){got_ip=has_ip=true;}xSemaphoreGive(cb_lock);return;
 }
 if((base==WIFI_EVENT&&id==WIFI_EVENT_STA_DISCONNECTED)||(base==IP_EVENT&&id==IP_EVENT_STA_LOST_IP)){
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(active&&generation==gen){if((phase==CONNECTING||phase==SAVING)&&saw_start&&(base==WIFI_EVENT||saw_connected))trial_failed=true;saw_connected=got_ip=has_ip=false;if(phase==CONNECTED){failure_reason="connection_failed";set_phase(RESTARTING);}}xSemaphoreGive(cb_lock);
 }
}
static void fail_trial(const char *reason){
 bool restored=cb_nearby_radio_trial_restore();xSemaphoreTake(cb_lock,portMAX_DELAY);
 has_ip=got_ip=saw_connected=false;memset(candidate_password,0,sizeof(candidate_password));failure_reason=restored?reason:"radio_restore_failed";
 if(!restored||!strcmp(reason,"persistence_uncertain")||!strcmp(reason,"radio_restore_failed")){uncertain=true;cb_reconfiguring=true;}
 set_phase(FAILED);xSemaphoreGive(cb_lock);
}
static bool stage_candidate(const char *ssid,const char *password,uint32_t expected){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool staged=active&&phase==READY&&cb_now()<setup_until;
 if(staged){
  clear_candidate();
  strcpy(candidate_ssid,ssid);strcpy(candidate_password,password);
  for(size_t i=0;i<strlen(ssid);i++)snprintf(ssid_hex+i*2,3,"%02x",(unsigned char)ssid[i]);
  random_hex(attempt,16);profile_revision=expected;
  failure_reason=NULL;saved=has_ip=uncertain=false;generation++;set_phase(AWAITING);
 }
 xSemaphoreGive(cb_lock);
 return staged;
}
static void status(cJSON *reply,bool scanning){
 cJSON_AddStringToObject(reply,"hardwareId",cb_hardware_id);cJSON_AddNumberToObject(reply,"version",1);cJSON_AddNumberToObject(reply,"provisioningVersion",2);
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 cJSON_AddStringToObject(reply,"phase",phases[phase]);cJSON_AddNumberToObject(reply,"revision",revision);cJSON_AddNumberToObject(reply,"expiresInMs",active&&cb_now()<until?(double)(until-cb_now()):0);
 cJSON_AddStringToObject(reply,"bootId",cb_boot_id);cJSON_AddStringToObject(reply,"ssidHex",ssid_hex);cJSON_AddStringToObject(reply,"attemptId",attempt);
 cJSON_AddBoolToObject(reply,"pendingConfirmation",phase==AWAITING);cJSON_AddBoolToObject(reply,"saved",saved);cJSON_AddBoolToObject(reply,"hasIpv4",has_ip);
 cJSON_AddStringToObject(reply,"wifiState",has_ip?"connected":phase==CONNECTING||phase==SAVING?"connecting":phase==FAILED||phase==RESTARTING?"error":"unconfigured");
 if(!scanning){cJSON_AddBoolToObject(reply,"reconnectSaved",true);cJSON_AddNumberToObject(reply,"profileRevision",profile_revision);if(profile_index>=0)cJSON_AddNumberToObject(reply,"profileIndex",profile_index);}
 if(failure_reason&&!cJSON_HasObjectItem(reply,"failureReason"))cJSON_AddStringToObject(reply,"failureReason",failure_reason);
 xSemaphoreGive(cb_lock);
}
static esp_err_t endpoint(uint32_t session,const uint8_t *input,ssize_t length,uint8_t **output,ssize_t *size,void *priv){
 (void)session;(void)priv;xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(!active||cb_now()>=until||length<=0||length>512||memchr(input,0,(size_t)length)){xSemaphoreGive(cb_lock);return ESP_ERR_INVALID_ARG;}
 atomic_fetch_add(&in_flight,1);xSemaphoreGive(cb_lock);char raw[513];memcpy(raw,input,(size_t)length);raw[length]=0;cJSON *j=cb_wifi_json_valid(raw)?cJSON_ParseWithOpts(raw,NULL,true):NULL;memset(raw,0,sizeof(raw));
 const char *op=cJSON_GetStringValue(cJSON_GetObjectItem(j,"op"));cJSON *reply=NULL;const char *error=NULL;bool scanning=false;
 static const char *single[]={"op"},*paged[]={"op","offset"},*stage[]={"op","hardwareId","ssid","password"};
 if(!cJSON_IsObject(j)||!op)error="invalid_request";
 else if(!strcmp(op,"status")&&fields(j,single,1))reply=cJSON_CreateObject();
 else if(!strcmp(op,"scan")&&(fields(j,single,1)||(ble_started&&fields(j,paged,2)))){
  const cJSON *offset=cJSON_GetObjectItemCaseSensitive(j,"offset");unsigned at=0;
  if(offset&&(!cJSON_IsNumber(offset)||offset->valuedouble<0||offset->valuedouble>19||offset->valuedouble!=(unsigned)offset->valuedouble))error="invalid_request";
  else if(phase!=READY)error="confirmation_pending";
  else{if(offset)at=(unsigned)offset->valuedouble;reply=scan_page(at);scanning=true;}
 }else if(!strcmp(op,"stage")&&fields(j,stage,4)){
  const char *hardware=cJSON_GetStringValue(cJSON_GetObjectItem(j,"hardwareId")),*ssid=cJSON_GetStringValue(cJSON_GetObjectItem(j,"ssid")),*pw=cJSON_GetStringValue(cJSON_GetObjectItem(j,"password"));
  if(!hardware||strcmp(hardware,cb_hardware_id)||!ssid||!pw||strlen(ssid)>32||strlen(pw)>64||!ssid[0])error="invalid_configuration";
  else if(cb_now()>=setup_until)error="expired";
  else if(phase!=READY)error="confirmation_pending";
  else{
   cb_wifi_profiles_t p;cb_wifi_profiles_load(&p);uint32_t expected=p.revision;memset(&p,0,sizeof(p));const char *check=cb_wifi_profiles_preflight(ssid,pw,expected);
   if(check){reply=cJSON_CreateObject();cJSON_AddStringToObject(reply,"failureReason",!strcmp(check,"invalid_configuration")?"invalid_configuration":profile_failure(check));}
   else if(!stage_candidate(ssid,pw,expected))error="expired";
  }
 }else if(!strcmp(op,"reconnect_saved")&&fields(j,single,1)){
  if(cb_now()>=setup_until)error="expired";
  else if(phase!=READY)error="confirmation_pending";
  else{
   cb_wifi_profiles_t profiles={0};
   if(!cb_wifi_profiles_load(&profiles)||!profiles.count||profiles.preferred>=profiles.count){
    reply=cJSON_CreateObject();cJSON_AddStringToObject(reply,"failureReason","no_saved_network");
   }else{
    const cb_wifi_profile_t *profile=&profiles.profiles[profiles.preferred];
    if(!stage_candidate(profile->ssid,profile->password,profiles.revision))error="expired";
   }
   /* Never serialize credentials, including in failures. */
   volatile uint8_t *secret=(volatile uint8_t *)&profiles;
   for(size_t i=0;i<sizeof(profiles);i++)secret[i]=0;
  }
 }else if(!strcmp(op,"retry")&&fields(j,single,1)){
  if(phase!=FAILED||uncertain||cb_now()>=setup_until)error="invalid_request";
  else if(!cb_nearby_radio_scan_ready()){fail_trial("radio_restore_failed");reply=cJSON_CreateObject();}
  else{xSemaphoreTake(cb_lock,portMAX_DELAY);clear_candidate();failure_reason=NULL;saved=has_ip=trial_failed=got_ip=saw_start=saw_connected=false;generation++;set_phase(READY);xSemaphoreGive(cb_lock);}
 }else if(!strcmp(op,"finish")&&fields(j,single,1)){
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(saved||uncertain){set_phase(RESTARTING);restart_at=cb_now()+1000;if(until<restart_at+2000)until=restart_at+2000;}else if(phase==FAILED){set_phase(RESTARTING);close_at=cb_now()+1000;if(until<close_at+1000)until=close_at+1000;}else error="invalid_request";xSemaphoreGive(cb_lock);
 }else error="invalid_request";
 cJSON *secret=cJSON_GetObjectItem(j,"password");if(cJSON_IsString(secret)&&secret->valuestring)memset(secret->valuestring,0,strlen(secret->valuestring));
 cJSON_Delete(j);if(!reply)reply=cJSON_CreateObject();if(error)cJSON_AddStringToObject(reply,"error",error);status(reply,scanning);
 char *encoded=cJSON_PrintUnformatted(reply);cJSON_Delete(reply);last_endpoint=cb_now();atomic_fetch_sub(&in_flight,1);if(!encoded)return ESP_ERR_NO_MEM;
 if(ble_started&&strlen(encoded)>512){memset(encoded,0,strlen(encoded));free(encoded);return ESP_ERR_INVALID_SIZE;}
 *output=(uint8_t *)encoded;*size=strlen(encoded);return ESP_OK;
}
bool cb_phone_setup_active(void){return active;}
bool cb_phone_setup_pending(void){xSemaphoreTake(cb_lock,portMAX_DELAY);bool value=active&&phase==AWAITING;xSemaphoreGive(cb_lock);return value;}
bool cb_phone_setup_confirmable_locked(void){return active&&phase==AWAITING;}
unsigned cb_phone_setup_revision(void){xSemaphoreTake(cb_lock,portMAX_DELAY);unsigned value=revision;xSemaphoreGive(cb_lock);return value;}
void cb_phone_setup_end(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);active=false;ending=true;generation++;memset(candidate_password,0,sizeof(candidate_password));memset(ap_password,0,sizeof(ap_password));memset(pop,0,sizeof(pop));memset(setup_qr,0,sizeof(setup_qr));xSemaphoreGive(cb_lock);
 if(atomic_load(&in_flight)||(last_endpoint&&cb_now()<last_endpoint+300))return;
 if(events_wifi){(void)esp_event_handler_instance_unregister(WIFI_EVENT,ESP_EVENT_ANY_ID,wifi_handler);events_wifi=false;}
 if(events_ip){(void)esp_event_handler_instance_unregister(IP_EVENT,ESP_EVENT_ANY_ID,ip_handler);events_ip=false;}
 if(channel){
#if CONFIG_BT_NIMBLE_ENABLED
  if(ble_started)(void)protocomm_ble_stop(channel);
#endif
  if(http_started)(void)protocomm_httpd_stop(channel);
  protocomm_delete(channel);channel=NULL;
 }
 http_started=ble_started=false;
 if(leased){if(!cb_nearby_radio_end(!cb_power_shutting_down()&&!(phase==RESTARTING&&(saved||uncertain)))){cb_error("Provisioning radio restore failed");uncertain=true;cb_reconfiguring=true;}leased=false;}
 if(work){cb_pm_work_end();work=false;}
 xSemaphoreTake(cb_lock,portMAX_DELAY);memset(ap_password,0,sizeof(ap_password));memset(pop,0,sizeof(pop));clear_candidate();memset(setup_qr,0,sizeof(setup_qr));memset(scan_rows,0,sizeof(scan_rows));scan_count=0;failure_reason=NULL;ending=false;if(uncertain)restart_at=cb_now()+1000;revision++;xSemaphoreGive(cb_lock);
#ifdef ESP_PLATFORM
 __atomic_store_n(&retained_startup.check,0,__ATOMIC_RELEASE);
#endif
}
const char *cb_phone_setup_begin(void){
 atomic_fetch_add(&startup_attempts,1);startup_step("admission");startup_result=1;
 if(active||ending||channel||cb_nearby_active()||cb_record_active||cb_reconfiguring||cb_power_shutting_down()){startup_step("busy");startup_result=3;return "busy";}
 if(cb_audio_unsaved){startup_step("unsaved_audio");startup_result=3;return "unsaved_audio_in_ram";}
 const char *error="phone_setup_failed";
 memory_trace("before_lease");
 cb_pm_work_begin();work=true;cb_pm_activity();leased=true;
 startup_step("radio");if(!cb_nearby_radio_begin_phone()){error="phone_network_busy";goto fail;}
 memory_trace("radio_ready");
 startup_step("wifi_event");
 if(esp_event_handler_instance_register(WIFI_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL,&wifi_handler)!=ESP_OK)goto fail;
 events_wifi=true;
 startup_step("ip_event");
 if(esp_event_handler_instance_register(IP_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL,&ip_handler)!=ESP_OK)goto fail;
 events_ip=true;
 snprintf(ap_name,sizeof(ap_name),"Continue-%.6s",cb_hardware_id+6);random_hex(ap_password,16);random_hex(pop,16);
 startup_step("channel");channel=protocomm_new();if(!channel)goto fail;
#if CONFIG_BT_NIMBLE_ENABLED
 static protocomm_ble_name_uuid_t endpoints[]={{"prov-session",CB_PHONE_SESSION_UUID},{"continue-config",CB_PHONE_CONFIG_UUID}};
 protocomm_ble_config_t ble={.service_uuid=CB_PHONE_SERVICE_UUID,.nu_lookup_count=2,.nu_lookup=endpoints};snprintf(ble.device_name,sizeof(ble.device_name),"Continue-%.6s",cb_hardware_id+6);
 memory_trace("ble_start");
 startup_step("ble");
 if(protocomm_ble_start(channel,&ble)!=ESP_OK)goto fail;
 memory_trace("ble_ready");
 ble_started=true;
 startup_step("qr");if(!cb_phone_qr_encode(cb_hardware_id,pop,setup_qr))goto fail;
#else
 if(!cb_nearby_radio_bulk(true,ap_name,ap_password))goto fail;
 protocomm_httpd_config_t config={.ext_handle_provided=false,.data.config=PROTOCOMM_HTTPD_DEFAULT_CONFIG()};config.data.config.stack_size=6144;
 if(protocomm_httpd_start(channel,&config)!=ESP_OK)goto fail;
 http_started=true;
#endif
 params.data=(const uint8_t *)pop;params.len=strlen(pop);
 startup_step("security");if(protocomm_set_security(channel,"prov-session",&protocomm_security1,&params)!=ESP_OK)goto fail;
 startup_step("endpoint");if(protocomm_add_endpoint(channel,"continue-config",endpoint,NULL)!=ESP_OK)goto fail;
 xSemaphoreTake(cb_lock,portMAX_DELAY);until=setup_until=cb_now()+300000;trial_until=restart_at=close_at=last_endpoint=0;clear_candidate();saved=has_ip=uncertain=trial_failed=got_ip=saw_start=saw_connected=false;failure_reason=NULL;phase=READY;revision++;active=true;generation++;xSemaphoreGive(cb_lock);startup_step("ready");startup_result=2;return NULL;
fail:startup_result=3;cb_phone_setup_end();return error;
}
void cb_phone_setup_tick(void){
 if(ending){cb_phone_setup_end();return;}
 if(!active)return;
 if(cb_record_active||cb_rec_pressed||cb_power_shutting_down()||cb_now()>=until||(close_at&&cb_now()>=close_at)){cb_phone_setup_end();return;}
 if(phase==CONNECTING){
  if(trial_failed||cb_now()>=trial_until){fail_trial(trial_failed?"connection_failed":"connection_timeout");return;}
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(got_ip){set_phase(SAVING);}xSemaphoreGive(cb_lock);return;
 }
 if(phase==SAVING){
  if(cb_display_busy)return;
  if(cb_record_active||cb_rec_pressed){cb_phone_setup_end();return;}
  if(cb_now()>=trial_until){fail_trial("connection_timeout");return;}
  esp_netif_t *station=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");esp_netif_ip_info_t ip={0};
  if(trial_failed||!has_ip||!station||esp_netif_get_ip_info(station,&ip)!=ESP_OK||!ip.ip.addr||!matching_ap(candidate_ssid,trial_bssid)){fail_trial("connection_failed");return;}
  uint32_t actual=0;int index=-1;const char *error=cb_wifi_profiles_upsert(candidate_ssid,candidate_password,profile_revision,&actual,&index);
  if(error){if(!strcmp(error,"busy"))return;fail_trial(profile_failure(error));return;}
  xSemaphoreTake(cb_lock,portMAX_DELAY);profile_revision=actual;profile_index=index;saved=true;memset(candidate_password,0,sizeof(candidate_password));set_phase(CONNECTED);restart_at=cb_now()+15000;if(until<restart_at+3000)until=restart_at+3000;xSemaphoreGive(cb_lock);
 }
}
bool cb_phone_setup_restart_ready(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool ready=!active&&!ending&&uncertain&&restart_at&&cb_now()>=restart_at;
 if(active&&saved&&restart_at&&cb_now()>=restart_at){if(phase!=RESTARTING){set_phase(RESTARTING);restart_at=cb_now()+1000;}else ready=true;}
 if(active&&uncertain&&phase==RESTARTING&&restart_at&&cb_now()>=restart_at)ready=true;
 xSemaphoreGive(cb_lock);return ready&&!atomic_load(&in_flight)&&!cb_record_active&&!cb_audio_unsaved&&!cb_power_shutting_down();
}
unsigned cb_phone_setup_frame(uint8_t *frame){
 char name[33],hardware[33],ssid[33],hex_name[65]={0},legacy_password[65]={0},legacy_pop[33]={0};uint8_t qr[CB_PHONE_QR_BYTES];
 xSemaphoreTake(cb_lock,portMAX_DELAY);unsigned current=phase,result=revision;bool bluetooth=ble_started,needs_check=uncertain;
 strcpy(name,ap_name);strcpy(hardware,cb_hardware_id);strcpy(ssid,candidate_ssid);
 if(bluetooth)memcpy(qr,setup_qr,sizeof(qr));else{strcpy(hex_name,ssid_hex);strcpy(legacy_password,ap_password);strcpy(legacy_pop,pop);}
 xSemaphoreGive(cb_lock);
 if(bluetooth){cb_phone_setup_view(frame,current,name,hardware,ssid,qr,needs_check);memset(qr,0,sizeof(qr));return result;}
 cb_ui_ascii_text(frame,name,36,188);cb_ui_ascii_text(frame,hardware,36,234);
 if(current!=READY){
  bool ascii=true;for(const unsigned char *p=(const unsigned char *)ssid;*p;p++)if(*p<32||*p>126)ascii=false;
  cb_ui_ascii_text(frame,ascii?"WI-FI NETWORK":"SSID UTF-8 HEX",36,310);
  const char *network=ascii?ssid:hex_name;char part[33];snprintf(part,sizeof(part),"%.28s",network);cb_ui_ascii_text(frame,part,36,340);snprintf(part,sizeof(part),"%.28s",network+(strlen(network)>28?28:strlen(network)));cb_ui_ascii_text(frame,part,36,380);if(strlen(network)>56){snprintf(part,sizeof(part),"%.28s",network+56);cb_ui_ascii_text(frame,part,36,420);}
  const char *label=current==AWAITING?"ACTION: TEST CONNECTION":current==CONNECTING?"CONNECTING...":current==SAVING?"VERIFYING SAVED NETWORK":current==CONNECTED?"CONNECTED AND SAVED":current==RESTARTING?"RESTARTING...":"NOT CONNECTED";
  cb_ui_ascii_text(frame,label,36,490);if(current==FAILED)cb_ui_ascii_text(frame,"RETRY ON PHONE / BACK",36,540);
 }else{cb_ui_ascii_text(frame,"HOTSPOT PASSWORD",36,292);cb_ui_ascii_text(frame,legacy_password,36,336);cb_ui_ascii_text(frame,"PROOF OF POSSESSION",36,414);cb_ui_ascii_text(frame,legacy_pop,36,458);cb_ui_ascii_text(frame,"EXPIRES IN 5 MINUTES",36,536);}
 memset(legacy_password,0,sizeof(legacy_password));memset(legacy_pop,0,sizeof(legacy_pop));return result;
}
const char *cb_phone_setup_commit(unsigned shown_revision){
 char ssid[33],password[65];xSemaphoreTake(cb_lock,portMAX_DELAY);bool valid=active&&cb_now()<setup_until&&revision==shown_revision&&phase==AWAITING;
 if(valid){strcpy(ssid,candidate_ssid);strcpy(password,candidate_password);generation++;saw_start=saw_connected=got_ip=has_ip=trial_failed=false;trial_until=cb_now()+45000;if(until<trial_until+15000)until=trial_until+15000;set_phase(CONNECTING);}xSemaphoreGive(cb_lock);
 if(!valid)return "confirmation_changed";
 const char *preflight=cb_wifi_profiles_preflight(ssid,password,profile_revision);
 if(preflight)fail_trial(profile_failure(preflight));else if(!cb_nearby_radio_trial(ssid,password))fail_trial("connection_failed");
 memset(password,0,sizeof(password));memset(ssid,0,sizeof(ssid));return NULL;
}
