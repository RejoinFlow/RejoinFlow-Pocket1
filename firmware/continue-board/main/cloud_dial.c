#include "cloud_dial.h"
#include "cloud_config.h"
#include "esp_transport_ssl.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define PEERS 2
typedef struct {
    char host[CB_CLOUD_ORIGIN_BYTES],ip[INET6_ADDRSTRLEN];
    unsigned count,index,attempt,dns_ms,attempt_ms;
    int tcp_ms,tls_ms,resolver_error;
    const char *phase;
} dial_report_t;

typedef struct {
    esp_transport_handle_t raw;
    char host[CB_CLOUD_ORIGIN_BYTES],ips[PEERS][INET6_ADDRSTRLEN];
    int port;
    bool active;
    bool (*should_yield)(void);
    const char *private_address;
    uint64_t deadline,attempt_start,attempt_deadline;
    dial_report_t report;
} dial_t;

static portMUX_TYPE report_lock=portMUX_INITIALIZER_UNLOCKED;
static dial_report_t last={.phase="idle",.tcp_ms=-1,.tls_ms=-1};
/* Preferences are only accessed under the existing cloud-transport mutex.
   DNS is queried again on each cold connection. An obsolete address is never dialled. */
static char prior_host[CB_CLOUD_ORIGIN_BYTES],prior_ip[INET6_ADDRSTRLEN];
static bool prior_failed;

/* The TLS connection succeeded but a completed request had no HTTP response.
   The caller holds the transport mutex; the next dial revalidates DNS and TLS. */
void cb_cloud_dial_no_http_reply(void){prior_failed=true;}

static void publish(dial_t *d,const char *phase){
    d->report.phase=phase;
    portENTER_CRITICAL(&report_lock);
    last=d->report;
    portEXIT_CRITICAL(&report_lock);
}

static void add_numbers(dial_t *d,struct addrinfo *rows){
    for(struct addrinfo *r=rows;r && d->report.count<PEERS;r=r->ai_next){
        const void *address;
        if(r->ai_family==AF_INET)address=&((struct sockaddr_in *)r->ai_addr)->sin_addr;
        else if(r->ai_family==AF_INET6)address=&((struct sockaddr_in6 *)r->ai_addr)->sin6_addr;
        else continue;
        char ip[INET6_ADDRSTRLEN];
        if(!inet_ntop(r->ai_family,address,ip,sizeof(ip)))continue;
        if(d->report.count && !strcmp(d->ips[0],ip))continue;
        strcpy(d->ips[d->report.count++],ip);
    }
}

static void start_candidate(dial_t *d,uint64_t now){
    unsigned remain=d->report.count-d->report.attempt;
    d->report.attempt++;
    strcpy(d->report.ip,d->ips[d->report.index]);
    d->report.tcp_ms=d->report.tls_ms=-1;d->report.attempt_ms=0;
    d->attempt_start=now;
    d->attempt_deadline=d->deadline;
    if(d->report.count>1){
        uint64_t slice=(d->deadline-now)/remain;
        if(slice>4000)slice=4000;
        d->attempt_deadline=now+slice;
    }
    publish(d,"connect");
}

static bool private_ipv4(const char *address){
    struct in_addr parsed;
    if(!address || inet_pton(AF_INET,address,&parsed)!=1)return false;
    uint32_t n=ntohl(parsed.s_addr);
    return (n>>24)==10 || (n>>20)==0xac1 || (n>>16)==0xc0a8;
}
static int start(dial_t *d,const char *host,int port,int budget){
    if(strcmp(host,d->host)||port!=d->port||budget<=0)return -1;
    d->report=(dial_report_t){.tcp_ms=-1,.tls_ms=-1};
    strcpy(d->report.host,host);publish(d,"dns");
    struct addrinfo hints={.ai_family=AF_UNSPEC,.ai_socktype=SOCK_STREAM},*rows=NULL;
    uint64_t begin=cb_now();d->deadline=begin+(unsigned)budget;
    if(d->private_address){
        if(!private_ipv4(d->private_address)){publish(d,"invalid_private_peer");return -1;}
        strcpy(d->ips[0],d->private_address);
        d->report.count=1;
    }else{
        d->report.resolver_error=getaddrinfo(host,NULL,&hints,&rows);
        if(!d->report.resolver_error)add_numbers(d,rows);
        if(rows)freeaddrinfo(rows);
    }
    uint64_t now=cb_now();d->report.dns_ms=(unsigned)(now-begin);
    if(!d->report.count||now>=d->deadline){publish(d,"dns_failed");return -1;}
    if(!strcmp(prior_host,host)){
        for(unsigned i=0;i<d->report.count;i++)if(!strcmp(prior_ip,d->ips[i])){
            d->report.index=(i+(prior_failed?1u:0u))%d->report.count;break;
        }
    }
    start_candidate(d,now);d->active=true;return 0;
}

static void remember(const dial_t *d,bool failed){
    /* Rotate the first address of a failed round. Remembering its last
       failed address would choose the same first peer on every retry. */
    if(failed && d->report.attempt>1)return;
    strcpy(prior_host,d->host);strcpy(prior_ip,d->report.ip);prior_failed=failed;
}

static void observe_progress(dial_t *d,uint64_t now){
    d->report.tcp_ms=(int)d->report.attempt_ms;
    /* Keep enough time for the observed 305ms TCP + 10s TLS handshake, while
       a formerly healthy but stalled peer must still leave a usable fallback. */
    d->attempt_deadline=d->deadline;
    if(d->report.attempt<d->report.count && now<d->deadline){
        uint64_t spare=(d->deadline-now)/4;
        if(spare>4000)spare=4000;
        d->attempt_deadline-=spare;
        if(d->attempt_deadline>now+12000)d->attempt_deadline=now+12000;
    }
    publish(d,"tls");
}

static bool observe_tcp(esp_transport_handle_t raw){
    int fd=esp_transport_get_socket(raw);
    struct sockaddr_storage addr;socklen_t len=sizeof(addr);
    /* lwIP getpeername alone also succeeds in SYN_SENT. Readiness of the
       nonblocking socket is required before timing the observed TLS phase. */
    return fd>=0 && esp_transport_poll_write(raw,0)==1 && getpeername(fd,(struct sockaddr *)&addr,&len)==0;
}

static int step(esp_transport_handle_t t,const char *host,int port,int budget){
    dial_t *d=esp_transport_get_context_data(t);
    if(d->should_yield&&d->should_yield())return 0;
    if(!d->active && start(d,host,port,budget)<0)return -1;
    if(d->should_yield&&d->should_yield())return 0;
    uint64_t now=cb_now();
    int progress=-1;
    if(now<d->attempt_deadline){
        progress=esp_transport_connect_async(d->raw,d->report.ip,port,(int)(d->attempt_deadline-now));
        if(d->should_yield&&d->should_yield())return 0;
        now=cb_now();d->report.attempt_ms=(unsigned)(now-d->attempt_start);
        if(progress==0 && d->report.tcp_ms<0 && observe_tcp(d->raw)){
            observe_progress(d,now);
        }
        if(progress==1){
            if(d->report.tcp_ms>=0)d->report.tls_ms=(int)d->report.attempt_ms-d->report.tcp_ms;
            d->active=false;remember(d,false);
            publish(d,"ready");return 1;
        }
        if(progress==0 && now<d->attempt_deadline)return 0;
    }
    d->report.attempt_ms=(unsigned)(now-d->attempt_start);
    if(d->report.tcp_ms>=0)d->report.tls_ms=(int)d->report.attempt_ms-d->report.tcp_ms;
    remember(d,true);publish(d,d->report.tcp_ms<0?"connect_failed":"tls_failed");
    printf("CB_METRIC {\"v\":1,\"kind\":\"cloud_dial\",\"peer\":\"%s\",\"attempt\":%u,\"addresses\":%u,\"dnsMs\":%u,\"attemptMs\":%u,\"tcpObservedMs\":%d,\"tlsAfterTcpMs\":%d}\n",
           d->report.ip,d->report.attempt,d->report.count,d->report.dns_ms,d->report.attempt_ms,d->report.tcp_ms,d->report.tls_ms);
    if(d->report.attempt>=d->report.count || now>=d->deadline){d->active=false;return -1;}
    esp_transport_close(d->raw);
    d->report.index=(d->report.index+1)%d->report.count;
    start_candidate(d,now);return 0;
}
static int connect_sync(esp_transport_handle_t t,const char *host,int port,int budget){
    int status;
    while((status=step(t,host,port,budget))==0)vTaskDelay(pdMS_TO_TICKS(10));
    return status==1?0:-1;
}
static esp_transport_handle_t raw(esp_transport_handle_t t){return ((dial_t *)esp_transport_get_context_data(t))->raw;}
static int read_tls(esp_transport_handle_t t,char *b,int n,int ms){return esp_transport_read(raw(t),b,n,ms);}
static int write_tls(esp_transport_handle_t t,const char *b,int n,int ms){
    dial_t *d=esp_transport_get_context_data(t);
    if(!d->should_yield)return esp_transport_write(d->raw,b,n,ms);
    /* HTTP open writes headers internally with the long connect timeout.
       Preserve that total budget, but keep each write poll interruptible. */
    const uint64_t deadline=cb_now()+(ms>0?(unsigned)ms:0);
    for(;;){
        if(d->should_yield()){errno=EAGAIN;return -1;}
        uint64_t now=cb_now();
        unsigned left=ms<0?CB_CLOUD_RAW_WRITE_POLL_MS:deadline>now?(unsigned)(deadline-now):0;
        unsigned poll=left>CB_CLOUD_RAW_WRITE_POLL_MS?CB_CLOUD_RAW_WRITE_POLL_MS:left;
        int result=esp_transport_write(d->raw,b,n,(int)poll);
        if(result||(ms>=0&&left==poll))return result;
        if(cb_now()==now)vTaskDelay(1);
    }
}
void cb_cloud_dial_set_live_preempt(esp_transport_handle_t route,bool (*should_yield)(void)){
    if(route){dial_t *d=esp_transport_get_context_data(route);d->should_yield=should_yield;}
}
static int poll_read(esp_transport_handle_t t,int ms){return esp_transport_poll_read(raw(t),ms);}
static int poll_write(esp_transport_handle_t t,int ms){return esp_transport_poll_write(raw(t),ms);}
static int close_tls(esp_transport_handle_t t){
    dial_t *d=esp_transport_get_context_data(t);
    if(d->active){d->active=false;publish(d,"cancelled");}
    return esp_transport_close(d->raw);
}
static int destroy(esp_transport_handle_t t){free(esp_transport_get_context_data(t));return 0;}

esp_transport_handle_t cb_cloud_dial_create(esp_transport_handle_t raw_tls,const char *origin){
    dial_t *d=calloc(1,sizeof(*d));unsigned port;
    if(!d)return NULL;
    if(!cb_cloud_origin(origin,d->host,&port)){free(d);return NULL;}
    esp_transport_handle_t t=esp_transport_init();if(!t){free(d);return NULL;}
    d->raw=raw_tls;d->port=(int)port;
#ifdef CB_LAN_TLS_ORIGIN
    /* Only the TCP peer changes. SNI and certificate verification below keep
       the paired authority even when the hotspot has no private DNS server. */
    if(!strcmp(origin,CB_LAN_TLS_ORIGIN))d->private_address=CB_LAN_DIAL_ADDRESS;
#endif
    esp_transport_set_context_data(t,d);
    esp_transport_set_default_port(t,d->port);
    esp_transport_set_func(t,connect_sync,read_tls,write_tls,close_tls,poll_read,poll_write,destroy);
    esp_transport_set_async_connect_func(t,step);
    /* IDF uses common_name for mbedtls_ssl_set_hostname (both SNI and X.509
       verification); the stable string lives for the full transport lifetime.
       HTTP and WS independently keep the original hostname in their Host header. */
    esp_transport_ssl_set_common_name(raw_tls,d->host);
    return t;
}
void cb_cloud_dial_status(cJSON *out){
    dial_report_t r;portENTER_CRITICAL(&report_lock);r=last;portEXIT_CRITICAL(&report_lock);
    cJSON *j=cJSON_AddObjectToObject(out,"cloudDial");if(!j)return;
    cJSON_AddStringToObject(j,"phase",r.phase);cJSON_AddStringToObject(j,"peer",r.ip);
    cJSON_AddNumberToObject(j,"addresses",r.count);cJSON_AddNumberToObject(j,"attempt",r.attempt);
    cJSON_AddNumberToObject(j,"dnsMs",r.dns_ms);cJSON_AddNumberToObject(j,"resolverError",r.resolver_error);
    cJSON_AddNumberToObject(j,"attemptMs",r.attempt_ms);
    if(r.tcp_ms>=0)cJSON_AddNumberToObject(j,"tcpObservedMs",r.tcp_ms);
    if(r.tls_ms>=0)cJSON_AddNumberToObject(j,"tlsAfterTcpMs",r.tls_ms);
}
