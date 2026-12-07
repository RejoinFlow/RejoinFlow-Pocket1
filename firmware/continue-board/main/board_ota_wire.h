#pragma once

#include "board_ota_contract.generated.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

enum {
    CB_OTA_LENGTH_OFFSET=sizeof(CB_BOARD_OTA_MAGIC)-1,
    CB_OTA_VERSION_OFFSET=CB_OTA_LENGTH_OFFSET+4,
    CB_OTA_HASH_OFFSET=CB_OTA_VERSION_OFFSET+CB_BOARD_OTA_VERSION_BYTES,
    CB_OTA_MODEL_OFFSET=CB_OTA_HASH_OFFSET+32,
    CB_OTA_SIGNED_BYTES=CB_OTA_MODEL_OFFSET+CB_BOARD_OTA_MODEL_BYTES,
    CB_OTA_HEADER_BYTES=CB_OTA_SIGNED_BYTES+CB_BOARD_OTA_SIGNATURE_BYTES,
    CB_OTA_IMAGE_MODEL_OFFSET=CB_BOARD_OTA_IMAGE_MARKER_OFFSET+sizeof(CB_BOARD_OTA_IMAGE_MARKER)-1,
};

typedef struct {
    bool chunked, has_length, invalid;
} cb_ota_framing_t;

static inline void cb_ota_framing_header(cb_ota_framing_t *framing,const char *key,const char *value){
    if(!strcasecmp(key,"Content-Length")){
        if(framing->has_length)framing->invalid=true;
        framing->has_length=true;
    }else if(!strcasecmp(key,"Transfer-Encoding")){
        if(framing->chunked||strcasecmp(value,"chunked"))framing->invalid=true;
        framing->chunked=true;
    }
}

static inline bool cb_ota_framing_valid(const cb_ota_framing_t *framing,bool parser_chunked,int64_t length){
    if(framing->invalid||framing->chunked!=parser_chunked||framing->has_length==parser_chunked)return false;
    return parser_chunked?length==0:
        length>=CB_OTA_HEADER_BYTES&&length<=CB_OTA_HEADER_BYTES+CB_BOARD_OTA_SLOT_BYTES;
}

static inline bool cb_ota_wire_padded(const uint8_t *field,unsigned width,const char *text){
    const size_t used=strlen(text);
    if(used>=width||memcmp(field,text,used))return false;
    for(size_t i=used;i<width;i++)if(field[i])return false;
    return true;
}

static inline unsigned cb_ota_wire_payload(const uint8_t header[CB_OTA_HEADER_BYTES],unsigned slot_size,
                                           int64_t declared,bool chunked){
    const uint8_t *version=header+CB_OTA_VERSION_OFFSET;
    if(memcmp(header,CB_BOARD_OTA_MAGIC,CB_OTA_LENGTH_OFFSET)||
       !memchr(version,0,CB_BOARD_OTA_VERSION_BYTES)||
       !cb_ota_wire_padded(version,CB_BOARD_OTA_VERSION_BYTES,(const char *)version))return 0;
    const uint8_t *length=header+CB_OTA_LENGTH_OFFSET;
    const uint32_t size=(uint32_t)length[0]|((uint32_t)length[1]<<8)|
        ((uint32_t)length[2]<<16)|((uint32_t)length[3]<<24);
    if(size<1024||size>slot_size||(!chunked&&declared!=CB_OTA_HEADER_BYTES+size))return 0;
    return size;
}

static inline bool cb_ota_wire_image(const uint8_t *image,unsigned bytes,const char *model){
    return bytes>=CB_OTA_IMAGE_MODEL_OFFSET+CB_BOARD_OTA_MODEL_BYTES&&
        !memcmp(image+CB_BOARD_OTA_IMAGE_MARKER_OFFSET,CB_BOARD_OTA_IMAGE_MARKER,sizeof(CB_BOARD_OTA_IMAGE_MARKER)-1)&&
        cb_ota_wire_padded(image+CB_OTA_IMAGE_MODEL_OFFSET,CB_BOARD_OTA_MODEL_BYTES,model);
}
