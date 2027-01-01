// gt_anim.cpp - Glitch .bdae animations: read, bound to a model's nodes, posed
//
// 64-bit BRES (checked against real files of version 0.0.0.911, key by key):
//   root +0x40  array of animations, 40 bytes: name, array of samplers,
//               array of channels
//   root +0x4c  offset to the key data: array of segments, 32 bytes:
//               u32 start, end (ms), u32, u32, u64 offset (from itself), u64 size
//               a segment: array of sources { u32 bytes, offset }
//   root +0x54  array of clips, 24 bytes: name, u32 start, end (ms)
//   sampler (32 bytes): u32 interpolation; the times: u32 type, components,
//               source; the values: u32 type, components, source,
//               u16 offset, u16 stride
//   channel (24 bytes): node name, u32 what (1 place, 5 turn, 10 size)
// Times are frames at 30 a second. Types as in a mesh: 1 u8, 3 u16, 4 i32, 6 float.
//
// 32-bit BRES (Asphalt 6 and 7): the same records are looked for with 4-byte
// pointers, and only believed when every part of them fits. Not seen on real files.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace gt {
namespace {

struct In {
    const Bytes& b;
    bool ok(size_t o, size_t l) const { return o <= b.size() && l <= b.size() - o; }
    uint32_t u32(size_t o) const { if (!ok(o, 4)) return 0; uint32_t v; memcpy(&v, &b[o], 4); return v; }
    uint64_t u64(size_t o) const { if (!ok(o, 8)) return 0; uint64_t v; memcpy(&v, &b[o], 8); return v; }
    float f32(size_t o) const { if (!ok(o, 4)) return 0; float v; memcpy(&v, &b[o], 4); return v; }
    size_t from(size_t o) const { return (size_t)((int64_t)o + (int32_t)u32(o)); }
    uint32_t arr(size_t o, size_t& at, size_t each) const {
        uint32_t c = u32(o);
        at = from(o + 4);
        if (!c || c > 2000000 || !ok(at, (size_t)c * each)) { at = 0; return 0; }
        return c;
    }
    std::string str(uint64_t p) const {
        if (p < 4 || !ok((size_t)p, 1)) return std::string();
        uint32_t l = u32((size_t)p - 4);
        if (!l || l > 512 || !ok((size_t)p, l)) return std::string();
        std::string s((const char*)&b[(size_t)p], l);
        while (!s.empty() && !s.back()) s.pop_back();
        for (unsigned char c : s) if (c < 32) return std::string();
        return s;
    }
};

std::string nodeOf(std::string s) {
    if (s.size() > 5 && s.compare(s.size() - 5, 5, "-node") == 0) s.resize(s.size() - 5);
    return s;
}

const int kSize[7] = { 1, 1, 2, 2, 4, 4, 4 };
struct Src { size_t bytes, at; };

// one sampler's keys; `what` as a channel names it
bool readTrack(const In& in, size_t S, const std::vector<Src>& src, uint32_t what, AnimTrack& t) {
    uint32_t w[8];
    for (int i = 0; i < 8; ++i) w[i] = in.u32(S + 4 * i);
    if (w[1] > 6 || w[2] != 1 || w[3] >= src.size() || w[4] != 6 || !w[5] || w[5] > 4 || w[6] >= src.size()) return false;
    t.hold = w[0] == 0;
    t.comps = (int)w[5];
    if (what == 1 && w[5] == 3) t.kind = AnimTrack::Place;
    else if (what == 5 && w[5] == 4) t.kind = AnimTrack::Turn;
    else if (what == 10 && w[5] == 3) t.kind = AnimTrack::Size;
    else if (what >= 2 && what <= 4 && w[5] == 1) { t.kind = AnimTrack::Place; t.only = (int)what - 2; }
    else if (what >= 11 && what <= 13 && w[5] == 1) { t.kind = AnimTrack::Size; t.only = (int)what - 11; }
    else return false;
    const Src &a = src[w[3]], &v = src[w[6]];
    size_t n = a.bytes / kSize[w[1]], off = w[7] & 0xFFFF, step = w[7] >> 16;
    if (!step) step = 4 * (size_t)w[5];
    if (!n || n > 4000000 || off + (n - 1) * step + 4 * (size_t)w[5] > v.bytes) return false;
    for (size_t i = 0; i < n; ++i) {
        size_t o = a.at + i * kSize[w[1]];
        double f = 0;
        switch (w[1]) {
        case 0: f = (int8_t)in.b[o]; break;
        case 1: f = in.b[o]; break;
        case 2: { int16_t s; memcpy(&s, &in.b[o], 2); f = s; break; }
        case 3: { uint16_t s; memcpy(&s, &in.b[o], 2); f = s; break; }
        case 4: f = (int32_t)in.u32(o); break;
        case 5: f = in.u32(o); break;
        default: f = in.f32(o); break;
        }
        float sec = (float)(w[1] == 6 ? f : f / 30.0);
        if (!std::isfinite(sec) || (i && sec < t.times.back())) return false;
        t.times.push_back(sec);
        for (uint32_t c = 0; c < w[5]; ++c) {
            float x = in.f32(v.at + off + i * step + 4 * c);
            if (!std::isfinite(x)) return false;
            t.values.push_back(x);
        }
    }
    return true;
}

bool read64(const In& in, Animation& a) {
    const size_t R = (size_t)in.u64(0x28);
    if (!in.ok(R, 0x68)) return false;
    size_t at;
    uint32_t n = in.arr(R + 0x40, at, 40);
    if (!n) return false;
    size_t T = in.from(R + 0x4c), sg;
    if (!in.arr(T, sg, 32)) return false;
    size_t D = (size_t)(sg + 16 + in.u64(sg + 16)), sa;
    uint32_t ns = in.ok(D, 8) ? in.arr(D, sa, 8) : 0;
    std::vector<Src> src;
    for (uint32_t i = 0; i < ns; ++i) {
        Src s{ in.u32(sa + 8 * (size_t)i), in.from(sa + 8 * (size_t)i + 4) };
        if (!in.ok(s.at, s.bytes)) return false;
        src.push_back(s);
    }
    for (uint32_t i = 0; i < n; ++i) {
        size_t e = at + 40 * (size_t)i, s, c;
        uint32_t cs = in.arr(e + 8, s, 32), cc = in.arr(e + 16, c, 24);
        for (uint32_t k = 0; k < std::min(cs, cc); ++k) {
            AnimTrack t;
            t.node = nodeOf(in.str(in.u64(c + 24 * (size_t)k)));
            if (t.node.empty() || !readTrack(in, s + 32 * (size_t)k, src, in.u32(c + 24 * (size_t)k + 8), t)) { ++a.skipped; continue; }
            a.tracks.push_back(std::move(t));
        }
    }
    size_t cl;
    uint32_t nc = in.arr(R + 0x54, cl, 24);
    for (uint32_t i = 0; i < nc; ++i) {
        AnimClip c;
        c.name = in.str(in.u64(cl + 24 * (size_t)i));
        c.start = in.u32(cl + 24 * (size_t)i + 8) / 1000.0f;
        c.end = in.u32(cl + 24 * (size_t)i + 12) / 1000.0f;
        if (!c.name.empty() && c.end >= c.start && c.end < 36000) a.clips.push_back(c);
    }
    return !a.tracks.empty();
}

// Asphalt 6 / 7: looked for, each step checked against the next
bool read32(const In& in, Animation& a) {
    const size_t R = in.u32(0x20);
    if (!in.ok(R, 0x40)) return false;
    auto whatOf = [](const std::string& s) -> uint32_t {
        auto ends = [&](const char* k) { size_t l = strlen(k); return s.size() > l && s.compare(s.size() - l, l, k) == 0; };
        return ends("-node-translation") ? 1 : ends("-node-rotation") ? 5 : ends("-node-scale") ? 10 : 0;
    };
    for (size_t o = 4; o + 8 <= 0xC0 && in.ok(R + o, 8); o += 4) {
        uint32_t n = in.u32(R + o), at = in.u32(R + o + 4);
        if (!n || n > 200000 || !in.ok(at, 16) || !whatOf(in.str(in.u32(at)))) continue;
        size_t each = 0;
        for (size_t s = 12; s <= 64 && !each; s += 4) {
            bool good = true;
            for (uint32_t i = 0; i < std::min(n, 8u) && good; ++i) good = in.ok(at + s * i, s) && !in.str(in.u32(at + s * i)).empty();
            if (good && n > 1) each = s;
        }
        if (n == 1) each = 28;
        if (!each) continue;
        struct Found { std::string node; uint32_t what; size_t sampler; };
        std::vector<Found> got;
        uint32_t top = 0;
        for (uint32_t i = 0; i < n && in.ok(at + each * i, each); ++i) {
            size_t e = at + each * i;
            Found f{ std::string(), whatOf(in.str(in.u32(e))), 0 };
            for (size_t q = 4; q + 8 <= each; q += 4) {
                uint32_t c = in.u32(e + q), p = in.u32(e + q + 4);
                if (c != 1 || !in.ok(p, 20)) continue;
                std::string s = in.str(in.u32(p));
                if (s.size() > 5 && s.compare(s.size() - 5, 5, "-node") == 0) f.node = nodeOf(s);
                else if (in.ok(p, 32) && in.u32(p) < 8 && in.u32(p + 4) <= 6 && in.u32(p + 8) == 1 && in.u32(p + 16) == 6) f.sampler = p;
            }
            if (!f.what || f.node.empty() || !f.sampler) continue;
            top = std::max({ top, in.u32(f.sampler + 12), in.u32(f.sampler + 24) });
            got.push_back(f);
        }
        if (got.empty() || top > 1000000) continue;
        // the sources: u32 count, pointer to { u32 bytes, pointer }
        for (size_t p = 0x24; in.ok(p, 8); p += 4) {
            uint32_t c = in.u32(p), q = in.u32(p + 4);
            if (c != top + 1 || !in.ok(q, (size_t)c * 8)) continue;
            for (size_t skip : { (size_t)0, (size_t)4 }) {
                std::vector<Src> src;
                for (uint32_t i = 0; i < c; ++i) {
                    Src s{ in.u32(q + 8 * (size_t)i), (size_t)in.u32(q + 8 * (size_t)i + 4) + skip };
                    if (!s.bytes || !in.ok(s.at, s.bytes)) break;
                    src.push_back(s);
                }
                if (src.size() != c) break;
                Animation t;
                for (const Found& f : got) {
                    AnimTrack k;
                    k.node = f.node;
                    if (!readTrack(in, f.sampler, src, f.what, k)) break;
                    bool unit = true;
                    if (k.kind == AnimTrack::Turn)
                        for (size_t v = 0; v + 3 < k.values.size() && unit; v += 4) {
                            float l = 0;
                            for (int z = 0; z < 4; ++z) l += k.values[v + z] * k.values[v + z];
                            unit = std::fabs(l - 1) < 0.05f;
                        }
                    if (!unit) break;
                    t.tracks.push_back(std::move(k));
                }
                if (t.tracks.size() != got.size()) continue;
                a = std::move(t);
                return true;
            }
        }
    }
    return false;
}

struct M4 { float m[16]; };
M4 mul(const M4& a, const M4& b) {
    M4 r;
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 4; ++i) {
            r.m[c * 4 + i] = 0;
            for (int k = 0; k < 4; ++k) r.m[c * 4 + i] += a.m[k * 4 + i] * b.m[c * 4 + k];
        }
    return r;
}
M4 trs(const float t[3], const float q[4], const float s[3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3], l = std::sqrt(x * x + y * y + z * z + w * w);
    if (l > 1e-12f) { x /= l; y /= l; z /= l; w /= l; } else { x = y = z = 0; w = 1; }
    M4 r;
    float R[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 2 * (x * y - z * w), 1 - 2 * (x * x + z * z),
                   2 * (y * z + x * w), 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) };
    for (int c = 0; c < 3; ++c) {
        for (int i = 0; i < 3; ++i) r.m[c * 4 + i] = R[c * 3 + i] * s[c];
        r.m[c * 4 + 3] = 0;
    }
    r.m[12] = t[0]; r.m[13] = t[1]; r.m[14] = t[2]; r.m[15] = 1;
    return r;
}
bool inverse(const M4& a, M4& r) {
    const float* m = a.m;
    double A = m[0], B = m[4], C = m[8], D = m[1], E = m[5], F = m[9], G = m[2], H = m[6], K = m[10];
    double det = A * (E * K - F * H) - B * (D * K - F * G) + C * (D * H - E * G);
    if (std::fabs(det) < 1e-18) return false;
    double i[9] = { (E * K - F * H) / det, (C * H - B * K) / det, (B * F - C * E) / det, (F * G - D * K) / det, (A * K - C * G) / det,
                    (C * D - A * F) / det, (D * H - E * G) / det, (B * G - A * H) / det, (A * E - B * D) / det };
    for (int row = 0; row < 3; ++row) {
        for (int c = 0; c < 3; ++c) r.m[c * 4 + row] = (float)i[row * 3 + c];
        r.m[12 + row] = (float)-(i[row * 3] * m[12] + i[row * 3 + 1] * m[13] + i[row * 3 + 2] * m[14]);
    }
    r.m[3] = r.m[7] = r.m[11] = 0;
    r.m[15] = 1;
    return true;
}

void bend(const Skin& k, const std::vector<M4>& world, Mesh& out) {
    std::vector<M4> bone(k.nodes.size());
    std::vector<uint8_t> has(k.nodes.size(), 0);
    for (size_t j = 0; j < bone.size(); ++j) {
        if (k.nodes[j] < 0 || k.nodes[j] >= (int)world.size()) continue;
        M4 b;
        memcpy(b.m, &k.bind[j * 16], sizeof(b.m));
        bone[j] = mul(world[k.nodes[j]], b);
        has[j] = 1;
    }
    const size_t nv = k.rest.size() / 3;
    const bool normals = k.restNormals.size() == k.rest.size() && out.normals.size() == k.rest.size();
    for (size_t v = 0; v < nv; ++v) {
        float M[12] = { 0 }, sum = 0;
        for (int z = 0; z < 4; ++z) {
            const float w = k.weights[v * 4 + z];
            const size_t j = k.joints[v * 4 + z];
            if (w <= 0 || j >= bone.size() || !has[j]) continue;
            sum += w;
            for (int c = 0; c < 4; ++c) for (int r = 0; r < 3; ++r) M[c * 3 + r] += w * bone[j].m[c * 4 + r];
        }
        if (sum <= 1e-6f) continue;
        const float* p = &k.rest[v * 3];
        for (int r = 0; r < 3; ++r) out.positions[v * 3 + r] = (M[r] * p[0] + M[3 + r] * p[1] + M[6 + r] * p[2] + M[9 + r]) / sum;
        if (!normals) continue;
        const float* q = &k.restNormals[v * 3];
        float d[3], l = 0;
        for (int r = 0; r < 3; ++r) { d[r] = M[r] * q[0] + M[3 + r] * q[1] + M[6 + r] * q[2]; l += d[r] * d[r]; }
        l = std::sqrt(l);
        if (l > 1e-9f) for (int r = 0; r < 3; ++r) out.normals[v * 3 + r] = d[r] / l;
    }
}

std::vector<M4> worldOf(const Model& m, const std::vector<AnimNode>& nodes) {
    std::vector<M4> w(nodes.size());
    M4 root;
    memcpy(root.m, m.nodeRoot, sizeof(root.m));
    for (size_t i = 0; i < nodes.size(); ++i) {
        const AnimNode& x = nodes[i];
        w[i] = mul(x.parent >= 0 && x.parent < (int)i ? w[x.parent] : root, trs(x.t, x.q, x.s));
    }
    return w;
}

std::string nodeKey(const std::string& s) { return lowerAscii(nodeOf(s)); }

}  // namespace

void sampleTrack(const AnimTrack& t, float sec, float out[4]) {
    const int c = t.comps;
    const size_t n = t.times.size();
    size_t i = std::upper_bound(t.times.begin(), t.times.end(), sec) - t.times.begin();
    size_t a = i ? i - 1 : 0, b = std::min(i, n - 1);
    float f = t.hold || t.times[b] <= t.times[a] ? 0 : std::min(1.0f, std::max(0.0f, (sec - t.times[a]) / (t.times[b] - t.times[a])));
    const float *x = &t.values[a * c], *y = &t.values[b * c];
    float sign = 1;
    if (t.kind == AnimTrack::Turn && x[0] * y[0] + x[1] * y[1] + x[2] * y[2] + x[3] * y[3] < 0) sign = -1;
    for (int k = 0; k < c; ++k) out[k] = x[k] * (1 - f) + y[k] * f * sign;
    if (t.kind == AnimTrack::Turn) {
        float l = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
        if (l > 1e-9f) for (int k = 0; k < 4; ++k) out[k] /= l;
    }
}

bool loadBdaeAnimation(const uint8_t* data, size_t len, Animation& a) {
    a = Animation();
    Bytes raw;
    if (!bdaeInner(data, len, raw) || raw.size() < 0x40) return false;
    In in{ raw };
    if (!(isBres32(raw.data(), raw.size()) ? read32(in, a) : read64(in, a))) return false;
    for (const AnimTrack& t : a.tracks) a.length = std::max(a.length, t.times.back());
    if (a.clips.empty()) a.clips.push_back(AnimClip{ "all", 0, a.length });
    return true;
}

size_t animationFit(const Model& m, const Animation& a) {
    std::set<std::string> have;
    for (const AnimNode& n : m.nodes) have.insert(nodeKey(n.name));
    std::set<std::string> hit;
    for (const AnimTrack& t : a.tracks) if (have.count(nodeKey(t.node))) hit.insert(nodeKey(t.node));
    return hit.size();
}

bool animationMoves(const Animation& a) {
    for (const AnimTrack& t : a.tracks)
        for (size_t i = t.comps; i < t.values.size(); ++i) if (std::fabs(t.values[i] - t.values[i - t.comps]) > 1e-5f) return true;
    return false;
}

bool sameNode(const std::string& a, const std::string& b) { return nodeKey(a) == nodeKey(b); }

bool toNodeSpace(const Model& m, int node, Mesh& me) {
    if (node < 0 || node >= (int)m.nodes.size()) return false;
    M4 inv;
    if (!inverse(worldOf(m, m.nodes)[node], inv)) return false;
    Model one;
    one.meshes.push_back(std::move(me));
    transformModel(one, inv.m);
    me = std::move(one.meshes[0]);
    return true;
}

// Files list a skin's bones last to first (real files of version 911: every
// matrix then is exactly its node's). Taken the way round that fits.
void orderBones(const Model& m, Skin& s) {
    const std::vector<M4> w = worldOf(m, m.nodes);
    M4 root, inv;
    memcpy(root.m, m.nodeRoot, sizeof(root.m));
    if (!inverse(root, inv)) return;
    const size_t n = s.nodes.size();
    double off[2] = { 0, 0 };
    for (int back = 0; back < 2; ++back)
        for (size_t j = 0; j < n; ++j) {
            int node = s.nodes[back ? n - 1 - j : j];
            if (node < 0 || node >= (int)w.size()) continue;
            M4 b;
            memcpy(b.m, &s.bind[j * 16], sizeof(b.m));
            b = mul(mul(inv, w[node]), b);
            double d = 0;
            for (int k = 0; k < 16; ++k) d += std::fabs(b.m[k] - (k % 5 == 0 ? 1.0f : 0.0f)) / (k >= 12 && k < 15 ? 10 : 1);
            off[back] += std::min(d, 10.0);
        }
    if (off[1] <= off[0]) {
        std::reverse(s.nodes.begin(), s.nodes.end());
        std::reverse(s.bones.begin(), s.bones.end());
    }
}

void bendModel(Model& m) {
    std::vector<M4> w;
    for (Mesh& me : m.meshes) {
        if (!me.skin) continue;
        if (w.empty()) w = worldOf(m, m.nodes);
        bend(*me.skin, w, me);
    }
}

void poseModel(const Model& bind, const Animation& a, float sec, Model& out) {
    const size_t n = bind.nodes.size();
    std::multimap<std::string, size_t> byName;
    std::vector<AnimNode> now = bind.nodes;
    for (size_t i = 0; i < n; ++i) byName.emplace(nodeKey(now[i].name), i);
    for (const AnimTrack& t : a.tracks) {
        float v[4];
        auto r = byName.equal_range(nodeKey(t.node));
        if (r.first == r.second) continue;
        sampleTrack(t, sec, v);
        for (auto it = r.first; it != r.second; ++it) {
            AnimNode& d = now[it->second];
            float* to = t.kind == AnimTrack::Turn ? d.q : t.kind == AnimTrack::Size ? d.s : d.t;
            if (t.only >= 0) to[t.only] = v[0];
            else for (int k = 0; k < t.comps; ++k) to[k] = v[k];
        }
    }
    // how each node has moved from where the model was built
    const std::vector<M4> was = worldOf(bind, bind.nodes), is = worldOf(bind, now);
    std::vector<M4> move(n);
    std::vector<uint8_t> moved(n, 0);
    for (size_t i = 0; i < n; ++i) {
        M4 inv;
        if (memcmp(&was[i], &is[i], sizeof(M4)) != 0 && inverse(was[i], inv)) { move[i] = mul(is[i], inv); moved[i] = 1; }
    }
    if (out.meshes.size() != bind.meshes.size()) out = bind;
    for (size_t k = 0; k < bind.meshes.size(); ++k) {
        const Mesh& s = bind.meshes[k];
        Mesh& d = out.meshes[k];
        if (d.positions.size() != s.positions.size()) d = s;
        if (s.skin) { bend(*s.skin, is, d); continue; }
        if (s.node < 0 || s.node >= (int)n || !moved[s.node]) { d.positions = s.positions; d.normals = s.normals; continue; }
        const float* M = move[s.node].m;
        for (size_t i = 0; i + 2 < s.positions.size(); i += 3)
            for (int r = 0; r < 3; ++r)
                d.positions[i + r] = M[r] * s.positions[i] + M[4 + r] * s.positions[i + 1] + M[8 + r] * s.positions[i + 2] + M[12 + r];
        for (size_t i = 0; i + 2 < s.normals.size(); i += 3) {
            float v[3], l = 0;
            for (int r = 0; r < 3; ++r) { v[r] = M[r] * s.normals[i] + M[4 + r] * s.normals[i + 1] + M[8 + r] * s.normals[i + 2]; l += v[r] * v[r]; }
            l = std::sqrt(l);
            for (int r = 0; r < 3; ++r) d.normals[i + r] = l > 1e-9f ? v[r] / l : s.normals[i + r];
        }
    }
}

// An animation lies in a file of its own: the model it moves is the one near
// it with the most nodes of the same names. `path` can be either of the two.
std::vector<std::string> animationPartners(const std::string& path, const std::vector<std::string>& all) {
    std::string dir = path.substr(0, path.size() - baseName(path).size()), stem = lowerAscii(stripExtension(baseName(path)));
    auto core = [](std::string s) {
        for (const char* k : { "_animation", "_animations", "_anims", "_anim", "_mesh", "_model", "_skin" }) {
            size_t l = strlen(k);
            if (s.size() > l && s.compare(s.size() - l, l, k) == 0) { s.resize(s.size() - l); break; }
        }
        return s;
    };
    const std::string me = core(stem);
    std::vector<std::pair<int, std::string>> found;
    for (const std::string& p : all) {
        if (p == path || lowerAscii(extensionOf(p)) != "bdae") continue;
        std::string o = core(lowerAscii(stripExtension(baseName(p))));
        size_t same = 0;
        while (same < o.size() && same < me.size() && o[same] == me[same]) ++same;
        const bool near = p.compare(0, dir.size(), dir) == 0 && p.find('/', dir.size()) == std::string::npos;
        if (o == me) found.push_back({ near ? 0 : 1, p });
        else if (near && same >= 4 && same * 2 >= std::min(o.size(), me.size())) found.push_back({ 1000 - (int)std::min<size_t>(same, 900), p });
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> out;
    for (const auto& f : found) if (out.size() < 24) out.push_back(f.second);
    return out;
}

}  // namespace gt
