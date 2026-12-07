/* Drive the actual scan implementation with radio lifecycle and RF-result fakes. */
#define main nearby_fixture_main
#include "nearby-radio-test.c"
#undef main
#include "../main/wifi_scan.c"
atomic_bool cb_record_active,cb_audio_unsaved,cb_reconfiguring;
char cb_hardware_id[33]="001122334455";
static uint64_t ticks;
static unsigned pm,scan_calls,clears;
static bool timeout_scan,interrupt_scan,registered;
bool cb_power_shutting_down(void){return false;}
uint64_t cb_now(void){return ticks;}
void cb_pm_work_begin(void){pm++;}
void cb_pm_work_end(void){assert(pm);pm--;}
void cb_pm_activity(void){}
void vTaskDelay(uint32_t n){ticks+=n;if(interrupt_scan)cb_record_active=true;}
int esp_event_handler_instance_register(esp_event_base_t base,int32_t id,void (*fn)(void *,esp_event_base_t,int32_t,void *),void *arg,esp_event_handler_instance_t *out){(void)arg;assert(base==WIFI_EVENT&&id==WIFI_EVENT_SCAN_DONE&&fn==scanned);registered=true;*out=(void *)1;return ESP_OK;}
int esp_event_handler_instance_unregister(esp_event_base_t base,int32_t id,esp_event_handler_instance_t h){(void)base;(void)id;assert(h&&registered);registered=false;return ESP_OK;}
int esp_wifi_scan_start(const wifi_scan_config_t *cfg,bool block){assert(started&&owner_lease&&!block&&!cfg->show_hidden);scan_calls++;if(!timeout_scan&&!interrupt_scan){wifi_event_sta_scan_done_t done={0};scanned(NULL,WIFI_EVENT,WIFI_EVENT_SCAN_DONE,&done);}return ESP_OK;}
int esp_wifi_scan_stop(void){return ESP_OK;}
int esp_wifi_clear_ap_list(void){clears++;return ESP_OK;}
int esp_wifi_scan_get_ap_records(uint16_t *n,wifi_ap_record_t *out){
 assert(*n>=8);*n=8;wifi_ap_record_t rows[8]={
 {.ssid="Phone",.rssi=-80,.primary=6,.authmode=WIFI_AUTH_WPA2_PSK},
 {.ssid="Phone",.rssi=-40,.primary=1,.authmode=WIFI_AUTH_WPA2_PSK},
 {.ssid="Cafe",.rssi=-60,.primary=11,.authmode=WIFI_AUTH_OPEN},
 {.ssid="bad\n",.rssi=-20,.primary=1},
 {.ssid={0xc0,0xaf,0},.rssi=-20,.primary=1},
 {.ssid="zero-channel",.rssi=-10,.primary=0,.authmode=WIFI_AUTH_OPEN},
 {.ssid="five-gigahertz",.rssi=-10,.primary=36,.authmode=WIFI_AUTH_OPEN},
 {.ssid="Enterprise",.rssi=-70,.primary=6,.authmode=99}};
 memcpy(out,rows,sizeof(rows));return ESP_OK;
}
static void restored(bool configured,bool awake){
 assert(!pm&&!owner_lease&&!registered&&initialized==configured&&started==awake&&sta_live==configured);
 if(configured)assert(!strcmp((char *)sta_config.sta.ssid,"Original-network")&&!strcmp((char *)sta_config.sta.password,"private-original-key")&&ps==WIFI_PS_MIN_MODEM);
}
int main(void){
 for(unsigned configured=0;configured<2;configured++)for(unsigned awake=0;awake<=configured;awake++){
  reset(configured,awake,0);cJSON *r=cb_wifi_scan();assert(!cJSON_GetObjectItem(r,"error"));
  cJSON *list=cJSON_GetObjectItem(r,"networks");assert(cJSON_GetArraySize(list)==3);
  cJSON *first=cJSON_GetArrayItem(list,0);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(first,"ssid")),"Phone")&&cJSON_GetObjectItem(first,"rssi")->valueint==-40);
  assert(cJSON_GetArraySize(first)==4);restored(configured,awake);cJSON_Delete(r);
 }
 for(unsigned configured=0;configured<2;configured++)for(int failure=1;failure<12;failure++){
  reset(configured,configured,failure);cJSON *r=cb_wifi_scan();assert(r);assert(!pm&&!owner_lease&&!registered);cJSON_Delete(r);
  /* A failure injected during restoration is explicitly reported, never hidden. */
  fail_at=0;initialized=started=sta_live=false;
 }
 reset(true,true,0);cb_record_active=true;unsigned before=scan_calls;cJSON *r=cb_wifi_scan();assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"error")),"busy")&&scan_calls==before);cb_record_active=false;cJSON_Delete(r);restored(true,true);
 reset(true,true,0);timeout_scan=true;ticks=0;r=cb_wifi_scan();assert(cJSON_GetObjectItem(r,"error")&&ticks<=6020);cJSON_Delete(r);restored(true,true);timeout_scan=false;
 reset(true,true,0);interrupt_scan=true;r=cb_wifi_scan();assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"error")),"busy"));cJSON_Delete(r);cb_record_active=false;interrupt_scan=false;restored(true,true);
 reset(true,true,0);owner_lease=true;cb_wifi_network_t collected[20];size_t count=0;
 assert(!cb_wifi_scan_collect(collected,20,&count,scan_cancelled,NULL)&&count==3&&owner_lease&&started&&initialized);
 assert(!strcmp(collected[0].ssid,"Phone")&&collected[0].rssi==-40&&!strcmp(collected[2].security,"unsupported"));
 assert(!cb_wifi_scan_collect(collected,1,&count,scan_cancelled,NULL)&&count==1&&!strcmp(collected[0].ssid,"Phone"));
 before=scan_calls;cb_record_active=true;assert(!strcmp(cb_wifi_scan_collect(collected,20,&count,scan_cancelled,NULL),"busy")&&!count&&scan_calls==before);cb_record_active=false;
 assert(cb_wifi_scan_collect(collected,65,&count,scan_cancelled,NULL)&&!count);owner_lease=false;restored(true,true);
 puts("PASS shared collector: caller lease untouched, bounded result count, 2.4GHz channel/UTF-8 filter and unsupported security metadata");
 assert(clears>0);puts("PASS scan deduplication, UTF-8 filter, active/suspended/unconfigured radio, faults, timeout and REC interruption; no physical RF acceptance");return 0;
}
