/* Real RAM-only radio adapter with driver lifecycle/failure injection; RF itself is not emulated. */
#include "app.h"
#include "nearby_radio.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "../main/nearby_radio.c"
static bool initialized,started,owner_running,owner_lease,original_netif,lease_allowed=true;
static wifi_mode_t mode;static wifi_config_t sta_config;static wifi_ps_type_t ps;static uint8_t channel;
static esp_netif_t sta={0},ap={1};static bool sta_live,ap_live;static int calls,fail_at,connections,releases;
static esp_netif_ip_info_t current_ip;
static unsigned initializations,deinitializations,phone_initializations;
void cb_network_state_disconnect(int reason){assert(reason==-1);}
static bool pass(void){calls++;return calls!=fail_at;}
bool cb_network_nearby_acquire(uint32_t timeout){assert(timeout<=3000);if(!lease_allowed)return false;assert(!owner_lease);owner_lease=true;return true;}
void cb_network_nearby_release(void){assert(owner_lease);owner_lease=false;releases++;}
bool cb_network_nearby_radio_running(void){return owner_running;}
int esp_wifi_init(const wifi_init_config_t *cfg){assert(!initialized);if(!pass())return ESP_FAIL;initializations++;if(cfg->static_rx_buf_num){assert(cfg->static_rx_buf_num==4&&cfg->dynamic_rx_buf_num==8&&cfg->tx_buf_type==1&&cfg->dynamic_tx_buf_num==8&&!cfg->ampdu_rx_enable&&!cfg->ampdu_tx_enable&&!cfg->rx_ba_win);phone_initializations++;}initialized=true;return ESP_OK;}
int esp_wifi_deinit(void){if(!initialized)return ESP_ERR_WIFI_NOT_INIT;if(!pass())return ESP_FAIL;deinitializations++;initialized=false;started=false;return ESP_OK;}
int esp_wifi_get_mode(wifi_mode_t *out){if(!initialized)return ESP_ERR_WIFI_NOT_INIT;if(!pass())return ESP_FAIL;*out=mode;return ESP_OK;}
int esp_wifi_get_config(int iface,wifi_config_t *out){assert(iface==WIFI_IF_STA);if(!pass())return ESP_FAIL;*out=sta_config;return ESP_OK;}
int esp_wifi_get_ps(wifi_ps_type_t *out){if(!pass())return ESP_FAIL;*out=ps;return ESP_OK;}
int esp_wifi_get_channel(uint8_t *out,wifi_second_chan_t *second){*out=channel;*second=WIFI_SECOND_CHAN_NONE;return ESP_OK;}
int esp_wifi_set_mode(wifi_mode_t value){if(!pass())return ESP_FAIL;mode=value;return ESP_OK;}
int esp_wifi_set_config(int iface,const wifi_config_t *value){if(!pass())return ESP_FAIL;if(iface==WIFI_IF_STA)sta_config=*value;else{assert(value->ap.authmode==WIFI_AUTH_WPA2_PSK&&value->ap.max_connection==1);for(unsigned i=0;i<64;i++)assert(value->ap.password[i]=='a');}return ESP_OK;}
int esp_wifi_set_ps(wifi_ps_type_t value){if(!pass())return ESP_FAIL;ps=value;return ESP_OK;}
int esp_wifi_set_channel(uint8_t value,wifi_second_chan_t second){(void)second;if(!pass())return ESP_FAIL;channel=value;return ESP_OK;}
int esp_wifi_set_storage(int storage){assert(storage==WIFI_STORAGE_RAM);return pass()?ESP_OK:ESP_FAIL;}
int esp_wifi_start(void){if(!pass())return ESP_FAIL;assert(initialized);started=true;return ESP_OK;}
int esp_wifi_stop(void){if(!started)return ESP_ERR_WIFI_NOT_STARTED;started=false;return ESP_OK;}
int esp_wifi_connect(void){if(!pass())return ESP_FAIL;assert(started);connections++;return ESP_OK;}
int esp_netif_init(void){return pass()?ESP_OK:ESP_FAIL;}
int esp_event_loop_create_default(void){return pass()?ESP_OK:ESP_FAIL;}
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key){assert(!strcmp(key,"WIFI_STA_DEF"));return sta_live?&sta:NULL;}
esp_netif_t *esp_netif_new(const esp_netif_config_t *config){if(!pass())return NULL;if(config->ap){assert(!ap_live);ap_live=true;return &ap;}assert(!sta_live);sta_live=true;return &sta;}
int esp_netif_attach_wifi_ap(esp_netif_t *n){assert(n==&ap);return pass()?ESP_OK:ESP_FAIL;}
int esp_netif_attach_wifi_station(esp_netif_t *n){assert(n==&sta);return pass()?ESP_OK:ESP_FAIL;}
int esp_wifi_set_default_wifi_ap_handlers(void){return pass()?ESP_OK:ESP_FAIL;}
int esp_wifi_set_default_wifi_sta_handlers(void){return pass()?ESP_OK:ESP_FAIL;}
void esp_netif_destroy_default_wifi(void *n){if(n==&sta){assert(!original_netif);sta_live=false;}else{assert(n==&ap);ap_live=false;}}
int esp_netif_dhcps_stop(esp_netif_t *n){assert(n==&ap);return ESP_OK;}
int esp_netif_dhcps_start(esp_netif_t *n){assert(n==&ap);return ESP_OK;}
int esp_netif_set_ip_info(esp_netif_t *n,const esp_netif_ip_info_t *ip){assert(n==&ap||n==&sta);if(!pass())return ESP_FAIL;if(n==&sta)current_ip=*ip;return ESP_OK;}
int esp_netif_dhcpc_stop(esp_netif_t *n){assert(n==&sta);return pass()?ESP_OK:ESP_FAIL;}
int esp_netif_dhcpc_start(esp_netif_t *n){assert(n==&sta);return pass()?ESP_OK:ESP_FAIL;}
int esp_netif_str_to_ip4(const char *text,esp_ip4_addr_t *out){assert(text);memset(out,0,sizeof(*out));return ESP_OK;}
static void reset(bool configured,bool awake,int fail){assert(!owner_lease&&!ap_live&&!temporary_ap&&!temporary_sta);initialized=configured;started=awake;owner_running=awake;original_netif=configured;sta_live=configured;mode=configured?WIFI_MODE_STA:WIFI_MODE_NULL;memset(&sta_config,0,sizeof(sta_config));strcpy((char *)sta_config.sta.ssid,"Original-network");strcpy((char *)sta_config.sta.password,"private-original-key");ps=WIFI_PS_MIN_MODEM;channel=11;calls=0;fail_at=fail;connections=0;releases=0;initializations=deinitializations=phone_initializations=0;}
static void phone_lifecycle(void){
 for(unsigned configured=0;configured<2;configured++)for(unsigned awake=0;awake<=configured;awake++)for(unsigned action=0;action<3;action++){
  reset(configured,awake,0);assert(cb_nearby_radio_begin_phone());
  assert(owner_lease&&!initialized&&!started&&!connections&&!initializations&&deinitializations==configured);
  assert(sta_live==(bool)configured&&!temporary_sta);
  if(action==1){assert(cb_nearby_radio_scan_ready()&&started&&phone_initializations==1&&!connections);assert(cb_nearby_radio_scan_ready()&&phone_initializations==1&&!connections);}
  if(action==2){current_ip.ip.addr=321;assert(cb_nearby_radio_trial("Phone-candidate","candidate-password"));assert(phone_initializations==1&&started&&connections==1&&!current_ip.ip.addr);assert(cb_nearby_radio_trial_restore()&&!started&&connections==1);}
  assert(cb_nearby_radio_end(true)&&!owner_lease&&!temporary_sta&&releases==1);
  assert(initialized==(bool)configured&&started==(bool)awake&&sta_live==(bool)configured);
  if(configured)assert(!strcmp((char *)sta_config.sta.ssid,"Original-network")&&!strcmp((char *)sta_config.sta.password,"private-original-key")&&ps==WIFI_PS_MIN_MODEM);
 }
 puts("PASS phone offline lifecycle: no Wi-Fi driver or connection before BLE/QR; bounded lazy scan/direct trial; active/suspended/unconfigured restoration; no original AP reconnect during modal retry");
 for(unsigned configured=0;configured<2;configured++)for(int fault=1;fault<28;fault++){
  reset(configured,configured,fault);bool ok=cb_nearby_radio_begin_phone();if(ok)ok=cb_nearby_radio_scan_ready();if(ok)ok=cb_nearby_radio_trial("Phone-candidate","candidate-password");(void)ok;
  fail_at=0;assert(cb_nearby_radio_end(true));
  assert(!owner_lease&&!temporary_sta&&initialized==(bool)configured&&started==(bool)configured&&sta_live==(bool)configured);
  if(configured)assert(!strcmp((char *)sta_config.sta.ssid,"Original-network"));
 }
 reset(true,true,0);assert(cb_nearby_radio_begin_phone());assert(cb_nearby_radio_end(false)&&initialized&&!started&&!connections);
 reset(true,true,0);assert(cb_nearby_radio_begin_phone());fail_at=calls+1;assert(!cb_nearby_radio_end(true)&&!owner_lease&&releases==1);fail_at=0;
 reset(false,false,0);lease_allowed=false;assert(!cb_nearby_radio_begin_phone()&&cb_nearby_radio_end(true)&&!releases);lease_allowed=true;
 puts("PASS phone failure matrix: every injected setup/scan/trial failure restores original state; restore failure surfaced; lease refusal touches no driver");
}
int main(void){
 const char *psk="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
 for(unsigned configured=0;configured<2;configured++)for(unsigned awake=0;awake<=configured;awake++)for(unsigned sending=0;sending<2;sending++){
  reset(configured,awake,0);assert(cb_nearby_radio_begin());assert(cb_nearby_radio_bulk(sending,"Continue-Share-123456",psk));assert(cb_nearby_radio_end(true));
  assert(!owner_lease&&!ap_live&&releases==1&&initialized==(bool)configured&&started==(bool)awake&&sta_live==(bool)configured);
  if(configured){assert(mode==WIFI_MODE_STA&&!strcmp((char *)sta_config.sta.ssid,"Original-network")&&!strcmp((char *)sta_config.sta.password,"private-original-key")&&ps==WIFI_PS_MIN_MODEM);}
 }
 puts("PASS sender/receiver preserve active STA, suspended STA, and completely unconfigured radio; never write NVS");
 for(unsigned configured=0;configured<2;configured++)for(int fault=1;fault<24;fault++){
  reset(configured,configured,fault);bool ok=cb_nearby_radio_begin();if(ok)ok=cb_nearby_radio_bulk(true,"Continue-Share-123456",psk);(void)ok;
  /* Stop fault injection for cleanup: every failed setup stage must be recoverable. */
  fail_at=0;assert(cb_nearby_radio_end(true));assert(!owner_lease&&!ap_live&&releases==1&&initialized==(bool)configured&&started==(bool)configured&&sta_live==(bool)configured);
  if(configured)assert(!strcmp((char *)sta_config.sta.ssid,"Original-network"));
 }
 reset(true,true,0);assert(cb_nearby_radio_begin());fail_at=calls+1;assert(!cb_nearby_radio_end(true));assert(!owner_lease&&releases==1);fail_at=0;
 reset(true,true,0);lease_allowed=false;assert(!cb_nearby_radio_begin());assert(cb_nearby_radio_end(true)&&releases==0);lease_allowed=true;
 reset(true,true,0);assert(cb_nearby_radio_begin());assert(cb_nearby_radio_end(false)&&!started&&!owner_lease);
 reset(true,true,0);assert(cb_nearby_radio_begin());current_ip.ip.addr=123;
 assert(cb_nearby_radio_trial("Temporary-AP","temporary-password")&&current_ip.ip.addr==0&&owner_lease);
 assert(!strcmp((char *)sta_config.sta.ssid,"Temporary-AP"));assert(cb_nearby_radio_trial_restore());
 assert(owner_lease&&started&&!strcmp((char *)sta_config.sta.ssid,"Original-network"));
 assert(cb_nearby_radio_scan_ready());assert(cb_nearby_radio_end(true)&&!owner_lease);
 puts("PASS lease admission, setup failures and cancellation cleanup restore lifecycle; restoration failure is surfaced and barrier released");phone_lifecycle();return 0;
}
