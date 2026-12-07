#include "network_clock.h"
#include "app.h"
#include "peripherals.h"
#include "power_control.h"
#include "esp_netif_sntp.h"
#include <time.h>
#include <sys/time.h>
/* A single SNTP slot works with the existing SDK configuration. Failed DNS or
 * UDP never blocks the network/recording worker; rotate only after a deadline. */
static const char *servers[]={"time.cloudflare.com","ntp.aliyun.com","pool.ntp.org"};
static bool started,attempted,was_online;
static unsigned server_index;
static uint64_t attempt_at;
static atomic_bool synchronized;
static bool valid_time(time_t seconds){return seconds>=1577836800&&seconds<4102444800LL;}
static void received(struct timeval *tv){if(tv&&valid_time(tv->tv_sec))atomic_store(&synchronized,true);}
bool cb_network_clock_ready(void){return atomic_load(&synchronized)&&valid_time(time(NULL));}
void cb_network_clock_tick(void){
 if(!cb_wifi_ready){was_online=false;return;}
 if(cb_reconfiguring||cb_power_shutting_down())return;
 uint64_t now=cb_now();
 bool reconnect=!was_online;was_online=true;
 if(started&&reconnect){(void)esp_netif_sntp_start();attempt_at=now;}
 if(!cb_network_clock_ready()&&(!attempted||now-attempt_at>=10000)){
  if(started){esp_netif_sntp_deinit();started=false;}
  if(attempted)server_index=(server_index+1)%(sizeof(servers)/sizeof(servers[0]));
  attempted=true;attempt_at=now;
  esp_sntp_config_t config=ESP_NETIF_SNTP_DEFAULT_CONFIG(servers[server_index]);config.sync_cb=received;
  started=esp_netif_sntp_init(&config)==ESP_OK;
 }
 if(cb_network_clock_ready()){
  struct timeval value;if(gettimeofday(&value,NULL)!=0||!valid_time(value.tv_sec))return;
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  bool update=!cb_time_known||now<cb_sync_ms||now-cb_sync_ms>=60000;
  int offset=cb_utc_offset_minutes;bool known=cb_utc_offset_known;
  xSemaphoreGive(cb_lock);
  if(update)cb_clock_sync_source((uint64_t)value.tv_sec*1000+(uint64_t)value.tv_usec/1000,offset,known,"sntp");
 }
}
