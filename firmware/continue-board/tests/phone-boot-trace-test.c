#include "phone_boot_trace.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 cb_phone_boot_trace_t zero={0};assert(!cb_phone_boot_valid(&zero));
 cb_phone_boot_trace_t valid={.stage=8,.internal_free=90000,.dma_free=82000,.dma_largest=64000};valid.check=cb_phone_boot_checksum(&valid);assert(cb_phone_boot_valid(&valid));
 for(unsigned bit=0;bit<32;bit++){cb_phone_boot_trace_t changed=valid;changed.check^=1u<<bit;assert(!cb_phone_boot_valid(&changed));changed=valid;changed.dma_largest^=1u<<bit;assert(!cb_phone_boot_valid(&changed));}
 cb_phone_boot_trace_t out=valid;out.stage=CB_PHONE_BOOT_STAGES;out.check=cb_phone_boot_checksum(&out);assert(!cb_phone_boot_valid(&out));
 out=valid;out.dma_largest=out.dma_free+1;out.check=cb_phone_boot_checksum(&out);assert(!cb_phone_boot_valid(&out));
 out=valid;out.internal_free=1048577;out.check=cb_phone_boot_checksum(&out);assert(!cb_phone_boot_valid(&out));
 puts("PASS RTC startup trace: layout bounds, corruption, impossible heap values rejected; not authority or proof of current readiness");return 0;
}
