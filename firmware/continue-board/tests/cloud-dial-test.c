#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lwip/netdb.h"
#include "cloud_dial.h"
#include "cloud_config.h"
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
static int lookup(const char *,const char *,const struct addrinfo *,struct addrinfo **);
static void release(struct addrinfo *);
static int peer(SOCKET,struct sockaddr *,int *);
#define getaddrinfo lookup
#define freeaddrinfo release
#define getpeername peer
int esp_transport_get_socket(esp_transport_handle_t);
int esp_transport_connect_async(esp_transport_handle_t,const char *,int,int);
int esp_transport_set_async_connect_func(esp_transport_handle_t,int (*)(esp_transport_handle_t,const char *,int,int));
void esp_transport_ssl_set_common_name(esp_transport_handle_t,const char *);
#include "../main/cloud_dial.c"

static uint64_t clock_ms,write_ready_at,write_yield_at;
static unsigned write_count,max_write_poll;
static bool live_waiting(void){return write_yield_at&&clock_ms>=write_yield_at;}
static struct addrinfo rows[2];
static struct sockaddr_in addresses[2];
static int tries,limit=2,close_count,lookup_count;
static bool network_down,slow_handshake,tcp_writable=true,syn_only,stalled_verified_peer;
static uint64_t secure_peer_at;
static int latched_raw_timeout;
static bool sdk_fdsets_empty;
static void *context;
static const char *sni;
static char first_peer[40];
uint64_t cb_now(void){return clock_ms;}
void vTaskDelay(unsigned t){clock_ms+=t;}
bool cb_cloud_origin(const char *origin,char host[CB_CLOUD_ORIGIN_BYTES],unsigned *port){
    assert(!strcmp(origin,"https://test.example"));strcpy(host,"test.example");*port=443;return true;
}
static int lookup(const char *host,const char *service,const struct addrinfo *hint,struct addrinfo **out){
    lookup_count++;clock_ms+=7;assert(!strcmp(host,"test.example")&&!service&&hint->ai_family==AF_UNSPEC);
    struct addrinfo *previous=NULL;
    for(int i=limit-1;i>=0;i--){
        struct addrinfo *r=rows+i;
        r->ai_family=AF_INET;r->ai_addr=(void *)&addresses[i];r->ai_next=previous;previous=r;
        addresses[i].sin_addr.s_addr=htonl(0xc0000201u+i);
    }
    *out=previous;return previous?0:1;
}
static void release(struct addrinfo *r){assert(r==rows);}
static int peer(SOCKET fd,struct sockaddr *a,int *n){(void)fd;(void)a;(void)n;return 0;}
esp_transport_handle_t esp_transport_init(void){return (void *)3;}
void *esp_transport_get_context_data(esp_transport_handle_t t){assert(t==(void *)3);return context;}
int esp_transport_set_context_data(esp_transport_handle_t t,void *d){assert(t==(void *)3);context=d;return 0;}
int esp_transport_set_default_port(esp_transport_handle_t t,int p){assert(t==(void *)3&&p==443);return 0;}
void esp_transport_ssl_set_common_name(esp_transport_handle_t t,const char *name){assert(t==(void *)5);sni=name;}
int esp_transport_set_async_connect_func(esp_transport_handle_t t,int (*fn)(esp_transport_handle_t,const char *,int,int)){assert(t==(void *)3 && fn==step);return 0;}
int esp_transport_set_func(esp_transport_handle_t t,int (*a)(esp_transport_handle_t,const char *,int,int),int (*b)(esp_transport_handle_t,char *,int,int),int (*c)(esp_transport_handle_t,const char *,int,int),int (*e)(esp_transport_handle_t),int (*f)(esp_transport_handle_t,int),int (*g)(esp_transport_handle_t,int),int (*h)(esp_transport_handle_t)){
    assert(t==(void *)3&&a==connect_sync&&b==read_tls&&c==write_tls&&e==close_tls&&f==poll_read&&g==poll_write&&h==destroy);return 0;
}
int esp_transport_get_socket(esp_transport_handle_t t){assert(t==(void *)5);return 8;}
int esp_transport_read(esp_transport_handle_t t,char *b,int n,int ms){(void)t;(void)b;(void)n;(void)ms;return 0;}
int esp_transport_write(esp_transport_handle_t t,const char *b,int n,int ms){
    assert(t==(void *)5&&b&&n>0&&ms>=0);write_count++;
    if((unsigned)ms>max_write_poll)max_write_poll=(unsigned)ms;
    if(!write_ready_at)return 0;
    if(clock_ms+(unsigned)ms<write_ready_at){clock_ms+=(unsigned)ms;return 0;}
    clock_ms=write_ready_at;return n;
}
int esp_transport_poll_read(esp_transport_handle_t t,int ms){(void)t;(void)ms;return 0;}
int esp_transport_poll_write(esp_transport_handle_t t,int ms){assert(t==(void *)5&&ms==0);return tcp_writable?1:0;}
int esp_transport_close(esp_transport_handle_t t){assert(t==(void *)5);close_count++;latched_raw_timeout=0;sdk_fdsets_empty=false;return 0;}
int esp_transport_connect_async(esp_transport_handle_t t,const char *ip,int port,int timeout){
    assert(t==(void *)5 && port==443 && timeout>0 && !strcmp(sni,"test.example"));
    if(tries++==0)strcpy(first_peer,ip);
    if(stalled_verified_peer){tcp_writable=true;clock_ms+=200;return !strcmp(ip,"192.0.2.2")?0:1;}
    if(syn_only && !strcmp(ip,"192.0.2.1")){
        tcp_writable=false;clock_ms+=timeout;return 0; /* lwIP getpeername still supplies the SYN target */
    }
    tcp_writable=true;
    if(slow_handshake && !strcmp(ip,"192.0.2.2")){
        /* IDF 5.5.4 latches cfg.timeout_ms in TRANS_SSL_INIT. Its CONNECTING
           select passes the stored fd_sets directly; an early timeout clears
           those sets before the next poll. A later caller timeout cannot fix it. */
        if(!latched_raw_timeout){
            secure_peer_at=clock_ms;latched_raw_timeout=timeout;
            sdk_fdsets_empty=timeout<305;
            clock_ms+=sdk_fdsets_empty?(unsigned)timeout:305u;
            tcp_writable=!sdk_fdsets_empty;return 0;
        }
        if(sdk_fdsets_empty){
            clock_ms+=(unsigned)latched_raw_timeout;tcp_writable=clock_ms-secure_peer_at>=305;return 0;
        }
        clock_ms+=200;return clock_ms-secure_peer_at>=10428?1:0;
    }
    if(network_down || !strcmp(ip,"192.0.2.1")){clock_ms+=timeout;return -1;}
    assert(!strcmp(ip,"192.0.2.2"));clock_ms+=40;return tries%2==0?0:1;
}
int main(void){
    WSADATA ws;assert(WSAStartup(MAKEWORD(2,2),&ws)==0);
    esp_transport_handle_t t=cb_cloud_dial_create((void *)5,"https://test.example");assert(t);
    assert(connect_sync(t,"test.example",443,10000)==0);
    assert(!strcmp(first_peer,"192.0.2.1") && !strcmp(last.ip,"192.0.2.2") && last.attempt==2);
    assert(lookup_count==1 && close_count==1 && last.dns_ms==7 && last.tcp_ms==50 && last.tls_ms==50);
    cJSON *status=cJSON_CreateObject();cb_cloud_dial_status(status);
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(status,"cloudDial"),"phase")),"ready"));cJSON_Delete(status);
    close_tls(t);tries=0;
    assert(step(t,"test.example",443,5000)==1 && !strcmp(first_peer,"192.0.2.2") && lookup_count==2);
    assert(step(t,"foreign.example",443,5000)<0 && lookup_count==2);
    assert(step(t,"test.example",444,5000)<0 && lookup_count==2);
    /* Real-device shape: the only verified peer establishes TCP after ~300ms
       but its TLS takes another ten seconds. Preserve this exact connection. */
    close_tls(t);slow_handshake=true;tries=0;uint64_t began=cb_now();
    assert(connect_sync(t,"test.example",443,20000)==0 && last.attempt==1);
    assert(!strcmp(first_peer,"192.0.2.2") && last.tcp_ms==305 && last.tls_ms>=10000 && cb_now()-began<12000);
    close_tls(t);slow_handshake=false;stalled_verified_peer=true;tries=0;began=cb_now();
    assert(connect_sync(t,"test.example",443,25000)==0&&last.attempt==2&&!strcmp(first_peer,"192.0.2.2")&&!strcmp(last.ip,"192.0.2.1")&&cb_now()-began<13000);
    puts("PASS remembered TLS peer stalls: reserve a usable alternate-peer attempt within the same 25s round, retaining SNI and certificate hostname");
    cb_cloud_dial_no_http_reply();
    close_tls(t);stalled_verified_peer=false;tries=0;
    assert(connect_sync(t,"test.example",443,25000)==0&&!strcmp(first_peer,"192.0.2.2"));
    puts("PASS after silent HTTP peer, audio retry selects the other current DNS address");
    slow_handshake=true;
    close_tls(t);secure_peer_at=0;prior_host[0]=0;syn_only=true;tries=0;began=cb_now();
    assert(connect_sync(t,"test.example",443,20000)==0 && last.attempt==2);
    assert(!strcmp(first_peer,"192.0.2.1") && last.tcp_ms>=305 && last.tls_ms>=10000 && cb_now()-began<16000);
    close_tls(t);syn_only=false;began=cb_now();
    assert(esp_transport_connect_async((void *)5,"192.0.2.2",443,200)==0 && sdk_fdsets_empty && !tcp_writable);
    assert(esp_transport_connect_async((void *)5,"192.0.2.2",443,20000)==0 && sdk_fdsets_empty && tcp_writable);
    assert(latched_raw_timeout==200 && cb_now()-began==400);
    puts("PASS IDF-shaped CONNECTING: raw timeout is latched, a short first select loses its watch set, real dial preserves a 305 ms TCP and 10 s TLS handshake");
    slow_handshake=false;
    close_tls(t);network_down=true;tries=0;began=cb_now();
    assert(connect_sync(t,"test.example",443,5000)<0 && tries==2 && cb_now()-began<=5010);
    assert(last.attempt==2 && last.tcp_ms<0);
    char first_round[sizeof(first_peer)];strcpy(first_round,first_peer);
    close_tls(t);tries=0;
    assert(connect_sync(t,"test.example",443,5000)<0 && tries==2);
    assert(strcmp(first_peer,first_round)!=0);
    close_tls(t);tries=0;
    assert(connect_sync(t,"test.example",443,5000)<0 && tries==2);
    assert(!strcmp(first_peer,first_round));
    puts("PASS two exhausted peers alternate who receives the long TLS budget on the next round");
    close_tls(t);limit=0;tries=0;
    assert(step(t,"test.example",443,5000)<0 && !tries && !strcmp(last.phase,"dns_failed"));
    limit=1;assert(connect_sync(t,"test.example",443,5000)<0 && tries==1);
    assert(private_ipv4("10.0.40.50") && private_ipv4("172.31.0.1") && private_ipv4("192.168.137.1"));
    assert(!private_ipv4("172.32.0.1") && !private_ipv4("127.0.0.1") && !private_ipv4("bad"));
    dial_t *lan=esp_transport_get_context_data(t);
    int dns_before=lookup_count;
    lan->private_address="10.0.40.50";
    assert(start(lan,"test.example",443,5000)==0 && lookup_count==dns_before);
    assert(!strcmp(lan->report.ip,"10.0.40.50") && !strcmp(sni,"test.example"));
    puts("PASS private LAN dial skips DNS while preserving the verified TLS hostname");
    cb_cloud_dial_set_live_preempt(t,live_waiting);
    write_ready_at=clock_ms+180;unsigned before_write=write_count;
    assert(write_tls(t,"hdr",3,25000)==3&&write_count==before_write+3&&max_write_poll==80);
    write_ready_at=clock_ms+2000;write_yield_at=clock_ms+15;before_write=write_count;
    assert(write_tls(t,"hdr",3,25000)==-1&&errno==EAGAIN&&write_count==before_write+1);
    assert(clock_ms-write_yield_at<=80);
    cb_cloud_dial_set_live_preempt(t,NULL);write_ready_at=0;max_write_poll=0;
    assert(write_tls(t,"hdr",3,1000)==0&&max_write_poll==1000);
    puts("PASS raw HTTP headers preserve the total write deadline in capture-preemptible polls");
    destroy(t);WSACleanup();
    puts("PASS same-origin TLS routing: rotate unreachable IP, retain current DNS/SNI, both HTTP and WS dial modes, bounded retry, measured phases, no stale DNS or cross-origin routing");
}
