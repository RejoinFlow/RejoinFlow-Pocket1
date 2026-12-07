#include "ambient_led_pattern.h"
#include <assert.h>
#include <stdio.h>

static void test_current_question(void)
{
    cb_record_ui_t ui = {
        .ask = true, .card = true, .follow = true, .focused = true,
        .phase = CB_UI_RECEIVED, .service_stage = 5, .ai_pending = true
    };
    assert(cb_ambient_ai_running(&ui));
    ui.service_stage = 4;
    assert(!cb_ambient_ai_running(&ui));
    ui.service_stage = 5;
    ui.ai_streaming = true;
    assert(!cb_ambient_ai_running(&ui));
    ui.ai_streaming = false;
    ui.offline_notice = CB_OFFLINE_QUEUED;
    assert(!cb_ambient_ai_running(&ui));
    ui.offline_notice = CB_OFFLINE_NONE;
    ui.failure = 2;
    assert(!cb_ambient_ai_running(&ui));
    ui.failure = 0;
    ui.focused = false;
    assert(!cb_ambient_ai_running(&ui));
    ui.focused = true;
    ui.phase = CB_UI_SAVED;
    assert(!cb_ambient_ai_running(&ui));
}

static void test_chase_lifetime(void)
{
    cb_ambient_thinking_t state = {0};
    uint32_t start = UINT32_MAX - 125;
    assert(cb_ambient_thinking(&state, "first", false, start - 20) == CB_AMBIENT_OFF);
    assert(cb_ambient_thinking(&state, "first", true, start) == 0);
    assert(cb_ambient_thinking(&state, "first", true, start + 239) == 0);
    assert(cb_ambient_thinking(&state, "first", true, start + 240) == 1);
    assert(cb_ambient_thinking(&state, "first", true, start + 960) == 4);
    assert(cb_ambient_thinking(&state, "first", true, start + 1200) == 0);
    assert(cb_ambient_thinking(&state, "first", true, start + 44999) >= 0);
    assert(cb_ambient_thinking(&state, "first", true, start + 45000) == CB_AMBIENT_OFF);
    assert(cb_ambient_thinking(&state, "first", true, start + 45500) == CB_AMBIENT_OFF);
    assert(cb_ambient_thinking(&state, "second", true, 50000) == 0);
    assert(cb_ambient_thinking(&state, "second", false, 50200) == CB_AMBIENT_OFF);
    assert(cb_ambient_thinking(&state, "second", true, 50400) == CB_AMBIENT_OFF);
    assert(cb_ambient_thinking(&state, "third", true, 50410) == 0);
    assert(cb_ambient_thinking(&state, NULL, false, 50420) == CB_AMBIENT_OFF);
    assert(cb_ambient_thinking(&state, "third", true, 50500) == CB_AMBIENT_OFF);
}

static void test_frames(void)
{
    uint8_t frame[CB_AMBIENT_BYTES];
    for (unsigned step = 0; step < CB_AMBIENT_PIXELS; ++step) {
        cb_ambient_render(frame, (int)step);
        for (unsigned i = 0; i < CB_AMBIENT_PIXELS; ++i) {
            assert(frame[3 * i] == (i == step ? 2 : 0));
            assert(frame[3 * i + 1] == 0);
            assert(frame[3 * i + 2] == (i == step ? 8 : 0));
        }
    }

    cb_ambient_render(frame, CB_AMBIENT_BOOT);
    for (unsigned i = 0; i < CB_AMBIENT_PIXELS; ++i) {
        assert(frame[3 * i] == 5);
        assert(frame[3 * i + 1] == 8);
        assert(frame[3 * i + 2] == 2);
    }
    cb_ambient_render(frame, CB_AMBIENT_SHUTDOWN);
    for (unsigned i = 0; i < CB_AMBIENT_PIXELS; ++i) {
        assert(frame[3 * i] == 2);
        assert(frame[3 * i + 1] == 8);
        assert(frame[3 * i + 2] == 0);
    }
    cb_ambient_render(frame, CB_AMBIENT_WAKE);
    assert(frame[0] == 32);
    for (unsigned i = 1; i < sizeof(frame); ++i) assert(frame[i] == 0);
    assert(CB_AMBIENT_WAKE_MS > 0 && CB_AMBIENT_WAKE_MS <= 200);
    cb_ambient_render(frame, CB_AMBIENT_OFF);
    for (unsigned i = 0; i < sizeof(frame); ++i) assert(frame[i] == 0);
}

static void test_diagnostics_brightness(void)
{
    assert(cb_ambient_diagnostic_rgb(0xffffff, 0) == 0);
    assert(cb_ambient_diagnostic_rgb(0x000000, 100) == 0);
    assert(cb_ambient_diagnostic_rgb(0xffffff, 1) == 0x010101);
    assert(cb_ambient_diagnostic_rgb(0xff0000, 25) == 0x180000);
    assert(cb_ambient_diagnostic_rgb(0x00ff00, 50) == 0x003000);
    assert(cb_ambient_diagnostic_rgb(0x0000ff, 75) == 0x000048);
    assert(cb_ambient_diagnostic_rgb(0xff0000, 100) == 0x600000);
    assert(cb_ambient_diagnostic_rgb(0xffffff, 100) == 0x202020);
    assert(cb_ambient_diagnostic_rgb(0x00ffff, 100) == 0x003030);
    assert(cb_ambient_diagnostic_rgb(0x220000, 100) == 0x0c0000);
    assert(cb_ambient_diagnostic_rgb(0xffffff, UINT32_MAX) == 0x202020);

    const uint32_t colors[] = {0xff0000, 0x00ff00, 0x0000ff, 0xffffff,
                               0x00ffff, 0xc06625, 0x7f3f1f, 0x01000f};
    for (unsigned i = 0; i < sizeof(colors) / sizeof(colors[0]); ++i) {
        uint32_t previous = 0;
        for (unsigned percent = 0; percent <= 100; ++percent) {
            uint32_t value = cb_ambient_diagnostic_rgb(colors[i], percent);
            unsigned sum = 0;
            for (unsigned shift = 0; shift < 24; shift += 8) {
                unsigned channel = (value >> shift) & 0xff;
                assert(channel >= ((previous >> shift) & 0xff));
                sum += channel;
            }
            assert(sum <= 96);
            previous = value;
        }
    }
}

int main(void)
{
    test_current_question();
    test_chase_lifetime();
    test_frames();
    test_diagnostics_brightness();
    puts("ambient LED cue, diagnostic PWM budget and GRB frames passed");
    return 0;
}
