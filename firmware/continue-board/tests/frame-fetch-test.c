/* Actual fetch/admission loop. HTTP peer and base64 decoding are boundaries;
 * the cache and payload codec have their own byte/hash regression tests. */
#include "../main/frame_fetch.h"
#include <assert.h>
#include <string.h>
atomic_bool cb_record_active,cb_rec_pressed,cb_reconfiguring;
static uint64_t clock_ms,busy_ms,cancel_ms;
static unsigned calls,wire_calls,status_count;static int statuses[4],cancel_kind;
static bool invalid_payload;
uint64_t cb_now(void){return clock_ms;}
void vTaskDelay(uint32_t ticks){clock_ms+=ticks;}
bool cb_network_defer_background(void){return cancel_kind==1&&clock_ms>=cancel_ms;}
bool cb_live_busy(void){return cancel_kind==2&&clock_ms>=cancel_ms;}
bool cb_power_shutting_down(void){return cancel_kind==3&&clock_ms>=cancel_ms;}
int mbedtls_base64_decode(unsigned char *out,size_t cap,size_t *used,const unsigned char *in,size_t bytes){
 (void)in;assert(cap==CB_FRAME_WIRE_BYTES&&bytes==69708);memset(out,0xa5,cap);memcpy(out,"CTF2",4);*used=cap;return 0;
}
static cJSON *peer(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){
 assert(method==HTTP_METHOD_GET&&!body&&cap==72000&&!strncmp(path,"/v1/page-frames/",16));calls++;
 if(cancel_kind==4&&clock_ms>=cancel_ms)cb_rec_pressed=true;
 if(clock_ms<busy_ms||cb_rec_pressed){*status=CB_CLOUD_LANE_BUSY;return NULL;}
 *status=statuses[wire_calls<((unsigned)status_count)?wire_calls:status_count-1];wire_calls++;
 if(*status!=200)return NULL;
 cJSON *reply=cJSON_CreateObject();char hash[65];memset(hash,'a',64);hash[64]=0;
 cJSON_AddStringToObject(reply,"sha256",hash);
 if(!invalid_payload){char *encoded=malloc(69709);assert(encoded);memset(encoded,'A',69708);encoded[69708]=0;cJSON_AddStringToObject(reply,"frame",encoded);free(encoded);}
 return reply;
}
static void reset(void){clock_ms=busy_ms=cancel_ms=0;calls=wire_calls=0;statuses[0]=200;status_count=1;cancel_kind=0;invalid_payload=false;cb_record_active=cb_rec_pressed=cb_reconfiguring=false;}
int main(void){
 char hash[65];memset(hash,'a',64);hash[64]=0;uint8_t frame[CB_FRAME_WIRE_BYTES];
 reset();busy_ms=2200;assert(cb_fetch_frame(peer,hash,frame)&&clock_ms==2200&&wire_calls==1&&frame[8]==0xa5);
 reset();busy_ms=100000;assert(!cb_fetch_frame(peer,hash,frame)&&clock_ms==6000&&!wire_calls);
 for(int kind=1;kind<=4;kind++){reset();busy_ms=100000;cancel_kind=kind;cancel_ms=350;assert(!cb_fetch_frame(peer,hash,frame)&&clock_ms==400&&!wire_calls);}
 reset();busy_ms=1200;statuses[0]=-1;statuses[1]=200;status_count=2;assert(cb_fetch_frame(peer,hash,frame)&&wire_calls==2);
 reset();statuses[0]=-1;assert(!cb_fetch_frame(peer,hash,frame)&&wire_calls==2&&clock_ms==100);
 reset();statuses[0]=503;statuses[1]=200;status_count=2;assert(cb_fetch_frame(peer,hash,frame)&&wire_calls==2);
 reset();statuses[0]=403;assert(!cb_fetch_frame(peer,hash,frame)&&wire_calls==1&&!clock_ms);
 reset();invalid_payload=true;assert(!cb_fetch_frame(peer,hash,frame)&&wire_calls==1);
 puts("PASS real frame fetch: heartbeat contention recovers, six-second bound, capture/live/foreground/shutdown cancellation, hard-error budget and invalid payload rejection");
 return 0;
}
