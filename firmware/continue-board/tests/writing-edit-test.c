#include "writing_edit.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool send(cb_writing_edit_t *edit, uint8_t mods, uint8_t key, bool *save)
{
    return cb_writing_report(edit, (uint8_t[8]){mods, 0, key}, save);
}

static void tap(cb_writing_edit_t *edit, uint8_t mods, uint8_t key)
{
    bool save;
    send(edit, mods, key, &save);
    send(edit, 0, 0, &save);
}

int main(void)
{
    cb_writing_edit_t edit;
    bool save;
    assert(cb_writing_load(&edit, ""));
    assert(send(&edit, 0, 4, &save));
    assert(!send(&edit, 0, 4, &save)); /* Repeated reports are not key edges. */
    cb_writing_release(&edit);
    assert(send(&edit, 0, 4, &save));
    tap(&edit, 2, 5);
    tap(&edit, 0, 54);
    tap(&edit, 2, 56);
    tap(&edit, 0, 40);
    assert(strcmp(edit.text, "aaB,?\n") == 0);
    tap(&edit, 0, 74);
    tap(&edit, 0, 79);
    tap(&edit, 0, 76);
    tap(&edit, 0, 77);
    tap(&edit, 0, 42);
    assert(strcmp(edit.text, "aB,?") == 0);
    assert(!send(&edit, 1, 22, &save) && save);
    assert(!send(&edit, 8, 7, &save) && !save);
    assert(strcmp(edit.text, "aB,?") == 0);
    tap(&edit, 0, 57);
    tap(&edit, 2, 6);
    tap(&edit, 0, 6);
    assert(strcmp(edit.text, "aB,?cC") == 0);
    assert(!cb_writing_load(&edit, "invalid\x01"));
    assert(strcmp(edit.text, "aB,?cC") == 0);
    assert(cb_writing_load(&edit, "123456789012345678901234567\nnext"));
    cb_writing_page_t page;
    cb_writing_page(&edit, &page);
    assert(page.cursor_row == 1);
    assert(strcmp(page.lines[1], "next") == 0);

    char long_text[CB_WRITING_MAX + 1];
    memset(long_text, 'x', CB_WRITING_MAX);
    long_text[CB_WRITING_MAX] = '\0';
    assert(cb_writing_load(&edit, long_text));
    tap(&edit, 0, 4);
    assert(edit.length == CB_WRITING_MAX);
    cb_writing_page(&edit, &page);
    assert(page.cursor_row == CB_WRITING_ROWS - 1);
    assert(page.cursor_column == CB_WRITING_MAX % CB_WRITING_COLUMNS);
    assert(strlen(page.lines[0]) == CB_WRITING_COLUMNS);
    assert(strlen(page.lines[CB_WRITING_ROWS - 1]) == page.cursor_column);
    puts("Writing editor checks passed");
}
