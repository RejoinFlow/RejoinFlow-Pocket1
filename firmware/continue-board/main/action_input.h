#pragma once
#include "action_gesture.h"
#include "key_state.h"
#include "policy.h"

typedef enum {
    CB_ACTION_SOURCE_NONE,
    CB_ACTION_SOURCE_PHYSICAL,
    CB_ACTION_SOURCE_PAGE_KEYS,
} cb_action_source_t;

typedef struct {
    uint64_t page_down[2];
    unsigned pages, fresh, owned, rec_owned_pages;
    cb_action_source_t source, press_source, tap_source;
    bool physical, chord;
} cb_action_input_t;

typedef struct {
    unsigned suppressed;
    bool pressed;
} cb_action_input_sample_t;

static inline void cb_action_input_init(cb_action_input_t *input, unsigned stable)
{
    *input = (cb_action_input_t){.pages = stable & 3u, .physical = (stable & 4u) != 0};
}

static inline cb_action_input_sample_t cb_action_input_sample(cb_action_input_t *input,
                                                              unsigned stable, uint64_t now)
{
    const unsigned pages = stable & 3u;
    const unsigned new_presses = pages & ~input->pages;
    const bool physical = (stable & 4u) != 0;
    const bool physical_started = physical && !input->physical;
    input->pages = pages;
    input->physical = physical;

    input->fresh = (input->fresh & pages) | new_presses;
    for (unsigned side = 0; side < 2; ++side) {
        if (new_presses & (1u << side)) input->page_down[side] = now;
    }
    const uint64_t left = input->page_down[0], right = input->page_down[1];
    const uint64_t gap = left > right ? left - right : right - left;
    const bool chord_started = input->fresh == 3u && gap <= CB_SIDE_LONG_MS;
    if (chord_started) {
        input->fresh = 0;
        input->owned = 3u;
    }
    input->chord = pages == 3u && (input->chord || chord_started);

    // The source that started this press owns its release. Overlapping input
    // cannot extend it or turn into a second press upon the owner's release.
    switch (input->source) {
    case CB_ACTION_SOURCE_NONE:
        if (physical_started) input->source = CB_ACTION_SOURCE_PHYSICAL;
        else if (chord_started) input->source = CB_ACTION_SOURCE_PAGE_KEYS;
        break;
    case CB_ACTION_SOURCE_PHYSICAL:
        if (!physical) input->source = CB_ACTION_SOURCE_NONE;
        break;
    case CB_ACTION_SOURCE_PAGE_KEYS:
        if (!input->chord) input->source = CB_ACTION_SOURCE_NONE;
        break;
    }

    const cb_action_input_sample_t result = {
        .suppressed = input->owned,
        .pressed = input->source != CB_ACTION_SOURCE_NONE,
    };
    // Include this scan's release event, then free that side for its next press.
    input->owned &= pages;
    return result;
}

/* A debounced chord or physical button may still be logically down during
   release debounce. Only its actual owner can establish a new long press. */
static inline bool cb_action_input_held(const cb_action_input_t *input,unsigned raw)
{
    return input->source==CB_ACTION_SOURCE_PHYSICAL?(raw&4u)!=0:
           input->source==CB_ACTION_SOURCE_PAGE_KEYS&&(raw&3u)==3u;
}

static inline cb_action_event_t cb_action_input_step(cb_action_input_t *input,
        cb_action_gesture_t *gesture,bool pressed,unsigned raw,bool blocked,uint64_t now)
{
    if(!blocked&&gesture->armed&&pressed!=gesture->pressed){
        if(pressed)input->press_source=input->source;
        else if(!gesture->held&&!gesture->second)input->tap_source=input->press_source;
    }
    /* An expired tap can be emitted on a new press. Its source must remain
       separate from the owner of that new press. */
    return cb_action_step_input(gesture,pressed,cb_action_input_held(input,raw),blocked,now);
}

/* Mask page presses that overlap REC admission, including their eventual
   release. An unrelated fresh press works again after both have released. */
static inline unsigned cb_action_input_page_mask(cb_action_input_t *input,
        unsigned chord,unsigned raw,unsigned stable,unsigned previous_stable,bool rec_starting)
{
    const unsigned down=(raw|stable)&3u;
    if(rec_starting)input->rec_owned_pages|=down|(previous_stable&3u);
    const unsigned mask=chord|input->rec_owned_pages;
    input->rec_owned_pages&=down;
    return mask;
}

/* Freeze press semantics before debounce. Changing screens while held cannot
   synthesize another release/long Action for the same physical gesture. */
static inline void cb_action_input_prepare(key_state_t *key,bool pressed,bool home){
 if(pressed&&!key->candidate_pressed&&!key->stable_pressed){key->supports_long=!home;key->short_on_press=home;}
}
