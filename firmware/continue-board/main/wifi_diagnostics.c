#include "app.h"
#include "wifi_diagnostics.h"
#include "esp_wifi.h"
#include <string.h>
static esp_netif_t *station;
static unsigned connect_attempts;
static int last_connect_error=-1;
static bool network_started,status_started;
static unsigned dhcp_recovery_attempts,radio_recovery_attempts;
static int last_dhcp_recovery_error=-1,last_radio_recovery_error=-1;
static bool recovery_waiting,radio_recovered;
static unsigned failed_dhcp_windows;
static uint64_t recovery_since;
static void reset_recovery_episode(void){
    recovery_waiting=false;radio_recovered=false;failed_dhcp_windows=0;recovery_since=0;
}
void cb_wifi_diagnostics_interface(esp_netif_t *netif){
    if(station!=netif)reset_recovery_episode();
    station=netif;
}
static int connect_attempt(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);connect_attempts++;xSemaphoreGive(cb_lock);
    int result=esp_wifi_connect();
    xSemaphoreTake(cb_lock,portMAX_DELAY);last_connect_error=result;xSemaphoreGive(cb_lock);
    return result;
}
void cb_wifi_connect_attempt(void){(void)connect_attempt();}
bool cb_wifi_reconnect_if_unassociated(void){
    wifi_ap_record_t ap={0};
    bool associated=esp_wifi_sta_get_ap_info(&ap)==ESP_OK;
    memset(&ap,0,sizeof(ap));
    /* DHCP can be pending after association. Repeated connect requests are not
       a DHCP retry and must not disturb an established radio association. */
    if(associated)return false;
    cb_wifi_connect_attempt();return true;
}
bool cb_wifi_recover_dhcp(uint64_t now_ms,bool allowed){
    /* Suspension restarts the observation delay, avoiding an immediate recovery
       call as REC/display/provision/shutdown releases its gate. Neither a lost
       association nor our own reconnect grants another radio retry. */
    if(!allowed||!station){recovery_waiting=false;return false;}
    wifi_ap_record_t ap={0};
    bool associated=esp_wifi_sta_get_ap_info(&ap)==ESP_OK;
    memset(&ap,0,sizeof(ap));
    if(!associated){recovery_waiting=false;return false;}
    bool up=esp_netif_is_netif_up(station);
    esp_netif_ip_info_t info={0};
    bool address=up&&esp_netif_get_ip_info(station,&info)==ESP_OK&&info.ip.addr;
    if(cb_wifi_ready&&address){reset_recovery_episode();return false;}
    if(!up){recovery_waiting=false;return false;}
    if(!recovery_waiting){recovery_waiting=true;recovery_since=now_ms;return false;}
    if(now_ms<recovery_since){recovery_since=now_ms;return false;}
    if(now_ms-recovery_since<30000)return false;
    recovery_since=now_ms;
    if(failed_dhcp_windows>=2&&!radio_recovered){
        radio_recovered=true;
        xSemaphoreTake(cb_lock,portMAX_DELAY);radio_recovery_attempts++;xSemaphoreGive(cb_lock);
        int result=esp_wifi_disconnect();
        if(result==ESP_OK)result=connect_attempt();
        xSemaphoreTake(cb_lock,portMAX_DELAY);last_radio_recovery_error=result;xSemaphoreGive(cb_lock);
        return true;
    }
    if(failed_dhcp_windows<2)failed_dhcp_windows++;
    xSemaphoreTake(cb_lock,portMAX_DELAY);dhcp_recovery_attempts++;xSemaphoreGive(cb_lock);
    int result=esp_netif_dhcpc_stop(station);
    if(result==ESP_OK||result==ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
        result=esp_netif_dhcpc_start(station);
    xSemaphoreTake(cb_lock,portMAX_DELAY);last_dhcp_recovery_error=result;xSemaphoreGive(cb_lock);
    /* A zero API result is not a lease. Only the real GOT_IP event is allowed
       to set cb_wifi_ready; the next tick still verifies the live interface. */
    return false;
}
void cb_wifi_task_started(bool status_task){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(status_task)status_started=true;else network_started=true;
    xSemaphoreGive(cb_lock);
}
void cb_wifi_usb_status(cJSON *out){
    wifi_ap_record_t ap={0};esp_netif_ip_info_t info={0};char address[16]={0},netif_address[16]={0};
    bool associated=esp_wifi_sta_get_ap_info(&ap)==ESP_OK;
    int rssi=ap.rssi;memset(&ap,0,sizeof(ap));
    bool interface_up=station&&esp_netif_is_netif_up(station);
    esp_netif_dhcp_status_t dhcp=ESP_NETIF_DHCP_STATUS_MAX;
    const char *dhcp_state="unknown";
    if(station&&esp_netif_dhcpc_get_status(station,&dhcp)==ESP_OK){
        switch(dhcp){
            case ESP_NETIF_DHCP_INIT:dhcp_state="init";break;
            case ESP_NETIF_DHCP_STARTED:dhcp_state="started";break;
            case ESP_NETIF_DHCP_STOPPED:dhcp_state="stopped";break;
            default:break;
        }
    }
    /* Raw netif data may be a cached lease while down, disconnected or before
       GOT_IP. It is diagnostic evidence only, never connectivity evidence. */
    if(station&&esp_netif_get_ip_info(station,&info)==ESP_OK&&info.ip.addr)
        esp_ip4addr_ntoa(&info.ip,netif_address,sizeof(netif_address));
    /* Keep wifiIp's association + GOT_IP + interface-up gates unchanged. */
    if(associated&&cb_wifi_ready&&interface_up)strcpy(address,netif_address);
    wifi_ps_type_t ps=WIFI_PS_NONE;
    const char *ps_mode="unknown";
    if(esp_wifi_get_ps(&ps)==ESP_OK)ps_mode=ps==WIFI_PS_NONE?"none":ps==WIFI_PS_MIN_MODEM?"min_modem":ps==WIFI_PS_MAX_MODEM?"max_modem":"unknown";
    cJSON_AddStringToObject(out,"wifiPowerSaveMode",ps_mode);
    cJSON_AddBoolToObject(out,"wifiAssociated",associated);
    cJSON_AddStringToObject(out,"wifiIp",address);
    cJSON_AddBoolToObject(out,"wifiInterfaceUp",interface_up);
    cJSON_AddStringToObject(out,"wifiDhcpState",dhcp_state);
    cJSON_AddStringToObject(out,"wifiNetifIp",netif_address);
    if(associated)cJSON_AddNumberToObject(out,"wifiRssiDbm",rssi);else cJSON_AddNullToObject(out,"wifiRssiDbm");
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cJSON_AddNumberToObject(out,"wifiLastConnectError",last_connect_error);
    cJSON_AddNumberToObject(out,"wifiConnectAttempts",connect_attempts);
    cJSON_AddNumberToObject(out,"wifiDhcpRecoveryAttempts",dhcp_recovery_attempts);
    cJSON_AddNumberToObject(out,"wifiLastDhcpRecoveryError",last_dhcp_recovery_error);
    cJSON_AddNumberToObject(out,"wifiRadioRecoveryAttempts",radio_recovery_attempts);
    cJSON_AddNumberToObject(out,"wifiLastRadioRecoveryError",last_radio_recovery_error);
    cJSON_AddBoolToObject(out,"networkTaskStarted",network_started);
    cJSON_AddBoolToObject(out,"statusTaskStarted",status_started);
    xSemaphoreGive(cb_lock);
}
