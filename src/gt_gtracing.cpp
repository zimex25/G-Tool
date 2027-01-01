// gt_gtracing.cpp - GT Racing: Motor Academy (Hyundai edition, Android)
//
// The .obb is not a zip but Gameloft's own pack:
//   u32 count; count x { char name[256]; u32 size; u32 offset }   (absolute)
// The names are scrambled: the .ba packs letter by letter into pairs of
// characters ("VWEZY3VWWUTAEZUK" = textures), the rest one character for
// another ("EdZBlNQMiNH.FAK" = loadingmenu.swf).
//
// A .ba pack is a table of numbered resources:
//   u16 n; n x { u32 offset; u16 id } (u32 id in the .ba5 object packs), the
//   last entry a sentinel; offsets count from the end of the table.
//
//   textures (.ba4)  u32 packed size, u32 size, zlib: either a GL format and a
//                    PVR v2 file (ETC1, RGBA4444 ...) or u16 w, u16 h, u16, u16,
//                    u32 size and RGBA pixels
//   meshes (0x61)    u16 0x61, u16 vertices, u16 triangles, u16 sections,
//                    sphere (4 f32), attributes (u8 id, u8, u16 size) to 0xFF;
//                    f32 xyz positions; u16 count + data per stream (normals,
//                    uv, uv2, colours); the corners' attribute list; per
//                    section its textures and polygons (0x98, u16 corners,
//                    one index per attribute)
//   models (0x65)    the same attributes, materials, then named parts with
//                    their polygons, the node list, empties, and the vertex
//                    streams shared by every part (positions, colours, eight
//                    uv sets, normals)
// Units are centimetres, Z up.
#include "gt.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace gt {

namespace {

uint16_t r16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t r32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
float rf(const uint8_t* p) { float f; memcpy(&f, p, 4); return f; }

// centimetres, Z up, front -Y  ->  metres, Y up, front -Z
void toTool(float x, float y, float z, float* o) {
    o[0] = -x * 0.01f; o[1] = z * 0.01f; o[2] = y * 0.01f;
}
void normalToTool(float x, float y, float z, float* o) { o[0] = -x; o[1] = z; o[2] = y; }

} // namespace

// ================================================================ names

std::string gtrDecodeName(const std::string& name) {
    static const std::map<std::string, char> pairs = {
        {"BU", 'a'}, {"BW", 'b'}, {"C4", 'c'}, {"DS", 'd'}, {"EZ", 'e'}, {"GO", 'g'}, {"HI", 'h'},
        {"K0", 'i'}, {"LO", 'j'}, {"NN", 'l'}, {"QY", 'm'}, {"RA", 'n'}, {"RE", 'o'}, {"RO", 'p'},
        {"TA", 'r'}, {"UK", 's'}, {"VW", 't'}, {"WU", 'u'}, {"WV", 'v'}, {"XA", 'w'}, {"Y3", 'x'},
        {"ZX", 'y'},
        // (read off the Android Free+ packs: fordfocus, volkswagen, mazda, audi quattro, years)
        {"FA", 'f'}, {"MP", 'k'}, {"ZZ", 'z'}, {"SI", 'q'}, {"A1", '0'}, {"AA", '1'}, {"AD", '2'}, {"AF", '3'},
        {"AZ", '4'}, {"B0", '5'}, {"BB", '6'}, {"BR", '7'}, {"BS", '8'}, {"BT", '9'}};
    static const std::map<char, char> chars = {
        {'Z', 'a'}, {'T', 'b'}, {'c', 'c'}, {'B', 'd'}, {'i', 'e'}, {'K', 'f'}, {'Q', 'g'}, {'L', 'h'},
        {'l', 'i'}, {'E', 'l'}, {'M', 'm'}, {'N', 'n'}, {'d', 'o'}, {'V', 'p'}, {'X', 'r'}, {'F', 's'},
        {'w', 't'}, {'H', 'u'}, {'A', 'w'}, {'P', 'x'}, {'O', 'y'}};
    size_t dot = name.find_last_of('.');
    std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
    std::string ext = dot == std::string::npos ? std::string() : name.substr(dot);
    // the packs: pairs of capitals and digits
    if (ext.size() == 4 && ext.compare(0, 3, ".ba") == 0 && stem.size() % 2 == 0 && !stem.empty()) {
        bool allPairs = true;
        for (char c : stem) if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) allPairs = false;
        if (allPairs) {
            std::string out;
            int known = 0;
            for (size_t i = 0; i < stem.size(); i += 2) {
                auto it = pairs.find(stem.substr(i, 2));
                if (it != pairs.end()) { out += it->second; ++known; }
                else out += stem.substr(i, 2);
            }
            if (known * 2 >= (int)stem.size() / 2) return out + ext;
        }
        return name;
    }
    // the rest: one character for another
    std::string out;
    bool letter = false;
    for (char c : stem) {
        if ((c >= '0' && c <= '9') || c == '_' || c == '-') { out += c; continue; }
        auto it = chars.find(c);
        if (it == chars.end()) return name;
        out += it->second;
        letter = true;
    }
    if (!letter) return name;
    std::string e = ext;
    if (ext == ".FAK") e = ".swf";
    else if (ext == ".TZX") e = ".lang";
    else if (ext == ".TlN") e = ".bin";
    else if (ext == ".wwK") e = ".ttf";
    return out + e;
}

// ================================================================ packs

bool parseGtPack(const uint8_t* d, size_t n, size_t packSize, std::vector<GtPackItem>& out, bool cut) {
    out.clear();
    if (n < 8) return false;
    uint32_t cnt = r16(d);
    if (cnt < 2) return false;
    for (int wide = 0; wide < 2; ++wide) {
        size_t es = wide ? 8 : 6;
        size_t base = 2 + (size_t)cnt * es;
        if (base > n || base > packSize) continue;
        std::vector<std::pair<uint32_t, uint32_t>> e(cnt);
        bool ok = true;
        for (uint32_t k = 0; k < cnt && ok; ++k) {
            const uint8_t* p = d + 2 + k * es;
            e[k].first = r32(p);
            e[k].second = wide ? r32(p + 4) : r16(p + 4);
            if (k && e[k].first < e[k - 1].first) ok = false;
        }
        if (!ok) continue;
        uint64_t end = (uint64_t)e.back().first + base;
        // (cut: a pack known by its name, not all of it there or with more behind it)
        if (!cut && (end > packSize || packSize - end >= 64)) continue;
        if (cut && (e[0].first != 0 || e.back().first == 0)) continue;
        for (uint32_t k = 0; k + 1 < cnt; ++k) {
            GtPackItem it;
            it.id = e[k].second;
            it.offset = (uint32_t)(base + e[k].first);
            it.length = e[k + 1].first - e[k].first;
            if ((uint64_t)base + e[k + 1].first > packSize) break;
            out.push_back(it);
        }
        return !out.empty();
    }
    return false;
}

// ================================================================ textures

bool isGtrTexture(const uint8_t* d, size_t n) {
    // the zlib stream may be followed by a few bytes of padding
    return d && n > 12 && (size_t)r32(d) + 8 <= n && n - ((size_t)r32(d) + 8) < 64 && d[8] == 0x78 &&
           r32(d + 4) > 12 && r32(d + 4) < (256u << 20);
}

bool decodeGtrTexture(const uint8_t* d, size_t n, Image& out, std::string* info) {
    out = Image();
    if (!isGtrTexture(d, n)) return false;
    Bytes in;
    if (!inflateZlib(d + 8, r32(d), in) || in.size() < 12) return false;
    char b[128];
    // a GL format, then a PVR v2 file
    // (the Android Free+ version: w, h, format 6, 1, size, then the PVR)
    size_t pvrAt = in.size() > 8 + 52 && r32(in.data() + 8) == 52 ? 8 : in.size() > 12 + 52 && r16(in.data() + 4) == 6 && r32(in.data() + 12) == 52 ? 12 : 0;
    if (pvrAt) {
        Bytes pvr(in.begin() + pvrAt, in.end());
        if (memcmp(pvr.data() + 44, "PVR!", 4) != 0) memcpy(pvr.data() + 44, "PVR!", 4);
        if (!decodePvrContainer(pvr.data(), pvr.size(), out)) return false;
        // stored bottom row first, as GL takes them
        flipImageVertically(out);
        uint32_t kind = r32(pvr.data() + 16) & 0xff;
        snprintf(b, sizeof(b), "GT Racing texture: PVR %s, %d x %d",
                 kind == 0x36 ? "ETC1" : kind == 0x10 ? "RGBA4444" : kind == 0x12 ? "RGBA8888" : "", out.width,
                 out.height);
        if (info) *info = b;
        return true;
    }
    // plain pixels
    uint32_t w = r16(in.data()), h = r16(in.data() + 2), size = r32(in.data() + 8);
    if (!w || !h || size != w * h * 4 || in.size() < 12 + (size_t)size) return false;
    out.width = (int)w; out.height = (int)h; out.channels = 4;
    out.pixels.assign(in.begin() + 12, in.begin() + 12 + size);
    // a picture whose alpha is all zero is an opaque one
    bool anyAlpha = false;
    for (size_t i = 3; i < out.pixels.size(); i += 4) if (out.pixels[i]) { anyAlpha = true; break; }
    if (!anyAlpha) for (size_t i = 3; i < out.pixels.size(); i += 4) out.pixels[i] = 255;
    flipImageVertically(out);
    snprintf(b, sizeof(b), "GT Racing texture: RGBA, %u x %u", w, h);
    if (info) *info = b;
    return true;
}

// ---- Asphalt 5: the same engine, the textures not zlib-packed ----
bool isA5Texture(const uint8_t* d, size_t n) {
    if (!d || n < 12) return false;
    uint32_t w = r16(d), h = r16(d + 2), fmt = r16(d + 4), size = r32(d + 8);
    if (!w || !h || w > 4096 || h > 4096) return false;
    if (fmt == 8 || fmt == 0x400) return size == w * h * 4;
    if (fmt == 6) return n < 16 || r32(d + 12) == 52;          // a PVR v2 follows
    return false;
}

bool decodeA5Texture(const uint8_t* d, size_t n, Image& out, std::string* info) {
    out = Image();
    if (!isA5Texture(d, n) || n < 12) return false;
    uint32_t w = r16(d), h = r16(d + 2), fmt = r16(d + 4), size = r32(d + 8);
    if (12 + (size_t)size > n) return false;
    char b[128];
    if (fmt == 6) {
        Bytes pvr(d + 12, d + 12 + size);
        if (pvr.size() < 52) return false;
        if (memcmp(pvr.data() + 44, "PVR!", 4) != 0) memcpy(pvr.data() + 44, "PVR!", 4);
        if (!decodePvrContainer(pvr.data(), pvr.size(), out)) return false;
        flipImageVertically(out);          // as GT Racing's: rows bottom first
        uint32_t kind = r32(pvr.data() + 16) & 0xff;
        snprintf(b, sizeof(b), "Asphalt 5 texture: PVR %s, %d x %d",
                 kind == 0x18 || kind == 0x19 ? "PVRTC" : kind == 0x36 ? "ETC1" : kind == 0x10 ? "RGBA4444" : "",
                 out.width, out.height);
    } else {
        out.width = (int)w; out.height = (int)h; out.channels = 4;
        out.pixels.assign(d + 12, d + 12 + size);
        bool anyAlpha = false;
        for (size_t i = 3; i < out.pixels.size(); i += 4) if (out.pixels[i]) { anyAlpha = true; break; }
        if (!anyAlpha) for (size_t i = 3; i < out.pixels.size(); i += 4) out.pixels[i] = 255;
        flipImageVertically(out);
        snprintf(b, sizeof(b), "Asphalt 5 texture: RGBA, %u x %u", w, h);
    }
    if (info) *info = b;
    return true;
}

// ================================================================ models

bool isGtrModelPath(const std::string& path) {
    std::string e = extensionOf(path);
    return e == "mesh" || e == "model" || e == "track";
}

namespace {

struct Corner { int pos = -1, nrm = -1, uv = -1, uv2 = -1, col = -1; };

struct Stream {
    const uint8_t* data = nullptr;
    uint32_t count = 0;
    int comps = 0;      // floats (or bytes for colours) per element
    bool bytes = false;
};

struct Section {
    std::vector<uint16_t> tex;
    std::vector<std::vector<Corner>> polys;
};

struct Part {
    std::string name;
    std::vector<Section> secs;
};

struct Reader {
    const uint8_t* d;
    size_t n, q = 0;
    bool ok = true;
    bool need(size_t k) { if (q + k > n) ok = false; return ok; }
    uint8_t u8() { if (!need(1)) return 0; return d[q++]; }
    uint16_t u16() { if (!need(2)) return 0; uint16_t v = r16(d + q); q += 2; return v; }
    uint32_t u32() { if (!need(4)) return 0; uint32_t v = r32(d + q); q += 4; return v; }
    float f32() { if (!need(4)) return 0; float v = rf(d + q); q += 4; return v; }
};

// the polygons of one section: 0x98, u16 corners, an index per attribute
bool readPolys(Reader& r, uint32_t len, const std::vector<std::pair<int, int>>& lay,
               std::vector<std::vector<Corner>>& polys) {
    size_t end = r.q + len;
    if (end > r.n) return false;
    while (r.q < end) {
        if (r.u8() != 0x98) return false;
        uint16_t cnt = r.u16();
        std::vector<Corner> poly(cnt);
        for (uint16_t k = 0; k < cnt; ++k) {
            for (const auto& a : lay) {
                int v = a.second == 3 ? r.u16() : r.u8();
                switch (a.first) {
                case 9: poly[k].pos = v; break;
                case 10: poly[k].nrm = v; break;
                case 11: poly[k].col = v; break;
                case 13: poly[k].uv = v; break;
                case 14: poly[k].uv2 = v; break;
                default: break;
                }
            }
            if (!r.ok) return false;
        }
        polys.push_back(std::move(poly));
    }
    return r.q == end;
}

std::vector<std::pair<int, int>> readAttrs(Reader& r) {
    std::vector<std::pair<int, int>> out;
    while (r.ok && r.q < r.n && r.d[r.q] != 0xff) {
        int id = r.u8(), flag = r.u8(), size = r.u16();
        (void)flag;
        out.push_back({ id, size });
    }
    r.u32();     // 0xFF and padding
    return out;
}

// The car's parts: the showroom car, the race car, the far one, and the
// cards and boxes around them
std::string gtrPartLod(const std::string& name) {
    std::string n = lowerAscii(name);
    auto has = [&](const char* k) { return n.find(k) != std::string::npos; };
    if (n.size() < 5 || !isdigit((unsigned char)n[0])) return "LOD0";
    int num = atoi(n.c_str());
    if (has("_box") || has("shadow") || has("glow") || has("_on") || has("reflect") || has("temp")) return "HELPERS";
    if (has("_lod")) return "LOD2";
    if (has("body") || (num >= 3 && num <= 10)) return "LOD1_RACE";
    return "LOD0";
}

std::string texRef(uint16_t id) { return "textureshires.ba4/" + std::to_string(id) + ".tex"; }

// polygons + streams -> one mesh per section (per texture)
void buildMeshes(Model& m, const std::string& prefix, const Part& part, const Stream& pos, const Stream& nrm,
                 const Stream& uv, const Stream& col, const AssetSource& src, const float* offset = nullptr) {
    int si = 0;
    for (const Section& s : part.secs) {
        Mesh me;
        me.name = prefix + part.name + (part.secs.size() > 1 ? "_" + std::to_string(si) : "");
        me.part = part.name;
        me.lod = gtrPartLod(part.name);
        std::string tex;
        if (!s.tex.empty() && s.tex[0] != 0xffff) {
            tex = texRef(s.tex[0]);
            if (src.find) {
                std::string f = src.find(tex);
                if (!f.empty()) tex = f;
            }
        }
        me.texture = tex;
        me.material = s.tex.empty() || s.tex[0] == 0xffff ? "untextured" : "tex_" + std::to_string(s.tex[0]);
        std::map<std::array<int, 4>, uint32_t> seen;
        bool hasCol = col.count > 0;
        auto vert = [&](const Corner& c) -> uint32_t {
            std::array<int, 4> key = { c.pos, c.nrm, c.uv, c.col };
            auto it = seen.find(key);
            if (it != seen.end()) return it->second;
            float p[3] = { 0, 0, 0 }, nn[3] = { 0, 1, 0 };
            if (c.pos >= 0 && (uint32_t)c.pos < pos.count) {
                const uint8_t* q = pos.data + c.pos * 12;
                float o[3] = { 0, 0, 0 };
                if (offset) { o[0] = offset[0]; o[1] = offset[1]; o[2] = offset[2]; }
                toTool(rf(q) + o[0], rf(q + 4) + o[1], rf(q + 8) + o[2], p);
            }
            if (c.nrm >= 0 && (uint32_t)c.nrm < nrm.count) {
                const uint8_t* q = nrm.data + c.nrm * 12;
                normalToTool(rf(q), rf(q + 4), rf(q + 8), nn);
            }
            float u = 0, v = 0;
            if (c.uv >= 0 && (uint32_t)c.uv < uv.count) {
                u = rf(uv.data + c.uv * 8);
                v = rf(uv.data + c.uv * 8 + 4);
            }
            me.positions.insert(me.positions.end(), { p[0], p[1], p[2] });
            me.normals.insert(me.normals.end(), { nn[0], nn[1], nn[2] });
            me.uvs.insert(me.uvs.end(), { u, v });
            if (hasCol) {
                float rgba[4] = { 1, 1, 1, 1 };
                if (c.col >= 0 && (uint32_t)c.col < col.count) {
                    const uint8_t* q = col.data + c.col * col.comps;
                    for (int k = 0; k < col.comps && k < 4; ++k) rgba[k] = q[k] / 255.0f;
                }
                me.colors.insert(me.colors.end(), { rgba[0], rgba[1], rgba[2], rgba[3] });
            }
            uint32_t idx = (uint32_t)(me.positions.size() / 3 - 1);
            seen[key] = idx;
            return idx;
        };
        for (const auto& poly : s.polys) {
            if (poly.size() < 3) continue;
            // a triangle strip; the axis swap turns the winding round
            for (size_t k = 0; k + 2 < poly.size(); ++k) {
                uint32_t a = vert(poly[k]), b = vert(poly[k + 1]), c = vert(poly[k + 2]);
                if (k & 1) me.indices.insert(me.indices.end(), { a, b, c });
                else me.indices.insert(me.indices.end(), { a, c, b });
            }
        }
        ++si;
        if (me.indices.empty()) continue;
        for (int k = 0; k < 3; ++k) { me.bboxMin[k] = 1e30f; me.bboxMax[k] = -1e30f; }
        for (size_t i = 0; i + 2 < me.positions.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                me.bboxMin[k] = std::min(me.bboxMin[k], me.positions[i + k]);
                me.bboxMax[k] = std::max(me.bboxMax[k], me.positions[i + k]);
            }
        bool have = false;
        for (const Material& x : m.materials) if (x.name == me.material) have = true;
        if (!have) {
            Material mt;
            mt.name = me.material;
            mt.diffuse = me.texture;
            m.materials.push_back(mt);
        }
        m.meshes.push_back(std::move(me));
    }
}

// ---- 0x61: one mesh ----
Model loadMesh61(const std::string& path, const Bytes& data, const AssetSource& src) {
    Model m;
    Reader r{ data.data(), data.size() };
    if (r.u16() != 0x61) { m.warnings.push_back("not a GT Racing mesh"); return m; }
    uint16_t nv = r.u16();
    r.u16();
    uint16_t ns = r.u16();
    r.q = 24;
    // Asphalt 5 meshes carry a longer header (bounds and a pivot) before
    // the attribute list, which starts with the positions: 09 01 04 00
    if (data.size() > 28 && data[24] != 9) {
        for (size_t q = 8; q + 4 < data.size() && q < 160; ++q)
            if (data[q] == 9 && data[q + 1] == 1 && data[q + 2] == 4 && data[q + 3] == 0) { r.q = q; break; }
    }
    auto attrs = readAttrs(r);
    std::set<int> has;
    int colSize = 1;
    for (auto& a : attrs) { has.insert(a.first); if (a.first == 11) colSize = a.second; }
    Stream pos, nrm, uv, uv2, col;
    pos.data = data.data() + r.q; pos.count = nv; r.need((size_t)nv * 12); r.q += (size_t)nv * 12;
    auto stream = [&](Stream& s, int comps, int bytesEach) {
        s.count = r.u16();
        s.data = data.data() + r.q;
        s.comps = comps;
        size_t k = (size_t)s.count * comps * bytesEach;
        if (r.need(k)) r.q += k;
    };
    if (has.count(10)) stream(nrm, 3, 4);
    if (has.count(13)) stream(uv, 2, 4);
    if (has.count(14)) stream(uv2, 2, 4);
    if (has.count(11)) { stream(col, colSize == 1 ? 3 : 4, 1); col.bytes = true; }
    if (!r.ok) { m.warnings.push_back("the mesh's vertex data runs past its end"); return m; }
    std::vector<std::pair<int, int>> lay;
    int na = r.u8();
    for (int k = 0; k < na; ++k) { int a = r.u8(), t = r.u8(); lay.push_back({ a, t }); }
    Part part;
    part.name = stripExtension(baseName(path));
    for (uint16_t s = 0; s < ns && r.ok; ++s) {
        Section sec;
        r.u8();
        int nt = r.u8();
        for (int k = 0; k < nt; ++k) sec.tex.push_back((uint16_t)r.u32());
        uint32_t len = r.u32();
        if (!r.ok || !readPolys(r, len, lay, sec.polys)) { r.ok = false; break; }
        part.secs.push_back(std::move(sec));
    }
    if (!r.ok) { m.warnings.push_back("the mesh's polygons could not be read"); return m; }
    buildMeshes(m, "", part, pos, nrm, uv, col, src);
    m.valid = !m.meshes.empty();
    if (!m.valid) m.warnings.push_back("the mesh has no polygons");
    return m;
}

// ---- 0x65: a model of named parts sharing one set of vertex streams ----
Model loadModel65(const std::string& path, const Bytes& data, const AssetSource& src,
                  std::vector<std::string>* report) {
    (void)path;
    Model m;
    Reader r{ data.data(), data.size() };
    uint16_t type = r.u16();
    // 0x62: Ferrari GT's cars, the same without the parts' names
    bool bare = type == 0x62;
    if (type != 0x65 && !bare) { m.warnings.push_back("not a GT Racing model"); return m; }
    readAttrs(r);
    // materials: u16 count; each { u16 flags; u16 texture; f32; extra }, the
    // extra u16s set by the flags (Asphalt 5 scenery: 1 -> one, 7 -> five;
    // layered / light-mapped surfaces)
    uint32_t nm = r.u16();
    if (nm > 256) { m.warnings.push_back("unexpected material count"); return m; }
    for (uint32_t k = 0; k < nm; ++k) {
        int fl = r.u16();
        r.u16();
        r.f32();
        int extra = bare ? 0 : (fl & 1) + ((fl & 2) ? 2 : 0) + ((fl & 4) ? 2 : 0);
        for (int x = 0; x < extra; ++x) r.u16();
    }
    uint32_t partCount = r.u8();
    std::vector<std::pair<int, int>> pairs;
    int na = r.u8();
    for (int k = 0; k < na; ++k) { int a = r.u8(), t = r.u8(); pairs.push_back({ a, t }); }
    // the parts with their polygons
    std::vector<Part> parts;
    auto isName = [&](size_t q) {
        if (q >= r.n) return false;
        size_t L = r.d[q];
        if (L < 2 || q + 1 + L >= r.n || r.d[q + 1 + L] != 0) return false;
        for (size_t i = 0; i < L; ++i) if (r.d[q + 1 + i] < 32 || r.d[q + 1 + i] > 126) return false;
        return true;
    };
    std::map<int, uint32_t> maxIdx;
    // the order of a Ferrari GT car's parts (Asphalt 5's cars keep it, named)
    static const char* const ferrariParts[] = { "0001_body", "0002_lod", "0003_Wheel_FL", "0004_Wheel_FR", "0005_Wheel_BL", "0006_Wheel_BR",
        "0007_plane_FL", "0008_plane_FR", "0009_plane_BL", "0010_plane_BR", "stop_lights_off", "shadow", "interior_box", "head_lights_off",
        "stop_glow", "head_glow", "head_cone", "stop_lights_on", "head_lights_on" };
    while (r.ok && (bare ? parts.size() < partCount : isName(r.q))) {
        size_t save = r.q;
        Part part;
        if (bare) {
            part.name = partCount == 19 ? ferrariParts[parts.size()] : "part_" + std::to_string(parts.size());
        } else {
            size_t L = r.u8();
            part.name.assign((const char*)r.d + r.q, L);
            r.q += L + 1;
        }
        uint16_t ns = r.u16();
        r.u8();
        int npr = r.u8();
        std::map<int, int> ov;
        for (int k = 0; k < npr; ++k) { int a = r.u8(), t = r.u8(); ov[a] = t; }
        std::vector<std::pair<int, int>> lay;
        for (auto& p : pairs) {
            int t = ov.count(p.first) ? ov[p.first] : p.second;
            if (t) lay.push_back({ p.first, t });
        }
        bool ok = ns > 0 && ns < 256;
        for (uint16_t s = 0; s < ns && ok; ++s) {
            Section sec;
            r.u16();
            r.u8();
            int nt = r.u8();
            for (int k = 0; k < nt; ++k) sec.tex.push_back(r.u16());
            r.f32();
            int bones = r.u8();
            for (int k = 0; k < bones; ++k) r.u16();
            uint32_t len = r.u32();
            if (!r.ok || !readPolys(r, len, lay, sec.polys)) { ok = false; break; }
            for (auto& poly : sec.polys)
                for (auto& c : poly) {
                    maxIdx[9] = std::max(maxIdx[9], (uint32_t)(c.pos + 1));
                    maxIdx[10] = std::max(maxIdx[10], (uint32_t)(c.nrm + 1));
                    maxIdx[11] = std::max(maxIdx[11], (uint32_t)(c.col + 1));
                    maxIdx[13] = std::max(maxIdx[13], (uint32_t)(c.uv + 1));
                    maxIdx[14] = std::max(maxIdx[14], (uint32_t)(c.uv2 + 1));
                }
            part.secs.push_back(std::move(sec));
        }
        if (!ok) { r.q = save; r.ok = true; break; }
        parts.push_back(std::move(part));
    }
    if (parts.empty()) { m.warnings.push_back("no parts found in the model"); return m; }
    size_t partsEnd = r.q;
    // the shared vertex streams: found by their counts, which must cover
    // every index the polygons use
    Stream pos, nrm, uv, col;
    bool found = false;
    for (size_t p = r.q; p + 2 < r.n && !found; ++p) {
        uint32_t c = r16(r.d + p);
        if (c == 0 || c < maxIdx[9]) continue;
        size_t q = p + 2 + (size_t)c * 12;
        if (q + 2 > r.n) continue;
        uint32_t cc = r16(r.d + q);
        if (cc < maxIdx[11]) continue;
        size_t q2 = q + 2 + (size_t)cc * 3;
        if (q2 + 16 > r.n) continue;
        uint32_t uvc[8], sum = 0;
        for (int k = 0; k < 8; ++k) { uvc[k] = r16(r.d + q2 + k * 2); sum += uvc[k]; }
        if (uvc[0] < maxIdx[13] || uvc[1] < maxIdx[14]) continue;
        size_t q3 = q2 + 16 + (size_t)sum * 8;
        if (q3 + 4 > r.n) continue;
        uint32_t nc = r32(r.d + q3);
        if (nc < maxIdx[10] || nc > 200000 || q3 + 4 + (size_t)nc * 12 > r.n) continue;
        if (nc) {
            float x = rf(r.d + q3 + 4), y = rf(r.d + q3 + 8), z = rf(r.d + q3 + 12);
            if (std::fabs(std::sqrt(x * x + y * y + z * z) - 1.0f) > 0.05f) continue;
        }
        pos = { r.d + p + 2, c, 3, false };
        col = { r.d + q + 2, cc, 3, true };
        uv = { r.d + q2 + 16, uvc[0], 2, false };
        nrm = { r.d + q3 + 4, nc, 3, false };
        found = true;
    }
    if (!found) { m.warnings.push_back("the model's vertex data was not found"); return m; }
    // the node list (24 bytes after the parts), then the empties: smoke,
    // tyre trails, cameras. The trails say where the wheels go: the game
    // keeps the wheels at the origin and places them itself.
    std::map<std::string, std::array<float, 3>> trail;
    uint32_t nodeCount = 0;
    std::vector<std::pair<std::string, std::array<float, 3>>> emptyGame;   // the empties, game units
    {
        size_t q = partsEnd + 24;
        bool ok = q < r.n;
        uint32_t nodes = ok ? r.d[q++] : 0;
        nodeCount = nodes;
        for (uint32_t k = 0; k < nodes && ok; ++k) {
            if (bare) { q += 2; continue; }
            if (!isName(q)) { ok = false; break; }
            q += 1 + r.d[q] + 1 + 2;
        }
        uint32_t empties = ok && q < r.n ? r.d[q++] : 0;
        for (uint32_t k = 0; k < empties && ok; ++k) {
            std::string nm;
            if (bare) {
                static const char* const names[] = { "smoke_L", "smoke_R", "trail_FL", "trail_FR", "trail_BL", "trail_BR", "stoplight_L", "stoplight_R" };
                if (q + 30 > r.n) break;
                nm = empties == 8 ? names[k] : "point_" + std::to_string(k);
                q += 2;
            } else {
                if (!isName(q) || q + 1 + r.d[q] + 1 + 2 + 28 > r.n) break;
                nm.assign((const char*)r.d + q + 1, r.d[q]);
                q += 1 + r.d[q] + 1 + 2;
            }
            float g[3] = { rf(r.d + q), rf(r.d + q + 4), rf(r.d + q + 8) };
            q += 28;
            Hardpoint h;
            h.name = nm;
            toTool(g[0], g[1], g[2], h.pos);
            m.points.push_back(h);
            emptyGame.push_back({ nm, { g[0], g[1], g[2] } });
            for (const char* c : { "FL", "FR", "BL", "BR" })
                if (nm.find(std::string("trail_") + c) != std::string::npos) trail[c] = { g[0], g[1], g[2] };
        }
    }
    // each corner's wheel radius, from the wheel parts themselves
    auto corner = [](const std::string& name) -> std::string {
        for (const char* c : { "_FL", "_FR", "_BL", "_BR" }) {
            size_t at = name.rfind(c);
            if (at != std::string::npos && at + 3 == name.size()) return std::string(c + 1);
        }
        return std::string();
    };
    std::map<std::string, float> radius;
    for (const Part& part : parts) {
        std::string c = corner(part.name);
        if (c.empty() || part.name.find("Wheel") == std::string::npos) continue;
        float lo = 1e30f, hi = -1e30f;
        for (const Section& sec : part.secs)
            for (const auto& poly : sec.polys)
                for (const Corner& k : poly)
                    if (k.pos >= 0 && (uint32_t)k.pos < pos.count) {
                        float z = rf(pos.data + k.pos * 12 + 8);
                        lo = std::min(lo, z); hi = std::max(hi, z);
                    }
        if (hi > lo) radius[c] = std::max(radius[c], (hi - lo) * 0.5f);
    }
    // a part's box in the game's units
    auto boxOf = [&](const Part& part, float* mn, float* mx) {
        for (int a = 0; a < 3; ++a) { mn[a] = 1e30f; mx[a] = -1e30f; }
        for (const Section& sec : part.secs)
            for (const auto& poly : sec.polys)
                for (const Corner& k : poly)
                    if (k.pos >= 0 && (uint32_t)k.pos < pos.count)
                        for (int a = 0; a < 3; ++a) {
                            float v = rf(pos.data + k.pos * 12 + 4 * a);
                            mn[a] = std::min(mn[a], v); mx[a] = std::max(mx[a], v);
                        }
        return mx[0] >= mn[0];
    };
    // A few Asphalt 5 cars (7, 11, 14, 31 ...) have two frames: the body,
    // its lights and far model in one, the empties (trails), seats, details
    // and the glow / reflection / cone cards in another, set some way back.
    // The second is brought to the first by how far the stop-light trail is
    // behind the stop lights and the smoke behind the body, when both agree.
    float frameShift = 0;   // game units, along the car
    float frameLift = 0;    // game units, up
    float bodyTop = -1e30f;
    {
        float bMin = 1e30f, bMax = -1e30f, bLow = 1e30f;
        bodyTop = -1e30f;
        for (const Part& part : parts) {
            float a[3], b[3];
            if (lowerAscii(part.name).find("_body") == std::string::npos || !boxOf(part, a, b)) continue;
            bMin = std::min(bMin, a[1]);
            bMax = std::max(bMax, b[1]);
            bLow = std::min(bLow, a[2]);
            bodyTop = std::max(bodyTop, b[2]);
        }
        bool car = !bare && trail.size() == 4 && std::fabs(trail["FL"][0] - trail["FR"][0]) > 30;   // not a bike
        // some cars' bodies go under the ground (their frame sits lower than
        // the empties'): the wheels come down with them, leaving the usual
        // few units of clearance under the body
        if (car && bLow < 0 && bLow > -150) {
            frameLift = bLow - 9.0f;
            for (auto& t : trail) t.second[2] += frameLift;
            float o[3];
            toTool(0, 0, frameLift, o);
            for (Hardpoint& h : m.points)
                for (int k = 0; k < 3; ++k) h.pos[k] += o[k];
            if (report) report->push_back("wheels lowered " + std::to_string((int)std::lround(9.0f - bLow)) +
                                          " units with the body");
        }
        if (bMax > bMin && car) {
            float tc = 0;
            for (const auto& t : trail) tc += t.second[1] * 0.25f;
            // the wheels sit about the middle of a car: a long way off it,
            // the empties are in the other frame
            float d = tc - (bMin + bMax) * 0.5f;
            if (std::fabs(d) > 30 && std::fabs(d) < (bMax - bMin) * 0.6f) {
                frameShift = d;
                // that frame sits lower as well: its body goes under the
                // ground; the wheels come down with it, leaving the usual
                // few units of clearance under the body
                for (auto& t : trail) t.second[1] -= frameShift;
                float o[3];
                toTool(0, frameShift, 0, o);
                for (Hardpoint& h : m.points)
                    for (int k = 0; k < 3; ++k) h.pos[k] -= o[k];
                if (report) report->push_back("empties, seats and effect cards moved " +
                                              std::to_string((int)std::lround(-frameShift)) + " units to the body's frame");
            }
        }
    }
    // The trail points are where the game draws the tyre marks; on many cars
    // (GT Racing's Free+ ones: the Z3, the Focus) they are 10 - 20 cm off the
    // body's wheel arches, and a wheel there sticks out of the body. Each
    // wheel goes along the car to its arch - where the body's underside, on
    // its outer side, is highest over a wheel's length - and in, to the
    // body's side there.
    {
        bool car4 = !bare && trail.size() == 4 && std::fabs(trail["FL"][0] - trail["FR"][0]) > 30;
        std::vector<std::array<float, 3>> bp;          // the body's outline, game units
        float halfW = 0;
        for (const Part& part : parts) {
            std::string l = lowerAscii(part.name);
            if ((l.find("_body") == std::string::npos && l.find("highres") == std::string::npos) || l.find("wheel") != std::string::npos) continue;
            for (const Section& sec : part.secs)
                for (const auto& poly : sec.polys)
                    for (size_t i = 0; i < poly.size(); ++i) {
                        int a = poly[i].pos, b = poly[(i + 1) % poly.size()].pos;
                        if (a < 0 || b < 0 || (uint32_t)a >= pos.count || (uint32_t)b >= pos.count) continue;
                        for (int s = 0; s < 8; ++s) {
                            std::array<float, 3> p;
                            for (int k = 0; k < 3; ++k) {
                                float va = rf(pos.data + a * 12 + 4 * k), vb = rf(pos.data + b * 12 + 4 * k);
                                p[k] = va + (vb - va) * s / 8.0f;
                            }
                            bp.push_back(p);
                            halfW = std::max(halfW, std::fabs(p[0]));
                        }
                    }
        }
        int moved = 0;
        // Asphalt 5: the arches themselves, seen from the side. The trail
        // points of some cars (22, 40) are most of a metre off.
        bool fitted = false;
        if (car4 && path.find("_objects/models/") != std::string::npos) {
            std::vector<float> tri;
            for (const Part& part : parts) {
                std::string l = lowerAscii(part.name);
                if (l.find("_body") == std::string::npos && l.find("highres") == std::string::npos) continue;
                if (l.find("damage") != std::string::npos || l.find("wheel") != std::string::npos) continue;
                for (const Section& sec : part.secs)
                    for (const auto& poly : sec.polys)
                        for (size_t i = 2; i < poly.size(); ++i) {
                            const int c3[3] = { poly[i - 2].pos, poly[i - 1].pos, poly[i].pos };
                            bool ok = true;
                            for (int c : c3) ok = ok && c >= 0 && (uint32_t)c < pos.count;
                            if (!ok) continue;
                            for (int c : c3) {
                                const uint8_t* p = pos.data + c * 12;
                                tri.insert(tri.end(), { rf(p + 4), rf(p + 8), rf(p) });
                            }
                        }
            }
            const float yF = (trail["FL"][1] + trail["FR"][1]) * 0.5f, yB = (trail["BL"][1] + trail["BR"][1]) * 0.5f;
            const bool frontLow = yF < yB;
            const float rF = std::max(radius["FL"], radius["FR"]), rB = std::max(radius["BL"], radius["BR"]);
            const float g = (trail["FL"][2] + trail["FR"][2] + trail["BL"][2] + trail["BR"][2]) * 0.25f;
            ArchFit fit;
            if (rF > 10 && rB > 10 && fitWheelArches(tri, frontLow ? rF : rB, frontLow ? rB : rF, fit, g)) {
                fitted = true;
                for (auto& tr : trail) {
                    const int e = (tr.first[0] == 'F') == frontLow ? 0 : 1;
                    float wHalf = 0;
                    for (const Part& part : parts) {
                        if (corner(part.name) != tr.first || part.name.find("Wheel") == std::string::npos) continue;
                        float a[3], b[3];
                        if (boxOf(part, a, b)) wHalf = std::max(wHalf, (b[0] - a[0]) * 0.5f);
                    }
                    const float x = std::max(fit.side[e] - wHalf - 1.0f, fit.side[e] * 0.5f);
                    tr.second = { tr.second[0] > 0 ? x : -x, fit.at[e], fit.ground };
                }
                if (report) report->push_back("wheels fitted to the body's arches (fit " + std::to_string((int)std::lround(fit.score * 100)) + "%)");
            }
        }
        if (!fitted && car4 && bp.size() > 200 && halfW > 30) {
            float y0 = 1e30f, y1 = -1e30f;
            for (const auto& p : bp) { y0 = std::min(y0, p[1]); y1 = std::max(y1, p[1]); }
            const int nb = 200;
            std::vector<float> under(nb, 1e30f);       // lowest outer point per slice along the car
            for (const auto& p : bp)
                if (std::fabs(p[0]) > halfW * 0.55f) {
                    int i = std::min(nb - 1, std::max(0, (int)((p[1] - y0) / (y1 - y0) * nb)));
                    under[i] = std::min(under[i], p[2]);
                }
            float slice = (y1 - y0) / nb;
            for (auto& tr : trail) {
                const std::string& c = tr.first;
                float r = radius.count(c) ? radius[c] : 0;
                if (r < 10) continue;
                int win = std::max(3, (int)(1.6f * r / slice));
                int ctr = (int)((tr.second[1] - y0) / slice);
                int reach = (int)(45.0f / slice);
                float best = -1e30f;
                int bestAt = -1;
                for (int s = std::max(0, ctr - reach - win / 2); s + win <= nb && s <= ctr + reach - win / 2; ++s) {
                    float sum = 0;
                    int n = 0;
                    for (int i = s; i < s + win; ++i) if (under[i] < 1e29f) { sum += under[i]; ++n; }
                    if (n * 2 < win) continue;
                    float mean = sum / n;
                    // a hump: higher than the body on both sides of it (not
                    // the overhang of a bumper, high at one end)
                    float lsum = 0, rsum = 0;
                    int ln = 0, rn = 0, edge = win / 2;
                    for (int i = std::max(0, s - edge); i < s; ++i) if (under[i] < 1e29f) { lsum += under[i]; ++ln; }
                    for (int i = s + win; i < std::min(nb, s + win + edge); ++i) if (under[i] < 1e29f) { rsum += under[i]; ++rn; }
                    if (!ln || !rn) continue;
                    float score = mean - std::max(lsum / ln, rsum / rn);
                    if (score > best + 0.01f) { best = score; bestAt = s; }
                }
                if (bestAt < 0) continue;
                float y = y0 + (bestAt + win * 0.5f) * slice;
                // the arch must stand out over the body beside it, or there is none to fit
                if (best < r * 0.25f) continue;
                if (std::fabs(y - tr.second[1]) > 3.0f && std::fabs(y - tr.second[1]) < 45.0f) { tr.second[1] = y; ++moved; }
                // in to the body's side at the arch
                float side = 0;
                for (const auto& p : bp)
                    if (std::fabs(p[1] - y) < r && p[2] < tr.second[2] + 2 * r && (p[0] > 0) == (tr.second[0] > 0))
                        side = std::max(side, std::fabs(p[0]));
                float wHalf = 0;
                for (const Part& part : parts) {
                    if (corner(part.name) != c || part.name.find("Wheel") == std::string::npos) continue;
                    float a[3], b[3];
                    if (boxOf(part, a, b)) wHalf = std::max(wHalf, (b[0] - a[0]) * 0.5f);
                }
                if (side > 0 && wHalf > 0 && std::fabs(tr.second[0]) + wHalf > side + 1.0f) {
                    float x = std::max(side - wHalf - 1.0f, side * 0.5f);
                    tr.second[0] = tr.second[0] > 0 ? x : -x;
                }
            }
        }
        if (report && moved) report->push_back(std::to_string(moved) + " wheel(s) moved to the body's arches");
    }
    auto inBodyFrame = [](const std::string& name) {
        std::string l = lowerAscii(name);
        return l.find("_body") != std::string::npos || l.find("_lod") != std::string::npos ||
               l.find("wheel") != std::string::npos;
    };
    auto inSecondFrame = [](const std::string& name) {
        std::string l = lowerAscii(name);
        for (const char* k : { "seats", "details", "glow", "reflection", "cone" })
            if (l.find(k) != std::string::npos) return true;
        return false;
    };
    // the body's box: a trail point far outside it is not a wheel's place
    // (the bikes put their unused corners' points anywhere)
    float bodyMn[3] = { 1e30f, 1e30f, 1e30f }, bodyMx[3] = { -1e30f, -1e30f, -1e30f };
    for (const Part& part : parts) {
        std::string l = lowerAscii(part.name);
        bool skip = false;
        for (const char* k : { "wheel", "plane", "cone", "reflect", "glow", "details", "underglow" })
            if (l.find(k) != std::string::npos) skip = true;
        float a[3], b[3];
        if (skip || !boxOf(part, a, b)) continue;
        for (int k = 0; k < 3; ++k) { bodyMn[k] = std::min(bodyMn[k], a[k]); bodyMx[k] = std::max(bodyMx[k], b[k]); }
    }
    if (bodyMx[0] < bodyMn[0])
        for (int k = 0; k < 3; ++k) { bodyMn[k] = -1e30f; bodyMx[k] = 1e30f; }
    // a bike keeps its wheels where they are: its "corners" are front and
    // back on the middle line, the others unused
    bool bike = trail.count("FL") && trail.count("FR") && std::fabs(trail["FL"][0] - trail["FR"][0]) < 30;
    int placed = 0;
    // Ferrari GT's cars end with their rest pose: after the normals, 8 bytes,
    // then per node f32 xyz, f32 quaternion (the root, then the parts in order)
    const uint8_t* pose = nullptr;
    if (bare && nodeCount > parts.size() && (size_t)(nrm.data - r.d) + (size_t)nrm.count * 12 + 8 + nodeCount * 28 <= r.n)
        pose = nrm.data + (size_t)nrm.count * 12 + 8;
    for (const Part& part : parts) {
        if (pose) {
            const uint8_t* at = pose + 28 * (size_t)(&part - parts.data() + 1);
            float off[3] = { rf(at), rf(at + 4), rf(at + 8) };
            bool sane = true;
            for (float v : off) sane &= std::fabs(v) < 1000.0f;
            if (sane) {
                // a rim is on the tyre's face: a hair out, to be in front of it
                if (part.name.find("_plane_") != std::string::npos) off[0] += off[0] > 0 ? 0.4f : -0.4f;
                buildMeshes(m, "", part, pos, nrm, uv, col, src, off);
                ++placed;
                continue;
            }
        }
        std::string c = corner(part.name);
        // a bike's back corners hold the rear wheel, at the origin: it goes
        // to the back trail point (its "FR")
        if (bike && (c == "BL" || c == "BR")) c = "FR";
        auto t = trail.find(c);
        float mn[3], mx[3];
        bool inBody = false;
        if (t != trail.end()) {
            inBody = true;
            for (int a = 0; a < 3; ++a) {
                float margin = (bodyMx[a] - bodyMn[a]) * 0.1f + 1.0f;
                if (t->second[a] < bodyMn[a] - margin || t->second[a] > bodyMx[a] + margin) inBody = false;
            }
        }
        bool inPlace = false;
        if (!c.empty() && t != trail.end() && radius.count(c) && boxOf(part, mn, mx)) {
            // already where its trail point is (the bikes, some traffic):
            // the part stays as it is
            float cx = (mn[0] + mx[0]) * 0.5f, cy = (mn[1] + mx[1]) * 0.5f, cz = (mn[2] + mx[2]) * 0.5f;
            inPlace = std::fabs(cx - t->second[0]) < radius[c] && std::fabs(cy - t->second[1]) < radius[c] &&
                      (bike || std::fabs(cz - (t->second[2] + radius[c])) < radius[c] * 0.5f);
        }
        // a bike: only the wheels modelled at the origin move (Wheel_FL to the
        // front point, Wheel_BL to the back one); its Wheel_FR is the fork, in place
        bool bikeWheel = false;
        if (bike && boxOf(part, mn, mx)) {
            float sz = std::max(mx[0] - mn[0], std::max(mx[1] - mn[1], mx[2] - mn[2]));
            bikeWheel = sz > 0 && std::fabs(mn[0] + mx[0]) * 0.5f < sz * 0.25f && std::fabs(mn[1] + mx[1]) * 0.5f < sz * 0.25f &&
                        std::fabs(mn[2] + mx[2]) * 0.5f < sz * 0.25f;
        }
        if ((bike ? bikeWheel : true) && !c.empty() && t != trail.end() && radius.count(c) && (inBody || bike) && !inPlace && boxOf(part, mn, mx)) {
            // the wheel's centre goes to the trail point, a radius up; most
            // wheels sit at the origin, some rear ones already out to the side
            float off[3] = { t->second[0] - (mn[0] + mx[0]) * 0.5f, t->second[1] - (mn[1] + mx[1]) * 0.5f,
                             t->second[2] + radius[c] - (mn[2] + mx[2]) * 0.5f };
            // the rim's card (plane_FL ...) goes with its wheel, on the
            // wheel's outer face: centred in it, the tyre would hide it
            if (!bike && part.name.find("plane") != std::string::npos) {
                const std::string own = corner(part.name);
                for (const Part& w : parts) {
                    float a[3], b[3];
                    if (corner(w.name) != own || w.name.find("Wheel") == std::string::npos || !boxOf(w, a, b)) continue;
                    const float half = (b[0] - a[0]) * 0.5f, out = t->second[0] > 0 ? 1.0f : -1.0f;
                    float rel = ((mn[0] + mx[0]) - (a[0] + b[0])) * 0.5f;     // where it sits in the wheel as stored
                    if (rel * out < half * 0.25f || rel * out > half * 1.3f) rel = out * half * 0.97f;
                    off[0] += rel;
                    break;
                }
            }
            buildMeshes(m, "", part, pos, nrm, uv, col, src, off);
            ++placed;
        } else if (frameShift != 0 && inSecondFrame(part.name)) {
            float off[3] = { 0, -frameShift, 0 };
            size_t first = m.meshes.size();
            buildMeshes(m, "", part, pos, nrm, uv, col, src, off);
            // these cars' seats and cockpit details do not fit the body
            // (a roadster's cage in a coupe): kept, but under HELPERS
            std::string l = lowerAscii(part.name);
            if (frameShift != 0 && (l.find("seats") != std::string::npos || l.find("details") != std::string::npos))
                for (size_t k = first; k < m.meshes.size(); ++k) m.meshes[k].part = "helper:" + m.meshes[k].part;
        } else if (frameLift != 0 && boxOf(part, mn, mx) && mx[2] > bodyTop + 5.0f &&
                   (lowerAscii(part.name).find("seats") != std::string::npos ||
                    lowerAscii(part.name).find("details") != std::string::npos) && mn[2] <= bodyTop - 5.0f) {
            // a lowered car's seats or cockpit sticking out through the roof:
            // they do not fit this body, kept under HELPERS
            size_t first = m.meshes.size();
            buildMeshes(m, "", part, pos, nrm, uv, col, src);
            for (size_t k = first; k < m.meshes.size(); ++k) m.meshes[k].part = "helper:" + m.meshes[k].part;
        } else if (frameLift != 0 && !inBodyFrame(part.name) && boxOf(part, mn, mx) && mn[2] > bodyTop - 5.0f) {
            // a lowered car's lights and cards left above the roof come down
            // with the body
            float off[3] = { 0, 0, frameLift };
            buildMeshes(m, "", part, pos, nrm, uv, col, src, off);
        } else if (boxOf(part, mn, mx) && lowerAscii(part.name).find("_int") != std::string::npos && mn[2] < -15.0f) {
            // a cockpit view's seats and trim made in another frame (the Focus's,
            // under the ground): kept, but under HELPERS
            size_t first = m.meshes.size();
            buildMeshes(m, "", part, pos, nrm, uv, col, src);
            for (size_t k = first; k < m.meshes.size(); ++k) m.meshes[k].part = "helper:" + m.meshes[k].part;
        } else {
            buildMeshes(m, "", part, pos, nrm, uv, col, src);
        }
    }
    if (report && placed) report->push_back(std::to_string(placed) + (pose ? " part(s) placed by the car's rest pose" : " wheel part(s) placed at the tyre-trail points"));
    if (report)
        report->push_back(std::to_string(parts.size()) + " part(s), " + std::to_string(pos.count) + " positions at " +
                          std::to_string(pos.data - r.d) + ", parts end " + std::to_string(r.q));
    // Asphalt 5 cars name their parts by role, not by detail level: the
    // body, wheels and lights-off set are the car, "_lod" is the far model,
    // "damage_*" the dented panels swapped in on a crash, and the lit /
    // glow / reflection shells only show in some game states.
    // GT Racing's cars: parts left for the game to place (the stop lights at
    // the origin), cockpit parts in another frame, under the ground: helpers
    if (path.find("_objects/models/") == std::string::npos && path.find("objects.ba5/models/") != std::string::npos) {
        for (Mesh& me : m.meshes) {
            if (me.part.compare(0, 7, "helper:") == 0) { me.part = me.part.substr(7); me.lod = "HELPERS"; continue; }
            std::string n = lowerAscii(me.part);
            if (n.find("wheel") != std::string::npos || me.lod == "HELPERS") continue;
            float lo = 1e30f, hi = -1e30f;
            for (size_t i = 1; i < me.positions.size(); i += 3) { lo = std::min(lo, me.positions[i]); hi = std::max(hi, me.positions[i]); }
            if (lo < -0.15f && hi < 0.6f) me.lod = "HELPERS";
        }
    }
    if (path.find("_objects/models/") != std::string::npos || bare) {
        for (Mesh& me : m.meshes) {
            if (me.part.compare(0, 7, "helper:") == 0) { me.part = me.part.substr(7); me.lod = "HELPERS"; continue; }
            std::string n = lowerAscii(me.part);
            auto has = [&](const char* k) { return n.find(k) != std::string::npos; };
            // the rims: the wheel parts are only the tyre, the disc and the
            // caliper. (One with no picture of its own would be a grey disc.)
            if (has("_plane_") && (bare || !me.texture.empty())) me.lod = "LOD0";
            else if (has("damage")) me.lod = "DAMAGE";
            else if (has("interior_box")) me.lod = "HELPERS";
            else if (has("_lod")) me.lod = "LOD1";
            else if (has("_on") || has("glow") || has("cone") || has("reflect") || has("underglow") || has("_plane_") ||
                     has("_brake") || has("_all") || has("shadow") || has("_box"))
                me.lod = "HELPERS";
            else me.lod = "LOD0";
        }
        // the paint: Asphalt 5 keys it magenta in the car's texture and
        // colours it in the game; each car gets a colour of its own here
        {
            static const uint32_t kPaint[] = { 0xC81414, 0xF0BE00, 0x1446C8, 0xF06E00, 0xE6E6E6,
                                               0x19191C, 0x1E8C3C, 0xAAAFB4, 0x7814B4, 0x00A0B4 };
            std::string stem = baseName(path);
            int id = atoi(stem.c_str());
            uint32_t rgb = kPaint[(id > 0 ? id - 1 : 0) % (sizeof(kPaint) / sizeof(kPaint[0]))];
            if (stem.find("_body") != std::string::npos || stem.find("_car_") != std::string::npos)   // cars, bikes, traffic
                for (Mesh& me : m.meshes)
                    if (!me.texture.empty() && me.texture[0] != '#') me.texture = paintTextureRef(me.texture, rgb);
        }
        // the traffic and the police: no trail points, every wheel at the origin
        if (!bare && trail.size() < 4)
            placeOriginWheels(m, 2, [](const Mesh& me) { return me.lod == "LOD0" && lowerAscii(me.part).find("_body") != std::string::npos; },
                              false, report, 0.0f);
        // a part far away from the body (a bike's leftover detail two metres
        // up) is not drawn with the vehicle: under HELPERS
        float bmn[3] = { 1e30f, 1e30f, 1e30f }, bmx[3] = { -1e30f, -1e30f, -1e30f };
        for (const Mesh& me : m.meshes)
            if (lowerAscii(me.part).find("_body") != std::string::npos)
                for (size_t i = 0; i + 2 < me.positions.size(); i += 3)
                    for (int a = 0; a < 3; ++a) {
                        bmn[a] = std::min(bmn[a], me.positions[i + a]);
                        bmx[a] = std::max(bmx[a], me.positions[i + a]);
                    }
        if (bmx[0] >= bmn[0]) {
            float size = std::max({ bmx[0] - bmn[0], bmx[1] - bmn[1], bmx[2] - bmn[2] });
            for (Mesh& me : m.meshes) {
                if (me.lod == "HELPERS" || me.positions.empty()) continue;
                float c[3] = { 0, 0, 0 };
                size_t n = me.positions.size() / 3;
                for (size_t i = 0; i < n; ++i) for (int a = 0; a < 3; ++a) c[a] += me.positions[i * 3 + a] / n;
                bool far = false;
                for (int a = 0; a < 3; ++a)
                    if (c[a] < bmn[a] - size * 0.75f || c[a] > bmx[a] + size * 0.75f) far = true;
                if (far) me.lod = "HELPERS";
            }
        }
    }
    m.valid = !m.meshes.empty();
    return m;
}


// ---- a track's layout: "RDVER" in the track's .ba2 ----
//   "RDVER", u8 5, u8 0, u8 3, u16 count, u16 count, u16 0, then per piece
//   u32 mesh id, f32 xyz position, f32 xyzw rotation, u8 flags, u32 sector,
//   u8 n, n x u32 (the sectors it is seen from). The pieces are the .mesh
//   resources of the object packs; the layout puts them where they belong.
bool isGtrTrackLayout(const uint8_t* d, size_t n) {
    return d && n > 14 && memcmp(d, "RDVER", 5) == 0;
}

Model loadTrackLayout(const std::string& path, const Bytes& data, const AssetSource& src,
                      std::vector<std::string>* report) {
    Model out;
    // Ferrari GT's scenes: u16 count, then u16 mesh id, position, rotation, u8 flags
    bool ferrari = path.find("sceneslib.bar/") != std::string::npos;
    if (!ferrari && !isGtrTrackLayout(data.data(), data.size())) { out.warnings.push_back("not a track layout"); return out; }
    Reader r{ data.data(), data.size() };
    r.q = ferrari ? 0 : 8;
    uint16_t count = r.u16();
    if (!ferrari) r.q = 14;
    struct Piece { uint32_t id; float p[3], q[4]; int flags; };
    std::vector<Piece> pieces;
    for (uint16_t i = 0; i < count && r.ok; ++i) {
        Piece pc;
        pc.id = ferrari ? r.u16() : r.u32();
        r.need(28);
        if (!r.ok) break;
        for (int k = 0; k < 3; ++k) { pc.p[k] = rf(data.data() + r.q); r.q += 4; }
        for (int k = 0; k < 4; ++k) { pc.q[k] = rf(data.data() + r.q); r.q += 4; }
        pc.flags = r.u8();
        if (ferrari) {
            if (r.ok) pieces.push_back(pc);
            continue;
        }
        r.u32();
        int nv = r.u8();
        r.need((size_t)nv * 4);
        if (r.ok) r.q += (size_t)nv * 4;
        if (r.ok) pieces.push_back(pc);
    }
    if (pieces.empty()) { out.warnings.push_back("the layout lists no pieces"); return out; }

    // the folder of packs this layout is in: the pieces are found from there
    std::string root = path;
    size_t ba = root.find(".ba2/");
    if (ba != std::string::npos) {
        size_t slash = root.rfind('/', ba);
        root = slash == std::string::npos ? std::string() : root.substr(0, slash + 1);
    } else if (ferrari) {
        root = root.substr(0, root.find("sceneslib.bar/"));
    } else {
        root.clear();
    }
    std::map<uint32_t, Model> cache;
    std::map<std::string, size_t> byTexture;     // one mesh per texture
    size_t placed = 0, missing = 0;
    std::set<uint32_t> missingIds;
    for (const Piece& pc : pieces) {
        auto it = cache.find(pc.id);
        if (it == cache.end()) {
            Model pm;
            std::string sub = std::to_string(pc.id / 1000 * 1000) + "/" + std::to_string(pc.id) + ".mesh";
            for (const char* pack : { "objectshires.ba5/", "objects.ba5/", "objectslib.bar/" }) {
                if (ferrari != (std::string(pack) == "objectslib.bar/")) continue;
                std::string want = root + pack + sub, found;
                Bytes b;
                if (src.read && src.read(want, b)) found = want;
                else if (src.find) {
                    found = src.find(std::string(pack) + sub);
                    if (found.empty() || !src.read || !src.read(found, b)) found.clear();
                }
                if (found.empty()) continue;
                pm = loadMesh61(found, b, src);
                if (pm.valid) break;
            }
            it = cache.emplace(pc.id, std::move(pm)).first;
        }
        const Model& pm = it->second;
        if (!pm.valid) { ++missing; missingIds.insert(pc.id); continue; }
        // the rotation, in the game's axes, turned into the tool's:
        // A = M R M with M the axis swap (x -> -x, y <-> z)
        float x = pc.q[0], y = pc.q[1], z = pc.q[2], w = pc.q[3];
        float R[3][3] = {
            { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
            { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
            { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) } };
        const float M[3][3] = { { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } };
        float T[3][3] = {}, A[3][3] = {};
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) T[i][j] += M[i][k] * R[k][j];
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) A[i][j] += T[i][k] * M[k][j];
        float off[3];
        toTool(pc.p[0], pc.p[1], pc.p[2], off);
        for (const Mesh& src0 : pm.meshes) {
            // flag 7: the big boxes round the track's sectors (visibility
            // volumes) - helpers, off unless asked for
            std::string lod = pc.flags == 7 && !ferrari ? std::string("HELPERS") : src0.lod;
            std::string key = src0.texture + "|" + lod;
            auto bt = byTexture.find(key);
            if (bt == byTexture.end()) {
                Mesh nm;
                nm.name = src0.texture.empty() ? "untextured" : stripExtension(baseName(src0.texture));
                nm.part = nm.name;
                nm.lod = lod;
                nm.texture = src0.texture;
                nm.material = src0.material;
                out.meshes.push_back(std::move(nm));
                bt = byTexture.emplace(key, out.meshes.size() - 1).first;
            }
            Mesh& dst = out.meshes[bt->second];
            uint32_t base = (uint32_t)(dst.positions.size() / 3);
            size_t nvx = src0.positions.size() / 3;
            for (size_t v = 0; v < nvx; ++v) {
                const float* p = &src0.positions[v * 3];
                for (int i = 0; i < 3; ++i) dst.positions.push_back(A[i][0] * p[0] + A[i][1] * p[1] + A[i][2] * p[2] + off[i]);
                if (src0.normals.size() >= (v + 1) * 3) {
                    const float* n = &src0.normals[v * 3];
                    for (int i = 0; i < 3; ++i) dst.normals.push_back(A[i][0] * n[0] + A[i][1] * n[1] + A[i][2] * n[2]);
                } else {
                    dst.normals.insert(dst.normals.end(), { 0, 1, 0 });
                }
                if (src0.uvs.size() >= (v + 1) * 2) dst.uvs.insert(dst.uvs.end(), { src0.uvs[v * 2], src0.uvs[v * 2 + 1] });
                else dst.uvs.insert(dst.uvs.end(), { 0, 0 });
                if (!src0.colors.empty() && src0.colors.size() >= (v + 1) * 4)
                    dst.colors.insert(dst.colors.end(), src0.colors.begin() + v * 4, src0.colors.begin() + v * 4 + 4);
                else
                    dst.colors.insert(dst.colors.end(), { 1, 1, 1, 1 });
            }
            for (uint32_t ix : src0.indices) dst.indices.push_back(base + ix);
        }
        ++placed;
    }
    // vertex colours only where some piece had them
    for (Mesh& me : out.meshes) {
        bool any = false;
        for (size_t i = 0; i < me.colors.size() && !any; ++i) any = me.colors[i] != 1.0f;
        if (!any) me.colors.clear();
        for (int k = 0; k < 3; ++k) { me.bboxMin[k] = 1e30f; me.bboxMax[k] = -1e30f; }
        for (size_t i = 0; i + 2 < me.positions.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                me.bboxMin[k] = std::min(me.bboxMin[k], me.positions[i + k]);
                me.bboxMax[k] = std::max(me.bboxMax[k], me.positions[i + k]);
            }
    }
    out.valid = !out.meshes.empty();
    out.scene = out.valid;
    if (report) {
        report->push_back(std::string(ferrari ? "Ferrari GT track: " : "GT Racing track layout: ") + std::to_string(pieces.size()) + " piece(s), " +
                          std::to_string(cache.size()) + " different meshes");
        report->push_back(std::to_string(placed) + " placed, " + std::to_string(out.meshes.size()) +
                          " mesh(es) after merging by texture");
        if (missing) report->push_back(std::to_string(missing) + " piece(s) whose mesh is not in this .obb (" +
                                       std::to_string(missingIds.size()) + " ids)");
    }
    if (missing && !out.valid) out.warnings.push_back("none of the layout's meshes are in this .obb");
    return out;
}

} // namespace

Model loadGtrModel(const std::string& path, const Bytes& data, const AssetSource& src,
                   std::vector<std::string>* report) {
    if (isA5TrackPath(path)) return loadA5Track(path, src, report);
    if (data.size() > 2 && (data[0] == 0x65 || data[0] == 0x62) && data[1] == 0 && path.find("sceneslib.bar/") == std::string::npos) return loadModel65(path, data, src, report);
    if (path.find("sceneslib.bar/") != std::string::npos || isGtrTrackLayout(data.data(), data.size())) return loadTrackLayout(path, data, src, report);
    return loadMesh61(path, data, src);
}

} // namespace gt

namespace gt {

// a name for a model resource: its first part's name ("950_menutrack"), or
// what its parts say it is (a car, the steering wheel)
std::string gtrModelLabel(const uint8_t* d, size_t n, uint32_t id) {
    std::string s((const char*)d, std::min<size_t>(n, 4096));
    if (s.find(std::string("0001_Body\0", 10)) != std::string::npos) return "car";
    if (s.find("_Wheel") != std::string::npos && s.find("_Hand") != std::string::npos) return "steering_wheel";
    std::string ids = std::to_string(id) + "_";
    size_t at = s.find(ids);
    if (at != std::string::npos) {
        size_t e = s.find('\0', at);
        if (e != std::string::npos && e - at < 64) return s.substr(at + ids.size(), e - at - ids.size());
    }
    // else its first part's own name ("800_garage" -> garage)
    for (size_t q = 40; q + 4 < s.size(); ++q) {
        size_t L = (uint8_t)s[q];
        if (L < 4 || q + 1 + L >= s.size() || s[q + 1 + L] != '\0') continue;
        std::string nm = s.substr(q + 1, L);
        size_t u = nm.find('_');
        bool ok = u != std::string::npos && u > 0 && u + 1 < nm.size();
        for (size_t i = 0; ok && i < u; ++i) ok = isdigit((unsigned char)nm[i]) != 0;
        for (char c : nm) if (c < 32 || c > 126) ok = false;
        if (ok) return nm.substr(u + 1);
    }
    return "model";
}

} // namespace gt
