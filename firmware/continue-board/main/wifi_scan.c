/* Explicit local scan; no credential/receiver changes and no background scan. */
#include "app.h"
#include "wifi_scan.h"
#include "wifi_ssid.h"
#include "nearby.h"
#include "power_control.h"
#include "power_idle.h"
#include "esp_wifi.h"
#include "freertos/task.h"
#include "esp_wifi_default.h"
#include "esp_event.h"
#include "esp_netif.h"
#include <stdlib.h>
#include <string.h>
static atomic_bool scan_done;
static atomic_uint scan_status;
static void scanned(void *arg,esp_event_base_t base,int32_t id,void *data){
 (void)arg;(void)base;(void)id;wifi_event_sta_scan_done_t *v=data;
 scan_status=v?v->status:1;scan_done=true;
}
static int strongest(const void *a,const void *b){return ((const wifi_ap_record_t *)b)->rssi-((const wifi_ap_record_t *)a)->rssi;}
static const char *security(wifi_auth_mode_t mode){
 switch(mode){case WIFI_AUTH_OPEN:return "open";case WIFI_AUTH_WPA_PSK:case WIFI_AUTH_WPA2_PSK:case WIFI_AUTH_WPA_WPA2_PSK:case WIFI_AUTH_WPA3_PSK:case WIFI_AUTH_WPA2_WPA3_PSK:return "personal";default:return "unsupported";}
}
const char *cb_wifi_scan_collect(cb_wifi_network_t *out,size_t capacity,size_t *size,bool (*cancelled)(void *),void *context){
 *size=0;if(!out||!capacity||capacity>64)return "scan_failed";
 esp_event_handler_instance_t instance=NULL;bool handler=false;wifi_ap_record_t *aps=NULL;const char *error="scan_failed";
 if(cancelled&&cancelled(context))return "busy";
 scan_done=false;scan_status=1;
 if(esp_event_handler_instance_register(WIFI_EVENT,WIFI_EVENT_SCAN_DONE,scanned,NULL,&instance)!=ESP_OK)goto done;
 handler=true;wifi_scan_config_t scan={.show_hidden=false,.scan_type=WIFI_SCAN_TYPE_ACTIVE,.scan_time.active={.min=60,.max=120}};
 if(esp_wifi_scan_start(&scan,false)!=ESP_OK)goto done;
 uint64_t until=cb_now()+6000;
 while(!scan_done&&cb_now()<until&&!(cancelled&&cancelled(context)))vTaskDelay(pdMS_TO_TICKS(20));
 if(cancelled&&cancelled(context)){error="busy";goto done;}
 if(!scan_done||scan_status)goto done;
 aps=calloc(64,sizeof(*aps));if(!aps)goto done;uint16_t count=64;
 if(esp_wifi_scan_get_ap_records(&count,aps)!=ESP_OK)goto done;
 qsort(aps,count,sizeof(*aps),strongest);
 for(unsigned i=0;i<count&&*size<capacity;i++){
  size_t n=strnlen((char *)aps[i].ssid,33);if(!cb_wifi_ssid_valid(aps[i].ssid,n)||aps[i].primary<1||aps[i].primary>14)continue;
  bool duplicate=false;for(size_t j=0;j<*size;j++)if(!strcmp(out[j].ssid,(char *)aps[i].ssid))duplicate=true;if(duplicate)continue;
  cb_wifi_network_t *r=&out[(*size)++];memset(r,0,sizeof(*r));strcpy(r->ssid,(char *)aps[i].ssid);r->rssi=aps[i].rssi;r->channel=aps[i].primary;r->security=security(aps[i].authmode);
 }error=NULL;
done:
 (void)esp_wifi_scan_stop();(void)esp_wifi_clear_ap_list();if(handler)esp_event_handler_instance_unregister(WIFI_EVENT,WIFI_EVENT_SCAN_DONE,instance);
 if(aps){memset(aps,0,64*sizeof(*aps));free(aps);}if(error)*size=0;return error;
}
static bool scan_cancelled(void *unused){(void)unused;return cb_record_active||cb_power_shutting_down();}
cJSON *cb_wifi_scan(void){
 cJSON *out=cJSON_CreateObject();if(!out)return NULL;
 cJSON_AddStringToObject(out,"type","wifi-scan");cJSON_AddNumberToObject(out,"version",1);cJSON_AddStringToObject(out,"hardwareId",cb_hardware_id);
 cJSON *list=cJSON_AddArrayToObject(out,"networks");const char *error="scan_failed";
 bool lease=false,created=false,modified=false,started=false,ok_restore=true;
 wifi_mode_t mode=WIFI_MODE_NULL;wifi_config_t saved={0};wifi_ps_type_t ps=WIFI_PS_NONE;esp_netif_t *temporary=NULL;
 if(!list||cb_record_active||cb_audio_unsaved||cb_reconfiguring||cb_power_shutting_down()){error="busy";goto done;}
 if(!cb_network_nearby_acquire(3000)){error="busy";goto done;}lease=true;cb_pm_work_begin();cb_pm_activity();
 started=cb_network_nearby_radio_running();esp_err_t r=esp_wifi_get_mode(&mode);
 if(r==ESP_ERR_WIFI_NOT_INIT){
  r=esp_netif_init();if(r!=ESP_OK&&r!=ESP_ERR_INVALID_STATE)goto done;
  r=esp_event_loop_create_default();if(r!=ESP_OK&&r!=ESP_ERR_INVALID_STATE)goto done;
  if(!esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")){
   esp_netif_config_t cfg=ESP_NETIF_DEFAULT_WIFI_STA();temporary=esp_netif_new(&cfg);if(!temporary)goto done;
   if(esp_netif_attach_wifi_station(temporary)!=ESP_OK||esp_wifi_set_default_wifi_sta_handlers()!=ESP_OK)goto done;
  }
  wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();if(esp_wifi_init(&init)!=ESP_OK)goto done;created=true;
 }else if(r!=ESP_OK||mode!=WIFI_MODE_STA||esp_wifi_get_config(WIFI_IF_STA,&saved)!=ESP_OK||esp_wifi_get_ps(&ps)!=ESP_OK)goto done;
 modified=true;(void)esp_wifi_stop();
 if(esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK||esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK||esp_wifi_start()!=ESP_OK)goto done;
 cb_wifi_network_t rows[16];size_t count=0;error=cb_wifi_scan_collect(rows,16,&count,scan_cancelled,NULL);if(error)goto done;
 for(size_t i=0;i<count;i++){
  cJSON *ap=cJSON_CreateObject();if(!ap){error="scan_failed";goto done;}
  cJSON_AddStringToObject(ap,"ssid",rows[i].ssid);cJSON_AddNumberToObject(ap,"rssi",rows[i].rssi);cJSON_AddNumberToObject(ap,"channel",rows[i].channel);cJSON_AddStringToObject(ap,"security",rows[i].security);cJSON_AddItemToArray(list,ap);
 }
done:
 if(modified){(void)esp_wifi_scan_stop();(void)esp_wifi_clear_ap_list();esp_err_t r=esp_wifi_stop();ok_restore=r==ESP_OK||r==ESP_ERR_WIFI_NOT_STARTED;}
 if(created){ok_restore=esp_wifi_deinit()==ESP_OK&&ok_restore;}
 else if(modified){ok_restore=esp_wifi_set_mode(mode)==ESP_OK&&ok_restore;ok_restore=esp_wifi_set_config(WIFI_IF_STA,&saved)==ESP_OK&&ok_restore;ok_restore=esp_wifi_set_ps(ps)==ESP_OK&&ok_restore;if(started&&!cb_power_shutting_down()){esp_err_t restarted=esp_wifi_start();ok_restore=restarted==ESP_OK&&ok_restore;if(restarted==ESP_OK)ok_restore=esp_wifi_connect()==ESP_OK&&ok_restore;}}
 if(temporary)esp_netif_destroy_default_wifi(temporary);
 if(lease){cb_network_nearby_release();cb_pm_work_end();}
 if(!ok_restore)error="radio_restore_failed";
 memset(&saved,0,sizeof(saved));
 if(error){cJSON_DeleteItemFromObject(out,"networks");cJSON_AddArrayToObject(out,"networks");cJSON_AddStringToObject(out,"error",error);}return out;
}
