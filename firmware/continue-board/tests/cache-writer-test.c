#include "cache_writer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SECTOR=4096, HEADER=22280, FRAME=52272, SLOT=0x200000, MAGIC=0x43424331 };
static uint8_t flash[2*SLOT],before[2*SLOT],wanted[SLOT],scratch[SECTOR];
static unsigned reads,erases,writes,steps,operations;
static int fail_at=-1;
static bool event(void){return fail_at<0||(int)operations++!=fail_at;}
static bool read_flash(void *ctx,size_t at,void *out,size_t n){
    (void)ctx;assert(at+n<=sizeof(flash));reads++;
    if(!event())return false;
    memcpy(out,flash+at,n);return true;
}
static bool erase_flash(void *ctx,size_t at,size_t n){
    (void)ctx;assert(at%SECTOR==0&&n==SECTOR&&at+n<=sizeof(flash));erases++;
    if(!event())return false;
    memset(flash+at,255,n);return true;
}
static bool write_flash(void *ctx,size_t at,const void *in,size_t n){
    (void)ctx;assert(at+n<=sizeof(flash));writes++;
    if(!event())return false;
    const uint8_t *src=in;
    for(size_t i=0;i<n;i++){assert((flash[at+i]&src[i])==src[i]);flash[at+i]=src[i];}
    return true;
}
static bool step(void *ctx){(void)ctx;steps++;return event();}
static const cb_cache_io_t io={.read=read_flash,.erase=erase_flash,.write=write_flash,.step=step};
static void reset_counts(void){reads=erases=writes=steps=operations=0;fail_at=-1;}
static bool install(unsigned pages){
    if(!erase_flash(NULL,SLOT,SECTOR))return false;
    for(unsigned i=0;i<pages;i++)if(!cb_cache_update(&io,SLOT+HEADER+i*FRAME,wanted+HEADER+i*FRAME,FRAME,scratch))return false;
    if(!cb_cache_update(&io,SLOT+4,wanted+4,HEADER-4,scratch))return false;
    /* Production verifies every full SHA256 after all shared-sector writes. */
    if(memcmp(flash+SLOT+4,wanted+4,HEADER+pages*FRAME-4))return false;
    return write_flash(NULL,SLOT,wanted,4);
}
int main(void){
    memset(flash,0x33,sizeof(flash));memcpy(before,flash,sizeof(flash));
    uint8_t replacement[SECTOR+77];memset(replacement,0x69,sizeof(replacement));
    assert(cb_cache_update(&io,SECTOR-23,replacement,sizeof(replacement),scratch));
    assert(!memcmp(flash,before,SECTOR-23));
    assert(!memcmp(flash+SECTOR-23,replacement,sizeof(replacement)));
    assert(!memcmp(flash+SECTOR-23+sizeof(replacement),before+SECTOR-23+sizeof(replacement),sizeof(flash)-(SECTOR-23+sizeof(replacement))));
    assert(erases==3&&writes==3);
    reset_counts();assert(cb_cache_update(&io,SECTOR-23,replacement,sizeof(replacement),scratch));
    assert(erases==0&&writes==0&&reads==3);
    puts("PASS unaligned spans preserve neighbors; identical bytes perform no erase/write");

    memset(wanted,255,sizeof(wanted));
    for(unsigned i=0;i<32;i++)memset(wanted+HEADER+i*FRAME+1024,(int)i,1200);
    memset(wanted,0,HEADER);uint32_t magic=MAGIC;memcpy(wanted,&magic,4);
    memset(flash,0x7c,SLOT);memcpy(flash+SLOT,wanted,SLOT);
    memcpy(before,flash,sizeof(flash));
    memset(wanted+HEADER+1024,0x5a,90);wanted[120]=1;reset_counts();
    assert(install(32));assert(!memcmp(flash,before,SLOT));
    assert(!memcmp(flash+SLOT,wanted,HEADER+32*FRAME));
    unsigned full=(HEADER+32*FRAME+SECTOR-1)/SECTOR;
    assert(erases<10);
    printf("PASS 32-page single text edit: %u sectors erased versus %u whole-cache sectors; %u bytes programmed (simulation)\n",erases,full,(writes-1)*SECTOR+4);

    /* Inject failure/cancellation at each read, erase, write and yield. No
       partial inactive generation receives magic, and active cache survives. */
    memcpy(flash,before,sizeof(flash));reset_counts();fail_at=100000;assert(install(3));unsigned total=operations;
    for(unsigned cut=0;cut<total;cut++){
        memcpy(flash,before,sizeof(flash));reset_counts();fail_at=(int)cut;
        bool complete=install(3);assert(!complete);assert(!memcmp(flash,before,SLOT));
        uint32_t committed;memcpy(&committed,flash+SLOT,4);
        if(committed==MAGIC)assert(!memcmp(flash+SLOT,before+SLOT,SLOT));
    }
    printf("PASS %u failure/cancellation points retain active cache and never commit partial inactive generation\n",total);
    reset_counts();assert(!cb_cache_update(&io,SIZE_MAX-3,replacement,5,scratch));
    assert(!reads&&!erases&&!writes);puts("PASS overflow rejected before IO");
    assert(!cb_cache_update(&io,0,scratch,4,scratch));
    assert(!cb_cache_update(&io,0,scratch+123,8,scratch));
    assert(!cb_cache_update(&io,SIZE_MAX-2,replacement,1,scratch));
    assert(!reads&&!erases&&!writes);puts("PASS overlapping source/scratch and overflowing final sector rejected before IO");
    return 0;
}
