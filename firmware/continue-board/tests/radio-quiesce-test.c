#include "app.h"
#include "radio_quiesce.h"
#include <assert.h>
#include <stdio.h>
atomic_bool cb_record_active,cb_reconfiguring;
static atomic_uint requests;
static uint64_t now,request_done,owner_done,worker_done,record_at;
static unsigned quiesces,closes,ble_starts;
static bool shutdown;
uint64_t cb_now(void){return now;}
bool cb_power_shutting_down(void){return shutdown;}
bool cb_live_busy(void){return now<worker_done;}
void vTaskDelay(unsigned ticks){now+=ticks;if(request_done&&now>=request_done)requests=0;if(record_at&&now>=record_at)cb_record_active=true;}
bool cb_cloud_transport_quiesce(unsigned budget){
 assert(!requests);quiesces++;
 if(owner_done>now+budget){now+=budget;return false;}
 if(owner_done>now)now=owner_done;
 closes++;return true;
}
static void reset(void){now=1000;requests=0;request_done=owner_done=worker_done=record_at=0;quiesces=closes=ble_starts=0;shutdown=cb_record_active=cb_reconfiguring=false;}
static bool enter(void){bool ok=cb_radio_quiesce(&requests,now+3000);if(ok){assert(closes);ble_starts++;}return ok;}
int main(void){
 reset();requests=1;request_done=1020;owner_done=1040;worker_done=1050;assert(enter()&&now==1050&&quiesces==1&&closes==1&&ble_starts==1);
 reset();owner_done=5000;assert(!enter()&&now==4000&&quiesces==1&&!closes&&!ble_starts);
 reset();requests=1;assert(!enter()&&now==4000&&!quiesces&&!closes&&!ble_starts);
 reset();requests=1;request_done=1040;record_at=1020;assert(!enter()&&now==1020&&!quiesces&&!ble_starts);
 reset();worker_done=5000;assert(!enter()&&now==4000&&closes==1&&!ble_starts);
 reset();cb_reconfiguring=true;assert(!enter()&&!quiesces&&!ble_starts);
 puts("PASS radio admission: HTTP drain and owning-worker TLS close precede BLE; transport/request/worker timeout and REC/reconfiguration admit no BLE");
 return 0;
}
