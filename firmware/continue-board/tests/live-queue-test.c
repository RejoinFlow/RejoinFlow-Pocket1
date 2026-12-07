#include "live_queue.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static unsigned le(const uint8_t *p){return p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
int main(void){
 uint8_t *memory=malloc(CB_LIVE_QUEUE_SLOTS*CB_LIVE_WIRE_BYTES),*pcm=malloc(CB_LIVE_MAX_BYTES);assert(memory&&pcm);for(unsigned i=0;i<CB_LIVE_MAX_BYTES;i++)pcm[i]=(uint8_t)(i*17+i/7);
 cb_live_queue_t q;cb_live_queue_init(&q,memory);unsigned sent=0,received=0,seq=0;size_t n;
 /* One minute, irregular DMA reads, interleaved slower consumer, exact bytes. */
 while(sent<CB_LIVE_MAX_BYTES){unsigned bytes=2+((sent*19)%1024);bytes&=~1u;if(bytes>CB_LIVE_MAX_BYTES-sent)bytes=CB_LIVE_MAX_BYTES-sent;assert(cb_live_queue_push(&q,pcm+sent,bytes));sent+=bytes;const uint8_t *p;while((p=cb_live_queue_peek(&q,&n))){assert(n==6408&&le(p)==seq++&&le(p+4)==received/2&&!memcmp(p+8,pcm+received,n-8));received+=(unsigned)n-8;cb_live_queue_consume(&q);}}
 cb_live_queue_end(&q,false);assert(received==CB_LIVE_MAX_BYTES&&seq==300&&q.ended&&!q.failed&&!cb_live_queue_peek(&q,&n));assert(!cb_live_queue_push(&q,pcm,2));
 cb_live_queue_init(&q,memory);assert(cb_live_queue_push(&q,pcm,6414));cb_live_queue_end(&q,false);const uint8_t *p=cb_live_queue_peek(&q,&n);assert(n==6408&&le(p)==0);cb_live_queue_consume(&q);p=cb_live_queue_peek(&q,&n);assert(n==22&&le(p)==1&&le(p+4)==3200&&!memcmp(p+8,pcm+6400,14));cb_live_queue_consume(&q);assert(!cb_live_queue_peek(&q,&n));
 cb_live_queue_init(&q,memory);assert(cb_live_queue_push(&q,pcm,CB_LIVE_QUEUE_SLOTS*6400));uint8_t before[6408];memcpy(before,memory,sizeof(before));assert(!cb_live_queue_push(&q,pcm,2)&&q.failed&&!memcmp(memory,before,sizeof(before)));assert(q.head==CB_LIVE_QUEUE_SLOTS&&q.tail==0);
 cb_live_queue_init(&q,memory);assert(cb_live_queue_push(&q,pcm,32000*12));received=0;seq=0;
 while((p=cb_live_queue_peek(&q,&n))){assert(le(p)==seq++&&le(p+4)==received/2&&!memcmp(p+8,pcm+received,n-8));received+=(unsigned)n-8;cb_live_queue_consume(&q);}assert(received==32000*12&&!q.failed);
 cb_live_queue_init(&q,memory);assert(cb_live_queue_push(&q,pcm,20));cb_live_queue_end(&q,true);assert(q.failed&&q.ended&&!cb_live_queue_peek(&q,&n));
 cb_live_queue_init(&q,memory);assert(!cb_live_queue_push(&q,pcm,3)&&q.failed);
 puts("PASS live queue: 60 s / 300 packets, exact sequence/sample offsets, short final frame, full queue never overwrites, cancellation and malformed PCM fail closed");free(memory);free(pcm);
}
