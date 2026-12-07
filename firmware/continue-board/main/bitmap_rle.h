#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
/* Generated count/value runs. Decode into a caller-owned bounded framebuffer. */
static inline bool cb_bitmap_rle(uint8_t *out,size_t length,const uint8_t *data,size_t size){
 size_t written=0;if(size%2)return false;
 for(size_t i=0;i<size;i+=2){unsigned count=data[i];if(!count||count>length-written)return false;memset(out+written,data[i+1],count);written+=count;}
 return written==length;
}

/* PackBits uses a leading bit for repeats; the other seven bits encode a length minus one. */
static inline bool cb_bitmap_packbits(uint8_t *out,size_t length,const uint8_t *data,size_t size){
    size_t written=0;
    for(size_t i=0;i<size;){
        const uint8_t tag=data[i++];
        const size_t count=(tag&0x7fu)+1u;
        const bool repeat=(tag&0x80u)!=0;
        const size_t encoded=repeat?1:count;
        if(count>length-written||encoded>size-i)return false;
        if(repeat)memset(out+written,data[i],count);
        else memcpy(out+written,data+i,count);
        written+=count;
        i+=encoded;
    }
    return written==length;
}
