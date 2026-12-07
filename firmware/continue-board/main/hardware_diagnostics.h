#pragma once
#include "app.h"

typedef enum {
    CB_DIAG_IMU, CB_DIAG_LIGHT, CB_DIAG_COLOR, CB_DIAG_BRIGHTNESS,
    CB_DIAG_HAPTIC, CB_DIAG_PARTIAL, CB_DIAG_FULL, CB_DIAG_ROWS
} cb_diag_row_t;
typedef enum {
    CB_DIAG_NONE, CB_DIAG_WAITING, CB_DIAG_APPLIED, CB_DIAG_BUSY,
    CB_DIAG_UNAVAILABLE, CB_DIAG_DRIVER_ERROR, CB_DIAG_FULL_REQUIRED
} cb_diag_result_t;
typedef struct {
    const char *tf_state, *internal_state;
    int64_t tf_free, internal_free;
} cb_diag_storage_t;
typedef struct {
    uint32_t color;
    unsigned brightness;
    bool enabled;
} cb_diag_light_t;

cb_diag_result_t cb_haptic_test_start(unsigned *,uint64_t deadline);
cb_diag_result_t cb_haptic_test_poll(unsigned);
bool cb_diagnostics_start(void);
void cb_diagnostics_interrupt_light(void);
void cb_diagnostics_report(cJSON *);
void cb_diagnostics_receive(const cJSON *,uint64_t);
void cb_diagnostics_action_locked(cb_diag_row_t);
void cb_diagnostics_view_locked(cb_diag_storage_t *,cb_diag_light_t *,cb_diag_result_t *);
bool cb_diagnostics_display_pending(void);
bool cb_diagnostics_display_take(bool *full);
void cb_diagnostics_display_complete(cb_diag_result_t);
void cb_panel_diagnostics_changed_locked(void);
