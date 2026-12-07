#include <time.h>
#include <sys/time.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
static time_t system_seconds;
static time_t fake_time(time_t *out){if(out)*out=system_seconds;return system_seconds;}
static int fake_gettimeofday(struct timeval *out,void *zone){(void)zone;out->tv_sec=system_seconds;out->tv_usec=123000;return 0;}
#define time fake_time
#define gettimeofday fake_gettimeofday
#include "../main/network_clock.c"
#undef time
#undef gettimeofday
SemaphoreHandle_t cb_lock;
atomic_bool cb_wifi_ready,cb_reconfiguring,cb_record_active;
bool cb_time_known,cb_utc_offset_known;int cb_utc_offset_minutes;uint64_t cb_unix_ms,cb_sync_ms;
static uint64_t monotonic=1000;
static bool shutting,init_fail;
static unsigned initialized,restarted,disposed,synced;
static void (*callback)(struct timeval *);
static char server[80];
uint64_t cb_now(void){return monotonic;}
bool cb_power_shutting_down(void){return shutting;}
int esp_netif_sntp_init(const esp_sntp_config_t *c){initialized++;strcpy(server,c->server);callback=c->sync_cb;return init_fail?-1:0;}
int esp_netif_sntp_start(void){restarted++;return 0;}
void esp_netif_sntp_deinit(void){disposed++;}
void cb_clock_sync_source(uint64_t epoch,int offset,bool known,const char *source){assert(!strcmp(source,"sntp"));assert(offset==cb_utc_offset_minutes&&known==cb_utc_offset_known);synced++;cb_time_known=true;cb_unix_ms=epoch;cb_sync_ms=monotonic;}
int main(void){
 cb_network_clock_tick();assert(!initialized&&!cb_network_clock_ready());
 cb_wifi_ready=true;cb_network_clock_tick();assert(initialized==1&&!strcmp(server,"time.cloudflare.com"));
 for(int i=0;i<9;i++){monotonic+=1000;cb_network_clock_tick();}assert(initialized==1);
 monotonic=11000;cb_record_active=true;cb_network_clock_tick();assert(initialized==2);
 cb_record_active=false;cb_network_clock_tick();assert(initialized==2&&disposed==1&&!strcmp(server,"ntp.aliyun.com"));
 struct timeval bad={.tv_sec=1};callback(&bad);assert(!cb_network_clock_ready());
 monotonic+=30000;init_fail=true;cb_network_clock_tick();assert(initialized==3&&!started&&!strcmp(server,"pool.ntp.org"));
 cb_network_clock_tick();assert(initialized==3);
 monotonic+=30000;init_fail=false;cb_network_clock_tick();assert(initialized==4&&started);
 system_seconds=1793678400;struct timeval valid={.tv_sec=system_seconds};callback(&valid);cb_network_clock_tick();assert(synced==1&&cb_unix_ms==(uint64_t)system_seconds*1000+123&&!cb_utc_offset_known&&cb_network_clock_ready());
 cb_utc_offset_known=true;cb_utc_offset_minutes=480;monotonic+=60000;cb_network_clock_tick();assert(synced==2&&cb_utc_offset_minutes==480);
 cb_wifi_ready=false;cb_network_clock_tick();cb_wifi_ready=true;cb_network_clock_tick();assert(restarted==1&&initialized==4);
 cb_reconfiguring=true;monotonic+=60000;cb_network_clock_tick();assert(synced==2);
 cb_reconfiguring=false;shutting=true;cb_network_clock_tick();assert(synced==2);
 puts("PASS independent network clock: Wi-Fi without cloud/receiver, bounded fallback and init retry, capture-safe SNTP progress, invalid time rejected, UTC provenance, timezone preservation, reconnect and shutdown");
}
