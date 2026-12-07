#pragma once
#include <stdbool.h>
typedef enum {CB_BOOK_UNBOUND,CB_BOOK_CLOUD,CB_BOOK_LAN} cb_book_source_t;

/* Only unpinned general traffic follows the active pairing. A missing
   explicitly selected receiver cannot redirect a book or private upload. */
static inline cb_book_source_t cb_book_route(cb_book_source_t requested,bool cloud,bool lan){
    if(requested==CB_BOOK_CLOUD)return cloud?CB_BOOK_CLOUD:CB_BOOK_UNBOUND;
    if(requested==CB_BOOK_LAN)return lan?CB_BOOK_LAN:CB_BOOK_UNBOUND;
    return cloud?CB_BOOK_CLOUD:lan?CB_BOOK_LAN:CB_BOOK_UNBOUND;
}
