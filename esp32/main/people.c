#include "people.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "mbedtls/base64.h"
#include "nvs.h"

static const char *TAG = "people";

#define NS "faces"

typedef struct {
    char  name[NAME_LEN];
    char  tag[TAG_LEN];
    float emb[EMB_DIM];
} record_t; // as stored in NVS

static struct {
    char     key[8]; // NVS key: "f0".."f31"
    record_t r;
} fp[MAX_PEOPLE];
static int fp_n;

static struct {
    char     who[NAME_LEN]; // empty when not training
    float    sum[EMB_DIM];
    int      got;
    uint32_t started;
} train;

static void normalise(float *v)
{
    float n = 0;
    for (int i = 0; i < EMB_DIM; i++) n += v[i] * v[i];
    n = sqrtf(n);
    if (n > 0)
        for (int i = 0; i < EMB_DIM; i++) v[i] /= n;
}

static float dot(const float *a, const float *b)
{
    float c = 0;
    for (int i = 0; i < EMB_DIM; i++) c += a[i] * b[i];
    return c;
}

// The fingerprint to overwrite: this person's one with the same tag, else fp_n (a new one).
static int find(const char *name, const char *tag)
{
    int i = 0;
    while (i < fp_n && !(tag[0] && strcmp(fp[i].r.name, name) == 0 && strcmp(fp[i].r.tag, tag) == 0)) i++;
    return i;
}

// An NVS key no fingerprint is using. There are MAX_PEOPLE keys, so one is free while fp_n < MAX_PEOPLE.
static void free_key(char *key)
{
    for (int k = 0; k < MAX_PEOPLE; k++) {
        snprintf(key, sizeof(fp[0].key), "f%d", k);
        int i = 0;
        while (i < fp_n && strcmp(fp[i].key, key) != 0) i++;
        if (i == fp_n) return;
    }
}

// Best-scoring fingerprint, skipping those that belong to `skip` (NULL skips none).
static int closest(const char *skip, const float *emb, float *sim)
{
    int best = -1;
    *sim     = -1;
    for (int i = 0; i < fp_n; i++) {
        if (skip && strcmp(fp[i].r.name, skip) == 0) continue;
        float c = dot(emb, fp[i].r.emb);
        if (c > *sim) *sim = c, best = i;
    }
    return best;
}

void people_load(void)
{
    nvs_iterator_t it = NULL;
    for (esp_err_t e = nvs_entry_find(NVS_DEFAULT_PART_NAME, NS, NVS_TYPE_BLOB, &it);
         e == ESP_OK && fp_n < MAX_PEOPLE; e = nvs_entry_next(&it)) {
        nvs_entry_info_t info;
        nvs_entry_info(it, &info);
        nvs_handle_t h;
        if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) break;
        size_t len = sizeof(record_t);
        if (strlen(info.key) < sizeof(fp[0].key) &&
            nvs_get_blob(h, info.key, &fp[fp_n].r, &len) == ESP_OK && len == sizeof(record_t)) {
            strlcpy(fp[fp_n].key, info.key, sizeof(fp[0].key));
            fp[fp_n].r.name[NAME_LEN - 1] = fp[fp_n].r.tag[TAG_LEN - 1] = 0;
            fp_n++;
        }
        nvs_close(h);
    }
    nvs_release_iterator(it);
    ESP_LOGI(TAG, "%d fingerprints enrolled", fp_n);
}

bool decode_emb(const char *b64, float *emb)
{
    int8_t raw[EMB_DIM];
    size_t len = 0;
    if (mbedtls_base64_decode((uint8_t *)raw, sizeof(raw), &len, (const uint8_t *)b64, strlen(b64)) != 0 ||
        len != EMB_DIM)
        return false;
    for (int i = 0; i < EMB_DIM; i++) emb[i] = raw[i];
    normalise(emb);
    return true;
}

int         people_count(void) { return fp_n; }
const char *people_name(int i) { return fp[i].r.name; }
const char *people_tag(int i) { return fp[i].r.tag; }

void people_emb(int i, int8_t *out)
{
    for (int k = 0; k < EMB_DIM; k++) out[k] = (int8_t)lroundf(fp[i].r.emb[k] * 127);
}

int people_match(const float *emb, float *sim)
{
    int best = closest(NULL, emb, sim);
    return *sim >= MATCH_MIN ? best : -1;
}

int people_group(int i)
{
    for (int j = 0; j < i; j++)
        if (strcmp(fp[j].r.name, fp[i].r.name) == 0) return j;
    return i;
}

int people_closest_other(const char *name, const float *emb, float *sim) { return closest(name, emb, sim); }

esp_err_t people_save(const char *name, const char *tag, const float *emb)
{
    int i = find(name, tag);
    if (i == MAX_PEOPLE) return ESP_ERR_NO_MEM;
    if (i == fp_n) free_key(fp[i].key);
    record_t r = {0};
    strlcpy(r.name, name, sizeof(r.name));
    strlcpy(r.tag, tag, sizeof(r.tag));
    memcpy(r.emb, emb, sizeof(r.emb));
    nvs_handle_t h;
    esp_err_t    e = nvs_open(NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_blob(h, fp[i].key, &r, sizeof(r));
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e != ESP_OK) return e;
    fp[i].r = r;
    if (i == fp_n) fp_n++;
    return ESP_OK;
}

bool people_forget(const char *name)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return false;
    int was = fp_n;
    for (int i = fp_n - 1; i >= 0; i--)
        if (strcmp(fp[i].r.name, name) == 0) {
            nvs_erase_key(h, fp[i].key);
            fp[i] = fp[--fp_n];
        }
    nvs_commit(h);
    nvs_close(h);
    return fp_n < was;
}

// ---- Training ------------------------------------------------------------------

bool training_start(const char *name, uint32_t now)
{
    if (fp_n == MAX_PEOPLE || !name[0]) return false;
    strlcpy(train.who, name, sizeof(train.who));
    memset(train.sum, 0, sizeof(train.sum));
    train.got     = 0;
    train.started = now;
    return true;
}

bool        training_active(void) { return train.who[0] != 0; }
const char *training_who(void) { return train.who; }
int         training_pct(void) { return train.got * 100 / TRAIN_SHOTS; }

bool training_frame(const float *emb, char *note, size_t size)
{
    // After a few frames, skip any that don't look like the rest (someone walking past).
    float mean[EMB_DIM];
    memcpy(mean, train.sum, sizeof(mean));
    normalise(mean);
    if (train.got >= 3 && dot(mean, emb) < TRAIN_AGREE) return false;
    for (int i = 0; i < EMB_DIM; i++) train.sum[i] += emb[i];
    if (++train.got < TRAIN_SHOTS) return false;

    normalise(train.sum);
    float sim;
    int   other = people_closest_other(train.who, train.sum, &sim);
    if (other >= 0 && sim >= OTHER_MAX) {
        ESP_LOGW(TAG, "not saving %s: %.2f to %s", train.who, sim, fp[other].r.name);
        snprintf(note, size, "Too like %s, not saved", fp[other].r.name);
    } else {
        esp_err_t e = people_save(train.who, "", train.sum);
        ESP_LOGI(TAG, "trained %s: %s", train.who, esp_err_to_name(e));
        snprintf(note, size, e == ESP_OK ? "Saved %s" : "Couldn't save %s", train.who);
    }
    train.who[0] = 0;
    return true;
}

bool training_expire(uint32_t now)
{
    if (!train.who[0] || now - train.started <= TRAIN_MS) return false;
    train.who[0] = 0;
    return true;
}
