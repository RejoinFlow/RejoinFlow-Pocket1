#pragma once
#include "app.h"

/* The selected recording identity is protected by cb_lock. */
extern char cb_local_spark_selection[CB_ID];
bool cb_local_spark_navigate(const char *key, bool held);
typedef enum {CB_LOCAL_SPARK_RETRY, CB_LOCAL_SPARK_STALE, CB_LOCAL_SPARK_OPENED} cb_local_spark_open_t;
cb_local_spark_open_t cb_local_spark_after_save(const char *recording_id, unsigned ui_revision);
/* The display owns cb_fs_lock while composing; the identity is snapshotted. */
bool cb_local_spark_frame_locked(uint8_t *frame, const char *recording_id, cb_page_t *page, const char *notice);
#ifdef CB_BOARD_V3_NON_TOUCH
/* Check the reading exit's destination while holding cb_lock. */
bool cb_local_spark_list_target_locked(int index);
/* Prefer the current owner's native list. Both cb_fs_lock and cb_lock held. */
bool cb_local_spark_select_primary_locked(int index, const char owner[65]);
/* Open the shown Home Spark, falling back to the normal Sparks list. */
void cb_local_spark_home_open(const char *recording_id);
bool cb_local_spark_list_frame_locked(uint8_t *frame, const char *selected_id, cb_page_t *page);
/* Poll between frames. The open is tied to one input generation and row. */
bool cb_local_spark_open_pending_locked(void);
void cb_local_spark_resume_open(unsigned storage_wait_ticks);
unsigned cb_display_input_generation_locked(void);
bool cb_display_spark_list_shown_locked(void);
/* Draw cached title and excerpt in the reserved portrait-source band. */
bool cb_local_spark_reminder_frame_locked(uint8_t *frame, unsigned rotation, const char *after, unsigned top, unsigned rows,
                                       char id[CB_ID]);
#ifdef ESP_PLATFORM
/* Use the three last composed rows only while their selection remains current. */
bool cb_local_spark_visible_pending_locked(const char owner[65], const char *selected, bool list);
bool cb_local_spark_visible_probe_locked(const char owner[65], const char *selected, bool list,
                                       bool pending_only, uint64_t now, char id[CB_ID]);
#endif
#endif
/* Server-confirmed percentage, or -1 before this original has a verified cursor. */
int cb_network_upload_percent(const char *recording_id,bool *active);
bool cb_local_spark_cover_locked(uint32_t *duration_ms);
