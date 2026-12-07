#include "app.h"
#include "wifi_diagnostics.h"
#include "esp_wifi.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
SemaphoreHandle_t cb_lock;
atomic_bool cb_wifi_ready;
static esp_netif_t netif={1};
int esp_wifi_get_ps(wifi_ps_type_t *out){*out=WIFI_PS_NONE;return 0;}
static bool associated=true,up=true;
static uint32_t ip;
static int ip_result,stop_result,start_result,disconnect_result,connect_result;
static unsigned ap_calls,stop_calls,start_calls,disconnect_calls,connect_calls;
static void pass(const char *name){printf("PASS wifi-recovery: %s\n",name);}
int esp_wifi_sta_get_ap_info(wifi_ap_record_t *out){ap_calls++;memset(out,0,sizeof(*out));return associated?ESP_OK:-1;}
int esp_wifi_connect(void){connect_calls++;return connect_result;}
int esp_wifi_disconnect(void){disconnect_calls++;return disconnect_result;}
bool esp_netif_is_netif_up(esp_netif_t *p){assert(p==&netif);return up;}
int esp_netif_get_ip_info(esp_netif_t *p,esp_netif_ip_info_t *out){assert(p==&netif);out->ip.addr=ip;return ip_result;}
int esp_netif_dhcpc_get_status(esp_netif_t *p,esp_netif_dhcp_status_t *out){assert(p==&netif);*out=ESP_NETIF_DHCP_STARTED;return 0;}
int esp_netif_dhcpc_stop(esp_netif_t *p){assert(p==&netif);stop_calls++;return stop_result;}
int esp_netif_dhcpc_start(esp_netif_t *p){assert(p==&netif);start_calls++;return start_result;}
char *esp_ip4addr_ntoa(const esp_ip4_addr_t *address,char *out,int cap){(void)address;snprintf(out,cap,"192.168.137.2");return out;}
static int metric(const char *key){
    cJSON *j=cJSON_CreateObject();cb_wifi_usb_status(j);
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,key);assert(cJSON_IsNumber(v));
    int result=v->valueint;cJSON_Delete(j);return result;
}
static void fresh(void){
    cb_wifi_diagnostics_interface(NULL);cb_wifi_diagnostics_interface(&netif);
    associated=true;up=true;ip=0;cb_wifi_ready=false;
    ip_result=stop_result=start_result=disconnect_result=connect_result=0;
}
static void two_restarts(void){
    cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(30000,true);cb_wifi_recover_dhcp(60000,true);
}
int main(void){
    assert(metric("wifiDhcpRecoveryAttempts")==0&&metric("wifiLastDhcpRecoveryError")==-1);
    assert(metric("wifiRadioRecoveryAttempts")==0&&metric("wifiLastRadioRecoveryError")==-1);
    pass("unattempted recovery is distinct from an API success");
    unsigned ap_before=ap_calls;
    assert(!cb_wifi_recover_dhcp(0,true));assert(!cb_wifi_recover_dhcp(100000,true));
    assert(ap_calls==ap_before&&!stop_calls&&!disconnect_calls);pass("missing interface never mutates SDK state");
    fresh();associated=false;cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(100000,true);
    assert(!stop_calls&&!disconnect_calls&&!connect_calls);pass("unassociated station is left to existing connect retry");
    fresh();up=false;cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(100000,true);
    assert(!stop_calls&&!disconnect_calls);pass("down interface does not restart DHCP");
    fresh();cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(29999,true);
    assert(!stop_calls&&!start_calls);assert(!cb_wifi_recover_dhcp(30000,true));
    assert(stop_calls==1&&start_calls==1&&!cb_wifi_ready&&metric("wifiDhcpRecoveryAttempts")==1&&metric("wifiLastDhcpRecoveryError")==0);
    pass("first full 30-second window restarts DHCP without fabricating a lease");
    cb_wifi_recover_dhcp(30000,true);cb_wifi_recover_dhcp(59999,true);
    assert(stop_calls==1&&!disconnect_calls);cb_wifi_recover_dhcp(60000,true);
    assert(stop_calls==2&&start_calls==2&&!disconnect_calls);pass("each DHCP attempt is at least 30 seconds apart");
    assert(cb_wifi_recover_dhcp(90000,true));
    assert(!cb_wifi_recover_dhcp(90000,true));
    assert(stop_calls==2&&disconnect_calls==1&&connect_calls==1&&!cb_wifi_ready);
    assert(metric("wifiRadioRecoveryAttempts")==1&&metric("wifiLastRadioRecoveryError")==0);
    pass("two failed DHCP windows permit one actual radio reconnect");
    associated=false;cb_wifi_recover_dhcp(91000,true);associated=true;cb_wifi_recover_dhcp(92000,true);
    cb_wifi_recover_dhcp(122000,true);cb_wifi_recover_dhcp(152000,true);cb_wifi_recover_dhcp(182000,true);
    assert(disconnect_calls==1&&connect_calls==1&&stop_calls==5);
    pass("own disconnect and reassociation do not rearm the radio recovery allowance");
    cb_wifi_ready=true;ip=1;unsigned stopped=stop_calls,radio=disconnect_calls;
    cb_wifi_recover_dhcp(200000,true);cb_wifi_recover_dhcp(400000,true);
    assert(stop_calls==stopped&&disconnect_calls==radio);pass("verified live IPv4 stops all recovery and resets its episode");
    cb_wifi_ready=false;ip=0;cb_wifi_recover_dhcp(500000,true);cb_wifi_recover_dhcp(530000,true);
    cb_wifi_recover_dhcp(560000,true);cb_wifi_recover_dhcp(590000,true);
    assert(stop_calls==stopped+2&&disconnect_calls==radio+1);pass("a later real lease-loss episode may recover once again");
    fresh();stopped=stop_calls;cb_wifi_recover_dhcp(0,true);ap_before=ap_calls;
    cb_wifi_recover_dhcp(30000,false);assert(ap_calls==ap_before&&stop_calls==stopped);
    cb_wifi_recover_dhcp(100000,true);cb_wifi_recover_dhcp(129999,true);assert(stop_calls==stopped);
    cb_wifi_recover_dhcp(130000,true);assert(stop_calls==stopped+1);
    pass("REC display provisioning or shutdown gate pauses and restarts the observation delay");
    fresh();ip=1;cb_wifi_ready=false;stopped=stop_calls;cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(30000,true);
    assert(stop_calls==stopped+1&&!cb_wifi_ready);pass("cached IP without GOT_IP does not count as recovery success");
    fresh();ip=1;ip_result=-1;cb_wifi_ready=true;stopped=stop_calls;cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(30000,true);
    assert(stop_calls==stopped+1);pass("IP read failure cannot reset the recovery episode");
    fresh();stop_result=0x5002;stopped=stop_calls;unsigned started=start_calls;
    cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(30000,true);
    assert(stop_calls==stopped+1&&start_calls==started&&metric("wifiLastDhcpRecoveryError")==0x5002);
    pass("stop failure records its actual error and does not start an uncertain DHCP client");
    fresh();stop_result=ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED;start_result=0x5006;started=start_calls;
    cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(30000,true);
    assert(start_calls==started+1&&metric("wifiLastDhcpRecoveryError")==0x5006);
    pass("already-stopped client may start and reports the actual start failure");
    fresh();stop_result=ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED;started=start_calls;
    cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(30000,true);
    assert(start_calls==started+1&&metric("wifiLastDhcpRecoveryError")==0&&!cb_wifi_ready);
    pass("successful restart after already-stopped still waits for real GOT_IP");
    fresh();two_restarts();disconnect_result=0x300a;unsigned connected=connect_calls;radio=disconnect_calls;
    assert(cb_wifi_recover_dhcp(90000,true));
    assert(disconnect_calls==radio+1&&connect_calls==connected&&metric("wifiLastRadioRecoveryError")==0x300a);
    cb_wifi_recover_dhcp(120000,true);cb_wifi_recover_dhcp(150000,true);cb_wifi_recover_dhcp(180000,true);
    assert(disconnect_calls==radio+1);pass("radio disconnect failure is bounded and never followed by a blind connect");
    fresh();two_restarts();connect_result=0x3002;connected=connect_calls;
    assert(cb_wifi_recover_dhcp(90000,true));
    assert(connect_calls==connected+1&&metric("wifiLastRadioRecoveryError")==0x3002&&metric("wifiLastConnectError")==0x3002);
    pass("radio reconnect failure preserves the real connect result");
    fresh();stopped=stop_calls;cb_wifi_recover_dhcp(0,true);cb_wifi_recover_dhcp(3600000,true);
    cb_wifi_recover_dhcp(3600000,true);assert(stop_calls==stopped+1);pass("late scheduling never replays missed attempts in a burst");
    fresh();stopped=stop_calls;cb_wifi_recover_dhcp(100000,true);cb_wifi_recover_dhcp(50000,true);
    cb_wifi_recover_dhcp(79999,true);assert(stop_calls==stopped);cb_wifi_recover_dhcp(80000,true);
    assert(stop_calls==stopped+1);pass("nonmonotonic test clock restarts delay instead of underflowing");
    assert(metric("wifiDhcpRecoveryAttempts")== (int)stop_calls);
    assert(metric("wifiRadioRecoveryAttempts")== (int)disconnect_calls);
    assert(metric("wifiConnectAttempts")== (int)connect_calls);
    pass("diagnostic counters equal actual calls including failures");
    return 0;
}
