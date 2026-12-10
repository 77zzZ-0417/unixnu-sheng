#ifndef SHENG_TOUCH_DOZE_H
#define SHENG_TOUCH_DOZE_H

#include <stdint.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

struct touch_doze_state {
    uint64_t last_contact;
    uint64_t last_wake;
    bool asked;
    uint64_t active_since;
    bool active_seen;
};

static inline void touch_doze_contact(struct touch_doze_state *state, uint64_t now)
{
    state->last_contact = now;
    state->asked = false;
    state->active_since = 0;
    state->active_seen = false;
}

enum touch_doze_action {TouchDozeNone, TouchDozeAttempt, TouchDozeWake};

static inline enum touch_doze_action touch_doze_wake(struct touch_doze_state *state, uint64_t now,
                                                      uint64_t doze_after, bool scripted_down)
{
    if (now - state->last_wake >= doze_after) touch_doze_contact(state, now);
    state->last_wake = now;
    if (state->asked) return TouchDozeWake;
    if (!scripted_down && now - state->last_contact >= doze_after) return TouchDozeAttempt;
    return TouchDozeNone;
}

/* Extended wake decision that also detects a controller stuck in active high-rate scanning (e.g.
 * Novatek THP type 4 at ~120 Hz) after doze was previously requested. Doze mode itself (type 2)
 * still emits one frame roughly every 1.4 s (< 3 s), so `now - last_wake >= doze_after` never
 * triggers during normal doze; if the chip later wakes to active scanning without a finger (or
 * drops a doze request), `asked` would otherwise stay latched forever. A full `doze_after` grace
 * window runs from the first active frame so an approaching finger is never pushed back to doze. */
static inline enum touch_doze_action touch_doze_wake_scan(struct touch_doze_state *state, uint64_t now,
                                                           uint64_t doze_after, bool scripted_down,
                                                           bool active_scan)
{
    const enum touch_doze_action base = touch_doze_wake(state, now, doze_after, scripted_down);
    if (base != TouchDozeWake) {
        if (!active_scan) {
            state->active_seen = false;
            state->active_since = 0;
        }
        return base;
    }
    if (!active_scan || scripted_down) {
        state->active_seen = false;
        state->active_since = 0;
        return TouchDozeWake;
    }
    if (!state->active_seen) {
        state->active_seen = true;
        state->active_since = now;
        return TouchDozeWake;
    }
    if (now - state->active_since >= doze_after) return TouchDozeAttempt;
    return TouchDozeWake;
}

static inline void touch_doze_result(struct touch_doze_state *state, uint64_t now, bool success)
{
    if (success) {
        state->asked = true;
        state->active_seen = false;
        state->active_since = 0;
    } else {
        state->asked = false;
        state->last_contact = now;
        state->active_seen = false;
        state->active_since = 0;
    }
}

#endif
