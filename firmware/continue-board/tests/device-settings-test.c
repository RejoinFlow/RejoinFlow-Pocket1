#define CB_TEST_LOCKS 1
#include "../main/device_settings.c"
#include <assert.h>
#include <windows.h>
#include <bcrypt.h>
SemaphoreHandle_t cb_lock=(void *)1,cb_fs_lock=(void *)2;
atomic_bool cb_record_active,cb_reconfiguring;
char cb_hardware_id[33]="001122334455";
static bool present,corrupt,fail_commit,fail_read,shutting;static unsigned locks[3],busy;static policy_t saved;
bool cb_power_shutting_down(void){return shutting;}
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){unsigned i=(unsigned)(uintptr_t)h;assert(i&&i<3);if(i==busy||locks[i]){assert(!ticks);return 0;}locks[i]=1;return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){unsigned i=(unsigned)(uintptr_t)h;assert(locks[i]);locks[i]=0;}
int nvs_open(const char *name,int mode,nvs_handle_t *h){(void)mode;assert(!strcmp(name,"cb_policy"));*h=1;return ESP_OK;}
void nvs_close(nvs_handle_t h){assert(h==1);}
int nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *size){assert(h==1&&!strcmp(key,"policy"));if(!present)return ESP_ERR_NVS_NOT_FOUND;if(fail_read)return ESP_FAIL;assert(*size==sizeof(saved));memcpy(out,&saved,*size);if(corrupt)((policy_t *)out)->version=99;return ESP_OK;}
int nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size){assert(h==1&&!strcmp(key,"policy")&&size==sizeof(saved)&&cb_reconfiguring&&locks[2]);saved=*(const policy_t *)data;present=true;return ESP_OK;}
int nvs_commit(nvs_handle_t h){assert(h==1);return fail_commit?ESP_FAIL:ESP_OK;}
bool cb_network_owner(char out[65]){memset(out,'a',64);out[64]=0;return true;}
bool cb_cloud_enabled(void){return false;}
bool cb_cloud_load(cb_cloud_config_t *out){memset(out,0,sizeof(*out));return false;}
bool cb_lan_load(cb_lan_config_t *out){memset(out,0,sizeof(*out));return false;}
const char *cb_cloud_reconfigure(const char *text,bool clear){(void)text;(void)clear;return "not_configured";}
int mbedtls_sha256(const unsigned char *data,size_t size,unsigned char *out,int is224){assert(!is224);BCRYPT_ALG_HANDLE a=NULL;assert(!BCryptOpenAlgorithmProvider(&a,BCRYPT_SHA256_ALGORITHM,NULL,0));BCRYPT_HASH_HANDLE h=NULL;assert(!BCryptCreateHash(a,&h,NULL,0,NULL,0,0));assert(!BCryptHashData(h,(PUCHAR)data,(ULONG)size,0));assert(!BCryptFinishHash(h,out,32,0));BCryptDestroyHash(h);BCryptCloseAlgorithmProvider(a,0);return 0;}
int main(void){
 cb_settings_init();assert(cb_settings_recording_allowed()&&cb_settings_upload_allowed());char network[65],local[65],again[65];cb_settings_record_owner(network);
 assert(!cb_settings_set(false,true)&&!cb_settings_upload_allowed());cb_settings_record_owner(local);assert(strlen(local)==64&&strcmp(network,local));cb_settings_init();cb_settings_record_owner(again);assert(!strcmp(local,again));
 assert(!cb_settings_set(false,false));cb_settings_record_owner(again);assert(!strcmp(network,again)&&strcmp(local,again));
 assert(!cb_settings_set(true,false)&&!cb_settings_upload_allowed()&&!cb_settings_local_only());cb_record_active=true;assert(!strcmp(cb_settings_set(false,false),"busy"));cb_record_active=false;busy=2;assert(!strcmp(cb_settings_set(false,false),"busy")&&!cb_reconfiguring);busy=0;
 fail_commit=true;assert(!strcmp(cb_settings_set(false,false),"persistence_failed")&&!cb_settings_upload_allowed()&&cb_settings_local_only());fail_commit=false;assert(!cb_settings_set(false,false));
 fail_read=true;assert(!strcmp(cb_settings_set(false,false),"persistence_failed")&&!cb_settings_upload_allowed());fail_read=false;corrupt=true;cb_settings_init();assert(!cb_settings_upload_allowed()&&cb_settings_recording_allowed());corrupt=false;assert(!cb_settings_set(false,false));
 cJSON *j=cJSON_CreateObject();cb_settings_status(j);char *text=cJSON_PrintUnformatted(j);assert(!strstr(text,local)&&!strstr(text,network)&&cJSON_GetObjectItem(j,"deviceSettingsVersion")->valueint==1);free(text);cJSON_Delete(j);
 puts("PASS device settings: durable policy, local ownership isolation across restore/reboot, REC/fs exclusion, commit/readback failure closed, redacted status");
}
