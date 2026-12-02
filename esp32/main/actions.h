// What a recognised person can do, as sent by Home Assistant:
//
//   {"actions": [{"id": "laundry", "label": "Start laundry", "mode": "confirm", "people": ["Alice"]}]}
//
// "mode" is "confirm" (a button on screen; the default) or "auto" (runs as soon as the
// person is confirmed). "people" limits an action to those names; leave it out for everyone.
// Under app_lock. No ESP-IDF dependencies beyond cJSON, so it is tested on the host
// (test/test_actions.c).
#pragma once
#include <stdbool.h>

#define MAX_BUTTONS 3 // confirm actions shown at once; the top half of the screen fits three
#define MAX_AUTO    8

typedef struct {
    char id[32];
    char label[32];
} action_t;

// Replaces the action list. False (and the old list kept) when json isn't a valid list.
bool actions_set(const char *json);
// This person's auto actions, or their confirm ones. Returns how many were written to out.
int actions_for(const char *name, bool automatic, action_t *out, int max);
