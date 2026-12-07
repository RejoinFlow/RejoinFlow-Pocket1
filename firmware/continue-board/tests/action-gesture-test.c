#include "action_gesture.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 cb_action_gesture_t s={0};assert(cb_action_step(&s,false,0)==CB_ACTION_NONE);
 assert(cb_action_step(&s,true,10)==CB_ACTION_NONE);assert(cb_action_step(&s,false,80)==CB_ACTION_NONE);
 assert(cb_action_step(&s,false,429)==CB_ACTION_NONE);assert(cb_action_step(&s,false,430)==CB_ACTION_SINGLE);
 assert(cb_action_step(&s,false,700)==CB_ACTION_NONE);
 assert(cb_action_step(&s,true,800)==CB_ACTION_NONE);assert(cb_action_step(&s,false,850)==CB_ACTION_NONE);
 assert(cb_action_step(&s,true,950)==CB_ACTION_NONE);assert(cb_action_step(&s,false,1000)==CB_ACTION_DOUBLE);
 assert(cb_action_step(&s,false,1400)==CB_ACTION_NONE);
 assert(cb_action_step(&s,true,1500)==CB_ACTION_NONE);assert(cb_action_step(&s,true,2049)==CB_ACTION_NONE);
 assert(cb_action_step(&s,true,2050)==CB_ACTION_START);assert(cb_action_step(&s,true,7000)==CB_ACTION_NONE);
 assert(cb_action_step(&s,false,7050)==CB_ACTION_STOP);assert(cb_action_step(&s,false,9000)==CB_ACTION_NONE);
 // Second press within the gap remains a double even when released later.
 assert(cb_action_step(&s,true,10000)==CB_ACTION_NONE);assert(cb_action_step(&s,false,10080)==CB_ACTION_NONE);
 assert(cb_action_step(&s,true,10300)==CB_ACTION_NONE);assert(cb_action_step(&s,false,10500)==CB_ACTION_DOUBLE);
 // A late second press delivers the first single, then independently waits for the next single.
 assert(cb_action_step(&s,true,11000)==CB_ACTION_NONE);assert(cb_action_step(&s,false,11080)==CB_ACTION_NONE);
 assert(cb_action_step(&s,true,11480)==CB_ACTION_SINGLE);assert(cb_action_step(&s,false,11550)==CB_ACTION_NONE);assert(cb_action_step(&s,false,11900)==CB_ACTION_SINGLE);
 cb_action_gesture_t boot={0};assert(cb_action_step(&boot,true,0)==CB_ACTION_NONE);assert(cb_action_step(&boot,true,9000)==CB_ACTION_NONE);
 assert(cb_action_step(&boot,false,9100)==CB_ACTION_NONE);
 puts("PASS single/double/hold/release, no trailing click, held-at-boot ignored");
}
