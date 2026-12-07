#pragma once
#include <stdbool.h>

/* Called only by the USB serial console task. */
void cb_usb_tf_books_command(const char *arguments);
void cb_usb_tf_books_tick(void);
bool cb_usb_tf_books_active(void);
bool cb_usb_tf_books_indexing_deferred(void);
