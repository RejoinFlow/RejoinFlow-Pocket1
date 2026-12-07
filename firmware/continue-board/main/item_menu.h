#pragma once
#include <stdbool.h>
typedef enum { CB_MENU_IDLE,CB_MENU_SELECT,CB_MENU_CONFIRM,CB_MENU_WAIT } cb_menu_phase_t;
typedef struct { cb_menu_phase_t phase; unsigned choice,group; bool shown,thinking,creative,cloud,completion,task,running,completed,on_break; } cb_menu_t;
typedef enum {CB_MENU_NONE,CB_MENU_REDRAW,CB_MENU_EXIT,CB_MENU_SUBMIT} cb_menu_event_t;
void cb_menu_open(cb_menu_t *,bool);
const char *cb_menu_notice(const cb_menu_t *);
const char *cb_menu_action(const cb_menu_t *);
cb_menu_event_t cb_menu_key(cb_menu_t *,const char *,bool,bool);
