// Recent events (face frames, actions) as JSON strings, numbered from 1, for GET /faces.
// All functions are under app_lock.
#pragma once
#include <stdint.h>

void        events_push(char *json); // takes ownership
uint32_t    events_last(void);       // newest sequence number, 0 if none
const char *events_get(uint32_t seq); // NULL once it has been overwritten
