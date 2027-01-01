// gt_ctr.cpp - Nintendo 3DS (Asphalt 3D): the game image and the console's
// own model and picture files
//
//   .3ds / .cci   "NCSD" at 0x100: up to 8 partitions, offset and size in
//                 units of 0x200 bytes at 0x120
//   .cia          header (0x2020), then certificates, ticket, title data and
//                 contents, each on a 64-byte boundary
//   .cxi / .app   one partition: "NCCH" at 0x100; the RomFS' place at 0x1B0
//   RomFS         "IVFC", its third level at 0x1000: folder and file records,
//                 the names UTF-16
//   .cgfx .bcres .bcmdl .bctex ...   "CGFX": models, skeletons, textures
//   .ctpk         "CTPK": textures
//   pictures      8 x 8 tiles in Z order, or ETC1 / ETC1A4
//
// An image copied straight from a cartridge is encrypted. That is told from
// its files not starting as they must, and said; G Tool does not decrypt.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace gt {
namespace {

struct Buf {
    const uint8_t* d = nullptr;
    size_t n = 0;
    bool ok(size_t o, size_t l) const { return o <= n && l <= n - o; }
    uint16_t u16(size_t o) const { return ok(o, 2) ? (uint16_t)(d[o] | (d[o + 1] << 8)) : 0; }
    uint32_t u32(size_t o) const { return ok(o, 4) ? (uint32_t)u16(o) | ((uint32_t)u16(o + 2) << 16) : 0; }
    float f32(size_t o) const { uint32_t v = u32(o); float f; memcpy(&f, &v, 4); return std::isfinite(f) ? f : 0; }
    bool is(size_t o, const char* m) const { return ok(o, 4) && memcmp(d + o, m, 4) == 0; }
    // CGFX pointers count from themselves; 0 is none
    size_t ptr(size_t o) const { int32_t v = (int32_t)u32(o); return v && (int64_t)o + v > 0 && ok(o + v, 1) ? o + v : 0; }
    std::string str(size_t o) const {
        std::string s;
        while (o && o < n && d[o] && s.size() < 256) s += (char)d[o++];
        return s;
    }
};

std::string utf8(const uint8_t* p, size_t bytes) {
    std::string s;
    for (size_t i = 0; i + 1 < bytes; i += 2) {
        unsigned c = p[i] | (p[i + 1] << 8);
        if (c == '/' || c == '\\' || c == ':' || c < 32) c = '_';
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }
        else { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
    }
    return s;
}

const int kBits[14] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 };
const char* const kFormat[14] = { "RGBA8", "RGB8", "RGBA5551", "RGB565", "RGBA4", "LA8", "HILO8", "L8", "A8", "LA4", "L4", "A4", "ETC1", "ETC1A4" };

struct TexAt { std::string name; int w = 0, h = 0, format = 0; size_t at = 0, len = 0; };

// the objects of one of a CGFX's dictionaries: name, place
std::vector<std::pair<std::string, size_t>> dictAt(const Buf& b, size_t countAt) {
    std::vector<std::pair<std::string, size_t>> out;
    const uint32_t c = b.u32(countAt);
    const size_t D = b.ptr(countAt + 4);
    if (!c || c > 65536 || !D || !b.is(D, "DICT")) return out;
    for (uint32_t k = 0; k < c; ++k) {
        const size_t e = D + 0x1c + 16 * (size_t)k;
        if (!b.ok(e, 16)) break;
        const size_t o = b.ptr(e + 12);
        if (o) out.push_back({ b.str(b.ptr(e + 8)), o });
    }
    return out;
}

// (data ranges may lie past what was read: `size` is the whole file's)
std::vector<TexAt> cgfxTextures(const Buf& b, size_t size) {
    std::vector<TexAt> out;
    if (!b.is(0, "CGFX") || !b.is(0x14, "DATA")) return out;
    for (const auto& e : dictAt(b, 0x1c + 8)) {
        const size_t o = e.second;
        if (!b.is(o + 4, "TXOB") || b.u32(o) != 0x20000011) continue;
        const size_t im = b.ptr(o + 0x38);
        if (!im) continue;
        TexAt t;
        t.name = e.first;
        t.h = (int)b.u32(o + 0x18); t.w = (int)b.u32(o + 0x1c);
        t.format = (int)b.u32(o + 0x34);
        t.len = b.u32(im + 8);
        t.at = im + 12 + b.u32(im + 12);
        if (t.at < size && t.len <= size - t.at) out.push_back(t);
    }
    return out;
}
std::vector<TexAt> ctpkTextures(const Buf& b, size_t size) {
    std::vector<TexAt> out;
    if (!b.is(0, "CTPK")) return out;
    const uint32_t c = b.u16(6), base = b.u32(8);
    for (uint32_t i = 0; i < c; ++i) {
        const size_t e = 0x20 + 0x20 * (size_t)i;
        if (!b.ok(e, 0x20)) break;
        TexAt t;
        t.name = stripExtension(baseName(b.str(b.u32(e))));
        t.len = b.u32(e + 4); t.at = (size_t)base + b.u32(e + 8);
        t.format = (int)b.u32(e + 12); t.w = b.u16(e + 16); t.h = b.u16(e + 18);
        if (t.at < size && t.len <= size - t.at) out.push_back(t);
    }
    return out;
}
std::vector<TexAt> texturesIn(const Buf& b, size_t size) {
    std::vector<TexAt> v = b.is(0, "CTPK") ? ctpkTextures(b, size) : cgfxTextures(b, size), out;
    std::set<std::string> seen;
    for (TexAt& t : v) {
        if (t.w < 8 || t.h < 8 || t.w > 1024 || t.h > 1024 || t.format < 0 || t.format > 13 || ((size_t)t.w * t.h * kBits[t.format] + 7) / 8 > t.len) continue;
        for (char& c : t.name) if (c == '/' || c == '\\') c = '_';
        if (t.name.empty()) t.name = "texture";
        std::string base = t.name;
        for (int k = 2; !seen.insert(t.name).second; ++k) t.name = base + "_" + std::to_string(k);
        out.push_back(t);
    }
    return out;
}

struct Xf { float m[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } }; };
Xf xfAt(const Buf& b, size_t o) { Xf x; for (int i = 0; i < 12; ++i) x.m[i / 4][i % 4] = b.f32(o + 4 * i); return x; }
void apply(const Xf& x, const float* p, bool point, float* out) {
    for (int r = 0; r < 3; ++r) out[r] = x.m[r][0] * p[0] + x.m[r][1] * p[1] + x.m[r][2] * p[2] + (point ? x.m[r][3] : 0);
}

struct Attr { int fmt = 0, n = 0, stride = 0; float scale = 1; size_t at = 0, end = 0; bool fixed = false; float f[4] = { 0, 0, 0, 1 }; };
size_t unitOf(int f) { return f == 0x1400 || f == 0x1401 ? 1 : f == 0x1402 || f == 0x1403 ? 2 : 4; }
bool fetch(const Buf& b, const Attr& a, uint32_t i, float* out) {
    if (a.fixed) { memcpy(out, a.f, 16); return true; }
    const size_t u = unitOf(a.fmt), o = a.at + (size_t)i * a.stride;
    if (o + u * a.n > a.end || !b.ok(o, u * a.n)) return false;
    for (int k = 0; k < a.n && k < 4; ++k) {
        float v = 0;
        switch (a.fmt) {
        case 0x1400: v = (int8_t)b.d[o + k]; break;
        case 0x1401: v = b.d[o + k]; break;
        case 0x1402: v = (int16_t)b.u16(o + 2 * k); break;
        case 0x1403: v = b.u16(o + 2 * k); break;
        default: v = b.f32(o + 4 * k);
        }
        out[k] = v * a.scale;
    }
    return true;
}

// the first texture a material names
std::string textureNameOf(const Buf& b, size_t M) {
    for (size_t o = M + 0x18; o < M + 0x500; o += 4) {
        const size_t p = b.ptr(o);
        if (!p || b.u32(p) != 0x80000000) continue;
        for (size_t k = 4; k <= 0x10; k += 4) {
            const size_t q = b.ptr(p + k);
            if (!q || !b.is(q + 4, "TXOB")) continue;
            if (b.u32(q) == 0x20000004) return b.str(b.ptr(q + 0x18));
            return b.str(b.ptr(q + 0xc));
        }
    }
    return std::string();
}

}  // namespace

// a 3DS texture entry as handed out: "CTRT", u16 w, h, u32 format, its bytes
bool decodeCtrTexture(const uint8_t* d, size_t n, Image& out, std::string* info) {
    Buf b{ d, n };
    if (b.is(0, "CGFX") || b.is(0, "CTPK")) {       // a file as it is: its first texture
        std::vector<TexAt> t = texturesIn(b, n);
        if (t.empty()) return false;
        Bytes one = ctrTextureBlob(t[0].w, t[0].h, t[0].format, d + t[0].at, t[0].len);
        const bool ok = decodeCtrTexture(one.data(), one.size(), out, info);
        if (ok && info && t.size() > 1) *info += ", the first of " + std::to_string(t.size());
        return ok;
    }
    if (!b.is(0, "CTRT") || n < 12) return false;
    const int w = b.u16(4), h = b.u16(6), f = (int)b.u32(8);
    if (w < 8 || h < 8 || w > 1024 || h > 1024 || (w & 7) || (h & 7) || f < 0 || f > 13) return false;
    const uint8_t* p = d + 12;
    if (((size_t)w * h * kBits[f] + 7) / 8 > n - 12) return false;
    if (info) *info = std::string("Nintendo 3DS ") + kFormat[f] + " " + std::to_string(w) + " x " + std::to_string(h);
    out.width = w; out.height = h; out.channels = 4;
    out.pixels.assign((size_t)w * h * 4, 255);
    if (f >= 12) {
        // blocks in 8 x 8 tiles, two by two, each block's bytes the other way round
        const size_t step = f == 13 ? 16 : 8;
        Bytes blocks((size_t)w * h / 2);
        size_t at = 0;
        for (int ty = 0; ty < h; ty += 8) for (int tx = 0; tx < w; tx += 8)
            for (int s = 0; s < 4; ++s, at += step) {
                const int bx = tx / 4 + (s & 1), by = ty / 4 + (s >> 1);
                uint8_t* o = &blocks[((size_t)by * (w / 4) + bx) * 8];
                for (int k = 0; k < 8; ++k) o[k] = p[at + step - 1 - k];
                if (f == 13)
                    for (int k = 0; k < 16; ++k) {
                        const int a = (p[at + k / 2] >> ((k & 1) * 4)) & 15;
                        out.pixels[(((size_t)by * 4 + (k & 3)) * w + bx * 4 + k / 4) * 4 + 3] = (uint8_t)(a * 17);
                    }
            }
        Image c;
        if (!decodeEtcBlocks(blocks.data(), blocks.size(), w, h, false, c) || !c.ok()) return false;
        for (size_t i = 0; i < (size_t)w * h; ++i) for (int k = 0; k < 3; ++k) out.pixels[i * 4 + k] = c.pixels[i * c.channels + k];
        return true;
    }
    size_t i = 0;
    for (int ty = 0; ty < h; ty += 8) for (int tx = 0; tx < w; tx += 8)
        for (int z = 0; z < 64; ++z, ++i) {
            const int x = tx + ((z & 1) | ((z >> 1) & 2) | ((z >> 2) & 4)), y = ty + (((z >> 1) & 1) | ((z >> 2) & 2) | ((z >> 3) & 4));
            uint8_t* o = &out.pixels[((size_t)y * w + x) * 4];
            const uint8_t* s = p + i * kBits[f] / 8;
            const unsigned v = kBits[f] == 16 ? s[0] | (s[1] << 8) : 0;
            auto five = [](unsigned c) { c &= 31; return (uint8_t)((c << 3) | (c >> 2)); };
            switch (f) {
            case 0: o[0] = s[3]; o[1] = s[2]; o[2] = s[1]; o[3] = s[0]; break;
            case 1: o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; break;
            case 2: o[0] = five(v >> 11); o[1] = five(v >> 6); o[2] = five(v >> 1); o[3] = v & 1 ? 255 : 0; break;
            case 3: o[0] = five(v >> 11); o[1] = (uint8_t)((((v >> 5) & 63) << 2) | (((v >> 5) & 63) >> 4)); o[2] = five(v); break;
            case 4: for (int k = 0; k < 4; ++k) o[k] = (uint8_t)(((v >> (12 - 4 * k)) & 15) * 17); break;
            case 5: o[0] = o[1] = o[2] = s[1]; o[3] = s[0]; break;
            case 6: o[0] = s[1]; o[1] = s[0]; o[2] = 0; break;
            case 7: o[0] = o[1] = o[2] = s[0]; break;
            case 8: o[3] = s[0]; break;
            case 9: o[0] = o[1] = o[2] = (uint8_t)((s[0] >> 4) * 17); o[3] = (uint8_t)((s[0] & 15) * 17); break;
            case 10: o[0] = o[1] = o[2] = (uint8_t)(((s[0] >> ((i & 1) * 4)) & 15) * 17); break;
            default: o[3] = (uint8_t)(((s[0] >> ((i & 1) * 4)) & 15) * 17);
            }
        }
    return true;
}

Bytes ctrTextureBlob(int w, int h, int format, const uint8_t* d, size_t n) {
    Bytes o = { 'C', 'T', 'R', 'T', (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)h, (uint8_t)(h >> 8), (uint8_t)format, 0, 0, 0 };
    o.insert(o.end(), d, d + n);
    return o;
}

// LZ10 / LZ11, the packing of the console's tools: u8 kind, u24 plain size
bool ctrUnpackLz(const Bytes& in, Bytes& out) {
    out.clear();
    if (in.size() < 5 || (in[0] != 0x10 && in[0] != 0x11)) return false;
    size_t want = in[1] | (in[2] << 8) | ((size_t)in[3] << 16), p = 4;
    if (!want || want > in.size() * 300) return false;
    out.reserve(want);
    while (out.size() < want) {
        if (p >= in.size()) return false;
        const uint8_t flags = in[p++];
        for (int k = 7; k >= 0 && out.size() < want; --k) {
            if (!(flags >> k & 1)) { if (p >= in.size()) return false; out.push_back(in[p++]); continue; }
            if (p + 2 > in.size()) return false;
            size_t len, back;
            const int hi = in[p] >> 4;
            if (in[0] == 0x10 || hi > 1) { len = (size_t)hi + (in[0] == 0x10 ? 3 : 1); back = ((in[p] & 15) << 8 | in[p + 1]) + 1; p += 2; }
            else if (hi == 0) { if (p + 3 > in.size()) return false; len = ((size_t)(in[p] & 15) << 4 | in[p + 1] >> 4) + 0x11; back = ((in[p + 1] & 15) << 8 | in[p + 2]) + 1; p += 3; }
            else { if (p + 4 > in.size()) return false; len = ((size_t)(in[p] & 15) << 12 | (size_t)in[p + 1] << 4 | in[p + 2] >> 4) + 0x111; back = ((in[p + 2] & 15) << 8 | in[p + 3]) + 1; p += 4; }
            if (back > out.size()) return false;
            for (; len && out.size() < want; --len) out.push_back(out[out.size() - back]);
        }
    }
    return true;
}

// what a file is by its first bytes ("" = not known)
std::string ctrTypeOf(const uint8_t* h, size_t n) {
    if (n < 4) return std::string();
    auto is = [&](const char* m) { return memcmp(h, m, 4) == 0; };
    if (is("CGFX")) return "cgfx";
    if (is("CTPK")) return "ctpk";
    if (is("BMD0")) return "nsbmd";          // Nintendo DS
    if (is("BTX0")) return "nsbtx";
    if (is("SDAT")) return "sdat";
    if (is("BRES")) return "bdae";
    if (is("\x89PNG")) return "png";
    if (is("RIFF")) return n >= 12 && memcmp(h + 8, "WAVE", 4) != 0 ? "" : "wav";
    if (is("OggS")) return "ogg";
    if (is("PK\x03\x04")) return "zip";
    if (is("KTX ") || is("\xABKTX")) return "ktx";
    if (is("DDS ")) return "dds";
    if (is("PVR\x03")) return "pvr";
    if (is("CWAV")) return "bcwav";
    if (is("CSTM")) return "bcstm";
    if (is("CSAR")) return "bcsar";
    if (is("MODS") || is("MOC5")) return "moflex";
    return std::string();
}

bool isCtrModelPath(const std::string& path) {
    const std::string e = lowerAscii(extensionOf(path));
    return e == "cgfx" || e == "bcres" || e == "bcmdl";
}

// the textures of a .cgfx / .ctpk file as files of their own beside it
std::vector<LibraryEntry> ctrTextureEntries(const LibraryEntry& e, const Bytes& head, size_t size) {
    std::vector<LibraryEntry> out;
    for (const TexAt& t : texturesIn(Buf{ head.data(), head.size() }, size)) {
        LibraryEntry x;
        x.path = e.path + ".textures/" + t.name + ".ctex";
        x.kind = "texture";
        x.archive = e.archive;
        x.inBar = true;
        x.offset = (uint32_t)(e.offset + t.at);
        x.length = x.packedLength = (uint32_t)t.len;
        x.ctrW = (uint16_t)t.w; x.ctrH = (uint16_t)t.h; x.ctrFormat = (uint8_t)(t.format + 1);
        out.push_back(std::move(x));
    }
    return out;
}

Model loadCgfx(const std::string& path, const Bytes& data, const AssetSource& src, std::vector<std::string>* report) {
    Model out;
    const Buf b{ data.data(), data.size() };
    if (!b.is(0, "CGFX") || !b.is(0x14, "DATA")) { out.warnings.push_back("not a CGFX file"); return out; }
    const auto models = dictAt(b, 0x1c);
    if (models.empty()) {
        const size_t t = texturesIn(b, b.n).size();
        out.warnings.push_back(t ? "no model in this file, only " + std::to_string(t) + " texture(s): see its .textures folder" : "no model in this file");
        return out;
    }
    // textures: this file's, else the ones of the files beside it
    std::map<std::string, std::string> have;
    for (const TexAt& t : texturesIn(b, b.n)) have[lowerAscii(t.name)] = path + ".textures/" + t.name + ".ctex";
    std::map<std::string, std::string> beside;
    bool looked = false;
    auto textureOf = [&](const std::string& name) -> std::string {
        if (name.empty()) return name;
        auto it = have.find(lowerAscii(name));
        if (it != have.end()) return it->second;
        if (!looked && src.listDeep) {
            looked = true;
            for (int up = 1; up <= 2; ++up) {
                std::string dir = path;
                for (int k = 0; k < up && !dir.empty(); ++k) { size_t s = dir.rfind('/'); dir = s == std::string::npos ? std::string() : dir.substr(0, s); }
                for (const std::string& p : src.listDeep(dir)) if (extensionOf(p) == "ctex") beside.emplace(lowerAscii(stripExtension(baseName(p))), p);
            }
        }
        it = beside.find(lowerAscii(name));
        return it != beside.end() ? it->second : name;
    };
    size_t smooth = 0, budget = 20000000;
    for (const auto& mo : models) {
        const size_t M = mo.second;
        if (!b.is(M + 4, "CMDL")) continue;
        std::vector<Xf> world;
        std::vector<int> nodeOf;
        if (b.u32(M) == 0x40000092) {
            const size_t S = b.ptr(M + 0xe0);
            if (S && b.is(S + 4, "SOBJ")) {
                const auto bones = dictAt(b, S + 0x18);
                world.resize(bones.size()); nodeOf.assign(bones.size(), -1);
                std::vector<size_t> by(bones.size(), 0);
                for (const auto& bo : bones) { const uint32_t ix = b.u32(bo.second + 8); if (ix < by.size()) by[ix] = bo.second; }
                for (size_t i = 0; i < by.size(); ++i) {
                    if (!by[i]) continue;
                    world[i] = xfAt(b, by[i] + 0x74);
                    Hardpoint h;
                    h.name = b.str(b.ptr(by[i]));
                    for (int r = 0; r < 3; ++r) { h.pos[r] = world[i].m[r][3]; for (int c = 0; c < 3; ++c) h.basis[r * 3 + c] = world[i].m[r][c]; }
                    out.points.push_back(h);
                }
            }
        }
        std::vector<std::pair<std::string, std::string>> mats;
        for (const auto& ma : dictAt(b, M + 0xbc)) {
            Material mt;
            mt.name = ma.first;
            mt.diffuse = textureOf(textureNameOf(b, ma.second));
            mats.push_back({ mt.name, mt.diffuse });
            out.materials.push_back(mt);
        }
        const uint32_t nMesh = b.u32(M + 0xb4), nShape = b.u32(M + 0xc4);
        const size_t aMesh = b.ptr(M + 0xb8), aShape = b.ptr(M + 0xc8);
        for (uint32_t i = 0; i < nMesh && i < 65536 && aMesh; ++i) {
            const size_t O = b.ptr(aMesh + 4 * (size_t)i);
            if (!O) continue;
            const uint32_t sh = b.u32(O + 0x18), mi = b.u32(O + 0x1c);
            const size_t S = sh < nShape && aShape ? b.ptr(aShape + 4 * (size_t)sh) : 0;
            if (!S) continue;
            Mesh me;
            std::string nm = b.str(b.ptr(O + 0x70));
            if (nm.empty()) nm = b.str(b.ptr(O + 0xc));
            if (mi < mats.size()) { me.material = mats[mi].first; me.texture = mats[mi].second; }
            me.part = nm.empty() ? (me.material.empty() ? "mesh" : me.material) : nm;
            me.name = me.part + "_" + std::to_string(i);
            me.lod = b.ok(O + 0x24, 1) && !b.d[O + 0x24] ? "HELPERS" : "LOD0";
            const float lift[3] = { b.f32(S + 0x20), b.f32(S + 0x24), b.f32(S + 0x28) };
            std::map<int, Attr> at;
            const size_t aBuf = b.ptr(S + 0x3c);
            for (uint32_t k = 0; k < b.u32(S + 0x38) && k < 32 && aBuf; ++k) {
                const size_t V = b.ptr(aBuf + 4 * (size_t)k);
                const uint32_t type = b.u32(V);
                if (!V) continue;
                auto one = [&](size_t A, size_t raw, size_t len, int stride, bool inside) {
                    Attr a;
                    a.fmt = (int)b.u32(A + 0x24); a.n = (int)std::min<uint32_t>(4, b.u32(A + 0x28)); a.scale = b.f32(A + 0x2c);
                    a.stride = inside ? stride : (int)unitOf(a.fmt) * a.n;
                    a.at = raw + (inside ? b.u32(A + 0x30) : 0); a.end = raw + len;
                    if (a.n && a.stride > 0) at[(int)b.u32(A + 4)] = a;
                };
                if (type == 0x40000002) {
                    const size_t raw = b.ptr(V + 0x18), list = b.ptr(V + 0x2c);
                    for (uint32_t j = 0; raw && list && j < b.u32(V + 0x28) && j < 16; ++j) {
                        const size_t A = b.ptr(list + 4 * (size_t)j);
                        if (A) one(A, raw, b.u32(V + 0x14), (int)(b.u32(V + 0x24) & 0xffff), true);
                    }
                } else if (type == 0x40000001) {
                    const size_t raw = b.ptr(V + 0x18);
                    if (raw) one(V, raw, b.u32(V + 0x14), 0, false);
                } else if (type == 0x80000000) {
                    Attr a;
                    a.fixed = true;
                    const size_t v = b.ptr(V + 0x1c);
                    for (uint32_t j = 0; v && j < b.u32(V + 0x18) && j < 4; ++j) a.f[j] = b.f32(v + 4 * j) * b.f32(V + 0x14);
                    at[(int)b.u32(V + 4)] = a;
                }
            }
            if (!at.count(0) || at[0].fixed) continue;
            const bool nr = at.count(1), cl = at.count(3) && !at[3].fixed, uv = at.count(4);
            const size_t aSub = b.ptr(S + 0x30);
            for (uint32_t s = 0; s < b.u32(S + 0x2c) && s < 4096 && aSub; ++s) {
                const size_t Q = b.ptr(aSub + 4 * (size_t)s);
                if (!Q) continue;
                const uint32_t nb = b.u32(Q), skin = b.u32(Q + 8), nf = b.u32(Q + 0xc);
                const size_t ab = b.ptr(Q + 4), af = b.ptr(Q + 0x10);
                if (skin == 2) ++smooth;
                std::map<uint32_t, uint32_t> remap;       // a vertex can hang on another bone in the next sub-mesh
                auto vertex = [&](uint32_t ix, uint32_t& to) {
                    auto it = remap.find(ix);
                    if (it != remap.end()) { to = it->second; return true; }
                    float p[4] = { 0, 0, 0, 1 }, q[4];
                    if (!fetch(b, at[0], ix, p)) return false;
                    for (int c = 0; c < 3; ++c) p[c] += lift[c];
                    const Xf* x = nullptr;
                    if (skin != 2 && nb && ab) {
                        uint32_t bi = 0;
                        if (skin == 1 && at.count(7)) { float f[4] = {}; fetch(b, at[7], ix, f); bi = (uint32_t)std::max(0.f, std::min(255.f, f[0])); }
                        const uint32_t bone = b.u32(ab + 4 * (size_t)std::min(bi, nb - 1));
                        if (bone < world.size()) x = &world[bone];
                    }
                    auto put = [&](std::vector<float>& v, const float* f, bool point) {
                        float r[3] = { f[0], f[1], f[2] };
                        if (x) apply(*x, f, point, r);
                        v.insert(v.end(), r, r + 3);
                    };
                    to = (uint32_t)(me.positions.size() / 3);
                    put(me.positions, p, true);
                    if (nr) { float f[4] = { 0, 1, 0, 0 }; fetch(b, at[1], ix, f); put(me.normals, f, false); }
                    if (uv) { float f[4] = {}; fetch(b, at[4], ix, f); me.uvs.push_back(f[0]); me.uvs.push_back(f[1]); }
                    if (cl) { q[0] = q[1] = q[2] = q[3] = 1; fetch(b, at[3], ix, q); for (float& c : q) c = std::max(0.f, std::min(1.f, c)); me.colors.insert(me.colors.end(), q, q + 4); }
                    remap.emplace(ix, to);
                    return true;
                };
                for (uint32_t f = 0; f < nf && f < 4096 && af; ++f) {
                    const size_t F = b.ptr(af + 4 * (size_t)f), ad = F ? b.ptr(F + 4) : 0;
                    for (uint32_t d = 0; ad && d < b.u32(F) && d < 4096; ++d) {
                        const size_t D = b.ptr(ad + 4 * (size_t)d);
                        if (!D) continue;
                        const bool wide = b.u32(D) == 0x1403;
                        const int mode = b.d[std::min(D + 4, b.n - 1)];
                        const size_t raw = b.ptr(D + 0xc);
                        size_t len = b.u32(D + 8);
                        if (!raw || !b.ok(raw, len)) continue;
                        len /= wide ? 2 : 1;
                        if (len > budget) break;
                        budget -= len;
                        auto ix = [&](size_t k) { return wide ? (uint32_t)b.u16(raw + 2 * k) : (uint32_t)b.d[raw + k]; };
                        // triangles, a strip (1), a fan (2)
                        for (size_t k = 0; k + 2 < len; k += mode == 1 || mode == 2 ? 1 : 3) {
                            uint32_t t[3] = { ix(mode == 2 ? 0 : k), ix(k + 1), ix(k + 2) }, v[3];
                            if (mode == 1 && (k & 1)) std::swap(t[0], t[1]);
                            if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
                            if (vertex(t[0], v[0]) && vertex(t[1], v[1]) && vertex(t[2], v[2])) me.indices.insert(me.indices.end(), v, v + 3);
                        }
                    }
                }
            }
            if (me.indices.empty()) continue;
            bool any = false;
            for (float c : me.colors) any |= c != 1;
            if (!any) me.colors.clear();
            for (int k = 0; k < 3; ++k) { me.bboxMin[k] = 1e30f; me.bboxMax[k] = -1e30f; }
            for (size_t k = 0; k < me.positions.size(); ++k) {
                me.bboxMin[k % 3] = std::min(me.bboxMin[k % 3], me.positions[k]);
                me.bboxMax[k % 3] = std::max(me.bboxMax[k % 3], me.positions[k]);
            }
            out.meshes.push_back(std::move(me));
        }
    }
    out.valid = !out.meshes.empty();
    if (!out.valid) out.warnings.push_back("the model has no triangles");
    if (report) {
        report->push_back("Nintendo 3DS CGFX: " + std::to_string(models.size()) + " model(s), " + std::to_string(out.meshes.size()) + " mesh(es), " + std::to_string(have.size()) + " texture(s)");
        if (smooth) report->push_back(std::to_string(smooth) + " part(s) bend with the skeleton: shown in the pose they were made in");
    }
    return out;
}

// ---- the game image ----

// one RomFS at `at` in the file on disk
static bool indexRomFs(const std::string& disk, size_t at, size_t total, const std::string& rel, int archive, Library& lib) {
    Bytes h;
    if (!readRange(disk, at, 0x60, h) || memcmp(h.data(), "IVFC", 4) != 0) return false;
    const Buf v{ h.data(), h.size() };
    const uint32_t log = v.u32(0x4c);
    const size_t block = (size_t)1 << (log >= 8 && log <= 20 ? log : 12);
    size_t L = at + (0x60 + (size_t)v.u32(8) + block - 1) / block * block;
    Bytes t;
    if (!readRange(disk, L, 0x28, t) || Buf{ t.data(), t.size() }.u32(0) != 0x28) {
        L = at + 0x1000;
        if (!readRange(disk, L, 0x28, t) || Buf{ t.data(), t.size() }.u32(0) != 0x28) return false;
    }
    const Buf l{ t.data(), t.size() };
    const size_t dirAt = l.u32(0xc), dirLen = l.u32(0x10), fileAt = l.u32(0x1c), fileLen = l.u32(0x20), dataAt = l.u32(0x24);
    Bytes dirs, files;
    if (dirLen < 0x18 || dirLen > (64u << 20) || fileLen > (256u << 20) || !readRange(disk, L + dirAt, dirLen, dirs)) return false;
    if (fileLen && !readRange(disk, L + fileAt, fileLen, files)) return false;
    const Buf D{ dirs.data(), dirs.size() }, F{ files.data(), files.size() };
    const uint32_t none = 0xffffffffu;
    struct Todo { uint32_t o; std::string path; };
    std::vector<Todo> todo = { { 0, rel } };
    std::set<uint32_t> seen = { 0 }, seenFile;
    size_t tooFar = 0;
    while (!todo.empty()) {
        const Todo cur = todo.back();
        todo.pop_back();
        for (uint32_t c = D.u32(cur.o + 8); c != none && D.ok(c, 0x18) && seen.insert(c).second; c = D.u32(c + 4)) {
            const uint32_t nl = D.u32(c + 0x14);
            if (!D.ok(c + 0x18, nl)) break;
            todo.push_back({ c, cur.path + "/" + utf8(D.d + c + 0x18, nl) });
        }
        for (uint32_t f = D.u32(cur.o + 0xc); f != none && F.ok(f, 0x20) && seenFile.insert(f).second; f = F.u32(f + 4)) {
            const uint32_t nl = F.u32(f + 0x1c);
            if (!F.ok(f + 0x20, nl)) break;
            const uint64_t off = (uint64_t)L + dataAt + F.u32(f + 8) + ((uint64_t)F.u32(f + 0xc) << 32), len = F.u32(f + 0x10) + ((uint64_t)F.u32(f + 0x14) << 32);
            if (off > total || len > total - off) continue;
            if (off + len > 0xffffffffu) { ++tooFar; continue; }
            LibraryEntry e;
            e.path = cur.path + "/" + utf8(F.d + f + 0x20, nl);
            e.kind = classifyByName(e.path);
            e.archive = archive;
            e.inBar = true;
            e.offset = (uint32_t)off;
            e.length = e.packedLength = (uint32_t)len;
            lib.entries.push_back(std::move(e));
        }
    }
    if (tooFar) lib.warnings.push_back(rel + ": " + std::to_string(tooFar) + " file(s) past 4 GB are not listed");
    return true;
}

// A Nintendo DS image: the names' table (a folder: its names' place, its first
// file's number, its parent; the names with their length, bit 7 a folder) and
// the files' table (start, end)
bool indexNds(const std::string& disk, const std::string& rel, Library& lib) {
    const size_t total = fileSizeOf(disk);
    Bytes h, names, fat;
    if (total < 0x200 || !readRange(disk, 0, 0x200, h)) return false;
    const Buf b{ h.data(), h.size() };
    const size_t nameAt = b.u32(0x40), nameLen = b.u32(0x44), fatAt = b.u32(0x48), fatLen = b.u32(0x4c);
    if (nameLen < 8 || nameLen > (16u << 20) || fatLen < 8 || fatLen % 8 || fatLen > (1u << 20) || nameAt > total || nameLen > total - nameAt ||
        fatAt > total || fatLen > total - fatAt || !readRange(disk, nameAt, nameLen, names) || !readRange(disk, fatAt, fatLen, fat)) return false;
    const Buf N{ names.data(), names.size() }, F{ fat.data(), fat.size() };
    const int archive = (int)lib.archives.size();
    const size_t before = lib.entries.size();
    Archive a;
    a.path = disk;
    a.size = total;
    lib.archives.push_back(std::move(a));
    std::vector<std::pair<uint32_t, std::string>> todo = { { 0, rel } };
    std::set<uint32_t> seen = { 0 };
    while (!todo.empty()) {
        const auto cur = todo.back();
        todo.pop_back();
        if (!N.ok(cur.first * 8, 8)) continue;
        size_t p = N.u32(cur.first * 8);
        uint32_t file = names[cur.first * 8 + 4] | (names[cur.first * 8 + 5] << 8);
        while (p < names.size() && names[p]) {
            const size_t l = names[p] & 0x7f;
            const bool folder = (names[p] & 0x80) != 0;
            ++p;
            if (l > names.size() - p) break;
            std::string name;
            for (size_t i = 0; i < l; ++i) {
                const char c = (char)names[p + i];
                name += (unsigned char)c < 0x20 || (unsigned char)c > 0x7e || strchr("\\/:*?\"<>|", c) ? '_' : c;
            }
            if (name == "." || name == "..") name = "_";
            p += l;
            if (folder) {
                if (p + 2 > names.size()) break;
                const uint32_t id = (names[p] | (names[p + 1] << 8)) & 0xfff;
                p += 2;
                if (seen.insert(id).second) todo.push_back({ id, cur.second + "/" + name });
                continue;
            }
            const size_t k = (size_t)file++ * 8;
            if (!F.ok(k, 8)) continue;
            const uint32_t from = F.u32(k), to = F.u32(k + 4);
            if (to < from || to > total || lib.entries.size() - before > 70000) continue;
            LibraryEntry e;
            e.path = cur.second + "/" + name;
            e.kind = classifyByName(e.path);
            e.archive = archive;
            e.inBar = true;
            e.offset = from;
            e.length = e.packedLength = to - from;
            lib.entries.push_back(std::move(e));
        }
    }
    if (lib.entries.size() == before) { lib.archives.pop_back(); return false; }
    return true;
}

bool indexCtr(const std::string& disk, const std::string& rel, Library& lib) {
    const size_t total = fileSizeOf(disk);
    Bytes h;
    if (total < 0x400 || !readRange(disk, 0, 0x200, h)) return false;
    const Buf b{ h.data(), h.size() };
    std::vector<size_t> parts;
    size_t romfs = (size_t)-1;
    const std::string ext = lowerAscii(extensionOf(rel));
    if (b.is(0x100, "NCSD")) {
        for (int i = 0; i < 8; ++i) if (b.u32(0x124 + 8 * i)) parts.push_back((size_t)b.u32(0x120 + 8 * i) * 0x200);
    } else if (b.is(0x100, "NCCH")) parts.push_back(0);
    else if (b.is(0, "IVFC")) romfs = 0;
    else if (ext == "cia" && b.u32(0) == 0x2020) {
        auto up = [](size_t v) { return (v + 63) & ~(size_t)63; };
        const size_t content = up(0x2020) + up(b.u32(8)) + up(b.u32(12)) + up(b.u32(16));
        // the contents one after another, each by its own header's size
        for (size_t at = content; at + 0x200 <= total && parts.size() < 64;) {
            Bytes n;
            if (!readRange(disk, at, 0x200, n) || memcmp(&n[0x100], "NCCH", 4) != 0) break;
            parts.push_back(at);
            const size_t len = (size_t)Buf{ n.data(), n.size() }.u32(0x104) * 0x200;
            if (!len) break;
            at += up(len);
        }
        if (parts.empty()) parts.push_back(content);
    } else return false;
    const int archive = (int)lib.archives.size();
    Archive a;
    a.path = disk;
    a.size = total;
    lib.archives.push_back(std::move(a));
    const size_t before = lib.entries.size();
    bool locked = false;
    if (romfs != (size_t)-1) indexRomFs(disk, romfs, total, rel, archive, lib);
    for (size_t pi = 0; pi < parts.size(); ++pi) {
        const size_t at = parts[pi];
        Bytes n;
        if (at >= total || !readRange(disk, at, 0x200, n) || memcmp(&n[0x100], "NCCH", 4) != 0) { locked = true; continue; }
        const Buf c{ n.data(), n.size() };
        const size_t unit = (size_t)0x200 << std::min<int>(n[0x18e], 12);
        const size_t rom = (size_t)c.u32(0x1b0) * unit;
        if (!rom) continue;                                  // (a manual or a child of the game without files)
        if (!indexRomFs(disk, at + rom, total, pi == 0 ? rel : rel + "/part_" + std::to_string(pi), archive, lib)) locked = true;
    }
    if (lib.entries.size() == before) {
        lib.warnings.push_back(baseName(rel) + (locked ? " is an encrypted Nintendo 3DS image (a copy straight from the cartridge): G Tool reads its files only from a copy that is already decrypted. Its extracted RomFS folder opens too."
                                                       : " is a Nintendo 3DS image without game files in it"));
        LibraryEntry e;
        e.path = rel;
        e.whole = true;
        e.archive = archive;
        e.length = (uint32_t)std::min<size_t>(total, 0xffffffffu);
        e.kind = "other";
        lib.entries.push_back(std::move(e));
    }
    return true;
}

}  // namespace gt
