// Enrolled fingerprints, matching, and training new ones from the camera.
//
// A person can have several fingerprints (one per training session, one from a photo
// import, ...). Each is stored in NVS as a record holding the person's name, an optional
// tag naming where it came from, and the fingerprint itself. Matching treats all of a
// person's fingerprints as that one person.
//
// Everything here is under app_lock except people_load and decode_emb.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define NAME_LEN     16    // 15 characters and the NUL: pictures are stored under the name, and NVS keys stop at 15
#define TAG_LEN      16
#define EMB_DIM      128
#define MAX_PEOPLE   32    // fingerprints, not people: each training session adds one
#define MATCH_MIN    0.30f // grove-vision-face-embedding's recommended threshold
#define OTHER_MAX    0.25f // refuse a new fingerprint this close to someone else's
#define TRAIN_SHOTS  15
#define TRAIN_AGREE  0.50f // a training frame must look like the frames so far
#define TRAIN_MS     30000 // give up training after this

void people_load(void);
bool decode_emb(const char *b64, float *emb); // base64 of 128 int8 -> normalised floats

int         people_count(void);
const char *people_name(int i);
const char *people_tag(int i);
void        people_emb(int i, int8_t *out); // as the camera sends it: EMB_DIM values, length 127

int  people_match(const float *emb, float *sim); // best fingerprint >= MATCH_MIN, or -1
int  people_group(int i);                        // first fingerprint of the same person
int  people_closest_other(const char *name, const float *emb, float *sim);
// Saves a fingerprint. An empty tag always adds one; otherwise it replaces this person's
// fingerprint with the same tag.
esp_err_t people_save(const char *name, const char *tag, const float *emb);
bool      people_forget(const char *name); // all of their fingerprints. Indexes change.

bool        training_start(const char *name, uint32_t now); // false when storage is full
bool        training_active(void);
const char *training_who(void);
int         training_pct(void);
// Feeds one camera fingerprint. Returns true when training finished, with a note for the screen.
bool training_frame(const float *emb, char *note, size_t size);
// Gives up after TRAIN_MS. Returns true if it just did.
bool training_expire(uint32_t now);
