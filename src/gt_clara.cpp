// gt_clara.cpp - whole tracks: the level files of Asphalt 8, Xtreme, Overdrive
//
// Gameloft's level editor writes .bclara (a level) and .blibclara (a library
// of shared definitions). Both hold one or more documents, each:
//
//   u32 0x000C1AAA, u16 length + name, then its root folder - a node
//
// A node starts with its kind, one letter:
//   'f' folder     u16 length + name, 6 x u16: folders, entities, movies,
//                  groups, layers, all of them together - the nodes inside follow
//   'e' entity     u16 length + class, u32 size of what follows:
//                  u16 length + name, f32 position[3], rotation[4] (x y z w),
//                  scale[3], u16 length + animation, u16 length + the entity
//                  it is attached to, then its properties
//   'g' group      name, u32 count, the entities' paths
//   'u' layers     name, u32 zones + paths, u32 entities + paths, then
//                  zones x entities u32: what is seen from where
//   'm' movie      name, then keys: no size, so the next node that reads as
//                  one ends it
//
// What puts a track together:
//   Deco, SkyBox, Billboard ...   a .pig by name, and a list of "the model's
//                  material -> the level's Material" ("Global Material": the rest)
//   Breakable, DecoInstance ...   the path of a definition that names the .pig
//   Material       a shader, the pictures it takes ("<Diffuse>": the model's
//                  own), and a blend mode: Solid, Transparent, Additive ...
// An entity's place comes on top of the model's own nodes: the scenery's
// pieces sit at 0 0 0 and carry their place in the .pig.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace gt {

bool isClaraLevelPath(const std::string& path) {
    std::string e = lowerAscii(extensionOf(path));
    if (e == "bclara") return true;
    if (e != "blibclara") return false;
    // Asphalt Overdrive's road blocks, a library for each scenery (the game
    // joins them as it goes; its chunk files only hold the obstacles)
    std::string l = lowerAscii(baseName(path));
    return l.compare(0, 11, "background_") == 0;
}

namespace {

constexpr uint32_t kDocMagic = 0x000C1AAA;

struct ClaraNode {
    char kind = 0;
    std::string cls, name, folder;     // folder: "/SAN_FRANCISCO_TRACK/SAN_MAIN"
    float t[3] = { 0, 0, 0 }, q[4] = { 0, 0, 0, 1 }, s[3] = { 1, 1, 1 };
    size_t at = 0, end = 0;            // the properties, within the file
    uint32_t inside = 0;               // a folder: how many nodes are in it
};

struct Reader {
    const uint8_t* d;
    size_t n;
    bool str(size_t& p, std::string& out) const {
        if (p + 2 > n) return false;
        size_t len = (size_t)d[p] | (size_t)d[p + 1] << 8;
        if (p + 2 + len > n) return false;
        out.assign((const char*)d + p + 2, len);
        p += 2 + len;
        return true;
    }
    bool u32(size_t& p, uint32_t& v) const {
        if (p + 4 > n) return false;
        memcpy(&v, d + p, 4);
        p += 4;
        return true;
    }
};

bool printable(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) if ((unsigned char)c < 32 || (unsigned char)c == 127) return false;
    return true;
}

bool className(const std::string& s) {
    if (s.empty() || s.size() > 64 || !isalpha((unsigned char)s[0])) return false;
    for (char c : s) if (!isalnum((unsigned char)c) && c != '_') return false;
    return true;
}

// one node at `p`; `next` is where the one after it starts
bool readNode(const Reader& r, size_t p, ClaraNode& o, size_t& next) {
    if (p >= r.n) return false;
    char kind = (char)r.d[p++];
    o = ClaraNode();
    o.kind = kind;
    if (kind == 'f') {
        if (!r.str(p, o.name) || !printable(o.name) || p + 12 > r.n) return false;
        uint16_t c[6];
        memcpy(c, r.d + p, 12);
        if ((uint32_t)c[0] + c[1] + c[2] + c[3] + c[4] != c[5]) return false;
        o.inside = c[5];
        next = p + 12;
        return true;
    }
    if (kind == 'e') {
        uint32_t size;
        if (!r.str(p, o.cls) || !className(o.cls) || !r.u32(p, size) || size > r.n - p) return false;
        next = p + size;
        if (!r.str(p, o.name) || p + 40 > next) return false;
        memcpy(o.t, r.d + p, 12);
        memcpy(o.q, r.d + p + 12, 16);
        memcpy(o.s, r.d + p + 28, 12);
        o.at = p + 40;
        o.end = next;
        return true;
    }
    if (kind == 'g' || kind == 'u') {
        if (!r.str(p, o.name) || !printable(o.name)) return false;
        uint32_t count[2] = { 0, 1 };
        std::string skip;
        for (int k = 0; k < (kind == 'u' ? 2 : 1); ++k) {
            if (!r.u32(p, count[k]) || count[k] > 20000) return false;
            for (uint32_t i = 0; i < count[k]; ++i) if (!r.str(p, skip)) return false;
        }
        if (kind == 'u') {
            size_t table = (size_t)count[0] * count[1] * 4;
            if (table > r.n - p) return false;
            p += table;
        }
        next = p;
        return true;
    }
    return false;
}

// where a movie ends: the next place a node reads as one, and is followed by
// another (or by the end, or by the next document)
size_t movieEnd(const Reader& r, size_t p) {
    ClaraNode nd;
    for (size_t q = p + 1; q < r.n; ++q) {
        char c = (char)r.d[q];
        size_t next = 0;
        if (c == 'm') {
            // a movie after a movie: a name, then u32 30 (frames a second)
            size_t a = q + 1;
            std::string nm;
            uint32_t fps;
            if (r.str(a, nm) && printable(nm) && r.u32(a, fps) && fps == 30) return q;
            continue;
        }
        if (c != 'e' && c != 'f' && c != 'g' && c != 'u') continue;
        if (!readNode(r, q, nd, next)) continue;
        if (next >= r.n || (r.d[next] && strchr("efgmu", r.d[next]))) return q;
        uint32_t mg;
        size_t a = next;
        if (r.u32(a, mg) && mg == kDocMagic) return q;
    }
    return r.n;
}

// every node of every document, in the file's order
std::vector<ClaraNode> readClara(const uint8_t* d, size_t n) {
    std::vector<ClaraNode> out;
    Reader r{ d, n };
    size_t p = 0;
    while (p + 6 < n) {
        uint32_t mg;
        size_t a = p;
        std::string name;
        if (!r.u32(a, mg) || mg != kDocMagic || !r.str(a, name) || a >= n || d[a] != 'f') {
            // the next document (a library starts with the editor's own lists)
            const uint8_t* hit = p + 1 < n ? (const uint8_t*)memchr(d + p + 1, 0xAA, n - p - 1) : nullptr;
            if (!hit) break;
            p = (size_t)(hit - d);
            continue;
        }
        p = a;
        struct Open { std::string path; uint32_t left; };
        std::vector<Open> open;
        bool first = true;
        while (p < n) {
            while (!open.empty() && open.back().left == 0) open.pop_back();
            if (!first && open.empty()) break;
            first = false;
            ClaraNode nd;
            size_t next = 0;
            if (d[p] == 'm') {
                nd.kind = 'm';
                next = movieEnd(r, p);
            } else if (!readNode(r, p, nd, next)) {
                break;
            }
            std::string folder = open.empty() ? std::string() : open.back().path;
            if (!open.empty()) --open.back().left;
            nd.folder = folder;
            p = next;
            if (nd.kind == 'f') open.push_back({ folder + "/" + nd.name, nd.inside });
            out.push_back(std::move(nd));
        }
    }
    return out;
}

// ---- what the definitions say ----

struct LevelMaterial {
    std::string shader, blend;
    // the pictures by what they are to the shader: "diffuseMap" -> "x.tga",
    // or "<Diffuse>": the one in that slot of the model
    std::vector<std::pair<std::string, std::string>> pictures;
    bool twoSided = false;
    const std::string* picture(std::initializer_list<const char*> keys) const {
        for (const char* k : keys)
            for (const auto& p : pictures) if (p.first == k) return &p.second;
        return nullptr;
    }
};

struct ModelUse {                  // a .pig and the materials it is given
    std::string pig;
    std::vector<std::pair<std::string, std::string>> materials;   // lower case -> path, lower case
    bool ok() const { return !pig.empty(); }
};

bool endsWith(const std::string& s, const char* k) {
    size_t n = strlen(k);
    return s.size() >= n && s.compare(s.size() - n, n, k) == 0;
}

// an entity's strings start after the animation and the parent it is attached to
size_t skipAttachment(const Reader& r, const ClaraNode& e, std::string* parent) {
    size_t p = e.at;
    std::string anim, par;
    if (!r.str(p, anim) || p > e.end) return e.at;
    size_t after = p;
    if (!r.str(p, par) || p > e.end) return after;
    if (parent && par.size() > 1 && par[0] == '/') *parent = par;
    return p;
}

ModelUse readModelUse(const Reader& r, const ClaraNode& e) {
    ModelUse u;
    size_t p = e.at;
    for (; p + 6 < e.end; ++p) {
        size_t len = (size_t)r.d[p] | (size_t)r.d[p + 1] << 8;
        if (len < 5 || len > 200 || p + 2 + len > e.end) continue;
        if (r.d[p + 2 + len - 4] != '.') continue;
        std::string s((const char*)r.d + p + 2, len);
        if (!printable(s) || !endsWith(lowerAscii(s), ".pig")) continue;
        u.pig = s;
        p += 2 + len;
        break;
    }
    if (!u.ok()) return u;
    // the list: a byte 0x40 + count, then pairs of material name and path
    for (size_t q = p; q + 5 < e.end; ++q) {
        int count = (int)r.d[q] - 0x40;
        if (count < 1 || count > 0x7F) continue;
        size_t a = q + 1;
        std::vector<std::pair<std::string, std::string>> got;
        for (int i = 0; i < count; ++i) {
            std::string k, v;
            if (!r.str(a, k) || !r.str(a, v) || a > e.end || !printable(k) || (!v.empty() && v[0] != '/')) break;
            got.push_back({ lowerAscii(k), lowerAscii(v) });
        }
        if ((int)got.size() == count) { u.materials = std::move(got); break; }
    }
    return u;
}

LevelMaterial readMaterial(const Reader& r, const ClaraNode& e) {
    LevelMaterial m;
    static const char* const blends[] = { "Solid", "Transparent", "Additive", "Screen", "Multiply", "ColorBurn", "Substractive" };
    for (size_t p = e.at; p + 3 < e.end; ++p) {
        size_t len = (size_t)r.d[p] | (size_t)r.d[p + 1] << 8;
        if (len < 3 || len > 120 || p + 2 + len > e.end) continue;
        const char* s = (const char*)r.d + p + 2;
        if (!isalpha((unsigned char)s[0]) || !printable(std::string(s, len))) continue;
        size_t q = p + 2 + len;
        if (m.shader.empty() && len > 4 && memcmp(s + len - 4, ".xml", 4) == 0) {
            m.shader = lowerAscii(std::string(s, len));
            continue;
        }
        if (m.blend.empty())
            for (const char* b : blends)
                if (strlen(b) == len && memcmp(s, b, len) == 0) {
                    m.blend = b;
                    // then flags, each a 1 and its value: the first is two-sided
                    if (q + 2 <= e.end && r.d[q] == 1) m.twoSided = r.d[q + 1] == 1;
                }
        // a picture: its use, u32 0, its name
        uint32_t zero;
        std::string v;
        if (r.u32(q, zero) && zero == 0 && r.str(q, v) && q <= e.end && printable(v) &&
            (v[0] == '<' || lowerAscii(v).find(".tga") != std::string::npos))
            m.pictures.push_back({ lowerAscii(std::string(s, len)), v });
    }
    return m;
}

// the slot of a model's part a level material means, and the file there
std::string pictureOf(const std::string& v, const Mesh& part, const AssetSource& src) {
    if (v.empty()) return std::string();
    std::string f = v;
    if (v[0] == '<') {
        static const struct { const char* name; int slot; } slots[] = {
            { "<diffuse>", 0 }, { "<ambient>", 1 }, { "<bump>", 2 }, { "<specularcol>", 3 }, { "<specularlvl>", 4 }, { "<displacement>", 11 } };
        f.clear();
        std::string l = lowerAscii(v);
        for (const auto& k : slots)
            if (l == k.name && k.slot < (int)part.slots.size()) f = part.slots[k.slot];
    }
    return f.empty() || !src.find ? std::string() : src.find(f);
}

// What a part shows: one picture, or - a ground or road whose vertex colours
// mix several - the first with the others laid over it, each fading by its weight.
struct Layer { std::string file; int uvSet = 0; };

std::vector<Layer> layersOf(const LevelMaterial& m, const Mesh& part, const AssetSource& src) {
    std::vector<Layer> out;
    auto add = [&](std::initializer_list<const char*> keys, int set) {
        const std::string* v = m.picture(keys);
        std::string f = v ? pictureOf(*v, part, src) : std::string();
        out.push_back({ f, set });
    };
    bool mix = m.shader.find("vc_mix") != std::string::npos || m.shader.find("vcmix") != std::string::npos;
    if (mix && m.picture({ "asphaltmap" })) {
        add({ "asphaltmap" }, 2);               // the lanes, on their own uv set
        add({ "ground1map" }, 0);
        add({ "ground2map" }, 0);
    } else if (mix && m.picture({ "groundmap", "groundmap_specularinalpha" })) {
        add({ "groundmap", "groundmap_specularinalpha" }, 0);
        add({ "rockwallmap" }, 0);
        add({ "multi1map", "multi1map_specularinalpha" }, 0);
        add({ "multi2map", "multi2map_specularinalpha" }, 0);
    } else if (mix && m.picture({ "asphaltclean" })) {
        add({ "asphaltclean" }, 0);
        add({ "asphaltcracks" }, 0);
        add({ "asphaltsand" }, 0);
    } else {
        add({ "diffusemap", "samplerdiffusemap", "diffusetexture", "diffuse1map", "diffusemapa", "texture0", "groundmap", "smokemap", "diffuse" }, 0);
        if (mix) { add({ "diffusemap2" }, 0); add({ "diffusemap3" }, 0); add({ "diffusemap4" }, 0); }
    }
    while (out.size() > 1 && out.back().file.empty()) out.pop_back();
    return out;
}

// ---- placing ----

struct Place { float m[12]; };     // rows of a 3 x 4

Place placeOf(const ClaraNode& e) {
    // the rotation is stored the other way round, as in a .pig's nodes
    float x = -e.q[0], y = -e.q[1], z = -e.q[2], w = e.q[3];
    float l = std::sqrt(x * x + y * y + z * z + w * w);
    if (l > 1e-8f) { x /= l; y /= l; z /= l; w /= l; } else { x = y = z = 0; w = 1; }
    const float R[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                         2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                         2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) };
    Place p;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) p.m[i * 4 + j] = R[i * 3 + j] * (std::fabs(e.s[j]) > 1e-12f ? e.s[j] : 1.0f);
        p.m[i * 4 + 3] = e.t[i];
    }
    return p;
}

Place mulPlace(const Place& a, const Place& b) {
    Place r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j) {
            r.m[i * 4 + j] = a.m[i * 4] * b.m[j] + a.m[i * 4 + 1] * b.m[4 + j] + a.m[i * 4 + 2] * b.m[8 + j];
            if (j == 3) r.m[i * 4 + 3] += a.m[i * 4 + 3];
        }
    return r;
}

// A model is loaded in the tool's axes (x -> -x, y <-> z): the same place there
Place toToolAxes(const Place& g) {
    // T = S G S, S = the swap (its own inverse)
    static const int ax[3] = { 0, 2, 1 };
    static const float sg[3] = { -1, 1, 1 };
    Place t;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) t.m[i * 4 + j] = sg[i] * g.m[ax[i] * 4 + ax[j]] * sg[j];
        t.m[i * 4 + 3] = sg[i] * g.m[ax[i] * 4 + 3];
    }
    return t;
}

// ---- which view of the track a piece belongs to ----
//
// A level holds everything the game may show on it: the scenery, its far-away
// stand-ins, and what only one race, event or advert adds.
std::string layerOf(const std::string& folder, const std::string& name, const std::string& pig, bool sky) {
    if (sky || lowerAscii(pig).find("skybox") != std::string::npos || lowerAscii(pig).find("skydome") != std::string::npos) return "SKY";
    // without the level's own name, the first folder
    size_t cut = folder.find('/', 1);
    std::string f = cut == std::string::npos ? std::string() : lowerAscii(folder.substr(cut));
    std::string n = lowerAscii(name), g = lowerAscii(pig), all = f + "/" + n;
    auto in = [](const std::string& s, const char* k) { return s.find(k) != std::string::npos; };
    if (in(g, "rfx") || in(g, "hud_map") || in(g, "hudmap") || in(g, "droplet") || in(g, "shadowmap") || in(f, "hudmap") ||
        in(f, "hud_map") || in(g, "walls_helper") ||      // (Barcelona: black walls that keep the sun out)
        in(f, "droplet") || g.compare(0, 3, "_cl") == 0)
        return "HELPERS";
    if (in(all, "ingame_ads") || in(all, "billboard_") || in(all, "ad_billboard") || in(g, "ad_space")) return "ADS";
    if (in(all, "reverse")) return "REVERSE";
    for (const char* k : { "sprint", "drift", "_small_", "stuntshow", "tutorial", "_versus", "_alt" })
        if (in(f, k)) return "OTHER_RACES";
    for (const char* k : { "special_event", "special_events", "intro", "counter", "lapcount", "unlock_car", "cinematic", "halloween",
                           "hotwheels", "xmas", "christmas", "countdown", "minigame", "main_visuals" })
        if (in(f, k)) return "EVENTS";
    if (in(n, "intro_") || in(g, "label_")) return "EVENTS";
    if (in(f, "/lod") || in(f, "_lod") || in(f, "/low") || in(f, "_low") || endsWith(stripExtension(g), "_low") ||
        endsWith(stripExtension(g), "_lowalpha"))
        return "LOD1";
    return "LOD0";
}

} // namespace

Model loadClaraLevel(const std::string& path, const Bytes& data, const AssetSource& src, std::vector<std::string>* report) {
    Model out;
    std::vector<ClaraNode> nodes = readClara(data.data(), data.size());
    if (nodes.empty()) { out.warnings.push_back("not a level this tool can read (.bclara)"); return out; }

    // the definitions, by path: this level's own, then the shared libraries'
    std::unordered_map<std::string, LevelMaterial> materials;
    std::unordered_map<std::string, ModelUse> uses;
    std::unordered_map<std::string, const ClaraNode*> entities;
    auto takeDefs = [&](const std::vector<ClaraNode>& list, const Bytes& bytes) {
        Reader r{ bytes.data(), bytes.size() };
        for (const ClaraNode& e : list) {
            if (e.kind != 'e') continue;
            bool mat = e.cls == "Material";
            bool def = e.cls == "BreakableDef" || e.cls == "UnbreakableDef" || e.cls == "StuntInitiatorDef" || e.cls == "Deco";
            if (!mat && !def) continue;
            std::string key = lowerAscii(e.folder + "/" + e.name);
            if (mat) { if (!materials.count(key)) materials.emplace(key, readMaterial(r, e)); }
            else if (!uses.count(key)) uses.emplace(key, readModelUse(r, e));
        }
    };
    Reader r{ data.data(), data.size() };
    takeDefs(nodes, data);
    for (const ClaraNode& e : nodes)
        if (e.kind == 'e') entities.emplace(lowerAscii(e.folder + "/" + e.name), &e);
    size_t libraries = 0;
    for (const char* lib : { "libraries.blibclara", "gameplay.blibclara", "garagelib.blibclara" }) {
        std::string at = src.find ? src.find(lib) : std::string();
        Bytes raw;
        if (at.empty() || !endsWith(lowerAscii(at), lib) || !src.read || !src.read(at, raw)) continue;
        takeDefs(readClara(raw.data(), raw.size()), raw);
        ++libraries;
    }

    std::unordered_map<std::string, Model> pigs;
    std::set<std::string> missing;
    std::map<std::string, size_t> meshAt;             // layer, part, picture, blend -> mesh
    std::map<std::string, std::string> materialKey;   // an exported material's name -> what it draws
    std::map<std::string, size_t> layers;
    size_t placed = 0;

    for (const ClaraNode& e : nodes) {
        if (e.kind != 'e') continue;
        std::string parent;
        bool direct = e.cls == "Deco" || e.cls == "SkyBox" || e.cls == "Billboard" || e.cls == "ArrowsDeco" ||
                      e.cls == "AnimatedDecoWithPhysicsAttachments";
        bool instance = e.cls == "Breakable" || e.cls == "Unbreakable" || e.cls == "DecoInstance" || e.cls == "StuntInitiator";
        if (!direct && !instance) continue;
        size_t p = skipAttachment(r, e, &parent);
        ModelUse use;
        if (direct) {
            auto it = uses.find(lowerAscii(e.folder + "/" + e.name));
            use = e.cls == "Deco" && it != uses.end() && entities[it->first] == &e ? it->second : readModelUse(r, e);
        } else {
            // the first path it names that is a definition with a model
            for (; p + 4 < e.end && !use.ok(); ++p) {
                size_t len = (size_t)data[p] | (size_t)data[p + 1] << 8;
                if (len < 3 || len > 400 || p + 2 + len > e.end || data[p + 2] != '/') continue;
                auto it = uses.find(lowerAscii(std::string((const char*)data.data() + p + 2, len)));
                if (it != uses.end()) use = it->second;
            }
        }
        if (!use.ok()) continue;
        std::string pigKey = lowerAscii(use.pig);
        auto pg = pigs.find(pigKey);
        if (pg == pigs.end()) {
            Model pm;
            std::string at = src.find ? src.find(use.pig) : std::string();
            Bytes raw;
            if (!at.empty() && src.read && src.read(at, raw)) pm = loadPig(at, raw, src, nullptr);
            if (!pm.valid) missing.insert(use.pig);
            pg = pigs.emplace(pigKey, std::move(pm)).first;
        }
        const Model& pm = pg->second;
        if (!pm.valid) continue;

        // its place, after that of whatever it is attached to
        Place g = placeOf(e);
        for (int depth = 0; depth < 8 && !parent.empty(); ++depth) {
            auto it = entities.find(lowerAscii(parent));
            parent.clear();
            if (it == entities.end() || it->second == &e) break;
            g = mulPlace(placeOf(*it->second), g);
            skipAttachment(r, *it->second, &parent);
        }
        Place T = toToolAxes(g);
        float det = T.m[0] * (T.m[5] * T.m[10] - T.m[6] * T.m[9]) - T.m[1] * (T.m[4] * T.m[10] - T.m[6] * T.m[8]) +
                    T.m[2] * (T.m[4] * T.m[9] - T.m[5] * T.m[8]);

        std::string layer = layerOf(e.folder, e.name, use.pig, e.cls == "SkyBox");
        std::string part = stripExtension(baseName(use.pig));
        bool any = false;
        for (const Mesh& s : pm.meshes) {
            // the .pig's own lower levels only next to the scenery itself
            std::string lod = s.lod == "HELPERS" ? s.lod : layer == "LOD0" ? s.lod : layer;
            if (layer != "LOD0" && s.lod != "LOD0" && s.lod != "HELPERS") continue;
            const LevelMaterial* lm = nullptr;
            {
                std::string want = lowerAscii(s.material), to;
                for (const auto& kv : use.materials) if (kv.first == want) to = kv.second;
                if (to.empty()) for (const auto& kv : use.materials) if (kv.first == "global material") to = kv.second;
                auto it = materials.find(to);
                if (it != materials.end()) lm = &it->second;
            }
            int8_t blend = -1;
            bool add = false, fade = false, puddle = false;
            std::vector<Layer> pics;
            if (lm) {
                auto in = [&](const char* k) { return lm->shader.find(k) != std::string::npos; };
                if (in("reflecting") || in("hud_map") || in("screenspace")) lod = "HELPERS";   // what the car and the wet road mirror
                pics = layersOf(*lm, s, src);
                blend = lm->blend == "Solid" ? 0 : lm->blend == "Transparent" ? 1 : lm->blend.empty() ? -1 : 2;
                add = lm->blend == "Additive" || lm->blend == "Screen";
                fade = blend > 0 && in("vcalpha") && s.colors.size() / 4 == s.positions.size() / 3;
                puddle = in("puddle");
            }
            if (pics.empty() || (pics.size() == 1 && pics[0].file.empty())) {
                // the model's own choice
                pics.assign(1, Layer());
                pics[0].file = lm ? textureRefPath(s.texture) : s.texture;
                pics[0].uvSet = s.uvFirst;
            }
            if (s.colors.size() / 4 != s.positions.size() / 3) pics.resize(1);
            size_t nv = s.positions.size() / 3;
            // red, green, blue: the second, third and fourth picture's share;
            // the first takes the rest
            auto weight = [&](uint32_t v, size_t k) {
                if (v >= nv) return 0.0f;
                const float* c = &s.colors[v * 4];
                if (k) return c[k - 1];
                float rest = 1.0f;
                for (size_t j = 1; j < pics.size(); ++j) rest -= c[j - 1];
                return std::max(0.0f, rest);
            };
            const int8_t itsBlend = blend;
            const bool itsFade = fade;
            for (size_t pic = 0; pic < pics.size(); ++pic) {
                blend = itsBlend;
                fade = itsFade;
                std::vector<uint32_t> tris, over;
                if (pics.size() == 1) tris = s.indices;
                else
                    for (size_t i = 0; i + 2 < s.indices.size(); i += 3) {
                        // one picture alone, or the first of those that show, solid ...
                        size_t low = pics.size(), shown = 0;
                        for (size_t k = 0; k < pics.size(); ++k) {
                            float most = 0;
                            for (int c = 0; c < 3; ++c) most = std::max(most, weight(s.indices[i + c], k));
                            if (most < 0.04f || pics[k].file.empty()) continue;
                            if (!shown++) low = k;
                            // ... and the next ones over it
                            else if (k == pic) over.insert(over.end(), { s.indices[i], s.indices[i + 1], s.indices[i + 2] });
                        }
                        if (low == pics.size()) low = 0;
                        if (low == pic) tris.insert(tris.end(), { s.indices[i], s.indices[i + 1], s.indices[i + 2] });
                    }
                for (int lay = 0; lay < 2; ++lay) {
                if (lay) { tris.swap(over); if (!tris.empty()) { blend = 3; fade = true; } }
                if (tris.empty()) continue;
                std::string tex = pics[pic].file;
                if (tex == "#" || tex == "%23") tex.clear();   // the game's "no picture"
                if (puddle) tex.clear();
                else if (lm && !tex.empty()) {
                    // the sea's shader colours a grey picture of ripples
                    bool sea = lm->shader.find("sea") != std::string::npos || lm->shader.find("water") != std::string::npos;
                    if (blend == 0 || blend == 3) tex = (sea ? "#shade:28525F:" : "#solid:FFFFFF:") + tex;
                    else if (add) tex = "#alpha:000000:" + tex;
                    else if (blend == 2) tex = "#multp:000000:" + tex;
                }
                std::string key = lod + "\x1f" + part + "\x1f" + s.material + "\x1f" + tex + "\x1f" + std::to_string(blend) + (fade ? "f" : "");
                auto at = meshAt.find(key);
                if (at == meshAt.end()) {
                    Mesh nm;
                    nm.part = part;
                    nm.lod = lod;
                    nm.texture = tex;
                    nm.blend = puddle ? 2 : blend;
                    nm.fade = fade;
                    memcpy(nm.color, s.color, sizeof(nm.color));
                    if (puddle) { nm.color[0] = 0.2f; nm.color[1] = 0.25f; nm.color[2] = 0.3f; nm.color[3] = 0.45f; }
                    // one exported material per picture and blend: two pieces may
                    // use one name for different things
                    std::string draws = tex + "\x1f" + std::to_string(nm.blend) + (add ? "+" : "") + (puddle ? "p" : ""),
                                base = s.material.empty() ? part : s.material;
                    nm.material = base;
                    for (int k = 2;; ++k) {
                        auto mk = materialKey.emplace(nm.material, draws);
                        if (mk.second) {
                            Material mt;
                            mt.name = nm.material;
                            mt.diffuse = tex;
                            mt.additive = add;
                            mt.alphaBlend = nm.blend > 0;
                            mt.twoSided = lm && lm->twoSided;
                            out.materials.push_back(mt);
                            break;
                        }
                        if (mk.first->second == draws) break;
                        nm.material = base + "_" + std::to_string(k);
                    }
                    nm.name = part + "_" + nm.material;
                    out.meshes.push_back(std::move(nm));
                    at = meshAt.emplace(key, out.meshes.size() - 1).first;
                }
                Mesh& d = out.meshes[at->second];
                uint32_t base = (uint32_t)(d.positions.size() / 3);
                // the vertices these triangles use
                std::vector<uint32_t> to(nv, UINT32_MAX), used;
                for (uint32_t& i : tris) {
                    if (i >= nv) i = 0;
                    if (to[i] == UINT32_MAX) { to[i] = (uint32_t)used.size(); used.push_back(i); }
                }
                for (uint32_t v : used) {
                    const float* a = &s.positions[v * 3];
                    for (int i = 0; i < 3; ++i)
                        d.positions.push_back(T.m[i * 4] * a[0] + T.m[i * 4 + 1] * a[1] + T.m[i * 4 + 2] * a[2] + T.m[i * 4 + 3]);
                    float w[3] = { 0, 1, 0 };
                    if (s.normals.size() == s.positions.size()) {
                        const float* b = &s.normals[v * 3];
                        for (int i = 0; i < 3; ++i) w[i] = T.m[i * 4] * b[0] + T.m[i * 4 + 1] * b[1] + T.m[i * 4 + 2] * b[2];
                        float L = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
                        if (L > 1e-8f) for (float& c : w) c /= L;
                    }
                    d.normals.insert(d.normals.end(), w, w + 3);
                    if (blend == 3) {
                        // how much of it shows over what is below, so that all
                        // come out with their own share; a centimetre up, for
                        // programs that draw both in one plane
                        float below = 0;
                        for (size_t k = 0; k <= pic; ++k) if (!pics[k].file.empty()) below += weight(v, k);
                        d.colors.insert(d.colors.end(), { 1.0f, 1.0f, 1.0f, below > 1e-4f ? std::min(1.0f, weight(v, pic) / below) : 0.0f });
                        size_t at3 = d.positions.size() - 3;
                        for (int i = 0; i < 3; ++i) d.positions[at3 + i] += w[i] * 0.01f * (float)pic;
                    } else if (fade) d.colors.insert(d.colors.end(), { 1.0f, 1.0f, 1.0f, s.colors[v * 4 + 3] });
                }
                // the uv sets, the picture's first; one a piece lacks is filled
                // with zeros when another has it
                const std::vector<float>* sets[3] = { &s.uvs, &s.uvs2, &s.uvs3 };   // the game's order again
                if (s.uvFirst == 2) { sets[0] = &s.uvs2; sets[1] = &s.uvs3; sets[2] = &s.uvs; }
                int first = pics[pic].uvSet;
                if (sets[first]->size() != nv * 2) first = 0;
                int order[3] = { first, first == 0 ? 1 : 0, first == 2 ? 1 : 2 };
                std::vector<float>* outs[3] = { &d.uvs, &d.uvs2, &d.uvs3 };
                for (int k = 0; k < 3; ++k) {
                    const std::vector<float>& from = *sets[order[k]];
                    bool has = from.size() == nv * 2;
                    if (!has && outs[k]->empty()) continue;
                    outs[k]->resize((size_t)base * 2, 0.0f);
                    for (uint32_t v : used) {
                        outs[k]->push_back(has ? from[v * 2] : 0.0f);
                        outs[k]->push_back(has ? from[v * 2 + 1] : 0.0f);
                    }
                }
                for (size_t i = 0; i + 2 < tris.size(); i += 3) {
                    uint32_t a = base + to[tris[i]], b = base + to[tris[i + 1]], c = base + to[tris[i + 2]];
                    if (det < 0) std::swap(b, c);
                    d.indices.insert(d.indices.end(), { a, b, c });
                }
                any = true;
                }
            }
        }
        if (any) { ++placed; ++layers[layer]; }
    }

    // a set the last pieces of a mesh lacked
    for (Mesh& me : out.meshes)
        for (std::vector<float>* u : { &me.uvs, &me.uvs2, &me.uvs3 })
            if (!u->empty()) u->resize(me.positions.size() / 3 * 2, 0.0f);
    for (Mesh& me : out.meshes) {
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
        report->push_back("Whole track, put together from its level file: " + std::to_string(placed) + " object(s) of " +
                          std::to_string(pigs.size() - missing.size()) + " different models, " +
                          std::to_string(out.meshes.size()) + " mesh(es)");
        std::string l;
        for (const auto& kv : layers) l += (l.empty() ? "" : ", ") + kv.first + " " + std::to_string(kv.second);
        if (!l.empty()) report->push_back("Objects per view (the list under the picture): " + l);
        if (!libraries) report->push_back("The shared libraries (libraries.blibclara) are not in the files opened: some props are left out");
        if (!missing.empty()) {
            std::string names;
            size_t k = 0;
            for (const std::string& m : missing) if (k++ < 4) names += (k > 1 ? ", " : "") + m;
            report->push_back(std::to_string(missing.size()) + " model(s) it names are not in the files opened: " + names +
                              (missing.size() > 4 ? " ..." : ""));
        }
    }
    if (!out.valid) {
        out.warnings.push_back(missing.empty() ? "this level places no models (a test level)"
                                               : "none of the " + std::to_string(missing.size()) + " models this level names are in the files opened");
    }
    (void)path;
    return out;
}

} // namespace gt
