// Host check: yuv_sample() at integer upright coordinates must reproduce
// SSCMA's yuv422p_to_rgb (core/utils/el_cv.cpp) for every rotation.
// Build and run: c++ -std=c++17 -I../sscma_face test_yuv_view.cpp -o /tmp/t && /tmp/t

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "yuv_view.h"

// Literal transcription of el_cv.cpp's per-rotation destination index, square
// frame so its scale factors (beta_w, beta_h) are exactly 1.
static std::vector<uint8_t> sscma_reference(const std::vector<uint8_t>& yuv, int n, int rotate) {
    std::vector<uint8_t> dst(n * n * 3);
    yuv_view_t           raw = yuv_view(yuv.data(), n, n, YUV_ROT_0);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            int index = i * n + j;
            switch (rotate) {
            case YUV_ROT_90: index = (index % n) * n + (n - 1 - index / n); break;
            case YUV_ROT_180: index = (n - 1 - index % n) + (n - 1 - index / n) * n; break;
            case YUV_ROT_270: index = (n - 1 - index % n) * n + index / n; break;
            }
            int rgb[3];
            yuv_rgb_at_raw(raw, j, i, rgb);
            for (int k = 0; k < 3; k++) dst[index * 3 + k] = (uint8_t)rgb[k];
        }
    }
    return dst;
}

int main() {
    const int            n = 6;
    std::vector<uint8_t> yuv(n * n * 2);
    srand(1);
    for (auto& b : yuv) b = rand() & 0xFF;

    for (int rot = 0; rot < 4; rot++) {
        auto       ref = sscma_reference(yuv, n, rot);
        yuv_view_t s   = yuv_view(yuv.data(), n, n, rot);
        assert(s.w == n && s.h == n);
        for (int v = 0; v < n; v++)
            for (int u = 0; u < n; u++) {
                uint8_t got[3];
                yuv_sample(s, (float)u, (float)v, got);
                for (int k = 0; k < 3; k++)
                    if (got[k] != ref[(v * n + u) * 3 + k]) {
                        printf("rot %d mismatch at (%d,%d)[%d]: %d != %d\n", rot, u, v, k, got[k],
                               ref[(v * n + u) * 3 + k]);
                        return 1;
                    }
            }
    }

    // Non-square: upright dimensions swap for 90/270, and corners map back
    // to the raw corners the rotation formulas say they should.
    const int            w = 8, h = 4;
    std::vector<uint8_t> f(w * h * 2, 0);
    f[(h - 1) * w + 0] = 200;  // raw bottom-left pixel, bright Y
    for (int i = w * h; i < (int)f.size(); i++) f[i] = 128;  // neutral chroma
    uint8_t px[3];
    yuv_view_t r90 = yuv_view(f.data(), w, h, YUV_ROT_90);
    assert(r90.w == h && r90.h == w);
    yuv_sample(r90, 0, 0, px);  // 90: raw (0, H-1) -> upright (0, 0)
    assert(px[0] == 200);
    yuv_view_t r270 = yuv_view(f.data(), w, h, YUV_ROT_270);
    yuv_sample(r270, h - 1, w - 1, px);  // 270: raw (0, H-1) -> upright (H-1, W-1)
    assert(px[0] == 200);
    yuv_sample(r270, -1, 0, px);  // outside the frame reads black
    assert(px[0] == 0 && px[1] == 0 && px[2] == 0);

    puts("yuv_view: all rotations match SSCMA");
    return 0;
}
