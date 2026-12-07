#include "app.h"
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
#include "local_sparks_storage.h"
#include "local_spark_view.h"
#endif
#include "upload_metadata.h"
#include "action_dictation.h"
#include "device_panel.h"
#include "panel_transport.h"
#include "device_settings.h"
#include "reading_context.h"
#include "cloud_config.h"
#include "cloud_events.h"
#include "frame_payload.h"
#include "frame_fetch.h"
#include "cloud_transport.h"
#include "cloud_ui.h"
#include "live_pcm.h"
#include "device_tools.h"
#include "peripherals.h"
#include "imu.h"
#include "hardware_diagnostics.h"
#include "books.h"
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
#include "reader_system_font.h"
#endif
#include "power_idle.h"
#include "network_config.h"
#include "network_profiles.h"
#include "wifi_profile_policy.h"
#include "wifi_scan.h"
#include "receiver_handover.h"
#include "network_status.h"
#include "item_receipt.h"
#include "wifi_diagnostics.h"
#include "receiver_route.h"
#include "retry_policy.h"
#include "delivery_policy.h"
#include "upload_audio_proof.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "upload_audio_cursor.h"
#include "upload_bootstrap.h"
#endif
#include "power_control.h"
#include "connection_feedback.h"
#include "record_ui.h"
#include "radio_quiesce.h"
#include "capture_routing.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
static cb_lan_config_t config;
static cb_wifi_profiles_t wifi_profiles;
static cb_wifi_profile_policy_t profile_policy;
static atomic_bool profile_failed;
static unsigned profile_switches;
static bool configured,paired;
static atomic_bool radio_initialized;
static atomic_bool radio_suspended,radio_quiescing;
static atomic_bool nearby_lease;
static atomic_bool lease_ip_seen;
static SemaphoreHandle_t radio_lock;
static atomic_uint requests_in_flight;
static atomic_bool capabilities_known;
#ifndef CB_BOARD_V3_NON_TOUCH
static atomic_bool bootstrap_upload_permit;
#endif
static _Atomic(TaskHandle_t) upload_task,status_worker,control_worker;
static atomic_bool dictation_status_requested;
static atomic_uint link_generation;
static atomic_uint audio_retry_activity_ms;
static atomic_int foreground_slot_plus_one;
#ifdef CB_BOARD_V3_NON_TOUCH
/* Only the upload worker reads or writes the radio admission deadline. */
static uint64_t standby_raw_until;
static bool standby_raw_step;
static atomic_bool standby_station_start;
static bool standby_raw_admission(bool raw){
    return raw&&standby_raw_step&&cb_pm_standby_pending()&&!cb_rec_pressed&&cb_settings_upload_allowed()&&cb_now()<standby_raw_until;
}
#else
static bool standby_raw_admission(bool raw){(void)raw;return false;}
#endif
bool cb_network_defer_background(void){
    unsigned age_ms=(uint32_t)cb_now()-atomic_load(&audio_retry_activity_ms);
    return cb_cloud_enabled()&&cb_settings_upload_allowed()&&cb_pending&&age_ms<45000u;
}
static void notify_worker(TaskHandle_t worker){if(worker)xTaskNotifyGive(worker);}
void cb_network_dictation_status_wake(void){
    atomic_store(&dictation_status_requested,true);
    notify_worker(atomic_load(&status_worker));
}
#ifdef CB_BOARD_V3_NON_TOUCH
static atomic_bool home_status_requested;
void cb_network_home_status_wake(void){
    if(!cb_cloud_enabled())return;
    atomic_store(&home_status_requested,true);
    notify_worker(atomic_load(&status_worker));
}
static atomic_bool spark_history_requested;
void cb_network_spark_history_wake(void){
    atomic_store(&spark_history_requested,true);
    cb_network_wake();
}
#endif
void cb_network_wake(void){
    notify_worker(atomic_load(&upload_task));
#ifdef CB_BOARD_V3_NON_TOUCH
    notify_worker(atomic_load(&control_worker));
    notify_worker(atomic_load(&status_worker));
#endif
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_network_oc_list_changed(void){
    if(!cb_cloud_enabled())return;
    /* A completed OC can already be visible in the native card while its
       list is still cached. Use the normal verified-bundle path and its
       retry schedule, and release only an idle parked voice socket. */
    cb_cloud_events_refresh_hint();
    cb_live_http_yield();
    notify_worker(atomic_load(&upload_task));
}
#endif
void cb_network_upload_wake(void){
    if(cb_pending)atomic_store(&audio_retry_activity_ms,(uint32_t)cb_now());
    notify_worker(atomic_load(&upload_task));
}
void cb_network_record_saved(int slot,const char *id){
    if(cb_cloud_enabled()&&!cb_always_on){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(!strcmp(id,cb_record_id))atomic_store(&foreground_slot_plus_one,slot+1);
        xSemaphoreGive(cb_lock);
    }
    cb_network_upload_wake();
}
static atomic_bool live_audio_reuse;
static atomic_bool rediscover;
static SemaphoreHandle_t host_lock;
static cb_receiver_route_t receiver_route;
static cb_retry_t receiver_retry;
static atomic_uint transport_failures;
static char discovered[16],owner[65],nonce[CB_ID];
static char action_id[33],action_thread[CB_ID],action_message[CB_ID];
static bool action_pending,action_created,action_check_first;
static uint64_t action_deadline;
static char action_frame[CB_ID];
static int settings_version=-1;
#ifdef CB_BOARD_V3_NON_TOUCH
static cb_upload_boot_t cold_upload;
static atomic_bool routine_heartbeat, fetching_receipt_card, fetching_kanshan;
static char received_result_id[CB_ID];
/* The upload worker alone sets this pair around its ordinary cold step. */
static bool cold_upload_active;
static unsigned cold_upload_epoch;
static void cold_upload_scope_locked(void){
    bool connected=paired&&cb_wifi_ready&&!cb_reconfiguring&&!nearby_lease&&!radio_suspended&&
        !cb_power_shutting_down()&&!cb_pm_standby_pending();
    cb_upload_boot_scope(&cold_upload,atomic_load(&link_generation),connected?owner:"");
}
bool cb_network_spark_owner_locked(const char expected[65]){
    return paired && expected[0] && !strcmp(expected,owner);
}
/* Only the currently open, receiver-bound history row can ask a status POST
   to release the shared TLS lane. Never grant this to an ordinary card poll. */
unsigned cb_network_spark_http_session(const char *recording,size_t length){
    if(cb_pending||cb_pm_standby_pending()||cb_management_active())return 0;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_record_ui_t ui=cb_record_ui_snapshot_locked();
    bool current=ui.spark_history&&strlen(ui.id)==length&&!memcmp(ui.id,recording,length)&&
        cb_live_spark_history_current_locked(ui.spark_history);
    xSemaphoreGive(cb_lock);
    return current?ui.spark_history:0;
}
#endif
bool cb_network_owner(char result[65]){
    xSemaphoreTake(cb_lock,portMAX_DELAY);strcpy(result,owner);bool ok=paired;xSemaphoreGive(cb_lock);return ok;
}
static bool current_ap(void){
    wifi_ap_record_t ap={0};bool matches=esp_wifi_sta_get_ap_info(&ap)==ESP_OK&&strnlen((char *)ap.ssid,sizeof(ap.ssid))==strlen(config.ssid)&&!memcmp(ap.ssid,config.ssid,strlen(config.ssid));memset(&ap,0,sizeof(ap));return matches;
}
static void ip_ready(void){
    bool new_link=!cb_wifi_ready;cb_wifi_ready=true;
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Scheduled standby windows alone never erase a recording's backoff. */
    if(new_link){
        if(!atomic_exchange(&standby_station_start,false))atomic_fetch_add(&link_generation,1);
        if(!cb_pm_standby_pending())cb_live_prepare();
    }
#else
    if(new_link){atomic_fetch_add(&link_generation,1);cb_live_prepare();}
#endif
    notify_worker(atomic_load(&status_worker));
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!cb_pm_standby_pending())notify_worker(atomic_load(&control_worker));
#endif
    cb_network_upload_wake();cb_live_committed();
}
static void event(void *arg,esp_event_base_t base,int32_t id,void *data){
    (void)arg;(void)data;
    if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_DISCONNECTED){
        wifi_event_sta_disconnected_t *disconnected=data;
        if(disconnected&&disconnected->reason!=WIFI_REASON_ASSOC_LEAVE&&!nearby_lease)profile_failed=true;
        lease_ip_seen=false;
        cb_network_state_disconnect(disconnected?disconnected->reason:0);rediscover=true;
    }
    if((base==WIFI_EVENT&&id==WIFI_EVENT_STA_CONNECTED)||(base==IP_EVENT&&id==IP_EVENT_STA_LOST_IP)){
        lease_ip_seen=false;
        cb_network_state_disconnect(-1);rediscover=true;
    }
    if(base==IP_EVENT&&id==IP_EVENT_STA_GOT_IP){
        if(nearby_lease){lease_ip_seen=true;return;} /* Phone owns trial proof. */
        if(current_ap())ip_ready();
    }
}
bool cb_network_init(void){
    radio_lock=xSemaphoreCreateMutex();if(!radio_lock)return false;
    cb_cloud_init();if(!cb_cloud_transport_init())return false;
    configured=cb_lan_load_network(&config);cb_wifi_profiles_load(&wifi_profiles);
    paired=!cb_cloud_faulted()&&configured&&(config.token[0]||cb_cloud_enabled());
    if(cb_cloud_faulted())owner[0]=0;else if(cb_cloud_enabled())cb_cloud_owner(cb_cloud_config(),owner);else cb_lan_owner(config.token,owner);
    cb_cloud_cache_guard();cb_cloud_events_init(cb_cloud_enabled()?owner:"");
    cb_network_state_init(configured,paired,configured);
    if(!configured)return false;
    if(paired&&!owner[0]){cb_error("Receiver identity initialization failed");return false;}
    host_lock=xSemaphoreCreateMutex();if(!host_lock)return false;
    esp_err_t e=esp_netif_init();if(e!=ESP_OK&&e!=ESP_ERR_INVALID_STATE)return false;
    e=esp_event_loop_create_default();if(e!=ESP_OK&&e!=ESP_ERR_INVALID_STATE)return false;
    esp_netif_t *station=esp_netif_create_default_wifi_sta();if(!station)return false;
    cb_wifi_diagnostics_interface(station);
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    if(esp_wifi_init(&init)!=ESP_OK||
       esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,event,NULL)!=ESP_OK||
       esp_event_handler_register(IP_EVENT,ESP_EVENT_ANY_ID,event,NULL)!=ESP_OK)return false;
    if(wifi_profiles.count){strcpy(config.ssid,wifi_profiles.profiles[wifi_profiles.preferred].ssid);strcpy(config.password,wifi_profiles.profiles[wifi_profiles.preferred].password);}
    cb_wifi_profile_policy_init(&profile_policy,wifi_profiles.count,wifi_profiles.preferred);
    cb_wifi_profiles_runtime(wifi_profiles.revision,wifi_profiles.count?(int)wifi_profiles.preferred:-1,0);
    wifi_config_t wifi={0};if(!cb_lan_wifi_fields(&config,wifi.sta.ssid,wifi.sta.password))return false;
    wifi.sta.scan_method=WIFI_ALL_CHANNEL_SCAN;wifi.sta.sort_method=WIFI_CONNECT_AP_BY_SIGNAL;wifi.sta.failure_retry_cnt=1;
    if(esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK||esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK||
       esp_wifi_set_config(WIFI_IF_STA,&wifi)!=ESP_OK||esp_wifi_start()!=ESP_OK)return false;
    radio_initialized=true;cb_network_state_init(true,paired,false);cb_wifi_connect_attempt();cb_wifi_profile_policy_started(&profile_policy,profile_policy.current,cb_now());return true;
}
bool cb_network_reconfiguration_allowed(void){return !nearby_lease&&!atomic_load(&requests_in_flight);}
static bool profile_scan_cancel(void *unused){(void)unused;return cb_record_active||cb_display_busy||cb_reconfiguring||cb_power_shutting_down();}
/* Called only by the network worker under radio_lock; no pairing/NVS changes. */
static void profile_reconnect(uint64_t now,bool allowed){
    wifi_ap_record_t ap={0};bool associated=esp_wifi_sta_get_ap_info(&ap)==ESP_OK;memset(&ap,0,sizeof(ap));
    bool permitted=allowed&&!atomic_load(&requests_in_flight);
    int next=cb_wifi_profile_policy_next(&profile_policy,now,cb_wifi_ready,associated,permitted,profile_failed,0);
    if(next<0)return;
    /* Select only stored SSIDs. A missed/hidden SSID remains eligible. */
    if(wifi_profiles.count>1&&profile_policy.attempting==false&&profile_switches<UINT32_MAX){
        bool expected=false;
        if(atomic_compare_exchange_strong(&nearby_lease,&expected,true)){
            if(!atomic_load(&requests_in_flight)&&!profile_scan_cancel(NULL)){
                (void)esp_wifi_disconnect();cb_wifi_network_t visible[20];size_t count=0;unsigned mask=0;
                if(!cb_wifi_scan_collect(visible,20,&count,profile_scan_cancel,NULL))for(size_t i=0;i<count;i++)for(unsigned j=0;j<wifi_profiles.count;j++)if(!strcmp(visible[i].ssid,wifi_profiles.profiles[j].ssid)&&strcmp(visible[i].security,"unsupported"))mask|=1u<<j;
                next=cb_wifi_profile_policy_next(&profile_policy,cb_now(),false,false,!profile_scan_cancel(NULL),false,mask);
            }else next=-1;
            nearby_lease=false;
        }else next=-1;
    }
    if(next<0||profile_scan_cancel(NULL))return;
    wifi_config_t candidate={0};cb_lan_config_t selected=config;
    strcpy(selected.ssid,wifi_profiles.profiles[next].ssid);strcpy(selected.password,wifi_profiles.profiles[next].password);
    if(!cb_lan_wifi_fields(&selected,candidate.sta.ssid,candidate.sta.password)){memset(&selected,0,sizeof(selected));return;}
    candidate.sta.scan_method=WIFI_ALL_CHANNEL_SCAN;candidate.sta.sort_method=WIFI_CONNECT_AP_BY_SIGNAL;candidate.sta.failure_retry_cnt=1;
    /* REC admission uses this same lock. The short RAM radio mutation cannot
       race a new capture; scans above remain cancellable by REC. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool admitted=!cb_record_active&&!cb_display_busy&&!cb_reconfiguring&&!cb_shutdown_requested&&!atomic_load(&requests_in_flight);
    if(admitted)cb_reconfiguring=true;
    xSemaphoreGive(cb_lock);
    bool hw=admitted&&xSemaphoreTake(cb_hw_lock,0)==pdTRUE;
    if(!hw){if(admitted){xSemaphoreTake(cb_lock,portMAX_DELAY);cb_reconfiguring=false;xSemaphoreGive(cb_lock);}memset(&selected,0,sizeof(selected));memset(&candidate,0,sizeof(candidate));return;}
    cb_network_state_disconnect(-1);(void)esp_wifi_disconnect();
    bool applied=esp_wifi_set_config(WIFI_IF_STA,&candidate)==ESP_OK;
    if(applied){
        if((unsigned)next!=profile_policy.current)profile_switches++;
        strcpy(config.ssid,selected.ssid);strcpy(config.password,selected.password);
        cb_wifi_profiles_runtime(wifi_profiles.revision,next,profile_switches);profile_failed=false;cb_wifi_connect_attempt();
    }else{profile_failed=true;profile_policy.tried|=1u<<next;}
    cb_wifi_profile_policy_started(&profile_policy,applied?(unsigned)next:profile_policy.current,cb_now());
    xSemaphoreGive(cb_hw_lock);xSemaphoreTake(cb_lock,portMAX_DELAY);cb_reconfiguring=false;xSemaphoreGive(cb_lock);
    memset(&selected,0,sizeof(selected));memset(&candidate,0,sizeof(candidate));
}
static bool discover(void){
    if(!paired)return false;
    if(discovered[0])return true;
    int fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(fd<0)return false;
    int yes=1;struct timeval timeout={.tv_sec=0,.tv_usec=700000};
    setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&yes,sizeof(yes));setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    struct sockaddr_in target={.sin_family=AF_INET,.sin_port=htons(18428),.sin_addr.s_addr=INADDR_BROADCAST},source={0};
    socklen_t size=sizeof(source);char text[48],reply[8];snprintf(text,sizeof(text),"CTD1 %s",config.token);
    sendto(fd,text,strlen(text),0,(struct sockaddr *)&target,sizeof(target));
    // Some hotspots forward a subnet broadcast but suppress 255.255.255.255.
    // This is discovery only; the gateway is never treated as the receiver.
    esp_netif_t *station=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info={0};
    if(station&&esp_netif_get_ip_info(station,&info)==ESP_OK&&info.ip.addr&&info.netmask.addr){
        uint32_t broadcast=info.ip.addr|~info.netmask.addr;
        if(broadcast!=INADDR_BROADCAST){target.sin_addr.s_addr=broadcast;sendto(fd,text,strlen(text),0,(struct sockaddr *)&target,sizeof(target));}
    }
    int count=recvfrom(fd,reply,sizeof(reply),0,(struct sockaddr *)&source,&size);
    bool ok=count==4&&!memcmp(reply,"CTD1",4)&&inet_ntop(AF_INET,&source.sin_addr,discovered,sizeof(discovered))&&cb_lan_private_ip(discovered);
    close(fd);if(!ok)discovered[0]=0;return ok;
}
bool cb_book_source_available(cb_book_source_t source){
    return source!=CB_BOOK_UNBOUND&&cb_book_route(source,cb_cloud_enabled(),configured&&config.token[0])==source;
}
static cJSON *request_active(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status,bool prepare,cb_book_source_t source,bool standby_spark,cb_chunk_wait_t *chunk_wait){
    *status=-1;if(!paired||!cb_wifi_ready||cb_reconfiguring||cb_power_shutting_down())return NULL;
    if(source!=CB_BOOK_UNBOUND&&strncmp(path,"/v1/books/device/",17))return NULL;
    bool cloud=cb_cloud_enabled();
    cb_book_source_t route=cb_book_route(source,cloud,configured&&config.token[0]);
    if(route==CB_BOOK_UNBOUND)return NULL;
    if(route==CB_BOOK_CLOUD){
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        if(chunk_wait)return cb_cloud_chunk_request(path,body,cap,status,chunk_wait);
        if(standby_spark)return cb_cloud_standby_spark_result(path,cap,status,standby_raw_until);
#else
        (void)standby_spark;(void)chunk_wait;
#endif
        return prepare?cb_cloud_prepare_request(method,path,body,cap,status):cb_cloud_request(method,path,body,cap,status);
    }
    bool local_book=source==CB_BOOK_LAN&&cloud;
    char selected_host[16];
    if(xSemaphoreTake(host_lock,pdMS_TO_TICKS(1000))!=pdTRUE)return NULL;
    if(atomic_exchange(&rediscover,false)){discovered[0]=0;cb_retry_reset(&receiver_retry);}
    if(cb_retry_remaining(&receiver_retry,cb_now())){xSemaphoreGive(host_lock);return NULL;}
    bool fixed=cb_receiver_use_fixed(&receiver_route,!strcmp(config.host,"auto"),discovered[0]!=0,cb_now());
    bool found=fixed||discover();
    snprintf(selected_host,sizeof(selected_host),"%s",fixed?config.host:discovered);
    if(!found)cb_retry_defer(&receiver_retry,cb_now(),2000);
    xSemaphoreGive(host_lock);
    if(!local_book)cb_network_state_host(found?selected_host:"");
    if(!found)return NULL;
    char url[200],bearer[48];const char *host=selected_host;
    snprintf(url,sizeof(url),"http://%s:18427%s",host,path);snprintf(bearer,sizeof(bearer),"Bearer %s",config.token);
    char *encoded=body?cJSON_PrintUnformatted(body):NULL;
    if(body&&!encoded)return NULL;
    esp_http_client_config_t c={.url=url,.timeout_ms=2500,.buffer_size=1024,.disable_auto_redirect=true};
    esp_http_client_handle_t client=esp_http_client_init(&c);char *response=NULL;cJSON *result=NULL;
    if(!client)goto done;
    esp_http_client_set_method(client,method);esp_http_client_set_header(client,"Authorization",bearer);
    esp_http_client_set_header(client,"Connection","close");
    esp_http_client_set_header(client,"X-Continue-Display-Profile",CB_PROFILE);
    if(body)esp_http_client_set_header(client,"Content-Type","application/json");
    int length=encoded?(int)strlen(encoded):0;
    if(esp_http_client_open(client,length)!=ESP_OK)goto done;
    uint64_t deadline=cb_now()+10000;int sent=0;
    while(sent<length&&cb_now()<deadline){int n=esp_http_client_write(client,encoded+sent,length-sent);if(n<=0)goto done;sent+=n;}
    if(sent!=length)goto done;
    int64_t declared=esp_http_client_fetch_headers(client);
    if(declared<0||declared>(int64_t)cap)goto done;
    if(declared>0)cap=(size_t)declared;
    response=malloc(cap+1);if(!response){cb_error("Network response allocation failed");goto done;}
    size_t received=0;
    while(received<cap&&cb_now()<deadline){
        int n=esp_http_client_read(client,response+received,(int)(cap-received));
        if(n<0)goto done;
        if(n==0){if(esp_http_client_is_complete_data_received(client))break;goto done;}
        received+=(size_t)n;
        if(esp_http_client_is_complete_data_received(client))break;
    }
    if(!esp_http_client_is_complete_data_received(client))goto done;
    response[received]=0;*status=esp_http_client_get_status_code(client);
    if(received)result=cJSON_ParseWithLength(response,received);
done:
    if(client){esp_http_client_close(client);esp_http_client_cleanup(client);}
    free(response);free(encoded);memset(bearer,0,sizeof(bearer));
    if(*status<0)atomic_fetch_add(&transport_failures,1);
    if(xSemaphoreTake(host_lock,pdMS_TO_TICKS(1000))==pdTRUE){
        if(*status<0||*status==401||*status==403){
            if(!strcmp(selected_host,config.host))receiver_route.failed=true;
            if(!strcmp(selected_host,discovered))discovered[0]=0;
            cb_retry_defer(&receiver_retry,cb_now(),2000);
        }else cb_retry_reset(&receiver_retry);
        xSemaphoreGive(host_lock);
    }
    if(!local_book)cb_network_state_http(*status,!strcmp(path,"/v1/device/status"));
    return result;
}
static cJSON *request_mode(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status,bool prepare,cb_book_source_t source,bool raw,cb_chunk_wait_t *chunk_wait){
    *status=-1;
    bool ordinary=true;
#ifdef CB_BOARD_V3_NON_TOUCH
    ordinary=!(raw&&standby_raw_step);
#endif
    if((ordinary?cb_pm_standby_pending():!standby_raw_admission(raw))||radio_suspended||radio_quiescing||nearby_lease){
        if(raw)*status=CB_CLOUD_LANE_BUSY;
        return NULL;
    }
    atomic_fetch_add(&requests_in_flight,1);
    cJSON *result=NULL;
    if((ordinary?!cb_pm_standby_pending():standby_raw_admission(raw))&&!radio_suspended&&!radio_quiescing&&!nearby_lease){cb_pm_work_begin();result=request_active(method,path,body,cap,status,prepare,source,!ordinary&&method==HTTP_METHOD_GET,chunk_wait);cb_pm_work_end();}
    else if(raw)*status=CB_CLOUD_LANE_BUSY;
    atomic_fetch_sub(&requests_in_flight,1);return result;
}
static cJSON *request(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){return request_mode(method,path,body,cap,status,false,CB_BOOK_UNBOUND,false,NULL);}
#ifdef CB_BOARD_V3_NON_TOUCH
static cJSON *request_raw(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){return request_mode(method,path,body,cap,status,false,CB_BOOK_UNBOUND,cb_cloud_enabled(),NULL);}
#else
#define request_raw request
#endif
cJSON *cb_book_request(cb_book_source_t source,const char *path,const cJSON *body,size_t cap,int *status){
    if(source==CB_BOOK_UNBOUND){*status=-1;return NULL;}
    return request_mode(body?HTTP_METHOD_POST:HTTP_METHOD_GET,path,body,cap,status,false,source,false,NULL);
}
/* These two book upload entry points are only used after an explicit private-shelf choice. */
cJSON *cb_network_post(const char *path,const cJSON *body,int *status){return request_mode(HTTP_METHOD_POST,path,body,4096,status,false,CB_BOOK_CLOUD,false,NULL);}
cJSON *cb_network_put(const char *path,const cJSON *body,int *status){return request_mode(HTTP_METHOD_PUT,path,body,4096,status,false,CB_BOOK_CLOUD,false,NULL);}
static bool interactive_status(void);
static uint64_t status_event_cursor; /* Snapshot under cb_lock for the status worker. */
static int post_status(bool priority_change){
    if(!priority_change&&cb_live_park_grace()&&!cb_live_status_parked()&&!interactive_status())return 0;
    static uint64_t next_prepare;
    /* Build a fresh actual-display snapshot after receiving a nonce. The nonce
       never stores or replays a previous frame/context. */
    cJSON *body=cb_status();
    if(nonce[0])cJSON_AddStringToObject(body,"confirmNonce",nonce);
    uint64_t sent_at=cb_now();
    int status;cJSON *reply=NULL;
    xSemaphoreTake(cb_lock,portMAX_DELAY);uint64_t after=status_event_cursor;xSemaphoreGive(cb_lock);
    if(cb_live_status_exchange(body,after,&reply)){status=200;cb_network_state_cloud_http(status);}
    else reply=request(HTTP_METHOD_POST,"/v1/device/status",body,4096,&status);
    cJSON_Delete(body);nonce[0]=0;
    if(status==400)cb_host_telemetry=false;
    if(status==200){
        if(cb_cloud_enabled())cb_always_on_receive(cJSON_GetObjectItemCaseSensitive(reply,"alwaysOnControl"),sent_at);
        if(cb_cloud_enabled())cb_diagnostics_receive(cJSON_GetObjectItemCaseSensitive(reply,"hardwareDiagnosticCommand"),sent_at);
        cb_action_dictation_config(cJSON_GetObjectItemCaseSensitive(reply,"dictationLease"));
        cb_cloud_ui_receive(reply);
        cb_live_service_config(cJSON_GetObjectItemCaseSensitive(reply,"cloudSpeech"));
        live_audio_reuse=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(reply,"cloudSpeech"),"liveAudioReuseVersion"))==1;
        cb_tools_config(cJSON_GetObjectItemCaseSensitive(reply,"deviceTools"));
        const cJSON *imu_retry=cJSON_GetObjectItemCaseSensitive(reply,"imuRetrySequence");
        if(cJSON_IsNumber(imu_retry)&&imu_retry->valuedouble>0&&imu_retry->valuedouble<=UINT32_MAX)cb_imu_retry((unsigned)imu_retry->valuedouble);
        cb_host_workflow=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(reply,"workflowVersion"))==1;
        if(!atomic_exchange(&capabilities_known,true))cb_network_upload_wake();
        cb_host_telemetry=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(reply,"telemetryVersion"))==1;
        const cJSON *epoch=cJSON_GetObjectItemCaseSensitive(reply,"unixMs");
        const cJSON *offset=cJSON_GetObjectItemCaseSensitive(reply,"utcOffsetMinutes");
        bool offset_known=cJSON_IsNumber(offset)&&offset->valuedouble==offset->valueint&&offset->valueint>=-840&&offset->valueint<=840;
        if(cJSON_IsNumber(epoch)&&epoch->valuedouble>=1577836800000.0&&epoch->valuedouble<4102444800000.0)
            cb_clock_sync_source((uint64_t)epoch->valuedouble,offset_known?offset->valueint:0,offset_known,cb_cloud_enabled()?"cloud":"desktop");
        const char *s=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"confirmNonce"));
        if(s&&cb_id_valid(s))strcpy(nonce,s);
    }
    /* A lost HTTP connection can still be followed by a bounded cold prepare
       once the backend capabilities are known. */
    const cJSON *speech=cJSON_GetObjectItemCaseSensitive(reply,"cloudSpeech");
    bool network_awake=!cb_pm_idle()||cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(speech,"idleStatusVersion"))==1;
    if((status==200||status<0)&&capabilities_known&&cb_cloud_enabled()&&!cb_live_busy()&&!cb_record_active&&!cb_pending&&network_awake&&!cb_pm_standby_pending()&&
       cb_now()>=next_prepare&&!interactive_status()&&
       !cJSON_GetObjectItemCaseSensitive(reply,"cloudNavigation")&&!cJSON_GetObjectItemCaseSensitive(reply,"alwaysOnControl")){
        cb_record_ui_t ui=cb_record_ui_snapshot();
        if(!ui.follow||(!ui.ai_pending&&ui.native_card&&!cb_live_card_pending())){
            next_prepare=cb_now()+30000;cb_live_prepare();
        }
    }
#ifndef CB_BOARD_V3_NON_TOUCH
    if(status!=200 && cb_cloud_enabled() && !capabilities_known && cb_pending){
        bootstrap_upload_permit=true;cb_network_upload_wake();
    }
#endif
    cJSON_Delete(reply);
    return status;
}
static void settings(void){
    int status;cJSON *j=request(HTTP_METHOD_GET,"/v1/device/settings",NULL,32768,&status);
    const char *mode=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"recordingMode"));
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,"version");
    if(status==200&&mode&&cJSON_IsNumber(v)&&v->valuedouble==v->valueint&&v->valueint>=0&&
       (!strcmp(mode,"ptt")||!strcmp(mode,"toggle")||!strcmp(mode,"switch"))&&!cb_power_shutting_down()&&!cb_record_active&&!cb_rec_pressed){
        cb_mode_t next=!strcmp(mode,"switch")?CB_SWITCH:!strcmp(mode,"toggle")?CB_TOGGLE:CB_PTT;
        if(xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            bool apply=!cb_power_shutting_down()&&!cb_record_active&&!cb_rec_pressed&&v->valueint>=settings_version;
            bool changed=apply&&next!=cb_mode;xSemaphoreGive(cb_lock);
            bool saved=!changed;
            if(changed){
                nvs_handle_t h;
                if(nvs_open("cb_settings",NVS_READWRITE,&h)==ESP_OK){
                    saved=nvs_set_u8(h,"mode",(uint8_t)next)==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);
                }
            }
            if(apply&&saved){
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                if(!cb_power_shutting_down()&&!cb_record_active&&!cb_rec_pressed){cb_mode=next;settings_version=v->valueint;}
                xSemaphoreGive(cb_lock);
            }
            xSemaphoreGive(cb_fs_lock);
            if(!saved)cb_error("Recording mode persistence failed");
        }
    }
    if(status==200)cb_capture_routing_settings(j);
    cJSON_Delete(j);
}
static void capture_routing_step(void){
    cJSON *body=cb_capture_routing_next(owner);
    if(!body)return;
    int status;
    cJSON *reply=request(HTTP_METHOD_POST,"/v1/device/recording-routes",body,8192,&status);
    bool applied=status==200&&cb_capture_routing_ack(reply);
    if(!applied)cb_capture_routing_result(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body,"operationId")),status);
    cJSON_Delete(reply);cJSON_Delete(body);
}
static bool bundle_paused(void){
    return cb_network_defer_background()||cb_audio_unsaved||cb_display_busy
#ifdef CB_BOARD_V3_NON_TOUCH
        ||cb_display_page_pending()
#endif
        ;
}
static bool bundle(void){
    if(bundle_paused())return false;
    unsigned refresh=cb_cloud_events_refresh_pending();
    bool complete=false;
    char path[100];snprintf(path,sizeof(path),"/v1/device-bundles/%s/manifest",cb_hardware_id);
    int status;cJSON *j=request(HTTP_METHOD_GET,path,NULL,196608,&status);
    if(status==200&&j&&!cb_power_shutting_down()&&!cb_record_active&&!bundle_paused()&&!cb_management_active()){
        const char *revision=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"revision"));
        xSemaphoreTake(cb_lock,portMAX_DELAY);bool changed=revision&&strcmp(revision,cb_bundle.revision);xSemaphoreGive(cb_lock);
        if(changed){if(cb_bundle_install(j)){cb_cloud_cache_accept();complete=true;}else if(!cb_power_shutting_down()&&!cb_record_active&&!bundle_paused())cb_error("Page bundle rejected or cache commit failed");}
        /* Same revision reuses only the active cache whose complete frames
           were hash-verified by cb_bundle_load/install, never a bare hint. */
        else{
            complete=revision&&revision[0]&&cb_bundle.count>0;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
            if(complete)cb_bundle_reconcile_local_sparks(j);
#endif
        }
    }
    cJSON_Delete(j);if(complete)cb_cloud_events_refresh_complete(refresh);return complete;
}
bool cb_network_frame(const char *hash,uint8_t *frame){
    return cb_fetch_frame(request,hash,frame);
}
static void action_feedback_locked(const char *text){
    const char *selected=cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count?cb_bundle.pages[cb_selected].id:"";
    if(cb_action_feedback_current(cb_notice,selected,action_frame,cb_record_active,cb_shutdown_requested)&&strcmp(cb_notice,text)){
        strcpy(cb_notice,text);cb_display_requested=cb_selected;
    }
}
static atomic_uint action_http_ms,action_queue_ms;
static uint64_t action_enqueued;
static void action_expire(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(action_pending&&cb_now()>action_deadline){action_pending=false;action_feedback_locked("ACTION TIMEOUT");}
    xSemaphoreGive(cb_lock);
}
void cb_action_request(const cb_page_t *page,const char *operation_id){
    const char *immediate="failed";
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    /* REC/navigation may have superseded the key between lock acquisitions. */
    const char *selected=cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count?cb_bundle.pages[cb_selected].id:"";
    if(cb_action_feedback_current(cb_notice,selected,page->id,cb_record_active,cb_shutdown_requested)){
        if(action_pending){
            bool same=!strcmp(action_id,operation_id);
            strcpy(cb_notice,same?"ACTION WAIT":"ACTION BUSY");if(same)immediate=NULL;
        }else if(!cb_wifi_ready||!paired){strcpy(cb_notice,"ACTION OFFLINE");immediate="offline";}
        else if(cb_id_valid(page->thread_id)&&strlen(operation_id)==32){
            action_check_first=!strcmp(action_id,operation_id);
            strcpy(action_id,operation_id);strcpy(action_thread,page->thread_id);strcpy(action_message,page->message_id);strcpy(action_frame,page->id);immediate=NULL;
            action_created=false;action_pending=true;action_enqueued=cb_now();action_deadline=action_enqueued+30000;
        }else strcpy(cb_notice,"ACTION FAILED");
        cb_display_requested=cb_selected;
    }
    xSemaphoreGive(cb_lock);if(immediate)cb_panel_lan_receipt(operation_id,immediate);notify_worker(atomic_load(&control_worker));
}
static void action_step(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool pending=action_pending,created=action_created,checking=action_created||action_check_first;char id[33],thread[CB_ID],message[CB_ID];
    strcpy(id,action_id);strcpy(thread,action_thread);strcpy(message,action_message);
    uint64_t deadline=action_deadline;xSemaphoreGive(cb_lock);
    if(!pending)return;
    if(cb_now()>deadline){action_expire();return;}
    cJSON *body=NULL;char path[160];strcpy(path,"/v1/connectors/operations");
    if(!checking){
        body=cJSON_CreateObject();cJSON_AddStringToObject(body,"operationId",id);cJSON_AddStringToObject(body,"hardwareId",cb_hardware_id);cJSON *target=cJSON_AddObjectToObject(body,"target");
        cJSON_AddStringToObject(target,"kind","continue");cJSON_AddStringToObject(target,"threadId",thread);
        if(message[0])cJSON_AddStringToObject(target,"messageId",message);
    }else snprintf(path,sizeof(path),"/v1/connectors/operations/%s",id);
    uint64_t started=cb_now();if(!created)atomic_store(&action_queue_ms,(unsigned)(started-action_enqueued));
    int status;cJSON *j=request(checking?HTTP_METHOD_GET:HTTP_METHOD_POST,path,body,8192,&status);cJSON_Delete(body);
    atomic_store(&action_http_ms,(unsigned)(cb_now()-started));
    const char *got=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"operationId"));
    const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"state"));
    if(status==200&&got&&!strcmp(got,id)&&state){
        bool terminal=!strcmp(state,"opened")||!strcmp(state,"failed")||!strcmp(state,"offline");
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(action_pending&&!strcmp(action_id,id)){
            action_created=true;
            if(terminal)action_pending=false;
            if(!strcmp(state,"opened"))action_feedback_locked("ACTION OPENED");
            else if(!strcmp(state,"delivered"))action_feedback_locked("ACTION DELIVERED");
            else if(!strcmp(state,"failed"))action_feedback_locked("ACTION FAILED");
            else if(!strcmp(state,"offline"))action_feedback_locked("ACTION OFFLINE");
        }
        xSemaphoreGive(cb_lock);
        cb_panel_lan_receipt(id,state);
        if(!strcmp(state,"failed")||!strcmp(state,"offline"))cb_error("Action was not opened");
    }else if(!created){
        /* An ambiguous POST may already have reached the desktop. Only a
           confirmed absence allows resubmission with this operation ID. */
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(action_pending&&!strcmp(action_id,id))action_check_first=!checking||status!=404;
        xSemaphoreGive(cb_lock);
    }
    cJSON_Delete(j);
}
static cb_item_command_t item_command;
static char item_id[33];static bool item_pending,item_created;static uint64_t item_deadline;
bool cb_item_request(const cb_item_command_t *command){
    xSemaphoreTake(cb_lock,portMAX_DELAY);bool accept=!item_pending&&!cb_shutdown_requested&&cb_wifi_ready;
    if(accept){item_command=*command;cb_id(item_id);item_pending=true;item_created=false;item_deadline=cb_now()+30000;}
    xSemaphoreGive(cb_lock);if(accept)notify_worker(atomic_load(&control_worker));return accept;
}
static bool interactive_status(void){
    cb_record_ui_t ui=cb_record_ui_snapshot();
    if(cb_cloud_ui_pending()||(cb_cloud_events_refresh_pending()&&!cb_record_ui_conversation(&ui)))return true;
    if(nonce[0]||cb_always_on||cb_panel_active()||cb_management_active()||cb_tools_controller_active())return true;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool urgent=action_pending||item_pending||cb_dictation_lease_locked();
    xSemaphoreGive(cb_lock);return urgent;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_network_receipt_card_waiting(void){
    if(!routine_heartbeat||(!fetching_receipt_card&&!fetching_kanshan)||cb_rec_pressed||cb_record_active||
       cb_reconfiguring||nearby_lease||cb_pm_standby_pending()||cb_power_shutting_down()||interactive_status())return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_record_ui_t ui=cb_record_ui_snapshot_locked();
    bool waiting=cb_record_ui_receipt_card(&ui,received_result_id)||
        (fetching_kanshan&&(cb_display_kanshan_shown_locked()||(ui.kanshan&&ui.follow&&ui.focused)));
    xSemaphoreGive(cb_lock);return waiting;
}
#endif
static void item_step(void){
    cb_item_command_t command;char id[33];bool pending,created;uint64_t deadline;
    xSemaphoreTake(cb_lock,portMAX_DELAY);pending=item_pending;created=item_created;deadline=item_deadline;command=item_command;strcpy(id,item_id);xSemaphoreGive(cb_lock);
    if(!pending)return;
    bool finished=cb_now()>deadline,applied=false;char failure[40]={0};
    if(!finished){
        char path[160]="/v1/board/item-operations";cJSON *body=NULL;
        if(created)snprintf(path,sizeof(path),"/v1/board/item-operations/%s",id);
        else{body=cJSON_CreateObject();cJSON_AddStringToObject(body,"operationId",id);cJSON_AddStringToObject(body,"hardwareId",cb_hardware_id);cJSON_AddStringToObject(body,"threadId",command.thread);cJSON_AddStringToObject(body,"action",command.action);cJSON_AddStringToObject(body,"frameId",command.frame);cJSON_AddStringToObject(body,"bundleRevision",command.revision);}
        // Publish the confirmed target immediately; heartbeat timing must not race the user's Action.
        if(!created){cJSON *snapshot=cb_status();int confirmed_status;cJSON *ack=request(HTTP_METHOD_POST,"/v1/device/status",snapshot,4096,&confirmed_status);cJSON_Delete(snapshot);cJSON_Delete(ack);if(confirmed_status!=200){cJSON_Delete(body);return;}}
        int status;cJSON *reply=request(created?HTTP_METHOD_GET:HTTP_METHOD_POST,path,body,4096,&status);cJSON_Delete(body);
        cb_item_receipt_t receipt=status==200?cb_item_receipt(reply,id,command.thread,command.action):CB_ITEM_RECEIPT_UNKNOWN;
        if(receipt==CB_ITEM_RECEIPT_PENDING){
            /* Once this ID is acknowledged, only the same operation's GET can finish it. */
            xSemaphoreTake(cb_lock,portMAX_DELAY);item_created=true;xSemaphoreGive(cb_lock);
        }else if(receipt==CB_ITEM_RECEIPT_APPLIED){
            finished=true;applied=true;
        }else if(receipt==CB_ITEM_RECEIPT_FAILED||status==400||status==401||
                 status==403||status==404||status==409||status==422){
            const char *error=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"error"));
            if(!error)error=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"detail"));
            if(error&&strlen(error)<sizeof(failure))strcpy(failure,error);
            // A concurrently posted older heartbeat can lack the proof; refresh and retry this same ID.
            if(!(status==409&&error&&!strcmp(error,"item_confirmation_required")))finished=true;
        }
        cJSON_Delete(reply);
    }
    if(finished){xSemaphoreTake(cb_lock,portMAX_DELAY);item_pending=false;xSemaphoreGive(cb_lock);cb_item_result(applied);if(!applied&&failure[0])cb_item_failure(failure);}
}
#ifdef CB_BOARD_V3_NON_TOUCH
static uint64_t recording_event_seen;
static bool recording_retry_due(const cb_record_ui_t *ui,uint64_t head){
    return cb_cloud_enabled()&&!cb_pending&&!cb_pm_standby_pending()&&
        head>recording_event_seen&&cb_record_ui_retry_eligible(ui);
}
static bool spark_history_reply(const cb_record_ui_t *ui,const cJSON *reply,int page){
#ifdef ESP_PLATFORM
    char account[65]={0};
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(cb_live_spark_history_current_locked(ui->spark_history))strcpy(account,owner);
    xSemaphoreGive(cb_lock);
#endif
    bool shown=cb_live_spark_card_result(reply,page,ui->spark_history);
#ifdef ESP_PLATFORM
    /* The full card and the list presentation come from the same checked
       reply. Persist the latter even if Back arrives while decoding the card. */
    if(account[0]&&!cJSON_GetObjectItemCaseSensitive(reply,"ai")){
        xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool same=cb_network_spark_owner_locked(account)&&!cb_reconfiguring;
        xSemaphoreGive(cb_lock);
        bool changed=same&&cb_local_spark_result_apply_locked(account,ui->id,reply,cb_now(),true);
        xSemaphoreGive(cb_fs_lock);
        if(changed){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(cb_selected==CB_LOCAL_SPARK_LIST)
                (void)cb_display_spark_result_locked(cb_selected,false);
            xSemaphoreGive(cb_lock);
        }
    }
#endif
    return shown;
}
#endif
static void recording_result(void){
    static uint64_t result_hint_seen;
    if(cb_management_active())return;
    cb_record_ui_t ui=cb_record_ui_snapshot();
    if(!cb_host_workflow&&!(ui.kanshan&&cb_cloud_enabled()))return;
    if(ui.phase<CB_UI_RECEIVED&&((!ui.focused&&!ui.home_local)||
       (cb_network_defer_background()&&!cb_live_text_expected())))return;
    bool retry=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    uint64_t event_head=cb_cloud_enabled()?cb_cloud_events_head():0;
    retry=recording_retry_due(&ui,event_head);
#endif
    if(!ui.follow||ui.phase<CB_UI_SAVED||ui.phase>CB_UI_TEXT_READY||(ui.failure&&!retry)||!ui.id[0]||!ui.message[0])return;
    char path[360],query[208];int card_page=-1;bool native=cb_live_card_query(query,sizeof(query),&card_page);
    uint64_t hint=cb_cloud_events_refresh_pending();
    if(!retry&&native&&ui.native_card&&!cb_live_card_refresh_needed()&&hint==result_hint_seen&&
       !cb_record_ui_writing_needs_result(&ui))return;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(ui.spark_history){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool active=cb_live_spark_history_current_locked(ui.spark_history);
        xSemaphoreGive(cb_lock);
        if(!active || !native)return;
    }
#endif
    if(native)snprintf(path,sizeof(path),"/v1/recordings/%s/screen-result?%s%s",ui.id,query,
                        ui.spark_history?"&sparkExcerptVersion=1":"");
    else snprintf(path,sizeof(path),"/v1/recordings/%s/screen-result?answerPreviewVersion=%u&afterAnswerRevision=%u",ui.id,ui.ask&&!ui.history?1:0,cb_live_answer_revision(ui.id));
#ifdef CB_BOARD_V3_NON_TOUCH
    // Consume one read for this event even if its network result is unavailable.
    if(event_head>recording_event_seen)recording_event_seen=event_head;
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
    fetching_receipt_card=native&&cb_record_ui_receipt_card(&ui,received_result_id);
    fetching_kanshan=native&&ui.kanshan;
#endif
    int status;cJSON *reply=request(HTTP_METHOD_GET,path,NULL,native?CB_NATIVE_CARD_RESPONSE_MAX:ui.ask?196608:8192,&status);
#ifdef CB_BOARD_V3_NON_TOUCH
    fetching_receipt_card=fetching_kanshan=false;
#endif
    if(status==200){
#ifdef CB_BOARD_V3_NON_TOUCH
        if(ui.spark_history){
            bool accepted=spark_history_reply(&ui,reply,card_page);
            const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"state"));
            const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"recordingId"));
            const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"messageId"));
            bool excluded=state&&!strcmp(state,"excluded")&&id&&!strcmp(id,ui.id)&&message&&!strcmp(message,ui.message);
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(cb_live_spark_history_current_locked(ui.spark_history)){
                if(excluded){
                    cb_record_ui_browse_locked();
                    cb_selected=CB_LOCAL_SPARK_LIST;
                }
                if(accepted||excluded)cb_display_requested=cb_selected;
            }
            xSemaphoreGive(cb_lock);
            if(accepted||excluded)cb_display_notify();
            result_hint_seen=hint;
            cJSON_Delete(reply);return;
        }
        if(ui.restored_oc||cb_live_oc_choice_following(ui.id)){
            /* The selector follows its own accepted operation rather than
               letting a stale recording result clear its wait state. */
            result_hint_seen=hint;
            if(native&&cb_live_card_result(reply,card_page)){
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                if(cb_record_ui_card_current_locked(ui.id,ui.message))cb_display_requested=cb_selected;
                xSemaphoreGive(cb_lock);
                cb_display_notify();
            }
            cJSON_Delete(reply);
            return;
        }
#endif
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool projected_retry=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        const cJSON *ai=cJSON_GetObjectItemCaseSensitive(reply,"ai");
        projected_retry=cb_cloud_enabled()&&cb_id_valid(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"retryOf")));
        if(retry&&(cb_record_active||cb_pm_standby_pending()||!cb_record_ui_retry_current_locked(reply))){
            xSemaphoreGive(cb_lock);cJSON_Delete(reply);return;
        }
#endif
        result_hint_seen=hint;
        bool changed=cb_record_ui_result_locked(reply);
        xSemaphoreGive(cb_lock);bool answered=native?cb_live_card_result(reply,card_page):cb_live_answer_result(reply);xSemaphoreTake(cb_lock,portMAX_DELAY);changed=changed||answered;
        int index=projected_retry?-1:cb_record_ui_cached_result_locked(reply,&cb_bundle);
        if(cb_selected!=CB_READING){if(index>=0){cb_selected=index;cb_display_requested=index;}else if(changed)cb_display_requested=cb_selected;}
#ifdef CB_BOARD_V3_NON_TOUCH
        else if(changed&&!strcmp(cb_notice,"READING SAVED"))cb_display_requested=CB_READING;
#endif
        xSemaphoreGive(cb_lock);
        if(answered&&native&&!cb_live_card_refresh_needed())cb_live_prepare();
    }
    cJSON_Delete(reply);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static uint64_t kanshan_open_until,kanshan_open_after;
static unsigned kanshan_open_input;
static char kanshan_open_thread[CB_ID];
void cb_network_kanshan_open_locked(const char *thread){
    kanshan_open_input=cb_display_input_generation_locked();
    strcpy(kanshan_open_thread,thread);
    kanshan_open_until=cb_now()+45000;
    kanshan_open_after=0;
}
static bool kanshan_open_step(uint64_t now){
    char thread[CB_ID]={0};
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const unsigned input=kanshan_open_input;
    if(now>=kanshan_open_until||input!=cb_display_input_generation_locked())kanshan_open_until=0;
    if(!kanshan_open_until||now<kanshan_open_after||!cb_cloud_enabled()||!cb_display_kanshan_shown_locked()||
       (kanshan_open_thread[0]&&(!cb_display_context_valid||strcmp(cb_displayed.thread_id,kanshan_open_thread)))){
        xSemaphoreGive(cb_lock);return false;
    }
    strcpy(thread,kanshan_open_thread);
    kanshan_open_after=now+1300;
    xSemaphoreGive(cb_lock);

    char path[CB_ID+100];
    snprintf(path,sizeof(path),"/v1/recordings/kanshan-latest/screen-result?kanshanLatest=1%s%s",thread[0]?"&threadId=":"",thread);
    int status;
    fetching_kanshan=true;
    cJSON *reply=request(HTTP_METHOD_GET,path,NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status);
    fetching_kanshan=false;
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"recordingId"));
    const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"messageId"));
    const char *target=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"threadId"));
    bool opened=false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(input==kanshan_open_input&&input==cb_display_input_generation_locked()){
        if(status==200||status==404)kanshan_open_until=0;
        if(status==200&&cb_display_kanshan_shown_locked()&&cb_id_valid(id)&&cb_id_valid(message)&&cb_id_valid(target)&&
           (!thread[0]||(cb_display_context_valid&&!strcmp(thread,target)&&!strcmp(thread,cb_displayed.thread_id)))){
            cb_context_t context={0};strcpy(context.thread_id,target);
            opened=cb_live_resume_kanshan_locked(&context,id,message);
        }
    }
    xSemaphoreGive(cb_lock);
    if(opened&&cb_live_card_result(reply,-1))cb_display_notify();
    cJSON_Delete(reply);
    return true;
}
static void kanshan_cold_result(uint64_t now){
    static uint64_t next;
    cb_record_ui_t ui=cb_record_ui_snapshot();
    if(now<next||!ui.kanshan||!ui.follow||!ui.focused||ui.failure||ui.phase<CB_UI_RECEIVED||!ui.message[0]||
       (ui.native_card&&!cb_live_card_refresh_needed()))return;
    recording_result();
    next=cb_now()+1300;
}
#endif

#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
typedef struct {
    char thread[CB_ID],frame[CB_ID],revision[CB_REVISION];
} oc_resume_target_t;

static bool oc_resume_visible_locked(const oc_resume_target_t *target){
    cb_record_ui_t ui=cb_record_ui_snapshot_locked();
    if(!cb_display_valid||!cb_display_context_valid||cb_display_busy||cb_display_requested!=-1||
       cb_record_active||cb_rec_pressed||cb_audio_unsaved||cb_panel_active()||ui.card||ui.follow||
       !cb_display_oc_shown_locked()||cb_displayed.detail<0||cb_selected<0||
       (unsigned)cb_selected>=cb_bundle.count)return false;
    const cb_page_t *page=&cb_bundle.pages[cb_selected];
    return page->page==CB_OC&&!strcmp(page->id,cb_displayed.id)&&
        !strcmp(page->thread_id,cb_displayed.thread_id)&&
        !strcmp(page->context.thread_id,page->thread_id)&&!strcmp(cb_bundle.revision,cb_display_revision)&&
        (!target||(!strcmp(page->id,target->frame)&&!strcmp(page->thread_id,target->thread)&&
                   !strcmp(cb_display_revision,target->revision)));
}
static bool oc_resume_history(uint64_t now){
    static oc_resume_target_t last;
    static uint64_t retry_at;
    if(!cb_cloud_enabled()||!cb_live_card_supported()||cb_pm_standby_pending())return false;
    oc_resume_target_t target={0};
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(oc_resume_visible_locked(NULL)){
        strcpy(target.thread,cb_displayed.thread_id);
        strcpy(target.frame,cb_displayed.id);
        strcpy(target.revision,cb_display_revision);
    }
    xSemaphoreGive(cb_lock);
    if(!cb_id_valid(target.thread)||!cb_id_valid(target.frame)||!target.revision[0]||
       strspn(target.revision,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=strlen(target.revision))return false;
    if(now<retry_at&&!memcmp(&target,&last,sizeof(target)))return false;
    last=target;retry_at=now+3000;
    cb_live_http_yield();
    char path[384];
    snprintf(path,sizeof(path),"/v1/mindshell/threads/%s/resume?frameId=%s&bundleRevision=%s",
        target.thread,target.frame,target.revision);
    int status;
    cJSON *reply=request(HTTP_METHOD_GET,path,NULL,2048,&status);
    if(status==404||status==422)retry_at=cb_now()+12000;
    const char *thread=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"threadId"));
    const char *frame=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"frameId"));
    const char *revision=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"bundleRevision"));
    const char *recording=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"recordingId"));
    const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"messageId"));
    bool opened=false;
    if(status==200&&thread&&frame&&revision&&!strcmp(thread,target.thread)&&!strcmp(frame,target.frame)&&
       !strcmp(revision,target.revision)&&cb_id_valid(recording)&&cb_id_valid(message)){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(oc_resume_visible_locked(&target))
            opened=cb_live_resume_oc_locked(&cb_displayed.context,recording,message);
        xSemaphoreGive(cb_lock);
    }
    cJSON_Delete(reply);
    return opened;
}
static bool spark_cached_visible_locked(int index){
    if(!cb_display_valid||!cb_display_context_valid||index<0||(unsigned)index>=cb_bundle.count)return false;
    const cb_page_t *page=&cb_bundle.pages[index];
    return page->page==CB_INSPIRATION&&!(page->appearance&CB_THEME_COVER)&&
        cb_id_valid(page->thread_id)&&!strcmp(page->thread_id,cb_displayed.thread_id)&&
        !strcmp(page->id,cb_displayed.id)&&!strcmp(cb_display_revision,cb_bundle.revision);
}
static int spark_target(char selected_id[CB_ID],bool standby){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    int selected=cb_selected;
    if(cb_display_requested!=-1||cb_display_busy||cb_record_ui_snapshot_locked().card)selected=-1;
    else if(selected==CB_LOCAL_SPARK_LIST||selected==CB_LOCAL_SPARK)strcpy(selected_id,cb_local_spark_selection);
    else if(!standby&&!cb_display_is_standby_locked()&&spark_cached_visible_locked(selected))
        strcpy(selected_id,cb_displayed.thread_id);
    else selected=-1;
    xSemaphoreGive(cb_lock);
    return selected;
}
static bool spark_standby_waiting(void){
    char account[65],selected_id[CB_ID];
    int selected=spark_target(selected_id,true);
    if(selected==-1||!cb_host_workflow||!cb_network_owner(account)||!account[0]||
       xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return false;
    bool waiting=cb_local_spark_visible_pending_locked(account,selected_id,selected==CB_LOCAL_SPARK_LIST);
    xSemaphoreGive(cb_fs_lock);
    return waiting;
}
/* Only a user-selected history or an already visible Sparks screen may spend
 * a failed discovery turn. All other screens keep the normal handshake. */
static bool cold_screen_visible_locked(void){
    if(capabilities_known||cb_pending||!cb_cloud_enabled()||!paired||!cb_wifi_ready||!owner[0]||
       cb_record_active||cb_rec_pressed||cb_audio_unsaved||cb_reconfiguring||cb_power_shutting_down()||
       cb_pm_standby_pending()||cb_display_is_standby_locked()||!cb_settings_upload_allowed()||
       cb_live_busy()||cb_panel_active())return false;
    cb_record_ui_t ui=cb_record_ui_snapshot_locked();
    if(ui.spark_history)return cb_live_spark_history_current_locked(ui.spark_history);
    if(ui.follow||ui.card||cb_display_requested!=-1||cb_display_busy)return false;
    return (cb_selected==CB_LOCAL_SPARK_LIST&&cb_display_spark_list_shown_locked())||
           (cb_selected>=0&&spark_cached_visible_locked(cb_selected));
}
static bool cold_screen_current(unsigned epoch,unsigned input){
    if(cb_management_active())return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cold_upload_scope_locked();
    bool current=cold_upload.epoch==epoch&&cold_upload.screen_started&&!cold_upload.screen_denied&&
        cb_display_input_generation_locked()==input&&cold_screen_visible_locked();
    xSemaphoreGive(cb_lock);
    return current;
}
static bool spark_result_status(uint64_t now,bool standby,bool alongside_upload,unsigned epoch,unsigned input,int *received){
    static uint64_t next_probe,next_upload_probe;
    if(now<next_probe||(alongside_upload&&now<next_upload_probe)||
       (!cb_host_workflow&&!epoch)||!cb_settings_upload_allowed()||cb_rec_pressed||
       cb_record_active||cb_audio_unsaved||(!standby&&cb_pm_standby_pending())||cb_live_busy()||cb_display_busy)return false;
    char account[65],selected_id[CB_ID],id[CB_ID];
    int selected=spark_target(selected_id,standby);
    if(selected==-1||!cb_network_owner(account)||!account[0])return false;
    next_probe=now+2000;
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return false;
    const bool local_list=selected==CB_LOCAL_SPARK_LIST;
    if(!standby)cb_local_spark_recheck_link_locked(atomic_load(&link_generation));
    bool due=selected>=0?cb_local_spark_probe_cached_locked(account,selected_id,now,id):
        cb_local_spark_visible_probe_locked(account,selected_id,local_list,standby,now,id);
    if(!due&&!epoch&&!standby&&local_list)due=cb_local_spark_probe_cached_locked(account,NULL,now,id);
    xSemaphoreGive(cb_fs_lock);
    if(!due||cb_rec_pressed||cb_record_active||cb_audio_unsaved||(!standby&&cb_pm_standby_pending())||
       (epoch&&!cold_screen_current(epoch,input)))return false;
    char path[CB_ID+64];
    const bool requested_preview=cb_cloud_enabled();
    snprintf(path,sizeof(path),"/v1/recordings/%s/screen-result%s",id,
        requested_preview?"?sparkExcerptVersion=1":"");
    int status;
    cJSON *reply=standby?request_raw(HTTP_METHOD_GET,path,NULL,16384,&status):
        request(HTTP_METHOD_GET,path,NULL,16384,&status);
    if(received)*received=status;
    if(epoch&&!cold_screen_current(epoch,input)){cJSON_Delete(reply);return false;}
    const uint64_t checked_at=cb_now();
    next_probe=checked_at+2000;
    next_upload_probe=checked_at+8000;
    char verified_owner[65];
    if((status==200||status<0)&&cb_network_owner(verified_owner)&&!strcmp(account,verified_owner)&&!cb_reconfiguring&&
       xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
        if(status<0)cb_local_spark_probe_deferred_locked(account,id,checked_at);
        bool changed=status==200&&cb_local_spark_result_apply_locked(account,id,reply,checked_at,requested_preview);
        bool terminal=changed&&cb_local_spark_result_terminal_locked(account,id);
        xSemaphoreGive(cb_fs_lock);
        if(changed){
            const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"state"));
            printf("CB_METRIC {\"v\":1,\"kind\":\"spark_result\",\"uptimeMs\":%llu,\"state\":\"%s\",\"resultVersion\":%u}\n",
                (unsigned long long)cb_now(),state,
                (unsigned)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(reply,"resultVersion")));
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(cb_selected==selected){
                if(selected<0&&!strcmp(selected_id,cb_local_spark_selection)&&(terminal||!standby))
                    cb_display_spark_result_locked(selected,terminal);
                else if(selected>=0&&cb_display_requested==-1&&!cb_display_busy&&!cb_display_is_standby_locked()&&
                        !strcmp(state,"excluded")&&spark_cached_visible_locked(selected)&&
                        !strcmp(selected_id,cb_displayed.thread_id)){
                    cb_selected=CB_LOCAL_SPARK_LIST;
                    if(cb_display_spark_result_locked(cb_selected,true))cb_local_spark_selection[0]=0;
                    else cb_selected=selected;
                }
            }
            xSemaphoreGive(cb_lock);
        }
    }
    cJSON_Delete(reply);
    return status!=CB_CLOUD_LANE_BUSY;
}
static void cold_screen_step(void){
    if(cb_management_active())return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cold_upload_scope_locked();
    bool allowed=cold_screen_visible_locked()&&cb_boot_screen_take(&cold_upload,cb_now());
    unsigned epoch=cold_upload.epoch,input=cb_display_input_generation_locked();
    cb_record_ui_t ui=cb_record_ui_snapshot_locked();
    xSemaphoreGive(cb_lock);
    if(!allowed)return;
    int status=0;
    if(ui.spark_history){
        char query[192],path[CB_ID+sizeof(query)+sizeof("/v1/recordings//screen-result?")];int page=-1;
        if(cb_id_valid(ui.id)&&cb_id_valid(ui.message)&&cb_id_valid(ui.thread)&&
           cb_live_spark_cold_query(ui.spark_history,query,sizeof(query),&page)&&cold_screen_current(epoch,input)){
            snprintf(path,sizeof(path),"/v1/recordings/%s/screen-result?%s",ui.id,query);
            cJSON *reply=request(HTTP_METHOD_GET,path,NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status);
            if(cold_screen_current(epoch,input)){
                const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"recordingId"));
                const char *msg=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"messageId"));
                const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"state"));
                bool exact=id&&msg&&!strcmp(id,ui.id)&&!strcmp(msg,ui.message);
                bool cancel=status==401||status==403||(status==200&&(!exact||(state&&!strcmp(state,"excluded"))));
                bool applied=status==200&&exact&&spark_history_reply(&ui,reply,page);
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                if(cb_live_spark_history_current_locked(ui.spark_history)&&(applied||cancel)){
                    if(cancel){cb_record_ui_browse_locked();cb_selected=CB_LOCAL_SPARK_LIST;}
                    cb_display_requested=cb_selected;
                }
                xSemaphoreGive(cb_lock);
                if(applied||cancel)cb_display_notify();
            }
            cJSON_Delete(reply);
        }
    }else{
        (void)spark_result_status(cb_now(),false,false,epoch,input,&status);
    }
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_boot_screen_end(&cold_upload,epoch,status);
    xSemaphoreGive(cb_lock);
}
#endif
static cb_delivery_receipt_t delivery_receipt;
static uint64_t result_fast_until;
/* Owned by the network task; one-shot work hints, never durable receipts. */
static bool bundle_after_receipt,result_requested;
static void reconcile_received_record(void){
    /* Recording admission and all notice writers use cb_lock. Apply the
       decision here without unlocking/re-entering cb_notify, so a newer REC,
       failure or navigation notice cannot be overwritten by a stale decision. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_delivery_effect_t effect=cb_delivery_reconcile(&delivery_receipt,cb_record_active,
        cb_pending,cb_record_id,cb_record_state,cb_notice);
    if(effect.mark_received){
        strcpy(cb_record_state,"desktop_received");cb_record_ui_state_locked("desktop_received");
#ifdef CB_BOARD_V3_NON_TOUCH
        strcpy(received_result_id,delivery_receipt.recording_id);
        if(cb_selected==CB_READING&&!strcmp(cb_notice,"READING SAVED"))cb_display_requested=CB_READING;
#endif
    }
    if(effect.received_notice){
        if(!strcmp(cb_notice,"OUTBOX FULL"))cb_record_ui_browse_locked();
        cb_notice[0]=0;
        if(!cb_pm_standby_pending())cb_display_requested=(cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING)?cb_selected:CB_BUILTIN_HOME;
    }
    xSemaphoreGive(cb_lock);
}
static void received_record(const cb_record_t *record){
    /* Both callers have completed the strict receipt and flash ACK readback. */
    if(cb_delivery_accept(&delivery_receipt,record->id)){
        printf("CB_METRIC {\"v\":1,\"kind\":\"raw_upload\",\"event\":\"receipt_verified\",\"uptimeMs\":%llu,\"recordingId\":\"%s\"}\n",(unsigned long long)cb_now(),record->id);
        result_fast_until=cb_now()+60000;result_requested=true;
        if(cb_cloud_enabled())bundle_after_receipt=true;
        reconcile_received_record();
    }
    if(!cb_pm_standby_pending())action_expire();
}
static cb_record_t upload_current;
static int upload_slot=-1;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
static int predecessor_slot=-1;
static char predecessor_record[CB_ID];
/* Only called for a dependency reply for the exact uploaded original. */
static void prefer_predecessor(const cb_record_extra_t *dependent){
    if(!dependent->session_id[0]||!dependent->segment_index)return;
    uint32_t earliest=dependent->segment_index;
    int found=-1;
    cb_record_t prior;
    cb_record_extra_t extra;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    for(int slot=0;slot<CB_STORAGE_SLOTS&&earliest;slot++){
        if(!cb_storage_peek_slot_locked(slot,&prior)||(prior.owner[0]&&strcmp(prior.owner,owner))||
           !cb_storage_extra_locked(slot,&extra)||extra.segment_index>=earliest||
           strcmp(extra.session_id,dependent->session_id))continue;
        earliest=extra.segment_index;
        found=slot;
        strcpy(predecessor_record,prior.id);
    }
    xSemaphoreGive(cb_fs_lock);
    predecessor_slot=found;
}
/* Display snapshots are scoped to slot and original ID. They survive upload
 * backoff; after reboot a fresh begin restores the server's confirmed count. */
static cb_audio_upload_indicator_t *upload_indicators;
static int active_indicator_slot=-1;
int cb_network_upload_percent(const char *id,bool *active){
    int percent=-1;
    *active=false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(upload_indicators)for(int slot=0;slot<CB_STORAGE_SLOTS;slot++){
        if(!upload_indicators[slot].id[0]||strcmp(id,upload_indicators[slot].id))continue;
        percent=(int)upload_indicators[slot].percent;
        *active=active_indicator_slot==slot;
        break;
    }
    xSemaphoreGive(cb_lock);
    return percent;
}
static void repaint_upload_locked(const char *id){
    if(cb_selected==CB_LOCAL_SPARK_LIST||(cb_selected==CB_LOCAL_SPARK&&!strcmp(cb_local_spark_selection,id)))
        (void)cb_display_spark_result_locked(cb_selected,false);
}
static void pause_upload_indicator(void){
    if(active_indicator_slot<0)return; /* Only the upload task changes the active slot. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    repaint_upload_locked(upload_indicators[active_indicator_slot].id);
    active_indicator_slot=-1;
    xSemaphoreGive(cb_lock);
}
static void forget_upload_indicator(int slot){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(upload_indicators&&upload_indicators[slot].id[0]){
        repaint_upload_locked(upload_indicators[slot].id);
        upload_indicators[slot].id[0]=0;
        if(active_indicator_slot==slot)active_indicator_slot=-1;
    }
    xSemaphoreGive(cb_lock);
}
static void record_upload_percent(int slot,const char *id,unsigned bytes,unsigned total){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(!upload_indicators)
        upload_indicators=heap_caps_calloc(CB_STORAGE_SLOTS,sizeof(*upload_indicators),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(upload_indicators){
        if(active_indicator_slot>=0&&active_indicator_slot!=slot)
            repaint_upload_locked(upload_indicators[active_indicator_slot].id);
        bool changed=cb_audio_upload_indicator_update(&upload_indicators[slot],id,bytes,total);
        if(changed||active_indicator_slot!=slot)repaint_upload_locked(id);
        active_indicator_slot=slot;
    }
    xSemaphoreGive(cb_lock);
}
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
/* Audio and book steps can hold a file identity across individual FS locks. */
static atomic_bool media_busy,media_changed;
bool cb_network_media_try_lock(void){return !atomic_exchange(&media_busy,true);}
void cb_network_media_unlock(bool changed){if(changed)media_changed=true;media_busy=false;}
#endif
typedef struct {
    char id[CB_ID];
    unsigned chunk;
#ifdef CB_BOARD_V3_NON_TOUCH
    unsigned cloud_bytes;
    bool known;
    cb_cloud_audio_retry_t retry;
#endif
} upload_resume_t;
static upload_resume_t *upload_resume;

static int upload_cursor(const cJSON *reply){
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"id"));
    const cJSON *chunks=cJSON_GetObjectItemCaseSensitive(reply,"chunkCount");
    if(!id||strcmp(id,upload_current.id)||!cJSON_IsNumber(chunks)||
       chunks->valuedouble!=chunks->valueint||chunks->valueint<0||
       (unsigned)chunks->valueint>(upload_current.bytes+CB_CHUNK_BYTES-1)/CB_CHUNK_BYTES)return -1;
    return chunks->valueint;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static atomic_uint raw_upload_failure;
/* Keep one atomic snapshot, with phase and reason in the lower byte. */
static const char *const raw_errors[]={
    "other","recording_conflict","turn_closed_or_duplicate_segment","turn_context_changed",
    "turn_start_required","chunk_conflict","chunk_out_of_order","finish_conflict",
    "earlier_segment_pending","audio_checksum_or_duration_mismatch","storage_quota"
};
static void upload_failure(unsigned phase,int status,const cJSON *reply){
    if(status<400||status>599)return;
    const char *detail=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"detail"));
    unsigned reason=0;
    if(detail)for(unsigned i=1;i<sizeof(raw_errors)/sizeof(raw_errors[0]);i++)if(!strcmp(detail,raw_errors[i])){reason=i;break;}
    atomic_store(&raw_upload_failure,((unsigned)status<<8)|(phase<<4)|reason);
}
#endif
static bool upload_step_impl(bool media_replaced){
    static cb_record_extra_t extra;static cb_frozen_reading_t *reading;static unsigned chunk;static bool created;
    static uint64_t retry_at[CB_STORAGE_SLOTS];static uint8_t failures[CB_STORAGE_SLOTS];
    static unsigned retry_link[CB_STORAGE_SLOTS];
    static bool transport_retry[CB_STORAGE_SLOTS];
#ifdef CB_BOARD_V3_NON_TOUCH
    static unsigned cloud_bytes;
    if(media_replaced&&!upload_resume){
        memset(retry_at,0,sizeof(retry_at));memset(failures,0,sizeof(failures));
    }
#else
    (void)media_replaced;
#endif
    if(!cb_settings_upload_allowed())return false;
    if((!capabilities_known&&!cb_cloud_enabled())||cb_live_busy())return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    const bool cloud_recovery=cb_cloud_enabled();
    if(cloud_recovery&&!upload_resume)
        upload_resume=heap_caps_calloc(CB_STORAGE_SLOTS,sizeof(*upload_resume),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#endif
    unsigned generation=atomic_load(&link_generation);
    int preferred=atomic_exchange(&foreground_slot_plus_one,0)-1;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    bool prior_priority=preferred<0&&upload_slot<0&&predecessor_slot>=0&&cloud_recovery;
    if(prior_priority){preferred=predecessor_slot;predecessor_slot=-1;}
#endif
    bool switch_to_foreground=preferred>=0&&preferred!=upload_slot&&cb_storage_peek_slot(preferred,&upload_current);
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    if(prior_priority&&switch_to_foreground&&strcmp(upload_current.id,predecessor_record))switch_to_foreground=false;
#endif
    if(switch_to_foreground||upload_slot<0){
#ifdef CB_BOARD_V3_NON_TOUCH
        unsigned attempts=cloud_recovery?8:1;
        do {
            if(switch_to_foreground){
                upload_slot=preferred;switch_to_foreground=false;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
                if(!prior_priority&&!upload_resume){retry_at[preferred]=0;failures[preferred]=0;}
#else
                if(!upload_resume){retry_at[preferred]=0;failures[preferred]=0;}
#endif
            }else if(!cb_storage_peek(&upload_slot,&upload_current))return false;
            if(upload_resume&&strcmp(upload_resume[upload_slot].id,upload_current.id)){
                upload_resume_t *cursor=&upload_resume[upload_slot];
                memset(cursor,0,sizeof(*cursor));strcpy(cursor->id,upload_current.id);
                retry_at[upload_slot]=0;failures[upload_slot]=0;
            }
            if(!transport_retry[upload_slot]||retry_link[upload_slot]==generation){
                if(cb_now()>=retry_at[upload_slot])break;
                upload_slot=-1;
            }else{failures[upload_slot]=0;retry_at[upload_slot]=0;break;}
        }while(--attempts);
        if(upload_slot<0)return false;
#else
        if(switch_to_foreground){upload_slot=preferred;retry_at[preferred]=0;failures[preferred]=0;}
        else if(!cb_storage_peek(&upload_slot,&upload_current))return false;
        if(transport_retry[upload_slot]&&retry_link[upload_slot]!=generation){
            failures[upload_slot]=0;retry_at[upload_slot]=0;
        }
        if(cb_now()<retry_at[upload_slot]){upload_slot=-1;return false;}
#endif
        transport_retry[upload_slot]=false;
        bool transferred=cb_handover_authorized(&upload_current,owner);
        if(upload_current.owner[0]&&strcmp(upload_current.owner,owner)&&!transferred){retry_at[upload_slot]=cb_now()+60000;upload_slot=-1;cb_error("Pending recording belongs to another pairing; retained locally");return false;}
        if(transferred){
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
            forget_upload_indicator(upload_slot);
#endif
            /* Clear old routing; retain dictation intent so delayed audio never becomes an AI command. */
            bool was_dictation=!strcmp(upload_current.context.frame_id,"action-dictation");
            memset(&upload_current.context,0,sizeof(upload_current.context));strcpy(upload_current.context.kind,"inspiration");
            if(was_dictation)strcpy(upload_current.context.frame_id,"action-dictation");
        }
        if(!reading)reading=heap_caps_malloc(sizeof(*reading),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(!reading||!cb_storage_reading(upload_slot,reading)||!cb_storage_extra(upload_slot,&extra)){retry_at[upload_slot]=cb_now()+60000;upload_slot=-1;cb_error("Session metadata damaged; audio retained");return false;}
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool resume=cloud_recovery&&upload_resume&&!transferred;
        if(upload_resume&&!resume)upload_resume[upload_slot].retry=(cb_cloud_audio_retry_t){0};
        created=resume&&upload_resume[upload_slot].known;
        chunk=resume?upload_resume[upload_slot].chunk:0;
        cloud_bytes=resume?upload_resume[upload_slot].cloud_bytes:0;
#else
        if(cb_cloud_enabled()&&!upload_resume)
            upload_resume=heap_caps_calloc(CB_STORAGE_SLOTS,sizeof(*upload_resume),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        created=cb_cloud_enabled()&&!transferred&&upload_resume&&!strcmp(upload_resume[upload_slot].id,upload_current.id);
        chunk=created?upload_resume[upload_slot].chunk:0;
#endif
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cold_upload_active){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cold_upload_scope_locked();
        bool allowed=cb_upload_boot_selected(&cold_upload,cold_upload_epoch,upload_current.owner,upload_current.id);
        xSemaphoreGive(cb_lock);
        if(!allowed)return false;
    }
#endif
    bool progressed=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    bool unchanged_cursor=false,invalid_chunk_ack=false,reconcile_chunk=false,repeated_stall=false;
#endif
    int attempt_slot=upload_slot;int status=-1;cJSON *reply=NULL,*body=NULL;char path[180];
    size_t offset=(size_t)chunk*CB_CHUNK_BYTES;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cloud_recovery)offset=cloud_bytes;
    const unsigned phase=!created?1:offset<upload_current.bytes?2:3;
    const cb_cloud_audio_cursor_t before={.chunks=chunk,.bytes=cloud_bytes};
    cb_cloud_audio_retry_t *audio_retry=cloud_recovery&&upload_resume?&upload_resume[attempt_slot].retry:NULL;
    const bool binary=audio_retry&&audio_retry->binary_upload;
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    if(active_indicator_slot>=0&&active_indicator_slot!=upload_slot)pause_upload_indicator();
#endif
    if(!created){
        printf("CB_METRIC {\"v\":1,\"kind\":\"raw_upload\",\"event\":\"upload_start\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"bytes\":%lu}\n",(unsigned long long)cb_now(),upload_current.id,(unsigned long)upload_current.bytes);
        body=cb_upload_metadata(&upload_current,&extra,reading,cb_host_workflow||cb_cloud_enabled());
        cb_upload_add_raw_proof(body,&upload_current,cb_cloud_enabled()&&live_audio_reuse);
        reply=request_raw(HTTP_METHOD_POST,"/v1/recordings",body,32768,&status);
        if(cb_cloud_enabled()&&cb_upload_retry_without_raw_proof(body,status)){
            live_audio_reuse=false;cJSON_Delete(reply);
            reply=request_raw(HTTP_METHOD_POST,"/v1/recordings",body,32768,&status);
        }
        if(status==409&&!cb_cloud_enabled()&&cb_host_workflow&&extra.session_id[0]&&!extra.book_id[0]){
            cJSON_Delete(reply);cJSON_DeleteItemFromObjectCaseSensitive(body,"sessionId");cJSON_DeleteItemFromObjectCaseSensitive(body,"segmentIndex");cJSON_DeleteItemFromObjectCaseSensitive(body,"sessionEnded");cJSON_DeleteItemFromObjectCaseSensitive(body,"readingContext");
            reply=request(HTTP_METHOD_POST,"/v1/recordings",body,32768,&status);
        }
        if(status==200||status==201){
#ifdef CB_BOARD_V3_NON_TOUCH
            cb_cloud_audio_cursor_t confirmed={0};
            const int next=cloud_recovery?
                (cb_cloud_audio_cursor(reply,upload_current.id,upload_current.bytes,&confirmed)?(int)confirmed.chunks:-1):
                upload_cursor(reply);
#else
            const int next=upload_cursor(reply);
#endif
            if(next>=0){
                if(cb_storage_ack(upload_slot,&upload_current,reply)){xSemaphoreTake(cb_lock,portMAX_DELAY);cb_record_ui_saved_locked(upload_current.id,reply);xSemaphoreGive(cb_lock);received_record(&upload_current);progressed=true;upload_slot=-1;goto done;}
                xSemaphoreTake(cb_lock,portMAX_DELAY);cb_record_ui_identity_locked(upload_current.id,cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"messageId")));cb_record_ui_thread_locked(upload_current.id,cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"threadId")));xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
                unchanged_cursor=cloud_recovery&&(!upload_resume||confirmed.bytes<=cloud_bytes);
                if(audio_retry){
                    audio_retry->binary_upload=cb_cloud_binary_upload_supported(reply);
                    cb_cloud_audio_header_begin(audio_retry,generation,before,confirmed);
                    repeated_stall=cb_cloud_audio_retry_confirm_begin(audio_retry,before,confirmed);
                }
                if(cloud_recovery)
                    printf("CB_METRIC {\"v\":1,\"kind\":\"raw_upload\",\"event\":\"cursor_confirmed\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"chunk\":%u,\"confirmedBytes\":%u,\"httpStatus\":%d}\n",
                           (unsigned long long)cb_now(),upload_current.id,confirmed.chunks,confirmed.bytes,status);
                cloud_bytes=confirmed.bytes;
#endif
                chunk=(unsigned)next;created=true;progressed=true;
            }
        }
    }else if(offset<upload_current.bytes){
        size_t n=upload_current.bytes-offset;if(n>CB_CHUNK_BYTES)n=CB_CHUNK_BYTES;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(cloud_recovery)n=cb_cloud_audio_request_size(upload_current.bytes,before,
                audio_retry?audio_retry->size_mode:CB_AUDIO_SIZE_NORMAL);
#endif
        uint8_t *raw=n?malloc(n):NULL;
        if(raw&&cb_storage_read(upload_slot,offset,raw,n)){
#ifdef CB_BOARD_V3_NON_TOUCH
            cb_chunk_wait_t chunk_wait={.extended=audio_retry&&audio_retry->header_link==generation&&audio_retry->slow_headers};
            char sha256[65];
            if(binary){
                uint8_t digest[32];
                if(mbedtls_sha256(raw,n,digest,0)!=0)goto chunk_done;
                for(unsigned i=0;i<sizeof(digest);i++)snprintf(sha256+2*i,3,"%02x",digest[i]);
                chunk_wait.raw=raw;chunk_wait.raw_bytes=n;chunk_wait.raw_sha256=sha256;
                snprintf(path,sizeof(path),"/v1/recordings/%s/bytes/%u",upload_current.id,cloud_bytes);
            }else
#endif
            {
                size_t capacity=(n+2)/3*4+1,encoded_len=0;
                unsigned char *encoded=malloc(capacity);
                if(encoded&&mbedtls_base64_encode(encoded,capacity,&encoded_len,raw,n)==0){
                    encoded[encoded_len]=0;body=cJSON_CreateObject();
                    if(!cJSON_AddStringToObject(body,"data",(char *)encoded)){cJSON_Delete(body);body=NULL;}
                }
                free(encoded);
                if(!body)goto chunk_done;
                snprintf(path,sizeof(path),"/v1/recordings/%s/chunks/%u",upload_current.id,chunk);
            }
#ifdef CB_BOARD_V3_NON_TOUCH
            reply=request_mode(HTTP_METHOD_PUT,path,body,32768,&status,false,CB_BOOK_UNBOUND,cloud_recovery,
                               cloud_recovery?&chunk_wait:NULL);
#else
            reply=request_raw(HTTP_METHOD_PUT,path,body,32768,&status);
#endif
            if(status==200||status==201){
#ifdef CB_BOARD_V3_NON_TOUCH
                if(cloud_recovery){
                    if(cb_cloud_audio_chunk_acked(reply,upload_current.id,upload_current.bytes,before,n)){
                        if(audio_retry)audio_retry->unchanged_once=false;
                        chunk++;cloud_bytes+=(unsigned)n;progressed=true;
                    }
                    else{invalid_chunk_ack=true;status=CB_CLOUD_UPLOAD_REPLY_UNKNOWN;}
                }else
#endif
                {chunk++;progressed=true;}
            }
#ifdef CB_BOARD_V3_NON_TOUCH
            if(audio_retry&&status!=CB_CLOUD_LANE_BUSY&&status!=CB_CLOUD_CHUNK_REPLY_DEFERRED){
                cb_cloud_audio_header_result(audio_retry,generation,(unsigned)n,
                    status==CB_CLOUD_UPLOAD_REPLY_UNKNOWN&&chunk_wait.headers_expired,progressed&&chunk_wait.headers_late);
            }
            if(cloud_recovery)
                printf("CB_METRIC {\"v\":1,\"kind\":\"raw_upload\",\"event\":\"chunk_result\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"chunk\":%u,\"offset\":%u,\"chunkBytes\":%u,\"confirmedBytes\":%u,\"httpStatus\":%d,\"headerBudgetMs\":%u,\"ack\":%s}\n",
                       (unsigned long long)cb_now(),upload_current.id,before.chunks,before.bytes,(unsigned)n,
                       cloud_bytes,status,chunk_wait.extended?20000u:12000u,progressed?"true":"false");
#endif
        }
chunk_done:
        free(raw);
    }else{
        body=cJSON_CreateObject();cJSON_AddNumberToObject(body,"durationMs",upload_current.duration_ms);
        cJSON_AddNumberToObject(body,"bytes",upload_current.bytes);cJSON_AddStringToObject(body,"sha256",upload_current.hash);
        snprintf(path,sizeof(path),"/v1/recordings/%s/finish",upload_current.id);
        reply=request_raw(HTTP_METHOD_POST,path,body,32768,&status);
        if(status==200&&cb_storage_ack(upload_slot,&upload_current,reply)){
            xSemaphoreTake(cb_lock,portMAX_DELAY);cb_record_ui_saved_locked(upload_current.id,reply);xSemaphoreGive(cb_lock);
            received_record(&upload_current);progressed=true;upload_slot=-1;
        }
    }
done:
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cold_upload_active&&cloud_recovery){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cold_upload_scope_locked();
        if(cold_upload.epoch==cold_upload_epoch){
            if(upload_slot<0||status==401||status==403||invalid_chunk_ack||
               (phase==1&&!progressed&&(status==200||status==201)))cold_upload.record[0]=0;
            else if(progressed&&phase<=2)
                cb_upload_boot_confirmed(&cold_upload,cold_upload_epoch,upload_current.owner,upload_current.id,cb_now());
        }
        xSemaphoreGive(cb_lock);
    }
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    if(progressed&&cloud_recovery){
        if(upload_slot>=0)record_upload_percent(attempt_slot,upload_current.id,cloud_bytes,upload_current.bytes);
        else forget_upload_indicator(attempt_slot);
    }
#endif
    /* The longest raw retry delay is 32 seconds. Keep an eligible upload's
       next attempt clear of book/catalog and bitmap transfers on this TLS
       lane. Permanent failures and retained foreign audio do not renew it. */
    if(cb_cloud_enabled()&&status!=CB_CLOUD_LANE_BUSY&&(progressed||status<0||status==429||status>=500))
        atomic_store(&audio_retry_activity_ms,(uint32_t)cb_now());
#ifdef CB_BOARD_V3_NON_TOUCH
    reconcile_chunk=cloud_recovery&&phase==2&&!invalid_chunk_ack&&
        (status==CB_CLOUD_UPLOAD_REPLY_UNKNOWN||status==CB_CLOUD_CHUNK_REPLY_DEFERRED||
         cb_cloud_binary_offset_conflict(binary,status,reply));
#endif
    /* Only a confirmed chunk response or a validated begin can advance the
       cursor. Full writes preempted for live voice need that same check. */
    if(upload_resume){
        upload_resume_t *cursor=&upload_resume[attempt_slot];
#ifdef CB_BOARD_V3_NON_TOUCH
        if(upload_slot<0)cursor->id[0]=0;
        cursor->known=cloud_recovery&&created&&!invalid_chunk_ack&&
            (status<400||status>=500||status==429||reconcile_chunk);
        if(cursor->known&&(reconcile_chunk||(phase==3&&status==CB_CLOUD_UPLOAD_REPLY_UNKNOWN)))
            cursor->known=cb_cloud_audio_allow_replay(&cursor->retry,reconcile_chunk,status==CB_CLOUD_CHUNK_REPLY_DEFERRED);
        cursor->chunk=chunk;cursor->cloud_bytes=cloud_bytes;
#else
        if(upload_slot<0 || status==CB_CLOUD_UPLOAD_REPLY_UNKNOWN || (status>=400 && status<500 && status!=429) || !cb_cloud_enabled())cursor->id[0]=0;
        else if(created){strcpy(cursor->id,upload_current.id);cursor->chunk=chunk;}
#endif
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cb_cloud_enabled())upload_failure(phase,status,reply);
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    if(cloud_recovery&&status==409){
        const char *reason=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"detail"));
        if(reason&&((phase==1&&!strcmp(reason,"turn_start_required"))||
                    (phase==3&&!strcmp(reason,"earlier_segment_pending"))))prefer_predecessor(&extra);
    }
#endif
    cJSON_Delete(body);cJSON_Delete(reply);
    if(status==CB_CLOUD_LANE_BUSY)return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(reconcile_chunk&&audio_retry){
        /* Retain this slot for a small begin on the next eligible turn. A
           foreground selection or live recording can still take priority. */
        created=false;
        return status!=CB_CLOUD_CHUNK_REPLY_DEFERRED;
    }
    if(repeated_stall)progressed=false;
#else
    if(status==CB_CLOUD_UPLOAD_REPLY_UNKNOWN){created=false;return false;}
#endif
    /* Let other recordings run during the per-record retry delay. */
    if(status<0||status>=400||(!progressed&&upload_slot>=0)){
        transport_retry[attempt_slot]=status<0;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(repeated_stall)transport_retry[attempt_slot]=true;
#endif
        retry_link[attempt_slot]=generation;
        created=false;upload_slot=-1;if(failures[attempt_slot]<5)failures[attempt_slot]++;retry_at[attempt_slot]=cb_now()+(1000u<<failures[attempt_slot]);
        if(status>=400){char error[96];snprintf(error,sizeof(error),"Upload HTTP %d; audio retained for retry",status);cb_error(error);}
        return false;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!unchanged_cursor)
#endif
    {failures[attempt_slot]=0;retry_at[attempt_slot]=0;}
    return progressed;
}
static bool upload_step(void){
    bool media_replaced=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cb_live_spark_prepare_active()||!cb_network_media_try_lock()){
#ifdef ESP_PLATFORM
        pause_upload_indicator();
#endif
        return false;
    }
    media_replaced=atomic_exchange(&media_changed,false);
    if(media_replaced){
        upload_slot=-1;
#ifdef ESP_PLATFORM
        predecessor_slot=-1;
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(upload_indicators)memset(upload_indicators,0,CB_STORAGE_SLOTS*sizeof(*upload_indicators));
        active_indicator_slot=-1;
        xSemaphoreGive(cb_lock);
#endif
        if(upload_resume)memset(upload_resume,0,CB_STORAGE_SLOTS*sizeof(*upload_resume));
    }
#endif
    bool progressed=upload_step_impl(media_replaced);
#ifdef CB_BOARD_V3_NON_TOUCH
#ifdef ESP_PLATFORM
    if(!progressed||upload_slot<0)pause_upload_indicator();
#endif
    cb_network_media_unlock(false);
#endif
    return progressed;
}
static void choice_step(void){
    static uint64_t next;static unsigned failures;
    if(cb_now()<next)return;
    cJSON *body=cb_live_choice_request();if(!body)return;
    const char *draft=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body,"draftId"));
    if(!draft&&!cb_cloud_enabled()){cJSON_Delete(body);return;}
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body,draft?"operationId":"id"));char operation[CB_ID],path[180];snprintf(operation,sizeof(operation),"%s",id?id:"");
    if(draft){
        if(!cb_id_valid(draft)){cJSON_Delete(body);return;}
        if(cb_cloud_enabled())snprintf(path,sizeof(path),"/v1/task-drafts/%s/reply",draft);
        else {strcpy(path,"/v1/voice-tasks/device-answer");cJSON_AddStringToObject(body,"hardwareId",cb_hardware_id);}
    }else strcpy(path,"/v1/mindshell/answers");
    int status;cJSON *reply=request(HTTP_METHOD_POST,path,body,32768,&status);cJSON_Delete(body);
    const char *accepted=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,draft?"requestOperationId":"id"));
    if(status==200&&(!accepted||strcmp(accepted,operation)))status=409;
    const char *error=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"error"));
    if(!error)error=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"detail"));
    /* A status heartbeat may still be in flight after the physical draw. Keep
       the same operation while that proof arrives instead of re-answering. */
    if(draft&&status==409&&error&&!strcmp(error,"task_question_not_shown"))status=503;
    cb_live_choice_result(operation,status);cJSON_Delete(reply);
    if(status==200){failures=0;next=cb_now()+750;}else{if(failures<4)failures++;next=cb_now()+(500u<<failures);}
}
static unsigned background_poll_ms(unsigned awake_ms){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cb_pm_standby_pending())return 2000;
#endif
    return awake_ms;
}
static void control_loop(void *unused){
    (void)unused;atomic_store(&control_worker,xTaskGetCurrentTaskHandle());
    for(;;){
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(background_poll_ms(150)));
        if(!cb_pm_standby_pending())action_expire();
        if(!nearby_lease&&!cb_pm_standby_pending()&&!radio_suspended&&paired&&cb_wifi_ready&&!cb_record_active&&!cb_reconfiguring&&!cb_power_shutting_down()){
            choice_step();item_step();action_step();
        }
    }
}
static void status_task(void *unused){
    (void)unused;atomic_store(&status_worker,xTaskGetCurrentTaskHandle());cb_wifi_task_started(true);
    uint64_t last_status_attempt=0;
    for(;;){
        if(!nearby_lease&&!cb_pm_standby_pending()&&!radio_suspended&&paired&&cb_wifi_ready&&!cb_reconfiguring&&!cb_power_shutting_down()){
            /* A cold status request can own this lane for tens of seconds.
               Leave room for a committed recording after the first handshake.
               Control/confirmation and discovery keep their usual cadence. */
            bool dictation_change=atomic_exchange(&dictation_status_requested,false);
            const bool interactive=interactive_status();
            bool prepare_voice=false,home_change=false;
#ifdef CB_BOARD_V3_NON_TOUCH
            prepare_voice=cb_live_spark_prepare_active();
            if(!prepare_voice&&!cb_record_active&&capabilities_known)
                home_change=atomic_exchange(&home_status_requested,false);
#endif
            bool audio_first=capabilities_known&&cb_pending&&cb_network_defer_background()&&!interactive;
            if((dictation_change||interactive||!prepare_voice)&&
               (dictation_change||home_change||!audio_first||!last_status_attempt||cb_now()-last_status_attempt>=20000)){
#ifdef CB_BOARD_V3_NON_TOUCH
                bool cold=cb_cloud_enabled()&&!capabilities_known;
                unsigned epoch=0;
                bool admitted=true;
                if(cold){
                    xSemaphoreTake(cb_lock,portMAX_DELAY);
                    cold_upload_scope_locked();
                    epoch=cold_upload.epoch;
                    bool yield_screen=false;
#ifdef ESP_PLATFORM
                    yield_screen=!dictation_change&&!interactive&&cb_now()<cold_upload.screen_until&&cold_screen_visible_locked();
#endif
                    admitted=!yield_screen&&cb_upload_boot_probe(&cold_upload,cb_now(),dictation_change||interactive||!cb_pending);
                    xSemaphoreGive(cb_lock);
                }
                if(admitted){
                    routine_heartbeat=!cold&&!dictation_change&&!home_change&&!interactive;
                    int result=post_status(dictation_change||home_change);
                    routine_heartbeat=false;
                    if(cold){
                        xSemaphoreTake(cb_lock,portMAX_DELAY);
                        cold_upload_scope_locked();
                        cb_upload_boot_probed(&cold_upload,epoch,result,cb_now());
#ifdef ESP_PLATFORM
                        cb_boot_screen_offer(&cold_upload,epoch,result,cb_now(),
                                             !dictation_change&&!interactive&&cold_screen_visible_locked());
#endif
                        xSemaphoreGive(cb_lock);
                        cb_network_upload_wake();
                    }
                }
#else
                post_status(dictation_change);
#endif
                last_status_attempt=cb_now();
            }
        }else{
            nonce[0]=0;last_status_attempt=0;
#ifdef CB_BOARD_V3_NON_TOUCH
            if(!capabilities_known){
                xSemaphoreTake(cb_lock,portMAX_DELAY);cold_upload_scope_locked();xSemaphoreGive(cb_lock);
            }
#endif
        }
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(background_poll_ms(1000)));
    }
}

void cb_network_task(void *unused){
    (void)unused;atomic_store(&upload_task,xTaskGetCurrentTaskHandle());cb_wifi_task_started(false);
    if(xTaskCreate(status_task,"cb_status",6144,NULL,3,NULL)!=pdPASS)cb_error("Status task allocation failed");
    if(xTaskCreate(control_loop,"cb_control",7168,NULL,4,NULL)!=pdPASS)cb_error("Control task allocation failed");
    uint64_t last_settings=0,last_bundle=0,last_recovery=0,last_books=0,last_routing=0,last_result=0,cache_retry_at=0;
    unsigned cache_attempted=0;
    cb_retry_t link_retry={0};cb_retry_after(&link_retry,cb_now(),1000);
    bool upload_progress=false,upload_turn=false;unsigned reconnect_attempt=0;
#ifdef CB_BOARD_V3_NON_TOUCH
    uint64_t standby_raw_retry=0,standby_audio_until=0;
#ifdef ESP_PLATFORM
    cb_standby_spark_budget_t standby_spark_budget={0};
    bool spark_wifi_ready=cb_wifi_ready;
#endif
#endif
    for(;;){
        /* Only acknowledged progress earns a fast next turn. Still block for
           at least one tick so idle/control/display and the audio writer run. */
        bool standby_audio_active=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Only the existing audio window earns this pace. Spark probes do
           not set upload_progress, and awake loops clear standby_raw_until. */
        standby_audio_active=cb_pending&&cb_now()<standby_raw_until;
#endif
        TickType_t pause=pdMS_TO_TICKS(cb_delivery_loop_delay_ms(cb_pm_standby(),cb_pm_idle(),
            upload_progress,standby_audio_active));
        ulTaskNotifyTake(pdTRUE,pause?pause:1);upload_progress=false;uint64_t now=cb_now();
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        bool wifi_ready=cb_wifi_ready;
        if(spark_wifi_ready!=wifi_ready){
            spark_wifi_ready=wifi_ready;
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(cb_pending)(void)cb_display_spark_result_locked(cb_selected,false);
            xSemaphoreGive(cb_lock);
        }
        if(active_indicator_slot>=0&&(!cb_wifi_ready||nearby_lease||cb_reconfiguring||cb_power_shutting_down()||
           cb_pm_standby_pending()||!cb_settings_upload_allowed()||cb_live_busy()||cb_live_spark_prepare_active()||
           (cb_record_active&&!cb_always_on&&cb_cloud_enabled())))
            pause_upload_indicator();
#endif
        if(nearby_lease)continue;
        /* Serialize local radio maintenance with acquisition. The nearby worker
           owns configuration only after every admitted HTTP request drains. */
        if(xSemaphoreTake(radio_lock,pdMS_TO_TICKS(20))!=pdTRUE)continue;
        if(nearby_lease){xSemaphoreGive(radio_lock);continue;}
        bool standby=cb_pm_standby_pending(),standby_raw=false;
#ifdef CB_BOARD_V3_NON_TOUCH
#ifdef ESP_PLATFORM
        bool standby_spark=false;
        cb_delivery_standby_spark_observe(&standby_spark_budget,cb_pm_physical_input_generation());
#endif
        standby_raw_until=0;
        if(!standby){
            standby_raw_retry=standby_audio_until=0;
        }else if(paired&&cb_cloud_enabled()&&cb_settings_upload_allowed()&&!cb_rec_pressed&&!cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down()){
            if(cb_pending){
                if(now>=standby_raw_retry){
                    uint8_t charge=255;
                    standby_raw_retry=now+240000;
                    if(cb_read(0x34,0xa4,&charge,1)&&charge>=20&&charge<=100)standby_audio_until=now+90000;
                }
                if(!cb_wifi_ready&&now+70000>=standby_audio_until)standby_audio_until=0;
                standby_raw_until=standby_audio_until;
            }
#ifdef ESP_PLATFORM
            else{
                const bool due=cb_delivery_standby_spark_due(&standby_spark_budget,now);
                if((due||now<standby_spark_budget.until)&&spark_standby_waiting()){
                    if(due){
                        uint8_t charge=255;
                        const bool power_ok=cb_read(0x34,0xa4,&charge,1)&&charge>=20&&charge<=100;
                        cb_delivery_standby_spark_begin(&standby_spark_budget,now,power_ok);
                    }
                    standby_raw_until=standby_spark_budget.until;
                    standby_spark=true;
                }
            }
#endif
            standby_raw=now<standby_raw_until;
        }
#endif
        if(standby&&!standby_raw){
            radio_quiescing=true;
            if(!radio_suspended&&cb_pm_standby()&&!atomic_load(&requests_in_flight)&&esp_wifi_stop()==ESP_OK){radio_suspended=true;cb_network_state_disconnect(-1);nonce[0]=0;}
            xSemaphoreGive(radio_lock);continue;
        }
        if(radio_suspended){
#ifdef CB_BOARD_V3_NON_TOUCH
            standby_station_start=standby_raw;
#endif
            if(esp_wifi_start()!=ESP_OK){xSemaphoreGive(radio_lock);continue;}
            radio_suspended=false;rediscover=true;profile_failed=false;cb_wifi_connect_attempt();cb_wifi_profile_policy_started(&profile_policy,profile_policy.current,now);cb_retry_reset(&link_retry);cb_retry_after(&link_retry,now,5000);
        }
        radio_quiescing=false;
        /* A retained RAM segment can need an older upload to free its slot.
           Resume the saved network while leaving audio and pairing untouched. */
        bool radio_allowed=!cb_record_active&&!cb_display_busy&&!cb_reconfiguring&&!cb_power_shutting_down();
        if(!standby_raw&&now-last_recovery>=1000){if(cb_wifi_recover_dhcp(now,radio_allowed)){cb_retry_reset(&link_retry);cb_retry_after(&link_retry,now,5000);}last_recovery=now;}
        bool ready=cb_wifi_ready;
        if(ready){cb_retry_reset(&link_retry);reconnect_attempt=0;cb_wifi_profile_policy_next(&profile_policy,now,true,true,true,false,0);}
        else if(!standby_raw){
            if(wifi_profiles.count&&!cb_retry_remaining(&link_retry,now))profile_reconnect(now,radio_allowed);
            else if(radio_allowed&&!cb_retry_remaining(&link_retry,now)&&cb_wifi_reconnect_if_unassociated())cb_retry_after(&link_retry,now,cb_wifi_reconnect_delay_ms(reconnect_attempt<3?reconnect_attempt++:3));
        }
        xSemaphoreGive(radio_lock);
        cb_cloud_transport_tick();
#ifdef CB_BOARD_V3_NON_TOUCH
        if(standby_raw){
            standby_raw_step=true;
            if(ready&&cb_cloud_clock_ready()){
#if defined(ESP_PLATFORM)
                if(standby_spark&&!cb_pending)(void)spark_result_status(now,true,false,0,0,NULL);
                else{
                    upload_progress=upload_step();
                    /* During an existing audio window, use idle airtime when
                       the pending original is in backoff. */
                    if(!upload_progress&&cb_pending)(void)spark_result_status(cb_now(),true,true,0,0,NULL);
                }
#else
                upload_progress=upload_step();
#endif
            }
            standby_raw_step=false;
            continue;
        }
#endif
        cb_cloud_ui_poll();
        cb_record_t saved;
        bool live_saved=false;
        if(paired&&!cb_reconfiguring&&!cb_power_shutting_down()){
#ifdef CB_BOARD_V3_NON_TOUCH
            if(cb_network_media_try_lock()){
                live_saved=cb_live_saved_poll(owner,&saved);
                cb_network_media_unlock(false);
            }
#else
            live_saved=cb_live_saved_poll(owner,&saved);
#endif
        }
        if(live_saved){
            if(!strcmp(upload_current.id,saved.id)){
                upload_slot=-1;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
                pause_upload_indicator();
#endif
            }
            received_record(&saved);
        }
        reconcile_received_record();action_expire();
        if(!ready||nearby_lease)continue;

        if(!paired||cb_reconfiguring||cb_power_shutting_down()||cb_live_busy())continue;
#ifdef CB_BOARD_V3_NON_TOUCH
        /* A new finite cloud take gets the lane before its first PCM packet. */
        if(cb_record_active&&!cb_always_on&&cb_cloud_enabled())continue;
#endif
        /* The first successful status response enables the upload protocol and
           direct voice. Do not race that worker for TLS to poll empty screens. */
#ifdef CB_BOARD_V3_NON_TOUCH
        if(kanshan_open_step(now))continue;
#endif
        if(cb_cloud_enabled()&&!capabilities_known&&atomic_load(&status_worker)){
#ifdef CB_BOARD_V3_NON_TOUCH
            kanshan_cold_result(now);
            if(cb_pending){
                bool allow_extra=!cb_rec_pressed&&!cb_record_active&&!cb_live_spark_prepare_active()&&
                                 !atomic_load(&dictation_status_requested);
                xSemaphoreTake(cb_lock,portMAX_DELAY);
                cold_upload_scope_locked();
                cold_upload_epoch=cold_upload.epoch;
                cold_upload_active=cb_upload_boot_raw(&cold_upload,cb_now(),allow_extra)!=CB_BOOT_RAW_NONE;
                xSemaphoreGive(cb_lock);
                if(cold_upload_active){
                    upload_progress=upload_step();
                    cold_upload_active=false;
                    xSemaphoreTake(cb_lock,portMAX_DELAY);
                    if(cold_upload_epoch==cold_upload.epoch)cold_upload.raw=CB_BOOT_RAW_NONE;
                    xSemaphoreGive(cb_lock);
                }
            }
#ifdef ESP_PLATFORM
            else cold_screen_step();
#endif
#else
            if(cb_pending && atomic_exchange(&bootstrap_upload_permit,false))upload_progress=upload_step();
#endif
            continue;
        }
        /* Upload only already committed segments. The I2S producer owns its
         * buffers; storage reads are serialized with the independent writer. */
        if(cb_record_active){if(cb_pending)upload_progress=upload_step();continue;}
        if(cb_record_active||cb_reconfiguring||cb_power_shutting_down())continue;
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Routine polls must not take the same idle TLS connection before the
           voice worker can upgrade it. An urgent cache still enters its path. */
        if(cb_live_spark_prepare_active()&&!cb_cloud_ui_pending()&&!cb_cloud_events_refresh_pending())continue;
#endif
        /* Drain acknowledged raw chunks before expensive page downloads.
           A failed/backed-off slot still gives maintenance a chance. */
        cb_record_ui_t result_ui=cb_record_ui_snapshot();
        bool fast_card=cb_live_card_supported()&&result_ui.follow&&(result_ui.focused||result_ui.phase>=CB_UI_RECEIVED)&&
            !result_ui.failure&&(result_ui.ai_pending||result_ui.phase<CB_UI_TEXT_READY||cb_live_card_pending());
        bool received_result_due=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(atomic_exchange(&spark_history_requested,false))result_requested=true;
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
        received_result_due=result_ui.follow&&!result_ui.failure&&result_ui.message[0]&&
            result_ui.phase>=CB_UI_RECEIVED&&result_ui.phase<=CB_UI_TEXT_READY&&
            !strcmp(result_ui.id,received_result_id)&&
            (now-last_result>=(fast_card?750:3000)||
             (fast_card&&result_ui.ask&&result_ui.ai_pending&&!result_ui.ai_streaming&&!result_ui.history&&
              now-last_result>=250&&cb_cloud_enabled()&&cb_cloud_events_head()>recording_event_seen));
#endif
        if(result_requested||received_result_due){
            /* This card's result and a durable ACK need not wait for the older backlog. */
            result_requested=false;recording_result();last_result=cb_now();now=last_result;
        }
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        const bool spark_poll_allowed=!fast_card&&!cb_cloud_ui_pending()&&!cb_management_active();
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        /* Service the visible OC session before starting another raw chunk.
           oc_resume_history bounds retries and revalidates the exact frame. */
        if(spark_poll_allowed&&oc_resume_history(cb_now())){result_requested=true;continue;}
        /* Recover a visible excerpt before starting another raw chunk.
           An outstanding audio queue still gets its turn after the check. */
        if(spark_poll_allowed&&!cb_live_park_grace()){
            const bool queried=spark_result_status(cb_now(),false,cb_pending!=0,0,0,NULL);
            if(queried&&!cb_pending)continue;
        }
#endif
        if(cb_pending&&capabilities_known&&upload_step()){
            upload_progress=true;
            continue;
        }
        bool retry_due=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(cb_record_ui_retry_eligible(&result_ui))retry_due=recording_retry_due(&result_ui,cb_cloud_events_head());
#endif
        if(result_requested||retry_due||now-last_result>=(fast_card?750:3000)){result_requested=false;recording_result();last_result=cb_now();}
        if(now-last_routing>=3000){capture_routing_step();last_routing=cb_now();}
        bool conversation=cb_record_ui_conversation(&result_ui)&&!cb_cloud_ui_pending();
        bool urgent_cache=cb_cloud_ui_pending()||(!conversation&&cb_cloud_events_refresh_pending());
        bool cache_due=urgent_cache&&(cb_cloud_events_refresh_pending()!=cache_attempted||now>=cache_retry_at);
        bool defer_background=conversation||cb_network_defer_background()||(!urgent_cache&&cb_live_park_grace());
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        if(!urgent_cache&&!defer_background&&!fast_card&&!cb_pending)cb_system_reader_font_download_tick();
#endif
        if(!urgent_cache&&!defer_background&&now-last_books>=500){
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
            if(cb_network_media_try_lock()){cb_books_step();last_books=cb_now();cb_network_media_unlock(false);}
#else
            cb_books_step();last_books=cb_now();
#endif
        }
        xSemaphoreTake(cb_lock,portMAX_DELAY);status_event_cursor=cb_cloud_events_cursor();xSemaphoreGive(cb_lock);
        bool event_bundle=cb_cloud_enabled()&&cb_cloud_events_pending(now);
        switch(cb_delivery_schedule(cb_pending,!urgent_cache&&!defer_background&&now-last_settings>=5000,
                !defer_background&&(!fast_card||urgent_cache)&&(!urgent_cache||cache_due)&&cb_delivery_bundle_due(cb_cloud_enabled(),cb_pm_idle(),now<result_fast_until,now-last_bundle,event_bundle||cache_due,bundle_after_receipt),cb_display_busy,&upload_turn)){
            case CB_DELIVERY_UPLOAD:upload_progress=upload_step();break;
            case CB_DELIVERY_SETTINGS:settings();last_settings=cb_now();break;
            case CB_DELIVERY_BUNDLE:
                if(!cb_management_active()){
                    /* Consume the receipt hint on an actual attempt; failure
                       waits for the normal fallback instead of spinning. */
                    bundle_after_receipt=false;cache_attempted=cb_cloud_events_refresh_pending();bool complete=bundle();
                    cache_retry_at=cb_now()+(complete?250u:2000u);
                    if(event_bundle)cb_cloud_events_complete(complete,cb_now());
                    last_bundle=cb_now();
                }
                break;
            case CB_DELIVERY_NONE:break;
        }
        if(cb_cloud_enabled()&&!cb_cloud_events_refresh_pending()&&!cb_cloud_ui_pending()&&!cb_live_park_grace()&&cb_cloud_events_due(cb_now(),!cb_pending&&!cb_record_active&&!cb_display_busy&&!cb_pm_standby_pending()&&!cb_management_active()&&!cb_live_busy())){
            char path[110];snprintf(path,sizeof(path),"/events?after=%llu&wait=0",(unsigned long long)cb_cloud_events_cursor());
            int status;cJSON *events=request(HTTP_METHOD_GET,path,NULL,32768,&status);
            if(status!=200||!cb_cloud_events_receive(events,cb_now()))cb_cloud_events_defer(cb_now());
            else if(cb_cloud_events_pending(cb_now()))result_requested=true;
            cJSON_Delete(events);
        }
    }
}

/* No hardware identity or pairing changes: the nearby adapter restores its
 * saved RAM radio configuration before releasing this admission barrier. */
bool cb_network_nearby_acquire(uint32_t timeout_ms){
    bool expected=false;
    if(!radio_lock||cb_record_active||cb_reconfiguring||cb_power_shutting_down()||
       !atomic_compare_exchange_strong(&nearby_lease,&expected,true))return false;
    lease_ip_seen=false;if(timeout_ms>3000)timeout_ms=3000;
    /* Idle WSS/HTTP retain scarce controller-capable RAM. Stop speculative
       reconnects first; each transport owner performs its own bounded close. */
    cb_live_radio_pause(true);
    uint64_t deadline=cb_now()+timeout_ms;
    if(xSemaphoreTake(radio_lock,pdMS_TO_TICKS(timeout_ms))!=pdTRUE)goto failed;
    xSemaphoreGive(radio_lock);
    if(!cb_radio_quiesce(&requests_in_flight,deadline))goto failed;
    return true;
failed:
    nearby_lease=false;cb_live_radio_pause(false);return false;
}
void cb_network_nearby_release(void){
    /* Adapter leaves a configured STA started; force a fresh receiver lookup.
       A standby-suspended station remains controlled by the ordinary loop. */
    bool fresh=atomic_exchange(&lease_ip_seen,false);rediscover=true;profile_failed=false;cb_wifi_profile_policy_started(&profile_policy,profile_policy.current,cb_now());nearby_lease=false;
    cb_live_radio_pause(false);
    if(fresh&&current_ap())ip_ready();
}

bool cb_network_nearby_radio_running(void){return radio_initialized&&!radio_suspended;}

void cb_network_retry_status(cJSON *out){
#ifdef CB_BOARD_V3_NON_TOUCH
    unsigned failure=atomic_load(&raw_upload_failure);
    if(failure){
        static const char *const phases[]={"","begin","chunk","finish"};
        cJSON *raw=cJSON_AddObjectToObject(out,"cloudRawUpload");
        if(raw){
            cJSON_AddStringToObject(raw,"phase",phases[(failure>>4)&3u]);
            cJSON_AddNumberToObject(raw,"httpStatus",failure>>8);
            cJSON_AddStringToObject(raw,"reason",raw_errors[failure&15u]);
        }
    }
#endif
    cJSON_AddNumberToObject(out,"actionQueueMs",atomic_load(&action_queue_ms));
    cJSON_AddNumberToObject(out,"actionHttpMs",atomic_load(&action_http_ms));
    cJSON_AddNumberToObject(out,"actionMenuVersion",2);
    cJSON_AddNumberToObject(out,"deviceBundleVersion",1);
    cJSON_AddBoolToObject(out,"wifiRadioSuspended",radio_suspended);
    cJSON_AddNumberToObject(out,"receiverTransportFailures",atomic_load(&transport_failures));
    if(!host_lock)cJSON_AddNumberToObject(out,"receiverRetryAfterMs",0);
    else if(xSemaphoreTake(host_lock,0)==pdTRUE){
        cJSON_AddNumberToObject(out,"receiverRetryAfterMs",cb_retry_remaining(&receiver_retry,cb_now()));xSemaphoreGive(host_lock);
    }
}

cJSON *cb_network_ui_request(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){
 *status=-1;if(!cb_cloud_enabled()||!radio_initialized||nearby_lease||radio_suspended||!paired||!cb_wifi_ready)return NULL;
 return request(method,path,body,cap,status);
}
cJSON *cb_network_ui_prepare(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){
 *status=-1;if(!cb_cloud_enabled()||!radio_initialized||nearby_lease||radio_suspended||!paired||!cb_wifi_ready)return NULL;
 return request_mode(method,path,body,cap,status,true,CB_BOOK_UNBOUND,false,NULL);
}
