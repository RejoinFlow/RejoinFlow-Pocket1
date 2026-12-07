#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "media.h"

#define CB_SYSTEM_READER_FONT_PATH "books/system-reader-28.bin"

typedef struct {cb_media_t media; unsigned generation;} cb_reader_font_target_t;

bool cb_system_reader_font_ready(void);
const char *cb_system_reader_font_state(void);
bool cb_system_reader_font_target_current(cb_reader_font_target_t target);
bool cb_system_reader_font_verifying(void);
void cb_system_reader_font_download_tick(void);

/* Only the local books worker advances verification. No locks are held by the caller. */
void cb_system_reader_font_verify(void);

/* Verifies a staged file on the same mounted volume. Caller holds no filesystem lock. */
bool cb_system_reader_font_check_file(cb_reader_font_target_t target,const char *path);

/* Reads a glyph from the verified asset. The caller holds cb_fs_lock. */
bool cb_system_reader_font_glyph_locked(uint32_t codepoint,uint8_t glyph[112]);
