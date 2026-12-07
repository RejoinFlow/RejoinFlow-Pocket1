#pragma once
#include "app.h"
#include "reading_context.h"
#include "book_route.h"
void cb_books_init_locked(void);
bool cb_books_add_local_locked(const char *marker,const char *id);
bool cb_books_foreground_pending(void);
void cb_books_shelf_changed(void);
bool cb_books_can_receive_locked(const char *);
void cb_books_step(void);
void cb_books_local_task(void *);
bool cb_books_key(const char *,bool);
bool cb_books_frame_locked(uint8_t *,cb_page_t *,char *);
#ifdef CB_BOARD_V3_NON_TOUCH
#include "display_orientation.h"
const uint8_t *cb_books_workspace_tabs_locked(uint8_t *scratch);
/* Save the latest confirmed page while the caller owns cb_fs_lock, outside cb_lock. */
void cb_books_flush_position_locked(void);
/* Paint the last verified book without I/O. Caller owns cb_fs_lock. */
bool cb_books_home_frame_locked(uint8_t *,unsigned y,char id[CB_ID],char version[CB_REVISION]);
/* Open the exact book displayed on Home, or the shelf for an empty ID. */
bool cb_books_home_open(const char *id,const char *version);
/* Caller owns cb_fs_lock. The cover and all other editions keep their source bitmaps. */
bool cb_books_sample_landscape_locked(uint8_t *,const cb_page_t *,const char *,cb_orientation_t);
#endif
void cb_books_context_locked(cb_record_extra_t *);
void cb_books_suspend(void);
void cb_books_capture_discarded(void);
bool cb_books_return_after_capture_locked(void);
void cb_books_hidden_locked(void);
void cb_books_shown_locked(const cb_page_t *,const char *);
void cb_books_restore_shown_locked(const cb_page_t *,const char *);
void cb_books_note_saved(const cb_record_t *,const cb_record_extra_t *);
void cb_books_status(cJSON *);
#ifdef CB_BOARD_V3_NON_TOUCH
/* Verified TF marker bytes, with room for one NUL. Parsing may compact the buffer. */
cJSON *cb_books_parse_verified_local(char *,size_t,int *);
/* Caller holds cb_fs_lock and has verified the exact marker represented by root. */
bool cb_books_add_verified_local_locked(const char *,const char *,cJSON *,int);
/* Caller holds cb_lock. A null frame only checks eligibility. */
bool cb_books_cached_shelf_locked(uint8_t *,cb_page_t *,char *);
bool cb_books_shelf_refresh_pending_locked(void);
bool cb_books_user_page_pending_locked(void);
void cb_books_shown_split_locked(const cb_page_t *,const char *);
void cb_books_typography_changed_locked(bool redraw);
void cb_books_sharp_atlas_published(void);
/* Caller holds cb_lock. */
extern bool cb_books_chrome_drawing;
void cb_books_immersive_input_locked(void);
bool cb_books_immersive_repaint_locked(bool shown_fullscreen);
void cb_books_typography_status(cJSON *,unsigned applied);
#endif
bool cb_book_source_available(cb_book_source_t);
cJSON *cb_book_request(cb_book_source_t,const char *,const cJSON *,size_t,int *);
cJSON *cb_network_put(const char *,const cJSON *,int *);
cJSON *cb_network_post(const char *,const cJSON *,int *);

void cb_books_error_frame(uint8_t *,cb_page_t *,char *);
/* Caller holds cb_fs_lock; diagnostic positions only advance after display success. */
void cb_books_diagnostics(cJSON *);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_books_usb_reader_timing(cJSON *out);
#endif

void cb_books_nearby_changed(void);

bool cb_books_reading_text(void);
bool cb_books_fullscreen(void);
bool cb_books_cached_reading_locked(const cb_page_t *,const char *);
unsigned cb_books_gesture_page(void);
bool cb_books_gesture_turn(unsigned shown, int direction);

void cb_books_frozen_context(cb_record_extra_t *,cb_frozen_reading_t *);

/* Caller holds cb_lock: used at REC admission before UI can replace the page. */
void cb_books_frozen_context_locked(cb_record_extra_t *,cb_frozen_reading_t *);
