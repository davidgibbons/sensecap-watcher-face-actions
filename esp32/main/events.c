#include "events.h"

#include <stdlib.h>

#define EVENTS_KEPT 64

static struct {
    uint32_t seq;
    char    *json;
} ring[EVENTS_KEPT];
static uint32_t last;

void events_push(char *json)
{
    uint32_t slot = ++last % EVENTS_KEPT;
    free(ring[slot].json);
    ring[slot].seq  = last;
    ring[slot].json = json;
}

uint32_t events_last(void) { return last; }

const char *events_get(uint32_t seq)
{
    return seq && ring[seq % EVENTS_KEPT].seq == seq ? ring[seq % EVENTS_KEPT].json : NULL;
}
