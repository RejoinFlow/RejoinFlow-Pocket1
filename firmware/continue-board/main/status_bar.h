#pragma once
#include "app.h"
typedef struct { bool power_known,usb,battery,charging; int percent; char clock[32],date[16]; int weekday; } cb_status_bar_t;
void cb_status_bar_poll(void);
bool cb_status_bar_update_power_locked(void);
bool cb_status_bar_due(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_status_bar_clock_only_locked(void);
#endif
bool cb_status_bar_cover_due(void);
void cb_status_bar_shown_locked(void);
void cb_status_bar_frame(uint8_t *);
void cb_status_bar_connection(uint8_t *,int,unsigned);
void cb_status_bar_usb_locked(cJSON *);

void cb_status_bar_theme(uint8_t *,unsigned);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_status_bar_wake_hint(uint8_t *);
#endif

void cb_status_bar_compact_content(uint8_t *);
void cb_status_bar_compact(uint8_t *,int,unsigned,unsigned);
void cb_status_bar_restore_canvas(uint8_t *);
