#pragma once
#include <stdint.h>
typedef struct {int id;} esp_netif_t;
typedef struct {int ap;} esp_netif_config_t;
#define ESP_NETIF_DEFAULT_WIFI_AP() {.ap=1}
#define ESP_NETIF_DEFAULT_WIFI_STA() {.ap=0}
typedef struct {uint32_t addr;} esp_ip4_addr_t;
typedef struct {esp_ip4_addr_t ip,gw,netmask;} esp_netif_ip_info_t;
int esp_netif_init(void);
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *);
esp_netif_t *esp_netif_new(const esp_netif_config_t *);
int esp_netif_dhcps_stop(esp_netif_t *);
int esp_netif_dhcps_start(esp_netif_t *);
int esp_netif_set_ip_info(esp_netif_t *,const esp_netif_ip_info_t *);
int esp_netif_str_to_ip4(const char *,esp_ip4_addr_t *);
enum {ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED=101,ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED=102};
int esp_netif_dhcpc_stop(esp_netif_t *);
int esp_netif_dhcpc_start(esp_netif_t *);
int esp_netif_get_ip_info(esp_netif_t *,esp_netif_ip_info_t *);
typedef struct {esp_netif_t *esp_netif;esp_netif_ip_info_t ip_info;} ip_event_got_ip_t;
