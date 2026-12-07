#pragma once
#include <stdbool.h>

typedef enum {
    CB_READER_IDLE, CB_READER_CUSTOM, CB_READER_FALLBACK, CB_READER_UNSUPPORTED
} cb_reader_display_state_t;

static inline bool cb_reader_typography_valid(unsigned code){
    if(!code)return true;
    unsigned bits=code-1;
    return (bits>>7)<=2&&((bits>>2)&3)<=2;
}
