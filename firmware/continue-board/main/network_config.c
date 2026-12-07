#include "app.h"
#include "device_settings.h"
#include "network_config.h"
#include "network_profiles.h"
#include "wifi_json.h"
#include "cloud_config.h"
#include "receiver_handover.h"
#include "power_control.h"
#include <string.h>
#include <stdio.h>
/* Newlib's integer-only scanner avoids linking the floating-point scanner. */
#ifdef ESP_PLATFORM
#define scan_address siscanf
#else
#define scan_address sscanf
#endif
#include <stdlib.h>
#include "nvs.h"
#include "mbedtls/sha256.h"
_Static_assert(sizeof(cb_lan_config_t)==147,"Preserve the deployed LAN NVS layout");
atomic_bool cb_reconfiguring;
bool cb_lan_private_ip(const char *s){
    unsigned a,b,c,d;char extra;
    if(!s||scan_address(s,"%u.%u.%u.%u%c",&a,&b,&c,&d,&extra)!=4||a>255||b>255||c>255||d>255)return false;
    char canonical[16];snprintf(canonical,sizeof(canonical),"%u.%u.%u.%u",a,b,c,d);
    return !strcmp(s,canonical)&&(a==10||(a==172&&b>=16&&b<=31)||(a==192&&b==168));
}
static bool hex_digit(char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');}
bool cb_lan_valid(const cb_lan_config_t *c){
    if(!memchr(c->ssid,0,sizeof(c->ssid))||!memchr(c->password,0,sizeof(c->password))||
       !memchr(c->host,0,sizeof(c->host))||!memchr(c->token,0,sizeof(c->token)))return false;
    size_t pw=strlen(c->password),token=strlen(c->token);
    if(!c->ssid[0]||(pw>0&&pw<8)||(token!=0&&token!=32))return false;
    if(pw==64)for(size_t i=0;i<pw;i++)if(!hex_digit(c->password[i]))return false;
    for(size_t i=0;i<token;i++)if(!hex_digit(c->token[i]))return false;
    return !strcmp(c->host,"auto")||cb_lan_private_ip(c->host);
}
bool cb_lan_wifi_fields(const cb_lan_config_t *config,unsigned char ssid[32],unsigned char password[64]){
    memset(ssid,0,32);memset(password,0,64);
    if(!cb_lan_valid(config))return false;
    /* ESP fields are fixed arrays, without room for a terminator at max length. */
    memcpy(ssid,config->ssid,strlen(config->ssid));
    memcpy(password,config->password,strlen(config->password));return true;
}
bool cb_lan_load(cb_lan_config_t *out){
    memset(out,0,sizeof(*out));nvs_handle_t h;
    if(nvs_open("lan",NVS_READONLY,&h)!=ESP_OK)return false;
    size_t size=sizeof(*out);bool ok=nvs_get_blob(h,"config",out,&size)==ESP_OK&&size==sizeof(*out)&&cb_lan_valid(out);
    nvs_close(h);if(!ok)memset(out,0,sizeof(*out));return ok;
}
bool cb_lan_load_network(cb_lan_config_t *out){
    if(cb_lan_load(out))return true;
    cb_wifi_profiles_t profiles;bool loaded=cb_wifi_profiles_load(&profiles);
    if(loaded){strcpy(out->host,"auto");strcpy(out->ssid,profiles.profiles[profiles.preferred].ssid);strcpy(out->password,profiles.profiles[profiles.preferred].password);}
    memset(&profiles,0,sizeof(profiles));return loaded;
}
void cb_lan_owner(const char *token,char out[65]){
    out[0]=0;if(!token[0])return;
    uint8_t hash[32];if(mbedtls_sha256((const uint8_t *)token,strlen(token),hash,0))return;
    for(unsigned i=0;i<32;i++)snprintf(out+2*i,3,"%02x",hash[i]);
    memset(hash,0,sizeof(hash));
}
static bool parse(const char *kind,const char *text,const cb_lan_config_t *old,cb_lan_config_t *next){
    if(!text||!cb_wifi_json_valid(text))return false;
    bool wifi=!strcmp(kind,"wifi"),bind=(!strcmp(kind,"bind")||!strcmp(kind,"handover")),net=!strcmp(kind,"net");
    if(!wifi&&!bind&&!net)return false;
    *next=*old;if(!next->host[0])strcpy(next->host,"auto");
    cJSON *j=cJSON_ParseWithOpts(text,NULL,true);bool ok=cJSON_IsObject(j);unsigned seen=0;
    const char *names[]={"ssid","password","host","token"};
    bool handover=!strcmp(kind,"handover");unsigned extra=0;
    char *dest[]={next->ssid,next->password,next->host,next->token};
    const size_t cap[]={sizeof(next->ssid),sizeof(next->password),sizeof(next->host),sizeof(next->token)};
    const cJSON *v=NULL;cJSON_ArrayForEach(v,j){
        if(handover&&v->string){
            unsigned bit=!strcmp(v->string,"mode")?1:!strcmp(v->string,"hardwareId")?2:!strcmp(v->string,"expectedPending")?4:0;
            if(bit){if(extra&bit){ok=false;break;}extra|=bit;continue;}
        }
        unsigned k;for(k=0;k<4;k++)if(v->string&&!strcmp(v->string,names[k]))break;
        if(k==4||(seen&(1u<<k))||(wifi&&k==3)||(bind&&k<2)){ok=false;break;}
        const char *s=cJSON_GetStringValue(v);
        if(!s||strlen(s)>=cap[k]){ok=false;break;}
        strcpy(dest[k],s);seen|=1u<<k;
    }
    unsigned required=net?15u:bind?12u:3u;
    ok=ok&&(!handover||extra==7)&&(seen&required)==required&&cb_lan_valid(next)&&(wifi||strlen(next->token)==32);
    cJSON_Delete(j);return ok;
}
bool cb_record_admit(const char **refusal){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const char *reason=NULL;
    if(cb_audio_unsaved)reason="AUDIO UNSAVED";
    else if(!cb_settings_recording_allowed()||cb_cloud_faulted())reason="REC OWNER ERROR";
    else if(cb_reconfiguring||cb_shutdown_requested)reason="REC CONFIG BUSY";
    else if(cb_record_active)reason="RECORDING BUSY";
    if(!reason){cb_record_stop=false;cb_record_active=true;}
    if(refusal)*refusal=reason;
    xSemaphoreGive(cb_lock);return !reason;
}
static void release_admission(bool hw,bool fs,bool retain){
    if(fs)xSemaphoreGive(cb_fs_lock);
    if(hw)xSemaphoreGive(cb_hw_lock);
    xSemaphoreTake(cb_lock,portMAX_DELAY);if(!retain)cb_reconfiguring=false;xSemaphoreGive(cb_lock);
}
static const char *configure_profiles(const char *text,bool reboot){
    cb_wifi_profiles_t before={0},next={0},verified={0};
    cb_wifi_profiles_load(&before);const char *error=cb_wifi_profiles_merge_json(text,&next);
    bool admitted=false,hw=false,fs=false,retain=false;if(error)goto done;
    if(cb_audio_unsaved){error="unsaved_audio_in_ram";goto done;}
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(!cb_shutdown_requested&&!cb_reconfiguring&&!cb_record_active&&!cb_display_busy&&strcmp(cb_record_state,"saving")){cb_reconfiguring=true;admitted=true;}
    xSemaphoreGive(cb_lock);if(!admitted){error="busy";goto done;}
    hw=xSemaphoreTake(cb_hw_lock,0)==pdTRUE;if(hw)fs=xSemaphoreTake(cb_fs_lock,0)==pdTRUE;
    if(!hw||!fs||cb_record_active||cb_display_busy){error="busy";goto done;}
    cb_wifi_profiles_load(&verified);if(memcmp(&before,&verified,sizeof(before))){error="profile_revision_conflict";goto done;}
    cb_display_off();if(!cb_recording_indicator(false)||!cb_safe){error="unsafe_power";goto done;}
    if(!cb_wifi_profiles_store(&next)){
        retain=!cb_wifi_profiles_persisted_matches(&before);
        if(retain)cb_error("Network persistence uncertain; restart before recording");
        error=retain?"persistence_uncertain":"persistence_failed";goto done;
    }
    error=NULL;retain=reboot;
done:
    if(admitted&&(!retain||error))release_admission(hw,fs,retain);
    memset(&before,0,sizeof(before));memset(&next,0,sizeof(next));memset(&verified,0,sizeof(verified));return error;
}
const char *cb_wifi_profiles_upsert(const char *ssid,const char *password,uint32_t expected,uint32_t *revision,int *index){
    const char *error=cb_wifi_profiles_preflight(ssid,password,expected);if(error)return error;
    cJSON *body=cJSON_CreateObject();if(!body)return "persistence_failed";
    cJSON *rows=cJSON_AddArrayToObject(body,"profiles"),*row=cJSON_CreateObject();
    if(!rows||!row){cJSON_Delete(row);cJSON_Delete(body);return "persistence_failed";}
    cJSON_AddNumberToObject(body,"version",1);cJSON_AddNumberToObject(body,"expectedRevision",expected);cJSON_AddStringToObject(body,"preferredSsid",ssid);
    cJSON_AddStringToObject(row,"ssid",ssid);cJSON_AddStringToObject(row,"password",password);cJSON_AddItemToArray(rows,row);
    char *encoded=cJSON_PrintUnformatted(body);cJSON_Delete(body);if(!encoded)return "persistence_failed";
    error=configure_profiles(encoded,false);memset(encoded,0,strlen(encoded));free(encoded);
    if(!error){cb_wifi_profiles_t p;cb_wifi_profiles_load(&p);if(revision)*revision=p.revision;if(index)*index=p.preferred;memset(&p,0,sizeof(p));}return error;
}
const char *cb_reconfigure(const char *kind,const char *text){
    if(!cb_network_reconfiguration_allowed())return "busy";
    if(!strcmp(kind,"wifi-profiles"))return configure_profiles(text,true);
    if((cb_cloud_enabled()||cb_cloud_faulted())&&strcmp(kind,"wifi"))return "cloud_mode_active";
    cb_lan_config_t old={0},next={0},verified={0};
    bool handover=!strcmp(kind,"handover"),discard=false;unsigned expected=0;
    bool loaded=cb_lan_load_network(&old),hw=false,fs=false,admitted=false,retain=false;
    bool profile_update=!strcmp(kind,"wifi")||!strcmp(kind,"net");
    cb_wifi_profiles_t profiles={0},previous_profiles={0};
    const char *error="invalid_configuration";
    if((!strcmp(kind,"bind")||handover)&&!loaded){error="no_saved_network";goto done;}
    if(cb_audio_unsaved){error="unsaved_audio_in_ram";goto done;}
    if(!parse(kind,text,&old,&next))goto done;
    if(profile_update){cb_wifi_profiles_load(&previous_profiles);error=cb_wifi_profiles_prepare(next.ssid,next.password,previous_profiles.revision,&profiles);if(error)goto done;}
    if(handover){
        cJSON *j=cJSON_Parse(text);const char *id=cJSON_GetStringValue(cJSON_GetObjectItem(j,"hardwareId"));
        const char *mode=cJSON_GetStringValue(cJSON_GetObjectItem(j,"mode"));const cJSON *count=cJSON_GetObjectItem(j,"expectedPending");
        bool identity=id&&strlen(id)==12&&!strcmp(id,cb_hardware_id);
        bool valid_count=cJSON_IsNumber(count)&&count->valuedouble==count->valueint&&count->valueint>0&&count->valueint<=CB_STORAGE_SLOTS;
        bool valid_mode=mode&&(!strcmp(mode,"transfer")||!strcmp(mode,"discard"));
        if(valid_count)expected=(unsigned)count->valueint;
        discard=mode&&!strcmp(mode,"discard");cJSON_Delete(j);
        if(!identity){error="device_identity_changed";goto done;}
        if(!valid_count||!valid_mode)goto done;
    }
    /* REC admission uses this same lock, excluding a capture during commit and
       the response-to-reboot delay. Saving retains record_active as well. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(!cb_shutdown_requested&&!cb_reconfiguring&&!cb_record_active&&!cb_display_busy&&strcmp(cb_record_state,"saving")){
        cb_reconfiguring=true;admitted=true;
    }
    xSemaphoreGive(cb_lock);
    if(!admitted){error="busy";goto done;}
    hw=xSemaphoreTake(cb_hw_lock,0)==pdTRUE;
    if(hw)fs=xSemaphoreTake(cb_fs_lock,0)==pdTRUE;
    if(!hw||!fs||cb_record_active||cb_display_busy){error="busy";goto done;}
    char previous_owner[65],candidate_owner[65];bool paired=cb_network_owner(previous_owner);
    if(cb_cloud_enabled())strcpy(candidate_owner,previous_owner);else cb_lan_owner(next.token,candidate_owner);
    if(next.token[0]&&!candidate_owner[0]){error="persistence_failed";goto done;}
    if(!strcmp(kind,"wifi")&&paired&&strcmp(previous_owner,candidate_owner)){error="persistence_failed";goto done;}
    if(handover&&cb_pending!=expected){error="pending_changed";goto done;}
    if(!handover&&cb_pending&&paired&&strcmp(previous_owner,candidate_owner)){error="pending_other_receiver";goto done;}
    if(!handover&&cb_pending&&!paired&&next.token[0]&&!cb_storage_owners_match_locked(candidate_owner)){
        error="ownership_unverified";goto done;
    }
    /* An idle panel may still be powered. Keep both locks until reboot. */
    cb_display_off();bool indicator=cb_recording_indicator(false);
    if(!indicator||!cb_safe){error="unsafe_power";goto done;}
    if(handover){
        if(discard){if(!cb_storage_discard_pending_locked()){error="discard_failed";goto done;}}
        else {error=cb_handover_prepare_locked(candidate_owner);if(error)goto done;}
    }
    nvs_handle_t h;
    if(nvs_open("lan",NVS_READWRITE,&h)!=ESP_OK){error="persistence_failed";goto done;}
    bool saved=nvs_set_blob(h,"config",&next,sizeof(next))==ESP_OK&&nvs_commit(h)==ESP_OK;
    nvs_close(h);
    saved=saved&&cb_lan_load(&verified)&&!memcmp(&next,&verified,sizeof(next));
    if(!saved){
        /* set/commit/readback errors can still have persisted a new identity.
           Do not capture under the old runtime owner until reboot resolves it. */
        retain=!(loaded&&cb_lan_load(&verified)&&!memcmp(&old,&verified,sizeof(old)));
        if(retain)cb_error("Network persistence uncertain; restart before recording");
        error="persistence_failed";goto done;
    }
    if(profile_update&&!cb_wifi_profiles_store(&profiles)){
        retain=true;cb_error("Network persistence uncertain; restart before recording");error="persistence_failed";goto done;
    }
    error=NULL;
done:
    if(error&&admitted)release_admission(hw,fs,retain);
    memset(&old,0,sizeof(old));memset(&next,0,sizeof(next));memset(&verified,0,sizeof(verified));
    memset(&profiles,0,sizeof(profiles));memset(&previous_profiles,0,sizeof(previous_profiles));
    return error;
}
