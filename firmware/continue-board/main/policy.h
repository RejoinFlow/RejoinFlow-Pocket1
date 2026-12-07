#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
enum { CB_MAX_MS=60000, CB_RATE=16000, CB_PCM_BYTES=1920000,
       CB_SLOTS=3, CB_FRAME_BYTES=52272, CB_FRAME_WIRE_BYTES=52280,
       CB_MAX_PAGES=32, CB_BUNDLE_MAX=2900000, CB_CHUNK_BYTES=32000,
       CB_SIDE_LONG_MS=350, CB_LONG_MS=550, CB_ID=81, CB_REVISION=129 };
enum { CB_READING = -10, CB_LOCAL_SPARK = -11, CB_LOCAL_SPARK_LIST = -12 };
typedef enum { CB_PTT=0, CB_TOGGLE=1, CB_SWITCH=2 } cb_mode_t;
typedef enum { CB_HOME=0, CB_INSPIRATION=1, CB_THINKING=2, CB_CUSTOM1=3, CB_CUSTOM2=4, CB_CUSTOM3=5, CB_CUSTOM4=6, CB_AI=7, CB_OC=8 } cb_page_kind_t;
#ifdef CB_BOARD_V3_NON_TOUCH
/* The cloud workspace assigns custom1 to the read-only Zhihu connector. */
static inline bool cb_workspace_explore(uint32_t layout){
    for(unsigned order=layout&0xffffu;order;order>>=4)
        if((order&15u)==CB_CUSTOM1)return true;
    return false;
}
#endif
static inline bool cb_capture_oc(const char *frame){return !strcmp(frame,"action-oc")||!strcmp(frame,"record-oc");}
#define CB_KANSHAN_CAPTURE_FRAME "action-kanshan"
static inline bool cb_capture_ask(const char *frame){return !strcmp(frame,"action-ai")||!strcmp(frame,CB_KANSHAN_CAPTURE_FRAME)||cb_capture_oc(frame);}
typedef struct {
    char kind[12], thread_id[CB_ID], reply_id[CB_ID], frame_id[CB_ID], revision[CB_REVISION];
    bool time_known;
    uint64_t monotonic_ms;
} cb_context_t;
typedef struct {
    char id[CB_ID], thread_id[CB_ID], message_id[CB_ID];
    uint8_t appearance; /* Former alignment byte at 243; persistent ABI unchanged. */
    cb_page_kind_t page;
    int detail;
    uint32_t organization_version; /* Reuses v1 page alignment padding. */
    cb_context_t context;
} cb_page_t;
enum { CB_THEME_CLOCK=1, CB_THEME_IMAGE=2, CB_THEME_PERCENT=4, CB_THEME_COVER=8, CB_TASK=16, CB_TASK_RUNNING=32, CB_TASK_COMPLETED=64, CB_TASK_BREAK=128 };
typedef struct {
    uint32_t magic, version, count;
    char revision[CB_REVISION], home_id[CB_ID];
    cb_page_t pages[CB_MAX_PAGES];
} cb_bundle_t;
/* V1 cache headers have a spare 32-bit version field. The v6 layout encodes
 * up to four enabled page kinds in reading order without shifting Flash data. */
#define CB_SECTIONS_CACHE 0x60000000u
static inline bool cb_has_sections(const cb_bundle_t *b){
    return b && (b->version & 0xffff0000u)==CB_SECTIONS_CACHE;
}
uint32_t cb_workspace_layout(const cb_bundle_t *);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_workspace_layout_valid(uint32_t);
void cb_workspace_layout_set(uint32_t);
#endif
typedef struct {
    bool pressed, armed, active, require_release, waiting_tap, latched, hold_candidate, provisional, deferred, user_locked;
    bool require_hold;
    cb_mode_t mode;
    uint64_t started_ms, pressed_ms, released_ms;
} cb_rec_policy_t;
typedef enum { CB_REC_NONE, CB_REC_START, CB_REC_STOP, CB_REC_COMMIT, CB_REC_DISCARD, CB_REC_MISSED, CB_REC_USER_LOCK } cb_rec_event_t;
enum { CB_REC_HOLD_MS=180, CB_REC_ACTION_LOCK_MS=800 };
typedef struct {bool pressed,owned,eligible;uint64_t down;} cb_rec_action_t;
typedef struct {cb_rec_event_t event;bool consumed;} cb_rec_action_result_t;
bool cb_id_valid(const char *text);
bool cb_hash_valid(const char *text);
bool cb_writing_workflow_token_valid(const char *token);
bool cb_writing_workflow_freeze(cb_context_t *,const char *token);
bool cb_receipt_matches(const char *id, size_t bytes, const char *hash,
                        const char *got_id, const char *status, size_t got_bytes,
                        const char *got_hash, const char *message_id);
void cb_rec_init(cb_rec_policy_t *, bool pressed);
cb_rec_event_t cb_rec_edge(cb_rec_policy_t *, bool pressed, uint64_t now);
cb_rec_event_t cb_rec_tick(cb_rec_policy_t *, uint64_t now);
bool cb_rec_defer(cb_rec_policy_t *);
cb_rec_event_t cb_rec_resume(cb_rec_policy_t *, bool ready, bool cancel, uint64_t now);
bool cb_rec_mode(cb_rec_policy_t *, cb_mode_t mode);
void cb_rec_finished(cb_rec_policy_t *);
bool cb_rec_action_can_lock(const cb_rec_policy_t *,uint64_t now);
cb_rec_action_result_t cb_rec_action_step(cb_rec_policy_t *,cb_rec_action_t *,bool action_pressed,
    bool owns_capture,bool sampling,bool rec_held,uint64_t now);
int cb_page_find(const cb_bundle_t *, const char *id);
int cb_bundle_home(const cb_bundle_t *);
#ifdef CB_BOARD_V3_NON_TOUCH
#define CB_NATIVE_HOME_FRAME_ID "native-home"
bool cb_native_home_valid(const cb_bundle_t *);
#endif
int cb_reading_column(const cb_bundle_t *,int,const char *,bool);
int cb_navigate(const cb_bundle_t *, int current, const char *key, bool held);
void cb_feedback_frame(uint8_t *,const char *);
bool cb_recording_refusal_notice(const char *);

bool cb_action_notice(const char *notice);
bool cb_action_feedback_current(const char *notice,const char *selected,const char *target,bool recording,bool shutdown);
