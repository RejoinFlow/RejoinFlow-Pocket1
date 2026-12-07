#pragma once
#include <stdbool.h>
#include <stdint.h>
/* A saved address is a preference, never a reason to stop same-owner discovery.
 * A working discovered address wins; retries of a failed saved address are bounded. */
typedef struct {bool failed;uint64_t tried_at;} cb_receiver_route_t;
static inline bool cb_receiver_use_fixed(cb_receiver_route_t *r,bool automatic,bool discovered,uint64_t now){
    if(automatic||discovered)return false;
    if(r->failed&&now>=r->tried_at&&now-r->tried_at<30000)return false;
    r->tried_at=now;return true;
}
