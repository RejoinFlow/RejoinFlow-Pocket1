#pragma once
#include "app.h"
void cb_cloud_ui_init(void);
void cb_cloud_ui_receive(const cJSON *);
void cb_cloud_ui_poll(void);
unsigned cb_cloud_ui_version(void);
bool cb_cloud_ui_battery_percent(void);
bool cb_cloud_ui_pending(void);
unsigned cb_cloud_ui_remaining_ms(void);
void cb_cloud_ui_shown_locked(unsigned,const cb_page_t *,const char *);
void cb_cloud_ui_status(cJSON *);
#ifdef CB_BOARD_V3_NON_TOUCH
unsigned cb_cloud_ui_typography(void);
void cb_cloud_ui_typography_status(cJSON *);
#endif
void cb_cloud_ui_freeze_writing_locked(cb_context_t *);
