#include "key_state.h"

void key_state_init(key_state_t *state, bool pressed, bool maintained,
                    bool supports_long, uint32_t now_ms,
                    uint32_t debounce_ms, uint32_t hold_ms)
{
    *state = (key_state_t) {
        .maintained = maintained,
        .supports_long = supports_long,
        .candidate_pressed = pressed,
        .stable_pressed = pressed,
        .armed = !pressed,
        .candidate_since_ms = now_ms,
        .pressed_since_ms = now_ms,
        .debounce_ms = debounce_ms,
        .hold_ms = hold_ms,
    };
}

key_event_t key_state_update(key_state_t *state, bool pressed, uint32_t now_ms)
{
    if (pressed != state->candidate_pressed) {
        state->candidate_pressed = pressed;
        state->candidate_since_ms = now_ms;
    }
    if (state->stable_pressed != state->candidate_pressed &&
        (uint32_t)(now_ms - state->candidate_since_ms) >= state->debounce_ms) {
        state->stable_pressed = state->candidate_pressed;
        if (state->maintained) {
            return state->stable_pressed ? KEY_EVENT_SWITCH_ON : KEY_EVENT_SWITCH_OFF;
        }
        if (state->stable_pressed) {
            state->pending_press = state->armed;
            state->long_emitted = false;
            state->pressed_since_ms = now_ms;
            if (state->short_on_press && !state->supports_long && state->pending_press) {
                state->pending_press = false;
                return KEY_EVENT_SHORT;
            }
        } else {
            const bool emit_short = state->pending_press && !state->long_emitted;
            state->pending_press = false;
            state->armed = true;
            if (emit_short) return KEY_EVENT_SHORT;
        }
    }
    if (!state->maintained && state->supports_long && state->pending_press &&
        state->stable_pressed && state->candidate_pressed && !state->long_emitted &&
        (uint32_t)(now_ms - state->pressed_since_ms) >= state->hold_ms) {
        state->long_emitted = true;
        return KEY_EVENT_LONG;
    }
    return KEY_EVENT_NONE;
}
