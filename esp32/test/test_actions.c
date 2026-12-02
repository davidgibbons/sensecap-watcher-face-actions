// Host test for main/actions.c:
//   cc -Wall -Imain -I$IDF_PATH/components/json/cJSON test/test_actions.c main/actions.c \
//      $IDF_PATH/components/json/cJSON/cJSON.c -o /tmp/ta && /tmp/ta
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "actions.h"

int main(void)
{
    action_t a[MAX_BUTTONS + 1];
    assert(actions_for("Alice", false, a, MAX_BUTTONS) == 0); // nothing sent yet

    assert(actions_set("{\"actions\":["
                       "{\"id\":\"laundry\",\"label\":\"Start laundry\",\"people\":[\"alice\",\"Bob\"]},"
                       "{\"id\":\"hello\"},"
                       "{\"id\":\"arrive\",\"mode\":\"auto\",\"people\":[\"Alice\"]}]}"));
    // Names match case-insensitively; label defaults to the id.
    int n = actions_for("Alice", false, a, MAX_BUTTONS);
    assert(n == 2 && strcmp(a[0].label, "Start laundry") == 0 && strcmp(a[1].label, "hello") == 0);
    n = actions_for("Alice", true, a, MAX_BUTTONS);
    assert(n == 1 && strcmp(a[0].id, "arrive") == 0);
    // "people" limits who sees it; no "people" means everyone.
    n = actions_for("Carol", false, a, MAX_BUTTONS);
    assert(n == 1 && strcmp(a[0].id, "hello") == 0);
    assert(actions_for("Carol", true, a, MAX_BUTTONS) == 0);
    // max is respected.
    assert(actions_for("Alice", false, a, 1) == 1);

    // Bad input leaves the old list in place.
    assert(!actions_set("not json"));
    assert(!actions_set("{\"actions\":[{\"label\":\"no id\"}]}"));
    assert(!actions_set("{\"actions\":[{\"id\":\"x\",\"people\":\"Alice\"}]}"));
    assert(actions_for("Carol", false, a, MAX_BUTTONS) == 1);

    // An empty list clears it.
    assert(actions_set("{\"actions\":[]}") && actions_for("Alice", false, a, MAX_BUTTONS) == 0);
    puts("actions ok");
    return 0;
}
