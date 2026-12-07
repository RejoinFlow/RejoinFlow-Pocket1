#pragma once
#include "esp_transport.h"
#include <stdbool.h>
#include <stdint.h>
typedef void *esp_http_client_handle_t;
typedef enum {HTTP_METHOD_GET,HTTP_METHOD_POST,HTTP_METHOD_PUT} esp_http_client_method_t;
#define ESP_ERR_HTTP_EAGAIN 0x7007
typedef struct {esp_transport_handle_t transport;const char *url;int timeout_ms,buffer_size;bool is_async,disable_auto_redirect,keep_alive_enable;int (*crt_bundle_attach)(void *);} esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *);
int esp_http_client_cleanup(esp_http_client_handle_t);
int esp_http_client_set_url(esp_http_client_handle_t,const char *);
int esp_http_client_set_timeout_ms(esp_http_client_handle_t,int);
int esp_http_client_set_method(esp_http_client_handle_t,esp_http_client_method_t);
int esp_http_client_set_header(esp_http_client_handle_t,const char *,const char *);
int esp_http_client_delete_header(esp_http_client_handle_t,const char *);
int esp_http_client_open(esp_http_client_handle_t,int);
int esp_http_client_write(esp_http_client_handle_t,const char *,int);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t);
int esp_http_client_get_status_code(esp_http_client_handle_t);
int esp_http_client_read(esp_http_client_handle_t,char *,int);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t);
bool esp_http_client_is_persistent_connection(esp_http_client_handle_t);
int esp_http_client_get_errno(esp_http_client_handle_t);
int esp_http_client_get_and_clear_last_tls_error(esp_http_client_handle_t,int *,int *);

#ifndef ESP_ERR_HTTP_CONNECT
#define ESP_ERR_HTTP_CONNECT 0x7002
#endif
