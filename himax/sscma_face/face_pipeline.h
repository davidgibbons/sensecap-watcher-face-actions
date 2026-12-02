#pragma once

#include <stdint.h>

#include "core/el_types.h"

#define FACE_EMB_DIM 128

// Flash offsets the models are written to (see grove-vision-face-embedding README).
#define FACE_SCRFD_FLASH_OFFSET 0x400000
#define FACE_EMB_FLASH_OFFSET   0x510000

struct face_result_t {
    bool    found;     // a face passed detection
    bool    has_emb;   // the face was large and valid enough to embed
    int16_t x, y, w, h;  // box in upright frame coordinates
    uint8_t score;     // detection confidence, 0-100
    // No quality score: the upstream estimate_face_quality() penalises roll that
    // alignment removes and sits near 0.07 for good faces. Pose is reported for tuning only.
    int8_t  yaw, pitch, roll;  // degrees
    int8_t  emb[FACE_EMB_DIM];  // L2-normalised embedding scaled by 127
};

// Loads both models into `arena` (must stay valid for the program's lifetime).
// Returns 0 on success, negative on failure.
int face_init(void* arena, uint32_t arena_size);

// Runs detect -> align -> embed on one YUV422 planar frame.
int face_run(const el_img_t* frame, face_result_t* out);
