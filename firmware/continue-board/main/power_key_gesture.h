#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { KEY_RELEASE = 1, KEY_PRESS = 2, KEY_LONG = 4, KEY_SHORT = 8, KEY_MASK = 15 };
enum { CB_POWER_DOUBLE_MS = 350, CB_POWER_RELEASE_GRACE_MS = 100,
       CB_POWER_PRESS_POLL_MS = 600, CB_POWER_QUIET_SHORT_MS = 1000 };

typedef struct { uint32_t started_at; bool active; } cb_power_key_retry_t;

static inline unsigned cb_power_key_poll_ms(cb_power_key_retry_t *retry,
        bool standby, bool unresolved, bool keys_readable, bool gesture_pending, uint32_t now)
{
    if (unresolved) {
        if (!retry->active) *retry = (cb_power_key_retry_t){.started_at=now,.active=true};
        if (now - retry->started_at < 600) return gesture_pending ? 10 : 25;
    } else {
        retry->active = false;
    }
    /* Sample a short confirmation promptly even if the IRQ line failed to
       notify on release, or an auxiliary latch kept it asserted. */
    if (keys_readable && gesture_pending) return 10;
    return standby ? 2000 : 100;
}

typedef enum { CB_POWER_NO_CLICK, CB_POWER_BACK, CB_POWER_HOME } cb_power_click_t;
typedef struct {
    uint32_t first_at, second_at, released_at, pressed_at, completed_at;
    bool fresh_press, pending, second_press, second_released;
} cb_power_gesture_t;

static inline bool cb_power_gesture_pending(const cb_power_gesture_t *gesture, uint32_t now)
{
    return gesture->pending ||
           (gesture->fresh_press && now - gesture->pressed_at < CB_POWER_PRESS_POLL_MS);
}

/* A bus failure alone need not hide an already verified click. A low
 * shared IRQ or uncertain clear can still carry unread gesture evidence. */
static inline bool cb_power_key_can_settle(const cb_power_gesture_t *gesture,
        uint8_t uncertain, bool irq_asserted)
{
    return gesture->pending && !uncertain && !irq_asserted;
}

static inline bool cb_power_gesture_accepts_short(const cb_power_gesture_t *gesture,uint8_t observed,
        bool short_press,uint32_t now){
    const bool quiet=!gesture->pending&&now-gesture->completed_at>=CB_POWER_QUIET_SHORT_MS;
    return short_press&&!(observed&KEY_LONG)&&(gesture->fresh_press||(observed&KEY_PRESS)||quiet);
}

/* PMIC status is W1C. A SHORT latch can arrive with the release or in
 * the next transaction. LONG always takes priority, regardless of edge order. */
static inline cb_power_click_t cb_power_gesture_update(cb_power_gesture_t *gesture,
        uint8_t observed, bool short_press, uint32_t now)
{
    if (observed & KEY_LONG) {
        *gesture = (cb_power_gesture_t){ .completed_at = now };
        return CB_POWER_NO_CLICK;
    }

    bool in_window = gesture->pending && now - gesture->first_at <= CB_POWER_DOUBLE_MS;
    if (observed & KEY_PRESS) {
        gesture->fresh_press = true;
        gesture->pressed_at = now;
        if (in_window && !gesture->second_press) {
            gesture->second_press = true;
            gesture->second_released = false;
            gesture->second_at = now;
        }
    }
    if ((observed & KEY_RELEASE) && gesture->second_press) {
        gesture->second_released = true;
        gesture->released_at = now;
    }
    /* Readback-confirmed SHORT is its own hardware evidence after a
     * quiet interval. A delayed latch near another gesture still needs a
     * separately observed press to prevent duplicate Back/Home actions. */
    if (cb_power_gesture_accepts_short(gesture,observed,short_press,now)) {
        bool double_click = gesture->pending && (in_window || gesture->second_press);
        bool single_click = gesture->pending && !double_click;
        *gesture = (cb_power_gesture_t){ .pending = !double_click, .first_at = now, .completed_at = now };
        return double_click ? CB_POWER_HOME : single_click ? CB_POWER_BACK : CB_POWER_NO_CLICK;
    }
    if (!gesture->pending) return CB_POWER_NO_CLICK;
    if (gesture->second_press) {
        if (!gesture->second_released) {
            /* A missing classification must never turn a held key into a click. */
            if (now - gesture->second_at > 3000) *gesture = (cb_power_gesture_t){ .completed_at = now };
            return CB_POWER_NO_CLICK;
        }
        if (now - gesture->released_at <= CB_POWER_RELEASE_GRACE_MS) return CB_POWER_NO_CLICK;
        gesture->fresh_press = false;
    }
    if (in_window) return CB_POWER_NO_CLICK;
    gesture->pending = false;
    gesture->second_press = false;
    gesture->second_released = false;
    return CB_POWER_BACK;
}
