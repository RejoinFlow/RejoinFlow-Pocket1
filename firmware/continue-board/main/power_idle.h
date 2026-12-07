#pragma once
#include <stdbool.h>
#include "cJSON.h"
bool cb_pm_start(void);
void cb_pm_activity(void);
#ifdef CB_BOARD_V3_NON_TOUCH
/* Debounced hardware input alone rearms automatic Spark follow-up. */
void cb_pm_note_physical_input(void);
unsigned cb_pm_physical_input_generation(void);
#endif
bool cb_pm_idle(void);
/* Stop admitting background requests before draining in-flight work. */
bool cb_pm_standby_pending(void);
bool cb_pm_standby(void);
void cb_pm_work_begin(void);
void cb_pm_work_end(void);
void cb_pm_status(cJSON *);

void cb_pm_cover(void);
