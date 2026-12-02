// Host test for main/confirm.h:  cc -I../main test_confirm.c -o /tmp/tc && /tmp/tc
#include <assert.h>
#include <stdio.h>

#include "confirm.h"

static confirm_t c;
static uint32_t  t = 100000;

static void frames(int who, int n, uint32_t every)
{
    for (int i = 0; i < n; i++) {
        t += every;
        confirm_face(&c, who, t);
        confirm_tick(&c, t);
    }
}

static void reset(void)
{
    c = (confirm_t){0};
    t += 60000;
    c.last_frame = t;
}

int main(void)
{
    // Steady frames of one person confirm after CONFIRM_MS, not before.
    reset();
    frames(1, 1, 250); // first frame only starts the count
    frames(1, CONFIRM_MS / 250 - 1, 250);
    assert(c.state == C_CONFIRMING);
    t += 250;
    assert(confirm_face(&c, 1, t) && c.state == C_CONFIRMED && c.who == 1); // reports it once
    t += 250;
    assert(!confirm_face(&c, 1, t));

    // Unrecognised frames pause the count rather than reset it.
    reset();
    frames(2, 9, 250);
    uint32_t before = c.progress_ms;
    frames(WHO_UNKNOWN, 8, 250);
    assert(c.state == C_CONFIRMING && c.progress_ms == before);

    // Someone else takes time away and, if they outweigh, takes over.
    reset();
    frames(1, 5, 250);
    frames(2, 3, 250);
    assert(c.who == 1 && c.progress_ms == 250);
    frames(2, 1, 250);
    assert(c.who == 2 && c.progress_ms == 0);
    frames(2, 1, 250);
    assert(c.who == 2 && c.progress_ms == 250);

    // A long gap counts as at most MAX_STEP_MS.
    reset();
    frames(1, 1, 250);
    frames(1, 1, 2500);
    assert(c.progress_ms == MAX_STEP_MS);

    // Losing the face gives up; so does nobody touching the screen.
    reset();
    frames(1, 4, 250);
    t += LOST_MS + 1;
    confirm_tick(&c, t);
    assert(c.state == C_IDLE);
    reset();
    frames(1, CONFIRM_MS / 250 + 1, 250);
    assert(c.state == C_CONFIRMED);
    t += CONFIRMED_MS + 1;
    confirm_tick(&c, t);
    assert(c.state == C_IDLE);

    // Top half starts; then faces are ignored for QUIET_MS.
    reset();
    frames(1, CONFIRM_MS / 250 + 1, 250);
    assert(confirm_touch(&c, true, t) && c.state == C_STARTED);
    frames(1, STARTED_MS / 250, 250);
    assert(c.state == C_IDLE);
    frames(1, 4, 250);
    assert(c.state == C_IDLE);
    t += QUIET_MS;
    frames(1, 1, 250);
    assert(c.state == C_CONFIRMING);

    // Bottom half counts down to a cancel; a second touch undoes it.
    reset();
    frames(1, CONFIRM_MS / 250 + 1, 250);
    assert(!confirm_touch(&c, false, t) && c.state == C_CANCELLING);
    t += CANCEL_MS - 1;
    confirm_tick(&c, t);
    assert(!confirm_touch(&c, true, t) && c.state == C_CONFIRMED);
    confirm_touch(&c, false, t);
    t += CANCEL_MS;
    confirm_tick(&c, t);
    assert(c.state == C_IDLE);

    puts("confirm ok");
    return 0;
}
