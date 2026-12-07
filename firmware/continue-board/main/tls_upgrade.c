#include "tls_upgrade.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "esp_tls_errors.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
typedef struct {esp_transport_handle_t raw;char host[256];int port;bool grant,reused,warm_only;uint64_t deadline;bool (*cancelled)(void *);void *cancel_context;unsigned connect_ms,retries;int connect_result,read_result,write_result;} upgrade_t;
extern uint64_t cb_now(void);
static upgrade_t *ctx(esp_transport_handle_t t){return esp_transport_get_context_data(t);}
static bool cancelled(const upgrade_t *c){
 return (c->deadline&&cb_now()>=c->deadline)||(c->cancelled&&c->cancelled(c->cancel_context));
}
static uint64_t io_deadline(const upgrade_t *c,int timeout){
 uint64_t end=cb_now()+(timeout>0?(unsigned)timeout:0);
 return c->deadline&&c->deadline<end?c->deadline:end;
}
static int connect_parent(esp_transport_handle_t t,const char *host,int port,int timeout){
 upgrade_t *c=ctx(t);bool allowed=c->grant&&port==c->port&&!strcmp(host,c->host);c->grant=false;c->reused=false;
 /* Readable bytes can be EOF or unconsumed protocol data: never upgrade them. */
 if(cancelled(c))return -1;
 if(allowed&&esp_transport_poll_read(c->raw,0)==0){c->reused=true;return 0;}
 if(c->warm_only)return -1;
 esp_transport_close(c->raw);
 uint64_t start=cb_now(),end=io_deadline(c,timeout);
 int result=-1;
 if(!c->deadline && !c->cancelled)result=esp_transport_connect(c->raw,host,port,timeout);
 else while(!cancelled(c)){
     uint64_t now=cb_now();if(now>=end)break;
     int progress=esp_transport_connect_async(c->raw,host,port,(int)(end-now));
     if(progress>0){result=cancelled(c)?-1:0;break;}
     if(progress<0)break;
     vTaskDelay(pdMS_TO_TICKS(10));
 }
 c->connect_ms+=(unsigned)(cb_now()-start);c->connect_result=result;return result;
}
static bool transient(int n){return n==0||n==ESP_TLS_ERR_SSL_WANT_READ||n==ESP_TLS_ERR_SSL_WANT_WRITE||(n==-1&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK));}
static int read_parent(esp_transport_handle_t t,char *b,int n,int ms){
 upgrade_t *c=ctx(t);uint64_t end=io_deadline(c,ms);
 do {if(cancelled(c))return -1;uint64_t now=cb_now();unsigned left=end>now?(unsigned)(end-now):0;if(left>1000)left=1000;errno=0;int r=esp_transport_read(c->raw,b,n,(int)left);c->read_result=r;if(r>0||!transient(r))return r;if(cb_now()>=end)return 0;c->retries++;vTaskDelay(1);}while(cb_now()<end);return 0;
}
static int write_parent(esp_transport_handle_t t,const char *b,int n,int ms){
 upgrade_t *c=ctx(t);uint64_t end=io_deadline(c,ms);int at=0;
 do {if(cancelled(c))return -1;uint64_t now=cb_now();unsigned left=end>now?(unsigned)(end-now):0;if(left>1000)left=1000;errno=0;int r=esp_transport_write(c->raw,b+at,n-at,(int)left);c->write_result=r;if(r>n-at)return -1;if(r>0){at+=r;if(at==n)return n;continue;}if(!transient(r)||cb_now()>=end)return -1;c->retries++;vTaskDelay(1);}while(cb_now()<end);return -1;
}
static int poll_read(esp_transport_handle_t t,int ms){return esp_transport_poll_read(ctx(t)->raw,ms);}
static int poll_write(esp_transport_handle_t t,int ms){return esp_transport_poll_write(ctx(t)->raw,ms);}
static int close_parent(esp_transport_handle_t t){ctx(t)->grant=false;return esp_transport_close(ctx(t)->raw);}
static int destroy_parent(esp_transport_handle_t t){free(ctx(t));return 0;}
esp_transport_handle_t cb_tls_upgrade_parent(esp_transport_handle_t raw,const char *host,int port,bool reuse){
 if(!raw||!host||strlen(host)>=256)return NULL;
 upgrade_t *c=calloc(1,sizeof(*c));if(!c)return NULL;
 esp_transport_handle_t t=esp_transport_init();if(!t){free(c);return NULL;}
 c->raw=raw;c->port=port;c->grant=reuse;strcpy(c->host,host);
 esp_transport_set_context_data(t,c);esp_transport_set_default_port(t,port);
 esp_transport_set_func(t,connect_parent,read_parent,write_parent,close_parent,poll_read,poll_write,destroy_parent);
 return t;
}
void cb_tls_upgrade_warm_only(esp_transport_handle_t t){if(t)ctx(t)->warm_only=true;}
void cb_tls_upgrade_window(esp_transport_handle_t t,uint64_t deadline,bool (*check)(void *),void *context){
 if(t){upgrade_t *c=ctx(t);c->deadline=deadline;c->cancelled=check;c->cancel_context=context;}
}
unsigned cb_tls_upgrade_connect_ms(esp_transport_handle_t t){return t?ctx(t)->connect_ms:0;}
bool cb_tls_upgrade_reused(esp_transport_handle_t t){return t&&ctx(t)->reused;}

void cb_tls_upgrade_diagnostics(esp_transport_handle_t t,int *connect,int *read,int *write,unsigned *retries){upgrade_t *c=ctx(t);*connect=c->connect_result;*read=c->read_result;*write=c->write_result;*retries=c->retries;}
