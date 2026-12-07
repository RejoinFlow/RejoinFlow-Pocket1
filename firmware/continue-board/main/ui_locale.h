#pragma once
#include "ui_messages.generated.h"
#include <stdbool.h>
#include <string.h>
/* Locale is fixed by the selected firmware; cache ABI and recordings stay intact. */
static inline bool cb_ui_revision_matches(const char *revision) {
    return revision && (CB_UI_LOCALE_EN ? !strncmp(revision,"en-",3) : strncmp(revision,"en-",3)!=0);
}
