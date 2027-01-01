// PlayStation Vita: the .psarc archives a game keeps its data in, and .gxt
// pictures. (A .vpk is a zip: see gt_library.cpp. A .vpk dumped straight
// from the console keeps its files under the Vita's PFS encryption, which
// G Tool does not undo: those are reported, not read.)
//
// .psarc   big-endian. "PSAR"; u16 major, u16 minor; char[4] compression
//          ("zlib"); u32 TOC length (where the data starts); u32 entry size
//          (30); u32 entries; u32 block size; u32 flags (4: the TOC is
//          encrypted). Entries: 16-byte MD5 of the name; u32 first block;
//          u40 size; u40 offset. Then each block's stored size (2 bytes for
//          64 KB blocks, 3 up to 16 MB, else 4; 0: a whole block, stored).
//          A block stored as big as it unpacks to is not packed; others are
//          zlib. Entry 0 is the manifest: the other entries' names, one per
//          line, in their order.
// .gxt     "GXT\0", u32 version (0x10000003), u32 textures, u32 data offset,
//          u32 data size, u32 16-colour palettes, u32 256-colour palettes,
//          u32; per texture { u32 offset; u32 size; i32 palette; u32 flags;
//          u32 type; u32 format; u16 width; u16 height; u16 mips; u16 }.
//          Swizzled textures are in Morton (Z) order of pixels, or of 4 x 4
//          blocks for the compressed formats. (Written from the published
//          layout: not yet tried on a game's file.)
#include "gt.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

namespace gt {

namespace {
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
uint64_t be40(const uint8_t* p) { return (uint64_t)p[0] << 32 | be32(p + 1); }
uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
uint32_t le16(const uint8_t* p) { return (uint32_t)(p[0] | p[1] << 8); }
}

bool indexPsarcAt(const std::string& diskPath, size_t base, size_t size, const std::string& relPrefix, Library& lib,
                  std::shared_ptr<const Bytes> held) {
    auto readRange = [&](const std::string& p, size_t off, size_t len, Bytes& out) {
        if (!held) return gt::readRange(p, off, len, out);
        if (off > held->size() || len > held->size() - off) return false;
        out.assign(held->begin() + off, held->begin() + off + len);
        return true;
    };
    Bytes h;
    if (size < 32 || !readRange(diskPath, base, 32, h) || memcmp(h.data(), "PSAR", 4) != 0) return false;
    if (memcmp(h.data() + 8, "zlib", 4) != 0 && memcmp(h.data() + 8, "lzma", 4) != 0) {
        lib.warnings.push_back(relPrefix + ": a .psarc packed with " + std::string((const char*)h.data() + 8, 4) + ", which G Tool does not unpack");
        return false;
    }
    uint32_t tocLen = be32(h.data() + 12), entSize = be32(h.data() + 16), count = be32(h.data() + 20);
    uint32_t block = be32(h.data() + 24), flags = be32(h.data() + 28);
    if (flags & 4) {
        lib.warnings.push_back(relPrefix + ": the .psarc's table is encrypted");
        return false;
    }
    if (entSize < 30 || !count || count > 1000000 || tocLen > size || tocLen < 32 + (uint64_t)count * entSize || !block) return false;
    Bytes toc;
    if (!readRange(diskPath, base, tocLen, toc)) return false;
    int zw = block <= 0x10000 ? 2 : block <= 0x1000000 ? 3 : 4;
    size_t zStart = 32 + (size_t)count * entSize, zCount = (tocLen - zStart) / zw;
    auto table = std::make_shared<std::vector<uint32_t>>(zCount);
    for (size_t i = 0; i < zCount; ++i) {
        const uint8_t* p = toc.data() + zStart + i * zw;
        uint32_t v = 0;
        for (int k = 0; k < zw; ++k) v = v << 8 | p[k];
        (*table)[i] = v;
    }
    int archive = (int)lib.archives.size();
    {
        Archive a;
        a.path = diskPath;
        a.size = held ? held->size() : fileSizeOf(diskPath);
        a.memory = held;
        a.psarcBlocks = table;
        a.psarcBlockSize = block;
        lib.archives.push_back(std::move(a));
    }
    auto entryAt = [&](uint32_t i, LibraryEntry& e) -> bool {
        const uint8_t* p = toc.data() + 32 + (size_t)i * entSize;
        uint64_t len = be40(p + 20), off = be40(p + 25);
        if (off > size || base + off > 0xFFFFFFFFull || len > 0xFFFFFFFFull) return false;
        e.archive = archive;
        e.psarc = true;
        e.psarcBlock = be32(p + 16);
        e.offset = (uint32_t)(base + off);
        e.length = (uint32_t)len;
        return true;
    };
    // the manifest: the names
    LibraryEntry man;
    std::vector<std::string> names;
    Bytes mt;
    if (entryAt(0, man)) {
        lib.entries.push_back(man);
        if (lib.read(lib.entries.size() - 1, mt)) {
            std::string cur;
            for (uint8_t c : mt) {
                if (c == '\n' || c == 0) { if (!cur.empty()) names.push_back(cur); cur.clear(); }
                else if (c != '\r') cur += (char)c;
            }
            if (!cur.empty()) names.push_back(cur);
        }
        lib.entries.pop_back();
    }
    size_t added = 0;
    for (uint32_t i = 1; i < count; ++i) {
        LibraryEntry e;
        if (!entryAt(i, e)) continue;
        std::string nm = i - 1 < names.size() ? names[i - 1] : "file" + std::to_string(i);
        while (!nm.empty() && (nm[0] == '/' || nm[0] == '\\')) nm.erase(0, 1);
        e.path = relPrefix + "/" + nm;
        e.kind = classifyByName(e.path);
        lib.entries.push_back(std::move(e));
        ++added;
    }
    if (!added) { lib.archives.pop_back(); return false; }
    return true;
}

bool readPsarcEntry(const Archive& a, const LibraryEntry& e, Bytes& out, std::string* error) {
    if (!a.psarcBlocks || !a.psarcBlockSize) { if (error) *error = "not a .psarc entry"; return false; }
    std::ifstream f;
    if (!a.memory) f.open(std::filesystem::u8path(a.path), std::ios::binary);
    if (!a.memory && !f) { if (error) *error = "cannot open the .psarc"; return false; }
    out.clear();
    out.reserve(std::min<size_t>(e.length, 64u << 20));
    uint64_t pos = e.offset;
    size_t bi = e.psarcBlock;
    while (out.size() < e.length) {
        if (bi >= a.psarcBlocks->size()) { if (error) *error = "the .psarc's block table ends early"; return false; }
        uint32_t want = (uint32_t)std::min<uint64_t>(a.psarcBlockSize, e.length - out.size());
        uint32_t z = (*a.psarcBlocks)[bi++];
        if (z == 0) z = a.psarcBlockSize;
        if (pos > a.size || z > a.size - pos) { if (error) *error = "the .psarc runs short"; return false; }
        Bytes blk(z);
        bool got;
        if (a.memory) {
            got = pos <= a.memory->size() && z <= a.memory->size() - pos;
            if (got) memcpy(blk.data(), a.memory->data() + pos, z);
        } else {
            f.seekg((std::streamoff)pos);
            f.read((char*)blk.data(), z);
            got = (size_t)f.gcount() == z;
        }
        if (!got) { if (error) *error = "the .psarc runs short"; return false; }
        pos += z;
        bool packed = z != want;   // (stored as big as it unpacks to: not packed)
        if (!packed) { out.insert(out.end(), blk.begin(), blk.begin() + std::min<uint32_t>(z, want)); continue; }
        Bytes plain;
        if (!inflateZlib(blk.data(), blk.size(), plain) && !inflateRaw(blk.data(), blk.size(), plain) &&
            !lzmaAloneDecode(blk.data(), blk.size(), plain, want)) {
            if (error) *error = "a .psarc block did not inflate";
            return false;
        }
        out.insert(out.end(), plain.begin(), plain.end());
    }
    out.resize(e.length);
    return true;
}

// ------------------------------------------------------------------ .gxt
bool isGxt(const uint8_t* d, size_t n) { return n >= 64 && memcmp(d, "GXT", 3) == 0 && d[3] == 0 && le32(d + 8) >= 1 && le32(d + 8) < 4096; }

namespace {
// Morton (Z) order: x and y bits interleaved, over a square of the smaller side
size_t morton(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t m = std::min(w, h), k = 0;
    while ((1u << k) < m) ++k;
    size_t idx = 0;
    for (uint32_t b = 0; b < k; ++b) idx |= (size_t)((x >> b) & 1) << (2 * b) | (size_t)((y >> b) & 1) << (2 * b + 1);
    // a rectangle: squares one after the other along its long side
    size_t sq = (size_t)m * m;
    if (w > h) idx += (x / m) * sq;
    else if (h > w) idx += (y / m) * sq;
    return idx;
}
}

bool decodeGxt(const uint8_t* d, size_t n, Image& out, std::string* info) {
    if (!isGxt(d, n)) return false;
    uint32_t count = le32(d + 8), dataOff = le32(d + 12), dataSize = le32(d + 16), p4 = le32(d + 20), p8 = le32(d + 24);
    const uint8_t* t = d + 32;
    if (32 + 32 > n) return false;
    uint32_t off = le32(t), size = le32(t + 4), type = le32(t + 16), fmt = le32(t + 20);
    int pal = (int)le32(t + 8);
    uint32_t w = le16(t + 24), h = le16(t + 26);
    if (!w || !h || (size_t)off + size > n) return false;
    uint32_t base = fmt & 0xFF000000u;
    bool swz = (type & 0xE0000000u) == 0x00000000u || (type & 0xE0000000u) == 0x40000000u;
    const uint8_t* px = d + off;
    auto unswz = [&](uint32_t bw, uint32_t bh, uint32_t unit, Bytes& lin) {
        lin.assign((size_t)bw * bh * unit, 0);
        uint32_t pw = 1, ph = 1;
        while (pw < bw) pw <<= 1;
        while (ph < bh) ph <<= 1;
        for (uint32_t y = 0; y < bh; ++y)
            for (uint32_t x = 0; x < bw; ++x) {
                size_t s = swz ? morton(x, y, pw, ph) : (size_t)y * bw + x;
                if ((s + 1) * unit <= size) memcpy(&lin[((size_t)y * bw + x) * unit], px + s * unit, unit);
            }
    };
    std::string what;
    if (base == 0x85000000u || base == 0x86000000u || base == 0x87000000u) {
        int variant = base == 0x85000000u ? 1 : base == 0x86000000u ? 3 : 5;
        uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4, unit = variant == 1 ? 8 : 16;
        Bytes lin;
        unswz(bw, bh, unit, lin);
        if (!decodeDxtBlocks(lin.data(), lin.size(), (int)w, (int)h, variant, out)) return false;
        what = variant == 1 ? "BC1" : variant == 3 ? "BC2" : "BC3";
    } else if (base == 0x80000000u || base == 0x81000000u) {
        if (!decodePvrtcBlocks(px, size, (int)w, (int)h, base == 0x80000000u, out)) return false;
        what = base == 0x80000000u ? "PVRTC 2bpp" : "PVRTC 4bpp";
    } else if (base == 0x0C000000u || base == 0x94000000u || base == 0x95000000u) {
        uint32_t unit = base == 0x0C000000u ? 4 : 1;
        Bytes lin;
        if (base == 0x94000000u) {
            // 16 colours: two pixels a byte; swizzled per pixel
            Bytes bytes((size_t)w * h);
            for (uint32_t i = 0; i < (uint32_t)w * h && i / 2 < size; ++i) bytes[i] = (px[i / 2] >> ((i & 1) * 4)) & 15;
            const uint8_t* save = px;
            px = bytes.data();
            uint32_t sz = size;
            size = w * h;
            unswz(w, h, 1, lin);
            px = save;
            size = sz;
        } else {
            unswz(w, h, unit, lin);
        }
        out = Image();
        out.width = (int)w;
        out.height = (int)h;
        out.channels = 4;
        out.pixels.resize((size_t)w * h * 4);
        size_t palBase = (size_t)dataOff + dataSize - ((size_t)p8 * 1024 + (size_t)p4 * 64);
        const uint8_t* palette = nullptr;
        if (base == 0x94000000u && pal >= 0 && (uint32_t)pal < p4) palette = d + palBase + (size_t)pal * 64;
        if (base == 0x95000000u && pal >= 0 && (uint32_t)pal < p8) palette = d + palBase + (size_t)p4 * 64 + (size_t)pal * 1024;
        if (unit == 1 && (!palette || palette + (base == 0x94000000u ? 64 : 1024) > d + n)) return false;
        for (size_t i = 0; i < (size_t)w * h; ++i) {
            uint8_t* o = &out.pixels[i * 4];
            if (unit == 4) { memcpy(o, &lin[i * 4], 4); std::swap(o[0], o[2]); }   // (stored ARGB: B G R A in memory)
            else memcpy(o, palette + lin[i] * 4, 4);
        }
        what = base == 0x0C000000u ? "RGBA 8888" : base == 0x94000000u ? "16 colours" : "256 colours";
    } else {
        if (info) *info = "PS Vita .gxt in a format G Tool does not decode";
        return false;
    }
    if (info) *info = "PS Vita .gxt (" + what + (swz ? ", swizzled" : "") + ", " + std::to_string(count) + " texture(s): the first shown)";
    return true;
}

}  // namespace gt
