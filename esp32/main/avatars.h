// Profile pictures shown while confirming someone: 120x120 RGB565, big-endian, in NVS.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"

#define AVATAR_PX    120
#define AVATAR_BYTES (AVATAR_PX * AVATAR_PX * 2)

// Main task only. NULL when that person has no picture.
const lv_img_dsc_t *avatar_for(const char *name);
// Any task. buf must be AVATAR_BYTES long. False when that person has no picture.
bool avatar_read(const char *name, uint8_t *buf);
// Any task. buf must be AVATAR_BYTES long; NULL deletes the picture.
esp_err_t avatar_save(const char *name, const uint8_t *buf);
