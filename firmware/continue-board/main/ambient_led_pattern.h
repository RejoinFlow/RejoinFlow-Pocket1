#pragma once

#include "record_ui.h"

enum {
    CB_AMBIENT_PIXELS = 5,
    CB_AMBIENT_BYTES = CB_AMBIENT_PIXELS * 3,
    CB_AMBIENT_STEP_MS = 240,
    CB_AMBIENT_WAKE_MS = 160,
    CB_AMBIENT_WAKE_GREEN = 32,
    CB_AMBIENT_DIAGNOSTIC_RGB_LIMIT = 96,
    CB_AMBIENT_LIMIT_MS = 45000,
    CB_AMBIENT_OFF = -1,
    CB_AMBIENT_BOOT = -2,
    CB_AMBIENT_SHUTDOWN = -3,
    CB_AMBIENT_FAULT = -4,
    CB_AMBIENT_WAKE = -5,
    CB_AMBIENT_DIAGNOSTIC = -6,
    CB_AMBIENT_READING = -7,
    CB_AMBIENT_READING_BRIGHT = -8
};

typedef struct {
    char question[CB_ID];
    uint32_t started_at;
    bool started;
    bool finished;
} cb_ambient_thinking_t;

static inline bool cb_ambient_ai_running(const cb_record_ui_t *ui)
{
    /* record_ui's fifth wait label is for ai.state == running. */
    enum { AI_RUNNING_STAGE = 5 };
    return ui->ask && ui->card && ui->follow && ui->focused &&
           !ui->history && !ui->actions && !ui->failure && !ui->offline_notice &&
           ui->phase >= CB_UI_RECEIVED && ui->phase != CB_UI_FAILED &&
           ui->service_stage == AI_RUNNING_STAGE && ui->ai_pending && !ui->ai_streaming;
}

/* Call only with a known observation. A transiently busy UI lock is not
 * evidence that the current recording changed. */
static inline int cb_ambient_thinking(cb_ambient_thinking_t *state,
                                      const char *question, bool running, uint32_t now)
{
    if (!question || !question[0]) {
        state->finished = state->started;
        return CB_AMBIENT_OFF;
    }
    if (strcmp(state->question, question)) {
        *state = (cb_ambient_thinking_t){0};
        size_t length = strlen(question);
        if (length >= sizeof(state->question)) return CB_AMBIENT_OFF;
        memcpy(state->question, question, length + 1);
    }
    if (state->finished) return CB_AMBIENT_OFF;
    if (!running) {
        state->finished = state->started;
        return CB_AMBIENT_OFF;
    }
    if (!state->started) {
        state->started = true;
        state->started_at = now;
    }
    uint32_t elapsed = now - state->started_at;
    if (elapsed >= CB_AMBIENT_LIMIT_MS) {
        state->finished = true;
        return CB_AMBIENT_OFF;
    }
    return (int)(elapsed / CB_AMBIENT_STEP_MS % CB_AMBIENT_PIXELS);
}

static inline uint32_t cb_ambient_diagnostic_rgb(uint32_t color, unsigned brightness)
{
    if (brightness > 100) brightness = 100;
    const unsigned red = (color >> 16) & 0xff;
    const unsigned green = (color >> 8) & 0xff;
    const unsigned blue = color & 0xff;
    const unsigned combined = red + green + blue;
    const unsigned divisor = combined > 255 ? combined : 255;
    /* Round white in whole PWM steps, then share the same total across hues. */
    const unsigned white = (brightness * (CB_AMBIENT_DIAGNOSTIC_RGB_LIMIT / 3) + 99) / 100;
    const unsigned budget = 3 * white;
    return ((red * budget / divisor) << 16) |
           ((green * budget / divisor) << 8) |
           (blue * budget / divisor);
}

static inline void cb_ambient_render(uint8_t frame[CB_AMBIENT_BYTES], int pattern)
{
    memset(frame, 0, CB_AMBIENT_BYTES);
    if (pattern >= 0 && pattern < CB_AMBIENT_PIXELS) {
        /* One soft blue pixel. The data order is GRB. */
        frame[3 * pattern] = 2;
        frame[3 * pattern + 2] = 8;
    } else if (pattern == CB_AMBIENT_WAKE) {
        /* Short top-key or wake feedback stays on one green pixel. */
        frame[0] = CB_AMBIENT_WAKE_GREEN;
    } else if (pattern == CB_AMBIENT_BOOT || pattern == CB_AMBIENT_SHUTDOWN) {
        bool boot = pattern == CB_AMBIENT_BOOT;
        for (unsigned i = 0; i < CB_AMBIENT_PIXELS; ++i) {
            frame[3 * i] = boot ? 5 : 2;
            frame[3 * i + 1] = 8;
            frame[3 * i + 2] = boot ? 2 : 0;
        }
    }
}
