// gt_aoverdrive.cpp - Asphalt Overdrive (Android)
//
// The game's data are zip archives (.dcmp, a few bytes in front of each):
// models.dcmp, textures.dcmp, levels.dcmp, and one per car in dlcs/.
//
// A file may be packed:  "\0w", varint unpacked size, varint packed size,
// one LZ4 block. Unpacked, a texture is a PVR v3 file or a Targa; a model
// (.pig) is:
//
//   u32 100, u16 node count
//   per node:  u32 100, u16 length + name, u8 type, u16 parent,
//              f32 position[3], rotation[4] (x y z w), scale[3], radius, u16
//   u8, u16 entry count
//   per entry: u32 100, u32 node, u16 level count
//     per level: u8 level, u32 100, u16, f32 box[6], u16 part count
//       per part: u32 100, u32 flags, u32 attributes, f32[3], u16 vertices,
//                 u32 indices, u16 length + material, u16 shader,
//                 6 x (u16 length + texture, u16), u8, u32 block size, block
//
// The block: per attribute (bits of `attributes`, lowest first) u16 n,
// n bytes of padding, the data; then the same for the u16 indices.
//   bit 0 position f32 x3     bit 1 normal s8 x4      bit 2/3 tangent, binormal
//   bit 6 colour u8 x4        bits 7, 8, 9 uv sets: s16 x2 / 32768 when flags
//   has 0x40 / 0x80 / 0x100, else f32 x2;  bits 4, 5, 10: 4 bytes, not used
// Z is up, the car faces -Y, metres.
//
// Asphalt Xtreme writes the same file, but after the u8 that ends a part's
// header: zeros to a 16-byte boundary, u32 0, u8 packed (1), u32 packed size,
// u32 plain size, one LZ4 block. Unpacked, the streams follow one another
// with no padding (bits 1 - 6 and 10: 4 bytes, the uv sets as above), then the
// indices, each the one before plus an s16. A skinned part has two streams
// more (u8 x4 bone, u8 x4 weight / 255) and, after its block, u16, u16 bones,
// u32 0, a packed block the same way: per bone a box (6 floats) and its node
// (u16, twice), then per bone the inverse bind matrix (16 floats, columns).
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <map>

namespace gt {

static bool readVarint(const uint8_t* d, size_t n, size_t& p, uint64_t& v) {
    v = 0;
    for (int shift = 0; p < n && shift < 64; shift += 7) {
        uint8_t b = d[p++];
        v |= (uint64_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}

bool isAoPacked(const uint8_t* d, size_t n) {
    // "\0w": LZ4; "\0u": LZMA (the menus' pictures)
    if (!d || n < 6 || d[0] != 0 || (d[1] != 0x77 && d[1] != 0x75)) return false;
    size_t p = 2;
    uint64_t us, cs;
    return readVarint(d, n, p, us) && readVarint(d, n, p, cs) && us > 0 && us < (512u << 20) && p + cs <= n + 8;
}

bool aoUnpack(const uint8_t* d, size_t n, Bytes& out) {
    size_t p = 2;
    uint64_t us, cs;
    if (!isAoPacked(d, n) || !readVarint(d, n, p, us) || !readVarint(d, n, p, cs)) return false;
    size_t take = std::min<size_t>((size_t)cs, n - p);
    if (d[1] == 0x75) return lzmaAloneDecode(d + p, take, out, (size_t)us) && out.size() == us;
    return lz4DecompressBlock(d + p, take, (size_t)us, out) && out.size() == us;
}

bool isAoModelPath(const std::string& path) { return lowerAscii(extensionOf(path)) == "pig"; }

namespace {

struct Rd {
    const uint8_t* d;
    size_t n, p = 0;
    bool ok = true;
    bool need(size_t k) { if (p + k > n) ok = false; return ok; }
    uint8_t u8() { if (!need(1)) return 0; return d[p++]; }
    uint16_t u16() { if (!need(2)) return 0; uint16_t v = (uint16_t)(d[p] | (d[p + 1] << 8)); p += 2; return v; }
    uint32_t u32() {
        if (!need(4)) return 0;
        uint32_t v = (uint32_t)d[p] | ((uint32_t)d[p + 1] << 8) | ((uint32_t)d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24);
        p += 4;
        return v;
    }
    float f32() { uint32_t v = u32(); float f; memcpy(&f, &v, 4); return f; }
    std::string str() {
        uint16_t L = u16();
        if (!need(L)) return std::string();
        std::string s((const char*)d + p, L);
        p += L;
        return s;
    }
};

struct PigNode {
    std::string name;
    int parent = -1;
    float t[3], q[4], s[3];
};

// game (x, y, z) Z up, front -Y  ->  tool (-x, z, y) Y up, front -Z
inline void toTool(const float* g, float* o) { o[0] = -g[0]; o[1] = g[2]; o[2] = g[1]; }

struct M4 { float m[16]; };   // column-major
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
M4 trs(const PigNode& n) {
    // the rotation is stored the other way round (its conjugate)
    float x = -n.q[0], y = -n.q[1], z = -n.q[2], w = n.q[3];
    float l = std::sqrt(x * x + y * y + z * z + w * w);
    if (l > 1e-8f) { x /= l; y /= l; z /= l; w /= l; } else { x = y = z = 0; w = 1; }
    float R[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                   2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                   2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) };
    M4 r = ident();
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) {
            float sc = std::fabs(n.s[col]) > 1e-12f ? n.s[col] : 1.0f;
            r.m[col * 4 + row] = R[row * 3 + col] * sc;
        }
    r.m[12] = n.t[0]; r.m[13] = n.t[1]; r.m[14] = n.t[2];
    return r;
}

bool isHelperPart(const std::string& node, const std::string& mat) {
    std::string a = lowerAscii(node + " " + mat);
    for (const char* k : { "shadow", "particle", "lensflare", "collision", "dummy", "_rfx" })
        if (a.find(k) != std::string::npos) return true;
    return false;
}

// Asphalt Xtreme: the uv set the textures use
constexpr int kXtremeUv = 7;

// Asphalt Xtreme's cars name a few textures after another class of the same
// car ("Car_Monster_Porsche_911_SC_glows.tga" in the rally 911): the same
// picture under the other class names
std::string xtremeTextureFallback(const std::string& tex, const AssetSource& src) {
    std::string l = lowerAscii(tex);
    // a car with liveries only: the body takes the first
    size_t occ = l.rfind("_occ.");
    if (occ != std::string::npos)
        for (const char* lv : { "_livery01", "_livery_01", "01", "_01" }) {
            std::string f = src.find(tex.substr(0, occ) + lv + tex.substr(occ));
            if (!f.empty()) return f;
        }
    if (l.compare(0, 4, "car_") != 0) return std::string();
    size_t u = l.find('_', 4);
    if (u == std::string::npos) return std::string();
    std::string rest = tex.substr(u);
    for (const char* cls : { "rally", "monster", "buggy", "truck", "baja", "sport", "suv", "pickup" }) {
        std::string f = src.find(std::string("car_") + cls + rest);
        if (!f.empty()) return f;
    }
    return std::string();
}

} // namespace

Model loadPig(const std::string& path, const Bytes& raw, const AssetSource& src, std::vector<std::string>* report) {
    Model m;
    Bytes unpacked;
    const Bytes* use = &raw;
    if (isAoPacked(raw.data(), raw.size())) {
        if (!aoUnpack(raw.data(), raw.size(), unpacked)) { m.warnings.push_back("the LZ4 block did not unpack"); return m; }
        use = &unpacked;
    }
    const Bytes& d = *use;
    Rd r{ d.data(), d.size() };
    if (r.u32() != 100) { m.warnings.push_back("not an Asphalt Overdrive model (.pig version 100)"); return m; }
    uint16_t nn = r.u16();
    std::vector<PigNode> nodes;
    for (uint16_t i = 0; i < nn && r.ok; ++i) {
        PigNode nd;
        r.u32();
        nd.name = r.str();
        r.u8();
        uint16_t par = r.u16();
        nd.parent = par == 0xFFFF ? -1 : par;
        for (float& v : nd.t) v = r.f32();
        for (float& v : nd.q) v = r.f32();
        for (float& v : nd.s) v = r.f32();
        r.f32();
        r.u16();
        nodes.push_back(nd);
    }
    if (!r.ok) { m.warnings.push_back("the node list runs past the end"); return m; }
    // world matrices, parents first
    std::vector<M4> world(nodes.size(), ident());
    std::vector<int> state(nodes.size(), 0);
    std::function<const M4&(int)> worldOf = [&](int i) -> const M4& {
        if (state[i] == 2) return world[i];
        if (state[i] == 1) return world[i];       // a loop: stop
        state[i] = 1;
        M4 local = trs(nodes[i]);
        int p = nodes[i].parent;
        world[i] = p >= 0 && p < (int)nodes.size() && p != i ? mul(worldOf(p), local) : local;
        state[i] = 2;
        return world[i];
    };
    for (size_t i = 0; i < nodes.size(); ++i) worldOf((int)i);
    // the empties: every node that carries no mesh, placed
    r.u8();
    uint16_t entries = r.u16();
    std::vector<uint8_t> hasMesh(nodes.size(), 0);
    int parts = 0;
    std::vector<std::string> slots;     // the part being read: its twelve pictures
    bool xtreme = false;    // a part in Asphalt Xtreme's packed layout
    bool a8 = false;        // ... its blocks packed with zstd: Asphalt 8
    // Asphalt 8's body paint: a colour of the game's kind, the same for a car
    // each time
    char a8Paint[8];
    {
        static const uint32_t pal[] = { 0xB01818, 0x1C3F94, 0xE8B000, 0x1E7A34, 0xD85A10, 0x202226,
                                        0xC8CCD2, 0x6A2C8C, 0x2A9AC8, 0x8A1020 };
        uint32_t h = 2166136261u;
        for (char ch : lowerAscii(baseName(path))) { h ^= (uint8_t)ch; h *= 16777619u; }
        snprintf(a8Paint, sizeof(a8Paint), "%06X", (unsigned)pal[h % (sizeof(pal) / sizeof(pal[0]))]);
    }
    std::map<std::string, std::string> texOf;
    // the trims' tints are for vehicles: a track's "black_tiles" or "aluminium"
    // has its own picture
    bool vehicle = false;
    {
        std::string stem = lowerAscii(baseName(path));
        for (const char* k : { "car_", "bike_", "traffic", "security", "police", "truck" })
            if (stem.compare(0, strlen(k), k) == 0) vehicle = true;
    }
    // one part, placed by its node, into the model
    auto emit = [&](const M4& T, const std::string& nodeName, const std::string& mat, const std::vector<std::string>& tex,
                    int level, uint32_t vc, const std::vector<float>& pos, const std::vector<float>& nrm,
                    const std::vector<float>& uvIn, const std::vector<uint16_t>& idx,
                    const std::vector<float>& uvB = std::vector<float>(), const std::vector<float>& uvC = std::vector<float>(),
                    const std::vector<float>& col = std::vector<float>()) {
        // the uv sets in the game's order (bits 7, 8, 9); the picture's first.
        // Asphalt 8's roads: the lane picture is on the third set (the first is
        // a top-down projection for the ground blended in, the second the lightmap)
        const std::vector<float>* sets[3] = { &uvIn, &uvB, &uvC };
        // A road blend (JetDX_road ...) lays two pictures: the first slot's on
        // the first set, the second slot's on the third (the second set is the
        // lightmap's). The road picture is shown, the second slot's first;
        // Munich's name an asphalt atlas in the first slot too.
        int first = 0;
        std::string roadTex;
        if (!uvC.empty()) {
            auto isRoad = [](const std::string& tx) {
                std::string lt = lowerAscii(tx);
                // (not the lightmap: Xtreme's are named after the road, phu_area_10_road_lm)
                std::string st = stripExtension(lt);
                std::string b = "_" + baseName(st) + "_";   // (_lm, alp_lm_area_01_road)
                if (lt.find("lightmap") != std::string::npos || b.find("_lm_") != std::string::npos) return false;
                for (const char* k : { "road", "asphalt", "lane", "street", "tarmac", "highway" })
                    if (lt.find(k) != std::string::npos) return true;
                return false;
            };
            if (tex.size() > 1 && isRoad(tex[1])) { first = 2; roadTex = tex[1]; }
            // (an atlas of lanes is on the third set wherever it is named:
            // tiled over the ground's set its lanes came out as a chequerboard)
            else if (!tex.empty() && isRoad(tex[0])) { first = lowerAscii(tex[0]).find("atlas") != std::string::npos ? 2 : 0; roadTex = tex[0]; }
            else
                for (size_t s = 2; s < tex.size() && roadTex.empty(); ++s)
                    if (isRoad(tex[s])) { first = 2; roadTex = tex[s]; }
        }
        const std::vector<float>& uv = *sets[first];
        Mesh me;
        uint32_t ic = (uint32_t)idx.size();
        me.positions.resize(vc * 3);
        if (!nrm.empty()) me.normals.resize(vc * 3);
        for (size_t v = 0; v < vc; ++v) {
            const float* a = &pos[v * 3];
            float w[3];
            for (int i = 0; i < 3; ++i) w[i] = T.m[i] * a[0] + T.m[4 + i] * a[1] + T.m[8 + i] * a[2] + T.m[12 + i];
            toTool(w, &me.positions[v * 3]);
            if (!nrm.empty()) {
                const float* n0 = &nrm[v * 3];
                float wn[3];
                for (int i = 0; i < 3; ++i) wn[i] = T.m[i] * n0[0] + T.m[4 + i] * n0[1] + T.m[8 + i] * n0[2];
                float L = std::sqrt(wn[0] * wn[0] + wn[1] * wn[1] + wn[2] * wn[2]);
                if (L > 1e-6f) for (float& c : wn) c /= L;
                toTool(wn, &me.normals[v * 3]);
            }
        }
        if (!uv.empty()) {
            me.uvs.resize(vc * 2);
            for (size_t v = 0; v < vc; ++v) { me.uvs[v * 2] = uv[v * 2]; me.uvs[v * 2 + 1] = 1.0f - uv[v * 2 + 1]; }
        }
        {
            // the other sets, as UV 2 and 3
            std::vector<float>* outs[2] = { &me.uvs2, &me.uvs3 };
            int o = 0;
            for (int k = 0; k < 3; ++k) {
                if (k == first) continue;
                const std::vector<float>& s = *sets[k];
                if (s.size() == (size_t)vc * 2) {
                    outs[o]->resize(vc * 2);
                    for (size_t v = 0; v < vc; ++v) { (*outs[o])[v * 2] = s[v * 2]; (*outs[o])[v * 2 + 1] = 1.0f - s[v * 2 + 1]; }
                }
                ++o;
            }
        }
        // the axis swap mirrors: turn the triangles round to keep them facing out -
        // unless the part's node mirrors it too (a negative scale: Area 51's shells)
        float det = T.m[0] * (T.m[5] * T.m[10] - T.m[9] * T.m[6]) - T.m[4] * (T.m[1] * T.m[10] - T.m[9] * T.m[2]) +
                    T.m[8] * (T.m[1] * T.m[6] - T.m[5] * T.m[2]);
        for (uint32_t i = 0; i + 2 < ic; i += 3) {
            uint16_t a = idx[i], b = idx[i + 1], c = idx[i + 2];
            if (a >= vc || b >= vc || c >= vc) continue;
            if (det < 0) me.indices.insert(me.indices.end(), { a, b, c });
            else me.indices.insert(me.indices.end(), { a, c, b });
        }
        if (me.indices.empty()) return;
        me.colors = col;
        if (!vehicle) { me.slots = slots; me.uvFirst = (int8_t)first; }
        me.part = nodeName;
        me.material = mat;
        me.texture = !roadTex.empty() ? roadTex : tex.empty() ? std::string() : tex[0];
        // Asphalt 8: a part that names no texture takes the car's by the
        // game's naming (car_X.pig: car_X_occ for the body, _df for the rest)
        // (also when the name it gives is not in the game: a .psd, a misspelling,
        // "License_Plates.PVRTC4.tga")
        if ((a8 || xtreme) && src.find && (me.texture.empty() || src.find(me.texture).empty())) {
            std::string stem = lowerAscii(stripExtension(baseName(path)));
            for (const char* cut : { "_low", "_rfx" })
                if (stem.size() > strlen(cut) && stem.compare(stem.size() - strlen(cut), strlen(cut), cut) == 0) stem.resize(stem.size() - strlen(cut));
            std::string l = lowerAscii(mat);
            auto has = [&](const char* k) { return l.find(k) != std::string::npos; };
            std::vector<std::string> want;
            if (stem.compare(0, 4, "car_") == 0 || stem.compare(0, 5, "bike_") == 0) {
                if (has("glass") || has("shadow") || has("black") || has("plastic") || has("palstic") || has("plastik")) {}
                // (Asphalt Xtreme: a car with liveries only, the Gharial: its first)
                else if (l.compare(0, 8, "carpaint") == 0)
                    want = { stem + "_occ.tga", stem + "_ooc.tga", stem + "_livery01_occ.tga", stem + "_livery_01_occ.tga", stem + "_livery_occ.tga" };
                else if (has("glow") || has("light")) {
                    want = { stem + "_glows.tga", stem + "_glow.tga" };
                    // (car_muscle_gharial: car_gharial_glows)
                    size_t u = stem.find('_', 4);
                    if (u != std::string::npos) want.push_back("car" + stem.substr(u) + "_glows.tga");
                }
                else if (has("tyre") || has("tire"))
                    want = { stem.find("monster") != std::string::npos ? "grg_tires_monster_df.tga" : "car_tires_df.tga",
                             "car_tyres_df.tga", "car_tyres_new_occ.tga", "car_tires_df.tga" };
                else if (has("carbon")) want = { "car_tiled_carbon_02_al.tga", stem + "_df.tga" };
                else if (has("licen") || has("plate")) want = { "car_license_plates_new.tga", "car_license_plates.tga", "license_plates_df.tga" };
                else if (has("bottom")) want = { "car_bottom_df.tga" };
                else want = { stem + "_df.tga" };
            }
            for (const std::string& w : want)
                if (!src.find(w).empty()) { me.texture = w; break; }
        }
        me.lod = isHelperPart(nodeName, mat) ? std::string("HELPERS")
                 : level <= 1 ? std::string("LOD0") : "LOD" + std::to_string(level - 1);
        me.name = nodeName + "_" + mat + (level > 1 ? "_lod" + std::to_string(level - 1) : std::string());
        // a mask named where the picture goes (X_occ_mk, X_df_mk): the picture
        // beside it, the mask being found by the paint from the picture's name
        if (!me.texture.empty() && src.find) {
            std::string st = stripExtension(me.texture), ls = lowerAscii(st);
            if (ls.size() > 3 && ls.compare(ls.size() - 3, 3, "_mk") == 0) {
                std::string base = st.substr(0, st.size() - 3), ext = me.texture.substr(st.size());
                for (const std::string& plain : { base + ext, base + "_df" + ext })   // (car_tires_mk: car_tires_df)
                    if (!src.find(plain).empty()) { me.texture = plain; break; }
            }
        }
        if (!me.texture.empty() && src.find) {
            std::string f = src.find(me.texture);
            if (f.empty()) f = xtremeTextureFallback(me.texture, src);
            if (!f.empty()) me.texture = f;
        }
        // Asphalt 8: decals on a picture whose alpha file the game lacks
        // (car_PorscheTaycan_Turbo_S_glow + _alpha): the car's own
        // car_X_glow, where its decals are (the Taycan's Porsche Design "50")
        if ((a8 || xtreme) && src.find && lowerAscii(mat).find("decal") != std::string::npos) {
            std::string stem = lowerAscii(stripExtension(baseName(path)));
            for (const char* cut : { "_low", "_rfx" })
                if (stem.size() > strlen(cut) && stem.compare(stem.size() - strlen(cut), strlen(cut), cut) == 0) stem.resize(stem.size() - strlen(cut));
            std::string own = src.find(stem + "_glow.tga");
            if (!own.empty() && lowerAscii(baseName(own)) != lowerAscii(baseName(me.texture))) me.texture = own;
        }        // Asphalt 8: the trims reuse the body's shading picture (X_occ) or
        // none, and the game tints them by their material: black, silver,
        // plain plastic (black), chrome
        if ((a8 || xtreme) && vehicle) {
            std::string l = lowerAscii(mat);
            auto has = [&](const char* k) { return l.find(k) != std::string::npos; };
            float g = -1;
            if (has("black")) g = 0.07f;
            else if (has("silver") || has("alu")) g = 0.72f;
            else if (has("chrome")) g = 0.85f;
            else if (has("plastic") || has("palstic") || has("plastik")) g = 0.12f;
            if (g >= 0 && lowerAscii(mat).compare(0, 8, "carpaint") != 0) {
                if (!me.texture.empty() && me.texture[0] != '#') {
                    // the tint in the picture (#shade: the picture times colour / 160)
                    char h[16];
                    int v = std::min(255, (int)(g * 160 + 0.5f));
                    snprintf(h, sizeof(h), "#shade:%02X%02X%02X:", v, v, v);
                    me.texture = h + me.texture;
                } else {
                    me.color[0] = me.color[1] = me.color[2] = g;
                    me.color[3] = 1;
                }
            }
            // a picture whose alpha is a second file (X_glow + X_glow_alpha: the decals)
            if (!me.texture.empty() && me.texture[0] != '#' &&
                ((tex.size() > 1 && lowerAscii(tex[1]).find("alpha") != std::string::npos) || lowerAscii(baseName(me.texture)).find("_glow") != std::string::npos))
                me.texture = "#alpha:000000:" + me.texture;
        }
        // Asphalt 8: the body (X_occ) in the paint where its mask says
        if ((a8 || xtreme) && !me.texture.empty() && me.texture[0] != '#' && lowerAscii(mat).compare(0, 8, "carpaint") == 0 &&
            lowerAscii(stripExtension(me.texture)).size() > 4 &&
            (lowerAscii(stripExtension(me.texture)).compare(lowerAscii(stripExtension(me.texture)).size() - 4, 4, "_occ") == 0 ||
             lowerAscii(stripExtension(me.texture)).compare(lowerAscii(stripExtension(me.texture)).size() - 4, 4, "_ooc") == 0))
            me.texture = std::string(a8 ? "#occmk:" : "#occmg:") + a8Paint + ":" + me.texture;
        // a road blend's picture keeps the blend's mask in its alpha: drawn solid
        // (Munich's floors, JetDX_road blends of stone and tiles, too)
        bool blend = !roadTex.empty() || (!uvC.empty() && lowerAscii(mat).find("road") != std::string::npos);
        if (blend && !me.texture.empty() && me.texture[0] != '#') me.texture = "#solid:FFFFFF:" + me.texture;
        {
            // a material's picture: the first part of it that has one (a lower LOD may not)
            auto r = texOf.emplace(mat, me.texture);
            if (!r.second && r.first->second.empty()) r.first->second = me.texture;
        }
        m.meshes.push_back(std::move(me));
        ++parts;
    };
    for (uint16_t e = 0; e < entries && r.ok; ++e) {
        r.u32();
        uint32_t node = r.u32();
        uint16_t levels = r.u16();
        const M4 W = node < nodes.size() ? world[node] : ident();
        std::string nodeName = node < nodes.size() ? nodes[node].name : "part" + std::to_string(e);
        if (node < nodes.size()) hasMesh[node] = 1;
        for (uint16_t l = 0; l < levels && r.ok; ++l) {
            uint8_t level = r.u8();
            r.u32();
            r.u16();
            for (int k = 0; k < 6; ++k) r.f32();
            uint16_t subs = r.u16();
            for (uint16_t s = 0; s < subs && r.ok; ++s) {
                r.u32();
                uint32_t flags = r.u32(), attrs = r.u32();
                r.f32(); r.f32(); r.f32();
                float qo[3] = { 0, 0, 0 }, qs[3] = { 1, 1, 1 };
                bool quant = (flags & 1) != 0;
                if (quant) {
                    for (float& v : qo) v = r.f32();
                    for (float& v : qs) v = r.f32();
                }
                uint32_t vc = r.u16();
                uint32_t ic = r.u32();
                std::string mat = r.str();
                r.u16();
                std::vector<std::string> tex;
                slots.clear();
                for (int k = 0; k < 6; ++k) {
                    std::string a1 = r.str(), a2 = r.str();
                    slots.push_back(a1);
                    slots.push_back(a2);
                    tex.push_back(a1.empty() ? a2 : a1);
                }
                r.u8();
                std::vector<int> bits;
                for (int bit = 0; bit < 16; ++bit) if (attrs >> bit & 1) bits.push_back(bit);
                // Asphalt Xtreme: zeros to a 16-byte boundary, u32 0, u8 1
                // (packed), u32 packed size, u32 plain size, one LZ4 block:
                // the streams one after the other with no padding, then the
                // indices, each the one before plus an s16
                {
                    size_t a = (r.p + 15) & ~(size_t)15;
                    bool zeros = a + 13 <= d.size();
                    for (size_t k = r.p; zeros && k < a + 4; ++k) zeros = d[k] == 0;
                    if (zeros && d[a + 4] <= 2) {
                        uint32_t cs, us = 0;
                        memcpy(&cs, d.data() + a + 5, 4);
                        size_t at = a + 9;
                        if (d[a + 4] >= 1) { memcpy(&us, d.data() + a + 9, 4); at += 4; }
                        else us = cs;
                        if (at + cs <= d.size() && us >= (size_t)ic * 2 && us < (256u << 20)) {
                            r.p = at + cs;
                            xtreme = true;
                            if (d[a + 4] == 2) a8 = true;
                            Bytes blk;
                            bool got = d[a + 4] == 1 ? lz4DecompressBlock(d.data() + at, cs, us, blk) && blk.size() == us
                                     : d[a + 4] == 2 ? zstdDecompress(d.data() + at, cs, us, blk) && blk.size() == us   // Asphalt 8
                                                     : (blk.assign(d.begin() + at, d.begin() + at + cs), true);
                            if (!got) {
                                m.warnings.push_back(nodeName + "/" + mat + ": the packed block did not unpack");
                                continue;
                            }
                            // the stream sizes the flags give; skinned parts have
                            // two more (bones, weights: 4 bytes each) and a
                            // packed block of their bones after this one
                            size_t vbytes = us - (size_t)ic * 2, per = 0;
                            std::vector<std::pair<int, size_t>> streams;
                            for (int bit : bits) {
                                size_t sz;
                                if (bit == 0) sz = quant ? 8 : 12;
                                else if (bit >= 1 && bit <= 6) sz = 4;
                                else if (bit == 7) sz = (flags & 0x40) ? 4 : 8;
                                else if (bit == 8) sz = (flags & 0x80) ? 4 : 8;
                                else if (bit == 9) sz = (flags & 0x100) ? 4 : 8;
                                else sz = 4;
                                streams.push_back({ bit, sz });
                                per += sz;
                            }
                            // skinned: two streams more, and the bones' header
                            // after the block (u16, u16 bones, u32 0, u8 0 / 1)
                            bool skinned = false;
                            if (vc && vbytes == (per + 8) * vc && r.p + 9 <= d.size()) {
                                uint16_t nb;
                                uint32_t z0;
                                memcpy(&nb, d.data() + r.p + 2, 2);
                                memcpy(&z0, d.data() + r.p + 4, 4);
                                skinned = nb >= 1 && nb <= 256 && z0 == 0 && d[r.p + 8] <= 2;
                            }
                            // else the streams the flags leave open (bits 4, 5, 10)
                            // take 8 bytes, the last first, till the sizes add up
                            if (!skinned && vc && vbytes > per * vc && (vbytes - per * vc) % (4 * (size_t)vc) == 0) {
                                size_t more = (vbytes - per * vc) / (4 * (size_t)vc);
                                for (size_t k = streams.size(); k-- > 0 && more;)
                                    if (streams[k].first == 4 || streams[k].first == 5 || streams[k].first == 10) {
                                        streams[k].second = 8;
                                        per += 4;
                                        --more;
                                    }
                            }
                            if (vbytes != per * vc && !skinned) {
                                m.warnings.push_back(nodeName + "/" + mat + ": a vertex layout G Tool does not know (flags " +
                                                     std::to_string(flags) + ", attributes " + std::to_string(attrs) + ")");
                                continue;
                            }
                            // the bones: their nodes and inverse bind matrices
                            std::vector<int> boneNode;
                            std::vector<M4> invBind;
                            if (skinned) {
                                // u16, u16 bones, u32, then the bones' block:
                                // per bone a box (6 floats) and u16 node twice,
                                // then per bone a 4 x 4 matrix (columns)
                                size_t q = r.p;
                                if (q + 13 <= d.size()) {
                                    uint16_t nb;
                                    memcpy(&nb, d.data() + q + 2, 2);
                                    q += 8;
                                    uint8_t packed = d[q];
                                    uint32_t bcs, bus = 0;
                                    memcpy(&bcs, d.data() + q + 1, 4);
                                    size_t bat = q + 5;
                                    if (packed >= 1) { memcpy(&bus, d.data() + q + 5, 4); bat += 4; }
                                    else bus = bcs;
                                    if (bat + bcs <= d.size()) {
                                        r.p = bat + bcs;
                                        Bytes bb;
                                        bool got = packed == 1 ? lz4DecompressBlock(d.data() + bat, bcs, bus, bb) && bb.size() == bus
                                                 : packed == 2 ? zstdDecompress(d.data() + bat, bcs, bus, bb) && bb.size() == bus
                                                               : (bb.assign(d.begin() + bat, d.begin() + bat + bcs), true);
                                        if (got && bb.size() >= (size_t)nb * (28 + 64)) {
                                            for (uint16_t b = 0; b < nb; ++b) {
                                                uint16_t nd;
                                                memcpy(&nd, bb.data() + b * 28 + 24, 2);
                                                boneNode.push_back(nd);
                                                M4 mm;
                                                memcpy(mm.m, bb.data() + (size_t)nb * 28 + b * 64, 64);
                                                invBind.push_back(mm);
                                            }
                                        }
                                    }
                                }
                            }
                            std::vector<float> pos(vc * 3), nrm, uvA, uvB, uvC, col;
                            size_t at2 = 0;
                            for (const auto& st : streams) {
                                const uint8_t* q = blk.data() + at2;
                                size_t sz = st.second;
                                if (st.first == 0) {
                                    for (size_t v = 0; v < vc; ++v)
                                        for (int c = 0; c < 3; ++c) {
                                            if (sz == 12) memcpy(&pos[v * 3 + c], q + v * 12 + c * 4, 4);
                                            else {
                                                int16_t t;
                                                memcpy(&t, q + v * 8 + c * 2, 2);
                                                pos[v * 3 + c] = qo[c] + t / 32767.0f * qs[c];
                                            }
                                        }
                                } else if (st.first == 1) {
                                    nrm.resize(vc * 3);
                                    for (size_t v = 0; v < vc; ++v)
                                        for (int c = 0; c < 3; ++c) {
                                            if (sz == 4) nrm[v * 3 + c] = (int8_t)q[v * 4 + c] / 127.0f;
                                            else { int16_t t; memcpy(&t, q + v * 8 + c * 2, 2); nrm[v * 3 + c] = t / 32767.0f; }
                                        }
                                } else if (st.first == 6 && !vehicle) {
                                    // scenery: how a decal fades out, which ground shows
                                    col.resize(vc * 4);
                                    for (size_t v = 0; v < vc * 4; ++v) col[v] = q[v] / 255.0f;
                                } else if (st.first >= 7 && st.first <= 9) {
                                    std::vector<float>& uv = st.first == 7 ? uvA : st.first == 8 ? uvB : uvC;
                                    uv.resize(vc * 2);
                                    for (size_t v = 0; v < vc; ++v) {
                                        if (sz == 4) {
                                            int16_t a1, a2;
                                            memcpy(&a1, q + v * 4, 2);
                                            memcpy(&a2, q + v * 4 + 2, 2);
                                            uv[v * 2] = a1 / 32768.0f;
                                            uv[v * 2 + 1] = a2 / 32768.0f;
                                        } else {
                                            memcpy(&uv[v * 2], q + v * 8, 4);
                                            memcpy(&uv[v * 2 + 1], q + v * 8 + 4, 4);
                                        }
                                    }
                                }
                                at2 += sz * vc;
                            }
                            // skinned: each vertex moved by its bones (their
                            // nodes after their inverse bind), weighted
                            M4 place = W;
                            if (skinned && !boneNode.empty() && at2 + 8 * (size_t)vc <= vbytes) {
                                const uint8_t* bi = blk.data() + at2;
                                const uint8_t* bw = bi + 4 * (size_t)vc;
                                std::vector<M4> skin(boneNode.size());
                                for (size_t b = 0; b < boneNode.size(); ++b)
                                    skin[b] = mul(boneNode[b] < (int)nodes.size() ? world[boneNode[b]] : ident(), invBind[b]);
                                for (size_t v = 0; v < vc; ++v) {
                                    float o[3] = { 0, 0, 0 }, on[3] = { 0, 0, 0 }, tw = 0;
                                    for (int k = 0; k < 4; ++k) {
                                        float w = bw[v * 4 + k] / 255.0f;
                                        if (w <= 0 || bi[v * 4 + k] >= skin.size()) continue;
                                        const M4& S = skin[bi[v * 4 + k]];
                                        const float* a = &pos[v * 3];
                                        for (int i = 0; i < 3; ++i)
                                            o[i] += w * (S.m[i] * a[0] + S.m[4 + i] * a[1] + S.m[8 + i] * a[2] + S.m[12 + i]);
                                        if (!nrm.empty()) {
                                            const float* n0 = &nrm[v * 3];
                                            for (int i = 0; i < 3; ++i) on[i] += w * (S.m[i] * n0[0] + S.m[4 + i] * n0[1] + S.m[8 + i] * n0[2]);
                                        }
                                        tw += w;
                                    }
                                    if (tw > 1e-4f) {
                                        for (int i = 0; i < 3; ++i) pos[v * 3 + i] = o[i] / tw;
                                        if (!nrm.empty()) for (int i = 0; i < 3; ++i) nrm[v * 3 + i] = on[i];
                                    }
                                }
                                place = ident();
                            }
                            std::vector<uint16_t> idx(ic);
                            uint16_t run = 0;
                            for (uint32_t i = 0; i < ic; ++i) {
                                int16_t dlt;
                                memcpy(&dlt, blk.data() + vbytes + i * 2, 2);
                                run = (uint16_t)(run + dlt);
                                idx[i] = run;
                            }
                            emit(place, nodeName, mat, tex, level, vc, pos, nrm, uvA, idx, uvB, uvC, col);
                            continue;
                        }
                    }
                }
                uint32_t bs = r.u32();
                if (!r.ok || !r.need(bs)) { r.ok = false; break; }
                size_t B = r.p, E = r.p + bs;
                r.p = E;
                // the streams: each after a u16 n and n bytes of padding;
                // the sizes the flags say, a short search where they do not
                auto candidates = [&](int bit) -> std::vector<size_t> {
                    if (bit == 0) return { quant ? (size_t)8 : (size_t)12 };
                    if (bit >= 1 && bit <= 3) return { (flags & 0x08) ? (size_t)4 : (size_t)8 };
                    if (bit == 6) return { 4 };
                    if (bit == 7) return { (flags & 0x40) ? (size_t)4 : (size_t)8 };
                    if (bit == 8) return { (flags & 0x80) ? (size_t)4 : (size_t)8 };
                    if (bit == 9) return { (flags & 0x100) ? (size_t)4 : (size_t)8 };
                    return { 4, 8 };
                };
                std::vector<std::pair<size_t, size_t>> where(bits.size());   // data offset, size
                size_t idxAt = 0;
                // a skinned part (flags bit 31): two streams more after the
                // ones the attributes name, bone indices and weights, 4 bytes each
                std::vector<size_t> extraAt;
                std::function<bool(size_t, size_t)> place = [&](size_t k, size_t p) -> bool {
                    if (p + 2 > E) return false;
                    size_t q = p + 2 + (size_t)(d[p] | (d[p + 1] << 8));
                    if (k >= bits.size()) {
                        if (q <= E && E - q == (size_t)ic * 2) { idxAt = q; return true; }
                        if (k - bits.size() < 2 && q + (size_t)vc * 4 <= E) {
                            extraAt.resize(k - bits.size());
                            extraAt.push_back(q);
                            if (place(k + 1, q + (size_t)vc * 4)) return true;
                        }
                        return false;
                    }
                    for (size_t sz : candidates(bits[k])) {
                        if (q + (size_t)vc * sz > E) continue;
                        where[k] = { q, sz };
                        if (place(k + 1, q + (size_t)vc * sz)) return true;
                    }
                    return false;
                };
                if (!place(0, B)) {
                    m.warnings.push_back(nodeName + "/" + mat + ": a vertex layout G Tool does not know (flags " +
                                         std::to_string(flags) + ", attributes " + std::to_string(attrs) + ")");
                    continue;
                }
                std::vector<float> pos(vc * 3), nrm, uv;
                for (size_t k = 0; k < bits.size(); ++k) {
                    const uint8_t* q = d.data() + where[k].first;
                    size_t sz = where[k].second;
                    int bit = bits[k];
                    if (bit == 0) {
                        for (size_t v = 0; v < vc; ++v)
                            for (int c = 0; c < 3; ++c) {
                                if (sz == 12) memcpy(&pos[v * 3 + c], q + v * 12 + c * 4, 4);
                                else {
                                    int16_t t;
                                    memcpy(&t, q + v * 8 + c * 2, 2);
                                    pos[v * 3 + c] = qo[c] + t / 32767.0f * qs[c];
                                }
                            }
                    } else if (bit == 1) {
                        nrm.resize(vc * 3);
                        for (size_t v = 0; v < vc; ++v)
                            for (int c = 0; c < 3; ++c) {
                                if (sz == 4) nrm[v * 3 + c] = (int8_t)q[v * 4 + c] / 127.0f;
                                else { int16_t t; memcpy(&t, q + v * 8 + c * 2, 2); nrm[v * 3 + c] = t / 32767.0f; }
                            }
                    } else if (bit == 7) {
                        uv.resize(vc * 2);
                        for (size_t v = 0; v < vc; ++v) {
                            if (sz == 4) {
                                int16_t a1, a2;
                                memcpy(&a1, q + v * 4, 2);
                                memcpy(&a2, q + v * 4 + 2, 2);
                                uv[v * 2] = a1 / 32768.0f;
                                uv[v * 2 + 1] = a2 / 32768.0f;
                            } else {
                                memcpy(&uv[v * 2], q + v * 8, 4);
                                memcpy(&uv[v * 2 + 1], q + v * 8 + 4, 4);
                            }
                        }
                    }
                }
                std::vector<uint16_t> idx(ic);
                for (uint32_t i = 0; i < ic; ++i) memcpy(&idx[i], d.data() + idxAt + i * 2, 2);
                // the bones after the block: u16, u16 bones, u32 size (92 a
                // bone), per bone a box and its node, then the inverse binds
                M4 placeAt = W;
                if (extraAt.size() == 2 && r.p + 8 <= d.size()) {
                    uint16_t nb;
                    uint32_t bsz;
                    memcpy(&nb, d.data() + r.p + 2, 2);
                    memcpy(&bsz, d.data() + r.p + 4, 4);
                    if (nb >= 1 && nb <= 256 && bsz == (uint32_t)nb * 92 && r.p + 8 + bsz <= d.size()) {
                        const uint8_t* bb = d.data() + r.p + 8;
                        r.p += 8 + bsz;
                        std::vector<M4> skin(nb);
                        for (uint16_t b = 0; b < nb; ++b) {
                            uint16_t nd;
                            memcpy(&nd, bb + b * 28 + 24, 2);
                            M4 inv;
                            memcpy(inv.m, bb + (size_t)nb * 28 + b * 64, 64);
                            skin[b] = mul(nd < nodes.size() ? world[nd] : ident(), inv);
                        }
                        const uint8_t* bi = d.data() + extraAt[0];
                        const uint8_t* bw = d.data() + extraAt[1];
                        for (size_t v = 0; v < vc; ++v) {
                            float o[3] = { 0, 0, 0 }, on[3] = { 0, 0, 0 }, tw = 0;
                            for (int k = 0; k < 4; ++k) {
                                float wgt = bw[v * 4 + k] / 255.0f;
                                if (wgt <= 0 || bi[v * 4 + k] >= skin.size()) continue;
                                const M4& S = skin[bi[v * 4 + k]];
                                const float* a = &pos[v * 3];
                                for (int i = 0; i < 3; ++i) o[i] += wgt * (S.m[i] * a[0] + S.m[4 + i] * a[1] + S.m[8 + i] * a[2] + S.m[12 + i]);
                                if (!nrm.empty()) {
                                    const float* n0 = &nrm[v * 3];
                                    for (int i = 0; i < 3; ++i) on[i] += wgt * (S.m[i] * n0[0] + S.m[4 + i] * n0[1] + S.m[8 + i] * n0[2]);
                                }
                                tw += wgt;
                            }
                            if (tw > 1e-4f) {
                                for (int i = 0; i < 3; ++i) pos[v * 3 + i] = o[i] / tw;
                                if (!nrm.empty()) for (int i = 0; i < 3; ++i) nrm[v * 3 + i] = on[i];
                            }
                        }
                        placeAt = ident();
                    }
                }
                emit(placeAt, nodeName, mat, tex, level, vc, pos, nrm, uv, idx);
            }
        }
    }
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (hasMesh[i] || nodes[i].parent < 0) continue;
        Hardpoint h;
        h.name = nodes[i].name;
        float g[3] = { world[i].m[12], world[i].m[13], world[i].m[14] };
        toTool(g, h.pos);
        for (int k = 0; k < 9; ++k) h.basis[k] = (k % 4 == 0) ? 1.0f : 0.0f;
        m.points.push_back(h);
    }
    for (const auto& kv : texOf) {
        Material mt;
        mt.name = kv.first;
        mt.diffuse = kv.second;
        std::string l = lowerAscii(kv.first);
        if (l.find("glass") != std::string::npos || l.find("window") != std::string::npos) mt.alphaBlend = true;
        m.materials.push_back(mt);
    }
    // a file of the lower levels only (Asphalt Xtreme's _low cars start at
    // level 2): its first level is shown as LOD0
    // (a light or two may still sit at level 1: the first level that holds a
    // real share of the triangles is the one)
    {
        std::map<int, size_t> tris;
        size_t most = 0;
        for (const Mesh& me : m.meshes)
            if (me.lod.compare(0, 3, "LOD") == 0) most = std::max(most, tris[atoi(me.lod.c_str() + 3)] += me.indices.size());
        int first = 0;
        for (const auto& t : tris)
            if (t.second * 4 >= most) { first = t.first; break; }
        if (first > 0)
            for (Mesh& me : m.meshes)
                if (me.lod.compare(0, 3, "LOD") == 0)
                    me.lod = "LOD" + std::to_string(std::max(0, atoi(me.lod.c_str() + 3) - first));
    }
    m.valid = !m.meshes.empty();
    if (report) {
        report->push_back(std::string(a8 ? "Asphalt 8" : xtreme ? "Asphalt Xtreme" : "Asphalt Overdrive") + " model: " +
                          std::to_string(nodes.size()) + " node(s), " +
                          std::to_string(parts) + " part(s)" + (use == &unpacked ? " (LZ4)" : ""));
    }
    if (!m.valid && m.warnings.empty())
        m.warnings.push_back(entries == 0 ? "an empty file: the game ships it without any parts (" + std::to_string(raw.size()) + " bytes)"
                                          : std::string("the model has no triangles"));
    return m;
}

} // namespace gt
