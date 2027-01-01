// gt_audit.cpp - the checker: what looks wrong with a model or a sound
//
// Measures, not opinions of a human eye: each line says what was measured, so
// a false alarm can be told from a real fault. Nothing here changes a model.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace gt {

namespace {
struct Box {
    float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    void add(const float* p) { for (int a = 0; a < 3; ++a) { mn[a] = std::min(mn[a], p[a]); mx[a] = std::max(mx[a], p[a]); } }
    bool ok() const { return mx[0] >= mn[0]; }
    float size(int a) const { return mx[a] - mn[a]; }
    float mid(int a) const { return (mx[a] + mn[a]) * 0.5f; }
    float diag() const { return std::sqrt(size(0) * size(0) + size(1) * size(1) + size(2) * size(2)); }
};
float middle(std::vector<float> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}
bool hasWord(const std::string& s, std::initializer_list<const char*> words) {
    for (const char* w : words) if (s.find(w) != std::string::npos) return true;
    return false;
}
std::string pct(double f) { return std::to_string((int)std::lround(f * 100)) + "%"; }
std::string some(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size() && i < 4; ++i) s += (i ? ", " : "") + v[i];
    if (v.size() > 4) s += " ... (" + std::to_string(v.size()) + ")";
    return s;
}
bool isWheel(const Mesh& me) {
    std::string l = lowerAscii(me.name + " " + me.part);
    return hasWord(l, { "wheel", "tire", "tyre", "rim" }) && !hasWord(l, { "steer", "trim", "blur", "arch", "primary", "well", "spare" });
}
}

std::vector<std::string> auditModel(const Model& m, bool car, bool track, const AssetSource& src) {
    std::vector<std::string> out;
    std::vector<const Mesh*> use;
    std::vector<std::string> broken, noUv, flat, far, missing, inside, twice;
    std::map<std::string, std::string> seen;       // a part's geometry -> its name
    std::vector<Box> boxes;
    for (const Mesh& me : m.meshes) {
        const size_t v = me.positions.size() / 3;
        bool bad = me.positions.size() % 3 != 0 || me.indices.size() % 3 != 0 || (!me.uvs.empty() && me.uvs.size() != v * 2) ||
                   (!me.normals.empty() && me.normals.size() != v * 3);
        for (size_t i = 0; i < me.positions.size() && !bad; ++i) bad = !std::isfinite(me.positions[i]) || std::fabs(me.positions[i]) > 1e7f;
        for (size_t i = 0; i < me.uvs.size() && !bad; ++i) bad = !std::isfinite(me.uvs[i]);
        for (size_t i = 0; i < me.indices.size() && !bad; ++i) bad = me.indices[i] >= v;
        if (bad) { broken.push_back(me.name); continue; }
        if (me.lod != "LOD0" || me.indices.empty()) continue;
        use.push_back(&me);
        Box b;
        for (uint32_t i : me.indices) b.add(&me.positions[i * 3]);
        boxes.push_back(b);
        const bool pictured = !me.texture.empty();
        if (pictured && me.texture[0] != '#' && src.find && src.find(textureRefPath(me.texture)).empty()) missing.push_back(baseName(me.texture));
        else if (pictured && me.texture[0] == '#' && me.texture.compare(0, 5, "#img:") != 0 && src.find) {
            std::string p = textureRefPath(me.texture);
            if (!p.empty() && p[0] != '#' && src.find(p).empty()) missing.push_back(baseName(p));
        }
        if (pictured && me.uvs.empty()) noUv.push_back(me.name);
        // the UV map: area in the picture against area on the model
        double area = 0, collapsed = 0, turned = 0, withNormal = 0;
        float uvMax = 0;
        for (size_t t = 0; t + 2 < me.indices.size(); t += 3) {
            const uint32_t* ix = &me.indices[t];
            const float *a = &me.positions[ix[0] * 3], *c = &me.positions[ix[1] * 3], *d = &me.positions[ix[2] * 3];
            float e[3], f[3], n[3];
            for (int k = 0; k < 3; ++k) { e[k] = c[k] - a[k]; f[k] = d[k] - a[k]; }
            n[0] = e[1] * f[2] - e[2] * f[1]; n[1] = e[2] * f[0] - e[0] * f[2]; n[2] = e[0] * f[1] - e[1] * f[0];
            double A = 0.5 * std::sqrt((double)n[0] * n[0] + (double)n[1] * n[1] + (double)n[2] * n[2]);
            if (!(A > 0)) continue;
            area += A;
            if (!me.uvs.empty()) {
                const float *p = &me.uvs[ix[0] * 2], *q = &me.uvs[ix[1] * 2], *r = &me.uvs[ix[2] * 2];
                double U = std::fabs((double)(q[0] - p[0]) * (r[1] - p[1]) - (double)(r[0] - p[0]) * (q[1] - p[1]));
                if (U < 1e-10) collapsed += A;
                for (int k = 0; k < 3; ++k) uvMax = std::max({ uvMax, std::fabs(me.uvs[ix[k] * 2]), std::fabs(me.uvs[ix[k] * 2 + 1]) });
            }
            if (!me.normals.empty()) {
                double dot = 0;
                for (int k = 0; k < 3; ++k) dot += n[k] * (double)(me.normals[ix[0] * 3 + k] + me.normals[ix[1] * 3 + k] + me.normals[ix[2] * 3 + k]);
                withNormal += A;
                if (dot < 0) turned += A;
            }
        }
        // (a few flat parts are meant: a plain colour taken from one spot)
        if (pictured && !me.uvs.empty() && me.indices.size() >= 90 && area > 0 && collapsed > area * 0.5) flat.push_back(me.name + " " + pct(collapsed / area));
        if (pictured && uvMax > 256) far.push_back(me.name);
        if (withNormal > 0 && turned > withNormal * 0.7) inside.push_back(me.name);
        if (v >= 24) {
            uint32_t h = crc32Of((const uint8_t*)me.positions.data(), me.positions.size() * 4);
            std::string key = std::to_string(h) + "/" + std::to_string(v) + "/" + std::to_string(me.indices.size()) + "/" + me.texture;
            auto it = seen.emplace(key, me.name);
            if (!it.second) twice.push_back(me.name + " = " + it.first->second);
        }
    }
    auto put = [&](const char* what, const std::vector<std::string>& v) { if (!v.empty()) out.push_back(std::string(what) + ": " + some(v)); };
    put("BROKEN GEOMETRY", broken);
    put("TEXTURE NOT FOUND", missing);
    put("NO UV MAP on a textured part", noUv);
    put("UV MAP COLLAPSED (share of the part's area)", flat);
    put("UV MAP far out of the picture", far);
    put("FACES INSIDE OUT", inside);
    put("DRAWN TWICE in one place", twice);
    if (use.empty()) { if (broken.empty()) out.push_back("NOTHING IN LOD0"); return out; }

    if (car && use.size() >= 2) {
        Box body, wheels;
        size_t wheelParts = 0;
        for (size_t i = 0; i < use.size(); ++i) {
            if (isWheel(*use[i])) { ++wheelParts; wheels.add(boxes[i].mn); wheels.add(boxes[i].mx); }
            else { body.add(boxes[i].mn); body.add(boxes[i].mx); }
        }
        if (body.ok()) {
            // a part a long way from the rest
            std::vector<float> c[3];
            for (const Box& b : boxes) for (int a = 0; a < 3; ++a) c[a].push_back(b.mid(a));
            float mid[3] = { middle(c[0]), middle(c[1]), middle(c[2]) };
            std::vector<float> reach;
            for (const Box& b : boxes) reach.push_back(b.diag());
            float big = *std::max_element(reach.begin(), reach.end());
            std::vector<std::string> away;
            for (size_t i = 0; i < use.size(); ++i) {
                float s = 0;
                for (int a = 0; a < 3; ++a) s += (boxes[i].mid(a) - mid[a]) * (boxes[i].mid(a) - mid[a]);
                if (big > 0 && std::sqrt(s) > big * 1.2f) away.push_back(use[i]->name);
            }
            put("PARTS FAR FROM THE CAR", away);
        }
        const int L = body.ok() && body.size(0) >= body.size(2) ? 0 : 2, S = 2 - L;
        if (body.ok() && wheelParts && body.size(L) > 0 && body.size(S) > 0) {
            bool bike = body.size(S) < body.size(L) * 0.32f;
            // wheels' corners: which of the four have any
            int corner[4] = { 0, 0, 0, 0 };
            for (size_t i = 0; i < use.size(); ++i) {
                if (!isWheel(*use[i])) continue;
                for (uint32_t ix : use[i]->indices) {
                    const float* p = &use[i]->positions[ix * 3];
                    float l = (p[L] - body.mid(L)) / body.size(L), s = (p[S] - body.mid(S)) / body.size(S);
                    if (std::fabs(l) < 0.15f || (!bike && std::fabs(s) < 0.15f)) continue;
                    ++corner[(l > 0 ? 2 : 0) + (!bike && s > 0 ? 1 : 0)];
                }
            }
            int have = 0;
            for (int k = 0; k < 4; ++k) have += corner[k] > 0;
            if (have < (bike ? 2 : 4)) out.push_back("WHEELS at " + std::to_string(have) + " of " + (bike ? "2" : "4") + " places" + (have ? "" : " (all near the car's middle)"));
            if (have && body.size(1) > 0) {
                float up = (wheels.mn[1] - body.mn[1]) / body.size(1);
                if (up > 0.25f) out.push_back("WHEELS TOO HIGH: their lowest point is " + pct(up) + " of the body's height above its underside");
                if (up < -0.6f) out.push_back("WHEELS TOO LOW: " + pct(-up) + " of the body's height under it");
                float side = std::max(wheels.mx[S] - body.mx[S], body.mn[S] - wheels.mn[S]) / body.size(S);
                if (!bike && side > 0.12f) out.push_back("WHEELS STICK OUT " + pct(side) + " of the car's width past its side");
            }
        }
    }
    if (track && use.size() >= 30) {
        Box all;
        std::vector<float> mids[3], sizes;
        for (const Box& b : boxes) {
            for (int a = 0; a < 3; ++a) mids[a].push_back(b.mid(a));
            sizes.push_back(b.diag());
        }
        float c[3] = { middle(mids[0]), middle(mids[1]), middle(mids[2]) };
        std::vector<float> dist;
        for (const Box& b : boxes) {
            float s = 0;
            for (int a = 0; a < 3; ++a) s += (b.mid(a) - c[a]) * (b.mid(a) - c[a]);
            dist.push_back(std::sqrt(s));
        }
        float d = middle(dist), z = middle(sizes);
        if (d < z * 0.75f) {
            char t[128];
            snprintf(t, sizeof(t), "PIECES ON TOP OF EACH OTHER: half of %zu lie within %.3g of the middle, a piece being %.3g", boxes.size(), d, z);
            out.push_back(t);
        }
    }
    return out;
}

std::string auditSound(const Bytes& r) {
    if (r.empty()) return "EMPTY";
    if (r.size() < 12 || memcmp(r.data(), "RIFF", 4) || memcmp(r.data() + 8, "WAVE", 4)) return "";
    auto u16 = [&](size_t p) { return (uint32_t)(r[p] | r[p + 1] << 8); };
    auto u32 = [&](size_t p) { return u16(p) | u16(p + 2) << 16; };
    uint32_t fmt = 0, ch = 0, rate = 0, bits = 0;
    for (size_t q = 12; q + 8 <= r.size();) {
        uint32_t n = u32(q + 4);
        if (!memcmp(&r[q], "fmt ", 4) && q + 24 <= r.size()) { fmt = u16(q + 8); ch = u16(q + 10); rate = u32(q + 12); bits = u16(q + 22); }
        if (!memcmp(&r[q], "data", 4)) {
            if (!fmt || !ch || !rate) return "BAD WAV HEADER";
            size_t have = std::min<size_t>(n, r.size() - q - 8);
            if (!have) return "NO SOUND DATA";
            if (rate < 4000 || rate > 192000 || ch > 8) return "ODD WAV HEADER (" + std::to_string(rate) + " Hz, " + std::to_string(ch) + " channels)";
            if (fmt == 1 && bits == 16) {
                size_t s = have / 2, loud = 0, jumps = 0, quiet = 0;
                int last = 0;
                for (size_t i = 0; i < s; ++i) {
                    int v = (int16_t)u16(q + 8 + i * 2);
                    loud += v > 32600 || v < -32600;
                    quiet += v == 0;
                    if (ch == 1) { jumps += std::abs(v - last) > 30000; last = v; }
                }
                // (a badly decoded sound is noise: full scale all the time)
                if (s > 2000 && (loud > s / 4 || jumps > s / 8)) return "NOISE: " + pct((double)loud / s) + " of it at full scale";
                if (s > 2000 && quiet == s) return "SILENT";
            }
            return "";
        }
        if (n > r.size() - q - 8) break;
        q += 8 + (size_t)n + (n & 1);
    }
    return "NO SOUND DATA";
}

}  // namespace gt
