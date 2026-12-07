#include "app.h"
#include "network_config.h"
#include "network_profiles.h"
#include "network_status.h"
#include "item_receipt.h"
#include "power_control.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
static cb_lan_config_t saved,staged,runtime;
static cb_wifi_profiles_t profile_saved,profile_staged;
static bool profile_present,profile_stage;
static bool present,staged_valid,owners_match=true;
static int held[4],busy_lock,sets,commits,reads,cleanup,owner_checks;
static bool fail_open,fail_set,fail_commit,fail_readback,corrupt_readback,unsafe_cleanup,fail_indicator;
static bool reconfiguration_allowed=true;static int fail_set_at;
static bool probe_rec,rec_during_write,full_write_error;
static bool fail_transfer,fail_discard;static unsigned transfers,discards;
extern uint64_t host_time;
static const char *A="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",*B="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){
    int i=(int)(intptr_t)h;assert(i>=1&&i<=3);
    if(i==busy_lock||held[i]){assert(ticks==0);return 0;}
    held[i]=1;return 1;
}
void xSemaphoreGive(SemaphoreHandle_t h){int i=(int)(intptr_t)h;assert(i>=1&&i<=3&&held[i]);held[i]=0;}
int nvs_open(const char *name,int mode,nvs_handle_t *h){assert(!strcmp(name,"lan"));if(fail_open&&mode==NVS_READWRITE)return ESP_FAIL;*h=mode+1;return ESP_OK;}
int nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *size){
    (void)h;reads++;
    if(!strcmp(key,"wifi_profiles")){
        if(!profile_present)return ESP_ERR_NVS_NOT_FOUND;
        if(fail_readback&&sets)return ESP_FAIL;
        assert(*size>=sizeof(profile_saved));*size=sizeof(profile_saved);memcpy(out,&profile_saved,sizeof(profile_saved));return ESP_OK;
    }
    assert(!strcmp(key,"config"));
    if(!present||(fail_readback&&sets))return ESP_FAIL;
    assert(*size>=sizeof(saved));*size=sizeof(saved);memcpy(out,&saved,sizeof(saved));
    if(corrupt_readback&&sets)((cb_lan_config_t *)out)->ssid[0]='x';
    return ESP_OK;
}
int nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size){
    assert(h==2);sets++;
    assert(cb_reconfiguring&&held[2]&&held[3]&&cleanup);
    if(probe_rec)rec_during_write=cb_record_admit(NULL);
    if(fail_set||sets==fail_set_at)return ESP_FAIL;
    profile_stage=!strcmp(key,"wifi_profiles");
    if(profile_stage){assert(size==sizeof(profile_staged));memcpy(&profile_staged,data,size);}
    else{assert(!strcmp(key,"config")&&size==sizeof(saved));memcpy(&staged,data,size);}
    staged_valid=true;return ESP_OK;
}
int nvs_commit(nvs_handle_t h){
    assert(h==2&&staged_valid);commits++;
    if(fail_commit&&!full_write_error)return ESP_FAIL;
    if(profile_stage){profile_saved=profile_staged;profile_present=true;}else{saved=staged;present=true;}
    return fail_commit?ESP_FAIL:ESP_OK;
}
void nvs_close(nvs_handle_t h){(void)h;}
bool cb_network_owner(char out[65]){cb_lan_owner(runtime.token,out);return runtime.token[0]!=0;}
bool cb_storage_owners_match_locked(const char *owner){assert(held[3]&&owner[0]);owner_checks++;return owners_match;}
void cb_display_off(void){assert(held[2]);cleanup++;if(unsafe_cleanup)cb_safe=false;}
bool cb_recording_indicator(bool on){assert(!on);return !fail_indicator;}
const char *cb_handover_prepare_locked(const char *owner){assert(held[2]&&held[3]&&cleanup&&owner[0]);transfers++;return fail_transfer?"storage_unhealthy":NULL;}
bool cb_storage_discard_pending_locked(void){assert(held[2]&&held[3]&&cleanup);discards++;if(fail_discard)return false;cb_pending=0;return true;}
static void reset(bool paired){
    reconfiguration_allowed=true;fail_set_at=0;
    memset(&profile_saved,0,sizeof(profile_saved));profile_present=profile_stage=false;
    fail_transfer=fail_discard=false;transfers=discards=0;strcpy(cb_hardware_id,"b81f3fc85d1c");
    memset(&saved,0,sizeof(saved));strcpy(saved.ssid,"old-network");strcpy(saved.password,"old-password");strcpy(saved.host,"auto");
    if(paired)strcpy(saved.token,A);
    runtime=saved;present=true;staged_valid=false;memset(held,0,sizeof(held));busy_lock=sets=commits=reads=cleanup=owner_checks=0;
    fail_open=fail_set=fail_commit=fail_readback=corrupt_readback=unsafe_cleanup=fail_indicator=probe_rec=rec_during_write=full_write_error=false;
    cb_shutdown_requested=false;owners_match=true;cb_safe=true;cb_reconfiguring=cb_record_active=cb_display_busy=cb_wifi_ready=false;cb_pending=3;
    strcpy(cb_record_state,"idle");cb_lock=(void *)1;cb_hw_lock=(void *)2;cb_fs_lock=(void *)3;host_time=1000;
}
static void expect(const char *kind,const char *json,const char *error){
    const char *got=cb_reconfigure(kind,json);
    assert(error?(got&&!strcmp(got,error)):!got);
    if(error){assert(!held[2]&&!held[3]);}else{assert(cb_reconfiguring&&held[2]&&held[3]);int writes=(!strcmp(kind,"wifi")||!strcmp(kind,"net"))?2:1;assert(sets==writes&&commits==writes);}
}
bool cb_network_reconfiguration_allowed(void){return reconfiguration_allowed;}
static void pass(const char *name){printf("PASS network: %s\n",name);}
static cJSON *status(void){cJSON *j=cJSON_CreateObject();cb_network_usb_status(j);return j;}
static void state_is(const char *wifi,const char *receiver){
    cJSON *j=status();assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"wifiState")),wifi));
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"receiverState")),receiver));cJSON_Delete(j);
}
static void item_receipts(void){
    const char *prefix="{\"operationId\":\"op\",\"threadId\":\"note\",\"action\":\"ai_start\",";
    const struct {const char *fields;cb_item_receipt_t expected;} cases[]={
        {"\"status\":\"applied\"}",CB_ITEM_RECEIPT_APPLIED},
        {"\"status\":\"pending\"}",CB_ITEM_RECEIPT_PENDING},
        {"\"status\":\"failed\",\"error\":\"ai_disabled\"}",CB_ITEM_RECEIPT_FAILED},
        {"\"state\":\"applied\"}",CB_ITEM_RECEIPT_APPLIED},
        {"\"state\":\"queued\"}",CB_ITEM_RECEIPT_PENDING},
        {"\"state\":\"deleting\"}",CB_ITEM_RECEIPT_PENDING},
        {"\"state\":\"failed\"}",CB_ITEM_RECEIPT_FAILED},
        {"\"state\":\"applied\",\"status\":\"failed\"}",CB_ITEM_RECEIPT_UNKNOWN},
        {"\"status\":\"queued\"}",CB_ITEM_RECEIPT_UNKNOWN},
        {"\"status\":true}",CB_ITEM_RECEIPT_UNKNOWN},
        {"\"status\":\"ready\"}",CB_ITEM_RECEIPT_UNKNOWN},
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++){
        char raw[160];snprintf(raw,sizeof(raw),"%s%s",prefix,cases[i].fields);
        cJSON *reply=cJSON_Parse(raw);assert(reply);
        assert(cb_item_receipt(reply,"op","note","ai_start")==cases[i].expected);
        assert(cb_item_receipt(reply,"other","note","ai_start")==CB_ITEM_RECEIPT_UNKNOWN);
        assert(cb_item_receipt(reply,"op","other","ai_start")==CB_ITEM_RECEIPT_UNKNOWN);
        assert(cb_item_receipt(reply,"op","note","ai_stop")==CB_ITEM_RECEIPT_UNKNOWN);
        cJSON_Delete(reply);
    }
    cJSON *queued=cJSON_Parse("{\"operationId\":\"op\",\"threadId\":\"note\",\"action\":\"ai_summary\",\"state\":\"queued\"}");
    assert(queued&&cb_item_receipt(queued,"op","note","ai_summary")==CB_ITEM_RECEIPT_APPLIED);
    cJSON_Delete(queued);
    assert(cb_item_receipt(NULL,"op","note","ai_start")==CB_ITEM_RECEIPT_UNKNOWN);
    puts("PASS item receipts: exact IDs and action; Cloud status, LAN state, pending, terminal failure and preserved AI queue acknowledgement");
}

int main(void){
    item_receipts();
    reset(true);cb_wifi_profiles_t profiles;assert(cb_wifi_profiles_load(&profiles)&&profiles.revision==0&&profiles.count==1&&!sets);
    cJSON *metadata=cb_wifi_profiles_read();char *encoded=cJSON_PrintUnformatted(metadata);assert(encoded&&!strstr(encoded,"password")&&!strstr(encoded,"old-password"));free(encoded);cJSON_Delete(metadata);
    pass("legacy profile migration is RAM-only and explicit metadata never contains passwords");
    const char *bulk="{\"version\":1,\"expectedRevision\":0,\"profiles\":[{\"ssid\":\"Phone-A\",\"password\":\"test-key-a\"},{\"ssid\":\"Computer-B\",\"password\":\"test-key-b\"}],\"preferredSsid\":\"Phone-A\"}";
    cb_lan_config_t legacy=saved;assert(!cb_reconfigure("wifi-profiles",bulk));assert(!memcmp(&legacy,&saved,sizeof(saved))&&sets==1&&commits==1);
    assert(cb_wifi_profiles_load(&profiles)&&profiles.revision==1&&profiles.count==3&&!strcmp(profiles.profiles[profiles.preferred].ssid,"Phone-A"));
    pass("bulk merge commits and reads one independent blob without changing legacy identity or credentials");
    reset(true);uint32_t revision;int index;assert(!cb_wifi_profiles_upsert("Phone-A","test-key-a",0,&revision,&index)&&revision==1&&index==1);
    assert(!cb_reconfiguring&&!held[2]&&!held[3]&&!memcmp(&legacy,&saved,sizeof(saved)));
    int writes=sets;assert(!strcmp(cb_wifi_profiles_preflight("Computer-B","test-key-b",0),"profile_revision_conflict")&&sets==writes);
    assert(!cb_wifi_profiles_upsert("Computer-B","test-key-b",1,&revision,&index)&&revision==2&&index==2);
    assert(!cb_wifi_profiles_upsert("Other-C","test-key-c",2,&revision,&index)&&revision==3&&index==3);
    writes=sets;assert(!strcmp(cb_wifi_profiles_preflight("Unknown-D","test-key-d",3),"wifi_profiles_full"));
    assert(!strcmp(cb_reconfigure("wifi","{\"ssid\":\"Unknown-D\",\"password\":\"test-key-d\"}"),"wifi_profiles_full")&&sets==writes);
    assert(!memcmp(&legacy,&saved,sizeof(saved)));pass("CAS, retained entries and full capacity refuse stale or unknown writes before touching NVS");
    const char *replace="{\"version\":1,\"expectedRevision\":3,\"replace\":true,\"profiles\":[{\"ssid\":\"Only-D\",\"password\":\"test-key-d\"}]}";
    assert(!cb_reconfigure("wifi-profiles",replace));assert(cb_wifi_profiles_load(&profiles)&&profiles.revision==4&&profiles.count==1&&profiles.preferred==0);
    assert(!memcmp(&legacy,&saved,sizeof(saved)));pass("explicit replace replaces only profiles and preserves the 147-byte legacy blob");
    const char *bad_profiles[]={"{\"version\":1,\"expectedRevision\":0,\"profiles\":[]}","{\"version\":1,\"expectedRevision\":0,\"profiles\":[{\"ssid\":\"A\",\"password\":\"12345678\"},{\"ssid\":\"A\",\"password\":\"12345678\"}]}","{\"version\":1,\"expectedRevision\":0,\"profiles\":[{\"ssid\":\"A\",\"password\":\"short\"}]}","{\"version\":1,\"expectedRevision\":0,\"profiles\":[{\"ssid\":\"A\",\"password\":\"12345678\",\"token\":\"x\"}]}","{\"version\":1,\"expectedRevision\":0,\"profiles\":[{\"ssid\":\"A\",\"password\":\"12345678\"}],\"preferredSsid\":\"missing\"}","{\"version\":1,\"expectedRevision\":0,\"profiles\":[{\"ssid\":\"bad\\n\",\"password\":\"12345678\"}]}"};
    for(unsigned i=0;i<sizeof(bad_profiles)/sizeof(*bad_profiles);i++){reset(true);assert(cb_reconfigure("wifi-profiles",bad_profiles[i])&&!sets&&!cb_reconfiguring);}
    pass("empty duplicate short secret extra field invalid preference and control-character SSIDs are zero-write failures");
    reset(true);assert(cb_reconfigure("wifi-profiles","{\"version\":1,\"expectedRevision\":0,\"profiles\":[{\"ssid\":\"A\\u0000B\",\"password\":\"12345678\"}]}")&&!sets);
    assert(cb_reconfigure("wifi-profiles","{\"version\":1,\"expectedRevision\":0,\"profiles\":[[[[[[[[[[]]]]]]]]]]}")&&!sets);
    assert(!cb_wifi_profiles_upsert("Literal","abc\\u0000",0,&revision,&index));
    cb_wifi_profiles_runtime(revision,index,2);metadata=cJSON_CreateObject();cb_wifi_profiles_usb_status(metadata);encoded=cJSON_PrintUnformatted(metadata);
    assert(encoded&&!strstr(encoded,"ssid")&&!strstr(encoded,"password")&&!strstr(encoded,"Literal")&&!strstr(encoded,"abc"));
    assert(cJSON_GetObjectItem(metadata,"wifiProfilesRevision")->valueint==1&&cJSON_GetObjectItem(metadata,"wifiProfileCount")->valueint==2&&cJSON_GetObjectItem(metadata,"wifiProfileSwitches")->valueint==2);
    free(encoded);cJSON_Delete(metadata);pass("decoded NUL and deep JSON rejected; literal escapes retained; routine metadata has no SSID or password");
    reset(true);profile_present=true;memset(&profile_saved,0,sizeof(profile_saved));assert(cb_wifi_profiles_load(&profiles)&&profiles.revision==0&&profiles.count==1&&!sets);
    pass("invalid versioned blob falls back to legacy in RAM without erasure");
    reset(false);present=false;memset(&runtime,0,sizeof(runtime));assert(!cb_wifi_profiles_upsert("First","test-key-a",0,&revision,&index));
    cb_lan_config_t network;assert(!present&&cb_lan_load_network(&network)&&!network.token[0]&&!strcmp(network.host,"auto")&&!strcmp(network.ssid,"First"));
    cb_reconfiguring=false;held[2]=held[3]=0;sets=commits=0;expect("bind","{\"host\":\"auto\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}",NULL);
    pass("profile-only first setup boots network-only and can subsequently bind without a legacy network");
    reset(true);fail_set=true;assert(!strcmp(cb_wifi_profiles_upsert("Phone-A","test-key-a",0,&revision,&index),"persistence_failed")&&!cb_reconfiguring);
    reset(true);fail_commit=full_write_error=true;assert(!strcmp(cb_wifi_profiles_upsert("Phone-A","test-key-a",0,&revision,&index),"persistence_uncertain")&&cb_reconfiguring&&!cb_record_admit(NULL));
    reset(true);fail_readback=true;assert(!strcmp(cb_wifi_profiles_upsert("Phone-A","test-key-a",0,&revision,&index),"persistence_uncertain")&&cb_reconfiguring);
    pass("known persistence failure releases admission while uncertain commit or readback forbids further recording");
    reset(true);fail_set_at=2;expect("wifi","{\"ssid\":\"changed\",\"password\":\"12345678\"}","persistence_failed");assert(cb_reconfiguring);
    pass("legacy plus profile updates are not falsely atomic when the second key fails");
    reset(true);reconfiguration_allowed=false;assert(!strcmp(cb_reconfigure("wifi-profiles",bulk),"busy")&&!sets);assert(!strcmp(cb_reconfigure("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}"),"busy"));
    pass("USB profile and legacy writes cannot interrupt a phone radio lease or in-flight receiver request");
    reset(true);cb_shutdown_requested=true;
    assert(!cb_record_admit(NULL));expect("wifi","{\"ssid\":\"hotspot\",\"password\":\"12345678\"}","busy");assert(!sets&&!cb_record_active);pass("shutdown excludes new recording and provisioning");
    reset(true);const char *denial=NULL;cb_reconfiguring=true;assert(!cb_record_admit(&denial)&&!strcmp(denial,"REC CONFIG BUSY"));cb_reconfiguring=false;cb_audio_unsaved=true;assert(!cb_record_admit(&denial)&&!strcmp(denial,"AUDIO UNSAVED"));cb_audio_unsaved=false;cb_record_stop=true;assert(cb_record_admit(&denial)&&!denial&&!cb_record_stop&&cb_record_active);pass("record admission clears stop inside guarded transaction");
    reset(false);present=false;memset(&runtime,0,sizeof(runtime));expect("wifi","{\"ssid\":\"hotspot\",\"password\":\"12345678\"}",NULL);
    assert(!saved.token[0]&&!strcmp(saved.host,"auto")&&cb_pending==3);pass("network-only first setup retains pending");
    reset(false);present=false;memset(&runtime,0,sizeof(runtime));expect("bind","{\"host\":\"auto\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}","no_saved_network");assert(!sets);pass("binding requires saved network");
    reset(false);expect("bind","{\"host\":\"auto\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}",NULL);assert(!strcmp(saved.ssid,"old-network")&&!strcmp(saved.token,A)&&owner_checks==1);pass("first bind adopts empty owners using saved wifi");
    reset(true);probe_rec=true;expect("net","{\"ssid\":\"corrected\",\"password\":\"new-password\",\"host\":\"10.0.40.101\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}",NULL);
    assert(!rec_during_write&&!cb_record_admit(NULL)&&!strcmp(saved.token,A)&&cb_pending==3&&owner_checks==0);pass("same owner repair preserves pending and excludes REC through reboot");
    reset(true);expect("wifi","{\"ssid\":\"corrected\",\"password\":\"new-password\"}",NULL);assert(!strcmp(saved.token,A)&&!strcmp(saved.host,"auto"));pass("wifi preserves existing receiver and omitted host");
    reset(true);expect("bind","{\"host\":\"10.0.40.101\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}",NULL);assert(!strcmp(saved.password,"old-password"));pass("same owner bind restores host");
    reset(true);expect("bind","{\"host\":\"auto\",\"token\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}","pending_other_receiver");assert(!sets);pass("different owner rejected with pending");
    reset(true);expect("bind","{\"host\":\"auto\",\"token\":\"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\"}","pending_other_receiver");pass("token identity is case sensitive");
    reset(true);cb_pending=0;expect("bind","{\"host\":\"auto\",\"token\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}",NULL);assert(!strcmp(saved.token,B));pass("explicit receiver change only without pending");
    reset(false);owners_match=false;expect("bind","{\"host\":\"auto\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}","ownership_unverified");assert(!sets);pass("lost pairing or damaged ownership cannot silently rebind");
    const char *handover="{\"host\":\"192.168.137.1\",\"token\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"mode\":\"transfer\",\"hardwareId\":\"b81f3fc85d1c\",\"expectedPending\":3}";
    reset(true);expect("handover",handover,NULL);assert(transfers==1&&!discards&&cb_pending==3&&!strcmp(saved.token,B));pass("explicit handover keeps pending and changes receiver after grant");
    reset(true);cb_pending=2;expect("handover",handover,"pending_changed");assert(!sets&&!transfers);pass("changed pending count refuses handover");
    reset(true);strcpy(cb_hardware_id,"000000000000");expect("handover",handover,"device_identity_changed");assert(!sets&&!transfers);pass("wrong device refuses handover");
    reset(true);fail_transfer=true;expect("handover",handover,"storage_unhealthy");assert(!sets&&cb_pending==3&&!strcmp(saved.token,A));pass("unhealthy audio retained without rebind");
    reset(true);fail_set=true;expect("handover",handover,"persistence_failed");assert(transfers==1&&cb_pending==3&&!strcmp(saved.token,A));pass("config failure leaves old receiver active after inert grant");
    const char *discard="{\"host\":\"192.168.137.1\",\"token\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"mode\":\"discard\",\"hardwareId\":\"b81f3fc85d1c\",\"expectedPending\":3}";
    reset(true);expect("handover",discard,NULL);assert(!transfers&&discards==1&&cb_pending==0&&!strcmp(saved.token,B));pass("explicit discard precedes rebind");
    reset(true);fail_discard=true;expect("handover",discard,"discard_failed");assert(!sets&&cb_pending==3);pass("discard failure refuses rebind");
    const char *invalid[]={"{\"ssid\":\"x\",\"password\":\"12345678\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}","{\"ssid\":\"x\",\"ssid\":\"y\",\"password\":\"12345678\"}","{\"ssid\":\"x\",\"password\":\"12345678\",\"unknown\":true}","{\"ssid\":\"x\",\"password\":\"short\"}","{\"ssid\":\"x\",\"password\":\"12345678\",\"host\":\"8.8.8.8\"}","{\"ssid\":\"x\",\"password\":\"12345678\"} trailing"};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++){reset(true);expect("wifi",invalid[i],"invalid_configuration");assert(!sets&&!cb_reconfiguring);}
    pass("strict keys duplicate token and invalid values rejected");
    reset(true);cb_record_active=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","busy");assert(!sets);pass("capture refuses reconfiguration");
    reset(true);strcpy(cb_record_state,"saving");expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","busy");assert(!sets);pass("saving refuses reconfiguration");
    reset(true);cb_display_busy=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","busy");pass("refresh refuses reconfiguration");
    for(int lock=2;lock<=3;lock++){reset(true);busy_lock=lock;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","busy");assert(!cb_reconfiguring&&!sets);}
    pass("hardware and flash lock races refuse without writes");
    reset(true);unsafe_cleanup=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","unsafe_power");assert(!sets);pass("idle panel cleanup failure refuses persistence");
    reset(true);fail_indicator=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","unsafe_power");assert(!sets);pass("indicator off failure refuses persistence");
    reset(true);fail_open=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","persistence_failed");assert(!cb_reconfiguring&&cb_record_admit(NULL));pass("open failure releases recording admission");
    reset(true);fail_set=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","persistence_failed");assert(!cb_reconfiguring&&!strcmp(saved.ssid,"old-network"));pass("set failure with verified old data is recoverable");
    reset(true);fail_commit=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","persistence_failed");assert(!cb_reconfiguring&&!strcmp(saved.ssid,"old-network"));pass("commit failure never reports saved");
    reset(true);fail_readback=true;expect("wifi","{\"ssid\":\"x\",\"password\":\"12345678\"}","persistence_failed");assert(cb_reconfiguring&&!cb_record_admit(NULL));pass("unverified persistence blocks capture until reboot");
    reset(true);corrupt_readback=true;expect("wifi","{\"ssid\":\"different\",\"password\":\"12345678\"}","persistence_failed");assert(cb_reconfiguring);pass("mismatching readback never reports saved");
    reset(true);cb_pending=0;fail_commit=full_write_error=true;expect("bind","{\"host\":\"auto\",\"token\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}","persistence_failed");
    assert(!strcmp(saved.token,B)&&!strcmp(runtime.token,A)&&cb_reconfiguring&&!cb_record_admit(NULL));pass("write-complete error cannot create old-owner audio before reboot");
    reset(false);cb_lan_config_t loaded;assert(cb_lan_load(&loaded)&&!loaded.token[0]);pass("network-only NVS reload");
    reset(true);assert(cb_lan_load(&loaded)&&!memcmp(&saved,&loaded,sizeof(saved)));pass("legacy 147 byte NVS reload");
    reset(true);cb_lan_config_t boundary=saved;
    memset(boundary.ssid,'s',32);boundary.ssid[32]=0;memset(boundary.password,'A',64);boundary.password[64]=0;
    struct {unsigned char first,ssid[32],middle,password[64],last;} fields;
    memset(&fields,0x5a,sizeof(fields));assert(cb_lan_valid(&boundary)&&cb_lan_wifi_fields(&boundary,fields.ssid,fields.password));
    assert(fields.first==0x5a&&fields.middle==0x5a&&fields.last==0x5a&&fields.ssid[31]=='s'&&fields.password[63]=='A');
    pass("32-byte SSID and 64-hex PSK do not overflow ESP fixed fields");
    boundary.password[63]='z';assert(!cb_lan_valid(&boundary)&&!cb_lan_wifi_fields(&boundary,fields.ssid,fields.password));
    boundary.password[63]=0;assert(cb_lan_valid(&boundary));boundary.password[0]=0;assert(cb_lan_valid(&boundary));
    strcpy(boundary.ssid,"short");assert(cb_lan_wifi_fields(&boundary,fields.ssid,fields.password));
    assert(fields.ssid[5]==0&&fields.ssid[31]==0&&fields.password[0]==0&&fields.password[63]==0&&fields.last==0x5a);
    pass("64-byte non-hex passwords rejected and short fields zero padded");
    reset(true);cb_network_state_init(false,false,false);state_is("unconfigured","unconfigured");assert(cb_network_connection_state()==CB_CONNECTION_UNCONFIGURED);pass("unconfigured USB state");
    cb_network_state_init(true,false,false);state_is("connecting","unconfigured");assert(cb_network_connection_state()==CB_CONNECTION_WIFI_CONNECTING);cb_wifi_ready=true;state_is("connected","unconfigured");assert(cb_network_connection_state()==CB_CONNECTION_UNPAIRED);pass("network-only IP is never receiver online");
    cb_network_state_init(true,true,false);state_is("connected","discovering");cb_network_state_host("10.0.40.101");state_is("connected","connecting");assert(cb_network_connection_state()==CB_CONNECTION_WAITING);pass("discovery versus host connection");
    cb_network_state_http(200,false);state_is("connected","connecting");cb_network_state_http(200,true);state_is("connected","online");assert(cb_network_connection_state()==CB_CONNECTION_ONLINE);host_time+=5000;state_is("connected","online");host_time++;state_is("connected","connecting");assert(cb_network_connection_state()==CB_CONNECTION_WAITING);pass("online requires authenticated status and expires at five seconds");
    cb_network_state_cloud_http(200);host_time+=10000;state_is("connected","online");host_time+=20001;state_is("connected","connecting");
    cb_network_state_http(401,true);state_is("connected","unauthorized");assert(cb_network_connection_state()==CB_CONNECTION_UNAUTHORIZED);cb_network_state_http(200,true);state_is("connected","online");pass("unauthorized receiver can recover");
    cb_network_state_disconnect(201);state_is("connecting","offline");cJSON *j=status();
    assert(cJSON_GetObjectItem(j,"wifiDisconnectReason")->valueint==201&&cJSON_GetObjectItem(j,"receiverLastSuccessAgeMs")->valueint==-1);
    assert(!cJSON_GetObjectItem(j,"token")&&!cJSON_GetObjectItem(j,"password")&&!cJSON_GetObjectItem(j,"ssid"));cJSON_Delete(j);pass("disconnect clears online evidence and USB excludes credentials");
    cb_wifi_ready=true;cb_network_state_http(200,true);cb_network_state_disconnect(-1);state_is("connecting","offline");
    j=status();assert(cJSON_GetObjectItem(j,"wifiDisconnectReason")->valueint==201&&cJSON_GetObjectItem(j,"receiverLastSuccessAgeMs")->valueint==-1);cJSON_Delete(j);pass("IP loss clears online evidence without inventing disconnect reason");
    cb_network_state_init(true,true,true);state_is("error","offline");pass("initialization error distinguished from no config");
    return 0;
}
bool cb_utc_offset_known;int cb_utc_offset_minutes;
void cb_clock_sync(uint64_t epoch,int offset,bool known){cb_unix_ms=epoch;cb_sync_ms=cb_now();cb_time_known=true;cb_utc_offset_known=known;cb_utc_offset_minutes=offset;}
