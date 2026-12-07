#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "policy.h"
enum { CB_BUILTIN_HOME=-2, CB_BUILTIN_INSPIRATION=-3, CB_BUILTIN_THINKING=-4,
       CB_BUILTIN_AI=-5, CB_BUILTIN_OC=-6, CB_BUILTIN_EXPLORE=-7 };
static inline bool cb_builtin_request(int index) {
#ifdef CB_BOARD_V3_NON_TOUCH
    if(index==CB_BUILTIN_EXPLORE)return true;
#endif
    return index<=CB_BUILTIN_HOME&&index>=CB_BUILTIN_OC;
}
static inline cb_page_kind_t cb_builtin_kind(int index) {
#ifdef CB_BOARD_V3_NON_TOUCH
    if(index==CB_BUILTIN_EXPLORE)return CB_CUSTOM1;
#endif
    if(index==CB_BUILTIN_OC)return CB_OC;
    if(index==CB_BUILTIN_AI)return CB_AI;
    return cb_builtin_request(index)?(cb_page_kind_t)(CB_BUILTIN_HOME-index):CB_HOME;
}
typedef enum {
    CB_CONNECTION_UNCONFIGURED, CB_CONNECTION_WIFI_CONNECTING,
    CB_CONNECTION_UNPAIRED, CB_CONNECTION_WAITING,
    CB_CONNECTION_UNAUTHORIZED, CB_CONNECTION_ONLINE
} cb_connection_state_t;
/* pending=4 means unverified/unavailable storage, never a numeric capacity claim. */
typedef struct { cb_connection_state_t state; unsigned pending; bool recording_ready,toggle; } cb_connection_view_t;
typedef struct {
    cb_connection_view_t candidate,shown;
    uint64_t changed_at,last_attempt;
    bool observed,displayed,attempted;
} cb_connection_tracker_t;
void cb_connection_observe(cb_connection_tracker_t *,cb_connection_view_t,uint64_t);
bool cb_connection_due(const cb_connection_tracker_t *,uint64_t);
void cb_connection_attempt(cb_connection_tracker_t *,uint64_t);
void cb_connection_shown(cb_connection_tracker_t *,cb_connection_view_t);
void cb_connection_frame(uint8_t *,cb_connection_view_t);
void cb_home_frame(uint8_t *,cb_connection_view_t);
void cb_builtin_frame(uint8_t *,cb_page_kind_t,cb_connection_view_t);
