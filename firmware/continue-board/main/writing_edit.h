#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CB_WRITING_MAX = 768, CB_WRITING_COLUMNS = 27, CB_WRITING_ROWS = 16 };

typedef struct {
    char text[CB_WRITING_MAX + 1];
    size_t length, cursor;
    uint8_t held[6];
    bool caps_lock;
} cb_writing_edit_t;

typedef struct {
    char lines[CB_WRITING_ROWS][CB_WRITING_COLUMNS + 1];
    unsigned cursor_row, cursor_column;
} cb_writing_page_t;

bool cb_writing_load(cb_writing_edit_t *edit, const char *text);
void cb_writing_release(cb_writing_edit_t *edit);
bool cb_writing_report(cb_writing_edit_t *edit, const uint8_t report[8], bool *save);
void cb_writing_page(const cb_writing_edit_t *edit, cb_writing_page_t *page);
