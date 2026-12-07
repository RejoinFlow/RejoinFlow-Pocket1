#include "retry_policy.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 for(unsigned initial=2000;initial<=5000;initial+=3000){
  cb_retry_t r={0};uint64_t now=0;assert(!cb_retry_remaining(&r,now));
  unsigned expected=initial;
  for(int i=0;i<12;i++){
   cb_retry_defer(&r,now,initial);assert(cb_retry_remaining(&r,now)==expected);
   // Polling/skipped calls do not move the deadline or create catch-up bursts.
   for(unsigned elapsed=0;elapsed<expected;elapsed++)assert(cb_retry_remaining(&r,now+elapsed)==expected-elapsed);
   now+=expected+100000;assert(!cb_retry_remaining(&r,now));expected=expected>=15000?30000:expected*2;
  }
  cb_retry_reset(&r);assert(!cb_retry_remaining(&r,now));cb_retry_defer(&r,now,initial);assert(cb_retry_remaining(&r,now)==initial);
 }
 puts("PASS retry-policy: bounded receiver and association recovery, no catch-up, reset after success/wake");return 0;
}
