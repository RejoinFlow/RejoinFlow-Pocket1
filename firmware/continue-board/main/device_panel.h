#pragma once
#include "app.h"
bool cb_panel_start(void);
bool cb_panel_active(void);
bool cb_panel_handoff_active(void);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_panel_focus_open(void);
#endif
bool cb_panel_key(const char *,bool,bool);
void cb_panel_handoff(const cb_page_t *,const char *);
static inline bool cb_panel_note_source(const cb_page_t *source){
 if(source->appearance&CB_TASK)return false;
 const char *id=source->thread_id;
 size_t prefix=!strncmp(id,"local_focus_",12)?12:!strncmp(id,"focus_",6)?6:0;
 return !(prefix&&strlen(id)==prefix+48&&strspn(id+prefix,"0123456789abcdef")==48);
}
void cb_panel_cancel(void);
void cb_panel_status_locked(cJSON *);
void cb_panel_input_status_locked(cJSON *);
bool cb_panel_capture_context(cb_context_t *);
unsigned cb_panel_revision(void);
unsigned cb_panel_frame(uint8_t *);
bool cb_panel_picker(unsigned rev);
void cb_panel_shown_locked(unsigned);
void cb_panel_recording_hint(uint8_t *);
void cb_panel_lan_receipt(const char *operation_id,const char *state);
