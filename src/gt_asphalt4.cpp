// gt_asphalt4.cpp - Asphalt 4: Elite Racing HD (iPhone / iPod touch, 2009)
//
// Gameloft's Lib3D engine of the time, as the iOS game ships it:
//
//   .bar    an archive: u32 directory size, u32 data size, then per file its
//           name (zero-ended, Windows separators), a flag byte and a 24-bit
//           big-endian offset into the data. Flag 0x80: the file is zlib,
//           after a big-endian u32 of its unpacked size.
//   .rle    a texture: u16 type, u16 width, u16 height, u16 0xCCCC, u32 data
//           size, a palette of RGB444 colours (0xFF0F = the transparent key),
//           then the pixels. Type 0 = 4-bit packed, 1 = 4-bit runs, 2 =
//           6-bit runs (64 colours), 3 = 8-bit, 7 = a PVR (PVRTC), 16 =
//           RGB24; +0x40 = an 8-bit alpha plane follows, +0x80 = colour key.
//   .p      a 256-colour palette (one byte, then 512): a car's paint, a
//           building's night or colour variant
//   .obj    a car, a bike, a rider pose or a traffic car: u8 groups, u32
//           vertices, s16 xyz, u8 uv, u8 has-normals (s16 xyz / 4096), per
//           group u32 count + u16 triangle indices; then ten s16 xyz points
//           (lights and the like). Half of a symmetric car is stored and
//           mirrored by the game.
//   .vobj   a menu / garage object: either the .obj layout, or i32 vertices
//           (x2) with 49-byte faces (vertex, u, v as i32 per corner in
//           1/4096, a normal, a flag)
//   .bg     a track's scenery: u16 objects, u16; per object a 20-byte head
//           (u16 vertices, u16 faces, s16 position x 4 ...), s16 xyz
//           vertices (x4), 14-byte faces (u16 x3, u8 texture, u8 flags, u8
//           uv x3 in texels). The texture numbers index a name list in the
//           track's .cfg.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace gt {

namespace {

uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
int16_t rds16(const uint8_t* p) { return (int16_t)rd16(p); }
uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
int32_t rds32(const uint8_t* p) { return (int32_t)rd32(p); }

// a car is about 210 units long: 1 unit = 2.2 cm puts it at 4.7 m
constexpr float kCarScale = 1.0f / 45.0f;
// the scenery's units are the car's times four (its s16 values are shifted
// left by two when read), so the same metre goes for both
constexpr float kWorldScale = kCarScale;

std::string lowerStr(std::string s) { return lowerAscii(std::move(s)); }

std::string dirOf(const std::string& path) {
    size_t s = path.find_last_of("/\\");
    return s == std::string::npos ? std::string() : path.substr(0, s);
}

std::string hexOf(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.resize(n * 2);
    for (size_t i = 0; i < n; ++i) { s[i * 2] = d[p[i] >> 4]; s[i * 2 + 1] = d[p[i] & 15]; }
    return s;
}

bool unhex(const std::string& s, Bytes& out) {
    if (s.size() % 2) return false;
    out.resize(s.size() / 2);
    auto v = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < out.size(); ++i) {
        int a = v(s[i * 2]), b = v(s[i * 2 + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = (uint8_t)(a * 16 + b);
    }
    return true;
}

} // namespace

// ================================================================ .bar

bool parseBarDirectory(const uint8_t* d, size_t n, std::vector<BarItem>& out) {
    out.clear();
    if (!d || n < 8) return false;
    uint32_t dirSize = rd32(d), dataSize = rd32(d + 4);
    if (dirSize < 5 || (uint64_t)8 + dirSize > n || (uint64_t)8 + dirSize + dataSize > n + 16) return false;
    size_t p = 8, end = 8 + dirSize;
    std::vector<std::pair<std::string, std::pair<uint8_t, uint32_t>>> raw;
    while (p < end) {
        size_t z = p;
        while (z < end && d[z]) ++z;
        if (z == p || z + 5 > end) return false;
        std::string name((const char*)d + p, z - p);
        for (char c : name) if ((unsigned char)c < 32) return false;
        uint8_t flag = d[z + 1];
        uint32_t off = ((uint32_t)d[z + 2] << 16) | ((uint32_t)d[z + 3] << 8) | d[z + 4];
        raw.push_back({name, {flag, off}});
        p = z + 5;
    }
    if (raw.empty()) return false;
    for (size_t i = 0; i < raw.size(); ++i) {
        uint32_t off = raw[i].second.second;
        uint32_t next = i + 1 < raw.size() ? raw[i + 1].second.second : dataSize;
        if (next < off || off > dataSize) return false;
        BarItem it;
        it.name = raw[i].first;
        for (char& c : it.name) if (c == '\\') c = '/';
        it.packed = (raw[i].second.first & 0x80) != 0;
        it.offset = (uint32_t)(8 + dirSize + off);
        it.length = next - off;
        if ((uint64_t)it.offset + it.length > n) return false;
        out.push_back(std::move(it));
    }
    return true;
}

bool isBarArchive(const uint8_t* d, size_t n) {
    std::vector<BarItem> items;
    return parseBarDirectory(d, n, items) && !items.empty();
}

bool barUnpack(const uint8_t* d, size_t n, bool packed, Bytes& out) {
    out.clear();
    if (!packed) { out.assign(d, d + n); return true; }
    if (n < 6) return false;
    uint32_t size = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) | ((uint32_t)d[2] << 8) | d[3];
    if (!inflateZlib(d + 4, n - 4, out)) return false;
    if (size && out.size() != size) out.resize(std::min<size_t>(out.size(), size));
    return true;
}

// ================================================================ .rle

bool isA4Rle(const uint8_t* d, size_t n) {
    if (!d || n < 12 || d[6] != 0xCC || d[7] != 0xCC) return false;
    uint16_t t = rd16(d), w = rd16(d + 2), h = rd16(d + 4);
    if (!w || !h || w > 4096 || h > 4096) return false;
    int base = t & 0x3f;
    return base == 0 || base == 1 || base == 2 || base == 3 || base == 7 || base == 16;
}

bool decodeA4Rle(const uint8_t* d, size_t n, Image& out, std::string* info, const uint8_t* palette,
                 size_t paletteColours) {
    out = Image();
    if (!isA4Rle(d, n)) return false;
    uint16_t type = rd16(d), w = rd16(d + 2), h = rd16(d + 4);
    uint32_t size = rd32(d + 8);
    int base = type & 0x3f;
    bool alphaPlane = (type & 0x40) != 0;
    size_t px = (size_t)w * h;
    char buf[128];
    if (base == 16) {
        if (n < 12 + px * 3) return false;
        out.width = w; out.height = h; out.channels = 3;
        out.pixels.assign(d + 12, d + 12 + px * 3);
        snprintf(buf, sizeof(buf), "Asphalt 4 RLE: RGB24, %d x %d", w, h);
        if (info) *info = buf;
        return true;
    }
    if (base == 7) {
        // a PVR v2 file after the 12-byte head: PVRTC, stored top row first
        if (n < 12 + 52 || !decodePvrContainer(d + 12, n - 12, out)) return false;
        snprintf(buf, sizeof(buf), "Asphalt 4 RLE: PVRTC, %d x %d", w, h);
        if (info) *info = buf;
        return true;
    }
    int colours = base == 3 ? 256 : base == 2 ? 64 : 16;
    if (n < 12 + (size_t)colours * 2) return false;
    const uint8_t* pal = d + 12;
    const uint8_t* src = pal + colours * 2;
    size_t avail = n - 12 - colours * 2;
    if (size > avail) size = (uint32_t)avail;
    std::vector<uint8_t> idx(px, 0);
    if (base == 0) {
        for (size_t i = 0; i < px && i / 2 < size; ++i)
            idx[i] = (i & 1) ? (src[i / 2] >> 4) : (src[i / 2] & 15);
    } else if (base == 3) {
        memcpy(idx.data(), src, std::min<size_t>(px, size));
    } else {
        int shift = base == 1 ? 4 : 6;
        uint8_t mask = (uint8_t)((1 << shift) - 1);
        size_t at = 0;
        for (size_t i = 0; i < size && at < px; ++i) {
            size_t run = (size_t)(src[i] >> shift) + 1;
            uint8_t c = src[i] & mask;
            for (size_t k = 0; k < run && at < px; ++k) idx[at++] = c;
        }
    }
    // a .p file's palette in place of the picture's own (a paint, a variant)
    Bytes ownPal(pal, pal + colours * 2);
    if (palette && paletteColours) {
        size_t m = std::min<size_t>(paletteColours, (size_t)colours);
        memcpy(ownPal.data(), palette, m * 2);
    }
    out.width = w; out.height = h; out.channels = 4;
    out.pixels.resize(px * 4);
    bool keyed = false;
    for (size_t i = 0; i < px; ++i) {
        uint16_t c = rd16(&ownPal[idx[i] * 2]);
        uint8_t* q = &out.pixels[i * 4];
        q[0] = (uint8_t)(((c >> 8) & 15) * 17);
        q[1] = (uint8_t)(((c >> 4) & 15) * 17);
        q[2] = (uint8_t)((c & 15) * 17);
        q[3] = (c & 0x8000) ? 0 : 255;
        if (c & 0x8000) keyed = true;
    }
    if (alphaPlane && avail >= (size_t)size + px) {
        const uint8_t* a = src + size;
        for (size_t i = 0; i < px; ++i) out.pixels[i * 4 + 3] = a[i];
    }
    static const char* kinds[] = { "4-bit", "4-bit runs", "6-bit runs", "8-bit" };
    snprintf(buf, sizeof(buf), "Asphalt 4 RLE: %s, %d colours%s%s, %d x %d", kinds[base], colours,
             alphaPlane ? ", alpha plane" : "", keyed ? ", colour key" : "", w, h);
    if (info) *info = buf;
    return true;
}

// "#pal:<name>=<hex palette>:<texture path>" - a texture drawn with a
// palette other than its own
std::string a4PaletteRef(const std::string& texturePath, const std::string& paletteName, const Bytes& pal) {
    if (pal.size() < 3) return texturePath;
    size_t skip = pal.size() % 2;      // the .p file's first byte
    return "#pal:" + paletteName + "=" + hexOf(pal.data() + skip, pal.size() - skip) + ":" + texturePath;
}

bool a4ParsePaletteRef(const std::string& ref, std::string& name, Bytes& pal, std::string& path) {
    if (ref.compare(0, 5, "#pal:") != 0) return false;
    size_t eq = ref.find('=', 5);
    if (eq == std::string::npos) return false;
    size_t colon = ref.find(':', eq + 1);
    if (colon == std::string::npos) return false;
    name = ref.substr(5, eq - 5);
    path = ref.substr(colon + 1);
    return unhex(ref.substr(eq + 1, colon - eq - 1), pal);
}

// ================================================================ models

namespace {

struct A4Obj {
    int groups = 0;
    std::vector<int16_t> pos;           // xyz
    std::vector<uint8_t> uv;            // uv
    std::vector<int16_t> nrm;           // xyz or empty
    std::vector<std::vector<uint16_t>> tris;
    int16_t points[10][3] = {};
    bool hasPoints = false;
};

bool parseA4Obj(const uint8_t* d, size_t n, A4Obj& o) {
    if (n < 6) return false;
    o.groups = d[0];
    uint32_t nv = rd32(d + 1);
    if (o.groups == 0 || o.groups > 32 || nv == 0 || nv > 65536) return false;
    size_t p = 5;
    if (p + (size_t)nv * 8 + 1 > n) return false;
    o.pos.resize(nv * 3);
    for (size_t i = 0; i < nv * 3; ++i) o.pos[i] = rds16(d + p + i * 2);
    p += nv * 6;
    o.uv.assign(d + p, d + p + nv * 2);
    p += nv * 2;
    uint8_t hasN = d[p++];
    if (hasN > 1) return false;
    if (hasN) {
        if (p + (size_t)nv * 6 > n) return false;
        o.nrm.resize(nv * 3);
        for (size_t i = 0; i < nv * 3; ++i) o.nrm[i] = rds16(d + p + i * 2);
        p += nv * 6;
    }
    for (int g = 0; g < o.groups; ++g) {
        if (p + 4 > n) return false;
        uint32_t c = rd32(d + p);
        p += 4;
        if (c % 3 || p + (size_t)c * 2 > n) return false;
        std::vector<uint16_t> t(c);
        for (uint32_t i = 0; i < c; ++i) {
            t[i] = rd16(d + p + i * 2);
            if (t[i] >= nv) return false;
        }
        p += c * 2;
        o.tris.push_back(std::move(t));
    }
    if (n - p >= 60) {
        for (int k = 0; k < 10; ++k)
            for (int a = 0; a < 3; ++a) o.points[k][a] = rds16(d + p + k * 6 + a * 2);
        o.hasPoints = true;
    }
    return true;
}

// The game keeps one side of a symmetric car and draws it twice; the file
// shows it by having (almost) no vertex on the other side.
bool isHalfModel(const A4Obj& o) {
    size_t nv = o.pos.size() / 3, neg = 0, pos = 0;
    for (size_t i = 0; i < nv; ++i) {
        if (o.pos[i * 3] < 0) ++neg;
        else if (o.pos[i * 3] > 0) ++pos;
    }
    return std::max(pos, neg) > 8 && std::min(pos, neg) * 50 < std::max(pos, neg);
}

struct CarCfg {
    std::vector<std::string> textures;    // wheel base, body, inside ...
    std::vector<std::string> meshes;
    bool ok = false;
};

bool pascalAt(const uint8_t* d, size_t n, size_t& p, std::string& s, bool allowEmpty = false) {
    if (p >= n) return false;
    size_t L = d[p];
    if ((!allowEmpty && L < 2) || p + 1 + L > n) return false;
    for (size_t i = 0; i < L; ++i) {
        uint8_t c = d[p + 1 + i];
        if (c < 32 || c > 126) return false;
    }
    s.assign((const char*)d + p + 1, L);
    p += 1 + L;
    return true;
}

// The car's .cfg ends with its texture names and its mesh names: a count,
// then that many length-prefixed strings; a count, then names each followed
// by a flag byte.
CarCfg parseCarCfg(const Bytes& b, const std::string& stem) {
    CarCfg best;
    const uint8_t* d = b.data();
    size_t n = b.size();
    std::string want = lowerStr(stem);
    for (size_t o = 0; o + 3 < n; ++o) {
        int tc = d[o];
        if (tc < 1 || tc > 4) continue;
        size_t p = o + 1;
        CarCfg c;
        bool ok = true;
        for (int i = 0; i < tc && ok; ++i) {
            std::string s;
            ok = pascalAt(d, n, p, s);
            if (ok) c.textures.push_back(s);
        }
        if (!ok || p >= n) continue;
        int mc = d[p++];
        if (mc < 1 || mc > 4) continue;
        for (int i = 0; i < mc && ok; ++i) {
            std::string s;
            ok = pascalAt(d, n, p, s) && p < n;
            if (ok) { c.meshes.push_back(s); ++p; }
        }
        if (!ok) continue;
        bool match = false;
        for (const std::string& m : c.meshes) if (lowerStr(m) == want) match = true;
        c.ok = true;
        if (match) return c;
        if (!best.ok) best = c;
    }
    return best;
}

std::string findRle(const AssetSource& src, const std::string& dir, const std::string& name) {
    if (!src.find || name.empty()) return std::string();
    for (const char* ext : { ".RLE", ".rle" }) {
        std::string ref = dir.empty() ? name + ext : dir + "/" + name + ext;
        std::string f = src.find(ref);
        if (!f.empty() && lowerStr(baseName(f)) == lowerStr(name + ".rle")) return f;
    }
    return std::string();
}

void finishMesh(Mesh& m) {
    for (int a = 0; a < 3; ++a) { m.bboxMin[a] = 1e30f; m.bboxMax[a] = -1e30f; }
    for (size_t i = 0; i + 2 < m.positions.size(); i += 3)
        for (int a = 0; a < 3; ++a) {
            m.bboxMin[a] = std::min(m.bboxMin[a], m.positions[i + a]);
            m.bboxMax[a] = std::max(m.bboxMax[a], m.positions[i + a]);
        }
    if (m.positions.empty())
        for (int a = 0; a < 3; ++a) m.bboxMin[a] = m.bboxMax[a] = 0;
}

// flat normals where the file has none
void faceNormals(Mesh& m) {
    m.normals.assign(m.positions.size(), 0.0f);
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const float* a = &m.positions[m.indices[t] * 3];
        const float* b = &m.positions[m.indices[t + 1] * 3];
        const float* c = &m.positions[m.indices[t + 2] * 3];
        float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        float v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        float nx = u[1] * v[2] - u[2] * v[1], ny = u[2] * v[0] - u[0] * v[2], nz = u[0] * v[1] - u[1] * v[0];
        for (int k = 0; k < 3; ++k) {
            float* q = &m.normals[m.indices[t + k] * 3];
            q[0] += nx; q[1] += ny; q[2] += nz;
        }
    }
    for (size_t i = 0; i + 2 < m.normals.size(); i += 3) {
        float* q = &m.normals[i];
        float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
        if (l > 1e-12f) { q[0] /= l; q[1] /= l; q[2] /= l; } else { q[1] = 1; }
    }
}

const char* kPointNames[10] = { "light_front_1", "light_front_2", "light_rear_1", "light_rear_2",
                                "point_4", "point_5", "point_6", "point_7", "point_8", "point_9" };

// One group of an .obj as a mesh, both halves when the file holds one
Mesh objGroupMesh(const A4Obj& o, int g, bool mirror) {
    Mesh m;
    const std::vector<uint16_t>& t = o.tris[g];
    std::map<uint16_t, uint32_t> remap;
    auto addVert = [&](uint16_t v, bool flip) -> uint32_t {
        float x = o.pos[v * 3] * kCarScale, y = o.pos[v * 3 + 1] * kCarScale, z = o.pos[v * 3 + 2] * kCarScale;
        m.positions.insert(m.positions.end(), { flip ? -x : x, y, z });
        if (!o.nrm.empty()) {
            float nx = o.nrm[v * 3] / 4096.0f, ny = o.nrm[v * 3 + 1] / 4096.0f, nz = o.nrm[v * 3 + 2] / 4096.0f;
            m.normals.insert(m.normals.end(), { flip ? -nx : nx, ny, nz });
        }
        // the game's v = 0 is the last row of the picture as stored (the
        // engine turns pictures over when it loads them)
        m.uvs.insert(m.uvs.end(), { o.uv[v * 2] / 256.0f, o.uv[v * 2 + 1] / 256.0f });
        return (uint32_t)(m.positions.size() / 3 - 1);
    };
    for (uint16_t v : t)
        if (!remap.count(v)) remap[v] = addVert(v, false);
    for (size_t i = 0; i + 2 < t.size(); i += 3)
        m.indices.insert(m.indices.end(), { remap[t[i]], remap[t[i + 1]], remap[t[i + 2]] });
    if (mirror) {
        std::map<uint16_t, uint32_t> other;
        for (uint16_t v : t) {
            if (other.count(v)) continue;
            // a vertex on the middle line is shared by both halves
            other[v] = o.pos[v * 3] == 0 ? remap[v] : addVert(v, true);
        }
        for (size_t i = 0; i + 2 < t.size(); i += 3)
            m.indices.insert(m.indices.end(), { other[t[i]], other[t[i + 2]], other[t[i + 1]] });
    }
    if (m.normals.size() != m.positions.size()) faceNormals(m);
    return m;
}

bool vobjIntLayout(const uint8_t* d, size_t n) {
    if (n < 28 || rd32(d) != 1) return false;
    uint32_t nv = rd32(d + 8);
    if (nv == 0 || nv > 65536 || 12 + (size_t)nv * 12 + 16 > n) return false;
    uint32_t nf = rd32(d + 12 + nv * 12 + 12);
    return nf > 0 && nf < 200000 && 28 + (size_t)nv * 12 + (size_t)nf * 49 == n;
}

} // namespace

bool isA4ModelPath(const std::string& path) {
    std::string e = extensionOf(path);
    return e == "obj" || e == "vobj" || e == "bg";
}

// ---------------------------------------------------------------- cars, traffic, garage

namespace {

// what each group of a car's .obj is drawn with
std::vector<std::string> carGroupTextures(const std::string& path, const A4Obj& o, const AssetSource& src,
                                          std::vector<std::string>* report) {
    std::string dir = dirOf(path), stem = stripExtension(baseName(path));
    std::string lstem = lowerStr(stem);
    std::vector<std::string> tex(o.groups);
    // the garage: its groups take a fixed list of the garage pictures
    if (extensionOf(path) == "vobj" && lstem.compare(0, 7, "garage_") == 0) {
        static const char* names[15] = { "garage_floor", "garage_wall", "garage_roof", "garage_floor_bike",
                                         "garage_door", "garage_wall_side", "garage_plant", "garage_poster",
                                         "garage_pot", "garage_cabinet", "garage_column", "garage_exit",
                                         "garage_floor_noshadow", "garage_roll_door", "garage_roof_light" };
        static const int mainOrder[14] = { 12, 1, 2, 0, 4, 5, 6, 7, 8, 9, 10, 11, 13, 14 };
        bool main = lstem == "garage_main";
        for (int g = 0; g < o.groups; ++g) {
            int k = main ? (g < 14 ? mainOrder[g] : -1) : (g < 15 ? g : -1);
            if (k >= 0) tex[g] = findRle(src, dir, names[k]);
        }
        return tex;
    }
    std::string own = findRle(src, dir, stem);
    if (o.groups == 1) {
        if (own.empty() && lstem.size() > 4 && lstem.compare(lstem.size() - 4, 2, "_p") == 0) {
            // a rider pose (Ducati_p00 ...): the rider's picture
            for (const char* r : { "ducati1098_p", "ducati_monster_969_p", "ZX10R_p", "z1k_p", "pomoto_p" }) {
                own = findRle(src, dir, r);
                if (!own.empty()) break;
            }
        }
        tex[0] = own;
        return tex;
    }
    // the car's .cfg: [wheel base, body, inside] and its meshes
    std::string base = stem;
    bool low = lstem.size() > 2 && lstem.compare(lstem.size() - 2, 2, "_l") == 0;
    if (low) base = stem.substr(0, stem.size() - 2);
    CarCfg cfg;
    Bytes cb;
    if (src.find && src.read) {
        std::string f = src.find((dir.empty() ? base : dir + "/" + base) + ".cfg");
        if (!f.empty() && lowerStr(baseName(f)) == lowerStr(base + ".cfg") && src.read(f, cb))
            cfg = parseCarCfg(cb, stem);
    }
    std::string body = !own.empty() ? own : cfg.textures.size() > 1 ? findRle(src, dir, cfg.textures[1]) : "";
    if (body.empty()) body = findRle(src, dir, base);
    auto wheel = [&](int j) -> std::string {
        std::vector<std::string> tries;
        if (!cfg.textures.empty()) {
            const std::string& w = cfg.textures[0];
            tries.push_back(w + std::to_string(j));
            if (w.size() > 1 && isdigit((unsigned char)w.back()))
                tries.push_back(w.substr(0, w.size() - 1) + std::to_string(j));
        }
        tries.push_back(base + "_wheel0" + std::to_string(j));
        tries.push_back(base + "_wheel" + std::to_string(j));
        for (const std::string& t : tries) {
            std::string f = findRle(src, dir, t);
            if (!f.empty()) return f;
        }
        // the rims the .cfg names are not in the files: the set whose name
        // is closest to the car's (BMWM6 -> BMW_M3_wheel..)
        if (src.list) {
            auto squash = [](const std::string& x) {
                std::string o;
                for (char c : x) if (c != '_') o += (char)tolower((unsigned char)c);
                return o;
            };
            std::string car = squash(base), bestFam;
            std::vector<std::string> carNames = { car };
            if (!body.empty()) {
                std::string b = squash(stripExtension(baseName(body)));
                for (const char* cut : { "body", "high" }) {
                    size_t at = b.find(cut);
                    if (at != std::string::npos) b.erase(at, strlen(cut));
                }
                if (b.size() >= 4 && b != car) carNames.push_back(b);
            }
            size_t bestLen = 3;
            for (const std::string& f : src.list(dir)) {
                std::string st = stripExtension(baseName(f));
                std::string l = lowerStr(st);
                size_t w = l.rfind("_wheel");
                if (extensionOf(f) != "rle" || w == std::string::npos || (l.size() != w + 8 && l.size() != w + 7))
                    continue;
                std::string fam = squash(st.substr(0, w));
                // the longest run of letters the names share (the car's, or
                // its body picture's: body_enzo -> FerrariEnzo_wheel..)
                size_t k = 0;
                for (const std::string& cn : carNames)
                    for (size_t a = 0; a < fam.size(); ++a)
                        for (size_t b = 0; b < cn.size(); ++b) {
                            size_t r = 0;
                            while (a + r < fam.size() && b + r < cn.size() && fam[a + r] == cn[b + r]) ++r;
                            k = std::max(k, r);
                        }
                if (k > bestLen) { bestLen = k; bestFam = st.substr(0, w + 6); }
            }
            // the police and special cars' rims: w_<name>0..2 (w_gal for the
            // Gallardo, w_POM for the police bike), named after part of the car
            if (bestFam.empty()) {
                size_t bestCore = 2;
                for (const std::string& f : src.list(dir)) {
                    if (extensionOf(f) != "rle") continue;
                    std::string st = stripExtension(baseName(f));
                    std::string l = lowerStr(st);
                    if (l.size() < 5 || l.compare(0, 2, "w_") != 0 || !isdigit((unsigned char)l.back())) continue;
                    std::string core = squash(st.substr(2, st.size() - 3));
                    // w_gal for gallardo; w_ng4_black.. for ng4 (the first colour)
                    bool fits = car.find(core) != std::string::npos ||
                                (car.size() >= 3 && core.compare(0, car.size(), car) == 0);
                    if (core.size() > bestCore && fits && (bestFam.empty() || st < bestFam)) {
                        bestCore = core.size();
                        bestFam = st.substr(0, st.size() - 1);
                    }
                }
                if (!bestFam.empty()) {
                    std::string f = findRle(src, dir, bestFam + std::to_string(j));
                    if (!f.empty()) {
                        if (report && j == 0) report->push_back("rims: " + bestFam + "0 / 1");
                        return f;
                    }
                    bestFam.clear();
                }
            }
            if (!bestFam.empty()) {
                std::string f = findRle(src, dir, bestFam + "0" + std::to_string(j));
                if (f.empty()) f = findRle(src, dir, bestFam + std::to_string(j));
                if (!f.empty()) {
                    if (report && j == 0) report->push_back("the rims the .cfg names are missing: " + bestFam + "0x used");
                    return f;
                }
            }
        }
        return std::string();
    };
    std::string inside = cfg.textures.size() > 2 ? findRle(src, dir, cfg.textures[2]) : "";
    if (inside.empty()) inside = findRle(src, dir, base + "_inside");
    if (inside.empty()) inside = findRle(src, dir, base + "_C");
    for (int g = 0; g < o.groups; ++g) {
        switch (g) {
        case 1: tex[g] = wheel(0); break;
        case 2: tex[g] = inside.empty() ? body : inside; break;
        case 3: tex[g] = wheel(1); break;
        default: tex[g] = body;
        }
        if (tex[g].empty()) tex[g] = body;
    }
    if (report && cfg.ok)
        report->push_back("textures named by " + base + ".cfg");
    return tex;
}

Model loadA4ObjModel(const std::string& path, const Bytes& data, const AssetSource& src,
                     std::vector<std::string>* report) {
    Model m;
    A4Obj o;
    if (!parseA4Obj(data.data(), data.size(), o)) {
        m.warnings.push_back("not an Asphalt 4 mesh G Tool reads");
        return m;
    }
    bool mirror = isHalfModel(o);
    std::vector<std::string> tex = carGroupTextures(path, o, src, report);
    std::string stem = stripExtension(baseName(path));
    static const char* partNames[4] = { "body", "wheels", "inside", "wheels_back" };
    bool car = o.groups >= 2 && lowerStr(stem).compare(0, 7, "garage_") != 0;
    for (int g = 0; g < o.groups; ++g) {
        if (o.tris[g].empty()) continue;
        Mesh me = objGroupMesh(o, g, mirror);
        std::string part = car && g < 4 ? partNames[g] : "group" + std::to_string(g);
        if (!car && !tex[g].empty()) part = stripExtension(baseName(tex[g]));
        me.name = stem + "_" + part;
        me.part = part;
        me.material = part;
        me.texture = tex[g];
        me.lod = bdaeLodName(path);
        finishMesh(me);
        Material mt;
        mt.name = me.material;
        mt.diffuse = me.texture;
        bool have = false;
        for (const Material& x : m.materials) if (x.name == mt.name) have = true;
        if (!have) m.materials.push_back(mt);
        m.meshes.push_back(std::move(me));
    }
    if (o.hasPoints) {
        for (int k = 0; k < 10; ++k) {
            const int16_t* p = o.points[k];
            if (p[0] == -13108 || (p[0] == 0 && p[1] == 0 && p[2] == 0)) continue;
            Hardpoint h;
            h.name = kPointNames[k];
            for (int a = 0; a < 3; ++a) h.pos[a] = p[a] * kCarScale;
            m.points.push_back(h);
        }
    }
    if (report) {
        if (mirror) report->push_back("one half stored: mirrored into the whole model, as the game draws it");
        for (int g = 0; g < o.groups; ++g)
            if (!o.tris[g].empty() && tex[g].empty())
                report->push_back("group " + std::to_string(g) + ": no texture found");
    }
    m.valid = !m.meshes.empty();
    if (!m.valid) m.warnings.push_back("the mesh has no triangles");
    return m;
}

// the other .vobj layout: whole-number vertices, faces carrying their uvs
Model loadA4VobjInts(const std::string& path, const Bytes& data, const AssetSource& src) {
    Model m;
    const uint8_t* d = data.data();
    uint32_t nv = rd32(d + 8);
    size_t p = 12;
    std::vector<float> pos(nv * 3);
    for (size_t i = 0; i < nv * 3; ++i) pos[i] = (rds32(d + p + i * 4) >> 1) * kCarScale;
    p += nv * 12 + 12;
    uint32_t nf = rd32(d + p);
    p += 4;
    Mesh me;
    for (uint32_t f = 0; f < nf; ++f, p += 49) {
        const uint8_t* q = d + p;
        int32_t vi[3];
        for (int k = 0; k < 3; ++k) vi[k] = rds32(q + k * 12);
        if (vi[0] < 0 || vi[1] < 0 || vi[2] < 0 || (uint32_t)vi[0] >= nv || (uint32_t)vi[1] >= nv ||
            (uint32_t)vi[2] >= nv)
            continue;
        float n[3] = { rds32(q + 36) / 4096.0f, rds32(q + 40) / 4096.0f, rds32(q + 44) / 4096.0f };
        for (int k = 0; k < 3; ++k) {
            const float* v = &pos[vi[k] * 3];
            me.positions.insert(me.positions.end(), { v[0], v[1], v[2] });
            me.normals.insert(me.normals.end(), { n[0], n[1], n[2] });
            me.uvs.insert(me.uvs.end(), { rds32(q + k * 12 + 4) / 4096.0f, rds32(q + k * 12 + 8) / 4096.0f });
            me.indices.push_back((uint32_t)me.indices.size());
        }
    }
    float nl = 0;
    for (size_t i = 0; i < me.normals.size(); ++i) nl += std::fabs(me.normals[i]);
    if (nl < 1e-3f) faceNormals(me);
    // its picture: the same name, else the name without its last part
    // (engine_3 -> engine, police_helico_body -> police_helico)
    std::string dir = dirOf(path), stem = stripExtension(baseName(path)), tex;
    for (std::string s = stem; !s.empty() && tex.empty();) {
        tex = findRle(src, dir, s);
        if (tex.empty()) tex = findRle(src, dir, s + "_texture");
        size_t u = s.find_last_of('_');
        if (u == std::string::npos) break;
        s.erase(u);
    }
    if (tex.empty()) tex = findRle(src, dir, "engine");     // exhausts, gearboxes: the engine bay's picture
    me.name = stem;
    me.part = stem;
    me.material = stem;
    me.texture = tex;
    me.lod = "LOD0";
    finishMesh(me);
    Material mt;
    mt.name = stem;
    mt.diffuse = tex;
    m.materials.push_back(mt);
    m.meshes.push_back(std::move(me));
    m.valid = true;
    return m;
}

// ---------------------------------------------------------------- tracks

// The scenery's texture names: the list in the track's .cfg whose names are
// the track's pictures (empty names keep their place)
std::vector<std::string> trackTextureNames(const Bytes& cfg, const std::set<std::string>& pictures, int needed) {
    std::vector<std::string> best;
    size_t bestHits = 0;
    const uint8_t* d = cfg.data();
    size_t n = cfg.size();
    for (size_t o = 0; o < n; ++o) {
        int count = d[o];
        if (count <= needed) continue;
        size_t p = o + 1;
        std::vector<std::string> names;
        bool ok = true;
        for (int i = 0; i < count && ok; ++i) {
            std::string s;
            ok = pascalAt(d, n, p, s, true);
            if (ok) names.push_back(s);
        }
        if (!ok) continue;
        size_t hits = 0;
        for (const std::string& s : names) {
            std::string l = lowerStr(s);
            size_t dot = l.find(".pal");
            if (dot != std::string::npos) l.erase(dot);
            if (!l.empty() && pictures.count(l)) ++hits;
        }
        if (hits > bestHits) { bestHits = hits; best = names; }
    }
    return best;
}

Model loadA4Track(const std::string& path, const Bytes& data, const AssetSource& src,
                  std::vector<std::string>* report) {
    Model m;
    const uint8_t* d = data.data();
    size_t n = data.size();
    if (n < 4) { m.warnings.push_back("too short for a track"); return m; }
    uint32_t count = rd16(d);
    struct Face { uint32_t obj; const uint8_t* f; const uint8_t* verts; int16_t at[3]; };
    std::vector<Face> faces;
    size_t p = 4;
    int maxTex = 0;
    uint32_t objects = 0;
    for (uint32_t k = 0; k < count; ++k) {
        if (p + 20 > n) break;
        uint32_t nv = rd16(d + p), nf = rd16(d + p + 2);
        int16_t at[3] = { rds16(d + p + 4), rds16(d + p + 6), rds16(d + p + 8) };
        size_t vp = p + 20, fp = vp + (size_t)nv * 6, end = fp + (size_t)nf * 14;
        if (end > n) break;
        for (uint32_t f = 0; f < nf; ++f) {
            const uint8_t* q = d + fp + f * 14;
            if (rd16(q) >= nv || rd16(q + 2) >= nv || rd16(q + 4) >= nv) continue;
            faces.push_back({ k, q, d + vp, { at[0], at[1], at[2] } });
            maxTex = std::max(maxTex, (int)q[6]);
        }
        p = end;
        ++objects;
    }
    if (objects < count) m.warnings.push_back("the scenery stops after " + std::to_string(objects) + " of " +
                                              std::to_string(count) + " objects");
    // the texture list
    std::string dir = dirOf(path);
    std::vector<std::string> names;
    std::set<std::string> pictures;
    if (src.list)
        for (const std::string& f : src.list(dir))
            if (extensionOf(f) == "rle") pictures.insert(lowerStr(stripExtension(baseName(f))));
    Bytes cfg;
    std::string cfgPath = stripExtension(path) + ".cfg";
    if (src.read && src.read(cfgPath, cfg)) names = trackTextureNames(cfg, pictures, maxTex);
    if (report) {
        if (names.empty()) report->push_back(baseName(cfgPath) + ": no texture list found, the scenery is untextured");
        else report->push_back(std::to_string(names.size()) + " texture names from " + baseName(cfgPath));
    }
    // texture number -> reference, read once (a .pal0.p name: the picture of
    // that name with this palette)
    std::map<int, std::string> refOf;
    std::map<std::string, std::pair<int, int>> sizeOf;     // ref -> picture size
    auto refFor = [&](int t) -> std::string {
        auto it = refOf.find(t);
        if (it != refOf.end()) return it->second;
        std::string ref;
        if (t < (int)names.size() && !names[t].empty()) {
            std::string nm = names[t];
            size_t dot = lowerStr(nm).find(".pal");
            if (dot != std::string::npos) {
                std::string pic = findRle(src, dir, nm.substr(0, dot));
                std::string palFile = src.find ? src.find((dir.empty() ? nm : dir + "/" + nm)) : std::string();
                Bytes pal;
                if (!pic.empty() && !palFile.empty() && src.read(palFile, pal))
                    ref = a4PaletteRef(pic, nm.substr(0, dot) + "_" + nm.substr(dot + 1, 4), pal);
                else
                    ref = pic;
            } else {
                ref = findRle(src, dir, nm);
            }
        }
        refOf[t] = ref;
        return ref;
    };
    auto picSize = [&](const std::string& ref, int& w, int& h) {
        w = h = 256;
        if (ref.empty()) return;
        auto it = sizeOf.find(ref);
        if (it != sizeOf.end()) { w = it->second.first; h = it->second.second; return; }
        Bytes raw;
        std::string pth = textureRefPath(ref);
        std::string pn; Bytes pal;
        if (a4ParsePaletteRef(ref, pn, pal, pth)) {}
        if (src.read && src.read(pth, raw) && raw.size() >= 6) {
            if (isA4Rle(raw.data(), raw.size())) { w = rd16(raw.data() + 2); h = rd16(raw.data() + 4); }
            else { Image img; if (decodeTextureFile(raw.data(), raw.size(), img)) { w = img.width; h = img.height; } }
        }
        sizeOf[ref] = { w, h };
    };
    // one mesh per texture
    std::map<int, size_t> meshOf;
    for (const Face& f : faces) {
        int t = f.f[6];
        auto it = meshOf.find(t);
        if (it == meshOf.end()) {
            Mesh me;
            std::string ref = refFor(t);
            std::string nm = t < (int)names.size() && !names[t].empty() ? names[t] : "texture_" + std::to_string(t);
            for (char& c : nm) if (c == '.') c = '_';
            me.name = nm;
            me.part = nm;
            me.material = nm;
            me.texture = ref;
            me.lod = "LOD0";
            meshOf[t] = m.meshes.size();
            m.meshes.push_back(std::move(me));
            it = meshOf.find(t);
        }
        Mesh& me = m.meshes[it->second];
        int w, h;
        picSize(me.texture, w, h);
        // the game hands its triangles to GL as (1, 0, 2)
        static const int order[3] = { 1, 0, 2 };
        for (int k = 0; k < 3; ++k) {
            int c = order[k];
            uint16_t vi = rd16(f.f + c * 2);
            const uint8_t* v = f.verts + vi * 6;
            for (int a = 0; a < 3; ++a)
                me.positions.push_back((float)((int)rds16(v + a * 2) * 4 + (int)f.at[a] * 4) * kWorldScale);
            me.uvs.push_back(f.f[8 + c * 2] / (float)w);
            me.uvs.push_back(f.f[9 + c * 2] / (float)h);
            me.indices.push_back((uint32_t)(me.indices.size()));
        }
    }
    for (Mesh& me : m.meshes) {
        faceNormals(me);
        finishMesh(me);
        Material mt;
        mt.name = me.material;
        mt.diffuse = me.texture;
        mt.twoSided = true;
        m.materials.push_back(mt);
    }
    if (report)
        report->push_back(std::to_string(objects) + " scenery objects, " + std::to_string(faces.size()) +
                          " triangles, " + std::to_string(m.meshes.size()) + " textures");
    m.valid = !m.meshes.empty();
    if (!m.valid) m.warnings.push_back("no scenery in the file");
    return m;
}

} // namespace

Model loadA4Model(const std::string& path, const Bytes& data, const AssetSource& src,
                  std::vector<std::string>* report) {
    std::string e = extensionOf(path);
    if (e == "bg") return loadA4Track(path, data, src, report);
    if (e == "vobj" && vobjIntLayout(data.data(), data.size())) return loadA4VobjInts(path, data, src);
    return loadA4ObjModel(path, data, src, report);
}

} // namespace gt
