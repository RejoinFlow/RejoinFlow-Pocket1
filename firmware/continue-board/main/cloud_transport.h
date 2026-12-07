#pragma once
#include "app.h"
#include "esp_http_client.h"
#define CB_NATIVE_CARD_RESPONSE_MAX (1024u * 1024u)
/* No complete request went on the wire. Retain the upload cursor. */
#define CB_CLOUD_LANE_BUSY (-2)
#define CB_CLOUD_UPLOAD_REPLY_UNKNOWN (-3)
/* Complete V3 chunk body, reply drain surrendered to foreground work. */
#define CB_CLOUD_CHUNK_REPLY_DEFERRED (-4)
/* Per-call metadata for a PUT of original audio; never shared between requests. */
typedef struct {
    bool extended,headers_expired,headers_late;
    const uint8_t *raw;
    size_t raw_bytes;
    const char *raw_sha256;
} cb_chunk_wait_t;
#ifdef CB_BOARD_V3_NON_TOUCH
cJSON *cb_cloud_chunk_request(const char *path,const cJSON *body,size_t cap,int *status,cb_chunk_wait_t *wait);
#endif
bool cb_cloud_transport_init(void);
void cb_cloud_transport_tick(void);
bool cb_cloud_clock_ready(void);
cJSON *cb_cloud_request(esp_http_client_method_t,const char *,const cJSON *,size_t,int *);
#ifdef CB_BOARD_V3_NON_TOUCH
cJSON *cb_cloud_standby_spark_result(const char *,size_t,int *,uint64_t);
#endif
/* Read-only handoff preparation; opportunistic admission, no parked-WS eviction. */
cJSON *cb_cloud_prepare_request(esp_http_client_method_t,const char *,const cJSON *,size_t,int *);
bool cb_cloud_tls_acquire(unsigned timeout_ms);
void cb_cloud_tls_release(void);
bool cb_cloud_tls_reusable(void);
void cb_cloud_tls_discard_http(void);
/* Radio lease admission; waits for the current owner, then frees idle TLS RAM. */
bool cb_cloud_transport_quiesce(unsigned timeout_ms);
void cb_cloud_transport_status(cJSON *);
void cb_cloud_transport_error(const char *);
