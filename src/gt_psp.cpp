// Asphalt: Urban GT 2 (PSP): the UMD image (.iso, ISO 9660) and the game's
// one data file in it, PSP_GAME/USRDIR/DataPSP/edit.mfd.
//
// edit.mfd   u32 n; n x { u32 id; u16 copies; u32 a; u32 size } (14 bytes);
//            then u32 m and m x u32 offsets. copies == 1: the object is at
//            offset a; otherwise it is stored `copies` times (once per
//            streaming pack) at offsets[a] ... offsets[a + copies - 1].
//            Offsets count from the start of edit.mfd. Nothing is packed.
// objects    ".BTX" pictures, "TREE" typed property trees (the game's
//            database), "H3DF" node hierarchies, "M3DF" texture lists, and
//            graphic objects (starting with a zero u32): a material table,
//            then named objects whose meshes are triangle lists:
//              u32 flags (top byte 0x10 / 0x30 / 0x80 / 0x90); 6 f32 box;
//              u16 vertices; u8 stride | 0x8000; u8 attr; u8 layout; u16 0;
//              vertices: uv (u16 x 2 at stride 20, f32 x 2 at 24), a normal
//              (s8 x 3, attr & 8) or an RGBA colour, f32 x 3 position
// .BTX       u32 version (6: 256 colours, 7: 16 colours, 0: RGBA), width,
//            height, bytes per row, ...; 40 bytes; the palette (RGBA); the
//            pixels, swizzled the PSP way (16-byte x 8-row blocks)
// Units are metres, Z up.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

namespace gt {

// What the game's car list says of a car model (filled when edit.mfd is
// listed): its name, its paints and its rims; and the pictures every car
// shares that the game swaps for those (a puppy, a turtle: placeholders)
namespace {
struct A2Car { std::string name; std::vector<uint32_t> paints, wheels; };
std::map<std::string, A2Car> g_a2Cars;        // by the model's file name
std::set<uint32_t> g_a2Placeholders;
std::map<std::string, std::string> g_a2Hier;   // a model's file name -> its H3DF's, in data/
uint32_t g_a2Wheel = 0;                       // a rim for a car the list does not name
}

namespace {
uint32_t r16(const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8)); }
uint32_t r32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
float rf(const uint8_t* p) { float f; memcpy(&f, p, 4); return f; }
}

// ------------------------------------------------------------------ .BTX
bool isPspBtx(const uint8_t* d, size_t n) {
    if (n < 40 || memcmp(d, ".BTX", 4) != 0) return false;
    uint32_t v = r32(d + 4), w = r32(d + 8), h = r32(d + 12);
    return (v == 0 || v == 6 || v == 7) && w && h && w <= 4096 && h <= 4096;
}

// the PSP keeps pictures in blocks 16 bytes wide and 8 rows high
static void unswizzle(const uint8_t* src, uint8_t* dst, uint32_t rowBytes, uint32_t rows) {
    if (rowBytes % 16 || rows % 8) { memcpy(dst, src, (size_t)rowBytes * rows); return; }
    uint32_t bw = rowBytes / 16;
    const uint8_t* s = src;
    for (uint32_t by = 0; by < rows / 8; ++by)
        for (uint32_t bx = 0; bx < bw; ++bx)
            for (uint32_t r = 0; r < 8; ++r, s += 16)
                memcpy(dst + (size_t)(by * 8 + r) * rowBytes + bx * 16, s, 16);
}

bool decodePspBtx(const uint8_t* d, size_t n, Image& out, std::string* info) {
    if (!isPspBtx(d, n)) return false;
    uint32_t v = r32(d + 4), w = r32(d + 8), h = r32(d + 12), row = r32(d + 16);
    uint32_t colours = v == 6 ? 256 : v == 7 ? 16 : 0;
    size_t pal = 40, pix = pal + colours * 4;
    if (!row || pix + (size_t)row * h > n) return false;
    int bits = v == 6 ? 8 : v == 7 ? 4 : 32;
    if ((size_t)w * bits / 8 > row) return false;
    Bytes lin((size_t)row * h);
    unswizzle(d + pix, lin.data(), row, h);
    out = Image();
    out.width = (int)w;
    out.height = (int)h;
    out.channels = 4;
    out.pixels.resize((size_t)w * h * 4);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t* o = &out.pixels[((size_t)y * w + x) * 4];
            const uint8_t* rowp = lin.data() + (size_t)y * row;
            if (bits == 32) { memcpy(o, rowp + x * 4, 4); continue; }
            uint32_t i = bits == 8 ? rowp[x] : ((rowp[x / 2] >> ((x & 1) * 4)) & 15);
            memcpy(o, d + pal + i * 4, 4);
        }
    if (info) *info = "Asphalt Urban GT 2 picture (.BTX, " + std::string(bits == 32 ? "RGBA" : bits == 8 ? "256 colours" : "16 colours") + ", PSP swizzled)";
    return true;
}

// ------------------------------------------------------------------ models
bool isUgtModelPath(const std::string& path) { return extensionOf(path) == "ugt"; }

namespace {
// a vertex block's header at p (the u16 count): see the top of the file
bool blockAt(const uint8_t* d, size_t n, size_t p, uint32_t& count, uint32_t& stride, uint32_t& attr) {
    if (p < 28 || p + 8 > n) return false;
    count = r16(d + p);
    stride = d[p + 2];
    if (!count || (stride != 20 && stride != 24) || d[p + 3] != 0x80) return false;
    attr = d[p + 4];
    uint8_t lay = d[p + 5];
    if ((attr != 0x0c && attr != 0x04) || (lay != 0x08 && lay != 0x0a && lay != 0x10 && lay != 0x12)) return false;
    if (d[p + 6] || d[p + 7]) return false;
    if ((stride == 24) != (lay >= 0x10)) return false;
    if (count % 3) return false;
    if (p + 8 + (size_t)count * stride > n) return false;
    for (uint32_t k = 0; k < std::min<uint32_t>(count, 3); ++k) {
        const uint8_t* q = d + p + 8 + (size_t)k * stride + stride - 12;
        for (int a = 0; a < 3; ++a) {
            float f = rf(q + 4 * a);
            if (!std::isfinite(f) || std::fabs(f) > 1e5f) return false;
        }
    }
    return true;
}

// a length-prefixed name (u32 length with the NUL, the text, NUL) ending at e
bool nameBefore(const uint8_t* d, size_t start, size_t len, std::string& out) {
    if (len < 2 || len > 64) return false;
    // (letters, digits, _ - . and spaces: object and material names)
    for (size_t i = 0; i + 1 < len; ++i) {
        uint8_t c = d[start + i];
        if (!isalnum(c) && c != '_' && c != '-' && c != '.' && c != ' ') return false;
    }
    if (d[start + len - 1] != 0) return false;
    out.assign((const char*)d + start, len - 1);
    return true;
}

void toToolA2(float x, float y, float z, float* o) { o[0] = -x; o[1] = z; o[2] = y; }

std::string lodOf(const std::string& name) {
    std::string l = lowerAscii(name);
    if (l.compare(0, 3, "fx_") == 0 || l.find("shadow") != std::string::npos || l.find("checkpoint") != std::string::npos ||
        l.find("reflection") != std::string::npos || l == "nozw")
        return "HELPERS";
    size_t at = l.rfind("_l");
    if (at != std::string::npos && at + 3 == l.size() && isdigit((unsigned char)l[at + 2]) && l[at + 2] != '0')
        return std::string("LOD") + l[at + 2];
    return "LOD0";
}
}

// The game keeps one wheel (03WheelFL) at the origin and puts it at the four
// corners itself. Each goes to its wheel arch: along the car where the body's
// underside, on its outer side, is highest over a wheel's length (one in
// each half), in to the body's side there, standing on the ground.
// Tool space: X along the car, Y up, Z across.
static void placeWheels(Model& m, std::vector<std::string>* report) {
    std::vector<size_t> wheel;
    std::vector<const Mesh*> body;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        std::string l = lowerAscii(m.meshes[i].part);
        if (l.find("wheel") != std::string::npos) wheel.push_back(i);
        else if (l.find("chassis") != std::string::npos && m.meshes[i].lod == "LOD0") body.push_back(&m.meshes[i]);
    }
    if (wheel.empty() || body.empty()) return;
    float wmn[3] = { 1e30f, 1e30f, 1e30f }, wmx[3] = { -1e30f, -1e30f, -1e30f };
    for (size_t i : wheel)
        for (size_t k = 0; k + 2 < m.meshes[i].positions.size(); k += 3)
            for (int a = 0; a < 3; ++a) {
                wmn[a] = std::min(wmn[a], m.meshes[i].positions[k + a]);
                wmx[a] = std::max(wmx[a], m.meshes[i].positions[k + a]);
            }
    float r = (wmx[1] - wmn[1]) * 0.5f, halfW = (wmx[2] - wmn[2]) * 0.5f;
    // only a wheel still at the origin is placed
    if (r < 0.1f || std::fabs((wmx[0] + wmn[0]) * 0.5f) > 0.2f || std::fabs((wmx[2] + wmn[2]) * 0.5f) > 0.2f) return;
    float x0 = 1e30f, x1 = -1e30f, side = 0;
    for (const Mesh* me : body)
        for (size_t k = 0; k + 2 < me->positions.size(); k += 3) {
            x0 = std::min(x0, me->positions[k]);
            x1 = std::max(x1, me->positions[k]);
            side = std::max(side, std::fabs(me->positions[k + 2]));
        }
    if (x1 - x0 < 4 * r) return;
    bool bike = side < 0.6f;   // (a bike: a front wheel, a rear one, the fork)
    if (!bike && placeOriginWheels(m, 0, [](const Mesh& me) {
            const std::string l = lowerAscii(me.part);
            return me.lod == "LOD0" && l.find("glow") == std::string::npos && l.find("light") == std::string::npos;
        }, true, report, 0.0f)) return;
    const int nb = 200;
    float slice = (x1 - x0) / nb;
    std::vector<float> under(nb, 1e30f);
    for (const Mesh* me : body)
        for (size_t t = 0; t + 2 < me->indices.size(); t += 3)
            for (int e = 0; e < 3; ++e) {
                const float* a = &me->positions[me->indices[t + e] * 3];
                const float* b = &me->positions[me->indices[t + (e + 1) % 3] * 3];
                for (int s = 0; s <= 8; ++s) {
                    float p[3];
                    for (int c = 0; c < 3; ++c) p[c] = a[c] + (b[c] - a[c]) * s / 8.0f;
                    if (!bike && std::fabs(p[2]) < side * 0.55f) continue;
                    int i = std::min(nb - 1, std::max(0, (int)((p[0] - x0) / slice)));
                    under[i] = std::min(under[i], p[1]);
                }
            }
    int win = std::max(3, (int)(1.6f * r / slice));
    float xs[2] = { 0, 0 };
    for (int half = 0; half < 2; ++half) {
        int lo = half ? nb / 2 : 0, hi = half ? nb : nb / 2;
        float best = -1e30f;
        int at = -1;
        for (int s = lo; s + win <= hi; ++s) {
            float sum = 0, ls = 0, rs = 0;
            int cnt = 0, lc = 0, rc = 0;
            for (int i = s; i < s + win; ++i) if (under[i] < 1e29f) { sum += under[i]; ++cnt; }
            for (int i = std::max(0, s - win / 2); i < s; ++i) if (under[i] < 1e29f) { ls += under[i]; ++lc; }
            for (int i = s + win; i < std::min(nb, s + win + win / 2); ++i) if (under[i] < 1e29f) { rs += under[i]; ++rc; }
            if (cnt * 2 < win || !lc || !rc) continue;
            float score = sum / cnt - std::max(ls / lc, rs / rc);
            if (score > best) { best = score; at = s; }
        }
        if (at < 0) return;
        xs[half] = x0 + (at + win * 0.5f) * slice;
    }
    if (bike) {
        // which end is the front: the headlights' (FX_Phare), or away from the exhaust
        float fx = 0, rx = 0;
        int fn = 0, rn = 0;
        for (const Mesh& me : m.meshes) {
            std::string l = lowerAscii(me.part);
            bool front = l.find("phare") != std::string::npos && l.find("stop") == std::string::npos;
            bool rear = l.find("exhaust") != std::string::npos || l.find("stop") != std::string::npos;
            for (size_t k = 0; k + 2 < me.positions.size(); k += 3) {
                if (front) { fx += me.positions[k]; ++fn; }
                if (rear) { rx += me.positions[k]; ++rn; }
            }
        }
        bool frontLow = fn ? fx / fn < (x0 + x1) * 0.5f : rn ? rx / rn > (x0 + x1) * 0.5f : true;
        // (a bike's underside has no arches: its wheels sit a radius in from its ends)
        float xf = frontLow ? x0 + r : x1 - r, xr = frontLow ? x1 - r : x0 + r;
        float lift = r - (wmn[1] + wmx[1]) * 0.5f;
        // the fork: its lowest point (where the axle goes) on the front axle
        float hLow = 1e30f, hX = 0;
        int hn = 0;
        for (const Mesh& me : m.meshes)
            if (lowerAscii(me.part).find("handle") != std::string::npos)
                for (size_t k = 1; k + 1 < me.positions.size(); k += 3) hLow = std::min(hLow, me.positions[k]);
        for (const Mesh& me : m.meshes)
            if (lowerAscii(me.part).find("handle") != std::string::npos)
                for (size_t k = 0; k + 2 < me.positions.size(); k += 3)
                    if (me.positions[k + 1] < hLow + 0.05f) { hX += me.positions[k]; ++hn; }
        if (hn) hX /= hn;
        for (Mesh& me : m.meshes) {
            std::string l = lowerAscii(me.part);
            bool w = l.find("wheel") != std::string::npos, handle = l.find("handle") != std::string::npos;
            if (!w && !handle) continue;
            bool rear = w && (l.find("wheelr") != std::string::npos || l.find("wheelb") != std::string::npos);
            float dx = rear ? xr : xf, dy = lift;
            if (handle && hn) { dx = xf - hX; dy = r - hLow; }
            for (size_t k = 0; k + 2 < me.positions.size(); k += 3) { me.positions[k] += dx; me.positions[k + 1] += dy; }
        }
        if (report) report->push_back("the wheels and the fork placed at the bike's arches");
        return;
    }
    // in to the body's side at each arch (not its mirrors')
    auto sideAt = [&](float x) {
        float s = 0;
        for (const Mesh* me : body)
            for (size_t k = 0; k + 2 < me->positions.size(); k += 3)
                if (std::fabs(me->positions[k] - x) < r && me->positions[k + 1] < r * 2.2f)
                    s = std::max(s, std::fabs(me->positions[k + 2]));
        return s > 0.3f ? s : side;
    };
    std::vector<Mesh> placed;
    for (int c = 0; c < 4; ++c) {
        float sd = sideAt(xs[c / 2]);
        float zOut = std::max(sd - halfW - 0.01f, sd * 0.5f);
        float dx = xs[c / 2], dz = (c & 1) ? -zOut : zOut;
        bool mirror = (c & 1) != 0;
        for (size_t i : wheel) {
            Mesh w = m.meshes[i];
            for (size_t k = 0; k + 2 < w.positions.size(); k += 3) {
                if (mirror) w.positions[k + 2] = -w.positions[k + 2];
                w.positions[k] += dx;
                w.positions[k + 1] += r - (wmn[1] + wmx[1]) * 0.5f;
                w.positions[k + 2] += dz;
            }
            if (mirror) {
                for (size_t k = 2; k < w.normals.size(); k += 3) w.normals[k] = -w.normals[k];
                for (size_t t = 0; t + 2 < w.indices.size(); t += 3) std::swap(w.indices[t + 1], w.indices[t + 2]);
            }
            static const char* nm[4] = { "_A_L", "_A_R", "_B_L", "_B_R" };
            w.name += nm[c];
            placed.push_back(std::move(w));
        }
    }
    for (size_t k = wheel.size(); k-- > 0;) m.meshes.erase(m.meshes.begin() + wheel[k]);
    for (Mesh& w : placed) m.meshes.push_back(std::move(w));
    if (report) report->push_back("the wheel placed at the four arches");
}

// ------------------------------------------------------------- placements
// Where each object of a track stands. The fields are not documented, so the
// place is looked for and only believed when it proves itself: at one and the
// same distance from (nearly) every object's name there must be a rotation -
// a unit quaternion, or an orthonormal matrix - with a position beside it
// that differs from object to object.
namespace {
struct Place { bool set = false; float r[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, t[3] = { 0, 0, 0 }; };

bool readFloats(const uint8_t* d, size_t n, long long at, int count, float* o) {
    if (at < 0 || (size_t)at + (size_t)count * 4 > n) return false;
    for (int i = 0; i < count; ++i) {
        o[i] = rf(d + at + 4 * i);
        if (!std::isfinite(o[i]) || std::fabs(o[i]) > 1e6f) return false;
    }
    return true;
}
bool unitQuat(const float* q) {
    return std::fabs(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] - 1) < 2e-3f;
}
// three rows at right angles, of the same or a similar length
bool orthoRows(const float* a, const float* b, const float* c) {
    auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
    float la = std::sqrt(dot(a, a)), lb = std::sqrt(dot(b, b)), lc = std::sqrt(dot(c, c));
    if (la < 0.05f || lb < 0.05f || lc < 0.05f || la > 20 || lb > 20 || lc > 20) return false;
    return std::fabs(dot(a, b)) < 0.01f * la * lb && std::fabs(dot(a, c)) < 0.01f * la * lc && std::fabs(dot(b, c)) < 0.01f * lb * lc;
}
bool spreadOut(const std::vector<Place>& v) {
    std::set<std::pair<int, int>> spots;
    size_t set = 0;
    for (const Place& p : v) if (p.set) { ++set; spots.insert({ (int)std::lround(p.t[0]), (int)std::lround(p.t[1]) }); }
    return set >= 4 && spots.size() * 3 >= set;
}
// anchors: per object a place in d (-1: none)
bool findPlaces(const uint8_t* d, size_t n, const std::vector<long long>& anchors, std::vector<Place>& out, std::string& how) {
    size_t have = 0;
    for (long long a : anchors) have += a >= 0;
    if (have < 4 || have * 10 < anchors.size() * 6) return false;
    size_t need = std::max<size_t>(4, have * 9 / 10);
    // kinds: 0 a 4 x 4, position in the last row; 1 a 4 x 4, position in the
    // last column; 2 a 3 x 3 then the position; 3 quaternion, position before
    // it; 4 quaternion, position after it; 5 position, scale, quaternion
    for (int kind = 0; kind < 6; ++kind)
        for (int delta = -192; delta <= 192; ++delta) {
            std::vector<Place> got(anchors.size());
            size_t ok = 0, seen = 0, wLast = 0, wFirst = 0;
            for (size_t i = 0; i < anchors.size(); ++i) {
                if (anchors[i] < 0) continue;
                if (++seen - ok > have - need) break;
                long long at = anchors[i] + delta;
                float f[16];
                Place& p = got[i];
                if (kind == 0 || kind == 1) {
                    if (!readFloats(d, n, at, 16, f) || std::fabs(f[15] - 1) > 1e-4f) continue;
                    const int z[2][3] = { { 3, 7, 11 }, { 12, 13, 14 } };
                    if (f[z[kind][0]] != 0 || f[z[kind][1]] != 0 || f[z[kind][2]] != 0 || !orthoRows(f, f + 4, f + 8)) continue;
                    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) p.r[r * 3 + c] = kind == 0 ? f[c * 4 + r] : f[r * 4 + c];
                    for (int c = 0; c < 3; ++c) p.t[c] = kind == 0 ? f[12 + c] : f[c * 4 + 3];
                } else if (kind == 2) {
                    if (!readFloats(d, n, at, 12, f) || !orthoRows(f, f + 3, f + 6)) continue;
                    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) p.r[r * 3 + c] = f[c * 3 + r];
                    for (int c = 0; c < 3; ++c) p.t[c] = f[9 + c];
                } else {
                    float q[4], t[3], s[3] = { 1, 1, 1 };
                    if (!readFloats(d, n, at, 4, q) || !unitQuat(q)) continue;
                    if (!readFloats(d, n, kind == 3 ? at - 12 : kind == 4 ? at + 16 : at - 24, 3, t)) continue;
                    // (a scale, where there is a believable one on the other side)
                    float o[3];
                    if (readFloats(d, n, kind == 3 ? at + 16 : at - 12, 3, o) && o[0] > 0.05f && o[1] > 0.05f && o[2] > 0.05f &&
                        o[0] < 20 && o[1] < 20 && o[2] < 20) memcpy(s, o, sizeof(s));
                    else if (kind == 5) continue;
                    if (std::fabs(q[3]) > 0.999f) ++wLast;
                    if (std::fabs(q[0]) > 0.999f) ++wFirst;
                    memcpy(p.r, q, sizeof(q));
                    memcpy(p.r + 4, s, sizeof(s));
                    memcpy(p.t, t, sizeof(t));
                }
                p.set = true;
                ++ok;
            }
            if (ok < need || !spreadOut(got)) continue;
            if (kind >= 3)
                for (Place& p : got) {
                    if (!p.set) continue;
                    float q[4], s[3];
                    memcpy(q, p.r, sizeof(q));
                    memcpy(s, p.r + 4, sizeof(s));
                    float w = q[3], x = q[0], y = q[1], z = q[2];
                    if (wFirst > wLast) { w = q[0]; x = q[1]; y = q[2]; z = q[3]; }
                    const float R[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
                                         2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
                                         2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y) };
                    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) p.r[r * 3 + c] = R[r * 3 + c] * s[c];
                }
            out = std::move(got);
            how = std::string(kind < 3 ? "matrix" : "quaternion") + " at " + std::to_string(delta);
            return true;
        }
    return false;
}
}

Model loadUgtModel(const std::string& path, const Bytes& data, const AssetSource& src, std::vector<std::string>* report) {
    Model m;
    const uint8_t* d = data.data();
    size_t n = data.size();
    std::string folder = path;
    {
        size_t at = folder.rfind("/models/");
        folder = at == std::string::npos ? std::string() : folder.substr(0, at);
    }
    // the material table: { u32 index; u32 id; u32 colour; u32 layers; u32 12; ... }
    // and per layer a name (DynamicTexture1: the paint the game puts there)
    // and its texture after the 0xABCD marker
    struct Mat { std::vector<uint32_t> tex; bool dynamic = false; };
    std::vector<Mat> mats;
    size_t firstBlock = n;
    std::vector<size_t> blocks;
    for (size_t p = 28; p + 8 <= n; ++p) {
        uint32_t c, s, a;
        if (blockAt(d, n, p, c, s, a)) { blocks.push_back(p); if (firstBlock == n) firstBlock = p; p += 7 + (size_t)c * s; }
    }
    for (size_t p = 0; p + 20 <= firstBlock; ++p) {
        if (r32(d + p) == mats.size() && r32(d + p + 16) == 12 && r32(d + p + 12) >= 1 && r32(d + p + 12) <= 16) {
            mats.emplace_back();
            p += 19;
            continue;
        }
        if (mats.empty()) continue;
        // a layer: u32 texture; u32 flags; u32 blend (1..8); u32 2; u32 -1
        if (p + 20 <= firstBlock && r32(d + p + 12) == 2 && r32(d + p + 16) == 0xffffffffu && r32(d + p + 8) >= 1 &&
            r32(d + p + 8) <= 8 && r32(d + p + 4) < 0x10000 && r32(d + p) && r32(d + p) < 0x1000000) {
            mats.back().tex.push_back(r32(d + p));
            p += 19;
        } else if (p + 19 <= firstBlock && memcmp(d + p, "DynamicTexture", 14) == 0) {
            mats.back().dynamic = true;
        }
    }
    // a material whose first layer is the paint placeholder shows its second
    // (the car's own picture: the police livery ...)
    std::vector<uint32_t> placeholder;
    for (const Mat& mt : mats) if (mt.dynamic && !mt.tex.empty()) placeholder.push_back(mt.tex[0]);
    auto texOf = [&](const Mat& mt) -> uint32_t {
        if (mt.tex.empty()) return 0;
        bool dyn = mt.dynamic || std::find(placeholder.begin(), placeholder.end(), mt.tex[0]) != placeholder.end();
        return dyn && mt.tex.size() > 1 ? mt.tex[1] : mt.tex[0];
    };
    // the objects: a block after a new name starts one
    std::vector<std::string> names(blocks.size());
    std::vector<int> objOf(blocks.size(), 0);
    std::vector<std::vector<size_t>> objects;
    std::vector<std::string> objName;
    std::vector<long long> objEnd;   // where each object's name ends
    std::vector<uint32_t> objId;     // each object's id: the lists below follow it
    {
        std::string name;
        size_t scanned = 0;
        for (size_t b = 0; b < blocks.size(); ++b) {
            size_t p = blocks[b];
            bool fresh = false;
            size_t nameEnd = 0;
            for (size_t q = scanned; q + 5 < p; ++q) {
                uint32_t len = r32(d + q);
                std::string s;
                if (len >= 2 && len <= 64 && q + 4 + len <= p && nameBefore(d, q + 4, len, s) && isalnum((unsigned char)s[0])) {
                    name = s;
                    fresh = true;
                    nameEnd = q + 4 + len;
                    q += 3 + len;
                }
            }
            uint32_t c, s, a;
            blockAt(d, n, p, c, s, a);
            scanned = p + 8 + (size_t)c * s;
            names[b] = name.empty() ? "object" : name;
            if (fresh || objects.empty()) {
                objects.emplace_back();
                objName.push_back(name);
                objEnd.push_back(fresh ? (long long)nameEnd : -1);
                objId.push_back(fresh && nameEnd + 44 <= p ? r32(d + nameEnd + 40) : 0);
            }
            objects.back().push_back(b);
            objOf[b] = (int)objects.size() - 1;
        }
    }
    // After the material table, each object's materials, one per block:
    // { u32 entry; u32 count; count x u32 material }, in the objects' order.
    // Objects that are copies of the one before (block_03 ... after block_02,
    // a bike's rear wheel) have none and share its.
    std::vector<std::vector<uint32_t>> lists;
    for (size_t p = 0; p + 8 <= firstBlock; ++p) {
        if (r32(d + p) != 0 || r32(d + p + 4) < 1 || r32(d + p + 4) > 256) continue;
        std::vector<std::vector<uint32_t>> got;
        size_t q = p;
        while (q + 8 <= firstBlock && r32(d + q) == got.size()) {
            uint32_t c = r32(d + q + 4);
            if (c < 1 || c > 256 || q + 8 + (size_t)c * 4 > firstBlock) break;
            std::vector<uint32_t> l(c);
            bool ok = true;
            for (uint32_t k = 0; k < c; ++k) { l[k] = r32(d + q + 8 + 4 * k); ok = ok && l[k] < mats.size(); }
            if (!ok) break;
            got.push_back(std::move(l));
            q += 8 + (size_t)c * 4;
        }
        if (got.size() > lists.size() && got.size() <= objects.size() * 2 + 8) lists = std::move(got);
    }
    std::vector<int> matOf(blocks.size(), -1);
    if (!lists.empty()) {
        std::vector<size_t> order(objects.size());
        for (size_t o = 0; o < order.size(); ++o) order[o] = o;
        // (in the file's order: an object with no entry is a copy of one before it)
        // line the objects (by id) up with the entries by their block
        // counts: an object may have no entry (it shares the one before
        // when its count fits), an entry may have no object
        size_t O = order.size(), E = lists.size();
        std::vector<int> cost((O + 1) * (E + 1), 1 << 28);
        std::vector<uint8_t> how((O + 1) * (E + 1), 0);   // 1 match, 2 skip object, 3 skip entry
        auto at = [&](size_t i, size_t j) -> int& { return cost[i * (E + 1) + j]; };
        at(0, 0) = 0;
        for (size_t i = 0; i <= O; ++i)
            for (size_t j = 0; j <= E; ++j) {
                int c = at(i, j);
                if (c >= (1 << 28)) continue;
                if (i < O && j < E && lists[j].size() == objects[order[i]].size() && c < at(i + 1, j + 1)) {
                    at(i + 1, j + 1) = c;
                    how[(i + 1) * (E + 1) + j + 1] = 1;
                }
                if (i < O) {
                    // a copy is like the object before it: as many blocks
                    bool copy = i > 0 && objects[order[i]].size() == objects[order[i - 1]].size();
                    int sc = c + (copy ? 1 : 3);
                    if (sc < at(i + 1, j)) { at(i + 1, j) = sc; how[(i + 1) * (E + 1) + j] = 2; }
                }
                if (j < E && c + 1 < at(i, j + 1)) { at(i, j + 1) = c + 1; how[i * (E + 1) + j + 1] = 3; }
            }
        std::vector<int> entryFor(O, -1);
        for (size_t i = O, j = E; i || j;) {
            uint8_t h = how[i * (E + 1) + j];
            if (h == 1) { entryFor[i - 1] = (int)(j - 1); --i; --j; }
            else if (h == 2) --i;
            else if (h == 3) --j;
            else break;
        }
        // an object without an entry is a copy: it takes the entry of an
        // object named like it (floor06 -> floor05) with as many blocks,
        // else of the one before it
        auto stem = [](std::string s) {
            s = lowerAscii(s);
            while (!s.empty() && (isdigit((unsigned char)s.back()) || s.back() == '_' || s.back() == '-')) s.pop_back();
            return s;
        };
        std::map<std::pair<std::string, size_t>, int> byStem;
        for (size_t i = 0; i < O; ++i)
            if (entryFor[i] >= 0) byStem[{ stem(names[objects[order[i]][0]]), objects[order[i]].size() }] = entryFor[i];
        int prev = -1;
        for (size_t i = 0; i < O; ++i) {
            size_t o = order[i];
            int use = entryFor[i];
            if (use < 0) {
                auto it = byStem.find({ stem(names[objects[o][0]]), objects[o].size() });
                if (it != byStem.end()) use = it->second;
                else if (prev >= 0 && lists[prev].size() == objects[o].size()) use = prev;
            }
            if (use >= 0)
                for (size_t b = 0; b < objects[o].size(); ++b) matOf[objects[o][b]] = (int)lists[use][b];
            if (entryFor[i] >= 0) prev = entryFor[i];
        }    } else {
        // none found: in order
        for (size_t b = 0; b < blocks.size() && b < mats.size(); ++b) matOf[b] = (int)b;
    }
    // a track's (or a group's) objects where they stand
    std::vector<Place> places;
    if (path.find("/cars/") == std::string::npos && path.find("/wheels/") == std::string::npos && objects.size() >= 4) {
        std::string how, where = "the model";
        bool found = findPlaces(d, n, objEnd, places, how);
        if (!found) {
            auto hi = g_a2Hier.find(baseName(path));
            Bytes h;
            if (hi != g_a2Hier.end() && src.read && src.read(folder + "/data/" + hi->second, h) && !h.empty()) {
                where = "its hierarchy (H3DF)";
                std::map<std::string, int> uses;
                for (const std::string& s : objName) ++uses[s];
                std::vector<long long> a(objects.size(), -1), first(objects.size(), -1), byId(objects.size(), -1);
                for (size_t o = 0; o < objects.size(); ++o) {
                    const std::string& s = objName[o];
                    if (uses[s] == 1 && s.size() >= 2) {
                        const char* z = s.c_str();        // (with its NUL)
                        auto it = std::search(h.begin(), h.end(), z, z + s.size() + 1);
                        if (it != h.end()) { first[o] = it - h.begin(); a[o] = first[o] + (long long)s.size() + 1; }
                    }
                    if (objId[o] > 255)
                        for (size_t q = 0; q + 4 <= h.size(); ++q) if (r32(h.data() + q) == objId[o]) { byId[o] = (long long)q; break; }
                }
                found = findPlaces(h.data(), h.size(), a, places, how) || findPlaces(h.data(), h.size(), first, places, how) ||
                        findPlaces(h.data(), h.size(), byId, places, how);
            }
        }
        if (found) {
            // vertices that already stand at those places stay where they are
            std::vector<float> size, off;
            for (size_t o = 0; o < objects.size(); ++o) {
                if (!places[o].set) continue;
                double c[3] = { 0, 0, 0 };
                size_t k = 0;
                for (size_t b : objects[o]) {
                    uint32_t cn, st, at2;
                    blockAt(d, n, blocks[b], cn, st, at2);
                    for (uint32_t i = 0; i < cn; ++i, ++k)
                        for (int x = 0; x < 3; ++x) c[x] += rf(d + blocks[b] + 8 + (size_t)i * st + st - 12 + 4 * x);
                }
                if (!k) continue;
                const float* t = places[o].t;
                double e0 = c[0] / k - t[0], e1 = c[1] / k - t[1], e2 = c[2] / k - t[2];
                size.push_back(std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]));
                off.push_back((float)std::sqrt(e0 * e0 + e1 * e1 + e2 * e2));
            }
            auto mid = [](std::vector<float>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; };
            if (!size.empty() && mid(off) < 0.25f * mid(size)) { places.clear(); if (report) report->push_back("the objects already stand in their places"); }
            else if (report) report->push_back("objects put in their places, read from " + where + " (" + how + ")");
        } else {
            places.clear();
            if (report) report->push_back("where each object stands was not found: they are drawn as stored");
        }
    }
    std::map<std::string, int> partCount;
    for (size_t b = 0; b < blocks.size(); ++b) {
        size_t p = blocks[b];
        uint32_t count, stride, attr;
        blockAt(d, n, p, count, stride, attr);
        Mesh me;
        me.part = names[b];
        int k = partCount[me.part]++;
        me.name = me.part + (k ? "_" + std::to_string(k) : "");
        me.lod = lodOf(me.part);
        me.material = "material_" + std::to_string(matOf[b]);
        uint32_t tex = matOf[b] >= 0 ? texOf(mats[matOf[b]]) : 0;
        // the game's placeholders: the car's own paint and rim instead (a
        // car the list does not name: a plain paint colour, a rim of the game's)
        bool solidPaint = false;
        // (a DynamicTexture layer alone is always a stand-in, a patch of grass
        // or a photo, however few cars share it)
        bool lone = tex && matOf[b] >= 0 && mats[matOf[b]].dynamic && mats[matOf[b]].tex.size() < 2;
        if (tex && (lone || g_a2Placeholders.count(tex)) && path.find("/cars/") != std::string::npos) {
            auto ci = g_a2Cars.find(baseName(path));
            const A2Car* info = ci == g_a2Cars.end() ? nullptr : &ci->second;
            const Mat& mt = mats[matOf[b]];
            bool dyn = mt.dynamic || (!mt.tex.empty() && std::find(placeholder.begin(), placeholder.end(), mt.tex[0]) != placeholder.end());
            if (lowerAscii(names[b]).find("wheel") != std::string::npos) {
                uint32_t rim = info && !info->wheels.empty() ? info->wheels[0] : g_a2Wheel;
                if (rim) tex = rim;
            }
            else if (dyn) {
                if (info && !info->paints.empty()) tex = info->paints[0];
                else { tex = 0; solidPaint = true; }
            }
        }
        if (solidPaint) me.material = "paint";
        if (tex && !folder.empty()) {
            me.texture = folder + "/textures/" + std::to_string(tex) + ".btx";
            me.material = "tex_" + std::to_string(tex);
        }
        const uint8_t* v = d + p + 8;
        bool normal = (attr & 8) != 0;
        for (uint32_t i = 0; i < count; ++i, v += stride) {
            float u, w;
            const uint8_t* extra;
            if (stride == 20) { u = r16(v) / 32768.0f; w = r16(v + 2) / 32768.0f; extra = v + 4; }
            else { u = rf(v); w = rf(v + 4); extra = v + 8; }
            const uint8_t* pp = v + stride - 12;
            float o[3];
            const Place* pl = !places.empty() && places[objOf[b]].set ? &places[objOf[b]] : nullptr;
            float gp[3] = { rf(pp), rf(pp + 4), rf(pp + 8) };
            if (pl) {
                float s[3] = { gp[0], gp[1], gp[2] };
                for (int r = 0; r < 3; ++r) gp[r] = pl->r[r * 3] * s[0] + pl->r[r * 3 + 1] * s[1] + pl->r[r * 3 + 2] * s[2] + pl->t[r];
            }
            toToolA2(gp[0], gp[1], gp[2], o);
            me.positions.insert(me.positions.end(), o, o + 3);
            me.uvs.push_back(u);
            me.uvs.push_back(w);
            if (normal) {
                float nn[3];
                float gn[3] = { (int8_t)extra[0] / 127.0f, (int8_t)extra[1] / 127.0f, (int8_t)extra[2] / 127.0f };
                if (pl) {
                    float s[3] = { gn[0], gn[1], gn[2] };
                    for (int r = 0; r < 3; ++r) gn[r] = pl->r[r * 3] * s[0] + pl->r[r * 3 + 1] * s[1] + pl->r[r * 3 + 2] * s[2];
                }
                toToolA2(gn[0], gn[1], gn[2], nn);
                float L = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                if (L > 1e-4f) for (float& f : nn) f /= L;
                me.normals.insert(me.normals.end(), nn, nn + 3);
            } else {
                for (int c = 0; c < 4; ++c) me.colors.push_back(std::min(1.0f, extra[c] / 128.0f));
            }
            me.indices.push_back(i);
        }
        // the PSP draws them clockwise
        for (size_t t = 0; t + 2 < me.indices.size(); t += 3) std::swap(me.indices[t + 1], me.indices[t + 2]);
        m.meshes.push_back(std::move(me));
    }
    placeWheels(m, report);
    // a car's magenta is its paint (the game colours it): one colour per car
    if (path.find("/cars/") != std::string::npos) {
        static const uint32_t kPaint[] = { 0xC81414, 0xF0BE00, 0x1446C8, 0xF06E00, 0xE6E6E6,
                                           0x19191C, 0x1E8C3C, 0xAAAFB4, 0x7814B4, 0x00A0B4 };
        uint32_t id = (uint32_t)atoi(baseName(path).c_str() + 4);
        uint32_t rgb = kPaint[id % (sizeof(kPaint) / sizeof(kPaint[0]))];
        // Magenta over most of the car is its paint. Over a small part of it
        // the car wears its own picture, and the magenta is what that leaves
        // to the game: the windows and the lamps, drawn as dark glass.
        double all = 0, keyed = 0;
        std::map<std::string, Image> pics;
        for (const Mesh& me : m.meshes) {
            if (me.lod != "LOD0" || lowerAscii(me.part).find("wheel") != std::string::npos) continue;
            const Image* im = nullptr;
            if (!me.texture.empty()) {
                auto it = pics.find(me.texture);
                if (it == pics.end()) {
                    Image got;
                    Bytes raw;
                    if (src.read && src.read(me.texture, raw)) decodePspBtx(raw.data(), raw.size(), got, nullptr);
                    it = pics.emplace(me.texture, std::move(got)).first;
                }
                if (!it->second.pixels.empty()) im = &it->second;
            }
            for (size_t t = 0; t + 2 < me.indices.size(); t += 3) {
                const uint32_t* ix = &me.indices[t];
                const float *a = &me.positions[ix[0] * 3], *b = &me.positions[ix[1] * 3], *c = &me.positions[ix[2] * 3];
                float e[3], f[3];
                for (int k = 0; k < 3; ++k) { e[k] = b[k] - a[k]; f[k] = c[k] - a[k]; }
                float x = e[1] * f[2] - e[2] * f[1], y = e[2] * f[0] - e[0] * f[2], z = e[0] * f[1] - e[1] * f[0];
                double area = 0.5 * std::sqrt(x * x + y * y + z * z);
                all += area;
                if (!im) { if (me.material == "paint") keyed += area; continue; }
                // (four spots of the triangle)
                static const float w[4][3] = { { .34f, .33f, .33f }, { .7f, .15f, .15f }, { .15f, .7f, .15f }, { .15f, .15f, .7f } };
                for (const auto& s : w) {
                    float u = 0, v = 0;
                    for (int k = 0; k < 3; ++k) { u += me.uvs[ix[k] * 2] * s[k]; v += me.uvs[ix[k] * 2 + 1] * s[k]; }
                    if (!std::isfinite(u) || !std::isfinite(v)) continue;
                    int px = std::min(im->width - 1, (int)((u - std::floor(u)) * im->width));
                    int py = std::min(im->height - 1, (int)((v - std::floor(v)) * im->height));
                    const uint8_t* q = &im->pixels[((size_t)py * im->width + px) * 4];
                    if (q[0] > 60 && q[2] > 60 && std::abs(q[0] - q[2]) < 48 && q[1] * 4 < std::min(q[0], q[2]) * 3) keyed += area / 4;
                }
            }
        }
        bool livery = all > 0 && keyed < all * 0.4;
        const uint32_t kGlass = 0x12161C;
        if (report && livery && keyed > 0) report->push_back("the car's own picture: its magenta windows and lamps drawn as dark glass");
        for (Mesh& me : m.meshes) {
            if (!me.texture.empty() && me.lod != "HELPERS") me.texture = paintTextureRef(me.texture, livery ? kGlass : rgb);
            if (me.texture.empty() && me.material == "paint") {
                me.color[0] = ((rgb >> 16) & 255) / 255.0f;
                me.color[1] = ((rgb >> 8) & 255) / 255.0f;
                me.color[2] = (rgb & 255) / 255.0f;
            }
        }
    }
    if (m.meshes.empty()) { m.warnings.push_back("no meshes found in this graphic object"); return m; }
    m.valid = true;
    if (report) report->push_back(std::to_string(m.meshes.size()) + " mesh block(s), " + std::to_string(mats.size()) + " material(s)");
    (void)src;
    return m;
}

// ------------------------------------------------------------------ edit.mfd
namespace {
struct MfdRec { uint32_t id, copies, a, size; };
}

bool indexPspMfd(const std::string& diskPath, size_t base, size_t size, const std::string& relPrefix,
                 int archive, Library& lib) {
    std::ifstream f(std::filesystem::u8path(diskPath), std::ios::binary);
    if (!f || size < 8) return false;
    auto rd = [&](size_t off, size_t len, Bytes& out) -> bool {
        if (off + len > size) return false;
        out.resize(len);
        f.seekg((std::streamoff)(base + off));
        f.read((char*)out.data(), (std::streamsize)len);
        return (size_t)f.gcount() == len;
    };
    Bytes h;
    if (!rd(0, 4, h)) return false;
    uint32_t nrec = r32(h.data());
    if (!nrec || nrec > 200000 || 8 + (size_t)nrec * 14 > size) return false;
    Bytes tab;
    if (!rd(0, 8 + (size_t)nrec * 14, tab)) return false;
    uint32_t noff = r32(tab.data() + 4 + (size_t)nrec * 14);
    if (noff > 1000000) return false;
    Bytes ot;
    if (!rd(8 + (size_t)nrec * 14, (size_t)noff * 4, ot)) return false;
    std::vector<MfdRec> recs(nrec);
    std::vector<uint32_t> at(nrec, 0);
    for (uint32_t i = 0; i < nrec; ++i) {
        const uint8_t* q = tab.data() + 4 + (size_t)i * 14;
        recs[i] = { r32(q), r16(q + 4), r32(q + 6), r32(q + 10) };
        if (recs[i].copies == 1) at[i] = recs[i].a;
        else if (recs[i].a < noff) at[i] = r32(ot.data() + (size_t)recs[i].a * 4);
        else at[i] = 0xffffffffu;
    }
    // what each object is
    std::vector<std::string> sig(nrec);
    for (uint32_t i = 0; i < nrec; ++i) {
        if (at[i] == 0xffffffffu || recs[i].size < 4 || (size_t)at[i] + recs[i].size > size) continue;
        Bytes s;
        if (rd(at[i], 4, s)) sig[i].assign((const char*)s.data(), 4);
    }
    auto add = [&](uint32_t i, const std::string& rel, const char* kind) {
        LibraryEntry e;
        e.path = relPrefix + "/" + rel;
        e.kind = kind;
        e.archive = archive;
        e.offset = (uint32_t)(base + at[i]);
        e.length = e.packedLength = recs[i].size;
        e.inBar = true;
        lib.entries.push_back(std::move(e));
    };
    // the car models: a graphic object whose hierarchy (just before it) has a chassis
    std::vector<uint8_t> carGeo(nrec, 0);   // 1 car, 2 a wheel set
    for (uint32_t i = 0; i < nrec; ++i) {
        if (sig[i] != std::string(4, '\0') || recs[i].size < 200) continue;
        for (uint32_t back = 1; back <= 3 && back <= i; ++back) {
            uint32_t j = i - back;
            if (sig[j] != "H3DF") continue;
            Bytes hb;
            if (rd(at[j], std::min<uint32_t>(recs[j].size, 1 << 16), hb)) {
                std::string s((const char*)hb.data(), hb.size());
                carGeo[i] = s.find("Chassis") != std::string::npos ? 1 : s.find("Wheel") != std::string::npos ? 2 : 0;
            }
            break;
        }
    }
    // each car model's pictures (its material layers: u32 texture; u32
    // flags; u32 blend; u32 2; u32 -1)
    std::map<uint32_t, std::set<uint32_t>> carTex;
    std::map<uint32_t, int> texUse;
    for (uint32_t i = 0; i < nrec; ++i) {
        if (carGeo[i] != 1) continue;
        Bytes b;
        if (!rd(at[i], std::min<uint32_t>(recs[i].size, 48 << 10), b)) continue;
        std::set<uint32_t>& s = carTex[i];
        for (size_t q = 0; q + 20 <= b.size(); ++q)
            if (r32(b.data() + q + 12) == 2 && r32(b.data() + q + 16) == 0xffffffffu && r32(b.data() + q + 8) >= 1 &&
                r32(b.data() + q + 8) <= 8 && r32(b.data() + q + 4) < 0x10000 && r32(b.data() + q) && r32(b.data() + q) < 0x1000000)
                s.insert(r32(b.data() + q));
        for (uint32_t x : s) ++texUse[x];
    }
    g_a2Placeholders.clear();
    for (auto& tu : texUse) if (tu.second > 8) g_a2Placeholders.insert(tu.first);
    // The car list (a TREE: per car its Name, MENU_CarName_X, and an
    // AccessoryFile: a TREE of its paints, TexFile, and rims, WheelFile).
    // A model is that car's when it uses one of those pictures itself.
    std::map<uint32_t, std::string> carName;   // record -> name
    std::map<uint32_t, A2Car> carInfo;          // record -> what the list says
    {
        std::map<uint32_t, uint32_t> byId;
        for (uint32_t i = 0; i < nrec; ++i) byId[recs[i].id] = i;
        struct Tree { std::map<uint32_t, std::string> names; std::vector<uint32_t> w; };
        auto readTree = [&](uint32_t i, Tree& t) -> bool {
            Bytes b;
            if (sig[i] != "TREE" || recs[i].size > (1u << 20) || !rd(at[i], recs[i].size, b) || b.size() < 12) return false;
            uint32_t ss = r32(b.data() + 8);
            if (12 + (size_t)ss > b.size()) return false;
            for (size_t k = 0; k < ss;) {
                size_t e = k;
                while (e < ss && b[12 + e]) ++e;
                t.names[(uint32_t)k] = std::string((const char*)b.data() + 12 + k, e - k);
                k = e + 1;
            }
            for (size_t p = 12 + ss; p + 4 <= b.size(); p += 4) t.w.push_back(r32(b.data() + p));
            return true;
        };
        auto is = [](const Tree& t, uint32_t v, const char* s) { auto it = t.names.find(v); return it != t.names.end() && it->second == s; };
        std::vector<std::pair<std::string, uint32_t>> cars;
        for (uint32_t i = 0; i < nrec && cars.empty(); ++i) {
            if (sig[i] != "TREE" || recs[i].size > 200000) continue;
            Tree t;
            if (!readTree(i, t)) continue;
            bool list = false;
            for (auto& nm : t.names) if (nm.second.compare(0, 13, "MENU_CarName_") == 0) { list = true; break; }
            if (!list) continue;
            std::string cur;
            for (size_t k = 0; k + 3 < t.w.size(); ++k) {
                if (is(t, t.w[k], "Name") && t.w[k + 1] == 3 && t.w[k + 2] == 1 && t.names.count(t.w[k + 3])) cur = t.names[t.w[k + 3]];
                if (is(t, t.w[k], "AccessoryFile") && t.w[k + 1] == 5 && t.w[k + 2] == 1 && !cur.empty()) cars.push_back({ cur, t.w[k + 3] });
            }
        }
        g_a2Wheel = 0;
        for (auto& c : cars) {
            auto bi = byId.find(c.second);
            Tree t;
            if (bi == byId.end() || !readTree(bi->second, t)) continue;
            A2Car info;
            info.name = c.first.compare(0, 13, "MENU_CarName_") == 0 ? c.first.substr(13) : c.first;
            std::set<uint32_t> refs;
            for (size_t k = 0; k + 3 < t.w.size(); ++k) {
                if (t.w[k + 1] != 5 || t.w[k + 2] < 1 || t.w[k + 2] > 8 || !t.names.count(t.w[k])) continue;
                const std::string& f = t.names[t.w[k]];
                for (uint32_t v = 0; v < t.w[k + 2] && k + 3 + v < t.w.size(); ++v) {
                    uint32_t x = t.w[k + 3 + v];
                    if (f == "TexFile") info.paints.push_back(x);
                    if (f == "WheelFile") info.wheels.push_back(x);
                    refs.insert(x);
                }
            }
            if (!g_a2Wheel && !info.wheels.empty()) g_a2Wheel = info.wheels[0];
            for (auto& ct : carTex)
                for (uint32_t x : ct.second)
                    if (!g_a2Placeholders.count(x) && refs.count(x) && !carName.count(ct.first)) {
                        carName[ct.first] = info.name;
                        carInfo[ct.first] = info;
                    }
        }
    }
    size_t added = 0;
    for (uint32_t i = 0; i < nrec; ++i) {
        if (sig[i] == "H3DF" || sig[i] == "M3DF" || sig[i] == "TREE") {
            add(i, "data/" + std::to_string(recs[i].id) + (sig[i] == "H3DF" ? ".h3df" : sig[i] == "M3DF" ? ".m3df" : ".tree"), "data");
            continue;
        }
        if (sig[i] == ".BTX") { add(i, "textures/" + std::to_string(recs[i].id) + ".btx", "texture"); ++added; continue; }
        if (sig[i] != std::string(4, '\0') || recs[i].size < 200) continue;
        // a graphic object: a car (its hierarchy two objects before has a
        // chassis), a track (a big one: named after its first object) or
        // something else
        std::string cat = "objects/", label;
        if (carGeo[i] == 1) cat = "cars/";
        else if (carGeo[i] == 2) cat = "wheels/";
        else if (recs[i].size >= 1000000) cat = "tracks/";
        if (carName.count(i)) label = carName[i];
        if (cat == "tracks/" || cat == "objects/") {
            Bytes hb;
            bool anyBlock = false;
            if (rd(at[i], std::min<uint32_t>(recs[i].size, 1 << 18), hb)) {
                // the first object name after the material table
                for (size_t p = 0; p + 9 < hb.size(); ++p) {
                    uint32_t c, s2, a;
                    if (!blockAt(hb.data(), hb.size(), p, c, s2, a)) continue;
                    anyBlock = true;
                    for (size_t q = 0; q + 5 < p; ++q) {
                        uint32_t len = r32(hb.data() + q);
                        std::string s;
                        if (len >= 3 && len <= 64 && q + 4 + len <= p && nameBefore(hb.data(), q + 4, len, s) && isalnum((unsigned char)s[0]))
                            label = s;
                    }
                    break;
                }
            }
            // (other data that starts with a zero: no meshes in it)
            if (!anyBlock && hb.size() == recs[i].size) continue;
        }
        std::string nm = (cat == "cars/" ? "car_" : cat == "wheels/" ? "wheel_" : cat == "tracks/" ? "track_" : "") +
                         std::to_string(recs[i].id);
        if (!label.empty()) {
            std::string clean;
            for (char c : label) clean += (isalnum((unsigned char)c) || c == '_' || c == '-') ? c : '_';
            nm += "_" + clean;
        }
        if (carInfo.count(i)) g_a2Cars[nm + ".ugt"] = carInfo[i];
        for (uint32_t back = 1; back <= 3 && back <= i; ++back)
            if (sig[i - back] == "H3DF") { g_a2Hier[nm + ".ugt"] = std::to_string(recs[i - back].id) + ".h3df"; break; }
        add(i, "models/" + cat + nm + ".ugt", "model");
        ++added;
    }
    return added > 0;
}

// ------------------------------------------------------------------ .iso
// ISO 9660: the primary volume descriptor at sector 16, its root directory;
// every file listed where it is. edit.mfd is opened as a folder.
bool indexIso(const std::string& diskPath, const std::string& relPath, Library& lib) {
    size_t total = fileSizeOf(diskPath);
    Bytes pvd;
    if (total < 17 * 2048 || total > 0xFFFFFFFFu || !readRange(diskPath, 16 * 2048, 2048, pvd) ||
        pvd[0] != 1 || memcmp(pvd.data() + 1, "CD001", 5) != 0)
        return false;
    int archive = (int)lib.archives.size();
    {
        Archive a;
        a.path = diskPath;
        a.size = total;
        lib.archives.push_back(std::move(a));
    }
    size_t before = lib.entries.size();
    struct Dir { uint32_t lba, size; std::string path; int depth; };
    std::vector<Dir> todo = { { r32(pvd.data() + 156 + 2), r32(pvd.data() + 156 + 10), relPath, 0 } };
    std::vector<std::pair<std::string, std::pair<uint32_t, uint32_t>>> mfds;
    size_t guard = 0;
    while (!todo.empty() && ++guard < 20000) {
        Dir dir = todo.back();
        todo.pop_back();
        Bytes b;
        if (dir.depth > 16 || dir.size > (1u << 24) || !readRange(diskPath, (size_t)dir.lba * 2048, dir.size, b)) continue;
        for (size_t i = 0; i < b.size();) {
            uint8_t L = b[i];
            if (!L) { i = (i / 2048 + 1) * 2048; continue; }
            if (i + L > b.size() || L < 34) break;
            const uint8_t* r = b.data() + i;
            uint32_t lba = r32(r + 2), sz = r32(r + 10);
            uint8_t flags = r[25], nl = r[32];
            i += L;
            if (33 + nl > L || (nl == 1 && r[33] <= 1)) continue;
            std::string nm((const char*)r + 33, nl);
            size_t semi = nm.find(';');
            if (semi != std::string::npos) nm.resize(semi);
            if (!nm.empty() && nm.back() == '.') nm.pop_back();
            std::string path = dir.path + "/" + nm;
            if (flags & 2) { todo.push_back({ lba, sz, path, dir.depth + 1 }); continue; }
            if ((size_t)lba * 2048 + sz > total) continue;
            if (lowerAscii(extensionOf(nm)) == "mfd") { mfds.push_back({ path, { lba * 2048, sz } }); continue; }
            LibraryEntry e;
            e.path = path;
            e.kind = classifyByName(path);
            e.archive = archive;
            e.offset = lba * 2048;
            e.length = e.packedLength = sz;
            e.inBar = true;
            lib.entries.push_back(std::move(e));
        }
    }
    for (auto& mf : mfds) {
        if (!indexPspMfd(diskPath, mf.second.first, mf.second.second, mf.first, archive, lib)) {
            LibraryEntry e;
            e.path = mf.first;
            e.kind = "data";
            e.archive = archive;
            e.offset = mf.second.first;
            e.length = e.packedLength = mf.second.second;
            e.inBar = true;
            lib.entries.push_back(std::move(e));
        }
    }
    if (lib.entries.size() == before) { lib.archives.pop_back(); return false; }
    return true;
}

}  // namespace gt
