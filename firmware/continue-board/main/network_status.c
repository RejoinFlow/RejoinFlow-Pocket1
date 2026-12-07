#include "app.h"
#include "network_status.h"
#include <string.h>
#include <stdio.h>
static bool network_configured,receiver_paired,init_failed,has_success,unauthorized;
static int disconnect_reason,last_http;
static uint64_t last_success;
static unsigned online_window=5000;
static char receiver_host[16];
void cb_network_state_init(bool configured,bool paired,bool failed){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    network_configured=configured;receiver_paired=paired;init_failed=failed;
    xSemaphoreGive(cb_lock);
}
void cb_network_state_disconnect(int reason){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_wifi_ready=false;if(reason>=0)disconnect_reason=reason;receiver_host[0]=0;has_success=false;unauthorized=false;last_http=0;
    xSemaphoreGive(cb_lock);
}
void cb_network_state_host(const char *host){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    snprintf(receiver_host,sizeof(receiver_host),"%s",host?host:"");
    xSemaphoreGive(cb_lock);
}
static void state_http(int status,bool status_route,unsigned window){
    xSemaphoreTake(cb_lock,portMAX_DELAY);last_http=status<0?0:status;
    if(status==401||status==403)unauthorized=true;
    if(status_route&&status==200){last_success=cb_now();online_window=window;has_success=true;unauthorized=false;}
    xSemaphoreGive(cb_lock);
}
void cb_network_state_http(int status,bool status_route){state_http(status,status_route,5000);}
void cb_network_state_cloud_http(int status){state_http(status,true,30000);}
void cb_network_usb_status(cJSON *out){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    uint64_t age=has_success?cb_now()-last_success:0;
    const char *wifi=!network_configured?"unconfigured":init_failed?"error":cb_wifi_ready?"connected":"connecting";
    const char *receiver=!receiver_paired?"unconfigured":!cb_wifi_ready?"offline":unauthorized?"unauthorized":
        has_success&&age<=online_window?"online":!receiver_host[0]?"discovering":"connecting";
    cJSON_AddNumberToObject(out,"networkConfigVersion",1);
    cJSON_AddBoolToObject(out,"networkConfigured",network_configured);
    cJSON_AddBoolToObject(out,"receiverPaired",receiver_paired);
    cJSON_AddStringToObject(out,"wifiState",wifi);
    cJSON_AddNumberToObject(out,"wifiDisconnectReason",disconnect_reason);
    cJSON_AddStringToObject(out,"receiverState",receiver);
    cJSON_AddStringToObject(out,"receiverHost",receiver_host);
    cJSON_AddNumberToObject(out,"receiverLastHttpStatus",last_http);
    cJSON_AddNumberToObject(out,"receiverLastSuccessAgeMs",has_success?(double)age:-1);
    xSemaphoreGive(cb_lock);
}
cb_connection_state_t cb_network_connection_state_locked(void){
    uint64_t age=has_success?cb_now()-last_success:0;
    return !network_configured?CB_CONNECTION_UNCONFIGURED:
        !cb_wifi_ready?CB_CONNECTION_WIFI_CONNECTING:!receiver_paired?CB_CONNECTION_UNPAIRED:
        unauthorized?CB_CONNECTION_UNAUTHORIZED:has_success&&age<=online_window?CB_CONNECTION_ONLINE:CB_CONNECTION_WAITING;
}
cb_connection_state_t cb_network_connection_state(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_connection_state_t state=cb_network_connection_state_locked();
    xSemaphoreGive(cb_lock);return state;
}
