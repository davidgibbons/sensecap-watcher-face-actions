#pragma once

// Bilinear RGB sampling of an SSCMA YUV422 planar frame in upright
// coordinates. Header-only and dependency-free so it can be tested on a host.

#include <stdint.h>

// Values match el_pixel_rotate_t: the rotation needed to make the frame upright.
enum { YUV_ROT_0 = 0, YUV_ROT_90 = 1, YUV_ROT_180 = 2, YUV_ROT_270 = 3 };

// Upright frame geometry and a linear map from upright to raw coordinates:
// raw_x = ax*u + bx*v + cx, raw_y = ay*u + by*v + cy.
struct yuv_view_t {
    const uint8_t* y;
    const uint8_t* u;
    const uint8_t* v;
    int            raw_w, raw_h;  // buffer dimensions
    int            w, h;          // upright dimensions
    float          ax, bx, cx, ay, by, cy;
};

// Rotations follow SSCMA's yuv422p_to_rgb: raw pixel (x, y) lands at
// 90: (H-1-y, x), 180: (W-1-x, H-1-y), 270: (y, W-1-x) in the upright image.
inline yuv_view_t yuv_view(const uint8_t* data, int raw_w, int raw_h, int rotate) {
    yuv_view_t s{};
    s.raw_w = raw_w;
    s.raw_h = raw_h;
    s.y     = data;
    s.u     = data + raw_w * raw_h;
    s.v     = s.u + (raw_w * raw_h) / 2;
    float W = raw_w - 1, H = raw_h - 1;
    switch (rotate) {
    case YUV_ROT_90:  // raw_x = v, raw_y = H - u
        s.w = raw_h, s.h = raw_w;
        s.ax = 0, s.bx = 1, s.cx = 0, s.ay = -1, s.by = 0, s.cy = H;
        break;
    case YUV_ROT_180:  // raw_x = W - u, raw_y = H - v
        s.w = raw_w, s.h = raw_h;
        s.ax = -1, s.bx = 0, s.cx = W, s.ay = 0, s.by = -1, s.cy = H;
        break;
    case YUV_ROT_270:  // raw_x = W - v, raw_y = u
        s.w = raw_h, s.h = raw_w;
        s.ax = 0, s.bx = -1, s.cx = W, s.ay = 1, s.by = 0, s.cy = 0;
        break;
    default:
        s.w = raw_w, s.h = raw_h;
        s.ax = 1, s.bx = 0, s.cx = 0, s.ay = 0, s.by = 1, s.cy = 0;
    }
    return s;
}

inline uint8_t yuv_clip8(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

inline void yuv_rgb_at_raw(const yuv_view_t& s, int x, int y, int rgb[3]) {
    int i  = y * s.raw_w + x;
    int c  = i >> 1;  // one chroma pair per two horizontal pixels
    int Y  = s.y[i];
    int cb = s.u[c] - 128;
    int cr = s.v[c] - 128;
    // Same integer BT.601 coefficients as SSCMA's yuv422p_to_rgb.
    rgb[0] = yuv_clip8(Y + (14065 * cr) / 10000);
    rgb[1] = yuv_clip8(Y - (3455 * cb) / 10000 - (7169 * cr) / 10000);
    rgb[2] = yuv_clip8(Y + (17790 * cb) / 10000);
}

// Bilinear RGB sample at upright coordinate (u, v); out-of-frame reads are black.
inline void yuv_sample(const yuv_view_t& s, float u, float v, uint8_t out[3]) {
    float x = s.ax * u + s.bx * v + s.cx;
    float y = s.ay * u + s.by * v + s.cy;
    if (x < 0 || y < 0 || x > s.raw_w - 1 || y > s.raw_h - 1) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    int   x0 = (int)x, y0 = (int)y;
    int   x1 = x0 + 1 < s.raw_w ? x0 + 1 : x0;
    int   y1 = y0 + 1 < s.raw_h ? y0 + 1 : y0;
    float fx = x - x0, fy = y - y0;
    int   p00[3], p01[3], p10[3], p11[3];
    yuv_rgb_at_raw(s, x0, y0, p00);
    yuv_rgb_at_raw(s, x1, y0, p01);
    yuv_rgb_at_raw(s, x0, y1, p10);
    yuv_rgb_at_raw(s, x1, y1, p11);
    for (int k = 0; k < 3; k++) {
        float top = p00[k] + (p01[k] - p00[k]) * fx;
        float bot = p10[k] + (p11[k] - p10[k]) * fx;
        out[k]    = yuv_clip8((int)(top + (bot - top) * fy + 0.5f));
    }
}
