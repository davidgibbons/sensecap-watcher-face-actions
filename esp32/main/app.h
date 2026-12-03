// State shared between the modules, and the lock that guards it.
//
// Four tasks touch it: the SSCMA task (face frames), the LVGL task (touches), the HTTP
// server and the main task (screen ticks). Everything documented "under app_lock" may only
// be read or written while holding it. The LVGL task holds the LVGL lock when it calls us,
// so take the LVGL lock first and app_lock second, never the other way round.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "actions.h"
#include "confirm.h"

extern SemaphoreHandle_t app_lock;

#define NOTE_MS  3000 // how long a note ("Saved Alice") stays on screen
#define HELLO_MS 1500 // show "Hello?" this long after an unrecognised face
#define AWAKE_MS 20000 // how long a tap lets faces be read while display text is up

typedef struct {
    confirm_t conf;         // who is in front of the camera, and how sure we are
    uint32_t  last_unknown; // last unrecognised face, for "Hello?"
    bool      menu_open;    // faces are ignored while the training menu is up
    char      note[48];     // brief message shown on the idle screen
    uint32_t  note_until;
    char      done[32];     // label of the action just run, shown with "Thanks"
    char      display[128]; // text from Home Assistant for the idle screen
    uint32_t  awake_until;  // with display text up, faces are ignored unless a tap set this
} app_state_t;

extern app_state_t app; // under app_lock

static inline uint32_t now_ms(void) { return pdTICKS_TO_MS(xTaskGetTickCount()); }

// Under app_lock.
static inline void app_note(const char *msg, uint32_t ms)
{
    snprintf(app.note, sizeof(app.note), "%s", msg);
    app.note_until = now_ms() + ms;
}

// Under app_lock. app.conf.who was just confirmed: runs their auto actions, and greets
// them if there is nothing to ask.
void app_confirmed(uint32_t now);
// Under app_lock. Runs an action for app.conf.who.
void app_run(const action_t *a);

// Sends one AT command to the Himax chip; *out (if given) gets the reply, caller frees.
esp_err_t himax_at(const char *cmd, char **out);
