#include "cloud_config.h"
#include "connection_feedback.h"
#include "device_settings.h"
#include "network_config.h"
#include "power_control.h"
#include "nvs.h"
#include "mbedtls/sha256.h"
#include "mbedtls/md.h"
#include <stdio.h>
#include <string.h>
static cb_cloud_config_t runtime;
static atomic_bool cache_blocked;
static bool configuration_fault;
bool cb_cloud_origin(const char *url,char host[CB_CLOUD_ORIGIN_BYTES],unsigned *port){
    if(!url||strncmp(url,"https://",8)||strlen(url)>=CB_CLOUD_ORIGIN_BYTES)return false;
    const char *p=url+8,*colon=NULL;size_t n=0;
    for(;p[n];n++){
        unsigned char c=(unsigned char)p[n];
        if(c==':'){if(colon)return false;colon=p+n;}
        else if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-'))return false;
    }
    size_t hostname=colon?(size_t)(colon-p):n;
    if(!hostname||hostname>=CB_CLOUD_ORIGIN_BYTES||p[0]=='.'||p[hostname-1]=='.')return false;
    size_t label=0;for(size_t i=0;i<hostname;i++){
        if(p[i]=='.'){if(!label||p[i-1]=='-')return false;label=0;}
        else {if(!label&&p[i]=='-')return false;if(++label>63)return false;}
    }
    if(!label||p[hostname-1]=='-')return false;
    unsigned value=443;
    if(colon){value=0;if(!colon[1])return false;for(const char *q=colon+1;*q;q++){if(*q<'0'||*q>'9'||value>6553)return false;value=value*10+(unsigned)(*q-'0');}if(!value||value>65535)return false;}
    if(host){memcpy(host,p,hostname);host[hostname]=0;}if(port)*port=value;return true;
}
bool cb_cloud_config_valid(const cb_cloud_config_t *c){
    if(c->version!=CB_CLOUD_CONFIG_VERSION||c->enabled>1||!memchr(c->base_url,0,sizeof(c->base_url))||
       !memchr(c->device_id,0,sizeof(c->device_id))||!memchr(c->workspace_id,0,sizeof(c->workspace_id))||!memchr(c->token,0,sizeof(c->token)))return false;
    if(!c->enabled&&!c->base_url[0]&&!c->device_id[0]&&!c->workspace_id[0]&&!c->token[0])return true;
    if(!cb_cloud_origin(c->base_url,NULL,NULL)||!cb_id_valid(c->device_id)||!cb_id_valid(c->workspace_id)||strlen(c->token)!=64)return false;
    for(unsigned i=0;i<64;i++)if(!((c->token[i]>='a'&&c->token[i]<='f')||(c->token[i]>='0'&&c->token[i]<='9')))return false;
    return true;
}
bool cb_cloud_config_parse(const char *text,const cb_cloud_config_t *old,cb_cloud_config_t *next){
    *next=*old;next->version=CB_CLOUD_CONFIG_VERSION;
    cJSON *j=cJSON_ParseWithOpts(text,NULL,true);bool ok=cJSON_IsObject(j);unsigned seen=0;
    const char *names[]={"enabled","baseUrl","deviceId","workspaceId","token"};
    char *values[]={NULL,next->base_url,next->device_id,next->workspace_id,next->token};
    const size_t capacities[]={0,sizeof(next->base_url),sizeof(next->device_id),sizeof(next->workspace_id),sizeof(next->token)};
    const cJSON *v=NULL;cJSON_ArrayForEach(v,j){
        unsigned i;for(i=0;i<5;i++)if(v->string&&!strcmp(v->string,names[i]))break;
        if(i==5||(seen&(1u<<i))){ok=false;break;}seen|=1u<<i;
        if(!i){if(!cJSON_IsBool(v)){ok=false;break;}next->enabled=cJSON_IsTrue(v);}
        else {const char *s=cJSON_GetStringValue(v);if(!s||strlen(s)>=capacities[i]){ok=false;break;}strcpy(values[i],s);}
    }
    ok=ok&&(seen&1)&&(!next->enabled||seen==31)&&cb_cloud_config_valid(next);cJSON_Delete(j);return ok;
}
static bool load_configuration(cb_cloud_config_t *c,bool *fault){
    memset(c,0,sizeof(*c));*fault=false;nvs_handle_t h;int opened=nvs_open("cb_cloud",NVS_READONLY,&h);
    if(opened!=ESP_OK){*fault=opened!=ESP_ERR_NVS_NOT_FOUND;return false;}
    size_t n=sizeof(*c);int read=nvs_get_blob(h,"config",c,&n);nvs_close(h);
    bool ok=read==ESP_OK&&n==sizeof(*c)&&cb_cloud_config_valid(c);
    *fault=!ok&&read!=ESP_ERR_NVS_NOT_FOUND;if(!ok)memset(c,0,sizeof(*c));return ok;
}
bool cb_cloud_load(cb_cloud_config_t *c){bool fault;return load_configuration(c,&fault);}
void cb_cloud_init(void){
    bool loaded=load_configuration(&runtime,&configuration_fault);nvs_handle_t h;uint32_t blocked=0;cache_blocked=false;
    int opened=nvs_open("cb_cloud",NVS_READONLY,&h);
    if(opened==ESP_OK){int result=nvs_get_u32(h,"cache_block",&blocked);cache_blocked=result==ESP_OK?blocked!=0:result!=ESP_ERR_NVS_NOT_FOUND;nvs_close(h);}
    else if(opened!=ESP_ERR_NVS_NOT_FOUND)configuration_fault=true;
    /* A missing/corrupt receiver after the switch journal was written is not
       permission to resume a previous LAN account. USB repair stays available. */
    if(!loaded&&cache_blocked)configuration_fault=true;
    if(configuration_fault)cache_blocked=true;
}
bool cb_cloud_faulted(void){return configuration_fault;}
void cb_cloud_cache_guard(void){
    if(!cache_blocked)return;
    /* Keep the panel's existing ink. Old account metadata is never a target
       for new recording/navigation while waiting for its replacement. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);memset(&cb_bundle,0,sizeof(cb_bundle));cb_display_valid=cb_display_context_valid=false;cb_selected=CB_BUILTIN_HOME;cb_display_requested=-1;xSemaphoreGive(cb_lock);
}
void cb_cloud_cache_accept(void){
    if(!cache_blocked)return;
    /* New complete cache has already committed. Crash before this flag clears
       only hides it until revalidation; it cannot revive the previous owner. */
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
    nvs_handle_t h;if(nvs_open("cb_cloud",NVS_READWRITE,&h)==ESP_OK){uint32_t got=1;bool ok=nvs_set_u32(h,"cache_block",0)==ESP_OK&&nvs_commit(h)==ESP_OK&&nvs_get_u32(h,"cache_block",&got)==ESP_OK&&!got;nvs_close(h);if(ok)cache_blocked=false;}
    xSemaphoreGive(cb_fs_lock);
}
bool cb_cloud_enabled(void){return runtime.version==CB_CLOUD_CONFIG_VERSION&&runtime.enabled==1;}
const cb_cloud_config_t *cb_cloud_config(void){return &runtime;}
void cb_cloud_owner(const cb_cloud_config_t *c,char out[65]){
    out[0]=0;if(!c||!c->enabled||!cb_cloud_config_valid(c))return;
    char identity[200];int n=snprintf(identity,sizeof(identity),"continue-cloud-v1\n%s\n%s",c->workspace_id,c->device_id);uint8_t hash[32];
    if(n<=0||(size_t)n>=sizeof(identity)||mbedtls_sha256((uint8_t *)identity,(size_t)n,hash,0))return;
    for(unsigned i=0;i<32;i++)snprintf(out+2*i,3,"%02x",hash[i]);
    memset(hash,0,sizeof(hash));
}
static bool relocation_config(const char *text,const cb_cloud_config_t *old,cb_cloud_config_t *next){
    if(!old->enabled||!cb_cloud_config_valid(old)||configuration_fault||strlen(cb_boot_id)!=32)return false;
    cJSON *j=cJSON_ParseWithOpts(text,NULL,true);
    const char *url=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"baseUrl"));
    const char *proof=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"proof"));
    bool valid=false;
    unsigned char key[32]={0},mac[32]={0};
    if(cJSON_IsObject(j)&&cJSON_GetArraySize(j)==2&&url&&cb_cloud_origin(url,NULL,NULL)&&
       strcmp(url,old->base_url)&&proof&&strlen(proof)==64){
        char message[640];
        int n=snprintf(message,sizeof(message),"continue-usb-origin-v1\n%s\n%s\n%s\n%s\n%s\n%s",
            cb_hardware_id,cb_boot_id,old->workspace_id,old->device_id,old->base_url,url);
        const mbedtls_md_info_t *md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
        if(n>0&&(size_t)n<sizeof(message)&&md&&mbedtls_sha256((const uint8_t*)old->token,strlen(old->token),key,0)==0&&
           mbedtls_md_hmac(md,key,sizeof(key),(const uint8_t*)message,(size_t)n,mac)==0){
            static const char digits[]="0123456789abcdef";
            volatile unsigned mismatch=0;
            for(unsigned i=0;i<sizeof(mac);i++){
                mismatch|=(unsigned)(proof[2*i]^digits[mac[i]>>4]);
                mismatch|=(unsigned)(proof[2*i+1]^digits[mac[i]&15]);
            }
            if(!mismatch){*next=*old;strcpy(next->base_url,url);valid=true;}
        }
    }
    for(size_t i=0;i<sizeof(key);i++){((volatile uint8_t*)key)[i]=0;((volatile uint8_t*)mac)[i]=0;}
    cJSON_Delete(j);return valid;
}
/* Runtime LAN init can fail before reading NVS. Confirm the persisted LAN
   config is absent or network-only, rather than treating a failed read as unbound. */
static bool no_saved_lan_receiver(void){
    nvs_handle_t h;
    int result=nvs_open("lan",NVS_READONLY,&h);
    if(result!=ESP_OK)return result==ESP_ERR_NVS_NOT_FOUND;
    cb_lan_config_t lan={0};
    size_t bytes=sizeof(lan);
    result=nvs_get_blob(h,"config",&lan,&bytes);nvs_close(h);
    bool unbound=result==ESP_ERR_NVS_NOT_FOUND||
        (result==ESP_OK&&bytes==sizeof(lan)&&cb_lan_valid(&lan)&&!lan.token[0]);
    memset(&lan,0,sizeof(lan));return unbound;
}
static const char *verify_pending_first_bind(const cb_cloud_config_t *old,const cb_cloud_config_t *next,bool load_fault){
    char owner[65]={0};
    if(!next->enabled||old->token[0]||load_fault||configuration_fault||cache_blocked||
       !cb_settings_upload_allowed()||cb_network_owner(owner)||owner[0]||!no_saved_lan_receiver())
        return "pending_other_receiver";
    cb_cloud_owner(next,owner);
    if(!cb_hash_valid(owner)||!cb_storage_owners_match_locked(owner))return "ownership_unverified";
    return NULL;
}
static const char *configure(const char *text,bool clear,bool relocate){
    cb_cloud_config_t old={0},next={0},verified={0};bool load_fault=false;
    bool loaded=load_configuration(&old,&load_fault),hw=false,fs=false,retain=false;
    const char *error="invalid_configuration";
    if(relocate){if(!loaded||!relocation_config(text,&old,&next)){error="relocation_proof_invalid";goto done;}}
    else if(clear){next.version=CB_CLOUD_CONFIG_VERSION;}else if(!cb_cloud_config_parse(text,&old,&next))goto done;
    if(cb_audio_unsaved){error="unsaved_audio_in_ram";goto done;}
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool admitted=!cb_shutdown_requested&&!cb_reconfiguring&&!cb_record_active&&!cb_display_busy&&strcmp(cb_record_state,"saving");
    if(admitted)cb_reconfiguring=true;
    xSemaphoreGive(cb_lock);
    if(!admitted){error="busy";goto done;}
    hw=xSemaphoreTake(cb_hw_lock,0)==pdTRUE;if(hw)fs=xSemaphoreTake(cb_fs_lock,0)==pdTRUE;
    if(!hw||!fs||cb_record_active||cb_display_busy){error="busy";goto release;}
    if(relocate&&(!cb_cloud_load(&verified)||memcmp(&verified,&old,sizeof(old)))){error="configuration_changed";goto release;}
    bool same=relocate||(loaded&&old.enabled==next.enabled&&!strcmp(old.base_url,next.base_url)&&!strcmp(old.workspace_id,next.workspace_id)&&!strcmp(old.device_id,next.device_id));
    if(cb_pending&&!same){error=verify_pending_first_bind(&old,&next,load_fault);if(error)goto release;}
    cb_display_off();if(!cb_recording_indicator(false)||!cb_safe){error="unsafe_power";goto release;}
    nvs_handle_t h;if(nvs_open("cb_cloud",NVS_READWRITE,&h)!=ESP_OK){error="persistence_failed";goto release;}
    /* Invalidate account association BEFORE changing the receiver. A crash at
       either commit leaves old pixels untrusted rather than misattributed. */
    bool blocked=true;
    if(!same){uint32_t got=0;blocked=nvs_set_u32(h,"cache_block",1)==ESP_OK&&nvs_commit(h)==ESP_OK&&nvs_get_u32(h,"cache_block",&got)==ESP_OK&&got==1;}
    bool saved=blocked&&nvs_set_blob(h,"config",&next,sizeof(next))==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);
    saved=saved&&cb_cloud_load(&verified)&&!memcmp(&verified,&next,sizeof(next));
    if(!saved){retain=!(loaded&&cb_cloud_load(&verified)&&!memcmp(&verified,&old,sizeof(old)));error="persistence_failed";goto release;}
    error=NULL;goto done; /* Keep admission and locks until the caller reboots. */
release:
    if(fs)xSemaphoreGive(cb_fs_lock);
    if(hw)xSemaphoreGive(cb_hw_lock);
    xSemaphoreTake(cb_lock,portMAX_DELAY);if(!retain)cb_reconfiguring=false;xSemaphoreGive(cb_lock);
done:
    memset(&old,0,sizeof(old));memset(&next,0,sizeof(next));memset(&verified,0,sizeof(verified));return error;
}
const char *cb_cloud_relocate(const char *text){return configure(text,false,true);}
const char *cb_cloud_reconfigure(const char *text,bool clear){return configure(text,clear,false);}
void cb_cloud_config_status(cJSON *j){
    cJSON_AddNumberToObject(j,"cloudConfigVersion",CB_CLOUD_CONFIG_VERSION);cJSON_AddBoolToObject(j,"cloudConfigured",cb_cloud_enabled());
    cJSON_AddStringToObject(j,"cloudBaseUrl",runtime.base_url);cJSON_AddStringToObject(j,"cloudDeviceId",runtime.device_id);
    cJSON_AddStringToObject(j,"cloudWorkspaceId",runtime.workspace_id);
}
