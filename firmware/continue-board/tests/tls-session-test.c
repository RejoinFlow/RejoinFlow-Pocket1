#include <assert.h>
#include <stdio.h>
#include "../main/tls_session.c"
esp_transport_handle_t cb_cloud_dial_create(esp_transport_handle_t raw,const char *origin){assert(raw==(void *)1 && origin);return (void *)2;}
static unsigned allocated,destroyed,attached,saved,used,closed;static bool ticket,can_save=true;
esp_transport_handle_t esp_transport_ssl_init(void){allocated++;ticket=false;return (void *)1;}
int esp_crt_bundle_attach(void *v){(void)v;return 0;}
void esp_transport_ssl_crt_bundle_attach(esp_transport_handle_t t,esp_err_t (*fn)(void *)){assert(t==(void *)1&&fn==esp_crt_bundle_attach);attached++;}
int esp_transport_close(esp_transport_handle_t t){assert(t==(void *)2);closed++;return 0;}
int esp_transport_destroy(esp_transport_handle_t t){assert(t==(void *)1||t==(void *)2);if(t==(void *)1)destroyed++;return 0;}
esp_err_t esp_transport_ssl_session_ticket_operation(esp_transport_handle_t t,esp_transport_session_ticket_operation_t operation){assert(t==(void *)1);if(operation==ESP_TRANSPORT_SESSION_TICKET_SAVE){saved++;ticket=can_save;}else {assert(operation==ESP_TRANSPORT_SESSION_TICKET_USE);used++;}return ticket?0:-1;}
int main(void){
 assert(cb_tls_session_get("https://first.example",0));assert(allocated==1&&attached==1&&!destroyed);
 cb_tls_session_remember();assert(saved==1&&ticket);cb_tls_session_close();assert(closed==1&&ticket&&!destroyed);can_save=false;cb_tls_session_remember();assert(saved==1&&ticket);can_save=true;assert(cb_tls_session_get("https://first.example",599999));assert(allocated==1&&!destroyed);
 assert(cb_tls_session_get("https://first.example",600000));assert(allocated==2&&destroyed==1&&!ticket);
 can_save=false;cb_tls_session_remember();assert(!ticket&&!remembered);can_save=true;
 cb_tls_session_remember();assert(cb_tls_session_get("https://second.example",600001));assert(allocated==3&&destroyed==2&&attached==3&&!ticket);
 char long_origin[258];memset(long_origin,'x',257);long_origin[257]=0;assert(!cb_tls_session_get(long_origin,600002)&&allocated==3&&destroyed==2);assert(!cb_tls_session_get(NULL,600003));
 cb_tls_session_remember();cb_tls_session_failed();assert(resumption_disabled&&!transport);unsigned before_saved=saved;assert(cb_tls_session_get("https://second.example",600004));cb_tls_session_remember();assert(saved==before_saved&&!remembered);assert(cb_tls_session_get("https://third.example",600005)&&!resumption_disabled);cb_tls_session_remember();assert(remembered);
 unsigned before_destroyed=destroyed;cb_tls_session_reset();assert(destroyed==before_destroyed+1&&!transport&&!route&&!remembered&&!resumption_disabled&&!bound_origin[0]);assert(cb_tls_session_get("https://third.example",600006));cb_tls_session_remember();assert(remembered&&attached==allocated);
 puts("PASS TLS cache: radio lease frees transport/ticket RAM and permits a fresh verified connection; failed-resume fallback, expiry, origin isolation and no ticket persistence");
}
