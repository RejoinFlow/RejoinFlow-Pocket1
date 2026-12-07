#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum {CB_ACTION_NONE,CB_ACTION_SINGLE,CB_ACTION_DOUBLE,CB_ACTION_START,CB_ACTION_STOP} cb_action_event_t;
typedef struct {bool pressed,armed,held,pending,second;uint64_t down,up;} cb_action_gesture_t;
static inline cb_action_event_t cb_action_step_input(cb_action_gesture_t *s,bool pressed,
        bool raw_held,bool blocked,uint64_t now){
 if(blocked){
  /* An overlapping press or pending tap belongs to the other mode. Wait
     for a fresh press after release instead of replaying it when unblocked. */
  *s=(cb_action_gesture_t){.pressed=pressed,.armed=!pressed};
  return CB_ACTION_NONE;
 }
 if(!s->armed){if(!pressed)s->armed=true;s->pressed=pressed;return CB_ACTION_NONE;}
 if(pressed!=s->pressed){s->pressed=pressed;
  if(pressed){s->down=now;s->held=false;s->second=s->pending&&now-s->up<=350;if(s->pending&&!s->second){s->pending=false;return CB_ACTION_SINGLE;}}
  else if(s->held){s->held=false;s->pending=false;return CB_ACTION_STOP;}
  else if(s->second){s->pending=false;return CB_ACTION_DOUBLE;}
  else{s->pending=true;s->up=now;}
 }
 /* Do not admit a new hold while its physical release is debouncing. */
 if(pressed&&raw_held&&!s->held&&now-s->down>=550){s->held=true;s->pending=false;return CB_ACTION_START;}
 if(!pressed&&s->pending&&now-s->up>=350){s->pending=false;return CB_ACTION_SINGLE;}
 return CB_ACTION_NONE;
}
static inline cb_action_event_t cb_action_step(cb_action_gesture_t *s,bool pressed,uint64_t now){
 return cb_action_step_input(s,pressed,true,false,now);
}
