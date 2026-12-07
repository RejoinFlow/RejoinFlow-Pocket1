#pragma once
#include "app.h"
#include "action_gesture.h"
bool cb_oc_record_context_locked(cb_record_t *record);
void cb_action_dictation_config(const cJSON *);
void cb_action_dictation_status_locked(cJSON *);
bool cb_action_dictation_recording(void);
void cb_action_capture_prepare(bool record);
void cb_action_dictation_start(void);
enum { CB_DICTATION_READY=10, CB_DICTATION_CONFIRM=11, CB_DICTATION_PAUSED=12, CB_DICTATION_RECORDING=13, CB_DICTATION_TRANSCRIBING=14 };
unsigned cb_dictation_tool_locked(void);
bool cb_dictation_lease_locked(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_action_dictation_waiting_locked(const char *visible_id);
typedef struct { unsigned pages; bool locked; } cb_action_hold_input_t;
cb_action_hold_input_t cb_action_hold_keys(bool physical, bool sampling,
                                         unsigned raw, unsigned stable, unsigned prior);
#endif
bool cb_dictation_select_locked(void);
void cb_dictation_exit_locked(void);
void cb_dictation_tool_record(void);
void cb_action_dictation_double(void);
bool cb_action_dictation_action(cb_action_event_t event);
void cb_action_dictation_release(void);
void cb_action_dictation_cancel(void);
void cb_action_dictation_tick(void);
bool cb_action_dictation_preparing_locked(void);
void cb_action_dictation_started_locked(cb_record_t *);
void cb_action_dictation_finished_locked(bool);

void cb_action_ai_start(void);
