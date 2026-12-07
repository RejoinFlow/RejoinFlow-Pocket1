#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
    WS_FIN=0x80, WS_MASK=0x80, WS_SIZE16=126, WS_SIZE64=127,
    WS_OPCODE_CONTROL_FRAME=8, WS_OPCODE_CLOSE=8, WS_OPCODE_PING=9,
    MAX_WEBSOCKET_HEADER_SIZE=16, WS_TRANSPORT_MAX_CONTROL_FRAME_BUFFER_LEN=125
};
typedef struct {
    uint8_t opcode;
    bool fin;
    char mask_key[4];
    int payload_len, bytes_remaining;
    bool header_received;
    uint8_t header[MAX_WEBSOCKET_HEADER_SIZE];
    unsigned header_used;
    uint16_t control[(WS_TRANSPORT_MAX_CONTROL_FRAME_BUFFER_LEN + 1) / 2];
} ws_transport_frame_state_t;
typedef struct {
    ws_transport_frame_state_t frame_state;
    void *parent;
    size_t buffer_len;
    bool propagate_control_frames;
    const uint8_t *wire;
    size_t length, position, available;
    int read_error;
} transport_ws_t;
typedef transport_ws_t *esp_transport_handle_t;

static transport_ws_t *esp_transport_get_context_data(esp_transport_handle_t t){return t;}
static int esp_transport_poll_read(void *handle,int timeout_ms){
    (void)timeout_ms;
    const transport_ws_t *ws=handle;
    return ws->available>0;
}
static int esp_transport_read_internal(transport_ws_t *ws,char *out,int requested,int timeout_ms){
    (void)timeout_ms;
    size_t count=ws->available<(size_t)requested?ws->available:(size_t)requested;
    if(!count)return ws->read_error;
    assert(ws->position+count<=ws->length);
    memcpy(out,ws->wire+ws->position,count);
    ws->position+=count;ws->available-=count;
    return (int)count;
}
static unsigned controls;
static int esp_transport_ws_handle_control_frames(esp_transport_handle_t t,char *buffer,int length,int timeout_ms,bool client_closed){
    (void)timeout_ms;
    assert(t->frame_state.header_received&&t->frame_state.opcode==WS_OPCODE_PING&&!client_closed);
    if(!controls){assert(length==3&&!memcmp(buffer,"abc",3));}
    else assert(length==0);
    assert((uintptr_t)buffer%_Alignof(uint16_t)==0);
    controls++;
    t->frame_state.header_received=false;
    return 0;
}

#include "../cmake/ws-incremental-read.h"

static int supply(transport_ws_t *ws,size_t count,char *out,int cap){
    ws->available=count;
    return ws_read(ws,out,cap,3000);
}
static void text(void){
    uint8_t wire[4+126]={0x81,WS_SIZE16,0,126};
    for(size_t i=4;i<sizeof(wire);i++)wire[i]=(uint8_t)i;
    transport_ws_t ws={.wire=wire,.length=sizeof(wire)};
    ws.parent=&ws;
    char out[126]={0};
    assert(!ws_poll_read(&ws,0));ws.buffer_len=1;assert(ws_poll_read(&ws,0));ws.buffer_len=0;
    assert(!supply(&ws,1,out,sizeof(out))&&ws.frame_state.header_used==1);
    assert(!supply(&ws,2,out,sizeof(out))&&ws.frame_state.header_used==3);
    assert(supply(&ws,3,out,sizeof(out))==2&&ws.frame_state.bytes_remaining==124);
    assert(!supply(&ws,0,out+2,sizeof(out)-2)&&ws.frame_state.bytes_remaining==124);
    assert(supply(&ws,33,out+2,sizeof(out)-2)==33&&ws.frame_state.bytes_remaining==91);
    assert(supply(&ws,91,out+35,sizeof(out)-35)==91&&!ws.frame_state.bytes_remaining);
    assert(!memcmp(wire+4,out,sizeof(out))&&ws.frame_state.opcode==1&&ws.frame_state.fin);
}
static void control_then_continuation(void){
    const uint8_t wire[]={
        0x89,3,'a','b','c',0x89,0,
        0x80,0x83,0x11,0x22,0x33,0x44,'d'^0x11,'e'^0x22,'f'^0x33
    };
    transport_ws_t ws={.wire=wire,.length=sizeof(wire)};
    char out[5]={0};
    assert(!supply(&ws,3,out,sizeof(out))&&!controls&&ws.frame_state.bytes_remaining==2);
    assert(!supply(&ws,0,out,sizeof(out))&&!controls&&ws.frame_state.bytes_remaining==2);
    assert(!supply(&ws,2,out,sizeof(out))&&controls==1);
    assert(!supply(&ws,2,out,sizeof(out))&&controls==2);
    assert(!supply(&ws,4,out,sizeof(out))&&ws.frame_state.header_used==4);
    assert(supply(&ws,3,out,sizeof(out))==1&&ws.frame_state.bytes_remaining==2);
    assert(!supply(&ws,0,out+1,sizeof(out)-1)&&ws.frame_state.bytes_remaining==2);
    assert(supply(&ws,2,out+1,sizeof(out)-1)==2&&!strcmp(out,"def"));
    assert(ws.frame_state.opcode==0&&ws.frame_state.fin);
}
static void fatal_read(void){
    const uint8_t wire[]={0x81,1,'a'};
    transport_ws_t ws={.wire=wire,.length=sizeof(wire),.read_error=-107};
    char out[2]={0};
    assert(supply(&ws,1,out,sizeof(out))==-107&&!ws.frame_state.header_used);
    ws.position=0;
    assert(supply(&ws,2,out,sizeof(out))==-107&&!ws.frame_state.bytes_remaining);
}
int main(void){
    text();control_then_continuation();fatal_read();
    puts("PASS WebSocket incremental receive: split header, partial data and PING timeouts, buffered readiness, exact continuation and real errors");
    return 0;
}
