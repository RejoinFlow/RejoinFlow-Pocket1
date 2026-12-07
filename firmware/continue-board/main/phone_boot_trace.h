#pragma once
#include <stdbool.h>
#include <stdint.h>
/* RTC diagnostic, not an authorization or a saved-network receipt. */
typedef struct {uint32_t check,stage,internal_free,dma_free,dma_largest;} cb_phone_boot_trace_t;
enum {CB_PHONE_BOOT_STAGES=13};
static inline uint32_t cb_phone_boot_checksum(const cb_phone_boot_trace_t *v){
 const uint32_t words[]={v->stage,v->internal_free,v->dma_free,v->dma_largest};uint32_t hash=2166136261u;
 for(unsigned i=0;i<4;i++)for(unsigned shift=0;shift<32;shift+=8){hash^=(words[i]>>shift)&255u;hash*=16777619u;}
 return hash^0x43504631u;
}
static inline bool cb_phone_boot_valid(const cb_phone_boot_trace_t *v){
 return v->check&&v->stage>0&&v->stage<CB_PHONE_BOOT_STAGES&&v->internal_free<=1048576u&&
  v->dma_free<=v->internal_free&&v->dma_largest<=v->dma_free&&v->check==cb_phone_boot_checksum(v);
}
