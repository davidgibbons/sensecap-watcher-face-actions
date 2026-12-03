// Watcher Face Actions: recognise who is in front of a SenseCAP Watcher, confirm it over a
// few seconds, and let them run an action.
//
// The Himax chip runs face detection and fingerprinting (himax/sscma_face) and sends only
// boxes, scores and 128-number fingerprints over SPI; images never leave it. This ESP32 app
// matches fingerprints against the people enrolled in NVS, drives the screen, and serves a
// LAN API for setup (api.h).
//
// Screen: a recognised face fills a ring over CONFIRM_MS (confirm.h). Once full, the
// person's automatic actions run, and their other actions (actions.h, sent by Home
// Assistant) appear as buttons in the top half; the bottom half cancels after a CANCEL_MS
// countdown.
// Swiping up on the idle screen opens a menu of people; picking one trains another
// fingerprint for them from the camera.

#include <math.h>
#include <string.h>

#include "cJSON.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "sensecap-watcher.h"
#include "sscma_client_ops.h"

#include "api.h"
#include "app.h"
#include "events.h"
#include "mqtt.h"
#include "people.h"
#include "screen.h"

static const char *TAG = "wfa";

SemaphoreHandle_t app_lock;
app_state_t       app;

static sscma_client_handle_t himax;

// Tells Home Assistant, and records {"name": name, "data": {"person": ..., "action": ...}} for GET /faces.
static void push(const char *name, const char *action)
{
    mqtt_event(action ? "action" : "confirmed", people_name(app.conf.who), action);
    cJSON *ev = cJSON_CreateObject(), *data = cJSON_AddObjectToObject(ev, "data");
    cJSON_AddStringToObject(ev, "name", name);
    cJSON_AddStringToObject(data, "person", people_name(app.conf.who));
    if (action) cJSON_AddStringToObject(data, "action", action);
    char *json = cJSON_PrintUnformatted(ev);
    cJSON_Delete(ev);
    if (json) events_push(json);
}

void app_run(const action_t *a)
{
    ESP_LOGI(TAG, "%s: %s", people_name(app.conf.who), a->id);
    strlcpy(app.done, a->label, sizeof(app.done));
    push("ACTION", a->id);
}

void app_confirmed(uint32_t now)
{
    const char *who = people_name(app.conf.who);
    ESP_LOGI(TAG, "%s confirmed", who);
    push("PERSON", NULL);
    app.done[0] = 0;
    action_t a[MAX_AUTO];
    for (int i = 0, n = actions_for(who, true, a, MAX_AUTO); i < n; i++) app_run(&a[i]);
    if (actions_for(who, false, a, 1) == 0) confirm_go(&app.conf, C_STARTED, now); // nothing to ask
}

esp_err_t himax_at(const char *cmd, char **out)
{
    char line[160];
    snprintf(line, sizeof(line), "%s\r\n", cmd);
    sscma_client_reply_t reply = {0};
    esp_err_t ret = sscma_client_request(himax, line, &reply, true, pdMS_TO_TICKS(5000));
    if (out) *out = (ret == ESP_OK && reply.data) ? strndup(reply.data, reply.len) : NULL;
    sscma_client_reply_clear(&reply);
    return ret;
}

// SSCMA task: one camera frame's worth of faces.
static void on_event(sscma_client_handle_t c, const sscma_client_reply_t *reply, void *ctx)
{
    cJSON *name = cJSON_GetObjectItem(reply->payload, "name");
    if (!cJSON_IsString(name) || strcmp(name->valuestring, "FACE") != 0) return;
    uint32_t now = now_ms();
    xSemaphoreTake(app_lock, portMAX_DELAY);

    int    who   = WHO_UNKNOWN;
    cJSON *faces = cJSON_GetObjectItem(cJSON_GetObjectItem(reply->payload, "data"), "faces");
    bool   any   = cJSON_GetArraySize(faces) > 0;
    cJSON *face;
    cJSON_ArrayForEach(face, faces) {
        cJSON *b64 = cJSON_GetObjectItem(face, "emb");
        float  emb[EMB_DIM];
        if (!cJSON_IsString(b64) || !decode_emb(b64->valuestring, emb)) continue;

        if (training_active()) {
            char note[48];
            if (training_frame(emb, note, sizeof(note))) {
                app_note(note, NOTE_MS);
                confirm_quiet(&app.conf, now + NOTE_MS); // let them read it before confirming starts
            }
            continue;
        }

        float sim;
        int   i = people_match(emb, &sim);
        cJSON_AddNumberToObject(face, "sim", roundf(sim * 100) / 100);
        if (i >= 0) {
            cJSON_AddStringToObject(face, "who", people_name(i));
            if (who == WHO_UNKNOWN) who = people_group(i);
        }
    }
    // Someone reading the display text is not asking for anything until they tap.
    bool reading = app.display[0] && app.conf.state == C_IDLE && (int32_t)(now - app.awake_until) >= 0;
    if (any && !training_active() && !app.menu_open && !reading) {
        if (confirm_face(&app.conf, who, now)) app_confirmed(now);
        if (who == WHO_UNKNOWN) app.last_unknown = now;
    }

    char *json = cJSON_PrintUnformatted(reply->payload);
    if (json) events_push(json);
    xSemaphoreGive(app_lock);
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&e->ip_info.ip));
        // On the network, so a later update can reach us: keep this build rather than roll back.
        esp_ota_mark_app_valid_cancel_rollback();
    }
}

static void start_wifi(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, NULL);
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, CONFIG_WFA_WIFI_SSID, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, CONFIG_WFA_WIFI_PASSWORD, sizeof(wc.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }
    app_lock = xSemaphoreCreateMutex();
    people_load();

    assert(bsp_io_expander_init());
    screen_init();
    himax = bsp_sscma_client_init();
    assert(himax);
    const sscma_client_callback_t cb = {.on_event = on_event};
    ESP_ERROR_CHECK(sscma_client_register_callback(himax, &cb, NULL));
    ESP_ERROR_CHECK(sscma_client_init(himax));

    start_wifi();
    api_start();
    mqtt_start();

    // Camera 1 at 480x480 (option 2), upright.
    if (sscma_client_set_sensor(himax, 1, 2, true) != ESP_OK) ESP_LOGE(TAG, "camera setup failed");
    char *r = NULL;
    himax_at("AT+FACE=-1", &r);
    ESP_LOGI(TAG, "FACE start: %s", r ? r : "(no reply)");
    free(r);

    for (;;) {
        screen_update();
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}
