// gt_bcn.cpp - BC5, BC6H and BC7 block pictures (Asphalt 9's PC textures)
//
// BC1 / BC3 are in gt_image.cpp. A BC6H picture holds light, not colour: it
// is brought into 0..1 (its brightest percent as white) and to sRGB, so it
// can be looked at and saved as an ordinary picture.
#include "gt.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace gt {
namespace {

// which of two / three sets each pixel belongs to, one string of digits each
const char* const kPart2[64] = {
    "0011001100110011", "0001000100010001", "0111011101110111", "0001001100110111", "0000000100010011", "0011011101111111",
    "0001001101111111", "0000000100110111", "0000000000010011", "0011011111111111", "0000000101111111", "0000000000010111",
    "0001011111111111", "0000000011111111", "0000111111111111", "0000000000001111", "0000100011101111", "0111000100000000",
    "0000000010001110", "0111001100010000", "0011000100000000", "0000100011001110", "0000000010001100", "0111001100110001",
    "0011000100010000", "0000100010001100", "0110011001100110", "0011011001101100", "0001011111101000", "0000111111110000",
    "0111000110001110", "0011100110011100", "0101010101010101", "0000111100001111", "0101101001011010", "0011001111001100",
    "0011110000111100", "0101010110101010", "0110100101101001", "0101101010100101", "0111001111001110", "0001001111001000",
    "0011001001001100", "0011101111011100", "0110100110010110", "0011110011000011", "0110011010011001", "0000011001100000",
    "0100111001000000", "0010011100100000", "0000001001110010", "0000010011100100", "0110110010010011", "0011011011001001",
    "0110001110011100", "0011100111000110", "0110110011001001", "0110001100111001", "0111111010000001", "0001100011100111",
    "0000111100110011", "0011001111110000", "0010001011101110", "0100010001110111" };
const char* const kPart3[64] = {
    "0011001102212222", "0001001122112221", "0000200122112211", "0222002200110111", "0000000011221122", "0011001100220022",
    "0022002211111111", "0011001122112211", "0000000011112222", "0000111111112222", "0000111122222222", "0012001200120012",
    "0112011201120112", "0122012201220122", "0011011211221222", "0011200122002220", "0001001101121122", "0111001120012200",
    "0000112211221122", "0022002200221111", "0111011102220222", "0001000122212221", "0000001101220122", "0000110022102210",
    "0122012200110000", "0012001211222222", "0110122112210110", "0000011012211221", "0022110211020022", "0110011020022222",
    "0011012201220011", "0000200022112221", "0000000211221222", "0222002200120011", "0011001200220222", "0120012001200120",
    "0000111122220000", "0120120120120120", "0120201212010120", "0011220011220011", "0011112222000011", "0101010122222222",
    "0000000021212121", "0022112200221122", "0022001100220011", "0220122102201221", "0101222222220101", "0000212121212121",
    "0101010101012222", "0222011102220111", "0002111200021112", "0000211221122112", "0222011101110222", "0002111211120002",
    "0110011001102222", "0000000021122112", "0110011022222222", "0022001100110022", "0022112211220022", "0000000000002112",
    "0002000100020001", "0222122202221222", "0101222222222222", "0111201122012220" };
const uint8_t kAnchor2[64] = { 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
                               15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15 };
const uint8_t kAnchor3a[64] = { 3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
                                8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3 };
const uint8_t kAnchor3b[64] = { 15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8,
                                15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8 };
const uint8_t kW2[4] = { 0, 21, 43, 64 };
const uint8_t kW3[8] = { 0, 9, 18, 27, 37, 46, 55, 64 };
const uint8_t kW4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
const uint8_t* weightsFor(int bits) { return bits == 2 ? kW2 : bits == 3 ? kW3 : kW4; }

struct Bits {
    const uint8_t* b;
    int p = 0;
    uint32_t get(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++p)
            if (p < 128) v |= (uint32_t)((b[p >> 3] >> (p & 7)) & 1) << i;
        return v;
    }
};

struct Mode7 { uint8_t ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2; };
const Mode7 kModes7[8] = { { 3, 4, 0, 0, 4, 0, 1, 0, 3, 0 }, { 2, 6, 0, 0, 6, 0, 0, 1, 3, 0 }, { 3, 6, 0, 0, 5, 0, 0, 0, 2, 0 },
                           { 2, 6, 0, 0, 7, 0, 1, 0, 2, 0 }, { 1, 0, 2, 1, 5, 6, 0, 0, 2, 3 }, { 1, 0, 2, 0, 7, 8, 0, 0, 2, 2 },
                           { 1, 0, 0, 0, 7, 7, 1, 0, 4, 0 }, { 2, 6, 0, 0, 5, 5, 1, 0, 2, 0 } };

void bc7Block(const uint8_t* src, uint8_t out[64]) {
    Bits r{ src };
    int mode = 0;
    while (mode < 8 && !r.get(1)) ++mode;
    if (mode == 8) { memset(out, 0, 64); return; }
    const Mode7& M = kModes7[mode];
    int part = (int)r.get(M.pb), rot = (int)r.get(M.rb), isel = (int)r.get(M.isb);
    int ends = M.ns * 2;
    uint32_t ep[6][4];
    for (int c = 0; c < 3; ++c) for (int i = 0; i < ends; ++i) ep[i][c] = r.get(M.cb);
    for (int i = 0; i < ends; ++i) ep[i][3] = M.ab ? r.get(M.ab) : 255;
    int cb = M.cb, ab = M.ab;
    if (M.epb || M.spb) {
        uint32_t pbit[6];
        for (int i = 0; i < ends; ++i) pbit[i] = M.epb ? r.get(1) : (i & 1) ? pbit[i - 1] : r.get(1);
        for (int i = 0; i < ends; ++i) {
            for (int c = 0; c < 3; ++c) ep[i][c] = (ep[i][c] << 1) | pbit[i];
            if (ab) ep[i][3] = (ep[i][3] << 1) | pbit[i];
        }
        ++cb;
        if (ab) ++ab;
    }
    for (int i = 0; i < ends; ++i) {
        for (int c = 0; c < 3; ++c) { uint32_t v = ep[i][c] << (8 - cb); ep[i][c] = v | (v >> cb); }
        if (ab) { uint32_t v = ep[i][3] << (8 - ab); ep[i][3] = v | (v >> ab); }
    }
    auto setOf = [&](int i) { return M.ns == 1 ? 0 : M.ns == 2 ? kPart2[part][i] - '0' : kPart3[part][i] - '0'; };
    auto anchor = [&](int i) {
        if (i == 0) return true;
        if (M.ns == 2) return i == kAnchor2[part];
        if (M.ns == 3) return i == kAnchor3a[part] || i == kAnchor3b[part];
        return false;
    };
    int ix[16], ix2[16] = {};
    for (int i = 0; i < 16; ++i) ix[i] = (int)r.get(M.ib - (anchor(i) ? 1 : 0));
    if (M.ib2) for (int i = 0; i < 16; ++i) ix2[i] = (int)r.get(M.ib2 - (i == 0 ? 1 : 0));
    for (int i = 0; i < 16; ++i) {
        int s = setOf(i) * 2;
        int wc, wa;
        if (!M.ib2) wc = wa = weightsFor(M.ib)[ix[i]];
        else if (!isel) { wc = weightsFor(M.ib)[ix[i]]; wa = weightsFor(M.ib2)[ix2[i]]; }
        else { wc = weightsFor(M.ib2)[ix2[i]]; wa = weightsFor(M.ib)[ix[i]]; }
        uint8_t px[4];
        for (int c = 0; c < 4; ++c) {
            int w = c == 3 ? wa : wc;
            px[c] = (uint8_t)(((64 - w) * (int)ep[s][c] + w * (int)ep[s + 1][c] + 32) >> 6);
        }
        if (rot) std::swap(px[3], px[rot - 1]);
        memcpy(out + i * 4, px, 4);
    }
}

// BC6H: how each mode's bits are laid out. A field is the colour (r g b), the
// end point (w x y z), then the bits it fills, low to high: "rw0-9". A range
// written high to low ("rw11-10") fills from its high bit. "d" = partition.
struct Mode6 { uint8_t id, idBits, regions, transformed, wbits, dr, dg, db; const char* fields; };
const Mode6 kModes6[14] = {
    { 0x00, 2, 2, 1, 10, 5, 5, 5, "gy4 by4 bz4 rw0-9 gw0-9 bw0-9 rx0-4 gz4 gy0-3 gx0-4 bz0 gz0-3 bx0-4 bz1 by0-3 ry0-4 bz2 rz0-4 bz3 d" },
    { 0x01, 2, 2, 1, 7, 6, 6, 6, "gy5 gz4 gz5 rw0-6 bz0 bz1 by4 gw0-6 by5 bz2 gy4 bw0-6 bz3 bz5 bz4 rx0-5 gy0-3 gx0-5 gz0-3 bx0-5 by0-3 ry0-5 rz0-5 d" },
    { 0x02, 5, 2, 1, 11, 5, 4, 4, "rw0-9 gw0-9 bw0-9 rx0-4 rw10 gy0-3 gx0-3 gw10 bz0 gz0-3 bx0-3 bw10 bz1 by0-3 ry0-4 bz2 rz0-4 bz3 d" },
    { 0x06, 5, 2, 1, 11, 4, 5, 4, "rw0-9 gw0-9 bw0-9 rx0-3 rw10 gz4 gy0-3 gx0-4 gw10 gz0-3 bx0-3 bw10 bz1 by0-3 ry0-3 bz0 bz2 rz0-3 gy4 bz3 d" },
    { 0x0A, 5, 2, 1, 11, 4, 4, 5, "rw0-9 gw0-9 bw0-9 rx0-3 rw10 by4 gy0-3 gx0-3 gw10 bz0 gz0-3 bx0-4 bw10 by0-3 ry0-3 bz1 bz2 rz0-3 bz4 bz3 d" },
    { 0x0E, 5, 2, 1, 9, 5, 5, 5, "rw0-8 by4 gw0-8 gy4 bw0-8 bz4 rx0-4 gz4 gy0-3 gx0-4 bz0 gz0-3 bx0-4 bz1 by0-3 ry0-4 bz2 rz0-4 bz3 d" },
    { 0x12, 5, 2, 1, 8, 6, 5, 5, "rw0-7 gz4 by4 gw0-7 bz2 gy4 bw0-7 bz3 bz4 rx0-5 gy0-3 gx0-4 bz0 gz0-3 bx0-4 bz1 by0-3 ry0-5 rz0-5 d" },
    { 0x16, 5, 2, 1, 8, 5, 6, 5, "rw0-7 bz0 by4 gw0-7 gy5 gy4 bw0-7 gz5 bz4 rx0-4 gz4 gy0-3 gx0-5 gz0-3 bx0-4 bz1 by0-3 ry0-4 bz2 rz0-4 bz3 d" },
    { 0x1A, 5, 2, 1, 8, 5, 5, 6, "rw0-7 bz1 by4 gw0-7 by5 gy4 bw0-7 bz5 bz4 rx0-4 gz4 gy0-3 gx0-4 bz0 gz0-3 bx0-5 by0-3 ry0-4 bz2 rz0-4 bz3 d" },
    { 0x1E, 5, 2, 0, 6, 6, 6, 6, "rw0-5 gz4 bz0 bz1 by4 gw0-5 gy5 by5 bz2 gy4 bw0-5 gz5 bz3 bz5 bz4 rx0-5 gy0-3 gx0-5 gz0-3 bx0-5 by0-3 ry0-5 rz0-5 d" },
    { 0x03, 5, 1, 0, 10, 10, 10, 10, "rw0-9 gw0-9 bw0-9 rx0-9 gx0-9 bx0-9" },
    { 0x07, 5, 1, 1, 11, 9, 9, 9, "rw0-9 gw0-9 bw0-9 rx0-8 rw10 gx0-8 gw10 bx0-8 bw10" },
    { 0x0B, 5, 1, 1, 12, 8, 8, 8, "rw0-9 gw0-9 bw0-9 rx0-7 rw11-10 gx0-7 gw11-10 bx0-7 bw11-10" },
    { 0x0F, 5, 1, 1, 16, 4, 4, 4, "rw0-9 gw0-9 bw0-9 rx0-3 rw15-10 gx0-3 gw15-10 bx0-3 bw15-10" } };

// the fields read once into (colour, end point, bit) steps
struct Step6 { uint8_t c, e, bit; };
struct Plan6 { std::vector<Step6> steps; bool part = false; };
const Plan6* plans6() {
    static const std::vector<Plan6> plans = [] {
        std::vector<Plan6> v(14);
        for (int m = 0; m < 14; ++m) {
            const char* s = kModes6[m].fields;
            while (*s) {
                while (*s == ' ') ++s;
                if (*s == 'd') { v[m].part = true; ++s; continue; }
                if (!*s) break;
                uint8_t c = *s == 'r' ? 0 : *s == 'g' ? 1 : 2;
                uint8_t e = (uint8_t)(s[1] - 'w');
                s += 2;
                int a = 0, b;
                while (*s >= '0' && *s <= '9') a = a * 10 + (*s++ - '0');
                b = a;
                if (*s == '-') { ++s; b = 0; while (*s >= '0' && *s <= '9') b = b * 10 + (*s++ - '0'); }
                for (int k = a;; k += a <= b ? 1 : -1) {
                    v[m].steps.push_back({ c, e, (uint8_t)k });
                    if (k == b) break;
                }
            }
        }
        return v;
    }();
    return plans.data();
}

float halfToFloat(uint16_t h) {
    uint32_t s = (uint32_t)(h & 0x8000) << 16, e = (h >> 10) & 31, m = h & 1023;
    float f;
    if (e == 0) { f = (float)m / 16777216.0f; return s ? -f : f; }
    uint32_t u = e == 31 ? (s | 0x7F800000u | (m << 13)) : (s | ((e + 112) << 23) | (m << 13));
    memcpy(&f, &u, 4);
    return f;
}

void bc6hBlock(const uint8_t* src, float out[48]) {
    Bits r{ src };
    uint32_t id = r.get(2);
    if (id > 1) id |= r.get(3) << 2;
    int m = -1;
    for (int i = 0; i < 14; ++i) if (kModes6[i].id == id) m = i;
    if (m < 0) { for (int i = 0; i < 48; ++i) out[i] = 0; return; }
    const Mode6& M = kModes6[m];
    const Plan6& P = plans6()[m];
    int32_t ep[4][3] = {};
    for (const Step6& s : P.steps) ep[s.e][s.c] |= (int32_t)(r.get(1) << s.bit);
    int part = P.part ? (int)r.get(5) : 0;
    int ends = M.regions * 2;
    const int dl[3] = { M.dr, M.dg, M.db };
    if (M.transformed)
        for (int e = 1; e < ends; ++e)
            for (int c = 0; c < 3; ++c) {
                int32_t v = ep[e][c];
                if (v & (1 << (dl[c] - 1))) v -= 1 << dl[c];
                ep[e][c] = (ep[0][c] + v) & ((1 << M.wbits) - 1);
            }
    for (int e = 0; e < ends; ++e)
        for (int c = 0; c < 3; ++c) {
            int32_t v = ep[e][c];
            if (M.wbits < 15) {
                if (v == 0) v = 0;
                else if (v == (1 << M.wbits) - 1) v = 0xFFFF;
                else v = ((v << 16) + 0x8000) >> M.wbits;
            }
            ep[e][c] = v;
        }
    int ib = M.regions == 2 ? 3 : 4;
    const uint8_t* W = weightsFor(ib);
    for (int i = 0; i < 16; ++i) {
        int set = M.regions == 2 ? kPart2[part][i] - '0' : 0;
        bool anchor = i == 0 || (M.regions == 2 && i == kAnchor2[part]);
        int w = W[r.get(ib - (anchor ? 1 : 0))];
        for (int c = 0; c < 3; ++c) {
            int64_t v = ((int64_t)ep[set * 2][c] * (64 - w) + (int64_t)ep[set * 2 + 1][c] * w + 32) >> 6;
            out[i * 3 + c] = halfToFloat((uint16_t)((v * 31) >> 6));
        }
    }
}

void bc4Plane(const uint8_t* s, uint8_t out[16]) {
    int a = s[0], b = s[1], v[8] = { a, b };
    if (a > b) for (int i = 1; i < 7; ++i) v[i + 1] = ((7 - i) * a + i * b + 3) / 7;
    else { for (int i = 1; i < 5; ++i) v[i + 1] = ((5 - i) * a + i * b + 2) / 5; v[6] = 0; v[7] = 255; }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= (uint64_t)s[2 + i] << (8 * i);
    for (int i = 0; i < 16; ++i) out[i] = (uint8_t)v[(bits >> (3 * i)) & 7];
}

bool sizesOk(size_t len, int w, int h) {
    return w > 0 && h > 0 && w <= 16384 && h <= 16384 && len >= (size_t)((w + 3) / 4) * ((h + 3) / 4) * 16;
}

} // namespace

bool decodeBc7Blocks(const uint8_t* d, size_t len, int w, int h, Image& out) {
    if (!sizesOk(len, w, h)) return false;
    out.width = w; out.height = h; out.channels = 4;
    out.pixels.assign((size_t)w * h * 4, 0);
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4, d += 16) {
            uint8_t px[64];
            bc7Block(d, px);
            for (int j = 0; j < 4 && y + j < h; ++j)
                memcpy(&out.pixels[((size_t)(y + j) * w + x) * 4], px + j * 16, (size_t)std::min(4, w - x) * 4);
        }
    return true;
}

// a normal map: X and Y are stored, Z is what is left of the unit length
bool decodeBc5Blocks(const uint8_t* d, size_t len, int w, int h, bool normalZ, Image& out) {
    if (!sizesOk(len, w, h)) return false;
    out.width = w; out.height = h; out.channels = 3;
    out.pixels.assign((size_t)w * h * 3, 0);
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4, d += 16) {
            uint8_t r[16], g[16];
            bc4Plane(d, r);
            bc4Plane(d + 8, g);
            for (int j = 0; j < 4 && y + j < h; ++j)
                for (int i = 0; i < 4 && x + i < w; ++i) {
                    uint8_t* o = &out.pixels[((size_t)(y + j) * w + x + i) * 3];
                    o[0] = r[j * 4 + i];
                    o[1] = g[j * 4 + i];
                    if (normalZ) {
                        float a = o[0] / 127.5f - 1, b = o[1] / 127.5f - 1;
                        o[2] = (uint8_t)(std::sqrt(std::max(0.0f, 1 - a * a - b * b)) * 127.5f + 127.5f + 0.5f);
                    }
                }
        }
    return true;
}

bool decodeBc6hFloats(const uint8_t* d, size_t len, int w, int h, std::vector<float>& f) {
    if (!sizesOk(len, w, h)) return false;
    f.assign((size_t)w * h * 3, 0.0f);
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 4, d += 16) {
            float px[48];
            bc6hBlock(d, px);
            for (int j = 0; j < 4 && y + j < h; ++j)
                memcpy(&f[((size_t)(y + j) * w + x) * 3], px + j * 12, (size_t)std::min(4, w - x) * 12);
        }
    return true;
}

bool decodeBc6hBlocks(const uint8_t* d, size_t len, int w, int h, Image& out, float* white) {
    std::vector<float> f;
    if (!decodeBc6hFloats(d, len, w, h, f)) return false;
    std::vector<float> lum;
    size_t n = (size_t)w * h, step = std::max<size_t>(1, n / 65536);
    for (size_t i = 0; i < n; i += step) {
        float m = std::max(f[i * 3], std::max(f[i * 3 + 1], f[i * 3 + 2]));
        if (m == m && m < 1e6f) lum.push_back(m);
    }
    float top = 1.0f;
    if (!lum.empty()) {
        size_t k = std::min(lum.size() - 1, lum.size() * 99 / 100);
        std::nth_element(lum.begin(), lum.begin() + k, lum.end());
        top = lum[k] > 1e-6f ? lum[k] : 1.0f;
    }
    if (white) *white = top;
    out.width = w; out.height = h; out.channels = 3;
    out.pixels.resize(n * 3);
    for (size_t i = 0; i < n * 3; ++i) {
        float v = f[i] / top;
        v = v > 1 ? 1 : v > 0 ? v : 0;
        v = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f;
        out.pixels[i] = (uint8_t)(v * 255 + 0.5f);
    }
    return true;
}

} // namespace gt
