#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {unsigned count,preferred,current,tried;uint64_t since,cooldown[4];bool attempting,paused;} cb_wifi_profile_policy_t;
void cb_wifi_profile_policy_init(cb_wifi_profile_policy_t *,unsigned,unsigned);
void cb_wifi_profile_policy_started(cb_wifi_profile_policy_t *,unsigned,uint64_t);
/* -1 means keep waiting; visibility only prioritizes saved candidates. */
int cb_wifi_profile_policy_next(cb_wifi_profile_policy_t *,uint64_t,bool,bool,bool,bool,unsigned);
