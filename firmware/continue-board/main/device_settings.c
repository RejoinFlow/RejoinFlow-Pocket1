#include "device_settings.h"
#include "cloud_config.h"
#include "network_config.h"
#include "power_control.h"
#include "nvs.h"
#include "mbedtls/sha256.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
static atomic_bool paused,local_only,policy_fault;
static char local_owner[65];
typedef struct {uint32_t version,paused,local;} policy_t;
static bool load(policy_t *p,bool *missing){
 nvs_handle_t h;*missing=false;int e=nvs_open("cb_policy",NVS_READONLY,&h);if(e!=ESP_OK){*missing=e==ESP_ERR_NVS_NOT_FOUND;return false;}
 size_t n=sizeof(*p);e=nvs_get_blob(h,"policy",p,&n);nvs_close(h);*missing=e==ESP_ERR_NVS_NOT_FOUND;
 return e==ESP_OK&&n==sizeof(*p)&&p->version==1&&p->paused<=1&&p->local<=1;
}
void cb_settings_init(void){
 policy_t p;bool missing;if(load(&p,&missing)){paused=p.paused;local_only=p.local;}else if(!missing){paused=local_only=policy_fault=true;}
 char identity[80];uint8_t hash[32];int n=snprintf(identity,sizeof(identity),"continue-local-only-v1:%s",cb_hardware_id);
 if(n<=0||mbedtls_sha256((uint8_t *)identity,(size_t)n,hash,0)){paused=local_only=policy_fault=true;return;}
 for(unsigned i=0;i<32;i++){snprintf(local_owner+2*i,3,"%02x",hash[i]);}
 memset(hash,0,sizeof(hash));
}
bool cb_settings_recording_allowed(void){return local_owner[0]!=0;}
bool cb_settings_upload_allowed(void){return !atomic_load(&paused)&&!atomic_load(&local_only)&&!atomic_load(&policy_fault);}
bool cb_settings_local_only(void){return atomic_load(&local_only);}
bool cb_settings_upload_paused(void){return atomic_load(&paused);}
bool cb_settings_policy_fault(void){return atomic_load(&policy_fault);}
void cb_settings_record_owner(char out[65]){cb_network_owner(out);if(local_only||policy_fault)strcpy(out,local_owner);}
const char *cb_settings_set(bool pause,bool local){
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool ok=!cb_record_active&&!cb_reconfiguring&&!cb_power_shutting_down();if(ok)cb_reconfiguring=true;xSemaphoreGive(cb_lock);
 if(!ok)return "busy";
 if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE){cb_reconfiguring=false;return "busy";}
 policy_t next={1,pause,local},verified;bool missing,saved=false;nvs_handle_t h;
 if(nvs_open("cb_policy",NVS_READWRITE,&h)==ESP_OK){saved=nvs_set_blob(h,"policy",&next,sizeof(next))==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);}
 saved=saved&&load(&verified,&missing)&&!memcmp(&next,&verified,sizeof(next));
 if(saved){paused=pause;local_only=local;policy_fault=false;}else {paused=local_only=policy_fault=true;}
 xSemaphoreGive(cb_fs_lock);cb_reconfiguring=false;return saved?NULL:"persistence_failed";
}
const char *cb_settings_receiver(bool cloud){
 cb_cloud_config_t config={0};bool loaded=cb_cloud_load(&config);
 if(cloud&&(!loaded||!config.token[0]))return "cloud_setup_required";
 cb_lan_config_t lan={0};if(!cloud&&(!cb_lan_load(&lan)||!lan.token[0])){memset(&config,0,sizeof(config));memset(&lan,0,sizeof(lan));return "lan_setup_required";}memset(&lan,0,sizeof(lan));
 if(cloud==cb_cloud_enabled()){memset(&config,0,sizeof(config));return NULL;}
 cJSON *j=cJSON_CreateObject();cJSON_AddBoolToObject(j,"enabled",cloud);
 if(cloud){cJSON_AddStringToObject(j,"baseUrl",config.base_url);cJSON_AddStringToObject(j,"deviceId",config.device_id);cJSON_AddStringToObject(j,"workspaceId",config.workspace_id);cJSON_AddStringToObject(j,"token",config.token);}
 char *text=cJSON_PrintUnformatted(j);cJSON_Delete(j);memset(&config,0,sizeof(config));if(!text)return "no_memory";
 const char *error=cb_cloud_reconfigure(text,false);memset(text,0,strlen(text));free(text);return error;
}
void cb_settings_status(cJSON *out){cJSON_AddNumberToObject(out,"deviceSettingsVersion",1);cJSON_AddBoolToObject(out,"uploadPaused",paused);cJSON_AddBoolToObject(out,"localOnly",local_only);cJSON_AddBoolToObject(out,"settingsFault",policy_fault);cJSON_AddStringToObject(out,"receiverMode",cb_cloud_enabled()?"cloud":"lan");}
