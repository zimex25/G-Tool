// gt_pixels.cpp - pixel helpers: any picture to 8-bit RGBA, and a resize
// (area average down, linear up, alpha weighted so transparent edges keep
// their colour). The viewer shrinks big textures with it.
#include "gt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace gt {

// ================================================================ pixels

Image toRgba(const Image& src) {
    Image o;
    if (!src.ok()) return o;
    o.width = src.width; o.height = src.height; o.channels = 4;
    size_t n = (size_t)src.width * src.height;
    o.pixels.resize(n * 4);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* s = &src.pixels[i * src.channels];
        uint8_t* d = &o.pixels[i * 4];
        switch (src.channels) {
            case 1: d[0] = d[1] = d[2] = s[0]; d[3] = 255; break;
            case 2: d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; break;
            case 3: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; break;
            default: memcpy(d, s, 4); break;
        }
    }
    return o;
}

namespace {

// one axis of a resize: area averaging when shrinking, linear when growing
void resampleAxis(const float* src, int n, int stride, float* dst, int m, int dstride, int ch) {
    if (m == n) {
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < ch; ++c) dst[i * dstride + c] = src[i * stride + c];
        return;
    }
    if (m < n) {
        double scale = (double)n / m;
        for (int i = 0; i < m; ++i) {
            double a = i * scale, b = a + scale;
            for (int c = 0; c < ch; ++c) {
                double sum = 0;
                for (int k = (int)a; k < (int)std::ceil(b) && k < n; ++k) {
                    double lo = std::max<double>(a, k), hi = std::min<double>(b, k + 1);
                    if (hi > lo) sum += src[k * stride + c] * (hi - lo);
                }
                dst[i * dstride + c] = (float)(sum / scale);
            }
        }
        return;
    }
    double scale = (double)n / m;
    for (int i = 0; i < m; ++i) {
        double f = (i + 0.5) * scale - 0.5;
        if (f < 0) f = 0;
        int k0 = (int)f, k1 = std::min(k0 + 1, n - 1);
        double t = f - k0;
        for (int c = 0; c < ch; ++c)
            dst[i * dstride + c] = (float)(src[k0 * stride + c] * (1 - t) + src[k1 * stride + c] * t);
    }
}

} // namespace

// the largest texture anything here will build: 8192 x 8192
static const size_t kMaxPixels = (size_t)8192 * 8192;

Image resizeRgba(const Image& in, int w, int h) {
    if (!in.ok() || w <= 0 || h <= 0 || w > 16384 || h > 16384 || (size_t)w * h > kMaxPixels)
        return Image();
    Image src = in.channels == 4 ? in : toRgba(in);
    if (src.width == w && src.height == h) return src;
    // colour is averaged weighted by alpha, so transparent pixels do not
    // bleed their (usually black) colour into the edges
    int sw = src.width, sh = src.height;
    std::vector<float> a((size_t)sw * sh * 4);
    for (size_t i = 0; i < (size_t)sw * sh; ++i) {
        float al = src.pixels[i * 4 + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) a[i * 4 + c] = src.pixels[i * 4 + c] * al;
        a[i * 4 + 3] = al;
    }
    std::vector<float> mid((size_t)w * sh * 4), out((size_t)w * h * 4);
    for (int y = 0; y < sh; ++y)
        resampleAxis(&a[(size_t)y * sw * 4], sw, 4, &mid[(size_t)y * w * 4], w, 4, 4);
    for (int x = 0; x < w; ++x)
        resampleAxis(&mid[(size_t)x * 4], sh, w * 4, &out[(size_t)x * 4], h, w * 4, 4);
    Image o;
    o.width = w; o.height = h; o.channels = 4;
    o.pixels.resize((size_t)w * h * 4);
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        float al = out[i * 4 + 3];
        for (int c = 0; c < 3; ++c) {
            float v = al > 1e-6f ? out[i * 4 + c] / al : 0.0f;
            o.pixels[i * 4 + c] = (uint8_t)std::min(255.0f, std::max(0.0f, v + 0.5f));
        }
        o.pixels[i * 4 + 3] = (uint8_t)std::min(255.0f, std::max(0.0f, al * 255.0f + 0.5f));
    }
    return o;
}


} // namespace gt
