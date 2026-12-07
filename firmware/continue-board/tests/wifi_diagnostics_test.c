#include "app.h"
#include "wifi_diagnostics.h"
#include "esp_wifi.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
SemaphoreHandle_t cb_lock;
atomic_bool cb_wifi_ready;
static int connect_result,connect_calls,ap_result=-1,ip_result;
static bool up;
static int ps_result;
static wifi_ps_type_t ps=WIFI_PS_MIN_MODEM;
int esp_wifi_get_ps(wifi_ps_type_t *out){*out=ps;return ps_result;}
static int dhcp_result,dhcp_reads,ip_reads,up_reads;
static esp_netif_dhcp_status_t dhcp_state=ESP_NETIF_DHCP_INIT;
static uint32_t ip;
static esp_netif_t station={1};
static cJSON *snapshot(void){cJSON *j=cJSON_CreateObject();cb_wifi_usb_status(j);return j;}
static int number(cJSON *j,const char *key){const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,key);assert(cJSON_IsNumber(v));return v->valueint;}
static bool truth(cJSON *j,const char *key){return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,key));}
static void pass(const char *name){printf("PASS wifi-diagnostics: %s\n",name);}
int esp_wifi_disconnect(void){assert(!"Read-only diagnostics must not disconnect");return -1;}
int esp_netif_dhcpc_stop(esp_netif_t *netif){(void)netif;assert(!"Read-only diagnostics must not stop DHCP");return -1;}
int esp_netif_dhcpc_start(esp_netif_t *netif){(void)netif;assert(!"Read-only diagnostics must not start DHCP");return -1;}
int esp_wifi_connect(void){connect_calls++;return connect_result;}
int esp_wifi_sta_get_ap_info(wifi_ap_record_t *out){
    memset(out,0,sizeof(*out));strcpy((char *)out->ssid,"private-test-hotspot");out->rssi=-63;return ap_result;
}
bool esp_netif_is_netif_up(esp_netif_t *netif){assert(netif==&station);up_reads++;return up;}
int esp_netif_get_ip_info(esp_netif_t *netif,esp_netif_ip_info_t *out){assert(netif==&station);ip_reads++;out->ip.addr=ip;return ip_result;}
char *esp_ip4addr_ntoa(const esp_ip4_addr_t *address,char *out,int cap){assert(address->addr==ip);snprintf(out,cap,"192.168.137.2");return out;}
int esp_netif_dhcpc_get_status(esp_netif_t *netif,esp_netif_dhcp_status_t *out){assert(netif==&station);dhcp_reads++;*out=dhcp_state;return dhcp_result;}
static const char *string_value(cJSON *j,const char *key){const char *s=cJSON_GetStringValue(cJSON_GetObjectItem(j,key));assert(s);return s;}
int main(void){
    const char *names_ps[]={"none","min_modem","max_modem"};
    for(int i=0;i<3;i++){ps=(wifi_ps_type_t)i;cJSON *v=snapshot();assert(!strcmp(string_value(v,"wifiPowerSaveMode"),names_ps[i]));cJSON_Delete(v);}
    ps_result=-1;cJSON *v=snapshot();assert(!strcmp(string_value(v,"wifiPowerSaveMode"),"unknown"));cJSON_Delete(v);ps_result=0;
    pass("power-save diagnosis uses actual SDK state, errors stay unknown");
    cJSON *j=snapshot();assert(number(j,"wifiConnectAttempts")==0&&number(j,"wifiLastConnectError")==-1);
    assert(!truth(j,"networkTaskStarted")&&!truth(j,"statusTaskStarted"));cJSON_Delete(j);pass("unattempted state is distinct from successful connect");
    j=snapshot();assert(!truth(j,"wifiInterfaceUp")&&!strcmp(string_value(j,"wifiDhcpState"),"unknown")&&!strcmp(string_value(j,"wifiNetifIp"),""));assert(dhcp_reads==0&&ip_reads==0&&up_reads==0);cJSON_Delete(j);pass("missing interface has unknown DHCP and empty raw IP");
    connect_result=0x3002;cb_wifi_connect_attempt();j=snapshot();assert(connect_calls==1&&number(j,"wifiConnectAttempts")==1&&number(j,"wifiLastConnectError")==0x3002);cJSON_Delete(j);pass("actual synchronous connect failure retained");
    connect_result=0;cb_wifi_connect_attempt();j=snapshot();assert(number(j,"wifiConnectAttempts")==2&&number(j,"wifiLastConnectError")==0&&!truth(j,"wifiAssociated"));cJSON_Delete(j);pass("successful connect call does not imply association");
    cb_wifi_diagnostics_interface(&station);ap_result=0;up=true;ip=1;
    cb_wifi_ready=false;j=snapshot();assert(truth(j,"wifiAssociated")&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"wifiIp")),"")&&number(j,"wifiRssiDbm")==-63);cJSON_Delete(j);pass("associated without GOT_IP remains IP empty");
    j=snapshot();assert(truth(j,"wifiInterfaceUp")&&!strcmp(string_value(j,"wifiNetifIp"),"192.168.137.2")&&!strcmp(string_value(j,"wifiIp"),""));cJSON_Delete(j);
    cb_wifi_reconnect_if_unassociated();assert(connect_calls==2);pass("association waiting for DHCP does not reconnect");
    cb_wifi_ready=true;j=snapshot();assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"wifiIp")),"192.168.137.2"));cJSON_Delete(j);pass("current associated live interface reports IPv4");
    up=false;j=snapshot();assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"wifiIp")),""));cJSON_Delete(j);pass("down interface cached IP is hidden");
    j=snapshot();assert(!truth(j,"wifiInterfaceUp")&&!strcmp(string_value(j,"wifiNetifIp"),"192.168.137.2")&&!strcmp(string_value(j,"wifiIp"),""));cJSON_Delete(j);
    up=true;ip_result=-1;j=snapshot();assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"wifiIp")),""));cJSON_Delete(j);pass("IP read failure remains unknown");
    j=snapshot();assert(!strcmp(string_value(j,"wifiNetifIp"),""));cJSON_Delete(j);
    ip_result=0;ip=0;j=snapshot();assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"wifiIp")),""));cJSON_Delete(j);pass("zero lease remains unknown");
    j=snapshot();assert(!strcmp(string_value(j,"wifiNetifIp"),""));cJSON_Delete(j);
    ip=1;ap_result=-1;j=snapshot();assert(!truth(j,"wifiAssociated")&&cJSON_IsNull(cJSON_GetObjectItem(j,"wifiRssiDbm"))&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"wifiIp")),""));cJSON_Delete(j);pass("unassociated ignores stale IP and RSSI");
    j=snapshot();assert(!strcmp(string_value(j,"wifiNetifIp"),"192.168.137.2")&&!strcmp(string_value(j,"wifiIp"),""));cJSON_Delete(j);
    connect_result=0x300a;cb_wifi_reconnect_if_unassociated();j=snapshot();assert(connect_calls==3&&number(j,"wifiConnectAttempts")==3&&number(j,"wifiLastConnectError")==0x300a);cJSON_Delete(j);pass("unassociated retry records actual returned error");
    cb_wifi_task_started(false);j=snapshot();assert(truth(j,"networkTaskStarted")&&!truth(j,"statusTaskStarted"));cJSON_Delete(j);
    cb_wifi_task_started(true);j=snapshot();assert(truth(j,"networkTaskStarted")&&truth(j,"statusTaskStarted"));cJSON_Delete(j);pass("task entry flags independent from allocation intent");
    j=snapshot();char *text=cJSON_PrintUnformatted(j);assert(!strstr(text,"private-test-hotspot")&&!strstr(text,"password")&&!strstr(text,"token")&&!strstr(text,"bssid"));cJSON_free(text);cJSON_Delete(j);pass("USB diagnostics exclude network identity and credentials");
    const esp_netif_dhcp_status_t states[]={ESP_NETIF_DHCP_INIT,ESP_NETIF_DHCP_STARTED,ESP_NETIF_DHCP_STOPPED};
    const char *names[]={"init","started","stopped"};
    for(unsigned i=0;i<3;i++){dhcp_state=states[i];j=snapshot();assert(!strcmp(string_value(j,"wifiDhcpState"),names[i]));cJSON_Delete(j);}pass("DHCP lifecycle states map directly without inferring a lease");
    dhcp_result=-1;dhcp_state=ESP_NETIF_DHCP_STARTED;j=snapshot();assert(!strcmp(string_value(j,"wifiDhcpState"),"unknown"));cJSON_Delete(j);pass("DHCP API failure remains unknown despite output value");
    dhcp_result=0;dhcp_state=(esp_netif_dhcp_status_t)99;j=snapshot();assert(!strcmp(string_value(j,"wifiDhcpState"),"unknown"));cJSON_Delete(j);pass("unexpected DHCP enum remains unknown");
    dhcp_state=ESP_NETIF_DHCP_STARTED;ap_result=0;up=true;ip=0;cb_wifi_ready=false;
    j=snapshot();assert(truth(j,"wifiAssociated")&&truth(j,"wifiInterfaceUp")&&!strcmp(string_value(j,"wifiDhcpState"),"started")&&!strcmp(string_value(j,"wifiNetifIp"),"")&&!strcmp(string_value(j,"wifiIp"),""));cJSON_Delete(j);pass("started DHCP with association but no lease does not claim IP connectivity");
    int before_connect=connect_calls,before_ip=ip_reads,before_dhcp=dhcp_reads;
    j=snapshot();assert(connect_calls==before_connect&&!cb_wifi_ready&&ip_reads==before_ip+1&&dhcp_reads==before_dhcp+1);cJSON_Delete(j);pass("snapshot is read only and uses one raw IP read");
    cb_wifi_ready=true;ip=1;cb_wifi_diagnostics_interface(NULL);
    j=snapshot();assert(!truth(j,"wifiInterfaceUp")&&!strcmp(string_value(j,"wifiDhcpState"),"unknown")&&!strcmp(string_value(j,"wifiNetifIp"),"")&&!strcmp(string_value(j,"wifiIp"),""));assert(cb_wifi_ready&&connect_calls==before_connect&&ip_reads==before_ip+1&&dhcp_reads==before_dhcp+1);cJSON_Delete(j);pass("missing interface never fabricates data or mutates prior GOT_IP state");
    return 0;
}
