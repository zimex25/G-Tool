// gt_pictures.cpp - which picture a part takes, when the game does not say
//
// 1. The user's own choice: a material (or one part) of a model takes another
//    picture and another UV set. Kept in a small text file.
// 2. Asphalt 9's cars name their pictures in an encrypted database. Where the
//    usual rule leaves a material bare (decals, badges ...), the car's own
//    pictures are tried on it and the one its UV map was cut for is taken. And
//    a seat whose first UV set cannot belong to the sheet takes the set that can.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace gt {
namespace {

std::map<std::string, PicturePick> g_picks;      // model | material
std::string pickKey(const std::string& model, const std::string& material) { return lowerAscii(baseName(model)) + "|" + material; }

const std::vector<float>& uvSetOf(const Mesh& m, int s) { return s == 2 ? m.uvs3 : s == 1 ? m.uvs2 : m.uvs; }
void takeUvSet(Mesh& m, int s) {
    if (s == 1 && !m.uvs2.empty()) m.uvs.swap(m.uvs2);
    if (s == 2 && !m.uvs3.empty()) m.uvs.swap(m.uvs3);
}

// even samples over a mesh's UV map, by the triangles' size in space
template <class F> void overUv(const Mesh& m, const std::vector<float>& uv, int want, F f) {
    const size_t nv = m.positions.size() / 3;
    if (uv.size() != nv * 2) return;
    std::vector<double> sum;
    double total = 0;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const float *a = &m.positions[m.indices[t] * 3], *b = &m.positions[m.indices[t + 1] * 3], *c = &m.positions[m.indices[t + 2] * 3];
        double u[3], v[3];
        for (int k = 0; k < 3; ++k) { u[k] = b[k] - a[k]; v[k] = c[k] - a[k]; }
        double x = u[1] * v[2] - u[2] * v[1], y = u[2] * v[0] - u[0] * v[2], z = u[0] * v[1] - u[1] * v[0];
        total += std::sqrt(x * x + y * y + z * z);
        sum.push_back(total);
    }
    if (!(total > 0) || !std::isfinite(total)) return;
    size_t t = 0;
    for (int i = 0; i < want; ++i) {
        const double at = total * (i + .5) / want;
        while (t + 1 < sum.size() && sum[t] < at) ++t;
        float r = std::fmod((i + 1) * .7548777f, 1.0f), s = std::fmod((i + 1) * .5698403f, 1.0f);
        if (r + s > 1) { r = 1 - r; s = 1 - s; }
        const uint32_t *q = &m.indices[t * 3];
        float p[2];
        for (int k = 0; k < 2; ++k) p[k] = uv[q[0] * 2 + k] * (1 - r - s) + uv[q[1] * 2 + k] * r + uv[q[2] * 2 + k] * s;
        if (std::isfinite(p[0]) && std::isfinite(p[1])) f(p[0], p[1]);
    }
}

// where a picture has something on it: not see-through, not its background
struct Ink {
    int w = 0, h = 0;
    std::vector<uint8_t> on;
    double share = 0;
    bool at(float u, float v) const {
        u -= std::floor(u); v -= std::floor(v);
        int x = std::min(w - 1, (int)(u * w)), y = std::min(h - 1, (int)((1 - v) * h));
        return on[(size_t)std::max(0, y) * w + std::max(0, x)] != 0;
    }
};
Ink inkOf(const Image& img) {
    Ink k;
    if (!img.ok()) return k;
    k.w = std::min(512, img.width); k.h = std::min(512, img.height);
    k.on.resize((size_t)k.w * k.h);
    std::map<uint32_t, size_t> often;
    std::vector<uint32_t> col(k.on.size());
    size_t clear = 0;
    for (int y = 0; y < k.h; ++y)
        for (int x = 0; x < k.w; ++x) {
            const uint8_t* p = &img.pixels[((size_t)(y * (int64_t)img.height / k.h) * img.width + x * (int64_t)img.width / k.w) * img.channels];
            uint32_t c = img.channels >= 3 ? (uint32_t)(p[0] >> 3) << 10 | (p[1] >> 3) << 5 | (p[2] >> 3) : p[0] >> 3;
            if (img.channels == 4 && p[3] < 16) { c = 0xFFFFFF; ++clear; }
            col[(size_t)y * k.w + x] = c;
            ++often[c];
        }
    uint32_t back = 0xFFFFFF;
    if (clear * 20 < col.size()) {
        size_t most = 0;
        for (const auto& o : often) if (o.second > most) { most = o.second; back = o.first; }
        if (most * 10 < col.size()) back = 0xFFFFFE;     // (covered from edge to edge: no background)
    }
    size_t n = 0;
    for (size_t i = 0; i < col.size(); ++i) { k.on[i] = col[i] != back; n += k.on[i]; }
    k.share = (double)n / col.size();
    return k;
}

struct Box { float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f }; bool any = false; };
Box uvBox(const Mesh& m, int s) {
    Box b;
    const auto& uv = uvSetOf(m, s);
    if (uv.size() != m.positions.size() / 3 * 2) return b;
    for (size_t i = 0; i < uv.size(); ++i) {
        if (!std::isfinite(uv[i])) return Box();
        b.lo[i & 1] = std::min(b.lo[i & 1], uv[i]);
        b.hi[i & 1] = std::max(b.hi[i & 1], uv[i]);
    }
    b.any = !uv.empty();
    return b;
}
bool onSheet(const Box& b) { return b.any && b.hi[0] - b.lo[0] <= 1.02f && b.hi[1] - b.lo[1] <= 1.02f; }
bool flat(const Box& b) { return !b.any || b.hi[0] - b.lo[0] < .004f || b.hi[1] - b.lo[1] < .004f; }

const int kGrid = 64;
}  // namespace

void setPicturePick(const std::string& model, const std::string& material, const PicturePick* p) {
    if (p) g_picks[pickKey(model, material)] = *p; else g_picks.erase(pickKey(model, material));
}
const PicturePick* picturePick(const std::string& model, const std::string& material) {
    auto it = g_picks.find(pickKey(model, material));
    return it == g_picks.end() ? nullptr : &it->second;
}
std::string picturePicksText() {
    std::string s = "# G Tool: pictures chosen by hand.  model | material = uv set | picture\n";
    for (const auto& k : g_picks) s += k.first + " = " + std::to_string(k.second.uv + 1) + " | " + k.second.texture + "\n";
    return s;
}
void readPicturePicks(const std::string& text) {
    g_picks.clear();
    size_t at = 0;
    while (at < text.size()) {
        size_t e = std::min(text.find('\n', at), text.size());
        std::string l = text.substr(at, e - at);
        at = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        size_t eq = l.rfind(" = "), bar = eq == std::string::npos ? eq : l.find(" | ", eq);
        if (l.empty() || l[0] == '#' || bar == std::string::npos || l.find('|') > eq) {
            // ("= 2 |" with no picture: only the UV set)
            if (l.empty() || l[0] == '#' || eq == std::string::npos || l.find('|') > eq || l.size() < eq + 6 || l.back() != '|') continue;
            bar = l.size() - 2;
        }
        PicturePick p;
        p.uv = std::max(0, std::min(2, atoi(l.c_str() + eq + 3) - 1));
        if (bar + 3 <= l.size()) p.texture = l.substr(bar + 3);
        g_picks[l.substr(0, eq)] = p;
    }
}

int applyPicturePicks(const std::string& model, Model& m) {
    if (g_picks.empty()) return 0;
    int n = 0;
    std::map<std::string, const PicturePick*> seen;
    for (Mesh& me : m.meshes) {
        auto it = seen.find(me.material);
        if (it == seen.end()) it = seen.emplace(me.material, picturePick(model, me.material)).first;
        if (!it->second) continue;
        takeUvSet(me, it->second->uv);
        if (!it->second->texture.empty()) {
            me.texture = it->second->texture;
            me.color[0] = me.color[1] = me.color[2] = me.color[3] = 1;
            me.light.clear();
        }
        ++n;
    }
    for (Material& mt : m.materials) {
        auto it = seen.find(mt.name);
        if (it == seen.end() || !it->second || it->second->texture.empty()) continue;
        mt.diffuse = it->second->texture;
        mt.color[0] = mt.color[1] = mt.color[2] = mt.color[3] = 1;
    }
    return n;
}

// does this material go bare on purpose? (glass, lamps, plain metal ...)
static bool plainOnPurpose(const std::string& l) {
    for (const char* k : { "glass", "light", "emissive", "chrome", "mirror", "lens", "black", "metal", "rubber", "plastic", "brake", "disc",
                           "shadow", "occl", "tire", "tyre", "lod", "licen", "driver", "carpaint", "motion", "caliper", "carbon" })
        if (l.find(k) != std::string::npos) return true;
    return false;
}

int autoPictures(Model& m, const std::vector<std::string>& pictures, const std::function<bool(const std::string&, Image&)>& decode,
                 std::vector<std::string>* report) {
    int done = 0;
    // ---- seats: the UV set that can belong to the sheet ----
    std::string tiled;
    for (const std::string& p : pictures) if (lowerAscii(baseName(p)).find("tiled") != std::string::npos) tiled = p;
    auto named = [](const Mesh& me, const char* w) { return lowerAscii(me.part + " " + me.material).find(w) != std::string::npos; };
    auto inside = [&](const Mesh& me) { return named(me, "interior") || named(me, "cockpit") || named(me, "tiled") || named(me, "fabric") || named(me, "leather"); };
    auto seat = [&](const Mesh& me) { return named(me, "seat"); };
    std::vector<size_t> seats;
    for (size_t i = 0; i < m.meshes.size(); ++i)
        if ((seat(m.meshes[i]) || inside(m.meshes[i])) && m.meshes[i].lod != "HELPERS" && !m.meshes[i].uvs.empty()) seats.push_back(i);
    if (!seats.empty()) {
        // where the other parts of the same sheet lie
        std::map<std::string, std::vector<uint8_t>> used;
        for (const Mesh& me : m.meshes) {
            if (seat(me) || me.lod != "LOD0" || me.texture.empty()) continue;
            auto& g = used[me.texture];
            g.resize(kGrid * kGrid);
            overUv(me, me.uvs, 12000, [&](float u, float v) {
                u -= std::floor(u); v -= std::floor(v);
                g[(size_t)std::min(kGrid - 1, (int)(v * kGrid)) * kGrid + std::min(kGrid - 1, (int)(u * kGrid))] = 1;
            });
        }
        auto taken = [&](const Mesh& me, int s) {
            auto it = used.find(me.texture);
            size_t n = 0, hit = 0;
            if (it == used.end()) return 0.0;
            overUv(me, uvSetOf(me, s), 2000, [&](float u, float v) {
                u -= std::floor(u); v -= std::floor(v);
                ++n;
                hit += it->second[(size_t)std::min(kGrid - 1, (int)(v * kGrid)) * kGrid + std::min(kGrid - 1, (int)(u * kGrid))];
            });
            return n ? (double)hit / n : 1.0;
        };
        std::map<std::string, int> how;
        for (size_t i : seats) {
            Mesh& me = m.meshes[i];
            if (me.texture.empty()) continue;
            const Box own = uvBox(me, 0);
            const double over = taken(me, 0);
            const bool bad = !onSheet(own) || (seat(me) && (flat(own) || over > .6));
            if (!bad) continue;
            int best = 0;
            for (int s = 1; s <= 2; ++s) {
                Box b = uvBox(me, s);
                if (!flat(b) && onSheet(b) && taken(me, s) < .2 && !best) best = s;
            }
            if (best) { takeUvSet(me, best); ++how["uv set " + std::to_string(best + 1)]; ++done; }
            else if (!flat(own) && !onSheet(own) && !tiled.empty()) { me.texture = tiled; me.material += "_tiled"; ++how["the car's tiled picture"]; ++done; }
        }
        for (const auto& h : how) if (report) report->push_back("seats and interior: " + std::to_string(h.second) + " part(s) took " + h.first);
    }
    // ---- bare materials: the picture their UV map was cut for ----
    std::map<std::string, std::vector<size_t>> bare;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const Mesh& me = m.meshes[i];
        if (me.texture.empty() && me.lod != "HELPERS" && !me.material.empty() && !plainOnPurpose(lowerAscii(me.material))) bare[me.material].push_back(i);
    }
    if (bare.empty()) return done;
    std::vector<std::pair<std::string, Ink>> inks;
    for (const std::string& p : pictures) {
        Image img;
        if (decode(p, img)) inks.push_back({ p, inkOf(img) });
    }
    for (const auto& b : bare) {
        double best = 0;
        const std::string* pic = nullptr;
        int set = 0;
        for (const auto& k : inks) {
            if (!k.second.w || k.second.share > .97 || k.second.share < .001) continue;
            for (int s = 0; s < 3; ++s) {
                size_t n = 0, on = 0;
                bool fits = true;
                for (size_t i : b.second) {
                    const Mesh& me = m.meshes[i];
                    Box x = uvBox(me, s);
                    if (flat(x) || !onSheet(x)) { fits = false; break; }
                    overUv(me, uvSetOf(me, s), 1500, [&](float u, float v) { ++n; on += k.second.at(u, v); });
                }
                if (!fits || n < 100) continue;
                // how much more of the picture's ink than chance would give
                double in = (double)on / n, gain = (in - k.second.share) / (1 - k.second.share);
                bool named = false;
                std::string l = lowerAscii(b.first), pn = lowerAscii(baseName(k.first));
                for (const char* w : { "decal", "livery", "sticker" }) if (l.find(w) != std::string::npos && pn.find(w) != std::string::npos) named = true;
                if (named) gain += .15;
                if (gain > best + .02) { best = gain; pic = &k.first; set = s; }
            }
        }
        if (!pic || best < .35) {
            if (report) report->push_back(b.first + ": no picture fits it for sure; the Pictures button sets one by hand");
            continue;
        }
        for (size_t i : b.second) {
            Mesh& me = m.meshes[i];
            takeUvSet(me, set);
            me.texture = *pic;
            me.color[0] = me.color[1] = me.color[2] = me.color[3] = 1;
        }
        for (Material& mt : m.materials) if (mt.name == b.first) { mt.diffuse = *pic; for (float& c : mt.color) c = 1; }
        ++done;
        if (report) report->push_back(b.first + ": " + baseName(*pic) + ", UV set " + std::to_string(set + 1) + " (found by its UV map)");
    }
    return done;
}

}  // namespace gt
