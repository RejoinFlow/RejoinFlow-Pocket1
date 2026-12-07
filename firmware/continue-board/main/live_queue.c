#include "live_queue.h"
#include <string.h>
static void le32(uint8_t *out,unsigned n){for(unsigned i=0;i<4;i++)out[i]=(uint8_t)(n>>(8*i));}
void cb_live_queue_init(cb_live_queue_t *q,uint8_t *memory){memset(q,0,sizeof(*q));q->memory=memory;}
static bool publish(cb_live_queue_t *q){
    unsigned head=atomic_load_explicit(&q->head,memory_order_relaxed);
    if(head-atomic_load_explicit(&q->tail,memory_order_acquire)>=CB_LIVE_QUEUE_SLOTS){atomic_store(&q->failed,true);return false;}
    uint8_t *frame=q->memory+(head%CB_LIVE_QUEUE_SLOTS)*CB_LIVE_WIRE_BYTES;
    le32(frame,head);le32(frame+4,(unsigned)(q->total-q->partial)/2);
    q->sizes[head%CB_LIVE_QUEUE_SLOTS]=(unsigned)q->partial+8;q->partial=0;
    q->queued_ms[head%CB_LIVE_QUEUE_SLOTS]=q->clock_ms?(uint32_t)q->clock_ms():0;
    atomic_store_explicit(&q->head,head+1,memory_order_release);return true;
}
bool cb_live_queue_push(cb_live_queue_t *q,const uint8_t *data,size_t n){
    if(!q->memory||!data||(n&1)||atomic_load(&q->ended)||atomic_load(&q->failed)||n>CB_LIVE_MAX_BYTES-q->total){atomic_store(&q->failed,true);return false;}
    while(n){
        unsigned head=atomic_load_explicit(&q->head,memory_order_relaxed);
        if(head-atomic_load_explicit(&q->tail,memory_order_acquire)>=CB_LIVE_QUEUE_SLOTS){atomic_store(&q->failed,true);return false;}
        size_t count=CB_LIVE_PCM_BYTES-q->partial;if(count>n)count=n;
        memcpy(q->memory+(head%CB_LIVE_QUEUE_SLOTS)*CB_LIVE_WIRE_BYTES+8+q->partial,data,count);
        q->partial+=count;q->total+=count;data+=count;n-=count;
        if(q->partial==CB_LIVE_PCM_BYTES&&!publish(q))return false;
    }
    return true;
}
void cb_live_queue_end(cb_live_queue_t *q,bool cancel){
    if(cancel)atomic_store(&q->failed,true);
    if(!atomic_load(&q->failed)&&q->partial)(void)publish(q);
    atomic_store_explicit(&q->ended,true,memory_order_release);
}
const uint8_t *cb_live_queue_peek(cb_live_queue_t *q,size_t *size){
    unsigned tail=atomic_load_explicit(&q->tail,memory_order_relaxed);
    if(tail==atomic_load_explicit(&q->head,memory_order_acquire))return NULL;
    *size=q->sizes[tail%CB_LIVE_QUEUE_SLOTS];return q->memory+(tail%CB_LIVE_QUEUE_SLOTS)*CB_LIVE_WIRE_BYTES;
}
void cb_live_queue_consume(cb_live_queue_t *q){atomic_fetch_add_explicit(&q->tail,1,memory_order_release);}
