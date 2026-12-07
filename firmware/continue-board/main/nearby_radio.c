/* Temporary RAM-only radio lease. Every exit restores the original STA lifecycle. */
#include "nearby_radio.h"
#include "nearby.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "network_status.h"
#include <string.h>
static bool leased;
static esp_netif_t *temporary_ap,*temporary_sta;static bool wifi_created,original_running,radio_modified;
static wifi_mode_t original_mode;static wifi_config_t original_sta;static wifi_ps_type_t original_ps;
static uint8_t original_channel;static wifi_second_chan_t original_secondary;
static bool phone_mode,phone_driver_live,phone_snapshot,phone_deinitialized;
static esp_netif_t *create_interface(bool ap){
 esp_netif_config_t config=ap?(esp_netif_config_t)ESP_NETIF_DEFAULT_WIFI_AP():(esp_netif_config_t)ESP_NETIF_DEFAULT_WIFI_STA();
 esp_netif_t *netif=esp_netif_new(&config);if(!netif)return NULL;
 esp_err_t result=ap?esp_netif_attach_wifi_ap(netif):esp_netif_attach_wifi_station(netif);
 if(result==ESP_OK)result=ap?esp_wifi_set_default_wifi_ap_handlers():esp_wifi_set_default_wifi_sta_handlers();
 if(result!=ESP_OK){esp_netif_destroy_default_wifi(netif);return NULL;}return netif;
}
bool cb_nearby_radio_begin(void){
 if(leased)return false;
 wifi_created=false;radio_modified=false;original_channel=0;original_ps=WIFI_PS_NONE;
 if(!cb_network_nearby_acquire(3000))return false;
 leased=true;original_running=cb_network_nearby_radio_running();
 esp_err_t r=esp_wifi_get_mode(&original_mode);wifi_created=r==ESP_ERR_WIFI_NOT_INIT;
 if(wifi_created){
  r=esp_netif_init();if(r!=ESP_OK&&r!=ESP_ERR_INVALID_STATE)return false;
  r=esp_event_loop_create_default();if(r!=ESP_OK&&r!=ESP_ERR_INVALID_STATE)return false;
  if(!esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")){temporary_sta=create_interface(false);if(!temporary_sta)return false;}
  wifi_init_config_t config=WIFI_INIT_CONFIG_DEFAULT();if(esp_wifi_init(&config)!=ESP_OK)return false;original_mode=WIFI_MODE_NULL;
 }else if(r!=ESP_OK||original_mode!=WIFI_MODE_STA)return false;
 else{if(esp_wifi_get_config(WIFI_IF_STA,&original_sta)!=ESP_OK)return false;if(esp_wifi_get_ps(&original_ps)!=ESP_OK)return false;(void)esp_wifi_get_channel(&original_channel,&original_secondary);}
 radio_modified=true;
 (void)esp_wifi_stop();
 if(esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK||esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK||esp_wifi_start()!=ESP_OK||esp_wifi_set_ps(WIFI_PS_NONE)!=ESP_OK||esp_wifi_set_channel(CB_NEARBY_RADIO_CHANNEL,WIFI_SECOND_CHAN_NONE)!=ESP_OK)return false;
 return true;
}
bool cb_nearby_radio_begin_ble_only(bool *acquired){
 *acquired=false;
 if(leased)return false;
 wifi_created=radio_modified=phone_driver_live=phone_snapshot=phone_deinitialized=false;
 original_channel=0;original_ps=WIFI_PS_NONE;
 if(!cb_network_nearby_acquire(3000))return false;
 leased=phone_mode=true;original_running=cb_network_nearby_radio_running();
 *acquired=true;
 esp_err_t result=esp_wifi_get_mode(&original_mode);wifi_created=result==ESP_ERR_WIFI_NOT_INIT;
 if(wifi_created)original_mode=WIFI_MODE_NULL;
 else{
  if(result!=ESP_OK||original_mode!=WIFI_MODE_STA||esp_wifi_get_config(WIFI_IF_STA,&original_sta)!=ESP_OK||esp_wifi_get_ps(&original_ps)!=ESP_OK)return false;
  (void)esp_wifi_get_channel(&original_channel,&original_secondary);
 }
 phone_snapshot=true;
 result=esp_netif_init();if(result!=ESP_OK&&result!=ESP_ERR_INVALID_STATE)return false;
 result=esp_event_loop_create_default();if(result!=ESP_OK&&result!=ESP_ERR_INVALID_STATE)return false;
 if(!wifi_created){
  result=esp_wifi_stop();if(result!=ESP_OK&&result!=ESP_ERR_WIFI_NOT_STARTED)return false;
  radio_modified=true;if(esp_wifi_deinit()!=ESP_OK)return false;phone_deinitialized=true;
 }
 cb_network_state_disconnect(-1);
 /* No STA interface/driver allocation or AP connection before BLE and QR. */
 return true;
}
bool cb_nearby_radio_begin_phone(void){
 bool acquired;
 return cb_nearby_radio_begin_ble_only(&acquired);
}
static bool phone_wifi_ready(void){
 if(!phone_mode||phone_driver_live)return true;
 if(!esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")){temporary_sta=create_interface(false);if(!temporary_sta)return false;}
 wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
 init.static_rx_buf_num=4;init.dynamic_rx_buf_num=8;init.tx_buf_type=1;init.dynamic_tx_buf_num=8;
 init.ampdu_rx_enable=0;init.ampdu_tx_enable=0;init.rx_ba_win=0;
 if(esp_wifi_init(&init)!=ESP_OK)return false;
 phone_driver_live=true;return true;
}
static bool phone_radio_end(bool resume){
 bool ok=true;
 if(phone_driver_live){esp_err_t r=esp_wifi_stop();ok=r==ESP_OK||r==ESP_ERR_WIFI_NOT_STARTED;ok=esp_wifi_deinit()==ESP_OK&&ok;}
 if(temporary_sta){esp_netif_destroy_default_wifi(temporary_sta);temporary_sta=NULL;}
 if(phone_snapshot&&!wifi_created&&(radio_modified||phone_deinitialized)){
  bool driver=true;
  if(phone_deinitialized){wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();driver=esp_wifi_init(&init)==ESP_OK;ok=driver&&ok;}
  if(driver){
   ok=esp_wifi_set_storage(WIFI_STORAGE_RAM)==ESP_OK&&ok;
   ok=esp_wifi_set_mode(original_mode)==ESP_OK&&ok;
   ok=esp_wifi_set_config(WIFI_IF_STA,&original_sta)==ESP_OK&&ok;
   ok=esp_wifi_set_ps(original_ps)==ESP_OK&&ok;
   if(original_running&&resume){
    bool running=esp_wifi_start()==ESP_OK;ok=running&&ok;
    if(running){if(original_channel)ok=esp_wifi_set_channel(original_channel,original_secondary)==ESP_OK&&ok;ok=esp_wifi_connect()==ESP_OK&&ok;}
   }
  }
 }
 cb_network_nearby_release();leased=false;
 memset(&original_sta,0,sizeof(original_sta));wifi_created=radio_modified=phone_mode=phone_driver_live=phone_snapshot=phone_deinitialized=false;
 return ok;
}
bool cb_nearby_radio_end(bool resume){
 if(leased&&phone_mode)return phone_radio_end(resume);
 bool ok=true;
 if(leased){
  if(radio_modified){esp_err_t result=esp_wifi_stop();ok=result==ESP_OK||result==ESP_ERR_WIFI_NOT_STARTED;}
  if(temporary_ap){esp_netif_destroy_default_wifi(temporary_ap);temporary_ap=NULL;}
  if(wifi_created){
   esp_err_t result=esp_wifi_deinit();ok=ok&&(result==ESP_OK||result==ESP_ERR_WIFI_NOT_INIT);
   if(temporary_sta){esp_netif_destroy_default_wifi(temporary_sta);temporary_sta=NULL;}
  }else if(radio_modified){
   ok=esp_wifi_set_mode(original_mode)==ESP_OK&&ok;
   ok=esp_wifi_set_config(WIFI_IF_STA,&original_sta)==ESP_OK&&ok;
   ok=esp_wifi_set_ps(original_ps)==ESP_OK&&ok;
   if(original_running&&resume){
    ok=esp_wifi_start()==ESP_OK&&ok;
    if(original_channel)ok=esp_wifi_set_channel(original_channel,original_secondary)==ESP_OK&&ok;
    ok=esp_wifi_connect()==ESP_OK&&ok;
   }
  }
  cb_network_nearby_release();leased=false;
 }
 memset(&original_sta,0,sizeof(original_sta));wifi_created=false;radio_modified=false;return ok;
}
bool cb_nearby_radio_bulk(bool sending,const char *ssid,const char *psk){
 (void)esp_wifi_stop();
 if(sending){
  temporary_ap=create_interface(true);if(!temporary_ap)return false;
  esp_netif_ip_info_t ip={0};esp_netif_str_to_ip4("192.168.4.1",&ip.ip);esp_netif_str_to_ip4("192.168.4.1",&ip.gw);esp_netif_str_to_ip4("255.255.255.0",&ip.netmask);(void)esp_netif_dhcps_stop(temporary_ap);if(esp_netif_set_ip_info(temporary_ap,&ip)!=ESP_OK)return false;(void)esp_netif_dhcps_start(temporary_ap);
  wifi_config_t ap={0};memcpy(ap.ap.ssid,ssid,strlen(ssid));ap.ap.ssid_len=(uint8_t)strlen(ssid);memcpy(ap.ap.password,psk,64);ap.ap.channel=CB_NEARBY_RADIO_CHANNEL;ap.ap.authmode=WIFI_AUTH_WPA2_PSK;ap.ap.max_connection=1;
  return esp_wifi_set_mode(WIFI_MODE_APSTA)==ESP_OK&&esp_wifi_set_config(WIFI_IF_AP,&ap)==ESP_OK&&esp_wifi_start()==ESP_OK;
 }
 wifi_config_t sta={0};memcpy(sta.sta.ssid,ssid,strlen(ssid));memcpy(sta.sta.password,psk,64);sta.sta.channel=CB_NEARBY_RADIO_CHANNEL;sta.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
 return esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK&&esp_wifi_set_config(WIFI_IF_STA,&sta)==ESP_OK&&esp_wifi_start()==ESP_OK&&esp_wifi_connect()==ESP_OK;
}
bool cb_nearby_radio_scan_ready(void){
 if(!leased||!phone_wifi_ready())return false;
 (void)esp_wifi_stop();
 return esp_wifi_set_storage(WIFI_STORAGE_RAM)==ESP_OK&&esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK&&
   esp_wifi_start()==ESP_OK&&esp_wifi_set_ps(WIFI_PS_NONE)==ESP_OK;
}
bool cb_nearby_radio_trial(const char *ssid,const char *password){
 if(!leased||!ssid||!password||!ssid[0]||strlen(ssid)>32||strlen(password)>64)return false;
 if(!phone_wifi_ready())return false;
 esp_err_t stopped=esp_wifi_stop();if(stopped!=ESP_OK&&stopped!=ESP_ERR_WIFI_NOT_STARTED)return false;
 /* A lease from the old AP must never be accepted as the trial's new IP. */
 esp_netif_t *station=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");esp_netif_ip_info_t empty={0};
 if(!station)return false;
 esp_err_t dhcp=esp_netif_dhcpc_stop(station);
 if(dhcp!=ESP_OK&&dhcp!=ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)return false;
 if(esp_netif_set_ip_info(station,&empty)!=ESP_OK)return false;
 wifi_config_t next={0};memcpy(next.sta.ssid,ssid,strlen(ssid));memcpy(next.sta.password,password,strlen(password));
 bool ok=esp_wifi_set_storage(WIFI_STORAGE_RAM)==ESP_OK&&esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK&&
   esp_wifi_set_config(WIFI_IF_STA,&next)==ESP_OK&&esp_wifi_start()==ESP_OK&&esp_wifi_set_ps(WIFI_PS_NONE)==ESP_OK;
 memset(&next,0,sizeof(next));
 if(!ok)return false;
 dhcp=esp_netif_dhcpc_start(station);
 return (dhcp==ESP_OK||dhcp==ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)&&esp_wifi_connect()==ESP_OK;
}
bool cb_nearby_radio_trial_restore(void){
 if(!leased)return false;
 if(phone_mode){
  if(!phone_driver_live)return true;
  esp_err_t stopped=esp_wifi_stop();wifi_config_t empty={0};
  bool ok=stopped==ESP_OK||stopped==ESP_ERR_WIFI_NOT_STARTED;
  return esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK&&esp_wifi_set_config(WIFI_IF_STA,&empty)==ESP_OK&&esp_wifi_set_ps(WIFI_PS_NONE)==ESP_OK&&ok;
 }
 esp_err_t result=esp_wifi_stop();bool ok=result==ESP_OK||result==ESP_ERR_WIFI_NOT_STARTED;
 wifi_config_t empty={0};
 ok=esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK&&ok;
 ok=esp_wifi_set_config(WIFI_IF_STA,wifi_created?&empty:&original_sta)==ESP_OK&&ok;
 ok=esp_wifi_set_ps(wifi_created?WIFI_PS_NONE:original_ps)==ESP_OK&&ok;
 if(original_running){ok=esp_wifi_start()==ESP_OK&&ok;ok=esp_wifi_connect()==ESP_OK&&ok;}
 return ok;
}
