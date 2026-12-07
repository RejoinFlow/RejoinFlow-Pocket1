#include "cache_writer.h"
#include <string.h>

bool cb_cache_update(const cb_cache_io_t *io,size_t offset,const void *source,
        size_t bytes,uint8_t scratch[CB_CACHE_SECTOR_BYTES]){
    if(!io||!io->read||!io->erase||!io->write||!scratch||(!source&&bytes)||offset>SIZE_MAX-bytes)return false;
    /* The sector read would destroy aliased input before comparing it. Current
       production callers provide separate PSRAM source/internal-RAM scratch. */
    uintptr_t source_at=(uintptr_t)source,scratch_at=(uintptr_t)scratch;
    if(bytes&&(source_at>UINTPTR_MAX-bytes||scratch_at>UINTPTR_MAX-CB_CACHE_SECTOR_BYTES||
        (source_at<scratch_at+CB_CACHE_SECTOR_BYTES&&scratch_at<source_at+bytes)))return false;
    const uint8_t *data=source;
    while(bytes){
        if(io->step&&!io->step(io->context))return false;
        size_t base=offset/CB_CACHE_SECTOR_BYTES*CB_CACHE_SECTOR_BYTES;
        if(base>SIZE_MAX-CB_CACHE_SECTOR_BYTES)return false;
        size_t inside=offset-base,n=CB_CACHE_SECTOR_BYTES-inside;
        if(n>bytes)n=bytes;
        if(!io->read(io->context,base,scratch,CB_CACHE_SECTOR_BYTES))return false;
        if(memcmp(scratch+inside,data,n)){
            memcpy(scratch+inside,data,n);
            if(!io->erase(io->context,base,CB_CACHE_SECTOR_BYTES)||
               !io->write(io->context,base,scratch,CB_CACHE_SECTOR_BYTES))return false;
        }
        offset+=n;data+=n;bytes-=n;
    }
    return true;
}
