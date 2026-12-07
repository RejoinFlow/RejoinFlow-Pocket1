#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef int esp_err_t;
enum {ESP_OK=0,ESP_FAIL=-1,ESP_ERR_INVALID_STATE=2,ESP_ERR_WIFI_NOT_INIT=3,ESP_ERR_WIFI_NOT_STARTED=4,WIFI_STORAGE_RAM=0,WIFI_IF_STA=0,WIFI_IF_AP=1,WIFI_AUTH_WPA2_PSK=3};
typedef enum {WIFI_MODE_NULL=0,WIFI_MODE_STA=1,WIFI_MODE_AP=2,WIFI_MODE_APSTA=3} wifi_mode_t;
typedef enum {WIFI_PS_NONE=0,WIFI_PS_MIN_MODEM=1} wifi_ps_type_t;
typedef enum {WIFI_SECOND_CHAN_NONE=0} wifi_second_chan_t;
typedef struct {int static_rx_buf_num,dynamic_rx_buf_num,tx_buf_type,dynamic_tx_buf_num,ampdu_rx_enable,ampdu_tx_enable,rx_ba_win;} wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() ((wifi_init_config_t){0})
typedef union {struct {uint8_t ssid[32],password[64];uint8_t channel;struct {int authmode;} threshold;} sta;struct {uint8_t ssid[32],password[64];uint8_t ssid_len,channel;int authmode,max_connection;} ap;} wifi_config_t;
int esp_wifi_init(const wifi_init_config_t *);
int esp_wifi_deinit(void);
int esp_wifi_get_mode(wifi_mode_t *);
int esp_wifi_get_config(int,wifi_config_t *);
int esp_wifi_get_ps(wifi_ps_type_t *);
int esp_wifi_get_channel(uint8_t *,wifi_second_chan_t *);
int esp_wifi_set_mode(wifi_mode_t);
int esp_wifi_set_config(int,const wifi_config_t *);
int esp_wifi_set_ps(wifi_ps_type_t);
int esp_wifi_set_channel(uint8_t,wifi_second_chan_t);
int esp_wifi_set_storage(int);
int esp_wifi_start(void);
int esp_wifi_stop(void);
int esp_wifi_connect(void);

typedef int wifi_auth_mode_t;
enum {WIFI_AUTH_OPEN=0,WIFI_AUTH_WPA_PSK=2,WIFI_AUTH_WPA_WPA2_PSK=4,WIFI_AUTH_WPA3_PSK=6,WIFI_AUTH_WPA2_WPA3_PSK=7,WIFI_SCAN_TYPE_ACTIVE=0};
typedef struct {unsigned status;} wifi_event_sta_scan_done_t;
typedef struct {bool show_hidden;int scan_type;struct {struct {unsigned min,max;} active;} scan_time;} wifi_scan_config_t;
typedef struct {uint8_t ssid[33],bssid[6];int8_t rssi;uint8_t primary;wifi_auth_mode_t authmode;} wifi_ap_record_t;
int esp_wifi_scan_start(const wifi_scan_config_t *,bool);
int esp_wifi_scan_stop(void);
int esp_wifi_clear_ap_list(void);
int esp_wifi_scan_get_ap_records(uint16_t *,wifi_ap_record_t *);
int esp_wifi_sta_get_ap_info(wifi_ap_record_t *);
typedef struct {uint8_t ssid[32],ssid_len,bssid[6];} wifi_event_sta_connected_t;
typedef struct {uint8_t reason;} wifi_event_sta_disconnected_t;
