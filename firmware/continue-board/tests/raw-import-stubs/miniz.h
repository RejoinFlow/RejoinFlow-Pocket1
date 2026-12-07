#pragma once
#include "../media-stubs/miniz.h"
#include <zlib.h>
#define mz_crc32 crc32
typedef struct {int level;} tdefl_compressor;
enum {TDEFL_WRITE_ZLIB_HEADER=4096,TDEFL_STATUS_OKAY=0,TDEFL_STATUS_DONE=1,TDEFL_FINISH=4};
static inline int tdefl_init(tdefl_compressor *s,void *callback,void *user,int flags){
    (void)callback;(void)user;(void)flags;s->level=6;return TDEFL_STATUS_OKAY;
}
static inline int tdefl_compress(tdefl_compressor *s,const void *in,size_t *n,void *out,size_t *cap,int finish){
    (void)finish;uLongf length=(uLongf)*cap;
    if(compress2(out,&length,in,(uLong)*n,s->level)!=Z_OK)return -1;
    *cap=length;return TDEFL_STATUS_DONE;
}
