#include "actions.h"

#include <string.h>
#include <strings.h>

#include "cJSON.h"

static cJSON *list; // the "actions" array

static bool valid(const cJSON *a)
{
    const cJSON *id = cJSON_GetObjectItem(a, "id"), *people = cJSON_GetObjectItem(a, "people");
    return cJSON_IsString(id) && id->valuestring[0] && (!people || cJSON_IsArray(people));
}

bool actions_set(const char *json)
{
    cJSON *root = cJSON_Parse(json), *arr = cJSON_DetachItemFromObject(root, "actions");
    cJSON_Delete(root);
    bool   ok = cJSON_IsArray(arr);
    cJSON *a;
    cJSON_ArrayForEach(a, arr) ok = ok && valid(a);
    if (!ok) {
        cJSON_Delete(arr);
        return false;
    }
    cJSON_Delete(list);
    list = arr;
    return true;
}

static bool for_person(const cJSON *a, const char *name)
{
    const cJSON *people = cJSON_GetObjectItem(a, "people"), *p;
    if (!people) return true;
    cJSON_ArrayForEach(p, people) if (cJSON_IsString(p) && strcasecmp(p->valuestring, name) == 0) return true;
    return false;
}

int actions_for(const char *name, bool automatic, action_t *out, int max)
{
    int          n = 0;
    const cJSON *a;
    cJSON_ArrayForEach(a, list) {
        const cJSON *mode = cJSON_GetObjectItem(a, "mode"), *label = cJSON_GetObjectItem(a, "label");
        bool         is_auto = cJSON_IsString(mode) && strcmp(mode->valuestring, "auto") == 0;
        if (n == max || is_auto != automatic || !for_person(a, name)) continue;
        action_t *o = &out[n++];
        strlcpy(o->id, cJSON_GetObjectItem(a, "id")->valuestring, sizeof(o->id));
        strlcpy(o->label, cJSON_IsString(label) ? label->valuestring : o->id, sizeof(o->label));
    }
    return n;
}
