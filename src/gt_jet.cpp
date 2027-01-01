// gt_jet.cpp - Asphalt 9: Legends (Gameloft's Jet engine, PC)
//
// The game's .pack files are zips; their files are stored and named by a hash
// (16 hex digits), so what a file is comes from its first bytes:
//   \x89jtex x  - a texture: BC1 / BC3 / BC5 / BC6H / BC7 or RGB(A), each mip
//                 level plain or zstd
//   \x89jmox    - a model: the node tree, materials, vertex streams (zstd),
//                 triangle strips as index differences, LOD levels
//   \x89jclx, \x89janx - collision and animation, listed only
// The index at the front of each pack and some files of main.pack are
// encrypted; G Tool leaves them alone and does not list them.
#include "gt.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <mutex>
#include <unordered_map>

namespace gt {

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static float rdf(const uint8_t* p) { float f; memcpy(&f, p, 4); return f; }

bool isJetTexture(const uint8_t* d, size_t n) { return d && n >= 0x5B && memcmp(d, "\x89jtex x", 7) == 0; }
bool isJetModel(const uint8_t* d, size_t n) { return d && n >= 0x33 && memcmp(d, "\x89jmox", 5) == 0; }
bool isJetModelPath(const std::string& path) { return extensionOf(path) == "jmodel"; }

// ================================================================ textures

// 0x1B u16 width, height; 0x20 u8 format, 0x22 u8 HDR ..., 0x23 u8 sRGB (2) /
// normal (8), 0x24 u8 3 = cube; 0x26 u16 mip levels; 0x33 u16 x 2 the full
// picture's size (a tex_lowres file holds the small levels of a bigger one).
// Then the levels, largest first: u32 whole size, u32 size + 8, u32 unpacked,
// u8 codec (0 plain, 3 zstd), u8, 2 floats (the range), the data.
bool decodeJetTexture(const uint8_t* d, size_t n, Image& out, std::string* info) {
    if (!isJetTexture(d, n)) return false;
    int w = rd16(d + 0x1B), h = rd16(d + 0x1D), fmt = d[0x20], flags = d[0x23], kind = d[0x24], mips = rd16(d + 0x26);
    int fullW = rd16(d + 0x33), fullH = rd16(d + 0x35);
    if (!w || !h || w > 16384 || h > 16384) return false;
    size_t at = 0;
    for (size_t q = 0x3C; q <= 0x70 && q + 22 <= n; ++q) {      // (a cube map's faces are blocks of their own first)
        uint32_t t = rd32(d + q), c = rd32(d + q + 4);
        if (t >= 22 && t == c + 14 && q + t <= n && rd32(d + q + 8)) { at = q; break; }
    }
    if (!at) return false;
    uint32_t c = rd32(d + at + 4), plain = rd32(d + at + 8);
    uint8_t codec = d[at + 12];
    const uint8_t* body = d + at + 22;
    size_t size = c - 8;
    Bytes un;
    if (plain > (512u << 20)) return false;
    if (codec == 3) {
        if (!zstdDecompress(body, size, plain, un)) {
            if (info) *info = "jtex: a zstd level that did not unpack";
            return false;
        }
        body = un.data();
        size = un.size();
    } else if (codec != 0) {
        if (info) *info = "jtex: level packing " + std::to_string(codec) + " is not known";
        return false;
    }
    const char* name = "?";
    bool ok = false;
    float white = 0;
    size_t px = (size_t)w * h;
    switch (fmt) {
    case 5:
    case 6: {
        int ch = fmt == 5 ? 3 : 4;
        name = fmt == 5 ? "RGB8" : "RGBA8";
        if (size >= px * ch) {
            out.width = w; out.height = h; out.channels = ch;
            out.pixels.assign(body, body + px * ch);
            ok = true;
        }
        break;
    }
    case 11: name = "BC1"; ok = decodeDxtBlocks(body, size, w, h, 1, out); break;
    case 12: name = "BC3"; ok = decodeDxtBlocks(body, size, w, h, 5, out); break;
    case 34: name = "BC7"; ok = decodeBc7Blocks(body, size, w, h, out); break;
    case 35: name = "BC6H"; ok = decodeBc6hBlocks(body, size, w, h, out, &white); break;
    case 36: name = "BC5"; ok = decodeBc5Blocks(body, size, w, h, (flags & 8) != 0, out); break;
    default: break;
    }
    if (info) {
        char b[256];
        if (!ok) snprintf(b, sizeof(b), "jtex, format %d (not read)", fmt);
        else {
            snprintf(b, sizeof(b), "Asphalt 9 jtex, %s%s, %d x %d, %d mip level%s%s%s", name,
                     (flags & 2) ? " sRGB" : (flags & 8) ? " normal map" : "", w, h, mips, mips == 1 ? "" : "s",
                     codec == 3 ? ", zstd" : "", kind == 3 ? ", a cube map (its first face)" : "");
            if (fullW > w || fullH > h)
                snprintf(b + strlen(b), sizeof(b) - strlen(b), ", the small levels of %d x %d", fullW, fullH);
            if (fmt == 35) snprintf(b + strlen(b), sizeof(b) - strlen(b), ", HDR (white = %.3g)", white);
        }
        *info = b;
    }
    return ok;
}

// ================================================================ models

namespace {

struct M4 { float m[16]; };     // column-major
M4 ident() { M4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r; }
M4 mul(const M4& a, const M4& b) {
    M4 r{};
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[k * 4 + rr] * b.m[c * 4 + k];
            r.m[c * 4 + rr] = s;
        }
    return r;
}

struct Node {
    std::string name;
    int parent = -1;
    float t[3], q[4], s[3];
};

M4 trs(const Node& n) {
    float x = n.q[0], y = n.q[1], z = n.q[2], w = n.q[3];
    float l = std::sqrt(x * x + y * y + z * z + w * w);
    if (l > 1e-8f) { x /= l; y /= l; z /= l; w /= l; } else { x = y = z = 0; w = 1; }
    float R[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                   2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                   2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) };
    M4 r = ident();
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) r.m[col * 4 + row] = R[row * 3 + col] * n.s[col];
    r.m[12] = n.t[0]; r.m[13] = n.t[1]; r.m[14] = n.t[2];
    return r;
}

// game: Z up, front +Y  ->  tool: Y up, front -Z
void toTool(const float* g, float* o) { o[0] = g[0]; o[1] = g[2]; o[2] = -g[1]; }

// a name: u32 length, then the letters XORed with 0xAB
bool readName(const uint8_t* d, size_t n, size_t& p, std::string& out) {
    if (p + 4 > n) return false;
    uint32_t l = rd32(d + p);
    if (l > 256 || p + 4 + l > n) return false;
    out.clear();
    for (uint32_t i = 0; i < l; ++i) {
        uint8_t c = (uint8_t)(d[p + 4 + i] ^ 0xAB);
        if (c < 32 || c == 127) return false;     // (a few names hold UTF-8 letters)
        out += (char)c;
    }
    p += 4 + l;
    return true;
}

bool readNode(const uint8_t* d, size_t n, size_t& p, size_t index, Node& out, uint16_t& extra) {
    size_t q = p;
    if (!readName(d, n, q, out.name) || q + 44 > n) return false;
    out.parent = (int16_t)rd16(d + q);
    if (out.parent < -1 || out.parent >= (int)index + (index == 0 ? 1 : 0)) return false;
    for (int i = 0; i < 3; ++i) out.t[i] = rdf(d + q + 2 + 4 * i);
    for (int i = 0; i < 4; ++i) out.q[i] = rdf(d + q + 14 + 4 * i);
    for (int i = 0; i < 3; ++i) out.s[i] = rdf(d + q + 30 + 4 * i);
    extra = rd16(d + q + 42);
    p = q + 44;
    return true;
}

struct Attr {
    int fmt = 0, kind = 0;
    uint8_t bits[4] = {};
    float v[8] = {};
    uint32_t off = 0;
    bool constant = false, have = false;
};

struct Sub {
    uint8_t idxBits = 0;
    uint32_t tris = 0, verts = 0, idxCount = 0, idxOff = 0, material = 0;
    Attr attr[21];
};

int attrComponents(int bit) { return bit < 2 ? 3 : bit >= 11 && bit <= 18 ? 2 : 4; }

bool readSub(const uint8_t* d, size_t n, size_t& p, Sub& s, std::string& why) {
    if (p + 68 > n) { why = "a part runs past the end"; return false; }
    uint32_t mask = rd32(d + p);
    p += 36;                        // three masks and the part's box
    s.idxBits = d[p + 1];
    s.tris = rd32(d + p + 6);
    s.verts = rd32(d + p + 10);
    s.idxCount = rd32(d + p + 18);
    s.idxOff = rd32(d + p + 22);
    s.material = rd32(d + p + 26);
    p += 32;
    for (int bit = 0; bit < 21; ++bit) {
        if (!((mask >> bit) & 1)) continue;
        Attr& a = s.attr[bit];
        if (p + 2 > n) { why = "a part runs past the end"; return false; }
        a.fmt = d[p]; a.kind = d[p + 1];
        a.have = true;
        p += 2;
        int nc = attrComponents(bit), floats;
        if (a.kind == 0 || a.kind == 2) floats = 2 * nc;       // offset, scale
        else if (a.kind == 1) { floats = nc; a.constant = true; }
        else if (a.kind == 7) floats = 8;
        else if (a.kind == 6) {                                // bits per component, offset, scale
            if (p + nc > n) return false;
            for (int i = 0; i < nc; ++i) a.bits[i] = d[p + i];
            p += nc;
            floats = 2 * nc;
        } else {
            why = "a vertex layout G Tool does not know (attribute " + std::to_string(bit) + ", kind " +
                  std::to_string(a.kind) + ")";
            return false;
        }
        if (p + floats * 4 + 4 > n) { why = "a part runs past the end"; return false; }
        for (int i = 0; i < floats; ++i) a.v[i] = rdf(d + p + 4 * i);
        p += (size_t)floats * 4;
        if (!a.constant) { a.off = rd32(d + p); p += 4; }
    }
    return true;
}

// `bits` of a whole number stored in as few bytes as hold them, signed
int32_t quantAt(const uint8_t* p, int bits) {
    uint32_t v = 0;
    int bytes = (bits + 7) / 8;
    for (int i = 0; i < bytes && i < 4; ++i) v |= (uint32_t)p[i] << (8 * i);
    if (bits < 32) {
        v &= (1u << bits) - 1;
        if (bits > 0 && (v >> (bits - 1))) v |= ~((1u << bits) - 1);
    }
    return (int32_t)v;
}

bool readQuant(const Bytes& buf, const Attr& a, int nc, uint32_t verts, std::vector<float>& out) {
    size_t stride = 0, at[4] = {};
    for (int i = 0; i < nc; ++i) {
        if (a.bits[i] < 1 || a.bits[i] > 32) return false;
        at[i] = stride;
        stride += (size_t)(a.bits[i] + 7) / 8;
    }
    if ((size_t)a.off + stride * verts > buf.size()) return false;
    out.resize((size_t)verts * nc);
    for (uint32_t v = 0; v < verts; ++v) {
        const uint8_t* p = buf.data() + a.off + stride * v;
        for (int i = 0; i < nc; ++i) {
            double top = a.bits[i] > 1 ? (double)((1ull << (a.bits[i] - 1)) - 1) : 1.0;
            out[(size_t)v * nc + i] = (float)(a.v[i] + quantAt(p + at[i], a.bits[i]) / top * a.v[nc + i]);
        }
    }
    return true;
}

// unsigned, for the vertex colours
bool readColour(const Bytes& buf, const Attr& a, uint32_t verts, std::vector<float>& out) {
    if (a.constant) return false;
    if (a.kind != 6 || (size_t)a.off + (size_t)verts * 4 > buf.size()) return false;
    for (int i = 0; i < 4; ++i) if (a.bits[i] > 8) return false;
    out.resize((size_t)verts * 4);
    for (uint32_t v = 0; v < verts; ++v)
        for (int i = 0; i < 4; ++i) {
            float f = buf[a.off + (size_t)v * 4 + i] / 255.0f;
            out[(size_t)v * 4 + i] = f;
        }
    return true;
}

bool readPositions(const Bytes& buf, const Attr& a, uint32_t verts, std::vector<float>& out) {
    if (a.kind == 6) return readQuant(buf, a, 3, verts, out);
    if (a.kind != 0) return false;
    size_t stride = a.fmt == 2 ? 12 : a.fmt == 6 ? 4 : a.fmt == 10 ? 8 : 0;
    if (!stride || (size_t)a.off + stride * verts > buf.size()) return false;
    out.resize((size_t)verts * 3);
    for (uint32_t v = 0; v < verts; ++v) {
        const uint8_t* p = buf.data() + a.off + stride * v;
        for (int i = 0; i < 3; ++i) {
            float f = a.fmt == 2 ? rdf(p + 4 * i) : a.fmt == 6 ? (int8_t)p[i] / 127.0f : (int16_t)rd16(p + 2 * i) / 32767.0f;
            out[(size_t)v * 3 + i] = a.fmt == 2 && a.v[3] == 0 ? f : a.v[i] + f * a.v[3 + i];
        }
    }
    return true;
}

// octahedral, two signed bytes
bool readNormals(const Bytes& buf, const Attr& a, uint32_t verts, std::vector<float>& out) {
    out.resize((size_t)verts * 3);
    if (a.constant) {
        for (uint32_t v = 0; v < verts; ++v) for (int i = 0; i < 3; ++i) out[(size_t)v * 3 + i] = a.v[i];
        return true;
    }
    if (a.kind != 2 || (size_t)a.off + (size_t)verts * 2 > buf.size()) { out.clear(); return false; }
    for (uint32_t v = 0; v < verts; ++v) {
        float x = (int8_t)buf[a.off + (size_t)v * 2] / 127.0f, y = (int8_t)buf[a.off + (size_t)v * 2 + 1] / 127.0f;
        float z = 1 - std::fabs(x) - std::fabs(y);
        if (z < 0) {
            float ox = x;
            x = (1 - std::fabs(y)) * (ox >= 0 ? 1.0f : -1.0f);
            y = (1 - std::fabs(ox)) * (y >= 0 ? 1.0f : -1.0f);
        }
        float l = std::sqrt(x * x + y * y + z * z);
        if (l < 1e-6f) { z = 1; l = 1; }
        out[(size_t)v * 3] = x / l; out[(size_t)v * 3 + 1] = y / l; out[(size_t)v * 3 + 2] = z / l;
    }
    return true;
}

// Counted in eighths of the texture, in both formats (8, and 1 where a value
// is past +-1).
bool readUv(const Bytes& buf, const Attr& a, uint32_t verts, std::vector<float>& out) {
    if (a.constant) {
        out.resize((size_t)verts * 2);
        for (uint32_t v = 0; v < verts; ++v) { out[(size_t)v * 2] = a.v[0]; out[(size_t)v * 2 + 1] = a.v[1]; }
    } else if (a.kind != 6 || !readQuant(buf, a, 2, verts, out)) {
        out.clear();
        return false;
    }
    for (float& f : out) f *= 8.0f;
    return true;
}

// Triangle strips. The indices are differences (`bits` wide, signed) from the
// one before; a zero ends a strip - but as the first of a strip it is a vertex
// (the one the strip before ended on, or vertex 0).
bool readStrips(const Bytes& buf, const Sub& s, std::vector<uint32_t>& tri) {
    if (s.idxBits < 1 || s.idxBits > 32) return false;
    size_t w = (size_t)(s.idxBits + 7) / 8;
    if ((size_t)s.idxOff + w * s.idxCount > buf.size()) return false;
    int64_t cur = 0;
    uint32_t a = 0, b = 0;
    int run = 0;
    for (uint32_t i = 0; i < s.idxCount; ++i) {
        int32_t dv = quantAt(buf.data() + s.idxOff + w * i, s.idxBits);
        if (dv == 0 && run > 0) { run = 0; continue; }
        cur += dv;
        if (cur < 0 || cur >= (int64_t)s.verts) return false;
        uint32_t c = (uint32_t)cur;
        if (run >= 2 && a != b && b != c && a != c) {
            if (run & 1) { tri.push_back(b); tri.push_back(a); tri.push_back(c); }
            else { tri.push_back(a); tri.push_back(b); tri.push_back(c); }
        }
        a = b; b = c;
        ++run;
    }
    return !tri.empty();
}

// ---- what the game's order of files tells (see gt_a9_data.inc) ----
struct A9Car { uint64_t car; const char* name; uint64_t mask, details, normal, lights, glass, far, rimMask; };
struct A9Sheet { uint64_t car; const char* material; uint64_t sheet, normal; int body; };
struct A9Tyre { uint64_t hash; const char* name; uint64_t normal; };
struct A9CarTyre { uint64_t car, tyre; };
struct A9Livery { uint64_t car, texture, far; int uv; };
struct A9Texture { uint64_t hash; uint16_t owner; const char* what; };
struct A9Atlas { uint64_t car, body, rest; };
struct A9Material { const char* name; uint64_t texture; };
#include "gt_a9_data.inc"

// ---- cars of an update newer than the tables ----
// An update adds its cars at the end of the cars of mdc.pack, and their
// textures at the end of the cars' textures of tex.pack, both in the same
// order. The cars the tables do not know are matched with the blocks of
// textures they do not know - when there are as many of the one as the other.
struct NewTexture { uint64_t hash; int format, width, height, flags; };
struct NewCars {
    std::mutex lock;
    std::map<std::string, std::vector<uint64_t>> cars;          // by the game's folder
    std::map<std::string, std::vector<std::vector<NewTexture>>> runs;
    std::map<uint64_t, A9Car> known;
    std::map<uint64_t, std::vector<A9Livery>> liveries;
    std::deque<std::string> names;
};
NewCars& newCars() { static NewCars n; return n; }

struct NewBlock { A9Car car; std::vector<A9Livery> liveries; };

// the blocks of a run of unknown textures: [liveries] paint mask, details, details mask,
// normal map, rim mask, lights, glass, far model, [the liveries' far models]
std::vector<NewBlock> newBlocks(const std::vector<NewTexture>& t) {
    enum { BC3 = 12, BC7 = 34, BC5 = 36 };
    auto is = [&](size_t i, int f, int flags, int w) {
        return i < t.size() && t[i].format == f && t[i].flags == flags && (!w || t[i].width == w);
    };
    std::vector<size_t> at;
    for (size_t i = 0; i + 3 < t.size(); ++i)
        if (is(i, BC7, 0, 1024) && is(i + 1, BC3, 2, 1024) && is(i + 2, BC7, 0, 0) && is(i + 3, BC5, 8, 0)) at.push_back(i);
    std::vector<NewBlock> out;
    size_t from = 0;
    for (size_t b = 0; b < at.size(); ++b) {
        size_t i = at[b], p = i + 4, end = b + 1 < at.size() ? at[b + 1] : t.size();
        NewBlock n{};
        n.car.mask = t[i].hash;
        n.car.details = t[i + 1].hash;
        n.car.normal = t[i + 3].hash;
        if (is(p, BC7, 0, 256)) n.car.rimMask = t[p++].hash;
        while (p < end && !is(p, BC7, 2, 0)) ++p;
        if (p < end) n.car.lights = t[p++].hash;
        if (p < end && is(p, BC3, 2, 0)) n.car.glass = t[p++].hash;
        std::vector<size_t> pictures;
        for (size_t k = from; k < i; ++k) if (is(k, BC7, 2, 2048)) pictures.push_back(k);
        std::vector<uint64_t> far;
        for (; p < end && t[p].width <= 512; ++p) if (is(p, BC7, 2, 0)) far.push_back(t[p].hash);
        if (!far.empty()) n.car.far = far[0];
        // a livery left over from the block before (a set for an older car) has no place here: the last ones are this car's
        size_t mine = far.size() > 1 ? std::min(pictures.size(), far.size() - 1) : 0;
        for (size_t k = 0; k < mine; ++k)
            n.liveries.push_back({ 0, t[pictures[pictures.size() - mine + k]].hash, far[1 + k], 1 });
        out.push_back(n);
        from = p;
    }
    return out;
}

void matchNewCars(const std::string& folder) {      // (with the lock held)
    NewCars& n = newCars();
    const std::vector<uint64_t>& cars = n.cars[folder];
    std::vector<NewBlock> blocks;
    for (const auto& run : n.runs[folder])
        for (const NewBlock& b : newBlocks(run)) blocks.push_back(b);
    bool sure = blocks.size() == cars.size();
    for (size_t i = 0; i < cars.size(); ++i) {
        A9Car c = sure ? blocks[i].car : A9Car{};
        c.car = cars[i];
        auto was = n.known.find(c.car);
        if (was != n.known.end()) c.name = was->second.name;
        else {
            char b[24];
            snprintf(b, sizeof(b), "New_Car_%02u", (unsigned)(i + 1));
            n.names.push_back(b);
            c.name = n.names.back().c_str();
        }
        if (was != n.known.end() && !sure) continue;
        n.known[c.car] = c;
        if (!sure) continue;
        std::vector<A9Livery>& l = n.liveries[c.car];
        l = blocks[i].liveries;
        for (A9Livery& v : l) v.car = c.car;
    }
}

bool a9CarOf(uint64_t hash, A9Car& out) {
    if (!hash) return false;
    for (const A9Car& c : kA9Cars) if (c.car == hash) { out = c; return true; }
    NewCars& n = newCars();
    std::lock_guard<std::mutex> hold(n.lock);
    auto it = n.known.find(hash);
    if (it == n.known.end()) return false;
    out = it->second;
    return true;
}

std::vector<A9Livery> a9LiveriesOf(uint64_t car) {
    std::vector<A9Livery> v;
    if (!car) return v;
    for (const A9Livery& l : kA9Liveries) if (l.car == car) v.push_back(l);
    NewCars& n = newCars();
    std::lock_guard<std::mutex> hold(n.lock);
    auto it = n.liveries.find(car);
    if (it != n.liveries.end()) v.insert(v.end(), it->second.begin(), it->second.end());
    return v;
}

std::string hex16(uint64_t h) {
    char b[20];
    snprintf(b, sizeof(b), "%08X%08X", (unsigned)(h >> 32), (unsigned)h);
    return b;
}

const A9Texture* a9Texture(uint64_t hash) {
    static const std::map<uint64_t, const A9Texture*> byHash = [] {
        std::map<uint64_t, const A9Texture*> m;
        for (const A9Texture& t : kA9Textures) m[t.hash] = &t;
        return m;
    }();
    auto it = byHash.find(hash);
    return it == byHash.end() ? nullptr : it->second;
}

// the file name G Tool lists a texture of tex.pack under (no extension)
std::string a9TextureStem(uint64_t hash, std::string* folder = nullptr) {
    const A9Texture* t = a9Texture(hash);
    if (!t) return hex16(hash);
    std::string car = kA9Owners[t->owner];
    if (folder) *folder = "cars/" + car;
    return car + "_" + t->what + " (" + hex16(hash) + ")";
}

// the 16 hex digits of a path's last part, 0 when there are none
uint64_t hashOfPath(const std::string& path) {
    std::string s = baseName(path);
    for (size_t i = s.size() >= 16 ? s.size() - 16 + 1 : 0; i-- > 0;) {
        uint64_t v = 0;
        size_t k = 0;
        for (; k < 16; ++k) {
            char c = s[i + k];
            if (c >= '0' && c <= '9') v = v * 16 + (uint64_t)(c - '0');
            else if (c >= 'A' && c <= 'F') v = v * 16 + (uint64_t)(c - 'A' + 10);
            else break;
        }
        if (k == 16) return v;
    }
    return 0;
}

std::string hexRgb(const float c[4]) {
    char b[8];
    snprintf(b, sizeof(b), "%02X%02X%02X", (unsigned)(c[0] * 255 + .5f) & 255, (unsigned)(c[1] * 255 + .5f) & 255,
             (unsigned)(c[2] * 255 + .5f) & 255);
    return b;
}

// A material whose picture is not known is shown in a plain colour told by
// its name.
void materialColour(const std::string& material, uint32_t carSeed, float c[4]) {
    std::string l = lowerAscii(material);
    auto has = [&](const char* k) { return l.find(k) != std::string::npos; };
    auto set = [&](float r, float g, float b, float a = 1) { c[0] = r; c[1] = g; c[2] = b; c[3] = a; };
    static const float kPaint[8][3] = { { .75f, .06f, .05f }, { .05f, .20f, .60f }, { .90f, .55f, .05f }, { .85f, .85f, .87f },
                                        { .10f, .45f, .18f }, { .85f, .30f, .04f }, { .30f, .10f, .45f }, { .45f, .47f, .50f } };
    if (l.compare(0, 8, "carpaint") == 0 && has("black")) set(.04f, .04f, .045f);
    else if (l.compare(0, 8, "carpaint") == 0 && has("white")) set(.85f, .85f, .85f);
    else if (l.compare(0, 8, "carpaint") == 0 && has("carbon")) set(.10f, .10f, .11f);
    else if (l.compare(0, 8, "carpaint") == 0 && has("_red")) set(.72f, .05f, .05f);
    else if (l.compare(0, 8, "carpaint") == 0 && has("_blue")) set(.05f, .18f, .62f);
    else if (l.compare(0, 8, "carpaint") == 0 && has("gold")) set(.72f, .55f, .20f);
    else if (l.compare(0, 8, "carpaint") == 0 && (has("silver") || has("grey") || has("gray"))) set(.55f, .56f, .58f);
    else if (l.compare(0, 8, "carpaint") == 0 || l.compare(0, 9, "custom_3d") == 0) {
        int64_t o = paintOverride();
        if (o >= 0) set(((o >> 16) & 255) / 255.0f, ((o >> 8) & 255) / 255.0f, (o & 255) / 255.0f);
        else { const float* p = kPaint[(carSeed ^ (carSeed >> 9) ^ (carSeed >> 17)) & 7]; set(p[0], p[1], p[2]); }
    }
    else if (has("glass") || has("window")) set(.20f, .26f, .30f, .38f);
    else if (has("thirdlight") || has("emissive_id_rear") || has("rear_light")) set(.65f, .05f, .05f);
    else if (has("grid")) set(.05f, .05f, .055f);
    else if (has("tiled")) set(.12f, .12f, .13f);
    else if (has("licen")) set(.08f, .08f, .09f);
    else if (has("tire") || has("tyre") || has("rubber")) set(.07f, .07f, .075f);
    else if (has("underside") || has("undercarriage") || has("carbon") || has("black")) set(.13f, .13f, .14f);
    else if (has("caliper")) set(.60f, .10f, .08f);
    else if (has("rims") || has("chrome") || has("alumin") || has("metal")) set(.62f, .63f, .65f);
    else set(.55f, .56f, .58f);
}

// The normals are two bytes each, about half a degree off - enough to show
// as faint ripples on a car's wide, smooth panels. Each is moved towards the
// normal its own faces make (over the vertices that share its place and its
// stored normal), by no more than that half degree, so the model's hard edges
// and its weighting stay as they are.
void refineNormals(const std::vector<float>& pos, std::vector<float>& nrm, const std::vector<uint32_t>& tri) {
    size_t n = pos.size() / 3;
    struct Key {
        float v[6];
        bool operator==(const Key& o) const { return memcmp(v, o.v, sizeof(v)) == 0; }
    };
    struct Hash {
        size_t operator()(const Key& k) const {
            uint32_t u[6];
            memcpy(u, k.v, sizeof(u));
            uint64_t h = 1469598103934665603ull;
            for (uint32_t a : u) h = (h ^ a) * 1099511628211ull;
            return (size_t)(h ^ (h >> 29));
        }
    };
    std::unordered_map<Key, uint32_t, Hash> ids;
    ids.reserve(n);
    std::vector<uint32_t> id(n);
    for (size_t i = 0; i < n; ++i) {
        Key k;
        for (int c = 0; c < 3; ++c) { k.v[c] = pos[i * 3 + c] + 0.0f; k.v[3 + c] = nrm[i * 3 + c] + 0.0f; }
        id[i] = ids.emplace(k, (uint32_t)ids.size()).first->second;
    }
    std::vector<double> sum(ids.size() * 3, 0.0);
    for (size_t t = 0; t + 2 < tri.size(); t += 3) {
        const float* P[3] = { &pos[(size_t)tri[t] * 3], &pos[(size_t)tri[t + 1] * 3], &pos[(size_t)tri[t + 2] * 3] };
        double e[3][3], len[3];
        for (int k = 0; k < 3; ++k) {
            len[k] = 0;
            for (int c = 0; c < 3; ++c) { e[k][c] = (double)P[(k + 1) % 3][c] - P[k][c]; len[k] += e[k][c] * e[k][c]; }
            len[k] = std::sqrt(len[k]);
        }
        // edge 0 x edge 1: the face's normal
        double f[3] = { e[0][1] * e[1][2] - e[0][2] * e[1][1], e[0][2] * e[1][0] - e[0][0] * e[1][2],
                        e[0][0] * e[1][1] - e[0][1] * e[1][0] };
        double fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        if (fl < 1e-14 || len[0] < 1e-9 || len[1] < 1e-9 || len[2] < 1e-9) continue;
        for (int k = 0; k < 3; ++k) {
            int pr = (k + 2) % 3;
            double cs = 0;
            for (int c = 0; c < 3; ++c) cs -= e[k][c] * e[pr][c];
            double ang = std::acos(std::max(-1.0, std::min(1.0, cs / (len[k] * len[pr]))));
            for (int c = 0; c < 3; ++c) sum[(size_t)id[tri[t + k]] * 3 + c] += f[c] / fl * ang;
        }
    }
    const double most = 0.0085;      // radians: half a step of the stored normal
    for (size_t i = 0; i < n; ++i) {
        const double* s = &sum[(size_t)id[i] * 3];
        double l = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        if (l < 1e-9) continue;
        float* a = &nrm[i * 3];
        double g[3] = { s[0] / l, s[1] / l, s[2] / l };
        double dot = a[0] * g[0] + a[1] * g[1] + a[2] * g[2];
        if (dot < 0.5) continue;     // not a normal its faces speak for
        double ang = std::acos(std::min(1.0, dot));
        double k = ang <= most ? 1.0 : most / ang;
        double r[3], rl = 0;
        for (int c = 0; c < 3; ++c) { r[c] = a[c] + (g[c] - a[c]) * k; rl += r[c] * r[c]; }
        rl = std::sqrt(rl);
        for (int c = 0; c < 3; ++c) a[c] = (float)(r[c] / rl);
    }
}

// Each vertex moved by its bones, weighted: streams 19 (four bone numbers) and
// 20 (four weights / 255). Nothing is done when the bones rest where they were
// bound, or when what they carry would be flung out of the model - an
// animated prop whose bones wait somewhere else until they play.
void poseSkin(const std::vector<M4>& skin, const std::vector<Bytes>& bufs, const Sub& s, std::vector<float>& pos,
              std::vector<float>& nrm) {
    const Attr &ai = s.attr[19], &aw = s.attr[20];
    if (skin.empty() || !ai.have || !aw.have || ai.constant || aw.constant) return;
    const Bytes &bi = bufs[19], &bw = bufs[20];
    if ((size_t)ai.off + (size_t)s.verts * 4 > bi.size() || (size_t)aw.off + (size_t)s.verts * 4 > bw.size()) return;
    bool moves = false;
    for (const M4& m : skin)
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r) if (std::fabs(m.m[c * 4 + r] - (c == r ? 1.0f : 0.0f)) > 0.002f) moves = true;
    if (!moves) return;
    std::vector<float> p2 = pos, n2 = nrm;
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (size_t i = 0; i < pos.size(); ++i) { lo[i % 3] = std::min(lo[i % 3], pos[i]); hi[i % 3] = std::max(hi[i % 3], pos[i]); }
    float size = std::max(hi[0] - lo[0], std::max(hi[1] - lo[1], hi[2] - lo[2]));
    for (uint32_t v = 0; v < s.verts; ++v) {
        float o[3] = { 0, 0, 0 }, on[3] = { 0, 0, 0 }, sum = 0;
        for (int k = 0; k < 4; ++k) {
            float w = bw[aw.off + (size_t)v * 4 + k] / 255.0f;
            uint8_t b = bi[ai.off + (size_t)v * 4 + k];
            if (w <= 0 || b >= skin.size()) continue;
            const M4& m = skin[b];
            const float* a = &pos[(size_t)v * 3];
            for (int i = 0; i < 3; ++i) o[i] += w * (m.m[i] * a[0] + m.m[4 + i] * a[1] + m.m[8 + i] * a[2] + m.m[12 + i]);
            if (!nrm.empty()) {
                const float* a2 = &nrm[(size_t)v * 3];
                for (int i = 0; i < 3; ++i) on[i] += w * (m.m[i] * a2[0] + m.m[4 + i] * a2[1] + m.m[8 + i] * a2[2]);
            }
            sum += w;
        }
        if (sum < 1e-4f) continue;
        for (int i = 0; i < 3; ++i) {
            p2[(size_t)v * 3 + i] = o[i] / sum;
            if (std::fabs(o[i] / sum - pos[(size_t)v * 3 + i]) > size * 2 + 2) return;
        }
        if (!nrm.empty()) {
            float l = std::sqrt(on[0] * on[0] + on[1] * on[1] + on[2] * on[2]);
            if (l > 1e-6f) for (int i = 0; i < 3; ++i) n2[(size_t)v * 3 + i] = on[i] / l;
        }
    }
    pos.swap(p2);
    nrm.swap(n2);
}

const char* const kLens = "_lens";

// The covers of the lights are made of the windows' glass, and clear. Only the
// windows are tinted: the pieces of glass that reach up towards the roof. The
// rest becomes a part and a material of its own. Returns the materials split.
std::vector<std::string> splitLenses(Model& m) {
    std::vector<std::string> split;
    auto tinted = [](const Mesh& me) { return me.texture.compare(0, 7, "#clear:") == 0; };
    float top = 0;
    for (const Mesh& me : m.meshes) if (tinted(me)) top = std::max(top, me.bboxMax[1]);
    if (top <= 0) return split;
    const float window = std::max(top * 0.8f, 0.88f);
    std::vector<Mesh> more;
    for (Mesh& me : m.meshes) {
        if (!tinted(me)) continue;
        // pieces: the vertices at one place count as one
        size_t n = me.positions.size() / 3;
        std::map<std::array<float, 3>, uint32_t> at;
        std::vector<uint32_t> up(n), id(n);
        for (size_t i = 0; i < n; ++i) {
            up[i] = (uint32_t)i;
            id[i] = at.emplace(std::array<float, 3>{ me.positions[i * 3] + 0.0f, me.positions[i * 3 + 1] + 0.0f,
                                                     me.positions[i * 3 + 2] + 0.0f }, (uint32_t)i).first->second;
        }
        auto find = [&](uint32_t a) {
            while (up[a] != a) { up[a] = up[up[a]]; a = up[a]; }
            return a;
        };
        for (size_t t = 0; t + 2 < me.indices.size(); t += 3) {
            uint32_t a = find(id[me.indices[t]]);
            up[find(id[me.indices[t + 1]])] = a;
            up[find(id[me.indices[t + 2]])] = a;
        }
        std::map<uint32_t, float> high;
        for (uint32_t i : me.indices) {
            float& h = high.emplace(find(id[i]), -1e30f).first->second;
            h = std::max(h, me.positions[(size_t)i * 3 + 1]);
        }
        std::vector<uint32_t> keep, lens;
        for (size_t t = 0; t + 2 < me.indices.size(); t += 3) {
            std::vector<uint32_t>& to = high[find(id[me.indices[t]])] >= window ? keep : lens;
            to.insert(to.end(), me.indices.begin() + t, me.indices.begin() + t + 3);
        }
        if (lens.empty()) continue;
        if (std::find(split.begin(), split.end(), me.material) == split.end()) split.push_back(me.material);
        // the lens part on its own vertices (the window keeps the rest)
        auto take = [](const Mesh& from, const std::vector<uint32_t>& tri) {
            Mesh o = from;
            o.positions.clear(); o.normals.clear(); o.uvs.clear(); o.uvs2.clear(); o.uvs3.clear(); o.colors.clear(); o.indices.clear();
            std::map<uint32_t, uint32_t> now;
            auto copy = [](const std::vector<float>& a, std::vector<float>& b, uint32_t i, size_t k) {
                if (a.size() >= ((size_t)i + 1) * k) b.insert(b.end(), a.begin() + (size_t)i * k, a.begin() + ((size_t)i + 1) * k);
            };
            for (uint32_t i : tri) {
                auto r = now.emplace(i, (uint32_t)now.size());
                if (r.second) {
                    copy(from.positions, o.positions, i, 3);
                    copy(from.normals, o.normals, i, 3);
                    copy(from.uvs, o.uvs, i, 2);
                    copy(from.uvs2, o.uvs2, i, 2);
                    copy(from.uvs3, o.uvs3, i, 2);
                    copy(from.colors, o.colors, i, 4);
                }
                o.indices.push_back(r.first->second);
            }
            for (int k = 0; k < 3; ++k) { o.bboxMin[k] = 1e30f; o.bboxMax[k] = -1e30f; }
            for (size_t i = 0; i < o.positions.size(); ++i) {
                o.bboxMin[i % 3] = std::min(o.bboxMin[i % 3], o.positions[i]);
                o.bboxMax[i % 3] = std::max(o.bboxMax[i % 3], o.positions[i]);
            }
            return o;
        };
        Mesh l = take(me, lens);
        l.texture = textureRefPath(me.texture);
        l.material += kLens;
        l.name += kLens;
        if (keep.empty()) me = std::move(l);
        else {
            me = take(me, keep);
            more.push_back(std::move(l));
        }
    }
    for (Mesh& l : more) m.meshes.push_back(std::move(l));
    return split;
}

} // namespace

// a car's own colour pictures among the files opened
static std::vector<std::string> a9CarPictures(const std::string& car, const AssetSource& src) {
    std::vector<std::string> out;
    if (!src.find || car.empty()) return out;
    for (const A9Texture& t : kA9Textures) {
        if (car != kA9Owners[t.owner]) continue;
        std::string w = t.what;
        if (w.compare(0, 3, "far") == 0 || w == "glass" || w == "paint_mask" || w == "rim_mask" || w == "details_mask" || w.find("normal") != std::string::npos) continue;
        std::string leaf = a9TextureStem(t.hash) + ".jtex", f = src.find(leaf);
        if (baseName(f) == leaf) out.push_back(f);
    }
    return out;
}

std::vector<std::string> modelPictures(const std::string& path, const Model& m, const AssetSource& src) {
    std::vector<std::string> out;
    auto add = [&](const std::string& p) { if (!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p); };
    A9Car c{};
    if (isJetModelPath(path) && a9CarOf(hashOfPath(path), c)) for (const std::string& p : a9CarPictures(c.name, src)) add(p);
    for (const Mesh& me : m.meshes) {
        std::string p = textureRefPath(me.texture);
        if (!p.empty() && src.find) { std::string f = src.find(p); add(f.empty() ? p : f); }
    }
    // the pictures beside the model
    if (src.list) {
        std::string dir = path.substr(0, path.size() - baseName(path).size());
        if (!dir.empty()) dir.pop_back();
        for (const std::string& p : src.list(dir)) if (isTexturePath(p) && out.size() < 200) add(p);
    }
    return out;
}

static std::map<uint64_t, int> g_livery;
static int g_liveryAll = 0;
int liveryOf(const std::string& path) {
    auto it = g_livery.find(hashOfPath(path));
    return it != g_livery.end() ? it->second : g_liveryAll;
}

Model loadJetModel(const std::string& path, const Bytes& data, const AssetSource& src,
                   std::vector<std::string>* report) {
    Model m;
    A9Car own{};
    const A9Car* car = a9CarOf(hashOfPath(path), own) ? &own : nullptr;
    // a version of a car with no pictures of its own (Porsche_Taycan_Special):
    // the pictures of the car whose name it shares the most of
    if (car && !car->details && !car->mask && *car->name) {
        std::string me = car->name;
        const A9Car* best = nullptr;
        size_t bestLen = 0;
        for (const A9Car& o : kA9Cars) {
            if (o.car == own.car || !o.details || !*o.name) continue;
            size_t k = 0;
            while (o.name[k] && k < me.size() && o.name[k] == me[k]) ++k;
            if (k > bestLen) { bestLen = k; best = &o; }
        }
        // at least the make and the model ("Porsche_Taycan_")
        if (best && std::count(me.begin(), me.begin() + bestLen, '_') >= 2) car = best;
    }
    // a texture by its hash, as the path the tree shows ("" when not in the files opened)
    std::map<uint64_t, std::string> found;
    auto texture = [&](uint64_t hash) -> std::string {
        if (!hash || !src.find) return std::string();
        auto it = found.find(hash);
        if (it != found.end()) return it->second;
        std::string f;
        if (a9Texture(hash)) {
            std::string leaf = a9TextureStem(hash) + ".jtex";
            f = src.find(leaf);
            // find() falls back on other spellings: only the very file will do
            if (baseName(f) != leaf) f.clear();
        } else if (src.list) {
            std::string end = "(" + hex16(hash) + ").jtex";
            for (const char* folder : { "tex.pack/tracks", "tex.pack/cars/_other" })
                for (const std::string& p : src.list(folder))
                    if (p.size() > end.size() && p.compare(p.size() - end.size(), end.size(), end) == 0) f = p;
        }
        return found[hash] = f;
    };
    // the livery chosen for this car
    const A9Livery* livery = nullptr;
    std::vector<A9Livery> liveries;
    if (car) {
        // (a version without pictures of its own has no liveries but the ones under its own number)
        liveries = a9LiveriesOf(hashOfPath(path));
        if (liveries.empty()) liveries = a9LiveriesOf(car->car);
        int want = liveryOf(path);
        if (want > 0 && want <= (int)liveries.size()) livery = &liveries[want - 1];
    }
    bool secondUv = false;      // the material last dressed takes its second uv set
    bool plain = false;         // the paint alone, without a design of the car's own
    // cars whose own look is a design on the body, on its second uv set (the
    // Tekken Lancer's King; Lili's is the Peugeot Onyx's): car, picture. A
    // paint colour chosen by the user goes before it.
    static const struct { uint64_t car, sheet; } kOwnDesign[] = { { 0x4C6B103D96610420ull, 0xBC35B228A8EDF359ull } };
    // the picture of a material ("" none), and its colour when it has one
    auto dress = [&](const std::string& material, float c[4], std::string& normal) -> std::string {
        std::string l = lowerAscii(material), t;
        secondUv = false;
        if (car && !livery && !plain && paintOverride() < 0 && l.compare(0, 8, "carpaint") == 0 && l.find("carbon") == std::string::npos)
            for (const auto& od : kOwnDesign)
                if (od.car == hashOfPath(path) && !(t = texture(od.sheet)).empty()) {
                    c[0] = c[1] = c[2] = c[3] = 1;
                    secondUv = true;
                    return "#solid:000000:" + t;
                }
        if (car) {
            auto is = [&](const char* k) { return l.compare(0, strlen(k), k) == 0; };
            std::string paint = hexRgb(c);
            auto white = [&] { c[0] = c[1] = c[2] = c[3] = 1; };
            auto has = [&](const char* k) { return l.find(k) != std::string::npos; };
            for (const A9Atlas& a : kA9Atlases)
                if (a.car == car->car) {
                    // traffic and security: one picture for (nearly) everything
                    if (has("glass") || has("licen") || has("tire") || has("driver") || has("policelight")) return t;
                    if (!(t = texture(livery ? livery->texture : is("carpaint") ? a.body : a.rest)).empty()) {
                        t = "#solid:000000:" + t;
                        white();
                    }
                    return t;
                }
            for (const A9Sheet& s : kA9Sheets)
                if (s.car == car->car && l == s.material) {
                    if ((t = texture(s.sheet)).empty()) return t;
                    float p[4] = { 1, 1, 1, 1 };
                    materialColour("carpaint", crc32Of(data.data() + 0x2F, 4) >> 3, p);
                    // 2: a caliper, the grey picture in the calipers' red
                    t = (s.body == 1 ? "#cmask:" + hexRgb(p) + ":" : s.body == 2 ? std::string("#shade:C02020:")
                                                                   : std::string("#solid:000000:")) + t;
                    white();
                    if (l == "rims") c[0] = c[1] = c[2] = .74f;
                    normal = texture(s.normal);
                    return t;
                }
            if (livery && (l == "carpaint" || is("carpaint_custom") || is("custom_3d")) &&
                !(t = texture(livery->texture)).empty()) {
                t = "#solid:000000:" + t;
                white();
                secondUv = livery->uv == 1;
                return t;
            }
            if (livery && livery->far && (l == "lod" || is("lod_custom") || is("lod_rims")) && !(t = texture(livery->far)).empty()) {
                t = "#solid:000000:" + t;
                white();
                return t;
            }
            if (has("carbon") && !is("carpaint_carbon")) {
                if (!(t = texture(kCarbon)).empty()) { t = "#shade:3A3A3D:" + t; white(); }
            } else if (has("grid")) {
                if (!(t = texture(kGrille)).empty()) { t = "#shade:2C2C2E:" + t; white(); }
            } else if (is("carpaint") && l.find("glass") == std::string::npos) {
                if (!(t = texture(car->mask)).empty()) { t = "#maskb:" + paint + ":" + t; white(); }
            } else if (is("details") || is("rims") || is("emissive_id") || is("interior") || is("chassis") || is("engine") || is("roof") ||
                       l == "underside_texture") {
                if (!(t = texture(car->details)).empty()) {
                    white();
                    // the rims are drawn white, for the game to colour: silver
                    if (is("rims")) c[0] = c[1] = c[2] = .74f;
                    t = "#solid:000000:" + t;
                    normal = texture(car->normal);
                }
            } else if (is("glass")) {
                t = texture(car->glass);
                if (!t.empty()) { t = "#clear:C8E1F0:" + t; c[0] = c[1] = c[2] = .30f; c[3] = .8f; }
            } else if (is("tires") || is("tire") || is("tyre")) {
                uint64_t tyre = tyreOverride();
                if (!tyre)
                    for (const A9CarTyre& y : kA9CarTyres) if (y.car == car->car) tyre = y.tyre;
                if (!tyre) tyre = kTyreTexture;
                if (!(t = texture(tyre)).empty()) {
                    t = "#solid:000000:" + t;
                    white();
                    for (const A9Tyre& y : kA9Tyres) if (y.hash == tyre) normal = texture(y.normal);
                }
            } else if (is("lod") && !has("custom") && !has("glass") && !has("carpaint")) {
                float p[4] = { 1, 1, 1, 1 };
                materialColour("carpaint", crc32Of(data.data() + 0x2F, 4) >> 3, p);
                if (!(t = texture(car->far)).empty()) { t = "#farpt:" + hexRgb(p) + ":" + t; white(); }
            }
            return t;
        }
        for (const A9Material& k : kA9Materials)
            if (material == k.name) {
                t = texture(k.texture);
                if (!t.empty()) c[0] = c[1] = c[2] = c[3] = 1;
                break;
            }
        return t;
    };
    const uint8_t* d = data.data();
    size_t n = data.size();
    if (!isJetModel(d, n)) { m.warnings.push_back("not a jmodel"); return m; }
    // five lists: u32 offset, u16 count - nodes, materials, streams, meshes, skinned meshes
    uint32_t off[5];
    uint16_t cnt[5];
    for (int i = 0; i < 5; ++i) { off[i] = rd32(d + 0x11 + 6 * i); cnt[i] = rd16(d + 0x15 + 6 * i); }
    for (int i = 0; i < 5; ++i)
        if (cnt[i] && off[i] >= n) { m.warnings.push_back("a list runs past the end of the file"); return m; }

    std::vector<Node> nodes;
    size_t p = off[0];
    for (uint16_t i = 0; i < cnt[0]; ++i) {
        Node nd;
        uint16_t extra = 0;
        size_t q = p;
        bool ok = readNode(d, n, q, i, nd, extra);
        // a few nodes carry values of their own: on to the next one
        for (size_t skip = 1; !ok && i && skip < 1024 && p + skip < n; ++skip) {
            q = p + skip;
            ok = readNode(d, n, q, i, nd, extra) && !nd.name.empty();
        }
        if (!ok) { m.warnings.push_back("the node list is not one G Tool can follow"); return m; }
        nodes.push_back(nd);
        p = q;
    }
    std::vector<M4> world(nodes.size(), ident());
    for (size_t i = 0; i < nodes.size(); ++i)      // parents come first
        world[i] = nodes[i].parent >= 0 && nodes[i].parent < (int)i ? mul(world[nodes[i].parent], trs(nodes[i])) : trs(nodes[i]);

    // the tree, for the animations (the tool's axes: x, z, -y)
    for (const Node& x : nodes) {
        AnimNode an;
        an.name = x.name;
        an.parent = x.parent;
        memcpy(an.t, x.t, sizeof(an.t)); memcpy(an.q, x.q, sizeof(an.q)); memcpy(an.s, x.s, sizeof(an.s));
        m.nodes.push_back(an);
    }
    const float turn[16] = { 1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1 };
    memcpy(m.nodeRoot, turn, sizeof(turn));

    std::vector<std::string> mats;
    p = off[1];
    for (uint16_t i = 0; i < cnt[1]; ++i) {
        std::string s;
        if (!readName(d, n, p, s) || p + 53 > n) break;
        p += 53;
        mats.push_back(s);
    }

    // the streams: u8 what, u8 codec (2 zstd), u32 packed, u32 plain, data
    std::vector<Bytes> bufs(256);
    p = off[2];
    for (uint16_t i = 0; i < cnt[2]; ++i) {
        if (p + 10 > n) { m.warnings.push_back("the vertex data run past the end"); return m; }
        uint8_t what = d[p], codec = d[p + 1];
        uint32_t packed = rd32(d + p + 2), plain = rd32(d + p + 6);
        p += 10;
        if (packed > n - p || plain > (512u << 20)) { m.warnings.push_back("the vertex data run past the end"); return m; }
        if (plain) {
            if (codec == 0) bufs[what].assign(d + p, d + p + packed);
            else if (codec == 2) {
                if (!zstdDecompress(d + p, packed, plain, bufs[what])) {
                    m.warnings.push_back("vertex data that did not unpack (zstd)");
                    return m;
                }
            } else {
                m.warnings.push_back("vertex data packed in a way G Tool does not know (" + std::to_string(codec) + ")");
                return m;
            }
        }
        p += packed;
    }

    struct Part { uint16_t node; uint32_t lod; bool skinned; Sub sub; std::vector<M4> skin; };
    std::vector<Part> parts;
    for (int list = 3; list <= 4; ++list) {
        p = off[list];
        bool good = true;
        for (uint16_t i = 0; i < cnt[list] && good; ++i) {
            if (p + 33 > n) { good = false; break; }
            uint16_t node = rd16(d + p);
            uint32_t lod = rd32(d + p + 2);
            uint16_t subs = rd16(d + p + 31);
            p += 33;
            for (uint16_t k = 0; k < subs; ++k) {
                Part pt;
                pt.node = node; pt.lod = lod; pt.skinned = list == 4;
                std::string why;
                if (!readSub(d, n, p, pt.sub, why)) {
                    if (!why.empty()) m.warnings.push_back(why);
                    good = false;
                    break;
                }
                if (list == 4) {        // its bones: u8 count, then a stream
                    if (p + 10 > n || rd32(d + p + 2) > n - p - 10) { good = false; break; }
                    // 90 bytes a bone: its box, the inverse of its place when
                    // the part was bound (columns), u16 node
                    size_t bones = d[p], packed = rd32(d + p + 2), plain = rd32(d + p + 6);
                    Bytes un;
                    if (plain == bones * 90 && packed <= n - p - 10 &&
                        (d[p + 1] == 2 ? zstdDecompress(d + p + 10, packed, plain, un)
                                       : (un.assign(d + p + 10, d + p + 10 + packed), un.size() == plain)))
                        for (size_t b = 0; b < bones; ++b) {
                            const uint8_t* q = un.data() + b * 90;
                            M4 inv;
                            for (int z = 0; z < 16; ++z) inv.m[z] = rdf(q + 24 + 4 * z);
                            uint16_t nd = rd16(q + 88);
                            // a bone bound at another scale than it rests at
                            // (the Jesko's wing) still carries its part full size
                            if (nd < world.size())
                                for (int row = 0; row < 3; ++row) {
                                    const float* wc = &world[nd].m[row * 4];
                                    float sw = std::sqrt(wc[0] * wc[0] + wc[1] * wc[1] + wc[2] * wc[2]);
                                    float sr = std::sqrt(inv.m[row] * inv.m[row] + inv.m[4 + row] * inv.m[4 + row] +
                                                         inv.m[8 + row] * inv.m[8 + row]);
                                    float k = sw * sr;
                                    if (k > 1e-4f && std::fabs(k - 1) > 1e-3f)
                                        for (int col = 0; col < 4; ++col) inv.m[col * 4 + row] /= k;
                                }
                            pt.skin.push_back(nd < world.size() ? mul(world[nd], inv) : ident());
                        }
                    p += 10 + packed;
                }
                parts.push_back(std::move(pt));
            }
        }
        if (!good) m.warnings.push_back("some of the model's parts could not be read");
    }

    // LOD levels: bit 1 is the best. A level that shows the same parts as the
    // one before it is not a level of its own.
    std::vector<int> levels;
    std::vector<bool> before;
    for (int bit = 1; bit <= 8; ++bit) {
        std::vector<bool> in(parts.size());
        bool any = false;
        for (size_t i = 0; i < parts.size(); ++i) if ((parts[i].lod >> bit) & 1) { in[i] = true; any = true; }
        if (!any || in == before) continue;
        levels.push_back(bit);
        before = in;
    }
    if (levels.empty()) levels.push_back(1);

    uint32_t seed = crc32Of(d + 0x2F, 4) >> 3;
    std::vector<uint8_t> hasMesh(nodes.size(), 0);
    size_t badParts = 0;
    for (const Part& pt : parts) {
        const Sub& s = pt.sub;
        if (pt.node < hasMesh.size()) hasMesh[pt.node] = 1;
        std::vector<float> pos, nrm, uv, uv2, uv3, col;
        std::vector<uint32_t> tri;
        if (!s.verts || s.verts > 20000000u || !s.attr[0].have || !readPositions(bufs[0], s.attr[0], s.verts, pos) ||
            !readStrips(bufs[21], s, tri)) {
            ++badParts;
            continue;
        }
        if (s.attr[1].have) readNormals(bufs[1], s.attr[1], s.verts, nrm);
        if (s.attr[11].have) readUv(bufs[11], s.attr[11], s.verts, uv);
        if (s.attr[12].have) readUv(bufs[12], s.attr[12], s.verts, uv2);
        if (s.attr[13].have) readUv(bufs[13], s.attr[13], s.verts, uv3);    // a third set (the Tekken Lancer's livery)
        if (s.attr[10].have) readColour(bufs[10], s.attr[10], s.verts, col);
        // a skinned part is stored in the model's own space, as it was bound; its
        // bones may rest elsewhere (the Targa's roof arms, up when bound)
        M4 T = !pt.skinned && pt.node < world.size() ? world[pt.node] : ident();
        // the cars only: a track prop's bones wait for its animation, and what
        // they carry comes apart without it
        if (pt.skinned && car) poseSkin(pt.skin, bufs, s, pos, nrm);
        Mesh me;
        me.positions.resize(pos.size());
        me.normals.resize(nrm.size());
        for (uint32_t v = 0; v < s.verts; ++v) {
            const float* a = &pos[(size_t)v * 3];
            float w[3];
            for (int i = 0; i < 3; ++i) w[i] = T.m[i] * a[0] + T.m[4 + i] * a[1] + T.m[8 + i] * a[2] + T.m[12 + i];
            toTool(w, &me.positions[(size_t)v * 3]);
            if (!nrm.empty()) {
                const float* b = &nrm[(size_t)v * 3];
                for (int i = 0; i < 3; ++i) w[i] = T.m[i] * b[0] + T.m[4 + i] * b[1] + T.m[8 + i] * b[2];
                float L = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
                if (L > 1e-6f) for (float& c : w) c /= L;
                toTool(w, &me.normals[(size_t)v * 3]);
            }
        }
        // the triangles facing the way their normals say
        if (!me.normals.empty()) {
            size_t with = 0, against = 0, step = std::max<size_t>(1, tri.size() / 3 / 2000);
            for (size_t t = 0; t + 2 < tri.size(); t += 3 * step) {
                const float* A = &me.positions[(size_t)tri[t] * 3];
                const float* B = &me.positions[(size_t)tri[t + 1] * 3];
                const float* C = &me.positions[(size_t)tri[t + 2] * 3];
                float u[3], v[3];
                for (int i = 0; i < 3; ++i) { u[i] = B[i] - A[i]; v[i] = C[i] - A[i]; }
                float f[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
                float dot = 0;
                for (int k = 0; k < 3; ++k)
                    for (int i = 0; i < 3; ++i) dot += f[i] * me.normals[(size_t)tri[t + k] * 3 + i];
                ++(dot >= 0 ? with : against);
            }
            if (against > with) for (size_t t = 0; t + 2 < tri.size(); t += 3) std::swap(tri[t + 1], tri[t + 2]);
        }
        if (!me.normals.empty()) refineNormals(me.positions, me.normals, tri);
        me.indices = std::move(tri);
        if (!uv.empty()) {
            me.uvs = std::move(uv);
            for (size_t i = 1; i < me.uvs.size(); i += 2) me.uvs[i] = 1.0f - me.uvs[i];
        }
        if (!uv2.empty()) {
            me.uvs2 = std::move(uv2);
            for (size_t i = 1; i < me.uvs2.size(); i += 2) me.uvs2[i] = 1.0f - me.uvs2[i];
        }
        if (!uv3.empty()) {
            me.uvs3 = std::move(uv3);
            for (size_t i = 1; i < me.uvs3.size(); i += 2) me.uvs3[i] = 1.0f - me.uvs3[i];
        }
        if (!col.empty()) me.colors = std::move(col);
        std::string node = pt.node < nodes.size() ? nodes[pt.node].name : "mesh";
        me.part = node;
        if (!pt.skinned && pt.node < nodes.size()) me.node = pt.node;
        me.material = s.material < mats.size() ? mats[s.material] : std::string();
        materialColour(me.material, seed, me.color);
        std::string normalMap;
        me.texture = dress(me.material, me.color, normalMap);
        if (secondUv) {
            if (!me.uvs2.empty()) me.uvs.swap(me.uvs2);
            else {              // no second set: this part keeps the paint
                const A9Livery* keep = livery;
                livery = nullptr;
                plain = true;
                materialColour(me.material, seed, me.color);
                me.texture = dress(me.material, me.color, normalMap);
                livery = keep;
                plain = false;
                me.material += "_plain";
            }
        }
        for (int i = 0; i < 3; ++i) { me.bboxMin[i] = 1e30f; me.bboxMax[i] = -1e30f; }
        for (size_t i = 0; i < me.positions.size(); ++i) {
            me.bboxMin[i % 3] = std::min(me.bboxMin[i % 3], me.positions[i]);
            me.bboxMax[i % 3] = std::max(me.bboxMax[i % 3], me.positions[i]);
        }
        std::string low = lowerAscii(node + " " + me.material);
        // the spinning wheels' blur, the glow of hot brakes and the exhaust
        bool helper = low.find("_motion") != std::string::npos || lowerAscii(me.material).compare(0, 13, "emissive_mesh") == 0;
        bool placed = false;
        for (size_t k = 0; k < levels.size(); ++k) {
            bool in = ((pt.lod >> levels[k]) & 1) || (!(pt.lod & 0x1FE) && k == 0);
            if (!in) continue;
            if (helper && placed) continue;
            Mesh x = me;
            x.lod = helper ? std::string("HELPERS") : "LOD" + std::to_string(levels[k] - levels[0]);
            // the garage's body kits lie over the car's own panels: levels of their own
            size_t kit = low.find("custom_3d_");
            if (car && !helper && kit != std::string::npos && kit + 12 <= low.size()) x.lod += "_KIT_" + low.substr(kit + 10, 2);
            x.name = node + "_" + me.material + (!helper && levels[k] > levels[0] ? "_lod" + std::to_string(levels[k] - levels[0]) : "");
            m.meshes.push_back(std::move(x));
            placed = true;
        }
    }
    if (badParts) m.warnings.push_back(std::to_string(badParts) + " part(s) could not be read");
    std::vector<std::string> lensOf = splitLenses(m);
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (hasMesh[i] || nodes[i].parent < 0) continue;
        Hardpoint h;
        h.name = nodes[i].name;
        float g[3] = { world[i].m[12], world[i].m[13], world[i].m[14] };
        toTool(g, h.pos);
        for (int k = 0; k < 9; ++k) h.basis[k] = (k % 4 == 0) ? 1.0f : 0.0f;
        m.points.push_back(h);
    }
    for (const std::string& s : mats) {
        Material mt;
        mt.name = s;
        float c[4] = { 1, 1, 1, 1 };
        materialColour(s, seed, c);
        mt.diffuse = dress(s, c, mt.normal);
        memcpy(mt.color, c, sizeof(c));
        mt.hasColor = true;
        mt.alphaBlend = c[3] < 0.99f;
        m.materials.push_back(mt);
        if (std::find(lensOf.begin(), lensOf.end(), s) != lensOf.end()) {
            mt.name += kLens;
            mt.diffuse = textureRefPath(mt.diffuse);
            m.materials.push_back(mt);
        }
    }
    // what the rules above leave bare, and the seats (gt_pictures.cpp)
    if (car && src.read)
        autoPictures(m, a9CarPictures(car->name, src), [&](const std::string& p, Image& img) {
            Bytes raw;
            return src.read(p, raw) && decodeJetTexture(raw.data(), raw.size(), img, nullptr);
        }, report);
    m.valid = !m.meshes.empty();
    if (!m.valid && m.warnings.empty()) m.warnings.push_back("the model has no meshes");
    if (report && m.valid) {
        report->push_back(std::to_string(nodes.size()) + " nodes, " + std::to_string(mats.size()) + " materials, " +
                          std::to_string(levels.size()) + " LOD level(s)" + (!cnt[4] ? "" : car ? ", skinned parts posed by their bones" : ", skinned parts as they were bound"));
        size_t with = 0;
        for (const Mesh& me : m.meshes) if (!me.texture.empty()) ++with;
        if (car && *car->name) report->push_back(std::string("recognised as: ") + car->name);
        report->push_back(with ? std::to_string(with) + " of " + std::to_string(m.meshes.size()) + " part(s) have their texture"
                               : std::string("no texture known for these materials: plain colours"));
    }
    (void)path;
    return m;
}

// ---- the livery choice: one per car, 0 = its paint ----
void setLiveryForAll(int n) { g_liveryAll = n; }
void setLivery(const std::string& path, int n) { g_livery[hashOfPath(path)] = n; }
std::vector<std::string> liveryChoices(const std::string& path) {
    std::vector<std::string> v;
    uint64_t h = isJetModelPath(path) ? hashOfPath(path) : 0;
    if (h)
        for (const A9Livery& l : a9LiveriesOf(h))
            v.push_back("Livery " + std::to_string(v.size() + 1) + "  (" + hex16(l.texture) + ")");
    return v;
}

// ---- the tyre choice ----
static uint64_t g_tyre = 0;
void setTyreOverride(uint64_t hash) { g_tyre = hash; }
uint64_t tyreOverride() { return g_tyre; }
std::vector<std::pair<uint64_t, std::string>> tyreChoices() {
    std::vector<std::pair<uint64_t, std::string>> v;
    for (const A9Tyre& y : kA9Tyres) v.push_back({ y.hash, y.name });
    return v;
}
bool modelTakesTyres(const std::string& path) { return isJetModelPath(path) && [&] { A9Car c; return a9CarOf(hashOfPath(path), c); }(); }

// ================================================================ whole tracks

// The scenery of a city is modelled in place: the roads, the ground, most
// buildings and fences of mde.pack carry their world position. What the game
// repeats (trees, lamps, houses made once) is at 0 0 0, placed by a track
// database that is encrypted; G Tool leaves that alone, so those are missing.
static bool endsWith(const std::string& s, const char* e);
bool isJetTrackPath(const std::string& path) { return extensionOf(path) == "jtrack"; }

// what the codes stand for, where the pieces' names leave no doubt
static const char* cityName(const std::string& code) {
    static const struct { const char *code, *name; } names[] = {
        { "nyc", "New York" }, { "osk", "Osaka" }, { "sha", "Shanghai" }, { "mid", "US Midwest" }, { "bna", "Buenos Aires" },
        { "sfo", "San Francisco" }, { "rom", "Rome" }, { "tny", "Tuscany" }, { "par", "Paris" }, { "tro", "Tropics" }, { "cai", "Cairo" },
        { "nev", "Nevada" }, { "arc", "Arctic" }, { "cir", "Circuit" }, { "sco", "Scotland" }, { "him", "Himalayas" } };
    for (const auto& n : names) if (code == n.code) return n.name;
    return "";
}

// The pictures of the scenery's materials are named in an encrypted file, so
// the ground is told apart by plain colours after the materials' names.
static void sceneryColour(const std::string& material, const std::string& piece, float c[4]) {
    std::string m = lowerAscii(material), p = lowerAscii(piece);
    auto in = [](const std::string& s, const char* k) { return s.find(k) != std::string::npos; };
    auto set = [&](float r, float g, float b, float a = 1) { c[0] = r; c[1] = g; c[2] = b; c[3] = a; };
    static const struct { const char* key; float r, g, b, a; } kinds[] = {
        { "water", .10f, .33f, .42f, 1 }, { "ocean", .07f, .27f, .38f, 1 }, { "river", .10f, .33f, .42f, 1 }, { "waterfall", .55f, .70f, .75f, 1 },
        { "glass", .25f, .36f, .44f, 1 }, { "window", .25f, .34f, .42f, 1 },
        { "snow", .88f, .90f, .94f, 1 }, { "ice", .72f, .83f, .90f, 1 }, { "sand", .78f, .67f, .46f, 1 }, { "dirt", .45f, .34f, .23f, 1 },
        { "grass", .30f, .42f, .16f, 1 }, { "vegetation", .24f, .38f, .14f, 1 }, { "foliage", .24f, .38f, .14f, 1 }, { "hedge", .20f, .34f, .13f, 1 },
        { "bush", .24f, .38f, .14f, 1 }, { "tree", .22f, .36f, .14f, 1 }, { "ivy", .22f, .36f, .14f, 1 }, { "forest", .20f, .33f, .13f, 1 },
        { "wheat", .76f, .62f, .28f, 1 }, { "poppy", .66f, .16f, .12f, 1 }, { "leaves", .24f, .38f, .14f, 1 }, { "bark", .33f, .25f, .18f, 1 },
        { "asphalt", .17f, .17f, .18f, 1 }, { "sphalt", .17f, .17f, .18f, 1 }, { "roadchunk", .20f, .20f, .21f, 1 }, { "highway", .20f, .20f, .21f, 1 },
        { "marking", .85f, .84f, .78f, 1 }, { "decal", .30f, .30f, .30f, 1 }, { "sidewalk", .52f, .51f, .49f, 1 }, { "curb", .60f, .59f, .57f, 1 },
        { "brick", .55f, .31f, .23f, 1 }, { "rooftile", .62f, .33f, .22f, 1 }, { "roof", .50f, .31f, .25f, 1 }, { "wood", .45f, .32f, .20f, 1 },
        { "plank", .45f, .32f, .20f, 1 }, { "marble", .80f, .78f, .74f, 1 }, { "plaster", .78f, .70f, .58f, 1 }, { "facade", .70f, .64f, .55f, 1 },
        { "stone", .55f, .51f, .45f, 1 }, { "rock", .44f, .40f, .35f, 1 }, { "cliff", .44f, .40f, .35f, 1 }, { "concrete", .58f, .57f, .55f, 1 },
        { "barrier", .72f, .22f, .16f, 1 }, { "metal", .42f, .45f, .48f, 1 }, { "pipe", .42f, .45f, .48f, 1 }, { "light", .95f, .88f, .65f, 1 },
        { "glow", .95f, .88f, .65f, 1 }, { "neon", .90f, .45f, .80f, 1 }, { "gold", .80f, .62f, .25f, 1 }, { "road", .20f, .20f, .21f, 1 },
        { "terrain", .40f, .40f, .24f, 1 }, { "terrchunk", .40f, .40f, .24f, 1 }, { "building", .64f, .60f, .54f, 1 } };
    for (const std::string* s : { &m, &p })
        for (const auto& k : kinds)
            if (in(*s, k.key)) { set(k.r, k.g, k.b, k.a); return; }
    set(.60f, .58f, .55f);
}

Model loadJetTrack(const std::string& path, const AssetSource& src, std::vector<std::string>* report) {
    Model out;
    out.scene = true;
    size_t cut = path.find_last_of('/');
    std::string folder = cut == std::string::npos ? std::string() : path.substr(0, cut);
    if (!src.listDeep || !src.read) { out.warnings.push_back("the pieces of this track are in mde.pack: open the game's folder"); return out; }
    size_t pieces = 0, loose = 0;
    std::map<std::string, std::vector<float>> colours;
    for (const std::string& f : src.listDeep(folder)) {
        if (!isJetModelPath(f)) continue;
        Bytes raw;
        if (!src.read(f, raw)) continue;
        Model m = loadJetModel(f, raw, src, nullptr);
        if (!m.valid) continue;
        std::string piece = stripExtension(baseName(f));
        size_t par = piece.rfind(" (");
        if (par != std::string::npos) piece.resize(par);
        std::string l = lowerAscii(piece);
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (const Mesh& me : m.meshes)
            for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], me.bboxMin[k]); hi[k] = std::max(hi[k], me.bboxMax[k]); }
        bool ground = endsWith(l, "_road") || endsWith(l, "_ter");
        bool away = std::fabs(lo[0] + hi[0]) > 60 || std::fabs(lo[2] + hi[2]) > 60;
        if (!ground && !away) { ++loose; continue; }
        ++pieces;
        // what stands for something else at a distance, or is only for the light
        bool helper = l.find("shadow") != std::string::npos || l.find("_occl") != std::string::npos || l.find("blockview") != std::string::npos ||
                      l.find("collision") != std::string::npos || l.find("_gi_") != std::string::npos || l.find("cloudplane") != std::string::npos;
        for (Mesh& me : m.meshes) {
            if (me.lod != "LOD0") continue;
            if (helper) me.lod = "HELPERS";
            std::string mat = me.material;
            sceneryColour(mat, piece, me.color);
            me.part = piece;
            me.name = piece + "_" + mat;
            me.texture.clear();
            me.colors.clear();
            me.blend = 0;
            colours.emplace(mat, std::vector<float>(me.color, me.color + 4));
            out.meshes.push_back(std::move(me));
        }
    }
    for (const auto& kv : colours) {
        Material mt;
        mt.name = kv.first;
        for (int k = 0; k < 4; ++k) mt.color[k] = kv.second[k];
        mt.hasColor = true;
        out.materials.push_back(mt);
    }
    out.valid = !out.meshes.empty();
    if (!out.valid) out.warnings.push_back("no piece of this track carries its place");
    if (report && out.valid) {
        report->push_back("Whole track: " + std::to_string(pieces) + " pieces at their place (roads, ground, buildings, fences), " +
                          std::to_string(out.meshes.size()) + " mesh(es)");
        report->push_back(std::to_string(loose) + " more are placed by the game's encrypted track files (trees, lamps, repeated houses) and not shown");
        report->push_back("Plain colours by material: which picture a track's material takes is in an encrypted file too");
    }
    return out;
}

// ================================================================ collision

bool isJetCollisionPath(const std::string& path) { return extensionOf(path) == "jcol"; }

// \x89jclx: at 0x0C u8 meshes, boxes, spheres, cylinders, capsules, two more,
// materials; at 0x1C u32 packed, plain; a zstd frame. Inside: the materials
// (name, u32), the ground meshes (u32, u32 vertices, u32 triangles, f32 x 3
// each, triangles of three u16 (u32 past 65535 vertices) and a u16 material),
// the boxes (name, position, rotation x y z w, half size, u8), the spheres
// (name, position, rotation, radius, u8), the cylinders and capsules (name,
// position, rotation, radius, half height along Z, u8).
Model loadJetCollision(const std::string& path, const Bytes& data, std::vector<std::string>* report) {
    Model m;
    const uint8_t* b = data.data();
    size_t n = data.size();
    if (n < 0x2C || memcmp(b, "\x89jclx", 5) != 0) { m.warnings.push_back("not a jcol"); return m; }
    int meshes = b[0x0C], boxes = b[0x0D], spheres = b[0x0E], cylinders = b[0x0F], capsules = b[0x10], mats = b[0x13];
    if (b[0x11] || b[0x12]) m.warnings.push_back("a kind of shape G Tool does not know is left out");
    uint32_t packed = rd32(b + 0x1C), plain = rd32(b + 0x20);
    Bytes d;
    if (packed > n - 0x24 || !zstdDecompress(b + 0x24, packed, plain, d)) { m.warnings.push_back("the collision data did not unpack"); return m; }
    size_t p = 0;
    const uint8_t* q = d.data();
    size_t dn = d.size();
    std::vector<std::string> names;
    for (int i = 0; i < mats; ++i) {
        std::string s;
        if (!readName(q, dn, p, s) || p + 4 > dn) { m.warnings.push_back("the materials run past the end"); return m; }
        names.push_back(s);
        p += 4;
    }
    auto colourOf = [](const std::string& name, float c[4]) {
        std::string l = lowerAscii(name);
        auto has = [&](const char* k) { return l.find(k) != std::string::npos; };
        c[3] = 1;
        if (has("_air")) { c[0] = .55f; c[1] = .8f; c[2] = 1; c[3] = .2f; }            // invisible walls
        else if (has("chassis_")) { c[0] = .85f; c[1] = .3f; c[2] = .3f; }
        else if (has("water") || has("wet")) { c[0] = .25f; c[1] = .45f; c[2] = .75f; }
        else if (has("grass")) { c[0] = .35f; c[1] = .62f; c[2] = .28f; }
        else if (has("snow") || has("ice")) { c[0] = .85f; c[1] = .9f; c[2] = .95f; }
        else if (has("mud") || has("dirt") || has("sand")) { c[0] = .55f; c[1] = .42f; c[2] = .28f; }
        else if (has("gravel") || has("stone")) { c[0] = .6f; c[1] = .58f; c[2] = .55f; }
        else if (has("asphalt") || has("road")) { c[0] = .32f; c[1] = .33f; c[2] = .36f; }
        else if (has("sidewalk") || has("concrete")) { c[0] = .66f; c[1] = .64f; c[2] = .6f; }
        else if (has("carpet")) { c[0] = .5f; c[1] = .3f; c[2] = .45f; }
        else if (has("plastic")) { c[0] = .9f; c[1] = .75f; c[2] = .2f; }
        else if (has("wall")) { c[0] = .78f; c[1] = .48f; c[2] = .3f; }
        else if (has("metal")) { c[0] = .55f; c[1] = .62f; c[2] = .7f; }
        else if (has("wood")) { c[0] = .6f; c[1] = .45f; c[2] = .3f; }
        else { c[0] = .7f; c[1] = .7f; c[2] = .45f; }
        if (has("wall") && !has("_air")) { const float w[3] = { .85f, .45f, .25f }; for (int k = 0; k < 3; ++k) c[k] = c[k] * .55f + w[k] * .45f; }
    };
    auto add = [&](Mesh& me, const std::string& name, const std::string& mat) {
        if (me.indices.empty()) return;
        me.name = name;
        me.part = name;
        me.material = mat.empty() ? "collision" : mat;
        me.lod = "LOD0";
        colourOf(me.material, me.color);
        if (lowerAscii(name).compare(0, 5, "total") == 0) { me.color[3] = .15f; me.material = "collision_bounds"; }   // the box round all the others
        for (int k = 0; k < 3; ++k) { me.bboxMin[k] = 1e30f; me.bboxMax[k] = -1e30f; }
        for (size_t i = 0; i < me.positions.size(); ++i) {
            me.bboxMin[i % 3] = std::min(me.bboxMin[i % 3], me.positions[i]);
            me.bboxMax[i % 3] = std::max(me.bboxMax[i % 3], me.positions[i]);
        }
        m.meshes.push_back(std::move(me));
    };
    size_t tris = 0;
    for (int i = 0; i < meshes; ++i) {
        if (p + 12 > dn) { m.warnings.push_back("a ground mesh runs past the end"); return m; }
        uint32_t nv = rd32(q + p + 4), nt = rd32(q + p + 8);
        p += 12;
        size_t isz = nv < 65536 ? 2 : 4;
        if ((uint64_t)nv * 12 + (uint64_t)nt * (3 * isz + 2) > dn - p) { m.warnings.push_back("a ground mesh runs past the end"); return m; }
        const uint8_t* vq = q + p;
        const uint8_t* tq = vq + (size_t)nv * 12;
        // one part per material
        std::map<uint16_t, Mesh> by;
        std::map<uint16_t, std::vector<uint32_t>> remap;
        for (uint32_t t = 0; t < nt; ++t) {
            const uint8_t* r = tq + (size_t)t * (3 * isz + 2);
            uint32_t v[3];
            for (int k = 0; k < 3; ++k) v[k] = isz == 2 ? rd16(r + 2 * k) : rd32(r + 4 * k);
            uint16_t mt = rd16(r + 3 * isz) >> 8;            // the surface; the low byte: flags
            if (v[0] >= nv || v[1] >= nv || v[2] >= nv) continue;
            Mesh& me = by[mt];
            std::vector<uint32_t>& rm = remap[mt];
            if (rm.empty()) rm.assign(nv, 0xFFFFFFFFu);
            uint32_t o[3];
            for (int k = 0; k < 3; ++k) {
                if (rm[v[k]] == 0xFFFFFFFFu) {
                    rm[v[k]] = (uint32_t)(me.positions.size() / 3);
                    float g[3] = { rdf(vq + v[k] * 12), rdf(vq + v[k] * 12 + 4), rdf(vq + v[k] * 12 + 8) }, tl[3];
                    toTool(g, tl);
                    me.positions.insert(me.positions.end(), tl, tl + 3);
                }
                o[k] = rm[v[k]];
            }
            me.indices.insert(me.indices.end(), { o[0], o[2], o[1] });
            ++tris;
        }
        for (auto& kv : by) add(kv.second, "ground" + std::to_string(i), kv.first < names.size() ? names[kv.first] : "surface " + std::to_string(kv.first));
        p += (size_t)nv * 12 + (size_t)nt * (3 * isz + 2);
    }
    // a shape: its own corners, placed by its position and rotation
    auto place = [&](const float* pos, const float* rot, std::vector<float>& pts) {
        Node nd;
        for (int k = 0; k < 3; ++k) { nd.t[k] = pos[k]; nd.s[k] = 1; }
        for (int k = 0; k < 4; ++k) nd.q[k] = rot[k];
        M4 T = trs(nd);
        for (size_t i = 0; i + 2 < pts.size(); i += 3) {
            float a[3] = { pts[i], pts[i + 1], pts[i + 2] }, w[3];
            for (int k = 0; k < 3; ++k) w[k] = T.m[k] * a[0] + T.m[4 + k] * a[1] + T.m[8 + k] * a[2] + T.m[12 + k];
            toTool(w, &pts[i]);
        }
    };
    auto shapeName = [&](std::string& s) { return readName(q, dn, p, s); };
    std::string fallback = names.empty() ? std::string() : names[0];
    for (int i = 0; i < boxes; ++i) {
        std::string s;
        if (!shapeName(s) || p + 41 > dn) { m.warnings.push_back("a box runs past the end"); break; }
        float f[10];
        for (int k = 0; k < 10; ++k) f[k] = rdf(q + p + 4 * k);
        p += 41;
        Mesh me;
        for (int c = 0; c < 8; ++c)
            for (int k = 0; k < 3; ++k) me.positions.push_back(((c >> k) & 1 ? 1 : -1) * f[7 + k]);
        static const uint32_t faces[36] = { 0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5 };
        me.indices.assign(faces, faces + 36);
        place(f, f + 3, me.positions);
        add(me, s, fallback);
    }
    auto round = [&](int count, bool sphere, const char* what) {
        for (int i = 0; i < count; ++i) {
            std::string s;
            size_t need = sphere ? 33 : 37;
            if (!shapeName(s) || p + need > dn) { m.warnings.push_back(std::string("a ") + what + " runs past the end"); return; }
            float f[9];
            for (int k = 0; k < (sphere ? 8 : 9); ++k) f[k] = rdf(q + p + 4 * k);
            p += need;
            float r = f[7], h = sphere ? 0 : f[8];
            // rings round Z, the ends rounded (a cylinder's as well, near enough)
            const int seg = 16, rings = 8;
            Mesh me;
            for (int a = 0; a <= rings; ++a) {
                float th = 3.14159265f * a / rings;
                float z = -std::cos(th) * r + (a < rings / 2 ? -h : a > rings / 2 ? h : 0), rr = std::sin(th) * r;
                if (a == rings / 2 && h > 0) {
                    for (int side : { -1, 1 })
                        for (int k = 0; k < seg; ++k) {
                            float ph = 6.2831853f * k / seg;
                            me.positions.insert(me.positions.end(), { rr * std::cos(ph), rr * std::sin(ph), side * h });
                        }
                    continue;
                }
                for (int k = 0; k < seg; ++k) {
                    float ph = 6.2831853f * k / seg;
                    me.positions.insert(me.positions.end(), { rr * std::cos(ph), rr * std::sin(ph), z });
                }
            }
            uint32_t rowsN = (uint32_t)(me.positions.size() / 3 / seg);
            for (uint32_t a = 0; a + 1 < rowsN; ++a)
                for (uint32_t k = 0; k < (uint32_t)seg; ++k) {
                    uint32_t i0 = a * seg + k, i1 = a * seg + (k + 1) % seg, i2 = i0 + seg, i3 = i1 + seg;
                    me.indices.insert(me.indices.end(), { i0, i1, i2, i1, i3, i2 });
                }
            place(f, f + 3, me.positions);
            add(me, s, fallback);
        }
    };
    round(spheres, true, "sphere");
    round(cylinders, false, "cylinder");
    round(capsules, false, "capsule");
    m.valid = !m.meshes.empty();
    if (!m.valid && m.warnings.empty()) m.warnings.push_back("no collision shapes in it");
    if (report && m.valid) {
        report->push_back(std::to_string(names.size()) + " surface(s), " + std::to_string(meshes) + " ground mesh(es) (" +
                          std::to_string(tris) + " triangles), " + std::to_string(boxes) + " box(es), " +
                          std::to_string(spheres) + " sphere(s), " + std::to_string(cylinders + capsules) + " capsule(s)");
        report->push_back("each part is coloured by its surface (asphalt, grass, wall ...)");
    }
    (void)path;
    return m;
}

// ================================================================ sounds

bool msAdpcmToPcm(const Bytes& in, Bytes& out) {
    const uint8_t* d = in.data();
    size_t n = in.size();
    if (n < 44 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return false;
    const uint8_t* fmt = nullptr;
    const uint8_t* data = nullptr;
    size_t fmtLen = 0, dataLen = 0;
    uint32_t total = 0;
    for (size_t p = 12; p + 8 <= n;) {
        uint32_t len = rd32(d + p + 4);
        if (len > n - p - 8) len = (uint32_t)(n - p - 8);
        if (!memcmp(d + p, "fmt ", 4)) { fmt = d + p + 8; fmtLen = len; }
        else if (!memcmp(d + p, "data", 4)) { data = d + p + 8; dataLen = len; }
        else if (!memcmp(d + p, "fact", 4) && len >= 4) total = rd32(d + p + 8);
        p += 8 + len + (len & 1);
    }
    if (!fmt || !data || fmtLen < 20 || (rd16(fmt) != 2 && rd16(fmt) != 0x11)) return false;
    int ch = rd16(fmt + 2);
    uint32_t rate = rd32(fmt + 4);
    size_t block = rd16(fmt + 12);
    int perBlock = rd16(fmt + 18);
    auto writePcm = [&](std::vector<int16_t>& pcm) {
        if (total && pcm.size() > (size_t)total * ch) pcm.resize((size_t)total * ch);
        size_t bytes = pcm.size() * 2;
        out.assign(44, 0);
        auto put32 = [&](size_t o, uint32_t v) { memcpy(out.data() + o, &v, 4); };
        auto put16 = [&](size_t o, uint16_t v) { memcpy(out.data() + o, &v, 2); };
        memcpy(out.data(), "RIFF", 4); put32(4, (uint32_t)(36 + bytes)); memcpy(out.data() + 8, "WAVEfmt ", 8);
        put32(16, 16); put16(20, 1); put16(22, (uint16_t)ch); put32(24, rate); put32(28, rate * ch * 2); put16(32, (uint16_t)(ch * 2)); put16(34, 16);
        memcpy(out.data() + 36, "data", 4); put32(40, (uint32_t)bytes);
        out.insert(out.end(), (const uint8_t*)pcm.data(), (const uint8_t*)pcm.data() + bytes);
        return true;
    };
    // IMA ADPCM (0x11; Asphalt 5 and 6): per channel a u16 sample and a step
    // index, then 4 bytes per channel in turn, 8 samples each, low nibble first
    if (rd16(fmt) == 0x11) {
        static const int steps[89] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
            73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
            724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
            4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
            24623, 27086, 29794, 32767 };
        static const int moves[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
        if (ch < 1 || ch > 2 || block < 4u * ch + 4u * ch) return false;
        std::vector<int16_t> pcm;
        for (size_t at = 0; at + 4u * ch <= dataLen; at += block) {
            const uint8_t* b = data + at;
            size_t len = std::min(block, dataLen - at);
            int smp[2], idx[2];
            for (int c = 0; c < ch; ++c) {
                smp[c] = (int16_t)rd16(b + 4 * c);
                idx[c] = std::min(88, (int)b[4 * c + 2]);
            }
            size_t n = (len - 4u * ch) / (4u * ch) * 8 + 1;
            std::vector<int16_t> blk(n * ch);
            for (int c = 0; c < ch; ++c) blk[c] = (int16_t)smp[c];
            for (size_t g = 0; 4u * ch + (g + 1) * 4u * ch <= len; ++g)
                for (int c = 0; c < ch; ++c)
                    for (int k = 0; k < 8; ++k) {
                        uint8_t byte = b[4u * ch + g * 4u * ch + 4u * c + k / 2];
                        int nib = k & 1 ? byte >> 4 : byte & 15;
                        int st = steps[idx[c]], diff = st >> 3;
                        if (nib & 4) diff += st;
                        if (nib & 2) diff += st >> 1;
                        if (nib & 1) diff += st >> 2;
                        smp[c] = std::max(-32768, std::min(32767, nib & 8 ? smp[c] - diff : smp[c] + diff));
                        idx[c] = std::max(0, std::min(88, idx[c] + moves[nib]));
                        blk[(1 + g * 8 + k) * ch + c] = (int16_t)smp[c];
                    }
            if (perBlock > 0 && blk.size() > (size_t)perBlock * ch) blk.resize((size_t)perBlock * ch);
            pcm.insert(pcm.end(), blk.begin(), blk.end());
        }
        return writePcm(pcm);
    }
    if (ch < 1 || ch > 2 || block < 7u * ch || perBlock < 2) return false;
    int coefs = fmtLen >= 22 ? rd16(fmt + 20) : 0;
    std::vector<int> c1, c2;
    for (int i = 0; i < coefs && 22u + 4u * i + 4u <= fmtLen; ++i) {
        c1.push_back((int16_t)rd16(fmt + 22 + 4 * i));
        c2.push_back((int16_t)rd16(fmt + 24 + 4 * i));
    }
    if (c1.empty()) {
        static const int a1[7] = { 256, 512, 0, 192, 240, 460, 392 }, a2[7] = { 0, -256, 0, 64, 0, -208, -232 };
        c1.assign(a1, a1 + 7); c2.assign(a2, a2 + 7);
    }
    static const int adapt[16] = { 230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230 };
    std::vector<int16_t> pcm;
    for (size_t at = 0; at + 7u * ch <= dataLen; at += block) {
        const uint8_t* b = data + at;
        size_t len = std::min(block, dataLen - at);
        int pred[2], delta[2], s1[2], s2[2];
        for (int c = 0; c < ch; ++c) {
            pred[c] = std::min<int>(b[c], (int)c1.size() - 1);
            delta[c] = (int16_t)rd16(b + ch + 2 * c);
            s1[c] = (int16_t)rd16(b + 3 * ch + 2 * c);
            s2[c] = (int16_t)rd16(b + 5 * ch + 2 * c);
        }
        for (int c = 0; c < ch; ++c) pcm.push_back((int16_t)s2[c]);
        for (int c = 0; c < ch; ++c) pcm.push_back((int16_t)s1[c]);
        int made = 2;
        int c = 0;
        for (size_t i = 7u * ch; i < len && made < perBlock; ++i)
            for (int half = 0; half < 2; ++half) {
                int nib = half == 0 ? b[i] >> 4 : b[i] & 15;
                int sn = nib >= 8 ? nib - 16 : nib;
                int v = (s1[c] * c1[pred[c]] + s2[c] * c2[pred[c]]) / 256 + sn * delta[c];
                v = std::max(-32768, std::min(32767, v));
                pcm.push_back((int16_t)v);
                s2[c] = s1[c];
                s1[c] = v;
                delta[c] = std::max(16, adapt[nib] * delta[c] / 256);
                if (++c == ch) { c = 0; ++made; }
            }
    }
    return writePcm(pcm);
}

// ================================================================ the packs

// the name of a model's first node that says something (not the root, not a
// bone of a break-up), "" when there is none; `car`: it has wheels
static std::string jetModelLabel(const uint8_t* d, size_t n, bool& car) {
    car = false;
    if (!isJetModel(d, n)) return std::string();
    size_t p = rd32(d + 0x11);
    uint16_t count = rd16(d + 0x15);
    std::string label;
    for (uint16_t i = 0; i < count && p < n; ++i) {
        Node nd;
        uint16_t extra = 0;
        if (!readNode(d, n, p, i, nd, extra)) break;
        std::string l = lowerAscii(nd.name);
        if (l.find("bone_wheel") != std::string::npos || l.find("wheel_fl") != std::string::npos || l.find("wheelfl") != std::string::npos)
            car = true;
        if (i == 0 || l.compare(0, 4, "bone") == 0 || !label.empty()) continue;
        if (l == "scene" || l.find("dummy") != std::string::npos || l.find("trail_") != std::string::npos) continue;
        for (char c : nd.name)
            label += isalnum((unsigned char)c) || c == '_' || c == '-' ? c : '_';
    }
    return label;
}

static bool endsWith(const std::string& s, const char* e) {
    size_t n = strlen(e);
    return s.size() >= n && s.compare(s.size() - n, n, e) == 0;
}

static bool isHexName(const std::string& s) {
    if (s.size() != 16) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
    return true;
}

bool indexJetPack(const std::string& diskPath, const std::string& relPath, Library& lib) {
    size_t size = fileSizeOf(diskPath);
    if (size < 64) return false;
    // two zero bytes, then the zip (its offsets count from the file's start)
    Bytes head;
    if (!readRange(diskPath, 0, 48, head)) return false;
    const uint8_t* z = head.data() + (rd16(head.data()) == 0 ? 2 : 0);
    if (rd32(z) != 0x04034B50 || rd16(z + 26) != 16 || !isHexName(std::string((const char*)z + 30, 16))) return false;
    Bytes tail;
    size_t tn = std::min<size_t>(size, 65557);
    if (!readRange(diskPath, size - tn, tn, tail)) return false;
    size_t eocd = std::string::npos;
    for (size_t i = tail.size() - 21; i-- > 0;)
        if (rd32(tail.data() + i) == 0x06054B50) { eocd = i; break; }
    if (eocd == std::string::npos) return false;
    uint32_t count = rd16(tail.data() + eocd + 10), cdSize = rd32(tail.data() + eocd + 12);
    size_t cdOff = rd32(tail.data() + eocd + 16);
    if (cdOff + cdSize > size || cdSize > (256u << 20)) return false;
    Bytes cd;
    if (!readRange(diskPath, cdOff, cdSize, cd)) return false;

    FILE* f = openFile(diskPath, "rb");
    if (!f) return false;
    int archive = (int)lib.archives.size();
    Archive a;
    a.path = diskPath;
    a.size = size;
    lib.archives.push_back(std::move(a));

    // the texture packs hold nothing else, and reading 8600 headers across
    // 3 GB would make the opening slow for nothing
    std::string pack = lowerAscii(stripExtension(baseName(relPath)));
    bool allTextures = pack == "tex" || pack == "tex_lowres";
    bool models = pack == "mde" || pack == "mdc";
    size_t added = 0, p = 0, tooFar = 0, place = 0;
    std::map<std::string, std::pair<size_t, size_t>> cityPieces;   // mde.pack: a folder's models, its roads and grounds
    Bytes b;
    std::string gameFolder = diskPath.substr(0, diskPath.find_last_of("/\\") + 1);
    // tex.pack: the cars' textures come first; they end with the last one the tables know
    size_t lastCarTexture = 0;
    if (pack == "tex")
        for (size_t q = 0, n = 0; q + 46 <= cd.size() && rd32(&cd[q]) == 0x02014B50;) {
            size_t nl = rd16(&cd[q + 28]), next = q + 46 + nl + rd16(&cd[q + 30]) + rd16(&cd[q + 32]);
            if (next > cd.size()) break;
            std::string name((const char*)&cd[q + 46], nl);
            if (isHexName(name)) { ++n; if (a9Texture(hashOfPath(name))) lastCarTexture = n; }
            q = next;
        }
    std::vector<std::vector<NewTexture>> runs;      // the cars' textures the tables do not know
    size_t lastNew = 0;
    std::vector<uint64_t> unknownCars;
    if (pack == "mdc") {
        for (size_t q = 0; q + 46 <= cd.size() && rd32(&cd[q]) == 0x02014B50;) {
            size_t nl = rd16(&cd[q + 28]), next = q + 46 + nl + rd16(&cd[q + 30]) + rd16(&cd[q + 32]);
            if (next > cd.size()) break;
            std::string name((const char*)&cd[q + 46], nl);
            uint64_t h = isHexName(name) ? hashOfPath(name) : 0;
            bool listed = false;
            for (const A9Car& c : kA9Cars) if (c.car == h) listed = true;
            if (h && !listed && rd16(&cd[q + 10]) == 0) unknownCars.push_back(h);
            q = next;
        }
        NewCars& nc = newCars();
        std::lock_guard<std::mutex> hold(nc.lock);
        nc.cars[gameFolder] = unknownCars;
        matchNewCars(gameFolder);
    }
    // a file without a name of its own: its place in the pack (the game's own
    // path order), what it is, its hash - so what belongs together stays together
    auto placed = [&](const char* what, const std::string& name) {
        char n[64];
        snprintf(n, sizeof(n), "%05u_%s (", (unsigned)place, what);
        return n + name + ")";
    };
    for (uint32_t i = 0; i < count && p + 46 <= cd.size(); ++i) {
        const uint8_t* h = cd.data() + p;
        if (rd32(h) != 0x02014B50) break;
        uint16_t method = rd16(h + 10);
        uint64_t comp = rd32(h + 20), plain = rd32(h + 24), local = rd32(h + 42);
        size_t nl = rd16(h + 28), xl = rd16(h + 30), cl = rd16(h + 32);
        if (p + 46 + nl + xl + cl > cd.size()) break;
        std::string name((const char*)h + 46, nl);
        // the sizes are in a zip64 field, whatever they are
        for (size_t x = p + 46 + nl, e = x + xl; x + 4 <= e;) {
            size_t k = rd16(cd.data() + x + 2);
            if (rd16(cd.data() + x) == 1) {
                size_t q = x + 4, end = std::min(e, q + k);
                auto next = [&](uint64_t& v) {
                    if (v == 0xFFFFFFFFu && q + 8 <= end) { v = rd32(cd.data() + q) | ((uint64_t)rd32(cd.data() + q + 4) << 32); q += 8; }
                };
                next(plain); next(comp); next(local);
            }
            x += 4 + k;
        }
        p += 46 + nl + xl + cl;
        if (name.empty() || name.back() == '/' || (method != 0 && method != 8)) continue;
        if (local + comp > size || plain > 0xFFFFFFFFu) continue;
        if (local > 0xFFFFFFFFu) { ++tooFar; continue; }      // the library's offsets are 32-bit

        std::string leaf = name, dir;
        bool named = !isHexName(name);
        ++place;
        if (!named) {
            std::string ext = "bin", label;
            bool car = false;
            if (method == 8) ext = "enc";                     // the pack's own index
            else if (allTextures) ext = "jtex";
            else {
                size_t want = (size_t)std::min<uint64_t>(30 + nl + 64 + (models ? 8192 : 96), size - local);
                b.resize(want);
#ifdef _WIN32
                _fseeki64(f, (long long)local, SEEK_SET);
#else
                fseeko(f, (off_t)local, SEEK_SET);
#endif
                size_t got = fread(b.data(), 1, want, f);
                size_t skip = got >= 30 ? 30 + (size_t)rd16(b.data() + 26) + rd16(b.data() + 28) : got;
                const uint8_t* q = b.data() + std::min(skip, got);
                size_t k = got > skip ? (size_t)std::min<uint64_t>(got - skip, comp) : 0;
                if (k >= 8 && !memcmp(q, "\x89jtex", 5)) ext = "jtex";
                else if (k >= 8 && !memcmp(q, "\x89jmox", 5)) { ext = "jmodel"; label = jetModelLabel(q, k, car); }
                else if (k >= 8 && !memcmp(q, "\x89jclx", 5)) ext = "jcol";
                else if (k >= 8 && !memcmp(q, "\x89janx", 5)) ext = "janim";
                else if (k >= 4 && !memcmp(q, "Vxvs", 4)) ext = "vxvs";
                else if (k >= 7 && !memcmp(q, "Voxarch", 7)) ext = "voxarch";
                else if (k >= 4 && !memcmp(q, "\x02\xAF\xEA\x61", 4)) ext = "jshader";
                else if (k >= 4 && !memcmp(q, "\0\0\0\0", 4) && pack != "sk") ext = "enc";
                else if (k) {
                    size_t t = 0, m = std::min<size_t>(k, 96);
                    for (size_t c = 0; c < m; ++c) if ((q[c] >= 32 && q[c] < 127) || q[c] == 9 || q[c] == 10 || q[c] == 13) ++t;
                    if (t == m) ext = "txt";
                }
            }
            if (ext == "enc") continue;                       // encrypted: nothing in it to see
            if (ext == "jtex" && pack == "tex") {
                uint64_t hash = hashOfPath(name);
                leaf = a9TextureStem(hash, &dir);
                if (dir.empty()) {
                    bool ofCar = place <= lastCarTexture;
                    dir = ofCar ? "cars/_other" : "tracks";
                    leaf = placed("texture", name);
                    if (ofCar) {
                        b.resize(30 + nl + 256 + 0x2C);
#ifdef _WIN32
                        _fseeki64(f, (long long)local, SEEK_SET);
#else
                        fseeko(f, (off_t)local, SEEK_SET);
#endif
                        size_t got = fread(b.data(), 1, b.size(), f);
                        size_t q = got >= 30 ? 30 + (size_t)rd16(b.data() + 26) + rd16(b.data() + 28) : got;
                        if (q + 0x28 <= got && !memcmp(b.data() + q, "\x89jtex", 5)) {
                            const uint8_t* x = b.data() + q;
                            if (runs.empty() || lastNew + 1 != place) runs.emplace_back();
                            runs.back().push_back({ hash, x[0x20], rd16(x + 0x1B), rd16(x + 0x1D), x[0x23] });
                            lastNew = place;
                        }
                    }
                }
            }
            if (ext == "jmodel") {
                A9Car found{};
                const A9Car* known = pack == "mdc" && a9CarOf(hashOfPath(name), found) ? &found : nullptr;
                if (known && *known->name) {
                    leaf = std::string(known->name) + " (" + name + ")";
                    std::string lo = lowerAscii(known->name);
                    dir = lo.compare(0, 8, "traffic_") == 0 ? "traffic" : lo.compare(0, 9, "security_") == 0 ? "security" : "";
                }
                else if (pack == "mdc") leaf = (car || label.empty() ? std::string("car") : label) + "_" + name;
                else {
                    // gathered by the first word of the names: osk_, arc_, gen_ ...
                    size_t us = label.find('_');
                    dir = label.empty() ? "unnamed" : us != std::string::npos && us >= 2 && us <= 12 ? lowerAscii(label.substr(0, us)) : "other";
                    leaf = (label.empty() ? name : label + " (" + name + ")");
                    auto& cp = cityPieces[dir];
                    ++cp.first;
                    std::string ll = lowerAscii(label);
                    if (ll.find("_road") != std::string::npos || endsWith(ll, "_ter")) ++cp.second;
                }
            } else if (ext == "jcol") dir = "collision";
            else if (ext == "janim") dir = "animation";
            else if (ext == "jshader") dir = "shaders";
            else if (ext == "txt") dir = "text";
            else if (ext == "jtex" && dir.empty()) {
                leaf = placed(pack == "lm" ? "lightmap" : pack == "prb" ? "probe" : pack == "gin" ? "menu" : "small", name);
            }
            else if (ext == "vxvs" || ext == "voxarch") { dir = "sounds"; leaf = placed("sound", name); }
            if (ext == "jcol" || ext == "janim" || ext == "jshader" || ext == "txt")
                leaf = placed(ext == "jcol" ? "collision" : ext == "janim" ? "animation" : ext == "jshader" ? "shader" : "text", name);
            leaf += "." + ext;
        }
        // a sound bank: its sounds (RIFF WAVs, one after another past its
        // header) as files of their own, inside it
        if (endsWith(leaf, ".vxvs") && method == 0 && plain > 24) {
            Bytes vh;
            b.resize(30);
#ifdef _WIN32
            _fseeki64(f, (long long)local, SEEK_SET);
#else
            fseeko(f, (off_t)local, SEEK_SET);
#endif
            size_t skip = fread(b.data(), 1, 30, f) == 30 ? 30 + (size_t)rd16(b.data() + 26) + rd16(b.data() + 28) : 0;
            uint32_t hl = 0;
            if (skip && readRange(diskPath, (size_t)local + skip, 24, vh) && !memcmp(vh.data(), "Vxvs", 4)) hl = rd32(vh.data() + 16);
            if (hl > 24 && hl < plain && readRange(diskPath, (size_t)local + skip, hl, vh) && !memcmp(vh.data() + 24, "Segm", 4)) {
                LibraryEntry bank;
                bank.path = relPath + "/" + dir + "/" + leaf;
                bank.kind = "other";
                bank.archive = archive;
                bank.offset = (uint32_t)local;
                bank.length = (uint32_t)plain;
                bank.packedLength = (uint32_t)comp;
                bank.zipped = true;
                bank.hidden = true;
                int parent = (int)lib.entries.size();
                lib.entries.push_back(bank);
                uint32_t count = rd32(vh.data() + 32);
                std::string folder = relPath + "/" + dir + "/" + stripExtension(leaf) + "/";
                // (version 0.1.0 has records of 36 bytes, 0.0.4 of 32: the table's size says)
                size_t rec = count && rd32(vh.data() + 28) == 4 + 36 * (uint64_t)count ? 36 : 32;
                for (uint32_t s = 0; s < count && 36 + rec * (size_t)(s + 1) <= hl; ++s) {
                    const uint8_t* r = vh.data() + 36 + rec * (size_t)s;
                    uint32_t sid = rd32(r), off = rd32(r + 12), len = rd32(r + 16);
                    if ((uint64_t)hl + off + len > plain) continue;
                    LibraryEntry se;
                    se.path = folder + "sound_" + std::to_string(sid) + ".wav";
                    se.kind = "media";
                    se.archive = archive;
                    se.parent = parent;
                    se.inBar = true;
                    se.adpcm = true;
                    se.offset = hl + off;
                    se.length = se.packedLength = len;
                    lib.entries.push_back(std::move(se));
                    ++added;
                }
                continue;
            }
        }
        // a voxarch: its tracks and sounds (Musepack .mpc files), named. At
        // 0x10 u32 count, at 0x1C the end of the records, at 0x28 the names;
        // records of 16 bytes from 0x80: u64 hash, u32 size, u32 offset.
        // Which name is whose: voxarchNames.
        if (endsWith(leaf, ".voxarch") && method == 0 && plain > 0x80) {
            Bytes vh;
            b.resize(30);
#ifdef _WIN32
            _fseeki64(f, (long long)local, SEEK_SET);
#else
            fseeko(f, (off_t)local, SEEK_SET);
#endif
            size_t skip = fread(b.data(), 1, 30, f) == 30 ? 30 + (size_t)rd16(b.data() + 26) + rd16(b.data() + 28) : 0;
            uint64_t base = local + skip;
            if (skip && readRange(diskPath, (size_t)base, 0x80, vh) && !memcmp(vh.data(), "Voxarch1", 8)) {
                uint32_t count = rd32(vh.data() + 0x10), recEnd = rd32(vh.data() + 0x1C), names = rd32(vh.data() + 0x28),
                         namesEnd = rd32(vh.data() + 0x3C);
                if (namesEnd > names && namesEnd < plain && namesEnd < (1u << 24) && readRange(diskPath, (size_t)base, namesEnd, vh)) {
                    std::vector<bool> isMpc;
                    for (uint32_t i = 0; i < count && 0x80 + 16 * (size_t)(i + 1) <= std::min(recEnd, namesEnd); ++i) {
                        const uint8_t* r = vh.data() + 0x80 + 16 * (size_t)i;
                        uint32_t len = rd32(r + 8), off = rd32(r + 12);
                        Bytes sig;
                        isMpc.push_back(len >= 6 && (uint64_t)off + len <= plain && readRange(diskPath, (size_t)(base + off), 6, sig) &&
                                        !memcmp(sig.data(), "MPCKSH", 6));
                    }
                    std::vector<std::string> nm = voxarchNames(vh.data(), vh.size(), isMpc);
                    std::string folder = relPath + "/" + dir + "/" + stripExtension(leaf) + "/";
                    size_t before = added;
                    for (uint32_t i = 0; i < count && 0x80 + 16 * (size_t)(i + 1) <= std::min(recEnd, namesEnd); ++i) {
                        const uint8_t* r = vh.data() + 0x80 + 16 * (size_t)i;
                        uint32_t len = rd32(r + 8), off = rd32(r + 12);
                        if (!isMpc[i] || base + off + len > 0xFFFFFFFFu) continue;
                        std::string t = !nm[i].empty() ? nm[i] : "unnamed_" + std::to_string(i) + ".mpc";
                        LibraryEntry se;
                        se.path = folder + t;
                        se.kind = "other";
                        se.archive = archive;
                        se.inBar = true;
                        se.offset = (uint32_t)(base + off);
                        se.length = se.packedLength = len;
                        lib.entries.push_back(std::move(se));
                        ++added;
                    }
                    if (added > before) continue;
                }
            }
        }
        LibraryEntry e;
        e.path = relPath + "/" + (dir.empty() ? std::string() : dir + "/") + leaf;
        e.kind = classifyByName(e.path);
        e.archive = archive;
        e.offset = (uint32_t)local;
        e.length = (uint32_t)plain;
        e.packedLength = (uint32_t)comp;
        e.zipMethod = method;
        e.zipped = true;
        lib.entries.push_back(std::move(e));
        ++added;
    }
    fclose(f);
    // a city's pieces together: an entry of its own, first in the city's folder
    for (const auto& kv : cityPieces) {
        if (kv.second.first < 100 || kv.second.second < 10 || kv.first == "gen" || kv.first == "fx" || kv.first == "other" || kv.first == "unnamed") continue;
        std::string nm = cityName(kv.first);
        for (char& c : nm) if (c == ' ') c = '_';
        LibraryEntry e;
        e.path = relPath + "/" + kv.first + "/_WHOLE_TRACK_" + (nm.empty() ? [&] { std::string u = kv.first; for (char& c : u) c = (char)toupper((unsigned char)c); return u; }() : nm) + ".jtrack";
        e.kind = "model";
        e.archive = archive;
        e.offset = 0;                  // (the pack's first bytes: the loader reads the pieces)
        e.length = e.packedLength = 48;
        e.inBar = true;
        lib.entries.push_back(std::move(e));
        ++added;
    }
    if (pack == "tex") {
        NewCars& nc = newCars();
        std::lock_guard<std::mutex> hold(nc.lock);
        nc.runs[gameFolder] = std::move(runs);
        matchNewCars(gameFolder);
    }
    if (tooFar) lib.warnings.push_back(relPath + ": " + std::to_string(tooFar) + " file(s) past 4 GB are not listed");
    if (!added) { lib.archives.pop_back(); return false; }
    return true;
}

} // namespace gt
