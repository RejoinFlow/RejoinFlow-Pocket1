#ifndef CONTINUE_KEY_STATE_H
#define CONTINUE_KEY_STATE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    KEY_EVENT_NONE,
    KEY_EVENT_SHORT,
    KEY_EVENT_LONG,
    KEY_EVENT_SWITCH_ON,
    KEY_EVENT_SWITCH_OFF
} key_event_t;

typedef struct {
    bool maintained;
    bool supports_long;
    bool candidate_pressed;
    bool stable_pressed;
    bool armed;
    bool pending_press;
    bool long_emitted;
    bool short_on_press;
    uint32_t candidate_since_ms;
    uint32_t pressed_since_ms;
    uint32_t debounce_ms;
    uint32_t hold_ms;
} key_state_t;

/* Active-low GPIO must be converted to pressed=true by the caller.
 * Initialization never emits an event. A momentary key held at boot is ignored
 * until a stable release. Set short_on_press after initialization only for
 * momentary keys without long-press semantics; their short event is emitted
 * once when the press becomes stable, never again on release. All intervals
 * are uint32_t wrap-safe, below 2^31 ms.
 */
void key_state_init(key_state_t *state, bool pressed, bool maintained,
                    bool supports_long, uint32_t now_ms,
                    uint32_t debounce_ms, uint32_t hold_ms);
key_event_t key_state_update(key_state_t *state, bool pressed, uint32_t now_ms);

#endif
