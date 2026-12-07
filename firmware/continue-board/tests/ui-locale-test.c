#include "ui_locale.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    assert(!cb_ui_revision_matches(NULL));
#if CB_UI_LOCALE_EN
    assert(!strcmp(CB_UI_LOCALE,"en"));
    assert(cb_ui_revision_matches("en-0123456789abcdef"));
    assert(!cb_ui_revision_matches("0123456789abcdef"));
    assert(!strcmp(CB_UI_QUESTION,"My question"));
#else
    assert(!strcmp(CB_UI_LOCALE,"zh-CN"));
    assert(cb_ui_revision_matches("0123456789abcdef"));
    assert(!cb_ui_revision_matches("en-0123456789abcdef"));
#endif
    puts("PASS firmware locale and cross-language cache rejection");
}
