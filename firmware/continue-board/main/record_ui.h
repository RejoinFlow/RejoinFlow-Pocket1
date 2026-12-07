#pragma once
#include "app.h"
#include "focus_session.h"
#include <string.h>
typedef enum {CB_UI_NONE,CB_UI_STARTING,CB_UI_RECORDING,CB_UI_SAVING,CB_UI_SAVED,CB_UI_RECEIVED,CB_UI_TEXT_READY,CB_UI_FAILED} cb_ui_phase_t;
typedef enum {CB_OFFLINE_NONE, CB_OFFLINE_QUEUED, CB_OFFLINE_LOCAL, CB_OFFLINE_RECEIVER, CB_TRANSCRIPT_PENDING} cb_offline_notice_t;
typedef enum {CB_REC_REPEAT_NONE,CB_REC_REPEAT_WAIT,CB_REC_REPEAT_MISSED} cb_rec_repeat_t;
typedef enum {CB_WRITE_NONE,CB_WRITE_QUEUED,CB_WRITE_WRITTEN,CB_WRITE_BLOCKED} cb_writing_state_t;
enum { CB_UI_AI_INVALID_TOOL = 13 };
typedef struct {cb_ui_phase_t phase;cb_offline_notice_t offline_notice;bool card,actions,follow,focused,waiting_hint,history,wait_elapsed,ask,oc,new_oc,restored_oc,new_spark,reading,reading_full_review,append_note,native_card,ai_pending,ai_streaming,continuation,compact_text,writing_requested,home_spark,home_local,lock_available,user_locked,action_lock,back_after_save,zhihu,kanshan;uint64_t released_at;unsigned spark_history,revision,result_version,failure,ai_seconds,service_stage;char id[CB_ID],stamp[40],message[CB_ID],thread[CB_ID];cb_rec_repeat_t repeat;cb_writing_state_t writing_state;} cb_record_ui_t;
bool cb_record_ui_writing_needs_result(const cb_record_ui_t *);
static inline bool cb_record_ui_retry_eligible(const cb_record_ui_t *ui){
    return ui->ask&&!ui->oc&&ui->card&&ui->follow&&ui->focused&&!ui->actions&&!ui->history&&
           ui->phase==CB_UI_TEXT_READY&&ui->failure>=3&&ui->failure!=5;
}
bool cb_record_ui_retry_current_locked(const cJSON *);
void cb_record_ui_writing_frame(uint8_t *,const cb_record_ui_t *);
void cb_record_ui_writing_shown_locked(const cb_record_ui_t *);
static inline bool cb_record_ui_conversation(const cb_record_ui_t *ui){return ui->card&&ui->ask&&ui->follow&&!ui->failure;}
static inline bool cb_record_ui_receipt_card(const cb_record_ui_t *ui,const char *verified_id){
    return ui->phase>=CB_UI_RECEIVED&&ui->phase<=CB_UI_TEXT_READY&&ui->card&&ui->follow&&ui->focused&&
        !ui->native_card&&!ui->ask&&!ui->reading&&!ui->history&&!ui->actions&&!ui->failure&&
        ui->id[0]&&!strcmp(ui->id,verified_id);
}
/* All *_locked calls require cb_lock; the snapshot and capture hook acquire it. */
void cb_record_ui_begin_locked(const cb_record_t *,const char *message_id);
void cb_record_ui_keep_reading_locked(void);
void cb_record_ui_reading_capture(uint8_t *,cb_ui_phase_t,bool latched);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_lock_feedback_locked(bool available,bool locked);
void cb_record_ui_action_lock_feedback_locked(bool available,bool locked);
void cb_record_ui_user_lock_frame(uint8_t *,const cb_record_ui_t *ui);
#endif
void cb_record_ui_discard_locked(void);
void cb_record_ui_state_locked(const char *);
bool cb_record_ui_repeat_locked(cb_rec_repeat_t);
bool cb_record_ui_browse_locked(void);
bool cb_record_ui_open_saved_local_locked(void);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_home_live_locked(const char *recording);
bool cb_record_ui_foreground_spark_locked(const char *recording);
bool cb_record_ui_defer_back_locked(void);
bool cb_record_ui_finish_back_locked(bool durable);
#endif
int cb_record_ui_bind_results_locked(const cJSON *,const cb_bundle_t *);
int cb_record_ui_note_return_locked(const cb_bundle_t *);
int cb_record_ui_bind_locked(const cb_bundle_t *);
bool cb_record_ui_result_locked(const cJSON *);
bool cb_record_ui_offline_locked(const char *id, cb_offline_notice_t notice, bool has_text, bool unsaved);
void cb_record_ui_offline_shown_locked(const cb_record_ui_t *drawn);
void cb_record_ui_tabs(uint8_t *frame,cb_page_kind_t page);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_workspace_tabs(uint8_t *frame,uint32_t layout,const uint8_t *cached_strip,int active);
#endif
void cb_record_ui_reading_tab(uint8_t *,uint32_t layout,const uint8_t *cached_strip);
void cb_record_ui_home_tabs(uint8_t *);
void cb_record_ui_native_home(uint8_t *,unsigned,const cb_bundle_t *);
#ifdef CB_BOARD_V3_NON_TOUCH
enum {
    CB_HOME_CARDS_TOP=352, CB_HOME_CARDS_BOTTOM=788,
    CB_HOME_SPARK_RULE=503, CB_HOME_BOOK_RULE=665,
    CB_HOME_REMINDER_TOP=393, CB_HOME_REMINDER_ROWS=96,
    CB_HOME_BOOK_TOP=555, CB_HOME_BOOK_ROWS=100,
    CB_HOME_NEXT_LABEL_TOP=681, CB_HOME_NEXT_TOP=718,
};
void cb_record_ui_home_cover(uint8_t *,bool kanshan);
void cb_record_ui_home_rails(uint8_t *,unsigned slot);
void cb_record_ui_home_fallback(uint8_t *,unsigned slot);
void cb_record_ui_key_guide(uint8_t *);
void cb_record_ui_power_cover(uint8_t *,bool booting);
void cb_record_ui_shutdown_hint(uint8_t *);
void cb_record_ui_local_spark_menu(uint8_t *,unsigned,bool,bool);
void cb_record_ui_spark_wait(uint8_t *,unsigned,bool);
void cb_record_ui_focus_home(uint8_t *,bool);
void cb_record_ui_focus_frame(uint8_t *,const cb_focus_session_t *,unsigned,unsigned,uint64_t);
#endif
void cb_record_ui_reading_notes(uint8_t *,unsigned);
void cb_record_ui_reading_saved(uint8_t *,bool);
void cb_record_ui_offline_frame(uint8_t *frame, cb_offline_notice_t notice);
bool cb_record_ui_expire_locked(const char *id,bool unsaved);
bool cb_record_ui_take_late_wake_locked(void);
void cb_record_ui_idle_locked(void);
void cb_record_ui_navigation_intent_locked(void);
bool cb_record_ui_key_locked(const char *key,bool held);
void cb_record_ui_oc_menu_locked(const cb_context_t *);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_resume_spark_locked(const char *recording,const char *message,const char *thread);
void cb_record_ui_resume_oc_locked(const cb_context_t *,const char *,const char *);
#endif
void cb_record_ui_actions_shown_locked(const cb_record_ui_t *);
void cb_record_ui_note_glass_locked(const char *recording);
#ifdef CB_BOARD_V3_NON_TOUCH
static inline bool cb_record_ui_reading_draining(const cb_record_ui_t *ui,bool stopping,bool sampling){
    return ui->reading&&ui->card&&ui->phase>=CB_UI_SAVING&&ui->phase<CB_UI_FAILED&&stopping&&!sampling;
}
bool cb_record_ui_reading_wait_locked(void);
bool cb_record_ui_zhihu_current_locked(const char *question);
void cb_record_ui_reading_text_locked(const char *id);
bool cb_record_ui_reading_continue_locked(void);
const char *cb_record_ui_reading_available_locked(void);
void cb_record_ui_reading_review_shown_locked(const cb_record_ui_t *drawn,bool split,bool text_shown);
void cb_record_ui_reading_review(uint8_t *frame,const cb_record_ui_t *ui,bool upload,bool wifi,bool split,bool text_shown);
bool cb_record_ui_reading_preview_locked(const char *id);
void cb_record_ui_reading_delivery(uint8_t *frame,const cb_record_ui_t *ui,bool upload,bool wifi);
#endif
void cb_record_ui_text_layout_locked(unsigned version);
void cb_record_ui_note_status_locked(cJSON *);
bool cb_record_ui_handoff_locked(cb_page_t *source,char revision[CB_REVISION]);
void cb_record_ui_actions_frame(uint8_t *,bool ask,bool oc);
cb_record_ui_t cb_record_ui_snapshot(void);
cb_record_ui_t cb_record_ui_snapshot_locked(void);
void cb_record_ui_capturing(void);
void cb_record_ui_preview_changed_locked(void);
int cb_record_ui_list_base(const cb_bundle_t *,const cb_record_ui_t *);
bool cb_record_ui_action_locked(void);
void cb_record_ui_list_frame(uint8_t *,const cb_record_ui_t *,unsigned cached_rows);
void cb_record_ui_frame(uint8_t *,const cb_record_ui_t *,bool toggle);
void cb_record_ui_live_hint(uint8_t *,unsigned);
void cb_navigation_hint_frame(uint8_t *);
void cb_standby_frame(uint8_t *);
void cb_ui_ascii_text(uint8_t *,const char *,unsigned,unsigned);

int cb_record_ui_cached_result_locked(const cJSON *,const cb_bundle_t *);

/* Bind only from authenticated create response for this exact active recording. */
bool cb_record_ui_identity_locked(const char *recording_id,const char *message_id);

void cb_record_ui_append_wait(uint8_t *,const cb_record_ui_t *,bool preview);

void cb_record_ui_capture_base(uint8_t *frame);
void cb_record_ui_card_header(uint8_t *frame,bool ask,bool oc);

void cb_record_ui_history_locked(bool);

void cb_record_ui_live_placeholder(uint8_t *,unsigned);

bool cb_record_ui_context_locked(cb_context_t *);
bool cb_record_ui_completion_locked(const cb_page_t *,const char *revision);

/* Newer text/status is coalesced; leaving this canvas still cancels stale work. */
bool cb_record_ui_frame_superseded(const cb_record_ui_t *,const cb_record_ui_t *);

void cb_record_ui_after_hint(uint8_t *,unsigned,bool footer);

bool cb_record_ui_thread_locked(const char *recording_id,const char *thread_id);
bool cb_record_ui_saved_locked(const char *recording_id,const cJSON *receipt);
bool cb_record_ui_ai_context_locked(cb_context_t *);

const char *cb_record_ui_completion_hint_locked(const cb_page_t *,const char *revision);
bool cb_record_ui_ai_thread_locked(const char *thread);
bool cb_record_ui_following_locked(void);
bool cb_record_ui_oc_locked(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_record_ui_kanshan_locked(void);
void cb_record_ui_resume_kanshan_locked(const cb_context_t *,const char *,const char *);
void cb_record_ui_kanshan_frame(uint8_t *frame, bool idle);
#endif

bool cb_record_ui_answer_current_locked(const char *id,const char *question);

bool cb_record_ui_card_current_locked(const char *,const char *);
void cb_record_ui_native_locked(void);
/* Bind the question token only after this exact native card was painted. */
void cb_record_ui_mindshell_shown_locked(const char *);
void cb_record_ui_ai_wait(uint8_t *,const cb_record_ui_t *);
