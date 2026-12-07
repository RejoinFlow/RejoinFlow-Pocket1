#pragma once
#include "app.h"
#include "mbedtls/base64.h"
#include <string.h>
#include <stdlib.h>
#include "bitmap_rle.h"
/* Shared LAN/cloud consumer. Pixel SHA is checked again by the cache writer. */
static inline bool cb_frame_payload(const cJSON *reply,const char *hash,uint8_t *frame){
    const char *encoded=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"frame"));
    const char *got=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"sha256"));size_t bytes=0;
    const char *encoding=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"frameEncoding"));
    if(!cb_hash_valid(hash)||!got||strcmp(got,hash)||!encoded)return false;
    size_t length=strlen(encoded);
    if(!encoding)return length==69708&&
        mbedtls_base64_decode(frame,CB_FRAME_WIRE_BYTES,&bytes,(const unsigned char *)encoded,length)==0&&bytes==CB_FRAME_WIRE_BYTES&&!memcmp(frame,"CTF2",4);
    if(strcmp(encoding,"rle-v1")||!length||length>69708||length%4)return false;
    size_t capacity=length/4*3;
    if(capacity>CB_FRAME_WIRE_BYTES)capacity=CB_FRAME_WIRE_BYTES;
    uint8_t *packed=malloc(capacity);if(!packed)return false;
    bool ok=mbedtls_base64_decode(packed,capacity,&bytes,(const unsigned char *)encoded,length)==0&&cb_bitmap_rle(frame,CB_FRAME_WIRE_BYTES,packed,bytes)&&!memcmp(frame,"CTF2",4);
    free(packed);return ok;
}
