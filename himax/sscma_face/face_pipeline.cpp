// Face detect -> align -> embed on the Watcher's Himax WE2, reading frames
// straight from SSCMA's YUV422 planar camera buffer.
//
// Detection post-processing and the alignment transform come from Seeed's
// tflm_face_embedding app; preprocessing follows compute_embedding.py in
// Seeed-Solution/grove-vision-face-embedding, which mirrors their firmware.

#include "face_pipeline.h"

#include <math.h>
#include <string.h>

#include "WE2_core.h"
#include "WE2_device.h"
#include "face_alignment.h"
#include "scrfd_postprocessing.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "yuv_view.h"

namespace {

constexpr float    kConfThreshold = 0.50f;  // InsightFace SCRFD default; 0.70 missed faces at arm's length
constexpr float    kNmsThreshold  = 0.40f;
constexpr int      kMinFaceSize   = 40;          // pixels in the upright frame
constexpr uint32_t kScrfdArena    = 240 * 1024;  // Vela reports ~201 KB

tflite::MicroInterpreter* fd  = nullptr;
tflite::MicroInterpreter* emb = nullptr;
scrfd_network             net;

// pixel/127.5 - 1, quantised with the tensor's own scale and zero point.
inline int8_t quantize_pixel(uint8_t p, float scale, int zp) {
    // The deployed model (scale 1/127.5, zp -1) gives q = p - 128.5 exactly;
    // float rounding at the .5 flips values, which Seeed measured as an 8%
    // cosine mismatch, so take the integer form compute_embedding.py uses.
    if (zp == -1 && fabsf(scale - 1.0f / 127.5f) < 1e-5f) return p > 128 ? p - 128 : p - 129;
    float q  = ((p / 127.5f) - 1.0f) / scale + zp;
    int   qi = (int)(q >= 0 ? q + 0.5f : q - 0.5f);
    return qi < -128 ? -128 : (qi > 127 ? 127 : qi);
}

void clean(const TfLiteTensor* t) { SCB_CleanDCache_by_Addr((uint32_t*)t->data.data, t->bytes); }
void invalidate(const TfLiteTensor* t) { SCB_InvalidateDCache_by_Addr((uint32_t*)t->data.data, t->bytes); }

const tflite::Model* model_at(uint32_t offset) {
    const uint8_t* p = (const uint8_t*)(BASE_ADDR_FLASH1_R_ALIAS + offset);
    if (memcmp(p + 4, "TFL3", 4) != 0) return nullptr;
    const tflite::Model* m = tflite::GetModel(p);
    return m->version() == TFLITE_SCHEMA_VERSION ? m : nullptr;
}

}  // namespace

int face_init(void* arena, uint32_t arena_size) {
    static tflite::MicroMutableOpResolver<1> resolver;
    if (arena_size <= kScrfdArena) return -1;

    const tflite::Model* fd_model  = model_at(FACE_SCRFD_FLASH_OFFSET);
    const tflite::Model* emb_model = model_at(FACE_EMB_FLASH_OFFSET);
    if (!fd_model) return -2;
    if (!emb_model) return -3;
    if (resolver.AddEthosU() != kTfLiteOk) return -4;

    uint8_t* base = (uint8_t*)arena;
    static tflite::MicroInterpreter fd_i(fd_model, resolver, base, kScrfdArena);
    static tflite::MicroInterpreter emb_i(emb_model, resolver, base + kScrfdArena, arena_size - kScrfdArena);
    if (fd_i.AllocateTensors() != kTfLiteOk) return -5;
    if (emb_i.AllocateTensors() != kTfLiteOk) return -6;

    // Vela emits 2D [anchors, channels] outputs; anchor count gives the stride
    // (160/8)^2*2 = 800, (160/16)^2*2 = 200, (160/32)^2*2 = 50.
    TfLiteTensor* score[SCRFD_NUM_STRIDES]{};
    TfLiteTensor* bbox[SCRFD_NUM_STRIDES]{};
    TfLiteTensor* kps[SCRFD_NUM_STRIDES]{};
    for (size_t i = 0; i < fd_i.outputs_size(); i++) {
        TfLiteTensor* t = fd_i.output(i);
        if (t->dims->size != 2) continue;
        int n = t->dims->data[0], c = t->dims->data[1];
        int s = n == 800 ? 0 : n == 200 ? 1 : n == 50 ? 2 : -1;
        if (s < 0) continue;
        if (c == 1) score[s] = t;
        if (c == 4) bbox[s] = t;
        if (c == 10) kps[s] = t;
    }
    for (int s = 0; s < SCRFD_NUM_STRIDES; s++)
        if (!score[s] || !bbox[s] || !kps[s]) return -7;

    net = scrfd_init(score, bbox, kps, SCRFD_INPUT_WIDTH, SCRFD_INPUT_HEIGHT, kConfThreshold, kNmsThreshold);
    fd  = &fd_i;
    emb = &emb_i;
    return 0;
}

int face_run(const el_img_t* frame, face_result_t* out) {
    memset(out, 0, sizeof(*out));
    if (!fd) return -1;
    if (frame->format != EL_PIXEL_FORMAT_YUV422) return -2;

    SCB_InvalidateDCache_by_Addr((uint32_t*)frame->data, frame->size);
    yuv_view_t s = yuv_view(frame->data, frame->width, frame->height, frame->rotate);

    // 1. Direct (non-letterboxed) resize of the whole frame to 160x160; SCRFD
    //    was trained without padding. Input zp is -128, so q = pixel - 128.
    TfLiteTensor* in = fd->input(0);
    int           zp = in->params.zero_point;
    float         sx = (float)s.w / SCRFD_INPUT_WIDTH;
    float         sy = (float)s.h / SCRFD_INPUT_HEIGHT;
    int8_t*       d  = in->data.int8;
    for (int j = 0; j < SCRFD_INPUT_HEIGHT; j++) {
        for (int i = 0; i < SCRFD_INPUT_WIDTH; i++) {
            uint8_t rgb[3];
            yuv_sample(s, (i + 0.5f) * sx - 0.5f, (j + 0.5f) * sy - 0.5f, rgb);
            for (int k = 0; k < 3; k++) {
                int q = rgb[k] + zp;
                *d++  = q < -128 ? -128 : (q > 127 ? 127 : q);
            }
        }
    }
    clean(in);
    if (fd->Invoke() != kTfLiteOk) return -3;
    for (size_t i = 0; i < fd->outputs_size(); i++) invalidate(fd->output(i));

    // 2. Decode, NMS, pick the best face.
    net.scale_x = sx;
    net.scale_y = sy;
    net.pad_x = net.pad_y = 0;
    int  num   = 0;
    auto faces = scrfd_detect(&net, s.w, s.h, &num);
    // Pick from every size so small, distant faces are still reported;
    // kMinFaceSize only gates the embedding below.
    scrfd_face* best = num ? scrfd_get_best_face(faces, 1) : nullptr;
    if (!best || best->score <= 0) {
        scrfd_free_dets(faces);
        return 0;
    }

    out->found = true;
    out->x     = (int16_t)best->bbox.x;
    out->y     = (int16_t)best->bbox.y;
    out->w     = (int16_t)best->bbox.w;
    out->h     = (int16_t)best->bbox.h;
    out->score = (uint8_t)(best->score * 100);
    float yaw, pitch, roll;
    estimate_face_pose(best->landmarks, &yaw, &pitch, &roll);
    out->yaw     = (int8_t)yaw;
    out->pitch   = (int8_t)pitch;
    out->roll    = (int8_t)roll;

    if (!scrfd_validate_face(best, kMinFaceSize, s.w, s.h)) {
        scrfd_free_dets(faces);
        return 0;  // reported, but too small or malformed to embed
    }

    // 3. Align: warp the face onto ArcFace's canonical 112x112 landmark layout
    //    by sampling the inverse transform for each output pixel.
    affine_transform_t fwd, inv;
    compute_face_alignment(best->landmarks, &fwd);
    invert_affine_transform(&fwd, &inv);
    scrfd_free_dets(faces);

    TfLiteTensor* ein    = emb->input(0);
    float         escale = ein->params.scale;
    int           ezp    = ein->params.zero_point;
    int8_t*       e      = ein->data.int8;
    for (int v = 0; v < ALIGNED_FACE_HEIGHT; v++) {
        for (int u = 0; u < ALIGNED_FACE_WIDTH; u++) {
            uint8_t rgb[3];
            float   src_u = inv.m[0] * u + inv.m[1] * v + inv.m[2];
            float   src_v = inv.m[3] * u + inv.m[4] * v + inv.m[5];
            yuv_sample(s, src_u, src_v, rgb);
            for (int k = 0; k < 3; k++) *e++ = quantize_pixel(rgb[k], escale, ezp);
        }
    }
    clean(ein);
    if (emb->Invoke() != kTfLiteOk) return -4;
    TfLiteTensor* eo = emb->output(0);
    invalidate(eo);

    // 4. Dequantise, L2-normalise, rescale to int8 for transport.
    float v[FACE_EMB_DIM];
    float norm = 0;
    for (int i = 0; i < FACE_EMB_DIM; i++) {
        v[i] = (eo->data.int8[i] - eo->params.zero_point) * eo->params.scale;
        norm += v[i] * v[i];
    }
    norm = norm > 0 ? 1.0f / sqrtf(norm) : 0;
    for (int i = 0; i < FACE_EMB_DIM; i++) {
        float q     = v[i] * norm * 127.0f;
        out->emb[i] = (int8_t)(q >= 0 ? q + 0.5f : q - 0.5f);
    }
    out->has_emb = true;
    return 0;
}
