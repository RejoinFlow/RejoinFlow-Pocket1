#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t ends,paused;
    unsigned length;
    bool completed;
} cb_focus_session_t;

static inline unsigned cb_focus_duration(const cb_focus_session_t *session){
    static const unsigned minutes[]={25,45,15};
    return minutes[session->length];
}
static inline uint64_t cb_focus_remaining(const cb_focus_session_t *session,uint64_t now){
    return session->ends?(session->ends>now?session->ends-now:0):session->paused;
}
static inline void cb_focus_update(cb_focus_session_t *session,uint64_t now){
    if(session->ends&&now>=session->ends){
        session->ends=0;
        session->completed=true;
    }
}
static inline void cb_focus_toggle(cb_focus_session_t *session,uint64_t now){
    cb_focus_update(session,now);
    if(session->ends){
        session->paused=session->ends-now;
        session->ends=0;
    }else{
        session->ends=now+(session->paused?session->paused:cb_focus_duration(session)*60000u);
        session->paused=0;
        session->completed=false;
    }
}
static inline void cb_focus_stop(cb_focus_session_t *session){
    *session=(cb_focus_session_t){.length=session->length};
}
