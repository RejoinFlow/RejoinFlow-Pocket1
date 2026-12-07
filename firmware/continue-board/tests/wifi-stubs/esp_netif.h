#pragma once
#include <stdbool.h>
#include <stdint.h>
#define ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED 0x5005
typedef struct {int id;} esp_netif_t;
typedef struct {uint32_t addr;} esp_ip4_addr_t;
typedef struct {esp_ip4_addr_t ip;} esp_netif_ip_info_t;
typedef enum {ESP_NETIF_DHCP_INIT=0,ESP_NETIF_DHCP_STARTED,ESP_NETIF_DHCP_STOPPED,ESP_NETIF_DHCP_STATUS_MAX} esp_netif_dhcp_status_t;
bool esp_netif_is_netif_up(esp_netif_t *);
int esp_netif_get_ip_info(esp_netif_t *,esp_netif_ip_info_t *);
char *esp_ip4addr_ntoa(const esp_ip4_addr_t *,char *,int);
int esp_netif_dhcpc_get_status(esp_netif_t *,esp_netif_dhcp_status_t *);


int esp_netif_dhcpc_stop(esp_netif_t *);
int esp_netif_dhcpc_start(esp_netif_t *);
