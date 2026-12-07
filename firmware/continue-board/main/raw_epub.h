#pragma once
#include <stdbool.h>
#include <stddef.h>
/* seek/read and chapter callbacks may yield for recording or shutdown */
typedef bool (*cb_epub_read_t)(void *,size_t,void *,size_t);
typedef bool (*cb_epub_chapter_t)(void *,char *,size_t);
enum { CB_EPUB_AUTHOR_BYTES=96 };
/* NULL chapter reads metadata only; NULL author skips author extraction. */
const char *cb_raw_epub(size_t bytes,void *context,cb_epub_read_t read_at,cb_epub_chapter_t chapter,
                        char author[CB_EPUB_AUTHOR_BYTES]);
