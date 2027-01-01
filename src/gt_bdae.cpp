// gt_bdae.cpp - Gameloft's Glitch engine models (.bdae) and their .tx sidecars
//
// A .bdae as Overdrive City ships it is a ZIP of three members:
//   embedded_dependencies_hash.nfo   a hash, as text
//   event_sources.nfo                empty
//   little_endian_quantized.bdae     the model: a GCBF (chunked LZ4) around a
//                                    "BRES" resource file
//
// BRES (version 0xFFFE) is a memory image the engine relocates in place:
//   0x00 "BRES"  0x04 u32 0xFFFE  0x08 u32 64 (header size)  0x0C u32 file size
//   0x10 u32 number of pointers to relocate
//   0x18 u64 -> the relocation table: one u64 per pointer, the file offset of
//               a field that holds a pointer (an offset from the file start)
//   0x20 u64 -> the strings: each one a u32 length, then the bytes
//   0x28 u64 -> the data: the root record
//   0x30 u64 -> the dependencies, 0x38 u64 size of the buffers at the end
//
// Pointers are 64-bit file offsets and the relocation table says which
// fields are pointers. Arrays are a u32 count and a u32 offset relative to
// the offset field itself. Vertex and index buffers are referenced as
// { u32 0, u32 flags (0x01000000: in this file; the low half counts
//   sub-meshes), u64 offset, u64 size } from the file start.
//
// The root record, by offset from its start:
//   +0x9C textures   (32 bytes each: name, id, path, 0)
//   +0xAC effects    (shaders, not needed here)
//   +0xB4 materials  (80 bytes: name, id, -, effect, parameters at +0x20)
//   +0xBC geometries (24 bytes: name, id, 0, offset of the mesh record)
//   +0xE4 visual scenes (24 bytes: name, id, root nodes at +0x10)
//
// A node is 96 bytes: name, id, sid, translation (3 floats), rotation
// (quaternion x y z w), scale (3 floats), two words, children at +0x48 (96
// bytes each, back to back) and instances at +0x50 (geometry instances: a
// type word, 3, and at +0x10 a pointer to "#<geometry name>").
//
// The mesh record (where the geometry's buffer reference points):
//   n u64 offsets (each from its own field) to the sub-meshes, then
//   u32 vertex streams (1), u32 vertex count, five arrays (count, offset)
//   per attribute: stride, offset in the vertex, type, components, flags;
//   the vertex buffer reference; the sub-mesh array; the bounding box.
// Attribute types: 0 byte, 1 unsigned byte, 2 short, 3 unsigned short,
// 4 int, 5 unsigned int, 6 float. Overdrive City uses float positions and
// UVs, byte normals and unsigned byte vertex colours.
//   A sub-mesh: offset to its material's name, triangle count, attribute
//   count, offset, first and last vertex it uses, index count, then the
//   index buffer reference (16-bit indices, counted from that first vertex).
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <map>
#include <set>

namespace gt {

namespace {

struct Bres {
    const uint8_t* d = nullptr;
    size_t n = 0;
    size_t strStart = 0, dataStart = 0;
    std::vector<uint64_t> rel;     // sorted

    bool ok(size_t o, size_t len) const { return o <= n && len <= n - o; }
    uint32_t u32(size_t o) const { if (!ok(o, 4)) return 0; uint32_t v; memcpy(&v, d + o, 4); return v; }
    int32_t i32(size_t o) const { return (int32_t)u32(o); }
    uint64_t u64(size_t o) const { if (!ok(o, 8)) return 0; uint64_t v; memcpy(&v, d + o, 8); return v; }
    float f32(size_t o) const { if (!ok(o, 4)) return 0; float v; memcpy(&v, d + o, 4); return v; }
    bool isPtr(size_t o) const { return std::binary_search(rel.begin(), rel.end(), (uint64_t)o); }
    // the string a pointer field points at ("" when it is not one)
    std::string str(size_t o) const {
        if (!isPtr(o)) return std::string();
        uint64_t p = u64(o);
        if (p < strStart + 4 || p >= dataStart || !ok((size_t)p - 4, 4)) return std::string();
        uint32_t len = u32((size_t)p - 4);
        if (len > 4096 || !ok((size_t)p, len)) return std::string();
        return std::string((const char*)d + p, len);
    }
    // (count, offset from the offset field) -> first element
    uint32_t arr(size_t o, size_t& at) const {
        uint32_t c = u32(o);
        int32_t r = i32(o + 4);
        at = c ? (size_t)((int64_t)o + 4 + r) : 0;
        if (c && !ok(at, 1)) { at = 0; return 0; }
        return c > 1000000 ? 0 : c;
    }
    // a field holding an offset from itself, as a u32
    size_t relAt(size_t o) const { return (size_t)((int64_t)o + i32(o)); }
};

struct BlobRef { uint32_t flags = 0; uint64_t off = 0, size = 0; };
BlobRef blobRef(const Bres& b, size_t o) {
    BlobRef r;
    r.flags = b.u32(o + 4);
    r.off = b.u64(o + 8);
    r.size = b.u64(o + 16);
    return r;
}

// a column-major 4x4
struct Mat { float m[16]; };
Mat identity() { Mat r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r; }
Mat mul(const Mat& a, const Mat& b) {
    Mat r{};
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[k * 4 + rr] * b.m[c * 4 + k];
            r.m[c * 4 + rr] = s;
        }
    return r;
}
Mat trs(const float t[3], const float q[4], const float s[3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float l = std::sqrt(x * x + y * y + z * z + w * w);
    if (l > 1e-8f) { x /= l; y /= l; z /= l; w /= l; } else { x = y = z = 0; w = 1; }
    float R[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                   2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                   2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) };
    Mat r = identity();
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) r.m[col * 4 + row] = R[row * 3 + col] * s[col];
    r.m[12] = t[0]; r.m[13] = t[1]; r.m[14] = t[2];
    return r;
}

bool isHelperName(const std::string& s) {
    std::string l = lowerAscii(s);
    return l.find("collision") != std::string::npos || l.find("shadow") != std::string::npos;
}

std::string stripSuffix(const std::string& s, const char* suffix) {
    size_t n = strlen(suffix);
    if (s.size() > n && s.compare(s.size() - n, n, suffix) == 0) return s.substr(0, s.size() - n);
    return s;
}

// one geometry's vertices and sub-meshes, in the file's own coordinates
// a node of the file kept for animations; its place in the model's list
int addNode(Model& m, const std::string& name, int parent, const float t[3], const float q[4], const float s[3]) {
    AnimNode n;
    n.name = name;
    n.parent = parent;
    memcpy(n.t, t, 12);
    memcpy(n.q, q, 16);
    memcpy(n.s, s, 12);
    m.nodes.push_back(std::move(n));
    return (int)m.nodes.size() - 1;
}

int nodeNamed(const Model& m, const std::string& name) {
    for (size_t z = 0; z < m.nodes.size(); ++z)
        if (m.nodes[z].name == name || m.nodes[z].name == name + "-node") return (int)z;
    return -1;
}

struct GeomData {
    std::string name, id;
    std::vector<Mesh> parts;        // one per sub-mesh, named after its material
    std::vector<std::vector<uint32_t>> order;   // each part's vertices in the buffer
    bool ok = false;
};

// a skin controller's blob: which geometry it bends, its bones, and 4 joint
// numbers + weights a vertex of the geometry's buffer
struct Controller {
    std::string source;                 // "#X-mesh"
    Skin skin;                          // (rest and the per-part order come later)
};
bool readController(const Bres& b, size_t E, Controller& c) {
    BlobRef r = blobRef(b, E + 0x18);
    const size_t B = (size_t)r.off;
    if (!b.ok(B, (size_t)r.size) || r.size < 0x100) return false;
    auto text = [&](size_t at) {
        std::string s;
        while (b.ok(at, 1) && b.d[at] && s.size() < 200) { if (b.d[at] < 32) return std::string(); s += (char)b.d[at++]; }
        return s;
    };
    // the bones' names run until the record that counts their matrices
    size_t n = 0, H = B;
    for (;; ++n, H += 8) {
        if (n > 256 || !b.ok(H, 0x60)) return false;
        if (n && b.u32(H) == 0x50 && !b.u32(H + 4) && b.u32(H + 8) == n * 16) break;
    }
    for (size_t j = 0; j < n; ++j) {
        size_t p = (size_t)(B + 8 * j + b.u64(B + 8 * j));
        if (!b.ok(p, 8)) return false;
        std::string s = text((size_t)(p + b.u64(p)));
        if (s.empty()) return false;
        c.skin.bones.push_back(s);
    }
    const size_t inv = H + 12 + (size_t)(int32_t)b.u32(H + 12), shape = H + 0x10, T = H + 0x50;
    if (!b.ok(inv, n * 64) || !b.ok(T, 0x70)) return false;
    Mat S;
    for (int k = 0; k < 16; ++k) S.m[k] = b.f32(shape + 4 * k);
    for (size_t j = 0; j < n; ++j) {
        Mat I;
        for (int k = 0; k < 16; ++k) I.m[k] = b.f32(inv + 64 * j + 4 * k);
        Mat M = mul(I, S);
        for (float v : M.m) if (!std::isfinite(v)) return false;
        c.skin.bind.insert(c.skin.bind.end(), M.m, M.m + 16);
    }
    c.source = text((size_t)(T + b.u64(T)));
    BlobRef w = blobRef(b, T + 0x10);
    const uint32_t most = b.u32(T + 0x60);
    if (c.source.empty() || c.source[0] != '#' || !most || most > 4 || !b.ok((size_t)w.off, (size_t)w.size)) return false;
    const size_t step = 4 + 4 * (size_t)most, count = (size_t)w.size / step;
    for (size_t v = 0; v < count; ++v) {
        const size_t at = (size_t)w.off + v * step;
        float sum = 0, x[4] = { 0, 0, 0, 0 };
        for (uint32_t k = 0; k < most; ++k) { x[k] = b.f32(at + 4 + 4 * k); if (!(x[k] >= 0 && x[k] < 2) || b.d[at + k] >= n) x[k] = 0; sum += x[k]; }
        for (int k = 0; k < 4; ++k) {
            c.skin.joints.push_back(x[k] > 0 ? b.d[at + k] : 0);
            c.skin.weights.push_back(sum > 1e-6f ? x[k] / sum : k == 0 ? 1.0f : 0.0f);
        }
    }
    return true;
}

GeomData readGeometry(const Bres& b, size_t entry, std::vector<std::string>& warnings, size_t subShift = 0) {
    GeomData g;
    g.name = b.str(entry);
    g.id = b.str(entry + 8);
    size_t mrec = b.relAt(entry + 20);
    if (!b.ok(mrec, 24)) { warnings.push_back(g.name + ": mesh record out of range"); return g; }
    BlobRef mr = blobRef(b, mrec);
    size_t subCount = mr.flags & 0xFFFF;
    size_t B = (size_t)mr.off;
    if (!b.ok(B, (size_t)mr.size) || subCount > 4096) {
        warnings.push_back(g.name + ": mesh data out of range");
        return g;
    }
    std::vector<size_t> subs;
    for (size_t k = 0; k < subCount; ++k) subs.push_back((size_t)((int64_t)B + 8 * k + (int64_t)b.u64(B + 8 * k)));
    size_t P = B + 8 * subCount;
    uint32_t streams = b.u32(P), vcount = b.u32(P + 4);
    if (streams != 1) warnings.push_back(g.name + ": " + std::to_string(streams) + " vertex streams, the first one read");
    std::vector<uint32_t> A[5];
    for (int k = 0; k < 5; ++k) {
        size_t at;
        uint32_t c = b.arr(P + 8 + 8 * k, at);
        for (uint32_t j = 0; j < c && j < 32; ++j) A[k].push_back(b.u32(at + 4 * j));
    }
    size_t na = std::min({ A[0].size(), A[1].size(), A[2].size(), A[3].size() });
    BlobRef vb = blobRef(b, P + 0x30);
    if (!na || !vcount || !b.ok((size_t)vb.off, (size_t)vb.size)) {
        warnings.push_back(g.name + ": no vertex buffer");
        return g;
    }
    // what each attribute is: the first is the position; then a 3-component
    // one is the normal, 4 unsigned bytes the colour, 4 signed a tangent,
    // and the 2-component ones the UV sets in order
    int posA = 0, nrmA = -1, colA = -1, uvA[2] = { -1, -1 };
    for (size_t k = 1; k < na; ++k) {
        uint32_t ty = A[2][k], co = A[3][k];
        if (co == 3 && nrmA < 0) nrmA = (int)k;
        else if (co == 4 && (ty == 1 || ty == 3) && colA < 0) colA = (int)k;
        else if (co == 2) { if (uvA[0] < 0) uvA[0] = (int)k; else if (uvA[1] < 0) uvA[1] = (int)k; }
    }
    auto readComp = [&](size_t at, uint32_t type, float& v) {
        switch (type) {
        case 0: { if (!b.ok(at, 1)) return false; v = std::max(-1.0f, (int8_t)b.d[at] / 127.0f); return true; }
        case 1: { if (!b.ok(at, 1)) return false; v = b.d[at] / 255.0f; return true; }
        case 2: { if (!b.ok(at, 2)) return false; int16_t s; memcpy(&s, b.d + at, 2); v = std::max(-1.0f, s / 32767.0f); return true; }
        case 3: { if (!b.ok(at, 2)) return false; uint16_t s; memcpy(&s, b.d + at, 2); v = s / 65535.0f; return true; }
        case 6: { if (!b.ok(at, 4)) return false; v = b.f32(at); return true; }
        default: return false;
        }
    };
    static const int kSize[7] = { 1, 1, 2, 2, 4, 4, 4 };
    auto attrFits = [&](int k) {
        if (k < 0) return false;
        uint32_t ty = A[2][k];
        return ty <= 6 && ty != 4 && ty != 5 && A[1][k] + A[3][k] * kSize[ty] <= A[0][k];
    };
    if (!attrFits(posA)) { warnings.push_back(g.name + ": unknown position format"); return g; }
    if (A[2][posA] != 6) warnings.push_back(g.name + ": positions are not floats; read as normalised values");
    size_t stride = A[0][posA];
    if ((size_t)vcount * stride > vb.size) {
        warnings.push_back(g.name + ": the vertex buffer is shorter than its count says");
        vcount = (uint32_t)(vb.size / std::max<size_t>(1, stride));
    }
    std::vector<float> pos(vcount * 3), nrm, col, uv0, uv1;
    if (attrFits(nrmA)) nrm.resize(vcount * 3);
    if (attrFits(colA)) col.resize(vcount * 4);
    if (attrFits(uvA[0])) uv0.resize(vcount * 2);
    if (attrFits(uvA[1])) uv1.resize(vcount * 2);
    auto readAttr = [&](int k, size_t v, float* dst, int comps) {
        size_t base = (size_t)vb.off + v * A[0][k] + A[1][k];
        uint32_t ty = A[2][k];
        for (int c = 0; c < comps; ++c) readComp(base + (size_t)c * kSize[ty], ty, dst[c]);
    };
    for (size_t v = 0; v < vcount; ++v) {
        readAttr(posA, v, &pos[v * 3], 3);
        if (!nrm.empty()) {
            readAttr(nrmA, v, &nrm[v * 3], 3);
            float* q = &nrm[v * 3];
            float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
            if (l > 1e-6f) { q[0] /= l; q[1] /= l; q[2] /= l; }
        }
        if (!col.empty()) readAttr(colA, v, &col[v * 4], 4);
        // the game's v = 0 is the top row of the picture; 3D programs (and
        // the viewer) count v from the bottom
        if (!uv0.empty()) { readAttr(uvA[0], v, &uv0[v * 2], 2); uv0[v * 2 + 1] = 1.0f - uv0[v * 2 + 1]; }
        if (!uv1.empty()) { readAttr(uvA[1], v, &uv1[v * 2], 2); uv1[v * 2 + 1] = 1.0f - uv1[v * 2 + 1]; }
    }
    // each sub-mesh becomes a part with only the vertices it uses
    for (size_t S : subs) {
        if (!b.ok(S, 0x40)) continue;
        size_t nameAt = S + b.u32(S);
        std::string mat;
        if (b.ok(nameAt, 1)) {
            size_t e = nameAt;
            while (e < b.n && b.d[e] && e - nameAt < 256) ++e;
            mat.assign((const char*)b.d + nameAt, e - nameAt);
        }
        // indices count from the sub-mesh's first vertex, not the buffer's
        // (GT Racing 2's sub-meshes carry 12 more bytes of attribute map first)
        uint32_t baseVertex = b.u32(S + 0x14 + subShift);
        uint32_t icount = b.u32(S + 0x1C + subShift);
        BlobRef ib = blobRef(b, S + 0x20 + (subShift ? subShift + 4 : 0));
        if (!icount || !b.ok((size_t)ib.off, (size_t)ib.size)) continue;
        bool wide = vcount > 65535 && ib.size >= (uint64_t)icount * 4;
        if (!wide && ib.size < (uint64_t)icount * 2) {
            warnings.push_back(g.name + "/" + mat + ": index buffer too short");
            continue;
        }
        Mesh me;
        me.material = mat;
        std::map<uint32_t, uint32_t> remap;
        std::vector<uint32_t> idx;
        idx.reserve(icount);
        for (uint32_t i = 0; i + 2 < icount + 0 && i < icount; i += 3) {
            uint32_t t[3];
            bool good = true;
            for (int k = 0; k < 3; ++k) {
                size_t at = (size_t)ib.off + (size_t)(i + k) * (wide ? 4 : 2);
                t[k] = (wide ? b.u32(at) : (uint32_t)(b.d[at] | (b.d[at + 1] << 8))) + baseVertex;
                if (t[k] >= vcount) good = false;
            }
            if (!good) continue;
            for (int k = 0; k < 3; ++k) {
                auto it = remap.find(t[k]);
                if (it == remap.end()) it = remap.emplace(t[k], (uint32_t)remap.size()).first;
                idx.push_back(it->second);
            }
        }
        if (idx.empty()) continue;
        std::vector<uint32_t> order(remap.size());
        for (auto& kv : remap) order[kv.second] = kv.first;
        size_t nv = order.size();
        me.positions.resize(nv * 3);
        if (!nrm.empty()) me.normals.resize(nv * 3);
        if (!col.empty()) me.colors.resize(nv * 4);
        if (!uv0.empty()) me.uvs.resize(nv * 2);
        if (!uv1.empty()) me.uvs2.resize(nv * 2);
        for (size_t i = 0; i < nv; ++i) {
            uint32_t s = order[i];
            memcpy(&me.positions[i * 3], &pos[s * 3], 12);
            if (!nrm.empty()) memcpy(&me.normals[i * 3], &nrm[s * 3], 12);
            if (!col.empty()) memcpy(&me.colors[i * 4], &col[s * 4], 16);
            if (!uv0.empty()) memcpy(&me.uvs[i * 2], &uv0[s * 2], 8);
            if (!uv1.empty()) memcpy(&me.uvs2[i * 2], &uv1[s * 2], 8);
        }
        me.indices.swap(idx);
        g.parts.push_back(std::move(me));
        g.order.push_back(std::move(order));
    }
    g.ok = !g.parts.empty();
    if (!g.ok) warnings.push_back(g.name + ": no triangles");
    return g;
}

// the inner BRES of whatever was handed in: the .bdae ZIP, its member, the
// GCBF, or a bare BRES
bool unwrapBdae(const uint8_t* data, size_t len, Bytes& out, BdaeInfo* info, std::string& err) {
    Bytes member;
    if (isZip(data, len)) {
        std::vector<ZipMember> ms = zipMembers(data, len);
        const ZipMember* pick = nullptr;
        for (const ZipMember& m : ms)
            if (extensionOf(m.name) == "bdae") {
                // the 64-bit build (GT Racing 2 has both, the 32-bit one
                // in an older layout), little-endian, not quantized if there
                // is the choice
                auto rank = [](const std::string& nm) {
                    return (nm.find("_64.") != std::string::npos ? 4 : 0) +
                           (nm.find("little_endian") != std::string::npos ? 2 : 0) +
                           (nm.find("not_quantized") != std::string::npos ? 1 : 0);
                };
                if (!pick || rank(m.name) > rank(pick->name)) pick = &m;
            }
        if (!pick) { err = "the .bdae ZIP holds no model"; return false; }
        if (!zipRead(data, len, *pick, member)) { err = "could not read " + pick->name; return false; }
        if (info) info->inner = pick->name;
        data = member.data();
        len = member.size();
    }
    if (isGcbf(data, len)) {
        std::string ginfo;
        if (!gcbfDecompress(data, len, out, &err, &ginfo)) return false;
        if (info) info->compression = ginfo;
        return true;
    }
    if (len >= 4 && memcmp(data, "BRES", 4) == 0) { out.assign(data, data + len); return true; }
    if (len >= 4 && memcmp(data, "\xE9\xF9\xEE\xF8", 4) == 0) {        // every byte XOR 0xAB
        out.assign(data, data + len);
        for (uint8_t& c : out) c ^= 0xAB;
        return true;
    }
    if (len > 12 && memcmp(data, "#LZ4", 4) == 0) {
        // Asphalt Street Storm: "#LZ4", the plain size, one LZ4 block
        uint32_t plain;
        memcpy(&plain, data + 4, 4);
        if (plain <= (512u << 20) && lz4DecompressBlock(data + 8, len - 8, plain, out) && out.size() == plain &&
            plain >= 4 && memcmp(out.data(), "BRES", 4) == 0) {
            if (info) info->compression = "#LZ4";
            return true;
        }
        err = "#LZ4 block that did not unpack to a BRES";
        return false;
    }
    err = "not a Glitch BDAE (no BRES inside): it starts " + firstBytes(data, len) +
          (looksScrambled(data, len) ? ". It looks encrypted: nothing in it can be read" : "");
    return false;
}

} // namespace

bool bdaeInner(const uint8_t* data, size_t len, Bytes& out) {
    std::string err;
    return unwrapBdae(data, len, out, nullptr, err) && out.size() > 64 && memcmp(out.data(), "BRES", 4) == 0;
}

bool isBdae(const uint8_t* data, size_t len) {
    if (len >= 4 && (memcmp(data, "BRES", 4) == 0 || memcmp(data, "\xE9\xF9\xEE\xF8", 4) == 0)) return true;
    // "#LZ4" around a BRES: the block's first literals are "BRES"
    if (len > 24 && memcmp(data, "#LZ4", 4) == 0)
        for (size_t i = 9; i < 14; ++i)
            if (memcmp(data + i, "BRES", 4) == 0) return true;
    // a GCBF on its own may hold a texture as well: only a .bdae ZIP or a
    // bare BRES says "model" from its bytes alone
    if (!isZip(data, len)) return false;
    for (const ZipMember& m : zipMembers(data, len))
        if (extensionOf(m.name) == "bdae") return true;
    return false;
}

std::string bdaeSceneName(const uint8_t* data, size_t len) {
    Bytes raw;
    std::string err;
    if (!unwrapBdae(data, len, raw, nullptr, err)) return std::string();
    // the scene's name is a string ending ".max" in the string table
    for (size_t i = 8; i + 5 <= raw.size() && i < (32u << 20); ++i) {
        if (memcmp(raw.data() + i, ".max", 4) != 0 || raw[i + 4] != 0) continue;
        size_t st = i;
        while (st > 0 && raw[st - 1] >= 32 && raw[st - 1] < 127 && i - st < 200) --st;
        if (st >= 4) {
            uint32_t L;
            memcpy(&L, raw.data() + st - 4, 4);
            if (L == i + 4 - st) {
                std::string nm((const char*)raw.data() + st, i - st);
                if (!nm.empty() && nm[0] == '#') nm.erase(0, 1);
                return nm;
            }
        }
    }
    return std::string();
}

int unshiftHeader(const uint8_t* d, size_t n, uint8_t out4[4]) {
    if (n < 8) return 0;
    static const char* sigs[] = { "PK\x03\x04", "\x89PNG", "<?xm", "#def", "attr", "floa", "BRES", "unif", "prec", "vary" };
    for (int mode = 1; mode <= 2; ++mode) {
        uint8_t h[4];
        for (int i = 0; i < 4; ++i) h[i] = (uint8_t)(d[i] - (mode == 1 ? i + 1 : 1));
        for (const char* sg : sigs)
            if (memcmp(h, sg, 4) == 0) {
                memcpy(out4, h, 4);
                return mode;
            }
    }
    return 0;
}

std::string bdaeLodName(const std::string& path) {
    std::string stem = stripExtension(baseName(path));
    // Asphalt 4: Car_l.obj is the car's low-detail version
    if (extensionOf(path) == "obj" && stem.size() > 2 && lowerAscii(stem.substr(stem.size() - 2)) == "_l")
        return "LOD1_LOW";
    std::string up = stem;
    for (char& c : up) if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    size_t at = up.rfind("_LOD");
    if (at == std::string::npos || at + 4 >= up.size() || !isdigit((unsigned char)up[at + 4])) return "LOD0";
    return up.substr(at + 1);
}

std::string bdaeMainFor(const std::string& path) {
    std::string stem = stripExtension(baseName(path));
    std::string up = stem;
    for (char& c : up) if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    size_t at = up.rfind("_LOD");
    if (at == std::string::npos || at + 4 >= up.size() || !isdigit((unsigned char)up[at + 4])) return std::string();
    std::string dir = path.substr(0, path.size() - baseName(path).size());
    return dir + stem.substr(0, at) + "." + extensionOf(path);
}


// ---- Asphalt 6 and 7: the older, 32-bit BRES ----
//
// The same COLLADA-shaped records as Overdrive City's, with 4-byte pointers
// (absolute offsets, listed in the relocation table) and arrays stored as
// u32 count + pointer. Header: "BRES" fe ff, u32 0x3c, u32 size, u32 relocs,
// u32 0, u32 relocation table, u32 strings start, u32 strings end = root.
// Two root layouts:
//   Asphalt 6: textures +0x4c (0x14 each), materials +0x5c, geometries
//              +0x64, controllers +0x6c (morphers), scenes +0x94; samplers
//              type 0x0b, texture index at value+8.
//   Asphalt 7: textures +0x68 (0x10 each), materials +0x78, geometries
//              +0x84, scenes +0xb0; samplers type 0x0d, texture index at
//              *(value+4).
// Meshes: vertex count +4; Asphalt 6 stride +0x2c, attribute offsets /
// types / components at +0x34 / +0x3c / +0x44, vertices at +0x50,
// sub-meshes +0x0c / +0x10; Asphalt 7 strides / offsets / types /
// components as arrays at +0x08 / +0x10 / +0x18 / +0x20, vertices +0x30,
// sub-meshes +0x38 / +0x3c. A sub-mesh (0x38 bytes): material name +4,
// first and last vertex +0x20 / +0x24, index count +0x28, u16 indices +0x2c
// (Asphalt 7: counted from the sub-mesh's first vertex). A data pointer points at a u32
// before the data. Nodes 0x50 bytes: name, id, sid, t +0x0c, q +0x18,
// s +0x28, children +0x38, instances +0x40 (0x20 each, url +0x0c).
struct Bres32 {
    const uint8_t* d = nullptr;
    size_t n = 0, strStart = 0, strEnd = 0;
    std::vector<uint32_t> rel;
    bool ok(size_t o, size_t len) const { return o <= n && len <= n - o; }
    uint32_t u32(size_t o) const { if (!ok(o, 4)) return 0; uint32_t v; memcpy(&v, d + o, 4); return v; }
    float f32(size_t o) const { if (!ok(o, 4)) return 0; float v; memcpy(&v, d + o, 4); return v; }
    bool isPtr(size_t o) const { return std::binary_search(rel.begin(), rel.end(), (uint32_t)o); }
    std::string str(size_t o) const {
        if (!isPtr(o)) return std::string();
        uint32_t p = u32(o);
        if (p < strStart + 4 || p >= strEnd) return std::string();
        uint32_t len = u32(p - 4);
        if (len > 4096 || !ok(p, len)) return std::string();
        return std::string((const char*)d + p, len);
    }
    uint32_t arr(size_t o, size_t& at) const {
        uint32_t c = u32(o);
        at = u32(o + 4);
        if (!c || c > 1000000 || !ok(at, 1)) { at = 0; return 0; }
        return c;
    }
};

bool isBres32(const uint8_t* d, size_t n) {
    if (n < 0x40 || memcmp(d, "BRES", 4) != 0) return false;
    uint32_t h2, h6;
    memcpy(&h2, d + 8, 4);
    memcpy(&h6, d + 0x18, 4);
    return h2 == 0x3c && h6 == 0x3c;
}

static Model loadBres32(const Bytes& raw, const std::string& lod, BdaeInfo* info) {
    Model model;
    Bres32 b;
    b.d = raw.data();
    b.n = raw.size();
    uint32_t nrel = b.u32(0x10), relAt = b.u32(0x18);
    if (!b.ok(relAt, (size_t)nrel * 4)) { model.warnings.push_back("relocation table out of range"); return model; }
    b.rel.resize(nrel);
    memcpy(b.rel.data(), b.d + relAt, (size_t)nrel * 4);
    std::sort(b.rel.begin(), b.rel.end());
    b.strStart = b.u32(0x1c);
    b.strEnd = b.u32(0x20);
    const size_t R = b.strEnd;
    if (!b.ok(R, 0xc0)) { model.warnings.push_back("root record out of range"); return model; }
    if (info) info->bresSize = b.n;
    auto looksLikeGeometries = [&](size_t at) {
        size_t p;
        uint32_t c = b.arr(R + at, p);
        if (!c) return false;
        std::string nm = b.str(p);
        return nm.size() > 5 && nm.find("-mesh") != std::string::npos;
    };
    bool a7 = looksLikeGeometries(0x84);
    bool a6 = !a7 && looksLikeGeometries(0x64);
    // another game of the time (Asphalt 3D ...): the mesh list found by its
    // names, its kind by whether its first mesh's vertices are where they should be
    size_t oOther = 0;
    for (size_t at = 0x30; !a7 && !a6 && at <= 0x100 && b.ok(R, at + 8); at += 4) {
        if (!looksLikeGeometries(at)) continue;
        size_t p, q;
        b.arr(R + at, p);
        const size_t M = b.u32(p + 0xc);
        const uint32_t vc = b.u32(M + 4);
        const uint32_t s7 = b.arr(M + 8, q) ? b.u32(q) : 0, s6 = b.u32(M + 0x2c);
        auto fits = [&](uint32_t stride, size_t v) { return vc && stride >= 8 && stride <= 256 && v && b.ok(v, (size_t)vc * stride); };
        if (fits(s7, b.u32(M + 0x30))) a7 = true;
        else if (fits(s6, b.u32(M + 0x50))) a6 = true;
        if (a7 || a6) oOther = at;
    }
    if (!a7 && !a6) {
        // no mesh list: what the file is, by the names in it
        auto contains = [&](const char* k) {
            size_t kl = strlen(k);
            for (size_t i = 0; i + kl <= b.n; ++i) if (!memcmp(b.d + i, k, kl)) return true;
            return false;
        };
        if (contains(".glsl") || contains(".cg")) model.warnings.push_back("a shader effect (its GLSL / Cg programs): no meshes in it");
        else if (contains("-emitter") || contains("gnps_emitter")) model.warnings.push_back("a particle effect: no meshes in it, only its emitters");
        else if (contains("-camera")) model.warnings.push_back("a camera (a cut-scene's or a menu's): no meshes in it");
        else if (contains("-node-rotation") || contains("-node-translation") || contains("-anim"))
            model.warnings.push_back("an animation (nodes that move, a camera path): no meshes in it");
        else model.warnings.push_back("a 32-bit BRES with a root G Tool does not know (or no geometry)");
        return model;
    }
    if (info) info->compression += std::string(info->compression.empty() ? "" : ", ") +
                                   (oOther ? "32-bit BRES" : a7 ? "Asphalt 7 BRES (32-bit)" : "Asphalt 6 BRES (32-bit)");
    const size_t oGeo = oOther ? oOther : a7 ? 0x84 : 0x64;
    const size_t oTex = oGeo - (a7 ? 0x1c : 0x18), texStride = a7 ? 0x10 : 0x14, oMat = oGeo - (a7 ? 0xc : 8),
                 oScene = oGeo + (a7 ? 0x2c : 0x30);
    // textures, by index
    std::vector<std::string> textures;
    {
        size_t at;
        uint32_t c = b.arr(R + oTex, at);
        for (uint32_t i = 0; i < c; ++i) {
            textures.push_back(b.str(at + i * texStride + 8));
            if (info) info->texturePaths.push_back(textures.back());
        }
        if (info) info->textures = (int)c;
    }
    // materials: the diffuse sampler's texture
    std::map<std::string, std::string> matTex;     // name and id -> texture
    std::map<std::string, std::string> idTex;
    std::set<std::string> solid;                   // drawn solid whatever the picture's alpha holds
    std::set<std::string> nameSet;
    {
        size_t at;
        uint32_t c = b.arr(R + oMat, at);
        if (info) info->materials = (int)c;
        for (uint32_t i = 0; i < c; ++i) {
            size_t M = at + (size_t)i * 0x24;
            Material mt;
            mt.name = b.str(M);
            std::string id = b.str(M + 4);
            size_t pp;
            uint32_t pc = b.arr(M + 0x10, pp);
            std::string first, diffuse, named;
            for (uint32_t k = 0; k < pc && k < 512; ++k) {
                size_t P = pp + (size_t)k * 0x18;
                uint32_t type = b.u32(P + 8);
                if (type != (a7 ? 0x0du : 0x0bu)) continue;
                size_t val = b.u32(P + 0x10);
                uint32_t ti = a7 ? b.u32(b.u32(val + 4)) : b.u32(val + 8);
                if (ti >= textures.size() || textures[ti].empty()) continue;
                std::string pn = lowerAscii(b.str(P));
                if (pn.find("light") != std::string::npos || pn.find("refl") != std::string::npos ||
                    pn.find("normal") != std::string::npos || pn.find("spec") != std::string::npos) {
                    if (first.empty() && pn.find("light") == std::string::npos) first = textures[ti];
                    continue;
                }
                // by its own name, over a blend or ambient map listed before it
                if (pn == "diffusemap" || pn == "diffuse-sampler") { if (named.empty()) named = textures[ti]; continue; }
                if (diffuse.empty()) diffuse = textures[ti];
            }
            if (!named.empty()) diffuse = named;
            mt.diffuse = diffuse.empty() ? first : diffuse;
            std::string l = lowerAscii(mt.name);
            if (l.find("glass") != std::string::npos || l.find("window") != std::string::npos ||
                l.find("transparen") != std::string::npos)
                mt.alphaBlend = true;
            // a glow (the lit lamps, Stopglow) is light added to the picture, on
            // black: not a black card
            // (Asphalt 7's shaders say it: "#Diffuse-Additive-fx", and which are solid)
            std::string fx = lowerAscii(b.str(M + 0xc));
            bool track = a7 && (fx.compare(0, 8, "#diffuse") == 0 || fx.compare(0, 13, "#roadmaterial") == 0);
            bool light = track && fx.find("additive") != std::string::npos;
            if (track && !light && fx.find("alpha") == std::string::npos && fx.find("transp") == std::string::npos &&
                fx.find("blend") == std::string::npos) solid.insert(mt.name);
            if ((light || l.find("glow") != std::string::npos) && !mt.diffuse.empty()) {
                mt.diffuse = "#alpha:000000:" + mt.diffuse;
                mt.additive = true;
            }
            // a name wins over another material's id (the A7 bus: Body_Refl1's id is
            // "Body_Refl", the name of the body's own material)
            matTex[mt.name] = mt.diffuse;
            nameSet.insert(mt.name);
            if (!id.empty() && !nameSet.count(id)) idTex[id] = mt.diffuse;
            if (!mt.name.empty()) model.materials.push_back(mt);
        }
    }
    for (const auto& kv : idTex) if (!nameSet.count(kv.first)) matTex.emplace(kv.first, kv.second);
    // geometries
    struct G32 { std::string name, id; Model parts; bool ok = false; };
    std::vector<G32> geoms;
    std::map<std::string, size_t> byUrl;
    {
        size_t at;
        uint32_t c = b.arr(R + oGeo, at);
        if (info) info->geometries = (int)c;
        for (uint32_t gi = 0; gi < c; ++gi) {
            size_t E = at + (size_t)gi * 0x10;
            G32 g;
            g.name = b.str(E);
            g.id = b.str(E + 4);
            size_t M = b.u32(E + 0xc);
            uint32_t vc = b.u32(M + 4);
            uint32_t stride = 0, na = 0;
            std::vector<uint32_t> offs, types, comps;
            size_t vd, subAt;
            uint32_t subs;
            auto list = [&](size_t o, std::vector<uint32_t>& out) {
                size_t p;
                uint32_t n = b.arr(o, p);
                for (uint32_t k = 0; k < n && k < 16; ++k) out.push_back(b.u32(p + 4 * k));
            };
            if (a7) {
                std::vector<uint32_t> strides;
                list(M + 0x08, strides);
                list(M + 0x10, offs);
                list(M + 0x18, types);
                list(M + 0x20, comps);
                stride = strides.empty() ? 0 : strides[0];
                vd = b.u32(M + 0x30);
                subs = b.u32(M + 0x38);
                subAt = b.u32(M + 0x3c);
            } else {
                stride = b.u32(M + 0x2c);
                list(M + 0x30, offs);
                list(M + 0x38, types);
                list(M + 0x40, comps);
                vd = b.u32(M + 0x50);
                subs = b.u32(M + 0x0c);
                subAt = b.u32(M + 0x10);
            }
            na = (uint32_t)std::min({ offs.size(), types.size(), comps.size() });
            vd += 4;
            if (!vc || !stride || !na || !b.ok(vd, (size_t)vc * stride) || subs > 4096) {
                model.warnings.push_back(g.name + ": vertex data not read");
                geoms.push_back(std::move(g));
                continue;
            }
            // position first; then a 3-float normal, 4 bytes of colour, uv pairs
            int nrmA = -1, colA = -1, uvA = -1;
            for (uint32_t k = 1; k < na; ++k) {
                if (comps[k] == 3 && types[k] == 6 && nrmA < 0) nrmA = (int)k;
                else if (comps[k] == 4 && types[k] == 1 && colA < 0) colA = (int)k;
                else if (comps[k] == 2 && types[k] == 6 && uvA < 0) uvA = (int)k;
            }
            std::vector<float> pos((size_t)vc * 3), nrm, uv, col;
            if (nrmA >= 0) nrm.resize((size_t)vc * 3);
            if (uvA >= 0) uv.resize((size_t)vc * 2);
            if (colA >= 0) col.resize((size_t)vc * 4);
            for (uint32_t v = 0; v < vc; ++v) {
                size_t base = vd + (size_t)v * stride;
                for (int c3 = 0; c3 < 3; ++c3) pos[v * 3 + c3] = b.f32(base + offs[0] + 4 * c3);
                if (nrmA >= 0) for (int c3 = 0; c3 < 3; ++c3) nrm[v * 3 + c3] = b.f32(base + offs[nrmA] + 4 * c3);
                if (uvA >= 0) {
                    uv[v * 2] = b.f32(base + offs[uvA]);
                    uv[v * 2 + 1] = 1.0f - b.f32(base + offs[uvA] + 4);
                }
                if (colA >= 0) for (int c4 = 0; c4 < 4; ++c4) col[v * 4 + c4] = (b.ok(base + offs[colA] + c4, 1) ? b.d[base + offs[colA] + c4] : 255) / 255.0f;
            }
            for (uint32_t si = 0; si < subs; ++si) {
                size_t S = subAt + (size_t)si * 0x38;
                std::string mat = b.str(S + 4);
                uint32_t ic = b.u32(S + 0x28);
                size_t ip = (size_t)b.u32(S + 0x2c) + 4;
                if (!ic || !b.ok(ip, (size_t)ic * 2)) continue;
                // Asphalt 7 counts a sub-mesh's indices from its first vertex
                // (+0x20; its last is at +0x24), Asphalt 6 from the mesh's
                const uint32_t first = a7 ? b.u32(S + 0x20) : 0;
                Mesh me;
                me.material = mat;
                std::map<uint32_t, uint32_t> remap;
                for (uint32_t k = 0; k + 2 < ic; k += 3) {
                    uint32_t tri[3];
                    bool good = true;
                    for (int c3 = 0; c3 < 3; ++c3) {
                        uint16_t rel;
                        memcpy(&rel, b.d + ip + (size_t)(k + c3) * 2, 2);
                        const uint32_t ix = first + rel;
                        if (ix >= vc) { good = false; break; }
                        auto it = remap.find(ix);
                        if (it == remap.end()) {
                            uint32_t nv = (uint32_t)(me.positions.size() / 3);
                            it = remap.emplace(ix, nv).first;
                            me.positions.insert(me.positions.end(), &pos[ix * 3], &pos[ix * 3] + 3);
                            if (!nrm.empty()) me.normals.insert(me.normals.end(), &nrm[ix * 3], &nrm[ix * 3] + 3);
                            if (!uv.empty()) me.uvs.insert(me.uvs.end(), &uv[ix * 2], &uv[ix * 2] + 2);
                            if (!col.empty()) me.colors.insert(me.colors.end(), &col[ix * 4], &col[ix * 4] + 4);
                        }
                        tri[c3] = it->second;
                    }
                    if (good) me.indices.insert(me.indices.end(), tri, tri + 3);
                }
                if (me.indices.empty()) continue;
                g.parts.meshes.push_back(std::move(me));
            }
            g.ok = !g.parts.meshes.empty();
            byUrl["#" + g.name] = geoms.size();
            if (!g.id.empty()) byUrl.emplace("#" + g.id, geoms.size());
            geoms.push_back(std::move(g));
        }
    }
    // Asphalt 6's morphers (the damage shapes) stand for their base mesh
    std::map<std::string, std::string> controllerBase;
    if (a6) {
        size_t at;
        uint32_t c = b.arr(R + oGeo + 8, at);
        for (uint32_t k = 0; k < c && k < 4096; ++k) {
            size_t E = at + (size_t)k * 0xc;
            std::string nm = b.str(E + 4);
            size_t data = b.u32(E + 8);
            std::string src = b.str(data);
            if (!nm.empty() && !src.empty()) controllerBase["#" + nm] = src;
        }
    }
    // Asphalt 6's cars: high-detail wheels beside the low ones
    bool hiResWheels = false;
    // and two whole bodies: HiRes (the garage's, the finest) and FullRes (the race's)
    bool hiBody = false, fullBody = false;
    for (const auto& g : geoms) {
        std::string l = lowerAscii(g.name);
        if (l.compare(0, 5, "hires") == 0) hiBody = true;
        if (l.compare(0, 7, "fullres") == 0) fullBody = true;
        if (l.find("wheelhires") != std::string::npos || l.find("rimhires") != std::string::npos) hiResWheels = true;
    }
    auto partLod = [&](const std::string& part) -> std::string {
        std::string l = lowerAscii(part);
        // the body tilted back and forward (HiRes_B / HiRes_F) and the
        // rider's poses (Driver_Accel, _Jump, _Left ...): the game swaps
        // them in; shown with the helpers, not over the car
        auto ends = [&](const char* k) { size_t n = strlen(k); return l.size() >= n && l.compare(l.size() - n, n, k) == 0; };
        if (ends("res_b") || ends("res_f") || ends("res_b_pivot") || ends("res_f_pivot")) return "HELPERS";
        if (l.compare(0, 7, "driver_") == 0) return "HELPERS";
        // the low wheels (Wheel_FL, Rim_FL_PIVOT) where high ones exist: a lower level
        if (hiResWheels && (l.compare(0, 6, "wheel_") == 0 || l.compare(0, 4, "rim_") == 0)) return "LOD1_LOW";
        if (isHelperName(l) || l.find("glow") != std::string::npos || l.find("lightson") != std::string::npos ||
            l.find("headon") != std::string::npos || l.find("stopon") != std::string::npos ||
            l.find("collision") != std::string::npos || l.find("camera") != std::string::npos ||
            l.find("center_route") != std::string::npos || l.find("the_sun") != std::string::npos ||
            l.find("lensflare") != std::string::npos || l.find("lens_flare") != std::string::npos)
            return "HELPERS";
        if (l.find("lod_low") != std::string::npos || l.find("lodlow") != std::string::npos) return "LOD1_LOW";
        if (l.find("rank") == 0) return "HELPERS";              // the race-position card
        if (hiBody && fullBody && l.compare(0, 7, "fullres") == 0) return "LOD1_MID";
        if (l.find("lowres") != std::string::npos) return "LOD1_LOW";
        if (l.find("boxres") != std::string::npos) return "LOD3_BOX";
        return lod.empty() ? "LOD0" : lod;
    };
    std::vector<uint8_t> used(geoms.size(), 0);
    std::set<std::string> names;
    auto uniqueName = [&](std::string s) {
        std::string base = s;
        for (int k = 2; names.count(s); ++k) s = base + "_" + std::to_string(k);
        names.insert(s);
        return s;
    };
    auto place = [&](size_t gi, const Mat& M, const std::string& part) {
        used[gi] = 1;
        Model piece = geoms[gi].parts;
        for (Mesh& me : piece.meshes) {
            me.part = part;
            me.lod = partLod(part);
            auto it = matTex.find(me.material);
            if (it != matTex.end()) me.texture = it->second;
            if (solid.count(me.material)) me.blend = 0;
            me.name = uniqueName(part + "_" + (me.material.empty() ? std::string("mesh") : me.material));
        }
        transformModel(piece, M.m);
        for (Mesh& me : piece.meshes) model.meshes.push_back(std::move(me));
    };
    int nodeCount = 0;
    std::function<void(size_t, const Mat&, int, int)> walk = [&](size_t N, const Mat& parent, int depth, int up) {
        if (depth > 64 || !b.ok(N, 0x50) || nodeCount > 200000) return;
        ++nodeCount;
        float t[3] = { b.f32(N + 0x0c), b.f32(N + 0x10), b.f32(N + 0x14) };
        float q[4] = { b.f32(N + 0x18), b.f32(N + 0x1c), b.f32(N + 0x20), b.f32(N + 0x24) };
        float s3[3] = { b.f32(N + 0x28), b.f32(N + 0x2c), b.f32(N + 0x30) };
        for (float& v : s3) if (!(std::fabs(v) > 1e-12f)) v = 1;
        Mat M = mul(parent, trs(t, q, s3));
        std::string id = b.str(N + 4);
        if (id.empty()) id = stripSuffix(b.str(N), "-node");
        const int self = addNode(model, b.str(N).empty() ? id : b.str(N), up, t, q, s3);
        size_t ip;
        uint32_t ic = b.arr(N + 0x40, ip);
        int placed = 0;
        for (uint32_t k = 0; k < ic && k < 64; ++k) {
            std::string url = b.str(ip + (size_t)k * 0x20 + 0xc);
            auto cb = controllerBase.find(url);
            if (cb != controllerBase.end()) url = cb->second;
            auto it = byUrl.find(url);
            if (it == byUrl.end() || !geoms[it->second].ok) continue;
            const size_t before = model.meshes.size();
            place(it->second, M, id);
            for (size_t z = before; z < model.meshes.size(); ++z) model.meshes[z].node = self;
            ++placed;
        }
        if (!placed && !id.empty()) {
            Hardpoint h;
            h.name = id;
            h.pos[0] = M.m[12]; h.pos[1] = M.m[13]; h.pos[2] = M.m[14];
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) h.basis[r * 3 + c] = M.m[c * 4 + r];
            model.points.push_back(h);
        }
        size_t cp;
        uint32_t cc = b.arr(N + 0x38, cp);
        for (uint32_t k = 0; k < cc && k < 8192; ++k) walk(cp + (size_t)k * 0x50, M, depth + 1, self);
    };
    {
        size_t at;
        uint32_t c = b.arr(R + oScene, at);
        for (uint32_t i = 0; i < c && i < 16; ++i) {
            size_t S = at + (size_t)i * 0x10;
            size_t np;
            uint32_t nn = b.arr(S + 8, np);
            for (uint32_t k = 0; k < nn && k < 65536; ++k) walk(np + (size_t)k * 0x50, identity(), 0, -1);
        }
    }
    if (info) info->nodes = nodeCount;
    for (size_t gi = 0; gi < geoms.size(); ++gi)
        if (!used[gi] && geoms[gi].ok)
            place(gi, identity(), geoms[gi].id.empty() ? stripSuffix(geoms[gi].name, "-mesh") : geoms[gi].id);
    model.valid = !model.meshes.empty();
    if (!model.valid) model.warnings.push_back("the model has no triangles");
    return model;
}

Model loadBdae(const uint8_t* data, size_t len, const std::string& lod, BdaeInfo* info) {
    Model model;
    Bytes raw;
    std::string err;
    if (!unwrapBdae(data, len, raw, info, err)) { model.warnings.push_back(err); return model; }
    Bres b;
    b.d = raw.data();
    b.n = raw.size();
    if (b.n < 64 || memcmp(b.d, "BRES", 4) != 0) { model.warnings.push_back("not a BRES file"); return model; }
    if (isBres32(raw.data(), raw.size())) return loadBres32(raw, lod, info);
    if (b.u32(4) != 0xFFFE)
        model.warnings.push_back("BRES version " + std::to_string(b.u32(4)) + " (G Tool knows 65534); read anyway");
    uint32_t nrel = b.u32(0x10);
    size_t relAt = (size_t)b.u64(0x18);
    if (!b.ok(relAt, (size_t)nrel * 8)) { model.warnings.push_back("relocation table out of range"); return model; }
    b.rel.resize(nrel);
    for (uint32_t i = 0; i < nrel; ++i) b.rel[i] = b.u64(relAt + 8 * (size_t)i);
    std::sort(b.rel.begin(), b.rel.end());
    b.strStart = (size_t)b.u64(0x20);
    b.dataStart = (size_t)b.u64(0x28);
    if (!b.ok(b.dataStart, 0x120)) { model.warnings.push_back("root record out of range"); return model; }
    // Asphalt Street Storm packs single blobs (vertex and index buffers)
    // inside the file: "padA", " 4zL", packed and plain size, a checksum, then
    // 36 bytes in an LZ4 block. Each is unpacked to the end of the buffer and
    // the blob references pointing at it are turned to the plain copy.
    {
        std::vector<std::pair<size_t, Bytes>> unpacked;
        for (size_t o = b.dataStart; o + 36 <= raw.size(); o += 4) {
            if (memcmp(raw.data() + o, "padA 4zL", 8) != 0) continue;
            uint32_t cs, us;
            memcpy(&cs, raw.data() + o + 8, 4);
            memcpy(&us, raw.data() + o + 12, 4);
            if (!cs || cs > raw.size() - o - 36 || us > (256u << 20)) continue;
            Bytes plain;
            if (!lz4DecompressBlock(raw.data() + o + 36, cs, us, plain) || plain.size() != us) continue;
            unpacked.push_back({ o, std::move(plain) });
            o += 32 + (cs & ~3u);
        }
        if (!unpacked.empty()) {
            size_t base = raw.size();
            std::map<uint64_t, std::pair<uint64_t, uint64_t>> moved;   // old offset -> new offset, size
            for (auto& u : unpacked) {
                while (base % 16) { raw.push_back(0); ++base; }
                moved[u.first] = { base, u.second.size() };
                raw.insert(raw.end(), u.second.begin(), u.second.end());
                base = raw.size();
            }
            // blob reference: u32 ?, u32 flags, u64 offset, u64 size
            size_t limit = unpacked.empty() ? 0 : base;
            limit = std::min(limit, (size_t)moved.begin()->second.first);   // the original bytes only
            std::vector<std::pair<size_t, size_t>> skip;                       // the packed blobs
            for (auto& u : unpacked) {
                uint32_t cs;
                memcpy(&cs, raw.data() + u.first + 8, 4);
                skip.push_back({ u.first, u.first + 36 + cs });
            }
            size_t sk = 0;
            for (size_t o = b.dataStart; o + 16 <= limit; o += 4) {
                while (sk < skip.size() && o >= skip[sk].second) ++sk;
                if (sk < skip.size() && o >= skip[sk].first) { o = (skip[sk].second & ~(size_t)3); continue; }
                uint64_t v;
                memcpy(&v, raw.data() + o, 8);
                auto it = moved.find(v);
                if (it == moved.end()) continue;
                memcpy(raw.data() + o, &it->second.first, 8);
                memcpy(raw.data() + o + 8, &it->second.second, 8);
            }
            b.d = raw.data();
            b.n = raw.size();
            if (info) info->compression += info->compression.empty() ? "LZ4 buffers" : ", LZ4 buffers";
        }
    }
    const size_t R = b.dataStart;
    if (info) info->bresSize = b.n;
    // Two root layouts: Overdrive City's, and the older one of GT Racing 2
    // (textures 24 bytes, materials 0x40, everything 0x18-0x20 earlier)
    struct Layout { size_t tex, texStride, mat, matStride, geo, scene; uint32_t samplerType;
                    size_t subShift, children, instances; };
    Layout L{ 0x9C, 32, 0xB4, 0x50, 0xBC, 0xE4, 0x10, 0, 0x48, 0x50 };
    {
        auto looksLikeGeometries = [&](size_t at) {
            size_t p;
            uint32_t n = b.arr(R + at, p);
            if (!n || n > 100000 || !b.ok(p, 24)) return false;
            std::string nm = b.str(p);
            return nm.size() > 5 && nm.compare(nm.size() - 5, 5, "-mesh") == 0;
        };
        if (!looksLikeGeometries(0xBC) && looksLikeGeometries(0xB4)) {
            // Asphalt Street Storm: Overdrive City's records, the root 8 bytes shorter
            L = Layout{ 0x94, 32, 0xAC, 0x50, 0xB4, 0xDC, 0x10, 0, 0x48, 0x50 };
            if (info) info->compression += info->compression.empty() ? "Street Storm layout" : ", Street Storm layout";
        } else if (!looksLikeGeometries(0xBC) && looksLikeGeometries(0xA4)) {
            // version 0.0.0.911: GT Racing 2's records, the root 8 bytes longer
            L = Layout{ 0x8C, 24, 0x9C, 0x40, 0xA4, 0xCC, 0x0D, 0x0C, 0x44, 0x4C };
            if (info) info->compression += info->compression.empty() ? "version 911 layout" : ", version 911 layout";
        } else if (!looksLikeGeometries(0xBC) && looksLikeGeometries(0x9C)) {
            L = Layout{ 0x84, 24, 0x94, 0x40, 0x9C, 0xC4, 0x0D, 0x0C, 0x44, 0x4C };
            if (info) info->compression += info->compression.empty() ? "GT Racing 2 layout" : ", GT Racing 2 layout";
        }
    }

    // ---- textures ----
    std::map<size_t, std::string> textureAt;      // entry offset -> path
    std::vector<std::string> textureList;          // by index (GT Racing 2's samplers)
    {
        size_t at;
        uint32_t n = b.arr(R + L.tex, at);
        for (uint32_t i = 0; i < n; ++i) {
            std::string path = b.str(at + (size_t)i * L.texStride + 16);
            textureAt[at + (size_t)i * L.texStride] = path;
            textureList.push_back(path);
            if (info) info->texturePaths.push_back(path);
        }
        if (info) info->textures = (int)n;
    }
    // ---- materials: the diffuse texture each one samples ----
    std::set<std::string> solid;                   // drawn solid whatever the picture's alpha holds
    {
        size_t at;
        uint32_t n = b.arr(R + L.mat, at);
        if (info) info->materials = (int)n;
        for (uint32_t i = 0; i < n; ++i) {
            size_t M = at + (size_t)i * L.matStride;
            Material mt;
            mt.name = b.str(M);
            size_t pp;
            uint32_t pc = b.arr(M + 0x20, pp);
            std::string firstSampler;
            for (uint32_t k = 0; k < pc && k < 256; ++k) {
                size_t P = pp + (size_t)k * 0x20;
                std::string pname = b.str(P);
                size_t val = b.relAt(P + 0x18);
                if (L.samplerType == 0x0D && b.u32(P + 0x10) == 0x16 && pname.find("CurrentTechnique") != std::string::npos) {
                    // GT Racing 2 names how it is drawn: "Opaque", "LightMap_burn",
                    // "LightMap_burn_specmap_alpha" (a gloss mask in the alpha) are
                    // solid; "Alpha...", "AT_...", "Additive..." and so on are not
                    std::string t = lowerAscii(b.str(val + 16));
                    bool seeThrough = t.compare(0, 5, "alpha") == 0 || t.compare(0, 3, "at_") == 0 ||
                                      t.find("_at") != std::string::npos ||
                                      (t.find("_alpha") != std::string::npos && t.find("specmap_alpha") == std::string::npos &&
                                       t.find("no_alpha") == std::string::npos);
                    bool named = t.compare(0, 6, "opaque") == 0 || t.compare(0, 13, "lightmap_burn") == 0 ||
                                 t == "solid_no_alpha" || t == "refl_light_pixel_sph";
                    if (named && !seeThrough) solid.insert(mt.name);
                    continue;
                }
                if (b.u32(P + 0x10) != L.samplerType) continue;   // a sampler
                if (!b.u32(val)) continue;
                std::string texPath;
                if (L.samplerType == 0x0D) {
                    // GT Racing 2: the texture's index, 0x20 into the value
                    uint32_t ti = b.u32(val + 0x20);
                    if (ti >= textureList.size()) continue;
                    texPath = textureList[ti];
                } else {
                    size_t tex = b.relAt(val + 8);
                    auto it = textureAt.find(tex);
                    if (it == textureAt.end()) continue;
                    texPath = it->second;
                }
                if (texPath.empty()) continue;
                // (a light, gloss or bump map never stands in for the picture)
                std::string lname = lowerAscii(pname);
                bool helper = lname.find("light") != std::string::npos || lname.find("spec") != std::string::npos ||
                              lname.find("normal") != std::string::npos || lname.find("bump") != std::string::npos ||
                              lname.find("mask") != std::string::npos;
                if (firstSampler.empty() && !helper) firstSampler = texPath;
                if ((pname == "diffuse-sampler" || pname == "DiffSampler" || pname == "DiffuseMapSampler" || pname == "DiffMap") &&
                    mt.diffuse.empty()) mt.diffuse = texPath;
            }
            if (mt.diffuse.empty()) mt.diffuse = firstSampler;
            std::string l = lowerAscii(mt.name);
            if (l.find("glass") != std::string::npos || l.find("window") != std::string::npos) mt.alphaBlend = true;
            if (!mt.name.empty()) model.materials.push_back(mt);
        }
    }
    auto materialNamed = [&](const std::string& n) -> const Material* {
        for (const Material& m : model.materials) if (m.name == n) return &m;
        return nullptr;
    };
    // ---- geometries ----
    std::vector<GeomData> geoms;
    std::map<std::string, size_t> geomByUrl;
    {
        size_t at;
        uint32_t n = b.arr(R + L.geo, at);
        if (info) info->geometries = (int)n;
        for (uint32_t i = 0; i < n; ++i) {
            GeomData g = readGeometry(b, at + (size_t)i * 24, model.warnings, L.subShift);
            geomByUrl["#" + g.name] = geoms.size();
            if (!g.id.empty()) geomByUrl.emplace("#" + g.id, geoms.size());
            geoms.push_back(std::move(g));
        }
    }
    // ---- skins: a controller stands for the mesh it bends ----
    std::vector<Controller> controllers;
    std::map<std::string, size_t> controllerByUrl;
    {
        size_t at;
        uint32_t n = b.arr(R + L.geo + 8, at);
        for (uint32_t i = 0; i < n && i < 4096; ++i) {
            const size_t E = at + (size_t)i * 0x38;
            Controller c;
            if (!b.ok(E, 0x38) || !readController(b, E, c)) continue;
            for (const std::string& nm : { b.str(E), b.str(E + 8) }) if (!nm.empty()) controllerByUrl.emplace("#" + nm, controllers.size());
            controllers.push_back(std::move(c));
        }
    }
    // ---- the node tree: place every instance, keep the empties ----
    // Street Storm is exported Z-up (3ds Max); the tool is Y-up
    Mat rootM = identity();
    if (L.tex == 0x94 || L.tex == 0x8C) {
        for (float& v : rootM.m) v = 0;
        rootM.m[0] = 1; rootM.m[6] = -1; rootM.m[9] = 1; rootM.m[15] = 1;
    }
    std::vector<uint8_t> used(geoms.size(), 0);
    std::set<std::string> names;
    std::vector<std::string> nodeSids;
    int nodeCount = 0;
    auto uniqueName = [&](std::string s) {
        std::string base = s;
        for (int k = 2; names.count(s); ++k) s = base + "_" + std::to_string(k);
        names.insert(s);
        return s;
    };
    auto addGeometry = [&](size_t gi, const Mat& M, const std::string& part) {
        const GeomData& g = geoms[gi];
        used[gi] = 1;
        Model piece;
        for (const Mesh& src : g.parts) {
            Mesh me = src;
            me.part = part;
            me.lod = isHelperName(part) || isHelperName(g.name) || isHelperName(me.material) ? "HELPERS" : lod;
            if (me.lod != "HELPERS") {
                // GT Racing 2 keeps a car's detail levels in one file, by name
                std::string lp = lowerAscii(part);
                if (lp.find("midres") != std::string::npos) me.lod = "LOD1_MID";
                else if (lp.find("lowres") != std::string::npos) me.lod = "LOD2_LOW";
                else if (lp.find("boxres") != std::string::npos) me.lod = "LOD3_BOX";
                // version 911: lod_00_taxi, lod_01_taxi ...; collide_taxi, shadow
                else if (L.tex == 0x8C && lp.compare(0, 4, "lod_") == 0 && lp.size() > 6 && lp[4] == '0' && lp[5] >= '0' && lp[5] <= '9')
                    me.lod = std::string("LOD") + lp[5];
                else if (L.tex == 0x8C && (lp.compare(0, 7, "collide") == 0 || lp.compare(0, 6, "shadow") == 0)) me.lod = "HELPERS";
                // and a track's far copy of itself, which lies over the real one
                else if (L.samplerType == 0x0D && (lp.compare(0, 7, "lod_low") == 0 || lp.compare(0, 8, "lod__low") == 0) &&
                         me.indices.size() > 6) me.lod = "LOD1_LOW";
            }
            me.name = uniqueName(part + "_" + (me.material.empty() ? std::string("mesh") : me.material) +
                                 (lod.empty() || lod == "LOD0" ? std::string() : "_" + lod));
            if (const Material* mt = materialNamed(me.material)) me.texture = mt->diffuse;
            if (solid.count(me.material)) me.blend = 0;
            piece.meshes.push_back(std::move(me));
        }
        transformModel(piece, M.m);
        for (Mesh& me : piece.meshes) model.meshes.push_back(std::move(me));
    };
    memcpy(model.nodeRoot, rootM.m, sizeof(rootM.m));
    std::function<void(size_t, const Mat&, int, int)> walk = [&](size_t N, const Mat& parent, int depth, int up) {
        if (depth > 64 || !b.ok(N, 0x60) || nodeCount > 200000) return;
        ++nodeCount;
        float t[3] = { b.f32(N + 0x18), b.f32(N + 0x1C), b.f32(N + 0x20) };
        float q[4] = { b.f32(N + 0x24), b.f32(N + 0x28), b.f32(N + 0x2C), b.f32(N + 0x30) };
        float s[3] = { b.f32(N + 0x34), b.f32(N + 0x38), b.f32(N + 0x3C) };
        for (float& v : s) if (!(std::fabs(v) > 1e-12f)) v = 1;
        Mat M = mul(parent, trs(t, q, s));
        std::string id = b.str(N + 8);
        if (id.empty()) id = stripSuffix(b.str(N), "-node");
        const int self = addNode(model, b.str(N).empty() ? id : b.str(N), up, t, q, s);
        nodeSids.push_back(b.str(N + 0x10));
        size_t ip;
        uint32_t ic = b.arr(N + L.instances, ip);
        int placed = 0;
        for (uint32_t k = 0; k < ic && k < 64; ++k) {
            size_t I = ip + (size_t)k * 0x98;
            std::string url = b.str(I + 0x10);
            auto cb = controllerByUrl.find(url);
            if (cb != controllerByUrl.end()) url = controllers[cb->second].source;
            auto it = geomByUrl.find(url);
            if (it == geomByUrl.end() || !geoms[it->second].ok) continue;
            const size_t before = model.meshes.size();
            addGeometry(it->second, M, id);
            for (size_t z = before; z < model.meshes.size(); ++z) model.meshes[z].node = self;
            if (cb == controllerByUrl.end()) { ++placed; continue; }
            const Skin& all = controllers[cb->second].skin;
            const GeomData& g = geoms[it->second];
            for (size_t z = before; z < model.meshes.size(); ++z) {
                const std::vector<uint32_t>& ord = g.order[z - before];
                auto sk = std::make_shared<Skin>();
                sk->bones = all.bones;
                sk->bind = all.bind;
                sk->rest = g.parts[z - before].positions;
                sk->restNormals = g.parts[z - before].normals;
                bool fits = true;
                for (uint32_t v : ord) {
                    if ((size_t)v * 4 + 4 > all.joints.size()) { fits = false; break; }
                    sk->joints.insert(sk->joints.end(), &all.joints[v * 4], &all.joints[v * 4] + 4);
                    sk->weights.insert(sk->weights.end(), &all.weights[v * 4], &all.weights[v * 4] + 4);
                }
                if (fits) model.meshes[z].skin = sk;
            }
            ++placed;
        }
        if (!placed && !id.empty()) {
            Hardpoint h;
            h.name = id;
            h.pos[0] = M.m[12]; h.pos[1] = M.m[13]; h.pos[2] = M.m[14];
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) h.basis[r * 3 + c] = M.m[c * 4 + r];
            model.points.push_back(h);
        }
        size_t cp;
        uint32_t cc = b.arr(N + L.children, cp);
        for (uint32_t k = 0; k < cc && k < 4096; ++k) walk(cp + (size_t)k * 0x60, M, depth + 1, self);
    };
    {
        size_t at;
        uint32_t n = b.arr(R + L.scene, at);
        for (uint32_t i = 0; i < n && i < 16; ++i) {
            size_t rp;
            uint32_t rc = b.arr(at + (size_t)i * 24 + 0x10, rp);
            for (uint32_t k = 0; k < rc && k < 4096; ++k) walk(rp + (size_t)k * 0x60, rootM, 0, -1);
        }
    }
    if (info) info->nodes = nodeCount;
    // geometry no node places: at the origin, so nothing is lost
    for (size_t gi = 0; gi < geoms.size(); ++gi)
        if (!used[gi] && geoms[gi].ok) {
            addGeometry(gi, rootM, geoms[gi].id.empty() ? stripSuffix(geoms[gi].name, "-mesh") : geoms[gi].id);
            model.warnings.push_back(geoms[gi].name + " is in no node; placed at the origin");
        }
    // the skins' bones by name or id, then bent into the pose the nodes have
    for (Mesh& me : model.meshes) {
        if (!me.skin) continue;
        auto sk = std::make_shared<Skin>(*me.skin);
        size_t known = 0;
        for (const std::string& bone : sk->bones) {
            int at = -1;
            for (const std::string& want : { bone, bone + "-node" })
                for (size_t z = 0; z < model.nodes.size() && at < 0; ++z)
                    if (model.nodes[z].name == want || nodeSids[z] == want) at = (int)z;
            sk->nodes.push_back(at);
            if (at >= 0) ++known;
        }
        orderBones(model, *sk);
        if (known * 2 < sk->bones.size()) me.skin.reset();      // (a skeleton in another file)
        else me.skin = sk;
    }
    bendModel(model);
    // the materials the meshes use, and nothing else
    std::vector<Material> usedMats;
    for (const Mesh& me : model.meshes) {
        bool have = false;
        for (const Material& m : usedMats) if (m.name == me.material) have = true;
        if (have || me.material.empty()) continue;
        if (const Material* found = materialNamed(me.material)) usedMats.push_back(*found);
        else { Material fresh; fresh.name = me.material; fresh.diffuse = me.texture; usedMats.push_back(fresh); }
    }
    model.materials.swap(usedMats);
    model.valid = !model.meshes.empty();
    if (!model.valid && model.warnings.empty())
        model.warnings.push_back(len < 4096 ? "an empty file: the game ships it with no geometry in it (" +
                                                  std::to_string(len) + " bytes)"
                                            : std::string("the model has no triangles"));
    return model;
}

// ================================================================ .tx (JSON)

namespace {

// just enough JSON for the .tx files: objects, arrays, strings, numbers,
// true / false / null; trailing commas and // comments tolerated
struct JVal {
    enum Kind { NUL, BOOL, NUM, STR, ARR, OBJ } kind = NUL;
    double num = 0;
    std::string str;
    std::vector<JVal> arr;
    std::vector<std::pair<std::string, JVal>> obj;
};

struct JParser {
    const std::string& s;
    size_t p = 0;
    explicit JParser(const std::string& t) : s(t) {}
    void ws() {
        for (;;) {
            while (p < s.size() && (unsigned char)s[p] <= ' ') ++p;
            if (p + 1 < s.size() && s[p] == '/' && s[p + 1] == '/') { while (p < s.size() && s[p] != '\n') ++p; continue; }
            if (p + 1 < s.size() && s[p] == '/' && s[p + 1] == '*') {
                size_t e = s.find("*/", p + 2);
                p = e == std::string::npos ? s.size() : e + 2;
                continue;
            }
            break;
        }
    }
    bool str(std::string& out) {
        if (p >= s.size() || s[p] != '"') return false;
        ++p;
        out.clear();
        while (p < s.size() && s[p] != '"') {
            char c = s[p++];
            if (c == '\\' && p < s.size()) {
                char e = s[p++];
                switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    unsigned v = 0;
                    for (int k = 0; k < 4 && p < s.size(); ++k) {
                        char h = s[p++];
                        v = v * 16 + (unsigned)(isdigit((unsigned char)h) ? h - '0' : (tolower(h) - 'a' + 10));
                    }
                    if (v < 0x80) out += (char)v;
                    else if (v < 0x800) { out += (char)(0xC0 | (v >> 6)); out += (char)(0x80 | (v & 63)); }
                    else { out += (char)(0xE0 | (v >> 12)); out += (char)(0x80 | ((v >> 6) & 63)); out += (char)(0x80 | (v & 63)); }
                    break;
                }
                default: out += e;
                }
            } else {
                out += c;
            }
        }
        if (p >= s.size()) return false;
        ++p;
        return true;
    }
    bool value(JVal& v, int depth) {
        if (depth > 64) return false;
        ws();
        if (p >= s.size()) return false;
        char c = s[p];
        if (c == '{') {
            v.kind = JVal::OBJ;
            ++p;
            for (;;) {
                ws();
                if (p < s.size() && s[p] == '}') { ++p; return true; }
                std::string key;
                if (!str(key)) return false;
                ws();
                if (p >= s.size() || s[p] != ':') return false;
                ++p;
                JVal child;
                if (!value(child, depth + 1)) return false;
                v.obj.emplace_back(std::move(key), std::move(child));
                ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == '}') { ++p; return true; }
                return false;
            }
        }
        if (c == '[') {
            v.kind = JVal::ARR;
            ++p;
            for (;;) {
                ws();
                if (p < s.size() && s[p] == ']') { ++p; return true; }
                JVal child;
                if (!value(child, depth + 1)) return false;
                v.arr.push_back(std::move(child));
                ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == ']') { ++p; return true; }
                return false;
            }
        }
        if (c == '"') { v.kind = JVal::STR; return str(v.str); }
        if (s.compare(p, 4, "true") == 0) { v.kind = JVal::BOOL; v.num = 1; p += 4; return true; }
        if (s.compare(p, 5, "false") == 0) { v.kind = JVal::BOOL; v.num = 0; p += 5; return true; }
        if (s.compare(p, 4, "null") == 0) { v.kind = JVal::NUL; p += 4; return true; }
        size_t start = p;
        while (p < s.size() && (isdigit((unsigned char)s[p]) || s[p] == '-' || s[p] == '+' || s[p] == '.' ||
                                s[p] == 'e' || s[p] == 'E'))
            ++p;
        if (p == start) return false;
        v.kind = JVal::NUM;
        v.num = strtod(s.substr(start, p - start).c_str(), nullptr);
        return true;
    }
};

void collectMaterials(const JVal& v, TxFile& tx, int depth) {
    if (depth > 32 || v.kind != JVal::OBJ) return;
    for (const auto& kv : v.obj) {
        if (kv.first == "@base" && kv.second.kind == JVal::STR && tx.base.empty()) tx.base = kv.second.str;
        if (kv.first == "/Materials" && kv.second.kind == JVal::OBJ) {
            for (const auto& m : kv.second.obj) {
                if (m.second.kind != JVal::OBJ) continue;
                TxMaterial tm;
                tm.name = m.first;
                if (!tm.name.empty() && tm.name[0] == '/') tm.name.erase(0, 1);
                for (const auto& f : m.second.obj) {
                    if (f.first == "Technique" && f.second.kind == JVal::STR) tm.technique = f.second.str;
                    else if (f.second.kind == JVal::STR && f.first.size() > 7 &&
                             f.first.compare(f.first.size() - 7, 7, "Sampler") == 0)
                        tm.samplers[f.first] = f.second.str;
                    else if (f.first == "MainColor" && f.second.kind == JVal::ARR && f.second.arr.size() >= 3) {
                        for (size_t k = 0; k < 4 && k < f.second.arr.size(); ++k)
                            tm.mainColor[k] = (float)f.second.arr[k].num;
                        tm.hasMainColor = true;
                    }
                }
                // a later variant of the same material adds to the first
                bool merged = false;
                for (TxMaterial& old : tx.materials)
                    if (old.name == tm.name) {
                        for (auto& s : tm.samplers) old.samplers.insert(s);
                        if (old.technique.empty()) old.technique = tm.technique;
                        if (!old.hasMainColor && tm.hasMainColor) {
                            memcpy(old.mainColor, tm.mainColor, sizeof(tm.mainColor));
                            old.hasMainColor = true;
                        }
                        merged = true;
                    }
                if (!merged) tx.materials.push_back(std::move(tm));
            }
            continue;
        }
        collectMaterials(kv.second, tx, depth + 1);
    }
}

bool isTexturePathValue(const std::string& v) {
    if (v.empty() || v.compare(0, 10, "Texture2D:") == 0) return false;
    std::string e = extensionOf(v);
    return e == "tga" || e == "ktx" || e == "png" || e == "jpg" || e == "dds" || e == "pvr";
}

} // namespace

TxFile parseTx(const std::string& text) {
    TxFile tx;
    JParser jp(text);
    JVal root;
    if (!jp.value(root, 0)) return tx;
    collectMaterials(root, tx, 0);
    tx.ok = true;
    return tx;
}

int applyTx(Model& m, const TxFile& tx) {
    if (!tx.ok) return 0;
    int changed = 0;
    auto find = [&](const std::string& name) -> const TxMaterial* {
        for (const TxMaterial& t : tx.materials) if (t.name == name) return &t;
        return nullptr;
    };
    auto pick = [](const TxMaterial& t) {
        for (const char* k : { "AlbedoSampler", "DiffuseSampler", "BaseSampler", "GlassSampler",
                               "TileableSampler", "DecalSampler" }) {
            auto it = t.samplers.find(k);
            if (it != t.samplers.end() && isTexturePathValue(it->second)) return it->second;
        }
        return std::string();
    };
    auto isPaint = [](const TxMaterial& t) {
        std::string l = lowerAscii(t.technique + " " + t.name);
        return l.find("paint") != std::string::npos;
    };
    for (Mesh& me : m.meshes) {
        const TxMaterial* t = find(me.material);
        if (!t) continue;
        if (isPaint(*t)) {
            // the body colour is the material's, the texture only a mask
            if (t->hasMainColor) {
                memcpy(me.color, t->mainColor, sizeof(me.color));
                me.color[3] = 1;
                me.texture.clear();
                ++changed;
            }
            continue;
        }
        std::string tex = pick(*t);
        // the glass's picture is a mask, made into glass when it is decoded
        auto gs = t->samplers.find("GlassSampler");
        if (gs != t->samplers.end() && isTexturePathValue(gs->second) && tex == gs->second) tex = "#glass:" + tex;
        if (!tex.empty() && tex != me.texture) { me.texture = tex; ++changed; }
    }
    for (Material& mt : m.materials) {
        const TxMaterial* t = find(mt.name);
        if (!t) continue;
        mt.technique = t->technique;
        std::string l = lowerAscii(t->technique);
        if (l.find("glass") != std::string::npos) mt.alphaBlend = true;
        if (isPaint(*t) && t->hasMainColor) {
            mt.diffuse.clear();
            memcpy(mt.color, t->mainColor, sizeof(mt.color));
            mt.color[3] = 1;
            mt.hasColor = true;
        } else {
            std::string tex = pick(*t);
            auto gs = t->samplers.find("GlassSampler");
            if (gs != t->samplers.end() && isTexturePathValue(gs->second) && tex == gs->second) tex = "#glass:" + tex;
            if (!tex.empty()) mt.diffuse = tex;
        }
    }
    return changed;
}

// ================================================================ a car

std::vector<std::string> bdaeSiblingLods(const std::string& path, const AssetSource& src) {
    std::vector<std::string> out;
    if (!src.list || bdaeLodName(path) != "LOD0") return out;
    size_t slash = path.find_last_of("/\\");
    std::string dir = slash == std::string::npos ? std::string() : path.substr(0, slash);
    std::string stem = lowerAscii(stripExtension(baseName(path)));
    if (extensionOf(path) == "obj") {
        // Asphalt 4: Car.obj and its low-detail Car_l.obj
        for (const std::string& p : src.list(dir))
            if (extensionOf(p) == "obj" && lowerAscii(stripExtension(baseName(p))) == stem + "_l") out.push_back(p);
        return out;
    }
    for (const std::string& p : src.list(dir)) {
        if (extensionOf(p) != "bdae" || p == path) continue;
        std::string other = lowerAscii(stripExtension(baseName(p)));
        if (other.size() > stem.size() + 5 && other.compare(0, stem.size() + 4, stem + "_lod") == 0 &&
            isdigit((unsigned char)other[stem.size() + 4]))
            out.push_back(p);
    }
    std::sort(out.begin(), out.end());
    return out;
}

static void applySidecarTx(Model& m, const std::string& path, const AssetSource& src,
                           std::vector<std::string>* report) {
    std::string txPath = stripExtension(path) + ".tx";
    Bytes tx;
    if (!src.read || !src.read(txPath, tx)) {
        if (src.find) {
            std::string f = src.find(stripExtension(baseName(path)) + ".tx");
            if (f.empty() || !src.read(f, tx)) return;
            txPath = f;
        } else {
            return;
        }
    }
    TxFile t = parseTx(std::string(tx.begin(), tx.end()));
    if (!t.ok) {
        if (report) report->push_back(baseName(txPath) + " is not JSON G Tool can read");
        return;
    }
    int n = applyTx(m, t);
    if (report && n)
        report->push_back(std::to_string(n) + " part(s) take their textures / paint from " + baseName(txPath));
}

// ---- Asphalt Street Storm: a car put together ----
//
// A car's body (X_body_0.bdae) names its textures by the 3ds Max file
// they came from, which the game does not ship; the textures it does ship
// are listed in the car's .texmap. The wheels are files of their own
// (X_Wheel_[FL|F|]_Rim / Tire / Disk / Etrier), placed by the game at the
// body's bone_wheel_XX_position nodes; the tyre may be the common one.

static bool ssHas(const std::string& s, const char* k) { return s.find(k) != std::string::npos; }

static std::string ssCarName(const std::string& path) {
    // ".../RenaultClioRS_high.zip/RenaulClioRS_body_0.bdae" -> "RenaultClioRS"
    std::string dir = path.substr(0, path.size() - baseName(path).size());
    if (!dir.empty() && dir.back() == '/') dir.pop_back();
    std::string car = stripExtension(baseName(dir));
    for (const char* lv : { "_high", "_medium", "_low", "_vlow" }) {
        size_t n = strlen(lv);
        if (car.size() > n && lowerAscii(car.substr(car.size() - n)) == lv) { car.resize(car.size() - n); break; }
    }
    // loose folders: "Renault Clio R.S 16/high" -> the car's folder
    std::string lc = lowerAscii(car);
    if (lc == "high" || lc == "medium" || lc == "low" || lc == "vlow") {
        std::string up = dir.substr(0, dir.size() - baseName(dir).size());
        if (!up.empty() && up.back() == '/') up.pop_back();
        if (!up.empty()) car = baseName(up);
    }
    return car;
}

// what a texture is: by its name, and where the name does not say, by its
// pixels (a channel mask is mostly strong pure colours, a normal map
// mostly (128, 128, 255); the game names "X" beside "X_diff", a plain
// "Chrome" that is a mask ...)
enum { kSsNormal, kSsMask, kSsPlain, kSsDiff };

static int ssTextureKind(const std::string& path, const AssetSource& src) {
    std::string l = lowerAscii(stripExtension(baseName(path)));
    auto ends = [&](const char* suf) {
        size_t n = strlen(suf);
        return l.size() > n && l.compare(l.size() - n, n, suf) == 0;
    };
    if (ssHas(l, "bodypaint")) return kSsPlain;
    if (ssHas(l, "_nrm") || ssHas(l, "normal") || ssHas(l, "_nm") || ends("_n") || ends("_nor")) return kSsNormal;
    if (ssHas(l, "mask") || ssHas(l, "_mk") || ends("_m") || ends("_msk")) return kSsMask;
    if (ssHas(l, "diff") || ends("_d") || ends("_df")) return kSsDiff;
    static std::mutex lock;
    static std::map<std::string, int> known;
    {
        std::lock_guard<std::mutex> g(lock);
        auto it = known.find(path);
        if (it != known.end()) return it->second;
    }
    int kind = kSsPlain;
    Bytes raw;
    Image img;
    if (src.read && src.read(path, raw) && decodeTextureFile(raw.data(), raw.size(), img) && img.ok() && img.channels >= 3) {
        size_t n = 0, strong = 0, flat = 0;
        int sx = std::max(1, img.width / 64), sy = std::max(1, img.height / 64);
        for (int y = 0; y < img.height; y += sy)
            for (int x = 0; x < img.width; x += sx) {
                const uint8_t* q = img.pixels.data() + ((size_t)y * img.width + x) * img.channels;
                int hi = std::max(q[0], std::max(q[1], q[2])), lo = std::min(q[0], std::min(q[1], q[2]));
                ++n;
                if (hi - lo > 110 && hi > 120) ++strong;
                if (q[2] > 200 && std::abs(q[0] - 128) < 40 && std::abs(q[1] - 128) < 40) ++flat;
            }
        if (n && flat * 2 > n) kind = kSsNormal;
        else if (n && strong * 3 > n) kind = kSsMask;
    }
    std::lock_guard<std::mutex> g(lock);
    known[path] = kind;
    return kind;
}

static void ssTextures(Model& m, const std::string& path, const AssetSource& src, std::vector<std::string>* report) {
    if (!src.find) return;
    // the textures the model can use: the ones its car's .texmap lists (the
    // zip packs: Car_tex_high.zip), the ones in its own folder, and for a
    // folder without any (vlow) the car's other quality folders
    std::vector<std::string> have;      // full paths
    std::set<std::string> seen;
    auto add = [&](const std::string& f) {
        if (f.empty() || !isTexturePath(f)) return;
        std::string l = lowerAscii(stripExtension(baseName(f)));
        if (l.size() > 4 && l.compare(l.size() - 4, 4, "_low") == 0) return;      // a .qmap's second copy
        if (seen.insert(l).second) have.push_back(f);
    };
    std::string dir = path.substr(0, path.size() - baseName(path).size());
    if (!dir.empty() && dir.back() == '/') dir.pop_back();
    std::string car = ssCarName(path);
    std::vector<std::string> own = src.list ? src.list(dir) : std::vector<std::string>();
    std::string tm = src.find(car + ".texmap");
    for (const std::string& f : own)
        if (extensionOf(f) == "texmap") tm = f;
    Bytes raw;
    if (!tm.empty() && src.read && src.read(tm, raw)) {
        std::string tmDir = tm.substr(0, tm.size() - baseName(tm).size());
        std::string line;
        for (size_t i = 0; i <= raw.size(); ++i) {
            char c = i < raw.size() ? (char)raw[i] : '\n';
            if (c == '\n' || c == '\r') {
                size_t colon = line.find(':');
                if (colon != std::string::npos) line.resize(colon);
                if (!line.empty()) {
                    std::string f = src.find(tmDir + line);
                    if (f.empty()) f = src.find(line);
                    add(f);
                }
                line.clear();
            } else {
                line += c;
            }
        }
    }
    // the game's own formats before a picture someone exported beside them
    auto gameFormat = [](const std::string& f) { std::string e = extensionOf(f); return e == "tex" || e == "ktx" || e == "pvr"; };
    for (const std::string& f : own) if (gameFormat(f)) add(f);
    for (const std::string& f : own) if (!gameFormat(f)) add(f);
    // a city's textures in a pack of their own beside it (the Windows
    // version: NewYork_high.dat with an empty .texmap, NewYork_tex.dat)
    if (src.list) {
        size_t cut = dir.size() - baseName(dir).size();
        std::string up = dir.substr(0, cut), ext = extensionOf(baseName(dir));
        if (!ext.empty())
            for (const char* q : { "_tex.", "_tex_high.", "_tex_medium.", "_tex_low." })
                for (const std::string& f : src.list(up + car + q + ext))
                    if (gameFormat(f)) add(f);
    }
    // loose folders (Car/high, Car/medium, Car/low, Car/vlow): the textures
    // may be in another quality's folder than the model - the best first
    {
        std::string leaf = lowerAscii(baseName(dir));
        if ((leaf == "vlow" || leaf == "low" || leaf == "medium" || leaf == "high") && src.listDeep) {
            std::string up = dir.size() > leaf.size() + 1 ? dir.substr(0, dir.size() - leaf.size() - 1) : std::string();
            size_t skip = up.empty() ? 0 : up.size() + 1;
            std::vector<std::string> all = src.listDeep(up);
            for (const char* q : { "high", "medium", "low", "vlow" })
                for (int game = 1; game >= 0; --game)
                    for (const std::string& f : all) {
                        if ((int)gameFormat(f) != game) continue;
                        std::string d = f.substr(0, f.size() - baseName(f).size());
                        if (!d.empty() && d.back() == '/') d.pop_back();
                        if (d.size() >= skip && lowerAscii(d.substr(skip)) == q) add(f);
                    }
        }
    }
    auto findTex = [&](const std::string& t) { return t; };
    const std::string stemLow = lowerAscii(stripExtension(baseName(path)));
    // the model's name in words: of two textures as good, the one that
    // shares more of them (Common_Rim_02 takes rim_02_Mask, not rim_03)
    std::vector<std::string> words;
    {
        std::string w;
        for (char c : lowerAscii(stripExtension(baseName(path))) + "_") {
            if (c == '_') { if (!w.empty()) words.push_back(w); w.clear(); }
            else w += c;
        }
    }
    // the best of the textures for a part named by `keys`: a diffuse picture
    // (_D, _Diff), else a plain one, else a channel mask (shown by its
    // shading channel, R, in the part's colour). Normal maps never.
    enum { kNone = 0, kMask = kSsMask, kPlain = kSsPlain, kDiff = kSsDiff };
    auto pickTex = [&](std::initializer_list<const char*> keys, int& kind) -> std::string {
        std::string best;
        int bestScore = -1, bestKind = kNone;
        // a key as a whole word of the name first ("rim" is Rim_M, not
        // rimLogo_D), then anywhere in it
        for (int pass = 0; pass < 2 && best.empty(); ++pass)
        for (const char* k : keys) {
            for (const std::string& t : have) {
                std::string l = lowerAscii(stripExtension(baseName(t)));
                if (!ssHas(l, k) || ssHas(l, "decal") || ssHas(l, "refl") || ssHas(l, "anim")) continue;
                if (pass == 0 && !ssHas("_" + l + "_", ("_" + std::string(k) + "_").c_str())) continue;
                int tk = ssTextureKind(t, src);
                if (tk == kSsNormal) continue;
                int shared = 0;
                for (const std::string& w : words) if (ssHas(l, w.c_str())) ++shared;
                // the model's own texture (Caliper.bdae: Caliper_Mask) before any other
                int score = tk * 1000 + shared * 20 - (int)std::min<size_t>(l.size(), 19) +
                            (l.compare(0, stemLow.size(), stemLow) == 0 ? 5000 : 0);
                if (score <= bestScore) continue;
                best = t;
                bestScore = score;
                bestKind = tk;
            }
            if (bestKind == kDiff) break;      // the first key that has a picture
        }
        kind = bestKind;
        return best;
    };
    // a colour for the paint, the same for a car every time
    static const uint32_t kPaint[] = { 0xB4141E, 0x1E50B4, 0xE6AA00, 0x1E7840, 0xE65A00, 0x6E1EA0, 0x00A0B4, 0xB4A01E };
    uint32_t hash = 2166136261u;
    for (char c : car) hash = (hash ^ (uint8_t)c) * 16777619u;
    hash ^= hash >> 13;
    uint32_t paint = kPaint[hash % (sizeof(kPaint) / sizeof(kPaint[0]))];
    // the body's paint: a grey mask (or the plain body picture) under the colour
    std::string bodyTex;
    for (const char* k : { "bodypaint", "carpaint", "carbody", "body_mask", "bodymask", "body_m", "_body", "body" }) {
        for (const std::string& t : have) {
            std::string l = lowerAscii(stripExtension(baseName(t)));
            if (!ssHas(l, k) || ssHas(l, "nrm") || ssHas(l, "normal") || ssHas(l, "decal") || ssHas(l, "refl")) continue;
            bodyTex = t;
            break;
        }
        if (!bodyTex.empty()) break;
    }
    // a part's colour, for its mask's shading or when it has no picture
    auto partColour = [](const std::string& n) -> uint32_t {
        if (ssHas(n, "chrom") || ssHas(n, "mirror")) return 0xC8CACC;
        if (ssHas(n, "white")) return 0xE0E0E0;
        if (ssHas(n, "red")) return 0xA01414;
        if (ssHas(n, "black") || ssHas(n, "roof") || ssHas(n, "grid") || ssHas(n, "grill")) return 0x141414;
        if (ssHas(n, "tire") || ssHas(n, "tyre") || ssHas(n, "rubber")) return 0x141414;
        if (ssHas(n, "rim") || ssHas(n, "wheel")) return 0xB8BABE;
        if (ssHas(n, "disk") || ssHas(n, "disc") || ssHas(n, "brake")) return 0x606060;
        if (ssHas(n, "etrier") || ssHas(n, "caliper")) return 0xB01818;
        if (ssHas(n, "interior")) return 0x303030;
        if (ssHas(n, "emissive") || ssHas(n, "light")) return 0xD0D0D0;
        return 0x3A3A3C;     // plastics, details, under
    };
    int fixed = 0;
    for (Material& mt : m.materials) {
        std::string n = lowerAscii(mt.name);
        // the texture the file names: the 3ds Max name ("Carpaint.tga",
        // "BMW_M4_GTS_CarPaint_Diff.tga") is the shipped one's without the
        // car in front or with another ending (Porsche_918_Carpaint_Mk) -
        // the picture of that name before its mask, never its normal map
        std::string tex;
        int kind = kNone;
        if (!mt.diffuse.empty()) {
            auto base = [](std::string l) {
                for (const char* suf : { "_diff", "_mask", "_normal", "_nrm", "_mk", "_nm", "_d", "_m", "_n" }) {
                    size_t k = strlen(suf);
                    if (l.size() > k && l.compare(l.size() - k, k, suf) == 0) { l.resize(l.size() - k); break; }
                }
                return l;
            };
            std::string want = base(lowerAscii(stripExtension(baseName(mt.diffuse))));
            int bestKind = kNone;
            for (const std::string& t : have) {
                std::string lb = base(lowerAscii(stripExtension(baseName(t))));
                bool same = lb == want || (lb.size() > want.size() + 1 && want.size() >= 3 &&
                                           lb.compare(lb.size() - want.size() - 1, want.size() + 1, "_" + want) == 0);
                if (!same) continue;
                int tk = ssTextureKind(t, src);
                if (tk == kSsNormal || tk <= bestKind) continue;
                bestKind = tk;
                tex = t;
            }
            if (bestKind == kSsMask) kind = kMask;      // a mask alone: a picture of the same part if there is one
        }
        std::string named = tex;
        if (kind == kMask) tex.clear();
        if (ssHas(n, "glass")) { mt.alphaBlend = true; mt.diffuse.clear(); continue; }
        if (ssHas(n, "carbody") || n == "body" || ssHas(n, "paint")) {
            if (!bodyTex.empty()) tex = tintTextureRef(bodyTex, paint);
        } else if (tex.empty()) {
            std::string t;
            if (ssHas(n, "logo") || ssHas(n, "badge") || ssHas(n, "emblem")) t = pickTex({ "logo", "badge", "emblem" }, kind);
            else if (ssHas(n, "interior")) t = pickTex({ "interior", "int" }, kind);
            else if (ssHas(n, "spoiler") || ssHas(n, "eleron") || ssHas(n, "aileron")) t = pickTex({ "spoiler" }, kind);
            else if (ssHas(n, "grill") || ssHas(n, "grid")) t = pickTex({ "grill", "grid" }, kind);
            else if (ssHas(n, "emissive") || ssHas(n, "light") || ssHas(n, "bulb") || ssHas(n, "lamp"))
                t = pickTex({ "emissive", "headlight", "lights", "light", "lamp" }, kind);
            else if (ssHas(n, "etrier") || ssHas(n, "caliper") || ssHas(n, "capilar")) t = pickTex({ "etrier", "caliper" }, kind);
            else if (ssHas(n, "disk") || ssHas(n, "disc") || ssHas(n, "brake")) t = pickTex({ "breakdisk", "disk", "disc" }, kind);
            else if (ssHas(n, "tire") || ssHas(n, "tyre")) t = pickTex({ "tire", "tyre" }, kind);
            else if (ssHas(n, "pilot") || ssHas(n, "driver")) t = pickTex({ "pilot" }, kind);
            else if (ssHas(n, "plastic") || ssHas(n, "plastik")) t = pickTex({ "plastic", "plastik", "others" }, kind);
            else if (ssHas(n, "rim") || ssHas(n, "wheel")) t = pickTex({ "rim", "wheel" }, kind);
            // Nonrm_Black / Nonrm_Chrome (the GT3 RS's trims): their own
            // NoNrm_Mask in the part's colour, before the details' picture
            else if ((ssHas(n, "nonrm") || ssHas(n, "no_nrm")) && !(t = pickTex({ "nonrm", "no_nrm" }, kind)).empty()) {}
            else if (ssHas(n, "chrom") || ssHas(n, "mirror")) t = pickTex({ "chrome", "nonrm", "no_nrm", "details" }, kind);
            else if (ssHas(n, "licen") || ssHas(n, "plate") || ssHas(n, "backid") || ssHas(n, "number"))
                t = src.find("car_license_plates_new.tga");
            else if (ssHas(n, "nrmdetail")) t = pickTex({ "nrmdetails", "details" }, kind);
            else if (ssHas(n, "nonrm") || ssHas(n, "no_nrm") || ssHas(n, "detail") || ssHas(n, "black") ||
                     ssHas(n, "white") || ssHas(n, "other") || ssHas(n, "under") || ssHas(n, "exhaust"))
                t = pickTex({ "nonrm", "no_nrm", "details", "detail", "others" }, kind);
            // a model of one thing (the pilot, a prop): the texture named like it
            if (t.empty() && named.empty() && m.materials.size() <= 2)
                for (const std::string& w : words) {
                    if (w.size() < 4 || w == "common" || w == "wheel" || w == "body" || w == "refl" || w == "generic") continue;
                    // not a word of the car's name, which every texture has
                    size_t with = 0;
                    for (const std::string& x : have)
                        if (ssHas(lowerAscii(baseName(x)), w.c_str())) ++with;
                    if (with * 2 > have.size()) continue;
                    t = pickTex({ w.c_str() }, kind);
                    if (!t.empty()) break;
                }
            // the mask the file names stays, unless a picture was found
            if (t.empty() || (kind == kMask && !named.empty())) { t = named; kind = named.empty() ? kNone : kMask; }
            if (!t.empty()) tex = kind == kMask ? maskTextureRef(t, partColour(n)) : t;
        }
        if (tex != mt.diffuse) ++fixed;
        mt.diffuse = tex;
        // its normal map: the picture's name with _NRM for _Diff / _Mask
        if (!tex.empty() && mt.normal.empty()) {
            std::string stem = lowerAscii(stripExtension(baseName(textureRefPath(tex))));
            for (const char* suf : { "_diff", "_mask", "_d", "_m" })
                if (stem.size() > strlen(suf) && stem.compare(stem.size() - strlen(suf), strlen(suf), suf) == 0) {
                    stem.resize(stem.size() - strlen(suf));
                    break;
                }
            for (const std::string& t : have) {
                std::string l = lowerAscii(stripExtension(baseName(t)));
                if (l == stem + "_nrm" || l == stem + "_normal" || l == stem + "_normals" || l == stem + "_n" || l == stem + "_nm") {
                    mt.normal = findTex(t);
                    break;
                }
            }
        }
    }
    for (Mesh& me : m.meshes)
        for (const Material& mt : m.materials)
            if (mt.name == me.material) {
                if (!mt.diffuse.empty()) me.texture = mt.diffuse;
                if (mt.alphaBlend && mt.diffuse.empty()) {
                    me.color[0] = 0.10f; me.color[1] = 0.12f; me.color[2] = 0.14f; me.color[3] = 0.55f;
                }
                if (!mt.diffuse.empty() || mt.alphaBlend) continue;
                // no picture: a colour by what the part is
                uint32_t c = partColour(lowerAscii(mt.name));
                me.color[0] = ((c >> 16) & 255) / 255.0f;
                me.color[1] = ((c >> 8) & 255) / 255.0f;
                me.color[2] = (c & 255) / 255.0f;
                me.texture.clear();
            }
    if (report && fixed)
        report->push_back(std::to_string(fixed) + " material(s) given their textures, of " + std::to_string(have.size()) +
                          " the model's folder / .texmap has");
}

static void ssWheels(Model& m, const std::string& path, const AssetSource& src, std::vector<std::string>* report) {
    if (!src.list || !src.read) return;
    std::string dir = path.substr(0, path.size() - baseName(path).size());
    if (!dir.empty() && dir.back() == '/') dir.pop_back();
    // the wheel files beside the body: corner ("fl"), axle ("f") or every wheel ("")
    struct WheelFile { std::string path, slot, kind; };
    std::vector<WheelFile> files;
    for (const std::string& f : src.list(dir)) {
        std::string l = lowerAscii(stripExtension(baseName(f)));
        if (extensionOf(f) != "bdae" || ssHas(l, "refl")) continue;
        // the name's words: ..._Wheel_BL_Rim_0, ..._rim_B_0, ..._Caliper_F_0, ..._Tire_0
        std::vector<std::string> words;
        {
            std::string w;
            for (char c : l + "_") {
                if (c == '_') { if (!w.empty()) words.push_back(w); w.clear(); }
                else w += c;
            }
        }
        std::string kind, slot;
        for (size_t i = 1; i < words.size(); ++i) {
            for (const char* k : { "rim", "tire", "tyre", "disk", "breakdisk", "etrier", "caliper", "eleron", "spoiler", "aileron" })
                if (words[i] == k) kind = k;
            if (kind.empty()) continue;
            auto isSlot = [](const std::string& w) { return w == "fl" || w == "fr" || w == "bl" || w == "br" || w == "f" || w == "b"; };
            if (i + 1 < words.size() && isSlot(words[i + 1])) slot = words[i + 1];
            else if (isSlot(words[i - 1])) slot = words[i - 1];
            break;
        }
        if (kind == "breakdisk") kind = "disk";
        if (kind == "caliper") kind = "etrier";
        if (kind == "tyre") kind = "tire";
        if (kind.empty()) continue;
        files.push_back({ f, slot, kind });
    }
    if (files.empty()) return;
    bool tire = false;
    for (const WheelFile& f : files) if (f.kind == "tire" || f.kind == "tyre") tire = true;
    if (!tire && src.find) {
        std::string common = src.find("Common_Tire.bdae");
        if (!common.empty()) files.push_back({ common, "", "tire" });
    }
    std::map<std::string, Model> cache;
    int placed = 0;
    // R: the Z-up -> Y-up turn every Street Storm model gets on loading
    const float R[3][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } };
    std::vector<Hardpoint> points = m.points;
    for (const Hardpoint& h : points) {
        std::string l = lowerAscii(h.name);
        // (bone_wheel_BL_position_PIVOT: the same place, turned - a second wheel)
        if (!ssHas(l, "bone_wheel_") || !ssHas(l, "_position") || ssHas(l, "pivot")) continue;
        std::string corner = l.substr(11, 2);
        std::set<std::string> kinds;
        for (const WheelFile& f : files)
            if (f.kind != "eleron" && f.kind != "spoiler" && f.kind != "aileron") kinds.insert(f.kind);
        for (const std::string& kind : kinds) {
            const WheelFile* best = nullptr;
            int bestRank = -1;
            for (const WheelFile& f : files) {
                if (f.kind != kind) continue;
                // this corner's, this axle's, every wheel's - or another
                // corner's (a car may ship one wheel for all four)
                int rank = f.slot == corner ? 3 : f.slot == corner.substr(0, 1) ? 2 : f.slot.empty() ? 1 : 0;
                if (rank > bestRank) { bestRank = rank; best = &f; }
            }
            if (!best || bestRank < 0) continue;
            auto it = cache.find(best->path);
            if (it == cache.end()) {
                Bytes raw;
                Model w;
                if (src.read(best->path, raw)) w = loadBdae(raw.data(), raw.size(), "LOD0");
                if (w.valid) ssTextures(w, best->path, src, nullptr);
                it = cache.emplace(best->path, std::move(w)).first;
            }
            if (!it->second.valid) continue;
            Model piece = it->second;
            // M = B * R^T: the node's turn in the tool's axes, undoing the
            // turn the wheel file already had
            float B[3][3], T[3][3] = {};
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) B[r][c] = h.basis[r * 3 + c];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c)
                for (int k = 0; k < 3; ++k) T[r][c] += B[r][k] * R[c][k];
            float M[16] = { T[0][0], T[1][0], T[2][0], 0, T[0][1], T[1][1], T[2][1], 0,
                            T[0][2], T[1][2], T[2][2], 0, h.pos[0], h.pos[1], h.pos[2], 1 };
            transformModel(piece, M);
            // a wheel file has its own detail levels: its first only (they
            // were all shown at once, every rim twice)
            std::string firstLod;
            for (const Mesh& me : piece.meshes) if (me.lod != "HELPERS" && (firstLod.empty() || me.lod < firstLod)) firstLod = me.lod;
            for (Mesh& me : piece.meshes) {
                if (me.lod != "HELPERS" && me.lod != firstLod) continue;
                me.part = "wheel_" + corner + "_" + kind;
                me.skin.reset();
                me.node = nodeNamed(m, h.name);
                me.name = me.part + "_" + me.material;
                if (me.lod != "HELPERS") me.lod = "LOD0";
                m.meshes.push_back(std::move(me));
            }
            for (const Material& mt : piece.materials) {
                bool dup = false;
                for (const Material& x : m.materials) if (x.name == mt.name) dup = true;
                if (!dup) m.materials.push_back(mt);
            }
            ++placed;
        }
    }
    // the spoiler (Porsche's eleron) is a file of its own too, at the body's
    // "spoiler" node
    for (const WheelFile& f : files) {
        if (f.kind != "eleron" && f.kind != "spoiler" && f.kind != "aileron") continue;
        Bytes raw;
        Model w;
        if (src.read(f.path, raw)) w = loadBdae(raw.data(), raw.size(), "LOD0");
        if (!w.valid) continue;
        ssTextures(w, f.path, src, nullptr);
        // made about its own pivot (the Carrera S's eleron): to the body's
        // eleron / spoiler node, turned like the wheels; one already in the
        // car's place stays
        for (const Hardpoint& h : points) {
            std::string l = lowerAscii(h.name);
            if (l != "eleron" && l != "spoiler" && l != "aileron" && l != "eleron_dummy" && l != "spoiler_dummy") continue;
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            for (const Mesh& me : w.meshes)
                for (size_t i = 0; i + 2 < me.positions.size(); i += 3)
                    for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], me.positions[i + k]); hi[k] = std::max(hi[k], me.positions[i + k]); }
            float dc = 0, dn = 0;
            for (int k = 0; k < 3; ++k) {
                float c = (lo[k] + hi[k]) / 2;
                dc += (c - h.pos[k]) * (c - h.pos[k]);
                dn += c * c;
            }
            if (dn >= dc) break;            // nearer the node than the origin: in place
            float B[3][3], T[3][3] = {};
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) B[r][c] = h.basis[r * 3 + c];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c)
                for (int k = 0; k < 3; ++k) T[r][c] += B[r][k] * R[c][k];
            float M[16] = { T[0][0], T[1][0], T[2][0], 0, T[0][1], T[1][1], T[2][1], 0,
                            T[0][2], T[1][2], T[2][2], 0, h.pos[0], h.pos[1], h.pos[2], 1 };
            transformModel(w, M);
            break;
        }
        std::string firstLod;
        for (const Mesh& me : w.meshes) if (me.lod != "HELPERS" && (firstLod.empty() || me.lod < firstLod)) firstLod = me.lod;
        for (Mesh& me : w.meshes) {
            if (me.lod != "HELPERS" && me.lod != firstLod) continue;
            me.part = "spoiler";
            me.skin.reset();
            me.node = -1;
            me.name = "spoiler_" + me.material;
            if (me.lod != "HELPERS") me.lod = "LOD0";
            m.meshes.push_back(std::move(me));
        }
        for (const Material& mt : w.materials) m.materials.push_back(mt);
        ++placed;
        break;
    }
    if (report && placed) report->push_back(std::to_string(placed) + " wheel / spoiler part(s) placed at the body's nodes");
}

static Model loadGameModelRaw(const std::string& path, const Bytes& data, const AssetSource& src, bool allLods,
                              std::vector<std::string>* report, BdaeInfo* info) {
    if (isGtrModelPath(path)) return loadGtrModel(path, data, src, report);
    if (isAoModelPath(path)) {
        // (a scenery part's colours are how its level mixes the pictures, and
        // an exporter would tint the model with them)
        Model m = loadPig(path, data, src, report);
        for (Mesh& me : m.meshes) { me.colors.clear(); me.slots.clear(); me.uvFirst = 0; }
        return m;
    }
    if (isClaraLevelPath(path)) return loadClaraLevel(path, data, src, report);
    if (isUgtModelPath(path)) return loadUgtModel(path, data, src, report);
    if (isCtrModelPath(path)) return loadCgfx(path, data, src, report);
    if (isJetModelPath(path)) return loadJetModel(path, data, src, report);
    if (isJetTrackPath(path)) return loadJetTrack(path, src, report);
    if (isJetCollisionPath(path)) return loadJetCollision(path, data, report);
    if (isA4ModelPath(path)) {
        Model m = loadA4Model(path, data, src, report);
        if (!m.valid || !allLods) return m;
        for (const std::string& other : bdaeSiblingLods(path, src)) {
            Bytes raw;
            if (!src.read || !src.read(other, raw)) continue;
            Model low = loadA4Model(other, raw, src, nullptr);
            if (!low.valid) continue;
            size_t added = low.meshes.size();
            for (Mesh& me : low.meshes) m.meshes.push_back(std::move(me));
            for (const Material& mt : low.materials) m.materials.push_back(mt);
            if (report) report->push_back("+ " + bdaeLodName(other) + " from " + baseName(other) + " (" +
                                          std::to_string(added) + " part(s))");
        }
        return m;
    }
    BdaeInfo localInfo;
    if (!info) info = &localInfo;
    Model m = loadBdae(data.data(), data.size(), bdaeLodName(path), info);
    if (!m.valid) return m;
    if (info->compression.find("Street Storm") != std::string::npos) {
        ssTextures(m, path, src, report);
        // a reflection model (X_refl) is stored mirrored under the ground,
        // where the game draws it: shown the right way up
        if (lowerAscii(baseName(path)).find("refl") != std::string::npos) {
            double sum = 0;
            size_t n = 0;
            for (const Mesh& me : m.meshes)
                for (size_t i = 1; i < me.positions.size(); i += 3) { sum += me.positions[i]; ++n; }
            float lo = 0;
            for (const Mesh& me : m.meshes)
                for (size_t i = 1; i < me.positions.size(); i += 3) lo = std::min(lo, me.positions[i]);
            if (n && sum / n < -0.05 && lo < -0.5) {
                for (Mesh& me : m.meshes) {
                    for (size_t i = 1; i < me.positions.size(); i += 3) me.positions[i] = -me.positions[i];
                    for (size_t i = 1; i < me.normals.size(); i += 3) me.normals[i] = -me.normals[i];
                    for (size_t i = 0; i + 2 < me.indices.size(); i += 3) std::swap(me.indices[i + 1], me.indices[i + 2]);
                }
                m.nodes.clear();
                for (Mesh& me : m.meshes) { me.node = -1; me.skin.reset(); }
                if (report) report->push_back("a reflection model: stored mirrored under the ground, shown the right way up");
            }
        }
        bool body = false;     // a body: it has the wheel nodes
        for (const Hardpoint& h : m.points)
            if (lowerAscii(h.name).find("bone_wheel_") != std::string::npos) body = true;
        if (body) ssWheels(m, path, src, report);
        return m;
    }
    applySidecarTx(m, path, src, report);
    if (!allLods) return m;
    for (const std::string& other : bdaeSiblingLods(path, src)) {
        Bytes raw;
        if (!src.read || !src.read(other, raw)) continue;
        Model lodModel = loadBdae(raw.data(), raw.size(), bdaeLodName(other));
        if (!lodModel.valid) {
            if (report) report->push_back(baseName(other) + " did not load");
            continue;
        }
        applySidecarTx(lodModel, other, src, report);
        size_t added = 0;
        for (Mesh& me : lodModel.meshes) {
            // the helpers of the extra levels would only double the main ones
            if (me.lod == "HELPERS") continue;
            // (its node by name in the main model's tree)
            if (me.node >= 0 && me.node < (int)lodModel.nodes.size()) {
                const std::string& want = lodModel.nodes[me.node].name;
                me.node = nodeNamed(m, want);
                if (me.skin) {
                    auto sk = std::make_shared<Skin>(*me.skin);
                    for (int& z : sk->nodes) z = z < 0 ? -1 : nodeNamed(m, lodModel.nodes[z].name);
                    me.skin = sk;
                }
            }
            m.meshes.push_back(std::move(me));
            ++added;
        }
        for (const Material& mt : lodModel.materials) {
            bool have = false;
            for (const Material& x : m.materials) if (x.name == mt.name) have = true;
            if (!have) m.materials.push_back(mt);
        }
        if (report) report->push_back("+ " + bdaeLodName(other) + " from " + baseName(other) + " (" +
                                      std::to_string(added) + " part(s))");
    }
    return m;
}

// ---------------------------------------------------------------- paint choice

static int64_t g_paintOverride = -1;
void setPaintOverride(int64_t rgb) { g_paintOverride = rgb < 0 ? -1 : (rgb & 0xFFFFFF); }
int64_t paintOverride() { return g_paintOverride; }

// Every paint reference in the model ("#paint:" and "#tint:", the body
// colour) takes the colour given; the parts' own colours stay.
int repaintModel(Model& m, uint32_t rgb) {
    char hex[8];
    snprintf(hex, sizeof(hex), "%06X", (unsigned)(rgb & 0xFFFFFF));
    int n = 0;
    auto fix = [&](std::string& t) {
        size_t at = 0;
        if (t.compare(0, 7, "#paint:") == 0) at = 7;
        else if (t.compare(0, 7, "#tint::") == 0) at = 7;
        else if (t.compare(0, 7, "#maskb:") == 0 || t.compare(0, 7, "#farpt:") == 0 || t.compare(0, 7, "#cmask:") == 0 ||
                 t.compare(0, 7, "#occmk:") == 0 || t.compare(0, 7, "#occmg:") == 0) at = 7;
        else return;
        if (t.size() < at + 7 || t[at + 6] != ':') return;
        t.replace(at, 6, hex);
        ++n;
    };
    for (Mesh& me : m.meshes) {
        fix(me.texture);
        // Asphalt 9's paint has no texture here, only its colour
        if (me.texture.empty() && lowerAscii(me.material).compare(0, 8, "carpaint") == 0) {
            me.color[0] = ((rgb >> 16) & 255) / 255.0f;
            me.color[1] = ((rgb >> 8) & 255) / 255.0f;
            me.color[2] = (rgb & 255) / 255.0f;
            ++n;
        }
    }
    for (Material& mt : m.materials) fix(mt.diffuse);
    return n;
}

// Asphalt 6's cars: the rear lamps' picture has red and blue the other way
// round (11, 14, 148 where a red lamp is 148, 14, 11). Put right where a small
// part of a car's surface, below its roof, is pure blue. A car painted blue
// has far more of it, and a police car's beacon is on the roof: both stay.
static void redLamps(const std::string& path, Model& m, const AssetSource& src, std::vector<std::string>* report) {
    const std::string leaf = lowerAscii(baseName(path));
    for (const char* k : { "police", "cop_", "sheriff", "ambulance" }) if (leaf.find(k) != std::string::npos) return;
    bool wheels = false;
    float lo = 1e30f, hi = -1e30f;
    for (const Mesh& me : m.meshes) {
        const std::string l = lowerAscii(me.part);
        if (l.find("wheel") != std::string::npos || l.find("rim") == 0) { wheels = true; continue; }
        if (me.lod != "LOD0") continue;
        for (size_t i = 1; i < me.positions.size(); i += 3) { lo = std::min(lo, me.positions[i]); hi = std::max(hi, me.positions[i]); }
    }
    if (!wheels || hi <= lo || !src.read) return;
    std::map<std::string, Image> pics;
    struct Sum { double blue = 0, high = 0; };
    std::map<std::string, Sum> sum;
    double all = 0;
    for (const Mesh& me : m.meshes) {
        const std::string l = lowerAscii(me.part);
        if (me.lod != "LOD0" || me.texture.empty() || me.texture[0] == '#' || me.uvs.size() * 3 != me.positions.size() * 2) continue;
        if (l.find("wheel") != std::string::npos || l.find("rim") == 0) continue;
        auto it = pics.find(me.texture);
        if (it == pics.end()) {
            Image im;
            Bytes raw;
            std::string at = src.find ? src.find(me.texture) : me.texture;
            if (at.empty()) at = me.texture;
            if (src.read(at, raw) && decodeTextureFile(raw.data(), raw.size(), im)) im = toRgba(im);
            it = pics.emplace(me.texture, std::move(im)).first;
        }
        const Image& im = it->second;
        if (!im.ok()) continue;
        for (size_t t = 0; t + 2 < me.indices.size(); t += 3) {
            const uint32_t* ix = &me.indices[t];
            const float *a = &me.positions[ix[0] * 3], *b = &me.positions[ix[1] * 3], *c = &me.positions[ix[2] * 3];
            float e[3], f[3];
            for (int k = 0; k < 3; ++k) { e[k] = b[k] - a[k]; f[k] = c[k] - a[k]; }
            float x = e[1] * f[2] - e[2] * f[1], y = e[2] * f[0] - e[0] * f[2], z = e[0] * f[1] - e[1] * f[0];
            const double area = 0.5 * std::sqrt(x * x + y * y + z * z);
            if (!std::isfinite(area)) continue;
            all += area;
            int n = 0, blue = 0;
            for (int i = 1; i < 8; ++i)
                for (int j = 1; i + j < 9; ++j, ++n) {
                    float w1 = i / 9.0f, w2 = j / 9.0f, w0 = 1 - w1 - w2;
                    float u = me.uvs[ix[0] * 2] * w0 + me.uvs[ix[1] * 2] * w1 + me.uvs[ix[2] * 2] * w2;
                    float v = me.uvs[ix[0] * 2 + 1] * w0 + me.uvs[ix[1] * 2 + 1] * w1 + me.uvs[ix[2] * 2 + 1] * w2;
                    if (!std::isfinite(u) || !std::isfinite(v)) continue;
                    int px = std::min(im.width - 1, (int)((u - std::floor(u)) * im.width)), py = std::min(im.height - 1, (int)((v - std::floor(v)) * im.height));
                    blue += isLampBlue(&im.pixels[((size_t)py * im.width + px) * 4]);
                }
            if (!n || !blue) continue;
            Sum& s = sum[me.texture];
            s.blue += area * blue / n;
            if ((a[1] + b[1] + c[1]) / 3 > lo + (hi - lo) * 0.85f) s.high += area * blue / n;
        }
    }
    double blue = 0, high = 0;
    for (const auto& s : sum) { blue += s.second.blue; high += s.second.high; }
    if (all <= 0 || blue < all * 0.0005 || blue > all * 0.08 || high > blue * 0.15) return;
    for (Mesh& me : m.meshes)
        if (sum.count(me.texture)) me.texture = "#lamps:000000:" + me.texture;
    if (report) report->push_back("the lamps are blue in the game's picture (red and blue swapped): shown red");
}

Model loadGameModel(const std::string& path, const Bytes& data, const AssetSource& src, bool allLods,
                    std::vector<std::string>* report, BdaeInfo* info) {
    BdaeInfo own;
    if (!info) info = &own;
    Model m = loadGameModelRaw(path, data, src, allLods, report, info);
    if (m.valid && info->compression.find("Asphalt 6 BRES") != std::string::npos) redLamps(path, m, src, report);
    // a whole track by its size and its many parts: Asphalt 4's .bg, Urban
    // GT 2's tracks (metres), Asphalt 6 / 7's and GT Racing 2's .bdae
    if (m.valid && !m.scene && !isAoModelPath(path) && !isJetModelPath(path) && !isJetCollisionPath(path) && m.meshes.size() >= 8) {
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        size_t tris = 0;
        for (const Mesh& me : m.meshes) {
            tris += me.indices.size() / 3;
            for (size_t i = 0; i + 2 < me.positions.size(); i += 3)
                for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], me.positions[i + k]); hi[k] = std::max(hi[k], me.positions[i + k]); }
        }
        float wide = std::max(hi[0] - lo[0], hi[2] - lo[2]);
        if (tris > 2000 && wide > 1000) {
            m.scene = true;
            if (wide > 60000) m.unit = 100;
        }
    }
    if (m.valid) {
        int n = applyPicturePicks(path, m);
        if (report && n) report->push_back("pictures chosen by hand on " + std::to_string(n) + " part(s)");
    }
    if (m.valid && g_paintOverride >= 0) {
        int n = repaintModel(m, (uint32_t)g_paintOverride);
        if (report && n) report->push_back("paint colour set on " + std::to_string(n) + " reference(s)");
    }
    return m;
}

} // namespace gt
