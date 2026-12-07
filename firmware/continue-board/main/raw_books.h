#pragma once
#include <stdbool.h>
#include "reading_context.h"
#include "media.h"
void cb_raw_scan_request(void);
void cb_raw_shelf_opened(void);
void cb_raw_local_step(void);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_raw_usb_index_status(cJSON *out);
bool cb_raw_sharp_font_ready(void);
bool cb_raw_native_title_locked(uint8_t *bitmap,const char *title);
enum { CB_RAW_SYSTEM_FONT_READY = 1u << 2 };
unsigned cb_raw_sharp_fonts_ready(void);
/* Returns the native size rendered, or zero when the original frame is kept.
   Awaiting records verified-layout candidates blocked only by an unavailable atlas. */
unsigned cb_raw_sharp_page_locked(uint8_t *frame,const uint8_t *original,const char *excerpt,
                                  unsigned typography,bool fullscreen,bool *custom,unsigned *awaiting);
void cb_raw_sharp_font_invalidate_locked(void);
#endif
/* Upload is armed only by the author's explicit on-screen action. */
bool cb_raw_upload_request(const char *name,const char *book,const char *source_revision);
bool cb_raw_legacy_request(cb_media_t,const cJSON *edition);
void cb_raw_upload_step(void);
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
void cb_raw_upload_media_changed_locked(void);
#endif
const char *cb_raw_status(void);
const char *cb_raw_import_status(void);
const char *cb_raw_font_state(void);
bool cb_raw_position(const cb_frozen_reading_t *);
