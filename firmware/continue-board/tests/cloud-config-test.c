#define CB_TEST_LOCKS 1
#include "app.h"
#include "cloud_config.h"
#include "cloud_ui.h"
#include "power_control.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <bcrypt.h>
#include "../main/cloud_config.c"
#include "../main/cloud_ui.c"
#include "../main/cloud_events.c"
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_safe,cb_memory_ok,cb_storage_ready,cb_wifi_ready,cb_rec_pressed,cb_record_latched,cb_shutdown_requested,cb_reconfiguring,cb_audio_unsaved;
atomic_uint cb_pending;
SemaphoreHandle_t cb_lock=(void *)1,cb_hw_lock=(void *)2,cb_fs_lock=(void *)3;
char cb_record_state[32]="idle",cb_notice[40];
cb_bundle_t cb_bundle;bool cb_display_valid,cb_display_context_valid;
int cb_selected,cb_display_requested;
static unsigned locks[4],busy_lock,writes,commits,draw_requests,pm_wakes;static uint64_t now=1000;static bool present,fail_commit,fail_readback,shake,standby;
static cb_cloud_config_t saved_config;static legacy_ui_config_t saved_ui;static ui_config_t saved_ui_v2;
static bool ui_present,ui_v2_present,knock;static uint32_t saved_block;
static enum { LAN_MISSING,LAN_WIFI_ONLY,LAN_PAIRED,LAN_DAMAGED } saved_lan;
static bool upload_allowed,runtime_paired,pending_owners_verified;
static unsigned pending_owner_checks;
static char verified_owner[65];
uint64_t cb_now(void){return now;}
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){unsigned i=(unsigned)(uintptr_t)h;assert(i&&i<4);if(i==busy_lock||locks[i]){assert(!ticks);return 0;}locks[i]=1;return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){unsigned i=(unsigned)(uintptr_t)h;assert(i&&i<4&&locks[i]);locks[i]=0;}
bool cb_panel_active(void){return false;}
bool cb_power_shutting_down(void){return cb_shutdown_requested;}
void cb_display_off(void){assert(locks[2]);}
bool cb_recording_indicator(bool on){assert(!on);return true;}
void cb_tools_cloud_shake(bool value){shake=value;}
void cb_tools_cloud_knock(bool value){knock=value;}
void cb_tools_exit(void){}
void cb_pm_activity(void){pm_wakes++;standby=false;}
bool cb_display_activity(void){draw_requests++;return true;}
bool cb_pm_standby(void){return standby;}
void cb_management_cancel_locked(void){}
bool cb_record_ui_browse_locked(void){return false;}
bool cb_settings_upload_allowed(void){return upload_allowed;}
bool cb_network_owner(char owner[65]){assert(locks[2]&&locks[3]);strcpy(owner,runtime_paired?"previous-owner":"");return runtime_paired;}
bool cb_storage_owners_match_locked(const char *owner){
 assert(locks[2]&&locks[3]&&cb_reconfiguring&&cb_pending&&cb_hash_valid(owner));
 pending_owner_checks++;strcpy(verified_owner,owner);
 return cb_storage_ready&&pending_owners_verified;
}
bool cb_lan_valid(const cb_lan_config_t *c){return c->ssid[0]&&!strcmp(c->host,"auto");}
int nvs_open(const char *name,int mode,nvs_handle_t *out){
 if(!strcmp(name,"lan")){
  assert(mode==NVS_READONLY&&locks[3]);
  if(saved_lan==LAN_MISSING)return ESP_ERR_NVS_NOT_FOUND;
  *out=2;return ESP_OK;
 }
 assert(!strcmp(name,"cb_cloud"));*out=1;return ESP_OK;
}
void nvs_close(nvs_handle_t h){assert(h==1||h==2);}
int nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *bytes){
 if(h==2){
  assert(!strcmp(key,"config")&&*bytes==sizeof(cb_lan_config_t));
  cb_lan_config_t c={0};
  if(saved_lan!=LAN_DAMAGED){strcpy(c.ssid,"wifi-only");strcpy(c.host,"auto");}
  if(saved_lan==LAN_PAIRED)strcpy(c.token,"0123456789abcdef0123456789abcdef");
  memcpy(out,&c,sizeof(c));return ESP_OK;
 }
 assert(h==1);if(fail_readback&&writes)return ESP_FAIL;
 if(!strcmp(key,"config")){if(!present)return ESP_ERR_NVS_NOT_FOUND;assert(*bytes>=sizeof(saved_config));*bytes=sizeof(saved_config);memcpy(out,&saved_config,*bytes);}
 else if(!strcmp(key,"ui")){if(!ui_present)return ESP_ERR_NVS_NOT_FOUND;assert(*bytes>=sizeof(saved_ui));*bytes=sizeof(saved_ui);memcpy(out,&saved_ui,*bytes);}
 else{assert(!strcmp(key,"ui_v2"));if(!ui_v2_present)return ESP_ERR_NVS_NOT_FOUND;assert(*bytes>=sizeof(saved_ui_v2));*bytes=sizeof(saved_ui_v2);memcpy(out,&saved_ui_v2,*bytes);}
 return ESP_OK;
}
int nvs_set_blob(nvs_handle_t h,const char *key,const void *value,size_t bytes){
 assert(h==1&&cb_reconfiguring&&locks[2]&&locks[3]);writes++;
 if(!strcmp(key,"config")){assert(bytes==sizeof(saved_config));memcpy(&saved_config,value,bytes);present=true;}
 else if(!strcmp(key,"ui")){assert(bytes==sizeof(saved_ui));memcpy(&saved_ui,value,bytes);ui_present=true;}
 else{assert(!strcmp(key,"ui_v2")&&bytes==sizeof(saved_ui_v2));memcpy(&saved_ui_v2,value,bytes);ui_v2_present=true;}
 return ESP_OK;
}
int nvs_commit(nvs_handle_t h){assert(h==1);commits++;return fail_commit?ESP_FAIL:ESP_OK;}
int nvs_get_u32(nvs_handle_t h,const char *key,uint32_t *out){assert(h==1&&!strcmp(key,"cache_block"));*out=saved_block;return ESP_OK;}
int nvs_set_u32(nvs_handle_t h,const char *key,uint32_t v){assert(h==1&&!strcmp(key,"cache_block"));saved_block=v;return ESP_OK;}
int mbedtls_sha256(const unsigned char *input,size_t n,unsigned char *out,int is224){assert(!is224);BCRYPT_ALG_HANDLE algorithm=NULL;assert(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,NULL,0)==0);BCRYPT_HASH_HANDLE hash=NULL;assert(BCryptCreateHash(algorithm,&hash,NULL,0,NULL,0,0)==0);assert(BCryptHashData(hash,(PUCHAR)input,(ULONG)n,0)==0);assert(BCryptFinishHash(hash,out,32,0)==0);BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(algorithm,0);return 0;}
char cb_boot_id[33]="00000000000000000000000000000000",cb_hardware_id[33]="001122334455";
const mbedtls_md_info_t *mbedtls_md_info_from_type(int type){
 static const mbedtls_md_info_t sha=MBEDTLS_MD_SHA256;return type==sha?&sha:NULL;
}
int mbedtls_md_hmac(const mbedtls_md_info_t *md,const unsigned char *key,size_t k,const unsigned char *data,size_t n,unsigned char *out){
 assert(md&&*md==MBEDTLS_MD_SHA256);BCRYPT_ALG_HANDLE alg=NULL;BCRYPT_HASH_HANDLE hash=NULL;
 assert(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,NULL,BCRYPT_ALG_HANDLE_HMAC_FLAG)==0);
 assert(BCryptCreateHash(alg,&hash,NULL,0,(PUCHAR)key,(ULONG)k,0)==0);
 assert(BCryptHashData(hash,(PUCHAR)data,(ULONG)n,0)==0&&BCryptFinishHash(hash,out,32,0)==0);
 BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(alg,0);return 0;
}
static char notice_saved[CB_ID];static unsigned review_lights,review_haptics;
void cb_review_light(void){assert(!cb_record_active);review_lights++;}
void cb_review_haptic(void){assert(!cb_record_active);review_haptics++;}
int nvs_get_str(nvs_handle_t h,const char *key,char *out,size_t *n){assert(h==1&&!strcmp(key,"review_seen"));if(!notice_saved[0])return ESP_ERR_NVS_NOT_FOUND;assert(*n>strlen(notice_saved));strcpy(out,notice_saved);*n=strlen(out)+1;return ESP_OK;}
int nvs_set_str(nvs_handle_t h,const char *key,const char *v){assert(h==1&&!strcmp(key,"review_seen")&&cb_reconfiguring&&locks[3]);strcpy(notice_saved,v);return ESP_OK;}
static const char *json="{\"enabled\":true,\"baseUrl\":\"https://cloud.example\",\"deviceId\":\"device_a\",\"workspaceId\":\"workspace_a\",\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}";
static void reset(void){memset(&runtime,0,sizeof(runtime));memset(&saved_config,0,sizeof(saved_config));memset(locks,0,sizeof(locks));memset(&nav,0,sizeof(nav));memset(seen,0,sizeof(seen));seen_next=0;applied=(ui_config_t){.format=1,.percent=1};displayed=0;show_percent=true;cb_record_active=cb_rec_pressed=cb_audio_unsaved=cb_display_busy=cb_shutdown_requested=cb_reconfiguring=false;cb_safe=true;cb_pending=0;busy_lock=writes=commits=draw_requests=pm_wakes=0;reminder_epoch=reminder_wake_at=0;present=fail_commit=fail_readback=ui_present=ui_v2_present=shake=knock=standby=false;saved_block=0;cache_blocked=false;now=1000;memset(&cb_bundle,0,sizeof(cb_bundle));cb_selected=CB_BUILTIN_HOME;cb_display_requested=-1;}
static void reboot(void){memset(locks,0,sizeof(locks));cb_reconfiguring=false;cb_cloud_init();cb_cloud_ui_init();}
static void receive(const char *text){cJSON *j=cJSON_Parse(text);assert(j);cb_cloud_ui_receive(j);cJSON_Delete(j);}
static void first_bind_setup(void){
 reset();cb_pending=1;cb_storage_ready=true;pending_owners_verified=upload_allowed=true;
 runtime_paired=configuration_fault=false;saved_lan=LAN_MISSING;
 pending_owner_checks=0;verified_owner[0]=0;
}
static void test_first_pending_bind(void){
 first_bind_setup();cb_cloud_config_t candidate={0};char expected[65];
 assert(cb_cloud_config_parse(json,&runtime,&candidate));cb_cloud_owner(&candidate,expected);
 assert(!cb_cloud_reconfigure(json,false)&&pending_owner_checks==1&&!strcmp(verified_owner,expected));
 assert(cb_pending==1&&writes==1&&commits==2&&saved_block&&locks[2]&&locks[3]);
 reboot();assert(cb_cloud_enabled()&&cb_pending==1);
 first_bind_setup();saved_lan=LAN_WIFI_ONLY;
 assert(!cb_cloud_reconfigure(json,false)&&pending_owner_checks==1&&cb_pending==1);
 first_bind_setup();pending_owners_verified=false;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"ownership_unverified")&&pending_owner_checks==1);
 assert(!writes&&!commits&&!cb_reconfiguring&&cb_pending==1);
 first_bind_setup();cb_storage_ready=false;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"ownership_unverified")&&pending_owner_checks==1&&!writes);
 first_bind_setup();runtime_paired=true;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"pending_other_receiver")&&!pending_owner_checks&&!writes);
 first_bind_setup();saved_lan=LAN_PAIRED;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"pending_other_receiver")&&!pending_owner_checks&&!writes);
 first_bind_setup();saved_lan=LAN_DAMAGED;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"pending_other_receiver")&&!pending_owner_checks&&!writes);
 first_bind_setup();upload_allowed=false;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"pending_other_receiver")&&!pending_owner_checks&&!writes);
 first_bind_setup();present=true;saved_config=candidate;saved_config.enabled=0;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"pending_other_receiver")&&!pending_owner_checks&&!writes);
 first_bind_setup();present=true;saved_config.version=999;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"pending_other_receiver")&&!pending_owner_checks&&!writes);
 first_bind_setup();cache_blocked=true;
 assert(!strcmp(cb_cloud_reconfigure(json,false),"pending_other_receiver")&&!pending_owner_checks&&!writes);
 reset();
 puts("PASS first cloud bind: preserves the outbox, verifies candidate owner and storage, rejects paired, damaged or restricted paths");
}
static void test_knock_preference(void){
 reset();assert(!cb_cloud_reconfigure(json,false));reboot();
 receive("{\"cloudConfig\":{\"version\":2,\"settings\":{\"batteryPercent\":false,\"shakeToFlip\":true}}}");
 assert(ui_present&&applied.version==2&&!knock&&shake&&!show_percent);
 receive("{\"cloudConfig\":{\"version\":3,\"settings\":{\"tripleTapToRecord\":\"true\"}}}");
 assert(!ui_v2_present&&applied.version==2&&!knock);
 fail_readback=true;receive("{\"cloudConfig\":{\"version\":3,\"settings\":{\"tripleTapToRecord\":true}}}");
 assert(ui_v2_present&&applied.version==2&&!knock);fail_readback=false;
 receive("{\"cloudConfig\":{\"version\":3,\"settings\":{\"tripleTapToRecord\":true}}}");
 assert(knock&&applied.version==3&&saved_ui.version==2&&saved_ui_v2.format==2&&!show_percent&&shake);
 knock=false;reboot();assert(knock);
 receive("{\"cloudConfig\":{\"version\":4,\"settings\":{\"batteryPercent\":true}}}");
 assert(knock&&applied.version==4&&show_percent);
 cb_record_active=true;receive("{\"cloudConfig\":{\"version\":5,\"settings\":{\"tripleTapToRecord\":false}}}");
 assert(knock&&applied.version==4);cb_record_active=false;
 receive("{\"cloudConfig\":{\"version\":5,\"settings\":{\"tripleTapToRecord\":false}}}");
 assert(!knock&&applied.version==5);
 saved_ui_v2.knock=1;strcpy(runtime.workspace_id,"another-owner");cb_cloud_ui_init();assert(!knock);
 strcpy(runtime.workspace_id,"workspace_a");saved_ui.version=6;cb_cloud_ui_init();
 assert(!knock&&applied.version==6&&shake&&!show_percent);
 receive("{\"cloudConfig\":{\"version\":6,\"settings\":{\"tripleTapToRecord\":true}}}");
 assert(knock&&applied.version==6&&applied.format==2&&saved_ui.version==6);
 puts("PASS opt-in knock config: legacy rollback, invalid type, durable apply, omission, REC exclusion, explicit disable and wrong-owner isolation");
}
static void test_cache_navigation(void){
 reset();assert(!cb_cloud_reconfigure(json,false));reboot();cb_cloud_events_init(NULL);nav_waiting=false;
 receive("{\"cloudConfig\":{\"version\":2,\"settings\":{\"batteryPercent\":false}}}");unsigned config_hint=cb_cloud_events_refresh_pending();assert(config_hint);
 receive("{\"cloudConfig\":{\"version\":2,\"settings\":{\"batteryPercent\":false}}}");assert(cb_cloud_events_refresh_pending()==config_hint);cb_cloud_events_refresh_complete(config_hint);
 receive("{\"cloudNavigation\":{\"operationId\":\"task_focus_cache\",\"bundleRevision\":\"task-r\",\"frameId\":\"task-frame\",\"expiresInMs\":15000}}");
 unsigned hint=cb_cloud_events_refresh_pending();assert(hint&&cb_cloud_ui_pending()&&cb_cloud_ui_remaining_ms()==15000);cb_display_requested=-1;
 cb_cloud_ui_poll();assert(nav.phase==0&&cb_display_requested==-1&&!nav.state);
 /* A completed cache is still not a glass/display receipt. */
 strcpy(cb_bundle.revision,"task-r");cb_bundle.count=1;strcpy(cb_bundle.pages[0].id,"task-frame");cb_bundle.pages[0].appearance=CB_TASK;
 cb_cloud_events_refresh_complete(hint);assert(!cb_cloud_events_refresh_pending()&&cb_cloud_ui_pending());cb_cloud_ui_poll();assert(nav.phase==1&&cb_display_requested==0&&!nav.state);
 cb_cloud_ui_shown_locked(2,&cb_bundle.pages[0],"task-r");assert(!cb_cloud_ui_pending()&&nav.phase==2&&!strcmp(nav.state,"displayed"));
 puts("PASS required cache: new config/nav hints, missing Task frame waits, cache completion never marks shown, exact draw alone completes navigation");
}
int main(void){
 test_first_pending_bind();
 reset();cb_cloud_init();assert(!cb_cloud_faulted());present=true;saved_config.version=999;cb_cloud_init();assert(cb_cloud_faulted()&&!cb_cloud_enabled()&&cache_blocked);assert(!cb_cloud_reconfigure(json,false));reboot();assert(!cb_cloud_faulted()&&cb_cloud_enabled());reset();saved_block=1;cb_cloud_init();assert(cb_cloud_faulted());reset();char host[161];unsigned port;assert(cb_cloud_origin("https://cloud.example:8443",host,&port)&&port==8443&&!strcmp(host,"cloud.example"));
 const char *bad[]={"http://cloud.example","https://x/","https://u@x","https://x?token=a","https://x#x","https://x:0","https://x:65536","https://-x.example","https://x..y","https://x\\evil","https://x\r\n"};for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!cb_cloud_origin(bad[i],host,&port));
 cb_cloud_config_t parsed={0};assert(cb_cloud_config_parse(json,&runtime,&parsed));assert(!cb_cloud_config_parse("{\"enabled\":false,\"enabled\":true}",&parsed,&runtime));assert(!cb_cloud_config_parse("{\"enabled\":true}",&parsed,&runtime));assert(!cb_cloud_config_parse("{\"enabled\":false,\"secret\":true}",&parsed,&runtime));
 reset();assert(!cb_cloud_reconfigure(json,false)&&writes==1&&commits==2&&saved_block&&cb_reconfiguring&&locks[2]&&locks[3]);reboot();assert(cb_cloud_enabled());char owner_a[65],owner_b[65];cb_cloud_owner(cb_cloud_config(),owner_a);assert(cb_hash_valid(owner_a));parsed=runtime;memset(parsed.token,'b',64);cb_cloud_owner(&parsed,owner_b);assert(!strcmp(owner_a,owner_b));strcpy(parsed.workspace_id,"workspace_b");cb_cloud_owner(&parsed,owner_b);assert(strcmp(owner_a,owner_b));
 cb_bundle.count=1;strcpy(cb_bundle.revision,"old_account");cb_display_valid=cb_display_context_valid=true;cb_cloud_cache_guard();assert(!cb_bundle.count&&!cb_bundle.revision[0]&&!cb_display_context_valid);cb_cloud_cache_accept();assert(!saved_block&&!cache_blocked);
 cb_pending=1;
 char move[]="{\"baseUrl\":\"https://new.example\",\"proof\":\"40f3d7aea6b822e0cc1a579404910cf8f72e8e5bf3f440318278727765cb21bf\"}";
 cb_boot_id[0]='1';assert(cb_cloud_relocate(move));cb_boot_id[0]='0';
 assert(!cb_cloud_relocate(move));assert(cb_pending==1&&!strcmp(saved_config.base_url,"https://new.example"));reboot();
 assert(cb_cloud_relocate(move));cb_pending=0;assert(!cb_cloud_reconfigure(json,false));reboot();
 cb_pending=1;unsigned before=writes;assert(!strcmp(cb_cloud_reconfigure(NULL,true),"pending_other_receiver")&&writes==before&&!cb_reconfiguring);char rotated[512];strcpy(rotated,json);char *token=strstr(rotated,"aaaaaaaa");memset(token,'b',64);assert(!cb_cloud_reconfigure(rotated,false)&&writes==before+1);reboot();
 cJSON *status=cJSON_CreateObject();cb_cloud_config_status(status);char *status_text=cJSON_PrintUnformatted(status);assert(!strstr(status_text,"aaaa")&&!strstr(status_text,"bbbb")&&!cJSON_GetObjectItem(status,"token"));free(status_text);cJSON_Delete(status);
 cb_pending=0;cb_record_active=true;assert(!strcmp(cb_cloud_reconfigure(NULL,true),"busy"));cb_record_active=false;cb_audio_unsaved=true;assert(!strcmp(cb_cloud_reconfigure(NULL,true),"unsaved_audio_in_ram"));cb_audio_unsaved=false;
 receive("{\"cloudConfig\":{\"version\":2,\"settings\":{\"batteryPercent\":false,\"shakeToFlip\":true}}}");assert(applied.version==2&&!displayed&&!show_percent&&shake);xSemaphoreTake(cb_lock,1);cb_cloud_ui_shown_locked(1,NULL,"");assert(!displayed);cb_cloud_ui_shown_locked(2,NULL,"");xSemaphoreGive(cb_lock);assert(displayed==2);unsigned saved_writes=writes;receive("{\"cloudConfig\":{\"version\":2,\"settings\":{\"batteryPercent\":true}}}");assert(writes==saved_writes&&!show_percent);
 cb_record_active=true;receive("{\"cloudConfig\":{\"version\":3,\"settings\":{\"batteryPercent\":true}}}");assert(applied.version==2);cb_record_active=false;
 receive("{\"cloudNavigation\":{\"operationId\":\"open_1\",\"bundleRevision\":\"r1\",\"frameId\":\"frame1\",\"expiresInMs\":1000}}");strcpy(cb_bundle.revision,"r2");cb_bundle.count=1;strcpy(cb_bundle.pages[0].id,"frame1");cb_cloud_ui_poll();assert(nav.phase==0);now+=500;receive("{\"cloudNavigation\":{\"operationId\":\"open_1\",\"bundleRevision\":\"r1\",\"frameId\":\"frame1\",\"expiresInMs\":1000}}");assert(nav.expires==2000);strcpy(cb_bundle.revision,"r1");cb_cloud_ui_poll();assert(nav.phase==1&&cb_display_requested==0&&!nav.state);xSemaphoreTake(cb_lock,1);cb_cloud_ui_shown_locked(2,&cb_bundle.pages[0],"r1");xSemaphoreGive(cb_lock);assert(nav.phase==2&&!strcmp(nav.state,"displayed"));
 receive("{\"cloudNavigation\":{\"operationId\":\"open_2\",\"bundleRevision\":\"r1\",\"frameId\":\"frame1\",\"expiresInMs\":1000}}");standby=true;now+=1000;cb_cloud_ui_poll();assert(nav.phase==2&&!strcmp(nav.state,"expired"));standby=false;cb_cloud_ui_poll();assert(!strcmp(nav.state,"expired"));
 receive("{\"cloudNavigation\":{\"operationId\":\"wake_1\",\"bundleRevision\":\"r1\",\"frameId\":\"frame1\",\"expiresInMs\":1000}}");standby=true;cb_record_active=true;cb_cloud_ui_poll();assert(nav.phase==0);cb_record_active=false;cb_cloud_ui_poll();assert(nav.phase==1&&cb_display_requested==0);cb_cloud_ui_shown_locked(2,&cb_bundle.pages[0],"r1");assert(nav.phase==2&&!strcmp(nav.state,"displayed"));standby=false;
 unsigned old_draw=draw_requests,old_wakes=pm_wakes;
 receive("{\"unixMs\":1900000000000,\"nextReminderUnixMs\":1900000060000}");assert(reminder_wake_at==now+40000);
 now+=39999;standby=true;cb_cloud_ui_poll();assert(pm_wakes==old_wakes);
 now++;cb_record_active=true;cb_cloud_ui_poll();assert(pm_wakes==old_wakes);
 cb_record_active=false;cb_cloud_ui_poll();assert(pm_wakes==old_wakes+1&&draw_requests==old_draw&&!standby);
 receive("{\"unixMs\":1900000040000,\"nextReminderUnixMs\":1900000060000}");cb_cloud_ui_poll();assert(pm_wakes==old_wakes+1&&!reminder_wake_at);
 receive("{\"unixMs\":1900000040000,\"nextReminderUnixMs\":1900000100000}");assert(reminder_wake_at);
 receive("{\"unixMs\":1900000040000,\"nextReminderUnixMs\":0}");assert(!reminder_wake_at&&!reminder_epoch);
 cb_record_active=true;receive("{\"reviewNotice\":{\"id\":\"review_daily_one\",\"signal\":true}}");assert(!review_lights);
 cb_record_active=false;receive("{\"reviewNotice\":{\"id\":\"review_daily_one\",\"signal\":true}}");assert(review_lights==1&&review_haptics==1);
 receive("{\"reviewNotice\":{\"id\":\"review_daily_one\",\"signal\":true}}");assert(review_lights==1);
 reset();assert(!cb_cloud_reconfigure(json,false));reboot();cb_pending=0;fail_commit=true;assert(!strcmp(cb_cloud_reconfigure(rotated,false),"persistence_failed")&&cb_reconfiguring);reset();fail_readback=true;assert(!strcmp(cb_cloud_reconfigure(json,false),"persistence_failed")&&cb_reconfiguring);
 /* A paired LAN host uses the same bounded navigation; cloud settings remain isolated. */
 reset();assert(!cb_cloud_enabled());cb_bundle.count=1;strcpy(cb_bundle.revision,"local-r");strcpy(cb_bundle.pages[0].id,"task-frame");
 receive("{\"cloudConfig\":{\"version\":9,\"settings\":{\"batteryPercent\":false}},\"cloudNavigation\":{\"operationId\":\"local-focus-1\",\"bundleRevision\":\"local-r\",\"frameId\":\"task-frame\",\"expiresInMs\":1000}}");
 assert(applied.version==0&&show_percent);cb_record_active=true;cb_cloud_ui_poll();assert(nav.phase==0&&cb_display_requested==-1);
 cb_record_active=false;cb_cloud_ui_poll();assert(nav.phase==1&&cb_display_requested==0);
 cb_cloud_ui_shown_locked(0,&cb_bundle.pages[0],"local-r");assert(nav.phase==2&&!strcmp(nav.state,"displayed"));
 cJSON *local_status=cJSON_CreateObject();cb_cloud_ui_status(local_status);assert(cJSON_GetObjectItem(local_status,"cloudNavigation")&&!cJSON_GetObjectItem(local_status,"cloudConfigAppliedVersion"));cJSON_Delete(local_status);
 cb_selected=CB_BUILTIN_HOME;cb_display_requested=-1;receive("{\"cloudNavigation\":{\"operationId\":\"local-focus-1\",\"bundleRevision\":\"local-r\",\"frameId\":\"task-frame\",\"expiresInMs\":1000}}");cb_cloud_ui_poll();assert(cb_display_requested==-1&&cb_selected==CB_BUILTIN_HOME);
 test_cache_navigation();test_knock_preference();
 puts("PASS cloud: strict origin/config, independent NVS, pending account isolation, stable token rotation, cache invalidation before account switch, redacted status, REC exclusion, uncertain persistence blocked; applied vs displayed and exact-frame navigation expiry/dedup");
}
