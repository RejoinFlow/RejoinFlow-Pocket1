#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include "esp_transport.h"
#include "tls_upgrade.h"
typedef struct {void *data;int (*connect)(esp_transport_handle_t,const char *,int,int);int (*destroy)(esp_transport_handle_t);int (*read)(esp_transport_handle_t,char *,int,int);int (*write)(esp_transport_handle_t,const char *,int,int);} fake_t;
static uint64_t clock_ms=10;uint64_t cb_now(void){return clock_ms;}
void vTaskDelay(uint32_t n){clock_ms+=n;}
static unsigned read_calls,write_calls;static int read_mode,write_mode;static char sent[40];static unsigned sent_size;
static uint64_t async_ready;
static bool timed_cancel(void *p){return cb_now()>=*(uint64_t *)p;}
static fake_t raw;static unsigned connects,closes;static int readable;
esp_transport_handle_t esp_transport_init(void){return calloc(1,sizeof(fake_t));}
void *esp_transport_get_context_data(esp_transport_handle_t t){return ((fake_t *)t)->data;}
int esp_transport_set_context_data(esp_transport_handle_t t,void *c){((fake_t *)t)->data=c;return 0;}
int esp_transport_set_default_port(esp_transport_handle_t t,int p){(void)t;(void)p;return 0;}
int esp_transport_set_func(esp_transport_handle_t t,int (*c)(esp_transport_handle_t,const char *,int,int),int (*r)(esp_transport_handle_t,char *,int,int),int (*w)(esp_transport_handle_t,const char *,int,int),int (*close)(esp_transport_handle_t),int (*pr)(esp_transport_handle_t,int),int (*pw)(esp_transport_handle_t,int),int (*d)(esp_transport_handle_t)){
 ((fake_t *)t)->connect=c;((fake_t *)t)->destroy=d;((fake_t *)t)->read=r;((fake_t *)t)->write=w;(void)close;(void)pr;(void)pw;return 0;
}
int esp_transport_connect(esp_transport_handle_t t,const char *h,int p,int ms){if(t==&raw){connects++;return 0;}return ((fake_t *)t)->connect(t,h,p,ms);}
int esp_transport_close(esp_transport_handle_t t){assert(t==&raw);closes++;return 0;}
int esp_transport_destroy(esp_transport_handle_t t){assert(t!=&raw);((fake_t *)t)->destroy(t);free(t);return 0;}
int esp_transport_poll_read(esp_transport_handle_t t,int ms){assert(t==&raw);(void)ms;return readable;}
int esp_transport_connect_async(esp_transport_handle_t t,const char *h,int p,int ms){assert(t==&raw&&!strcmp(h,"cloud.example")&&p==443&&ms>0);return clock_ms>=async_ready?1:0;}
int esp_transport_poll_write(esp_transport_handle_t t,int ms){assert(t==&raw);(void)ms;return 1;}
int esp_transport_read(esp_transport_handle_t t,char *b,int n,int ms){assert(t==&raw);(void)ms;read_calls++;if(read_mode==1&&read_calls>2){memset(b,42,n);return n;}if(read_mode==2)return -1;return 0;}
int esp_transport_write(esp_transport_handle_t t,const char *b,int n,int ms){assert(t==&raw);(void)ms;write_calls++;if(write_mode){if(write_calls==2){errno=EAGAIN;return -1;}if(n>2)n=2;memcpy(sent+sent_size,b,n);sent_size+=(unsigned)n;}return n;}
static void attempt(const char *h,int p,bool grant,int ready,bool expected){
 readable=ready;unsigned before=connects;esp_transport_handle_t a=cb_tls_upgrade_parent(&raw,"cloud.example",443,grant);assert(a);
 assert(esp_transport_connect(a,h,p,100)==0);assert(cb_tls_upgrade_reused(a)==expected);assert(connects==before+(expected?0:1));
 /* The grant is one-shot even if Upgrade fails; fallback performs TLS. */
 assert(esp_transport_connect(a,h,p,100)==0);assert(!cb_tls_upgrade_reused(a));assert(connects==before+(expected?1:2));
 unsigned closed=closes;esp_transport_destroy(a);assert(closes==closed); /* cache owns raw */
}
int main(void){
 attempt("cloud.example",443,true,0,true);
 attempt("cloud.example",443,false,0,false);
 attempt("other.example",443,true,0,false);
 attempt("cloud.example",444,true,0,false);
 attempt("cloud.example",443,true,1,false); /* unread bytes or EOF */
 attempt("cloud.example",443,true,-1,false);
 esp_transport_handle_t adapter=cb_tls_upgrade_parent(&raw,"cloud.example",443,false);assert(adapter);char data[8];
 read_mode=1;assert(((fake_t *)adapter)->read(adapter,data,8,20)==8&&read_calls==3);
 read_mode=2;read_calls=0;assert(((fake_t *)adapter)->read(adapter,data,8,20)==-1&&read_calls==1);
 read_mode=0;read_calls=0;uint64_t start=clock_ms;assert(((fake_t *)adapter)->read(adapter,data,8,3)==0&&clock_ms-start==3);
 write_mode=1;assert(((fake_t *)adapter)->write(adapter,"0123456789",10,20)==10);assert(sent_size==10&&!memcmp(sent,"0123456789",10));
 int c,r,w;unsigned retries;cb_tls_upgrade_diagnostics(adapter,&c,&r,&w,&retries);assert(retries>=3&&w==2);esp_transport_destroy(adapter);
 adapter=cb_tls_upgrade_parent(&raw,"cloud.example",443,false);cb_tls_upgrade_warm_only(adapter);
 unsigned cold=connects;assert(((fake_t *)adapter)->connect(adapter,"cloud.example",443,5000)<0&&connects==cold);esp_transport_destroy(adapter);
 adapter=cb_tls_upgrade_parent(&raw,"cloud.example",443,false);
 uint64_t limit=clock_ms+20000,cancel_at=clock_ms+21000;async_ready=clock_ms+10428;
 cb_tls_upgrade_window(adapter,limit,timed_cancel,&cancel_at);
 assert(((fake_t *)adapter)->connect(adapter,"cloud.example",443,20000)==0&&clock_ms>=async_ready&&clock_ms<limit);
 read_mode=0;assert(((fake_t *)adapter)->read(adapter,data,8,20000)<=0&&clock_ms==limit);
 cancel_at=clock_ms+80;limit=clock_ms+10000;async_ready=limit;cb_tls_upgrade_window(adapter,limit,timed_cancel,&cancel_at);
 assert(((fake_t *)adapter)->connect(adapter,"cloud.example",443,10000)<0&&clock_ms==cancel_at);
 cb_tls_upgrade_window(adapter,0,NULL,NULL);esp_transport_destroy(adapter);
 puts("PASS one deadline covers slow confirmed TLS + Upgrade reads, cancelled handshakes yield, speculative WS never cold-dials");
 assert(!cb_tls_upgrade_parent(NULL,"cloud.example",443,true));
 puts("PASS TLS upgrade: same-origin one-shot reuse, closed/readable socket fallback, host/port isolation, adapter never owns TLS");
}
