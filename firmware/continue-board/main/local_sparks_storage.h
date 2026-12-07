#pragma once
#include "app.h"

typedef struct {
    char recording_id[CB_ID], created_at[40], thread_id[CB_ID], message_id[CB_ID];
    uint32_t duration_ms;
    bool awaiting_text;
} cb_local_spark_t;

#ifdef CB_BOARD_V3_NON_TOUCH
enum { CB_LOCAL_SPARK_LIST_ROWS = 4 };
/* One pass locates the selection and counts visible rows. A second copies the
   four-row window while the caller still holds the same filesystem lock. */
unsigned cb_local_spark_list_window_locked(const char owner[65], const char *selected_id,
    cb_local_spark_t rows[CB_LOCAL_SPARK_LIST_ROWS], unsigned *start, unsigned *rank);
typedef enum {
    CB_SPARK_UNVERIFIED, CB_SPARK_QUEUED, CB_SPARK_RUNNING, CB_SPARK_READY,
    CB_SPARK_SILENT, CB_SPARK_FAILED, CB_SPARK_WAIT_MODEL, CB_SPARK_EXCLUDED
} cb_local_spark_result_t;
enum { CB_SPARK_TITLE_ROW_BYTES=56, CB_SPARK_TITLE_HEIGHT=32, CB_SPARK_EXCERPT_HEIGHT=56 };
/* Exact receiver, recording and message scope protects persisted preview art.
   Returned pointers are valid only while holding cb_fs_lock. */
const uint8_t *cb_local_spark_title_locked(const char owner[65], const cb_local_spark_t *row);
const uint8_t *cb_local_spark_excerpt_locked(const char owner[65], const cb_local_spark_t *row);
bool cb_local_spark_preview_store_locked(const char owner[65],const char *id,const uint8_t *ink);
bool cb_local_spark_preview_frame_locked(uint8_t *frame,unsigned top,const char owner[65],const char *id);
/* Choose a complete, verified preview for this owner, including reconciled rows. */
bool cb_local_spark_reminder_ink_locked(const char owner[65], unsigned rotation,const char *after,
                                       const uint8_t **title, const uint8_t **excerpt, char id[CB_ID]);
bool cb_local_spark_result_pending_locked(const char owner[65], const char *id);
bool cb_local_spark_result_terminal_locked(const char owner[65], const char *id);
cb_local_spark_result_t cb_local_spark_result_locked(const char owner[65], const cb_local_spark_t *row);
bool cb_local_spark_probe_locked(const char owner[65], const char *id, uint64_t now);
/* No receiver response was available. Give other visible rows a turn first. */
void cb_local_spark_probe_deferred_locked(const char owner[65], const char *id, uint64_t now);
void cb_local_spark_recheck_link_locked(unsigned link_generation);
/* Check a currently visible cached thread, or a hidden row with exact cached list and detail. */
bool cb_local_spark_probe_cached_locked(const char owner[65], const char *thread_id, uint64_t now, char id[CB_ID]);
/* Caller holds both locks. Only the exact recording/message in the installed revision qualifies. */
int cb_local_spark_cached_detail_locked(const char owner[65], const char *id);
bool cb_local_spark_result_apply_locked(const char owner[65], const char *id, const cJSON *reply,
                                        uint64_t now, bool requested_preview);
/* Caller holds the media guard and cb_fs_lock. Delivered Spark audio stays at its receiver. */
bool cb_local_spark_delete_pending_locked(const char owner[65], const char *id);
bool cb_local_spark_zhihu_locked(const char owner[65],const char *recording,char *question);
#endif

/* Snapshot the active owner before taking cb_fs_lock. All calls below require
   that lock and return copied metadata, never references to an audio slot.
   Resolved history is optional and follows all pending rows. */
bool cb_local_spark_nth_locked(const char owner[65], unsigned n, bool include_history, cb_local_spark_t *out);
bool cb_local_spark_find_locked(const char owner[65], const char *recording_id, bool include_history, cb_local_spark_t *out);
bool cb_local_spark_rank_locked(const char owner[65], const char *recording_id, bool include_history, unsigned *rank);
bool cb_local_spark_step_locked(const char owner[65], const char *recording_id, int direction, bool include_history, cb_local_spark_t *out);
unsigned cb_local_spark_count_locked(const char owner[65], bool include_history);
bool cb_local_spark_pending_thread_locked(const char owner[65], const char *thread_id);
bool cb_local_spark_recent_locked(const char owner[65], uint32_t *duration_ms);
extern unsigned cb_local_spark_recent_revision;
/* Called by the writer only after verified persistence. Takes cb_fs_lock. */
bool cb_local_spark_remember(const cb_record_t *record, const cb_record_extra_t *extra);

bool cb_storage_peek_slot_locked(int slot, cb_record_t *record);
bool cb_storage_extra_locked(int slot, cb_record_extra_t *extra);
bool cb_local_spark_before_ack_locked(const cb_record_t *record, const cb_record_extra_t *extra,
                                     const char owner[65], const cJSON *reply);
/* Return a detail page only for the selected identity, after cache commit. */
int cb_local_spark_reconcile_locked(const char owner[65], const cJSON *manifest,
                                   const cb_bundle_t *bundle, const char *selected_id);
void cb_bundle_reconcile_local_sparks(const cJSON *manifest);
