#include "board_ota_wire.h"
#include <assert.h>
#include <stdio.h>

int main(void){
    const char v3[]="continue-v3-non-touch", legacy[]="continue-2026-10-18";
    uint8_t header[CB_OTA_HEADER_BYTES]={0};
    uint8_t first[CB_OTA_IMAGE_MODEL_OFFSET+CB_BOARD_OTA_MODEL_BYTES]={0};
    assert(CB_OTA_SIGNED_BYTES==92&&CB_OTA_HEADER_BYTES==156&&CB_OTA_IMAGE_MODEL_OFFSET==296);
    memcpy(header,CB_BOARD_OTA_MAGIC,CB_OTA_LENGTH_OFFSET);
    header[CB_OTA_LENGTH_OFFSET+1]=4;  /* 1024 bytes, little endian. */
    strcpy((char *)header+CB_OTA_VERSION_OFFSET,"1.0.220");
    strcpy((char *)header+CB_OTA_MODEL_OFFSET,v3);
    assert(cb_ota_wire_payload(header,CB_BOARD_OTA_SLOT_BYTES,sizeof(header)+1024,false)==1024);
    assert(cb_ota_wire_payload(header,CB_BOARD_OTA_SLOT_BYTES,0,true)==1024);
    assert(!cb_ota_wire_payload(header,CB_BOARD_OTA_SLOT_BYTES,sizeof(header)+1025,false));
    assert(!cb_ota_wire_payload(header,1023,sizeof(header)+1024,false));
    assert(cb_ota_wire_padded(header+CB_OTA_MODEL_OFFSET,CB_BOARD_OTA_MODEL_BYTES,v3));
    assert(!cb_ota_wire_padded(header+CB_OTA_MODEL_OFFSET,CB_BOARD_OTA_MODEL_BYTES,legacy));
    header[CB_OTA_SIGNED_BYTES-1]=1;
    assert(!cb_ota_wire_padded(header+CB_OTA_MODEL_OFFSET,CB_BOARD_OTA_MODEL_BYTES,v3));
    header[CB_OTA_HASH_OFFSET-1]=1;
    assert(!cb_ota_wire_payload(header,CB_BOARD_OTA_SLOT_BYTES,0,true));
    header[CB_OTA_HASH_OFFSET-1]=0;
    memcpy(header,"CBOTA01\n",CB_OTA_LENGTH_OFFSET);
    assert(!cb_ota_wire_payload(header,CB_BOARD_OTA_SLOT_BYTES,0,true));

    memcpy(first+CB_BOARD_OTA_IMAGE_MARKER_OFFSET,"CBA1",4);
    assert(!cb_ota_wire_image(first,sizeof(first),v3));
    memcpy(first+CB_BOARD_OTA_IMAGE_MARKER_OFFSET,CB_BOARD_OTA_IMAGE_MARKER,sizeof(CB_BOARD_OTA_IMAGE_MARKER)-1);
    strcpy((char *)first+CB_OTA_IMAGE_MODEL_OFFSET,legacy);
    assert(cb_ota_wire_image(first,sizeof(first),legacy));
    assert(!cb_ota_wire_image(first,sizeof(first),v3));
    assert(!cb_ota_wire_image(first,sizeof(first)-1,legacy));
    first[sizeof(first)-1]=1;
    assert(!cb_ota_wire_image(first,sizeof(first),legacy));

    cb_ota_framing_t framing={0};
    assert(!cb_ota_framing_valid(&framing,true,0));  /* IDF treats absent length as chunked. */
    cb_ota_framing_header(&framing,"transfer-encoding","chunked");
    assert(cb_ota_framing_valid(&framing,true,0));
    assert(!cb_ota_framing_valid(&framing,false,0));
    cb_ota_framing_header(&framing,"Content-Length","1180");
    assert(!cb_ota_framing_valid(&framing,true,0));
    framing=(cb_ota_framing_t){0};
    cb_ota_framing_header(&framing,"Content-Length","1180");
    assert(cb_ota_framing_valid(&framing,false,1180));
    assert(!cb_ota_framing_valid(&framing,false,-1));
    cb_ota_framing_header(&framing,"Content-Length","1180");
    assert(!cb_ota_framing_valid(&framing,false,1180));
    framing=(cb_ota_framing_t){0};
    cb_ota_framing_header(&framing,"Transfer-Encoding","gzip, chunked");
    assert(!cb_ota_framing_valid(&framing,true,0));
    puts("PASS OTA v2 wire: size, canonical fields, exact board identity, legacy rejection and checked HTTP framing");
    return 0;
}
