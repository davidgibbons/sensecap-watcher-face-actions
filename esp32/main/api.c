#include "api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "mbedtls/base64.h"
#include "mbedtls/constant_time.h"
#include "mdns.h"

#include "app.h"
#include "avatars.h"
#include "events.h"
#include "people.h"

static const char *TAG = "api";

#define STR_(x) #x
#define STR(x)  STR_(x)

// Every route goes through here, so no handler can forget the token check.
static esp_err_t guarded(httpd_req_t *req)
{
    char got[96] = {0};
    char want[96];
    size_t n = snprintf(want, sizeof(want), "Bearer %s", CONFIG_WFA_API_TOKEN);
    // Constant-time compare so the token can't be guessed byte by byte from timing.
    if (httpd_req_get_hdr_value_str(req, "Authorization", got, sizeof(got)) == ESP_OK && strlen(got) == n &&
        mbedtls_ct_memcmp(got, want, n) == 0)
        return ((esp_err_t (*)(httpd_req_t *))req->user_ctx)(req);
    httpd_resp_set_status(req, "401 Unauthorized");
    return httpd_resp_sendstr(req, "unauthorized\n");
}

// Reads a whole body of 1..size-1 bytes into buf, NUL-terminated.
static bool recv_small(httpd_req_t *req, char *buf, size_t size)
{
    int len = req->content_len;
    if (len <= 0 || len >= (int)size || httpd_req_recv(req, buf, len) != len) return false;
    buf[len] = 0;
    return true;
}

// Query parameter `key`, URL-decoded. Missing gives "".
static bool query_arg(httpd_req_t *req, const char *key, char *out, size_t size)
{
    char q[128];
    out[0] = 0;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) return true;
    esp_err_t e = httpd_query_key_value(q, key, out, size);
    if (e == ESP_ERR_HTTPD_RESULT_TRUNC) return false;
    // httpd_query_key_value leaves %XX escapes in place.
    char *w = out;
    for (const char *r = out; *r; r++) {
        unsigned v;
        if (*r == '%' && sscanf(r + 1, "%2x", &v) == 1 && v) *w++ = v, r += 2;
        else *w++ = *r == '+' ? ' ' : *r;
    }
    *w = 0;
    return true;
}

static bool name_arg(httpd_req_t *req, char *name)
{
    if (query_arg(req, "name", name, NAME_LEN) && name[0]) return true;
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_sendstr(req, "need ?name=, at most 15 bytes\n");
    return false;
}

static esp_err_t faces_get(httpd_req_t *req)
{
    uint32_t after = 0;
    char     q[32], v[16];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "after", v, sizeof(v)) == ESP_OK)
        after = strtoul(v, NULL, 10);

    // Copy out under the lock and send afterwards, so a slow client can't stall the camera or screen.
    xSemaphoreTake(app_lock, portMAX_DELAY);
    size_t size = 3;
    for (uint32_t s = after + 1; s <= events_last(); s++)
        if (events_get(s)) size += strlen(events_get(s)) + 32;
    char  *out = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    size_t len = 0;
    if (out) {
        len = snprintf(out, size, "[");
        for (uint32_t s = after + 1; s <= events_last(); s++)
            if (events_get(s))
                len += snprintf(out + len, size - len, "%s{\"seq\":%lu,\"event\":%s}", len > 1 ? "," : "",
                                (unsigned long)s, events_get(s));
        len += snprintf(out + len, size - len, "]");
    }
    xSemaphoreGive(app_lock);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_send(req, out, len);
    free(out);
    return ret;
}

static esp_err_t at_post(httpd_req_t *req)
{
    char cmd[128];
    if (!recv_small(req, cmd, sizeof(cmd)) || strncmp(cmd, "AT+", 3) != 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "body must be one AT+ command under 128 bytes\n");
    }
    cmd[strcspn(cmd, "\r\n")] = 0;
    char *reply = NULL;
    if (himax_at(cmd, &reply) != ESP_OK) {
        httpd_resp_set_status(req, "504 Gateway Timeout");
        return httpd_resp_sendstr(req, "no reply from Himax\n");
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_sendstr(req, reply ? reply : "{}");
    free(reply);
    return ret;
}

static esp_err_t enroll_post(httpd_req_t *req)
{
    char name[NAME_LEN];
    if (!name_arg(req, name)) return ESP_OK;
    xSemaphoreTake(app_lock, portMAX_DELAY);
    bool ok = training_start(name, now_ms());
    xSemaphoreGive(app_lock);
    if (!ok) {
        httpd_resp_set_status(req, "507 Insufficient Storage");
        return httpd_resp_sendstr(req, "no room for another fingerprint\n");
    }
    return httpd_resp_sendstr(req, "training: look at the camera\n");
}

static esp_err_t person_post(httpd_req_t *req)
{
    char name[NAME_LEN], tag[TAG_LEN];
    if (!name_arg(req, name)) return ESP_OK;
    if (!query_arg(req, "tag", tag, sizeof(tag))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "tag too long\n");
    }
    char  body[200];
    float emb[EMB_DIM];
    if (!recv_small(req, body, sizeof(body)) || !decode_emb(body, emb)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "body must be base64 of " STR(EMB_DIM) " int8 values\n");
    }
    xSemaphoreTake(app_lock, portMAX_DELAY);
    float sim;
    int   other = people_closest_other(name, emb, &sim);
    char  msg[64];
    if (other >= 0 && sim >= OTHER_MAX) {
        snprintf(msg, sizeof(msg), "too like %s (%.2f), not saved\n", people_name(other), sim);
        httpd_resp_set_status(req, "409 Conflict");
    } else {
        esp_err_t e = people_save(name, tag, emb);
        snprintf(msg, sizeof(msg), "%s\n", e == ESP_OK ? "saved" : esp_err_to_name(e));
        if (e != ESP_OK) httpd_resp_set_status(req, "500 Internal Server Error");
    }
    xSemaphoreGive(app_lock);
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t avatar_post(httpd_req_t *req)
{
    char name[NAME_LEN];
    if (!name_arg(req, name)) return ESP_OK;
    size_t   got = 0;
    uint8_t *buf = req->content_len == AVATAR_BYTES ? heap_caps_malloc(AVATAR_BYTES, MALLOC_CAP_SPIRAM) : NULL;
    while (buf && got < AVATAR_BYTES) {
        int n = httpd_req_recv(req, (char *)buf + got, AVATAR_BYTES - got);
        if (n <= 0) break;
        got += n;
    }
    esp_err_t e = buf && got == AVATAR_BYTES ? avatar_save(name, buf) : ESP_ERR_INVALID_SIZE;
    free(buf);
    if (e != ESP_OK) httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, e == ESP_OK ? "saved\n"
                                               : "body must be " STR(AVATAR_PX) "x" STR(AVATAR_PX) " RGB565, big-endian\n");
}

static esp_err_t avatar_get(httpd_req_t *req)
{
    char name[NAME_LEN];
    if (!name_arg(req, name)) return ESP_OK;
    uint8_t  *buf = heap_caps_malloc(AVATAR_BYTES, MALLOC_CAP_SPIRAM);
    esp_err_t ret;
    if (buf && avatar_read(name, buf)) {
        httpd_resp_set_type(req, "application/octet-stream");
        ret = httpd_resp_send(req, (char *)buf, AVATAR_BYTES);
    } else {
        httpd_resp_set_status(req, "404 Not Found");
        ret = httpd_resp_sendstr(req, "no picture\n");
    }
    free(buf);
    return ret;
}

static esp_err_t forget_post(httpd_req_t *req)
{
    char name[NAME_LEN];
    if (!name_arg(req, name)) return ESP_OK;
    xSemaphoreTake(app_lock, portMAX_DELAY);
    bool ok = people_forget(name);
    if (ok) app.conf = (confirm_t){0}; // it holds a fingerprint index, which forgetting changes
    xSemaphoreGive(app_lock);
    avatar_save(name, NULL);
    if (!ok) httpd_resp_set_status(req, "404 Not Found");
    return httpd_resp_sendstr(req, ok ? "forgotten\n" : "no such person\n");
}

static esp_err_t ota_post(httpd_req_t *req)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t       ota;
    esp_err_t              e    = part ? esp_ota_begin(part, req->content_len, &ota) : ESP_ERR_NOT_FOUND;
    char                  *buf  = malloc(4096);
    int                    left = req->content_len;
    while (e == ESP_OK && left > 0) {
        int n = buf ? httpd_req_recv(req, buf, left < 4096 ? left : 4096) : -1;
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) e = ESP_FAIL;
        else e = esp_ota_write(ota, buf, n), left -= n;
    }
    free(buf);
    if (part && e == ESP_OK) e = esp_ota_end(ota); // also checks the image
    else if (part) esp_ota_abort(ota);
    if (e == ESP_OK) e = esp_ota_set_boot_partition(part);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "update failed: %s", esp_err_to_name(e));
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "update failed; still running the old firmware\n");
    }
    ESP_LOGI(TAG, "updated %s; restarting", part->label);
    httpd_resp_sendstr(req, "updated; restarting\n");
    vTaskDelay(pdMS_TO_TICKS(500)); // let the reply go out
    esp_restart();
    return ESP_OK;
}

// GET /people lists names and tags; GET /backup adds each fingerprint, in the form POST /person takes.
static esp_err_t people_get(httpd_req_t *req)
{
    bool   with_emb = strncmp(req->uri, "/backup", 7) == 0;
    cJSON *arr      = cJSON_CreateArray();
    xSemaphoreTake(app_lock, portMAX_DELAY);
    for (int i = 0; i < people_count(); i++) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", people_name(i));
        cJSON_AddStringToObject(p, "tag", people_tag(i));
        if (with_emb) {
            int8_t        raw[EMB_DIM];
            unsigned char b64[200];
            size_t        len = 0;
            people_emb(i, raw);
            mbedtls_base64_encode(b64, sizeof(b64), &len, (const unsigned char *)raw, sizeof(raw));
            cJSON_AddStringToObject(p, "emb", (char *)b64);
        }
        cJSON_AddItemToArray(arr, p);
    }
    xSemaphoreGive(app_lock);
    char *json = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_sendstr(req, json);
    free(json);
    return ret;
}

void api_start(void)
{
    if (strlen(CONFIG_WFA_API_TOKEN) < 16) {
        ESP_LOGE(TAG, "CONFIG_WFA_API_TOKEN must be at least 16 characters; HTTP API disabled");
        return;
    }
    httpd_handle_t server = NULL;
    httpd_config_t cfg    = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size        = 8192;
    cfg.max_uri_handlers  = 12;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    const httpd_uri_t routes[] = {
        {.uri = "/faces", .method = HTTP_GET, .handler = guarded, .user_ctx = faces_get},
        {.uri = "/people", .method = HTTP_GET, .handler = guarded, .user_ctx = people_get},
        {.uri = "/backup", .method = HTTP_GET, .handler = guarded, .user_ctx = people_get},
        {.uri = "/avatar", .method = HTTP_GET, .handler = guarded, .user_ctx = avatar_get},
        {.uri = "/enroll", .method = HTTP_POST, .handler = guarded, .user_ctx = enroll_post},
        {.uri = "/person", .method = HTTP_POST, .handler = guarded, .user_ctx = person_post},
        {.uri = "/forget", .method = HTTP_POST, .handler = guarded, .user_ctx = forget_post},
        {.uri = "/avatar", .method = HTTP_POST, .handler = guarded, .user_ctx = avatar_post},
        {.uri = "/at", .method = HTTP_POST, .handler = guarded, .user_ctx = at_post},
        {.uri = "/ota", .method = HTTP_POST, .handler = guarded, .user_ctx = ota_post},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) httpd_register_uri_handler(server, &routes[i]);

    mdns_init();
    mdns_hostname_set(CONFIG_WFA_HOSTNAME);
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    ESP_LOGI(TAG, "API on http://%s.local/", CONFIG_WFA_HOSTNAME);
}
