// Who-is-it confirmation, driven by face frames, touches and the clock.
// No hardware or RTOS dependencies so it can be tested on the host (esp32/test/test_confirm.c).
//
// A known face must be seen for CONFIRM_MS in total before we trust it. Frames of the
// same person add the time since the previous frame; frames of someone else take it
// away; unrecognised faces (turned away, too small) pause the count. Once confirmed,
// touching an action runs it and touching Cancel starts a CANCEL_MS countdown that
// another touch undoes.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CONFIRM_MS      5000  // agreeing time before we say who it is
#define MAX_STEP_MS     1000  // longest gap between frames that still counts as seeing them
#define LOST_MS         3000  // no face this long while confirming: give up
#define CONFIRMED_MS    30000 // nobody touched the screen: give up
#define CANCEL_MS       3000
#define STARTED_MS      5000  // how long "Thanks" stays up
#define QUIET_MS        10000 // ignore faces after starting or cancelling, so it doesn't restart at once

#define WHO_UNKNOWN (-1)      // a face, but not one we recognise

typedef enum { C_IDLE, C_CONFIRMING, C_CONFIRMED, C_CANCELLING, C_STARTED } cstate_t;

typedef struct {
    cstate_t state;
    int      who;         // candidate or confirmed person
    uint32_t progress_ms; // C_CONFIRMING: agreeing time so far
    uint32_t last_frame;  // time of the previous face frame
    uint32_t since;       // when the current state began
    uint32_t quiet_until;
} confirm_t;

static inline void confirm_go(confirm_t *c, cstate_t s, uint32_t now)
{
    c->state = s;
    c->since = now;
}

// A frame with a face in it. who is a person id or WHO_UNKNOWN. Returns true when it
// just confirmed c->who.
static inline bool confirm_face(confirm_t *c, int who, uint32_t now)
{
    uint32_t gap  = now - c->last_frame;
    uint32_t step = gap < MAX_STEP_MS ? gap : MAX_STEP_MS;
    c->last_frame = now;
    if ((int32_t)(now - c->quiet_until) < 0) return false;

    if (c->state == C_IDLE && who != WHO_UNKNOWN) {
        c->who         = who;
        c->progress_ms = 0;
        confirm_go(c, C_CONFIRMING, now);
    } else if (c->state == C_CONFIRMING && who != WHO_UNKNOWN) {
        if (who == c->who) {
            c->progress_ms += step;
            if (c->progress_ms >= CONFIRM_MS) {
                confirm_go(c, C_CONFIRMED, now);
                return true;
            }
        } else if (c->progress_ms > step) {
            c->progress_ms -= step;
        } else {
            c->who         = who; // the other person has outweighed the candidate
            c->progress_ms = 0;
        }
    }
    return false;
}

// Call often; handles every timeout.
static inline void confirm_tick(confirm_t *c, uint32_t now)
{
    uint32_t in_state = now - c->since;
    switch (c->state) {
    case C_CONFIRMING:
        if (now - c->last_frame > LOST_MS) confirm_go(c, C_IDLE, now);
        break;
    case C_CONFIRMED:
        if (in_state > CONFIRMED_MS) confirm_go(c, C_IDLE, now);
        break;
    case C_CANCELLING:
    case C_STARTED:
        if (in_state >= (c->state == C_STARTED ? STARTED_MS : CANCEL_MS)) {
            c->quiet_until = now + QUIET_MS;
            confirm_go(c, C_IDLE, now);
        }
        break;
    default:
        break;
    }
}

// Ignore faces until `until` (e.g. while a message is on screen).
static inline void confirm_quiet(confirm_t *c, uint32_t until) { c->quiet_until = until; }

// A touch on an action (run) or on Cancel. Returns true when the action should run.
static inline bool confirm_touch(confirm_t *c, bool run, uint32_t now)
{
    if (c->state == C_CONFIRMED) {
        confirm_go(c, run ? C_STARTED : C_CANCELLING, now);
        return run;
    }
    if (c->state == C_CANCELLING) confirm_go(c, C_CONFIRMED, now); // changed their mind
    return false;
}
