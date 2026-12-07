#pragma once
#include <stdbool.h>
/* Original 1.0.0-1.0.2 NVS layout. Empty token means network-only. */
typedef struct { char ssid[33], password[65], host[16], token[33]; } cb_lan_config_t;
bool cb_lan_valid(const cb_lan_config_t *);
bool cb_lan_load(cb_lan_config_t *);
bool cb_lan_load_network(cb_lan_config_t *);
bool cb_network_reconfiguration_allowed(void);
bool cb_lan_wifi_fields(const cb_lan_config_t *,unsigned char ssid[32],unsigned char password[64]);
bool cb_lan_private_ip(const char *);
void cb_lan_owner(const char *,char [65]);
/* NULL: committed/read back, with REC/hardware/storage admission retained until
   reboot. Failure releases admission and returns a public non-secret code. */
const char *cb_reconfigure(const char *command,const char *json);
