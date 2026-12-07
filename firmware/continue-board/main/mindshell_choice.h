#pragma once
#include "cJSON.h"
#include "text_card.h"
#include "policy.h"
typedef enum {CB_CHOICE_REPLY_QUEUED,CB_CHOICE_REPLY_RUNNING,CB_CHOICE_REPLY_LOADING,CB_CHOICE_REPLY_FAILED} cb_choice_reply_t;
typedef struct {
 cJSON *value;char recording[CB_ID];unsigned cursor,epoch,drawn,shown,body_shown;uint32_t selected;
 bool body,voice,pending,submitted,error,body_end_drawn,body_end_shown;
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_choice_reply_t reply;
 unsigned elapsed;
#endif
} cb_choice_t;
typedef enum {CB_CHOICE_NONE,CB_CHOICE_REDRAW,CB_CHOICE_SUBMIT} cb_choice_event_t;
void cb_choice_clear(cb_choice_t *);
bool cb_choice_accept(cb_choice_t *,const cJSON *,const char *);
bool cb_choice_task_accept(cb_choice_t *,const cJSON *,const char *);
bool cb_choice_draw(cb_choice_t *,cb_text_card_t *,uint8_t *);
void cb_choice_shown(cb_choice_t *);
bool cb_choice_body_first(const cb_choice_t *);
void cb_choice_body_hint(const cb_choice_t *,cb_text_card_t *,uint8_t *);
void cb_choice_body_drawn(cb_choice_t *,bool);
cb_choice_event_t cb_choice_key(cb_choice_t *,const char *);
cJSON *cb_choice_request(cb_choice_t *,const char *);
void cb_choice_result(cb_choice_t *,bool,bool);
void cb_choice_voice_context(const cb_choice_t *,cb_context_t *);
