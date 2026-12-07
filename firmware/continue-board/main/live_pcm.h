#pragma once
#include "app.h"
#include "reading_context.h"
bool cb_live_start(void);
void cb_live_begin(const cb_record_t *,const char *turn_id,unsigned segment);
void cb_live_feed(const uint8_t *,size_t);
void cb_live_end(bool cancel);
void cb_live_committed(void);
bool cb_live_busy(void);
void cb_live_preview_poll(void);
/* Read-only eligibility; never compose a frame or acknowledge a display. */
bool cb_live_preview_ready(void);
bool cb_live_text_expected(void);
bool cb_live_preview_frame(uint8_t *,const char *recording_id);
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
bool cb_live_spark_excerpt(uint8_t *frame,unsigned top,const char owner[65],const char *recording_id);
void cb_live_spark_persist_locked(const char owner[65],const char *id);
#endif
void cb_live_preview_shown(bool);
void cb_live_status(cJSON *);
unsigned cb_live_feedback(void);

void cb_live_begin_reading(const cb_record_t *,const char *,unsigned,const cb_frozen_reading_t *);

void cb_live_service_config(const cJSON *config);

bool cb_live_preview_key(const char *,bool);

/* Original audio is eligible only after local commit/readback. */
void cb_live_persisted(int,const cb_record_t *,const cb_record_extra_t *,const cb_frozen_reading_t *);
bool cb_live_saved_poll(const char *owner,cb_record_t *);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_live_forget_saved(const char *recording_id);
#endif

unsigned cb_live_answer_revision(const char *recording_id);
bool cb_live_answer_result(const cJSON *result);

/* Prepare transport only; no audio or remote work until gesture confirmation. */
void cb_live_prepare(void);
#ifdef CB_BOARD_V3_NON_TOUCH
/* Call after explicit navigation into Sparks, outside cb_lock. */
void cb_live_prepare_sparks(void);
bool cb_live_spark_prepare_active(void);
#endif
void cb_live_http_yield(void);
/* Radio lease: the live worker closes its own idle socket before BLE starts.
 * Active captures retain their normal completion path; the lease may time out. */
void cb_live_radio_pause(bool paused);
bool cb_live_radio_paused(void);
bool cb_live_park_grace(void);
bool cb_live_status_parked(void);
bool cb_live_status_exchange(const cJSON *,uint64_t,cJSON **);

bool cb_live_card_query(char *,size_t,int *);
bool cb_live_card_result(const cJSON *,int);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_live_request_spark_locked(const char owner[65],const char *recording,const char *message,const char *thread);
bool cb_live_spark_card_result(const cJSON *,int,unsigned);
bool cb_live_spark_text_seen(const char owner[65],const char *id);
bool cb_live_spark_history_current_locked(unsigned);
bool cb_live_spark_cold_query(unsigned session,char *query,size_t capacity,int *page);
bool cb_live_resume_oc_locked(const cb_context_t *,const char *,const char *);
bool cb_live_resume_kanshan_locked(const cb_context_t *,const char *,const char *);
#endif
bool cb_live_card_pending(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_live_oc_choice_following(const char *recording);
#endif
bool cb_live_card_refresh_needed(void);
bool cb_live_card_supported(void);
bool cb_live_choice_key(const char *,bool);
cJSON *cb_live_choice_request(void);
void cb_live_choice_result(const char *,int);
void cb_live_choice_voice_context_locked(cb_context_t *);
void cb_live_question_status_locked(cJSON *);
void cb_live_question_hidden_locked(void);
