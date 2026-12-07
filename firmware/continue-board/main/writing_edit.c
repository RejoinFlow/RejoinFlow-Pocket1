#include "writing_edit.h"

#include <string.h>

bool cb_writing_load(cb_writing_edit_t *edit, const char *text)
{
    size_t length = strlen(text);
    if (length > CB_WRITING_MAX) return false;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c != '\n' && (c < 32 || c > 126)) return false;
    }
    memset(edit, 0, sizeof(*edit));
    memcpy(edit->text, text, length + 1);
    edit->length = edit->cursor = length;
    return true;
}

void cb_writing_release(cb_writing_edit_t *edit)
{
    memset(edit->held, 0, sizeof(edit->held));
}

static char printable(uint8_t key, bool shift, bool caps_lock)
{
    if (key >= 4 && key <= 29) return (char)((shift != caps_lock ? 'A' : 'a') + key - 4);
    if (key >= 30 && key <= 39) return (shift ? "!@#$%^&*()" : "1234567890")[key - 30];
    if (key == 40 || key == 88) return '\n';
    if (key == 44) return ' ';
    if (key >= 45 && key <= 56 && key != 50)
        return (shift ? "_+{}| :\"~<>?" : "-=[]\\ ;'`,./")[key - 45];
    return 0;
}

static bool remove_at(cb_writing_edit_t *edit, size_t position)
{
    if (position >= edit->length) return false;
    memmove(edit->text + position, edit->text + position + 1, edit->length - position);
    --edit->length;
    return true;
}

static bool handle_key(cb_writing_edit_t *edit, uint8_t key, uint8_t modifiers, bool *save)
{
    const bool ctrl = (modifiers & 0x11) != 0;
    if (modifiers & 0xdd) {
        if (ctrl && !(modifiers & 0xcc) && key == 22) *save = true;
        return false;
    }
    switch (key) {
    case 42:
        if (!edit->cursor) return false;
        return remove_at(edit, --edit->cursor);
    case 57: edit->caps_lock = !edit->caps_lock; return false;
    case 74: edit->cursor = 0; return false;
    case 76: return remove_at(edit, edit->cursor);
    case 77: edit->cursor = edit->length; return false;
    case 79: if (edit->cursor < edit->length) ++edit->cursor; return false;
    case 80: if (edit->cursor) --edit->cursor; return false;
    default: ;
    }
    char c = printable(key, (modifiers & 0x22) != 0, edit->caps_lock);
    if (!c || edit->length == CB_WRITING_MAX) return false;
    memmove(edit->text + edit->cursor + 1, edit->text + edit->cursor,
            edit->length - edit->cursor + 1);
    edit->text[edit->cursor++] = c;
    ++edit->length;
    return true;
}

bool cb_writing_report(cb_writing_edit_t *edit, const uint8_t report[8], bool *save)
{
    *save = false;
    bool changed = false;
    for (unsigned i = 2; i < 8; ++i) {
        if (report[i] >= 1 && report[i] <= 3) return false;
    }
    for (unsigned i = 2; i < 8; ++i) {
        uint8_t key = report[i];
        if (key && !memchr(edit->held, key, sizeof(edit->held)) &&
            !memchr(report + 2, key, i - 2))
            changed |= handle_key(edit, key, report[0], save);
    }
    memcpy(edit->held, report + 2, sizeof(edit->held));
    return changed;
}

static void position(const cb_writing_edit_t *edit, size_t end, unsigned *row, unsigned *column)
{
    *row = *column = 0;
    for (size_t i = 0; i < end; ++i) {
        if (edit->text[i] == '\n') {
            ++*row;
            *column = 0;
        } else {
            if (*column == CB_WRITING_COLUMNS) {
                ++*row;
                *column = 0;
            }
            ++*column;
        }
    }
}

void cb_writing_page(const cb_writing_edit_t *edit, cb_writing_page_t *page)
{
    memset(page, 0, sizeof(*page));
    unsigned cursor_row, cursor_column;
    position(edit, edit->cursor, &cursor_row, &cursor_column);
    unsigned first = cursor_row < CB_WRITING_ROWS ? 0 : cursor_row + 1 - CB_WRITING_ROWS;
    page->cursor_row = cursor_row - first;
    page->cursor_column = cursor_column;
    unsigned row = 0, column = 0;
    for (size_t i = 0; i < edit->length && row < first + CB_WRITING_ROWS; ++i) {
        char c = edit->text[i];
        if (c == '\n') {
            ++row;
            column = 0;
        } else {
            if (column == CB_WRITING_COLUMNS) {
                ++row;
                column = 0;
            }
            if (row >= first + CB_WRITING_ROWS) break;
            if (row >= first) page->lines[row - first][column] = c;
            ++column;
        }
    }
}
