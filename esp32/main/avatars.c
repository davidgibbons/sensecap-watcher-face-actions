#include "avatars.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "nvs.h"

#include "people.h"

static struct {
    char         name[NAME_LEN];
    volatile bool loaded; // cleared by avatar_save so the next lookup rereads NVS
    lv_img_dsc_t dsc;
} cache[MAX_PEOPLE];

const lv_img_dsc_t *avatar_for(const char *name)
{
    int i = 0;
    while (i < MAX_PEOPLE && cache[i].name[0] && strcmp(cache[i].name, name) != 0) i++;
    if (i == MAX_PEOPLE) return NULL;
    if (!cache[i].loaded) {
        // ponytail: frees a picture LVGL may be drawing if it was replaced mid-frame; one bad frame at worst
        free((void *)cache[i].dsc.data);
        cache[i].dsc = (lv_img_dsc_t){0};
        strlcpy(cache[i].name, name, sizeof(cache[i].name));
        cache[i].loaded = true;
        uint8_t *buf = heap_caps_malloc(AVATAR_BYTES, MALLOC_CAP_SPIRAM);
        if (buf && avatar_read(name, buf)) {
            cache[i].dsc = (lv_img_dsc_t){
                .header    = {.cf = LV_IMG_CF_TRUE_COLOR, .w = AVATAR_PX, .h = AVATAR_PX},
                .data_size = AVATAR_BYTES,
                .data      = buf,
            };
            buf = NULL;
        }
        free(buf);
    }
    return cache[i].dsc.data ? &cache[i].dsc : NULL;
}

bool avatar_read(const char *name, uint8_t *buf)
{
    nvs_handle_t h;
    size_t       len = AVATAR_BYTES;
    if (nvs_open("avatars", NVS_READONLY, &h) != ESP_OK) return false;
    bool ok = nvs_get_blob(h, name, buf, &len) == ESP_OK && len == AVATAR_BYTES;
    nvs_close(h);
    return ok;
}

esp_err_t avatar_save(const char *name, const uint8_t *buf)
{
    nvs_handle_t h;
    esp_err_t    e = nvs_open("avatars", NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = buf ? nvs_set_blob(h, name, buf, AVATAR_BYTES) : nvs_erase_key(h, name);
    if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK;
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK)
        for (int i = 0; i < MAX_PEOPLE; i++)
            if (strcmp(cache[i].name, name) == 0) cache[i].loaded = false;
    return e;
}
