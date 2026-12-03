#include "mqtt.h"

#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "mqtt_client.h"

#include "app.h"

static const char *TAG = "mqtt";

#define BASE "face_watcher/" CONFIG_WFA_HOSTNAME

static esp_mqtt_client_handle_t client;

static void announce(void)
{
    cJSON *c = cJSON_CreateObject(), *dev = cJSON_AddObjectToObject(c, "device");
    cJSON_AddNullToObject(c, "name"); // takes the device's name
    cJSON_AddStringToObject(c, "unique_id", CONFIG_WFA_HOSTNAME "_event");
    cJSON_AddStringToObject(c, "state_topic", BASE "/event");
    cJSON_AddStringToObject(c, "availability_topic", BASE "/status");
    cJSON *types = cJSON_AddArrayToObject(c, "event_types");
    cJSON_AddItemToArray(types, cJSON_CreateString("confirmed"));
    cJSON_AddItemToArray(types, cJSON_CreateString("action"));
    cJSON_AddItemToArray(cJSON_AddArrayToObject(dev, "identifiers"), cJSON_CreateString(CONFIG_WFA_HOSTNAME));
    cJSON_AddStringToObject(dev, "name", CONFIG_WFA_HOSTNAME);
    cJSON_AddStringToObject(dev, "manufacturer", "Seeed Studio");
    cJSON_AddStringToObject(dev, "model", "SenseCAP Watcher");
    char *json = cJSON_PrintUnformatted(c);
    cJSON_Delete(c);
    if (json) esp_mqtt_client_enqueue(client, "homeassistant/event/" CONFIG_WFA_HOSTNAME "/config", json, 0, 1, 1, true);
    cJSON_free(json);
    esp_mqtt_client_enqueue(client, BASE "/status", "online", 0, 1, 1, true);
}

static void on_mqtt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t e = data;
    if (id == MQTT_EVENT_CONNECTED) {
        ESP_LOGI(TAG, "connected");
        esp_mqtt_client_subscribe(client, BASE "/actions", 1);
        esp_mqtt_client_subscribe(client, BASE "/display", 1);
        esp_mqtt_client_subscribe(client, "homeassistant/status", 1);
        announce();
    } else if (id == MQTT_EVENT_DATA) {
        // ponytail: a message split over several reads is dropped; the default 1 KB buffer fits ~15 actions
        if (e->data_len != e->total_data_len) return;
        char  topic[64];
        char *msg = strndup(e->data, e->data_len);
        snprintf(topic, sizeof(topic), "%.*s", e->topic_len, e->topic);
        if (msg && strcmp(topic, BASE "/actions") == 0) {
            xSemaphoreTake(app_lock, portMAX_DELAY);
            bool ok = actions_set(msg);
            xSemaphoreGive(app_lock);
            if (ok) ESP_LOGI(TAG, "actions updated");
            else ESP_LOGW(TAG, "ignored bad actions: %s", msg);
        } else if (msg && strcmp(topic, BASE "/display") == 0) {
            xSemaphoreTake(app_lock, portMAX_DELAY);
            strlcpy(app.display, msg, sizeof(app.display));
            xSemaphoreGive(app_lock);
        } else if (msg && strcmp(msg, "online") == 0) {
            announce(); // Home Assistant restarted
        }
        free(msg);
    }
}

void mqtt_start(void)
{
    if (!CONFIG_WFA_MQTT_URI[0]) return;
    const esp_mqtt_client_config_t cfg = {
        .broker.address.uri                  = CONFIG_WFA_MQTT_URI,
        .credentials.username                = CONFIG_WFA_MQTT_USER,
        .credentials.authentication.password = CONFIG_WFA_MQTT_PASSWORD,
        .credentials.client_id               = CONFIG_WFA_HOSTNAME,
        .session.last_will                   = {.topic = BASE "/status", .msg = "offline", .qos = 1, .retain = 1},
    };
    client = esp_mqtt_client_init(&cfg);
    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, on_mqtt, NULL);
    esp_mqtt_client_start(client);
}

void mqtt_event(const char *type, const char *person, const char *action)
{
    if (!client) return;
    cJSON *ev = cJSON_CreateObject();
    cJSON_AddStringToObject(ev, "event_type", type);
    cJSON_AddStringToObject(ev, "person", person);
    if (action) cJSON_AddStringToObject(ev, "action", action);
    char *json = cJSON_PrintUnformatted(ev);
    cJSON_Delete(ev);
    if (json) esp_mqtt_client_enqueue(client, BASE "/event", json, 0, 1, 0, true);
    cJSON_free(json);
}
