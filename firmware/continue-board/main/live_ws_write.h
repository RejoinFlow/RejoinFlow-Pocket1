#pragma once
#include "esp_transport.h"
#include "esp_random.h"
#include "esp_tls_errors.h"
#include <stdlib.h>
#include <errno.h>
/* One masked frame, immutable input, bounded memory/deadline. IDF TLS may
 * return a positive short write at its 4096-byte record boundary. Resending
 * through ws_send_raw would insert another WS header into the first payload.
 * Keep this exact buffer (including its mask) until every byte is accepted.
 * Only the live network worker calls this; never the I2S producer. */
typedef struct {int last,last_errno;unsigned retries,partial;} cb_ws_write_stats_t;
static int cb_ws_write_all(esp_transport_handle_t tls,unsigned opcode,const void *input,size_t size,
                          unsigned timeout,size_t write_block,cb_ws_write_stats_t *stats){
    *stats=(cb_ws_write_stats_t){0};
    if(size>16384||(!input&&size))return -1;
    size_t header=size<=125?6:8,total=header+size,at=0;
    uint8_t *wire=malloc(total);if(!wire)return -1;
    wire[0]=(uint8_t)(0x80|(opcode&15));wire[1]=(uint8_t)(0x80|(size<=125?size:126));
    if(size>125){wire[2]=(uint8_t)(size>>8);wire[3]=(uint8_t)size;}
    esp_fill_random(wire+header-4,4);
    for(size_t i=0;i<size;i++)wire[header+i]=((const uint8_t *)input)[i]^wire[header-4+i%4];
    uint64_t end=cb_now()+timeout;
    while(at<total&&cb_now()<end){
        unsigned left=(unsigned)(end-cb_now());if(left>1000)left=1000;
        size_t attempt=total-at;
        if(write_block&&attempt>write_block)attempt=write_block;
        errno=0;int n=esp_transport_write(tls,(const char *)wire+at,(int)attempt,(int)left);stats->last=n;int socket_errno=errno;if(n<0)stats->last_errno=socket_errno;
        if(n>0){if((size_t)n>attempt)break;if((size_t)n<attempt)stats->partial++;at+=(size_t)n;continue;}
        bool transient=n==-1&&(socket_errno==EINTR||socket_errno==EAGAIN||socket_errno==EWOULDBLOCK||socket_errno==ENOMEM||socket_errno==ENOBUFS);
        if(n!=0&&n!=ESP_TLS_ERR_SSL_WANT_READ&&n!=ESP_TLS_ERR_SSL_WANT_WRITE&&!transient)break;
        stats->retries++;vTaskDelay(1);
    }
    /* No control frame may be sent after a failed partial payload: close. */
    memset(wire,0,total);free(wire);return at==total?(int)size:-1;
}
