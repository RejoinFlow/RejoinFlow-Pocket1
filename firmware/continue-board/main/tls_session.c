#include "tls_session.h"
#include "cloud_dial.h"
#include "esp_transport_ssl.h"
#include "esp_crt_bundle.h"
#include <string.h>
#include <stdbool.h>
static esp_transport_handle_t transport,route;
static void destroy_pair(void){
    if(transport)esp_transport_destroy(transport);
    if(route)esp_transport_destroy(route);
    transport=route=NULL;
}
static char bound_origin[256];
static uint64_t started;
static bool remembered,resumption_disabled;
esp_transport_handle_t cb_tls_session_get(const char *origin,uint64_t now){
    if(!origin||strlen(origin)>=sizeof(bound_origin))return NULL;
    if(strcmp(origin,bound_origin))resumption_disabled=false;
    if(transport&&(strcmp(origin,bound_origin)||now-started>=600000)){
        destroy_pair();remembered=false;
    }
    if(!transport){
        transport=esp_transport_ssl_init();if(!transport)return NULL;
        esp_transport_ssl_crt_bundle_attach(transport,esp_crt_bundle_attach);
        route=cb_cloud_dial_create(transport,origin);if(!route){destroy_pair();return NULL;}
        strcpy(bound_origin,origin);started=now;
    }
    /* INVALID_STATE simply means the first full, certificate-verified handshake. */
    if(!resumption_disabled)(void)esp_transport_ssl_session_ticket_operation(transport,ESP_TRANSPORT_SESSION_TICKET_USE);
    return route;
}
esp_transport_handle_t cb_tls_session_borrow(void){return route;}
esp_transport_handle_t cb_tls_session_raw(void){return transport;}
bool cb_tls_session_reusable(const char *origin,uint64_t now){return transport&&origin&&!strcmp(origin,bound_origin)&&now-started<600000;}
void cb_tls_session_remember(void){
    /* IDF SAVE frees the previous ticket before obtaining its replacement.
     * After an HTTP Connection:close the replacement may be NULL; USE then
     * fails without clearing cfg.client_session. Never replace a live ticket:
     * keep the first successful snapshot immutable until this transport expires. */
    if(transport&&!remembered&&!resumption_disabled){
        (void)esp_transport_ssl_session_ticket_operation(transport,ESP_TRANSPORT_SESSION_TICKET_SAVE);
        remembered=esp_transport_ssl_session_ticket_operation(transport,ESP_TRANSPORT_SESSION_TICKET_USE)==ESP_OK;
    }
}

void cb_tls_session_close(void){if(route)esp_transport_close(route);}
void cb_tls_session_reset(void){destroy_pair();remembered=resumption_disabled=false;bound_origin[0]=0;started=0;}

void cb_tls_session_failed(void){
    if(remembered)resumption_disabled=true;
    destroy_pair();
    remembered=false;
}
