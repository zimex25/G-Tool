// gt_a5track.cpp - Asphalt 5 HD: a whole track out of its pieces
//
// The pieces of a track are the 0x61 meshes of one thousand (1000 ... 7000) of
// the object pack. Where each one stands is not described anywhere, so every
// way the sister games store it is tried on the game's own data and judged by
// the result: records of mesh number + position + rotation (GT Racing's
// "RDVER", Ferrari GT's scenes, and the same the other way round), the spare
// points of the mesh headers, or the vertices as they are. Right is what
// makes the pieces meet their neighbours without piling up. When nothing does,
// they are laid out side by side, so the track can be exported all the same.
#include "gt.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace gt {
namespace {

uint16_t g16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t g32(const uint8_t* p) { return (uint32_t)g16(p) | ((uint32_t)g16(p + 2) << 16); }
float gf(const uint8_t* p) { float f; memcpy(&f, p, 4); return f; }

struct Piece {
    uint32_t id = 0;
    Model m;
    float lo[3], hi[3], size = 0;          // in the tool's axes, metres
    std::vector<std::array<float, 3>> head; // the header's points, the game's axes
};
struct Place { size_t piece; float p[3], q[4]; };
struct Way { std::string name; std::vector<Place> at; double score = 0; size_t used = 0; };

bool goodPos(const float* p) {
    bool some = false;
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(p[k]) || std::fabs(p[k]) > 2e6f || (p[k] != 0 && std::fabs(p[k]) < 1e-15f)) return false;
        some |= std::fabs(p[k]) > 1;
    }
    return some;
}
bool goodQuat(const float* q) {
    float l = 0;
    for (int k = 0; k < 4; ++k) {
        if (!std::isfinite(q[k]) || std::fabs(q[k]) > 1.001f || (q[k] != 0 && std::fabs(q[k]) < 1e-20f)) return false;
        l += q[k] * q[k];
    }
    return std::fabs(l - 1) < 2e-3f || (q[0] == 0 && q[1] == 0 && q[2] == 0 && q[3] == -1);
}

// the turn in the tool's axes (x -> -x, y <-> z), and the place in metres
void matrixOf(const Place& pl, float A[3][3], float off[3]) {
    float x = pl.q[0], y = pl.q[1], z = pl.q[2], w = pl.q[3];
    if (x == 0 && y == 0 && z == 0) w = 1;
    const float R[3][3] = { { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
                            { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
                            { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) } };
    const int ax[3] = { 0, 2, 1 };
    const float sg[3] = { -1, 1, 1 };
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) A[i][j] = sg[i] * sg[j] * R[ax[i]][ax[j]];
    off[0] = -pl.p[0] * .01f; off[1] = pl.p[2] * .01f; off[2] = pl.p[1] * .01f;
}

struct Bx { float lo[3], hi[3]; };
Bx boxAt(const Piece& pc, const Place& pl) {
    float A[3][3], off[3];
    matrixOf(pl, A, off);
    Bx b;
    for (int i = 0; i < 3; ++i) {
        b.lo[i] = b.hi[i] = off[i];
        for (int j = 0; j < 3; ++j) {
            float u = A[i][j] * pc.lo[j], v = A[i][j] * pc.hi[j];
            b.lo[i] += std::min(u, v); b.hi[i] += std::max(u, v);
        }
    }
    return b;
}

// the share of pieces that meet a few others, times the share of the track used
void judge(Way& w, const std::vector<Piece>& pcs) {
    w.score = 0;
    std::set<size_t> ids;
    for (const Place& p : w.at) ids.insert(p.piece);
    w.used = ids.size();
    if (w.at.size() < 8 || w.at.size() > 60000) return;
    std::vector<Bx> bx;
    for (const Place& p : w.at) bx.push_back(boxAt(pcs[p.piece], p));
    // a track lies on the ground: wider than tall
    Bx all = bx[0];
    for (const Bx& x : bx) for (int k = 0; k < 3; ++k) { all.lo[k] = std::min(all.lo[k], x.lo[k]); all.hi[k] = std::max(all.hi[k], x.hi[k]); }
    const float wide = std::max(all.hi[0] - all.lo[0], all.hi[2] - all.lo[2]), narrow = std::min(all.hi[0] - all.lo[0], all.hi[2] - all.lo[2]);
    const double lies = all.hi[1] - all.lo[1] > wide * .6f ? .3 : narrow < wide * .01f ? .5 : 1;
    std::vector<size_t> order(bx.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return bx[a].lo[0] < bx[b].lo[0]; });
    std::vector<uint32_t> near(bx.size(), 0);
    const uint32_t many = std::max<uint32_t>(16, (uint32_t)(bx.size() / 8));
    for (size_t a = 0; a < order.size(); ++a) {
        const Bx& x = bx[order[a]];
        for (size_t c = a + 1; c < order.size() && near[order[a]] <= many; ++c) {
            const Bx& y = bx[order[c]];
            if (y.lo[0] > x.hi[0] + .25f) break;
            if (y.lo[1] > x.hi[1] + .25f || x.lo[1] > y.hi[1] + .25f || y.lo[2] > x.hi[2] + .25f || x.lo[2] > y.hi[2] + .25f) continue;
            ++near[order[a]]; ++near[order[c]];
        }
    }
    size_t good = 0;
    for (uint32_t n : near) good += n >= 1 && n <= many;
    w.score = (double)good / near.size() * std::min(1.0, .35 + (double)w.used / pcs.size()) * lies;
}

// ---- records in the game's data ----
// kind 0: number, place, turn;  1: place, turn, number;  2: turn, place,
// number;  3: number, turn, place. `gap` bytes between the number and the rest.
void scan(const Bytes& b, const std::map<uint32_t, size_t>& ids, int kind, int idSize, int gap, std::vector<Place>& out) {
    const size_t len = (size_t)idSize + gap + 28;
    for (size_t o = 0; o + len <= b.size();) {
        const uint8_t* d = &b[o];
        const bool first = kind == 0 || kind == 3;
        const uint8_t *n = first ? d : d + 28 + gap, *r = first ? d + idSize + gap : d;
        auto it = ids.find(idSize == 2 ? g16(n) : g32(n));
        if (it == ids.end()) { ++o; continue; }
        const uint8_t *pp = kind == 0 || kind == 1 ? r : r + 16, *qq = kind == 0 || kind == 1 ? r + 12 : r;
        Place pl;
        pl.piece = it->second;
        for (int k = 0; k < 3; ++k) pl.p[k] = gf(pp + 4 * k);
        for (int k = 0; k < 4; ++k) pl.q[k] = gf(qq + 4 * k);
        if (!goodPos(pl.p) || !goodQuat(pl.q)) { ++o; continue; }
        out.push_back(pl);
        o += len;
    }
}
// number and place alone: only a run of records of one size counts
void scanPlain(const Bytes& b, const std::map<uint32_t, size_t>& ids, int idSize, bool after, std::vector<Place>& out) {
    std::map<size_t, Place> hit;
    for (size_t o = 0; o + idSize + 12 <= b.size(); ++o) {
        const uint8_t* d = &b[o];
        auto it = ids.find(idSize == 2 ? g16(after ? d + 12 : d) : g32(after ? d + 12 : d));
        if (it == ids.end()) continue;
        Place pl{ it->second, {}, { 0, 0, 0, 1 } };
        for (int k = 0; k < 3; ++k) pl.p[k] = gf((after ? d : d + idSize) + 4 * k);
        if (goodPos(pl.p)) hit.emplace(o, pl);
    }
    std::set<size_t> used;
    for (const auto& h : hit)
        for (size_t step = (size_t)idSize + 12; step <= 96; ++step) {
            if (used.count(h.first)) break;
            size_t n = 1;
            while (hit.count(h.first + n * step)) ++n;
            if (n < 10) continue;
            for (size_t k = 0; k < n; ++k) { used.insert(h.first + k * step); out.push_back(hit[h.first + k * step]); }
        }
}

Bytes opened(Bytes b) {
    for (size_t at : { (size_t)0, (size_t)8 }) {
        if (b.size() < at + 16 || b[at] != 0x78 || (b[at] * 256 + b[at + 1]) % 31) continue;
        Bytes p;
        if (inflateZlib(b.data() + at, b.size() - at, p) && p.size() > 16) return p;
    }
    return b;
}

}  // namespace

bool isA5TrackPath(const std::string& path) { return path.find("/tracks/track_") != std::string::npos && extensionOf(path) == "track"; }

Model loadA5Track(const std::string& path, const AssetSource& src, std::vector<std::string>* report) {
    Model out;
    const std::string root = path.substr(0, path.find("/tracks/track_") + 1);
    const std::string thousand = path.substr(path.rfind("track_") + 6, path.rfind('.') - path.rfind("track_") - 6);
    if (!src.listDeep || !src.read) { out.warnings.push_back("open the game's folder to put a track together"); return out; }
    std::vector<std::string> blobs, models;
    std::vector<Piece> pcs;
    for (const std::string& p : src.listDeep(root.substr(0, root.empty() ? 0 : root.size() - 1))) {
        const std::string e = extensionOf(p);
        if (e == "bin") blobs.push_back(p);
        const bool mesh = e == "mesh" && p.find("_objects/" + thousand + "/") != std::string::npos;
        if (!mesh) continue;
        Bytes raw;
        if (!src.read(p, raw)) continue;
        Piece pc;
        pc.id = (uint32_t)atoi(baseName(p).c_str());
        pc.m = loadGtrModel(p, raw, src, nullptr);
        if (!pc.m.valid) continue;
        for (int k = 0; k < 3; ++k) { pc.lo[k] = 1e30f; pc.hi[k] = -1e30f; }
        for (const Mesh& me : pc.m.meshes)
            for (size_t i = 0; i < me.positions.size(); ++i) {
                pc.lo[i % 3] = std::min(pc.lo[i % 3], me.positions[i]);
                pc.hi[i % 3] = std::max(pc.hi[i % 3], me.positions[i]);
            }
        if (!(pc.hi[0] >= pc.lo[0])) continue;
        pc.size = std::max({ pc.hi[0] - pc.lo[0], pc.hi[1] - pc.lo[1], pc.hi[2] - pc.lo[2] });
        size_t list = 8;
        while (list + 4 < raw.size() && list < 160 && !(raw[list] == 9 && raw[list + 1] == 1 && raw[list + 2] == 4 && raw[list + 3] == 0)) ++list;
        for (size_t q = 8; q + 12 <= list && list < 160; q += 4) pc.head.push_back({ gf(&raw[q]), gf(&raw[q + 4]), gf(&raw[q + 8]) });
        pcs.push_back(std::move(pc));
    }
    if (pcs.empty()) { out.warnings.push_back("none of this track's pieces could be read"); return out; }
    std::map<uint32_t, size_t> ids, local;
    for (size_t i = 0; i < pcs.size(); ++i) { ids[pcs[i].id] = i; local[pcs[i].id % 1000] = i; }

    Way best;
    auto offer = [&](Way&& w) {
        judge(w, pcs);
        // (read one record off, a place goes with its neighbour's number and
        // fits nearly as well, one record short: of two alike, the fuller)
        if (w.score > best.score * 1.1 || (w.score > best.score * .85 && w.at.size() > best.at.size())) best = std::move(w);
    };
    // as they are
    {
        Way w;
        w.name = "their own vertices";
        for (size_t i = 0; i < pcs.size(); ++i) w.at.push_back({ i, { 0, 0, 0 }, { 0, 0, 0, 1 } });
        offer(std::move(w));
    }
    // by a point of the mesh header (the same one in every mesh)
    size_t points = pcs[0].head.size();
    for (const Piece& p : pcs) points = std::min(points, p.head.size());
    for (size_t h = 0; h < points; ++h)
        for (int less = 0; less < 2; ++less) {
            Way w;
            w.name = "point " + std::to_string(h) + " of the mesh headers" + (less ? ", from the middle of the piece" : "");
            bool fine = true;
            for (size_t i = 0; i < pcs.size() && fine; ++i) {
                Place pl{ i, { pcs[i].head[h][0], pcs[i].head[h][1], pcs[i].head[h][2] }, { 0, 0, 0, 1 } };
                for (float v : pl.p) fine &= std::isfinite(v) && std::fabs(v) < 2e6f;
                if (less) {
                    pl.p[0] += (pcs[i].lo[0] + pcs[i].hi[0]) * 50;
                    pl.p[2] -= (pcs[i].lo[1] + pcs[i].hi[1]) * 50;
                    pl.p[1] -= (pcs[i].lo[2] + pcs[i].hi[2]) * 50;
                }
                w.at.push_back(pl);
            }
            if (fine) offer(std::move(w));
        }
    // by records in the data sections
    size_t read = 0;
    for (const std::string& p : blobs) {
        Bytes b;
        if (read > (256u << 20) || !src.read(p, b) || b.size() < 64 || b.size() > (64u << 20)) continue;
        read += b.size();
        b = opened(std::move(b));
        const std::string file = p.substr(root.size());
        for (const auto* set : { &ids, &local })
            for (int idSize : { 2, 4 }) {
                for (int kind = 0; kind < 4; ++kind)
                    for (int gap : { 0, 1, 2, 4, 8 }) {
                        Way w;
                        scan(b, *set, kind, idSize, gap, w.at);
                        if (w.at.size() < 8) continue;
                        w.name = "records in " + file;
                        offer(std::move(w));
                    }
                if (set == &ids)
                    for (bool after : { false, true }) {
                        Way w;
                        scanPlain(b, *set, idSize, after, w.at);
                        if (w.at.size() < 10) continue;
                        w.name = "records (no turn) in " + file;
                        offer(std::move(w));
                    }
            }
    }
    const bool sure = best.score >= .45;
    if (!sure) {
        // side by side, the biggest first
        best = Way();
        std::vector<size_t> order(pcs.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return pcs[a].size > pcs[b].size; });
        double area = 0;
        for (const Piece& p : pcs) area += (p.hi[0] - p.lo[0] + 2.0) * (p.hi[2] - p.lo[2] + 2.0);
        const float wide = (float)std::max<double>(std::sqrt(area) * 1.15, pcs[order[0]].size);
        float x = 0, z = 0, row = 0;
        for (size_t i : order) {
            const Piece& p = pcs[i];
            float w = p.hi[0] - p.lo[0] + 2, d = p.hi[2] - p.lo[2] + 2;
            if (x > 0 && x + w > wide) { x = 0; z += row; row = 0; }
            best.at.push_back({ i, { -(x - p.lo[0]) * 100, (z - p.lo[2]) * 100, -p.lo[1] * 100 }, { 0, 0, 0, 1 } });
            x += w;
            row = std::max(row, d);
        }
    }
    std::map<std::string, size_t> byTexture;
    std::set<size_t> placed;
    for (const Place& pl : best.at) {
        float A[3][3], off[3];
        matrixOf(pl, A, off);
        placed.insert(pl.piece);
        for (const Mesh& s : pcs[pl.piece].m.meshes) {
            const size_t nv = s.positions.size() / 3;
            // laid out, each piece stays an object of its own
            const std::string key = sure ? s.texture + "|" + s.lod : std::to_string(pl.piece) + "|" + s.name;
            auto it = byTexture.find(key);
            if (it == byTexture.end()) {
                Mesh n;
                n.part = sure ? (s.texture.empty() ? "untextured" : stripExtension(baseName(s.texture))) : std::to_string(pcs[pl.piece].id);
                n.name = sure ? n.part : n.part + "_" + s.name;
                n.lod = s.lod; n.texture = s.texture; n.material = s.material;
                it = byTexture.emplace(key, out.meshes.size()).first;
                out.meshes.push_back(std::move(n));
            }
            Mesh& d = out.meshes[it->second];
            const uint32_t base = (uint32_t)(d.positions.size() / 3);
            for (size_t v = 0; v < nv; ++v) {
                for (int i = 0; i < 3; ++i) d.positions.push_back(A[i][0] * s.positions[v * 3] + A[i][1] * s.positions[v * 3 + 1] + A[i][2] * s.positions[v * 3 + 2] + off[i]);
                const bool nr = s.normals.size() == nv * 3, uv = s.uvs.size() == nv * 2, cl = s.colors.size() == nv * 4;
                for (int i = 0; i < 3; ++i) d.normals.push_back(nr ? A[i][0] * s.normals[v * 3] + A[i][1] * s.normals[v * 3 + 1] + A[i][2] * s.normals[v * 3 + 2] : (float)(i == 1));
                for (int i = 0; i < 2; ++i) d.uvs.push_back(uv ? s.uvs[v * 2 + i] : 0);
                for (int i = 0; i < 4; ++i) d.colors.push_back(cl ? s.colors[v * 4 + i] : 1);
            }
            for (uint32_t ix : s.indices) d.indices.push_back(base + ix);
        }
    }
    for (Mesh& me : out.meshes) {
        bool any = false;
        for (float c : me.colors) if (c != 1) { any = true; break; }
        if (!any) me.colors.clear();
        for (int k = 0; k < 3; ++k) { me.bboxMin[k] = 1e30f; me.bboxMax[k] = -1e30f; }
        for (size_t i = 0; i < me.positions.size(); ++i) {
            me.bboxMin[i % 3] = std::min(me.bboxMin[i % 3], me.positions[i]);
            me.bboxMax[i % 3] = std::max(me.bboxMax[i % 3], me.positions[i]);
        }
    }
    std::set<std::string> mats;
    for (const Mesh& me : out.meshes)
        if (!me.material.empty() && mats.insert(me.material).second) { Material mt; mt.name = me.material; mt.diffuse = me.texture; out.materials.push_back(mt); }
    out.valid = out.scene = !out.meshes.empty();
    if (report) {
        report->push_back("Asphalt 5 track " + thousand + ": " + std::to_string(pcs.size()) + " different pieces, " + std::to_string(best.at.size()) + " placed");
        if (sure) {
            char s[32];
            snprintf(s, sizeof(s), " (%.0f%% sure)", best.score * 100);
            report->push_back("Places taken from " + best.name + s);
            if (placed.size() < pcs.size()) report->push_back(std::to_string(pcs.size() - placed.size()) + " piece(s) have no place in the data and are left out");
        } else {
            report->push_back("Where the pieces stand was not found in the game's data: they are laid out side by side, every one of them, each an object of its own");
        }
    }
    return out;
}

}  // namespace gt
