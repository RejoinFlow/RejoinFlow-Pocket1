#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Internal portable driver; logical pixels use the shared CTF2 profile.
 * No GPIO, rail, or SPI ownership is acquired until the board adapter permits it. */
enum { UC8279_WIDTH = 528, UC8279_HEIGHT = 792,
       UC8279_RAM_WIDTH = 792, UC8279_RAM_HEIGHT = 528,
       UC8279_STRIDE = 66, UC8279_FRAME_BYTES = 52272,
       UC8279_MAX_DU = 10, UC8279_MAX_FULL = 6, UC8279_MAX_ACTIVATIONS = 24 };
typedef struct {
    void *context;
    bool (*write)(void *, bool data, const uint8_t *, size_t);
    bool (*reset)(void *, bool high);
    int (*busy)(void *); /* 0 active, 1 idle, negative I/O failure */
    uint64_t (*now_ms)(void *);
    void (*delay_ms)(void *, unsigned);
} uc8279_io_t;
typedef enum { UC8279_FAILED = 0, UC8279_UNCHANGED, UC8279_FULL, UC8279_DU, UC8279_SUPERSEDED } uc8279_result_t;
typedef enum {
    UC8279_GC_NONE, UC8279_GC_COLD, UC8279_GC_RETAINED, UC8279_GC_PERIODIC,
    UC8279_GC_LARGE_CHANGE, UC8279_GC_EXPLICIT, UC8279_GC_TRANSITION
} uc8279_gc_reason_t;
typedef struct {
    uint64_t reset_registers_ms, baseline_write_ms, frame_write_ms;
    uint64_t power_on_ms, waveform_busy_ms, power_off_ms;
    unsigned frame_write_bytes;
    uc8279_gc_reason_t gc_reason;
} uc8279_timings_t;
typedef struct {uint16_t x0,x1,y0,y1;} uc8279_window_t;
typedef struct {
    uc8279_io_t io;
    /* Check before warm partial I/O and again before activation. False preserves physical ink. */
    bool (*refresh_current)(void *);
    void *refresh_context;
    uint8_t *baseline;
    uint8_t *row_buffer; /* Optional board-owned scratch for consecutive controller rows. */
    size_t row_buffer_bytes;
    bool initialized, baseline_valid, fault;
    bool clean_transition; /* Request a GC waveform on the next changed image. */
    bool force_full; /* Explicit full-refresh diagnostic, even for identical pixels. */
    bool retained_ink; /* Board opt-in after verified idle shutdown; baseline bytes survive in MCU RAM. */
    bool retained_prepared; /* Known old ink loaded without activation; never a valid DU baseline. */
    bool power_off_after_update; /* Business opt-in: park analog drive, retain controller RAM. */
    bool analog_on; /* Command/BUSY bookkeeping, not a physical voltage measurement. */
    bool continuous_session; /* Business lifetime: periodic GC, no bench count cutoff. */
    bool pixel_change_threshold; /* Opt-in business UI; default diagnostic byte policy unchanged. */
    bool partial_window_updates, window_dirty; /* Business opt-in; canceled NEW writes need repair. */
    bool full_window_du; /* Keep the DU waveform and synchronize both banks over the full address space. */
    uc8279_window_t pending_window; /* NEW RAM written without a confirmed refresh. */
    unsigned du_since_gc, full_activations, activations;
    uc8279_timings_t timings; /* Most recent prepare/display; elapsed command/BUSY time, not optical timing. */
} uc8279_driver_t;
typedef struct {
    uc8279_result_t mode; /* FULL = GC; FAILED means invalid/unusable input. */
    uc8279_gc_reason_t gc_reason;
    bool needs_init;
    bool turnover_required; /* Adapter must verify rail-off before constructing a new session. */
    int changed_bytes; /* -1 when there is no valid physical baseline. */
    uc8279_window_t window; /* Controller coordinates, X aligned to bytes. */
} uc8279_plan_t;
/* Pure shared plan: no I/O, baseline changes, counter reset or budget consumption. */
uc8279_plan_t uc8279_plan(const uc8279_driver_t *, const uint8_t *, size_t);
void uc8279_construct(uc8279_driver_t *, uc8279_io_t, uint8_t *baseline);
/* Rotation is an explicit candidate mapping; verify physical top-left markers. */
bool uc8279_rotate_cw(const uint8_t *portrait, size_t length, uint8_t *ram, size_t capacity);
bool uc8279_initialize(uc8279_driver_t *);
/* Opt-in retained ink only: load both banks without 0x12, then park analog
 * power. Unknown/cold ink is rejected without I/O. First content remains GC. */
bool uc8279_prepare_retained(uc8279_driver_t *);
uc8279_result_t uc8279_display(uc8279_driver_t *, const uint8_t *, size_t);
bool uc8279_sleep(uc8279_driver_t *);
void uc8279_invalidate(uc8279_driver_t *);
