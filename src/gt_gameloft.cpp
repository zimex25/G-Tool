// gt_gameloft.cpp - Gameloft's containers and textures
//
//   GCBF   chunked compression (LZ4 per chunk) around textures and models
//   ZIP    a .bdae model, and a "SPLIT" texture (rgb.ktx + alpha.ktx)
//   KTX    Khronos texture: ETC1 / ETC2 / EAC / DXT / PVRTC / ASTC / raw
//   TGA    a few textures are what their name says
//
// Overdrive City names every texture .tga, whatever is inside. The first
// bytes say which it is, so the extension is never trusted.
#include "gt.h"
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace gt {

namespace {
inline uint16_t r16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t r32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint32_t r32be(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
}

std::string lowerAscii(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

// ================================================================ GCBF
//
//   0   "GCBF"
//   4   u32 version (9 for a texture, larger for models - unused here)
//   8   u32 0
//   12  u32 header size: 16 + 8 per chunk
//   16  per chunk: u32 where its unpacked bytes end, u32 where its packed
//       bytes end in the file (the first chunk starts at the header size)
//   then per chunk:
//   0   "padA"  4 codec, reversed: " 4zL" is "Lz4 "
//   8   u32 packed size   12 u32 unpacked size
//   16  8 bytes checksum  24 u32 unpacked size again, 8 bytes zero
//   36  the packed data
bool isGcbf(const uint8_t* data, size_t len) {
    return len >= 16 && memcmp(data, "GCBF", 4) == 0;
}

bool gcbfDecompress(const uint8_t* data, size_t len, Bytes& out, std::string* error,
                    std::string* info) {
    out.clear();
    if (!isGcbf(data, len)) { if (error) *error = "not a GCBF file"; return false; }
    uint32_t hdr = r32(data + 12);
    if (hdr < 16 || hdr > len || (hdr - 16) % 8) { if (error) *error = "GCBF header size is wrong"; return false; }
    size_t chunks = (hdr - 16) / 8;
    size_t total = chunks ? r32(data + 16 + (chunks - 1) * 8) : 0;
    if (total > (1u << 30)) { if (error) *error = "GCBF says more than 1 GB unpacked"; return false; }
    out.reserve(total);
    size_t cstart = hdr, ustart = 0;
    std::string codecs;
    for (size_t i = 0; i < chunks; ++i) {
        uint32_t uend = r32(data + 16 + i * 8), cend = r32(data + 16 + i * 8 + 4);
        if (cend > len || cend < cstart + 36 || uend < ustart) {
            if (error) *error = "GCBF chunk " + std::to_string(i) + " lies outside the file";
            return false;
        }
        const uint8_t* c = data + cstart;
        uint32_t packed = r32(c + 8), plain = r32(c + 12);
        if (36 + (size_t)packed > cend - cstart || plain != uend - ustart) {
            if (error) *error = "GCBF chunk " + std::to_string(i) + " has inconsistent sizes";
            return false;
        }
        std::string tag((const char*)c + 4, 4);
        if (codecs.find(tag) == std::string::npos) codecs += (codecs.empty() ? "" : ",") + tag;
        if (tag == " 4zL") {
            Bytes block;
            if (!lz4DecompressBlock(c + 36, packed, plain, block) || block.size() != plain) {
                if (error) *error = "LZ4 chunk " + std::to_string(i) + " did not unpack";
                return false;
            }
            out.insert(out.end(), block.begin(), block.end());
        } else if (packed == plain) {
            // a chunk that did not shrink is kept as it is
            out.insert(out.end(), c + 36, c + 36 + plain);
        } else {
            std::string shown = tag;
            std::reverse(shown.begin(), shown.end());
            if (error) *error = "GCBF chunk " + std::to_string(i) + " uses the codec \"" + shown +
                                "\", which G Tool does not decode yet";
            return false;
        }
        cstart = cend;
        ustart = uend;
    }
    if (info) {
        std::string shown = codecs;
        std::reverse(shown.begin(), shown.end());
        char b[96];
        snprintf(b, sizeof(b), "GCBF, %u chunk(s)", (unsigned)chunks);
        *info = std::string(b) + (codecs == " 4zL" ? ", LZ4" : "");
    }
    return true;
}

// ================================================================ ZIP in memory

bool isZip(const uint8_t* data, size_t len) {
    return len >= 30 && data[0] == 'P' && data[1] == 'K' && data[2] == 3 && data[3] == 4;
}

std::vector<ZipMember> zipMembers(const uint8_t* data, size_t len) {
    std::vector<ZipMember> out;
    if (len < 22) return out;
    // the central directory, found from its end record
    size_t eocd = std::string::npos;
    size_t lo = len > 65557 ? len - 65557 : 0;
    for (size_t i = len - 22 + 1; i-- > lo;)
        if (data[i] == 'P' && data[i + 1] == 'K' && data[i + 2] == 5 && data[i + 3] == 6) { eocd = i; break; }
    if (eocd != std::string::npos) {
        uint32_t count = r16(data + eocd + 10);
        uint32_t cdOff = r32(data + eocd + 16);
        size_t p = cdOff;
        for (uint32_t i = 0; i < count && p + 46 <= len; ++i) {
            const uint8_t* h = data + p;
            if (r32(h) != 0x02014b50) break;
            ZipMember m;
            m.method = r16(h + 10);
            m.packedSize = r32(h + 20);
            m.size = r32(h + 24);
            uint32_t nameLen = r16(h + 28), extraLen = r16(h + 30), commentLen = r16(h + 32);
            m.localOffset = r32(h + 42);
            if (p + 46 + nameLen > len) break;
            m.name.assign((const char*)h + 46, nameLen);
            p += 46 + nameLen + extraLen + commentLen;
            if (!m.name.empty() && m.name.back() != '/') out.push_back(std::move(m));
        }
        if (!out.empty()) return out;
    }
    // no central directory (a cut file): walk the local headers
    size_t p = 0;
    while (p + 30 <= len && r32(data + p) == 0x04034b50) {
        const uint8_t* h = data + p;
        ZipMember m;
        m.method = r16(h + 8);
        m.packedSize = r32(h + 18);
        m.size = r32(h + 22);
        uint32_t nameLen = r16(h + 26), extraLen = r16(h + 28);
        m.localOffset = (uint32_t)p;
        if (p + 30 + nameLen > len) break;
        m.name.assign((const char*)h + 30, nameLen);
        p += 30 + nameLen + extraLen + m.packedSize;
        if (!m.name.empty() && m.name.back() != '/') out.push_back(std::move(m));
    }
    return out;
}

bool zipRead(const uint8_t* data, size_t len, const ZipMember& m, Bytes& out) {
    out.clear();
    if ((size_t)m.localOffset + 30 > len || r32(data + m.localOffset) != 0x04034b50) return false;
    const uint8_t* h = data + m.localOffset;
    size_t start = (size_t)m.localOffset + 30 + r16(h + 26) + r16(h + 28);
    if (start + m.packedSize > len) return false;
    if (m.method == 0) { out.assign(data + start, data + start + m.packedSize); return true; }
    if (m.method == 8) return inflateRaw(data + start, m.packedSize, out) && (!m.size || out.size() == m.size);
    return false;
}

bool zipReadNamed(const uint8_t* data, size_t len, const std::string& name, Bytes& out) {
    for (const ZipMember& m : zipMembers(data, len))
        if (lowerAscii(m.name) == lowerAscii(name)) return zipRead(data, len, m, out);
    return false;
}

// ================================================================ TGA

bool looksLikeTga(const uint8_t* d, size_t len) {
    if (len < 18) return false;
    int idLen = d[0], cmapType = d[1], type = d[2], bpp = d[16];
    int w = r16(d + 12), h = r16(d + 14);
    if (cmapType > 1 || w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
    if (!(type == 1 || type == 2 || type == 3 || type == 9 || type == 10 || type == 11)) return false;
    if (!(bpp == 8 || bpp == 15 || bpp == 16 || bpp == 24 || bpp == 32)) return false;
    return 18u + idLen <= len;
}

bool decodeTga(const uint8_t* d, size_t len, Image& out) {
    out = Image();
    if (!looksLikeTga(d, len)) return false;
    int idLen = d[0], cmapType = d[1], type = d[2];
    int cmapFirst = r16(d + 3), cmapLen = r16(d + 5), cmapBits = d[7];
    int w = r16(d + 12), h = r16(d + 14), bpp = d[16], desc = d[17];
    size_t p = 18 + idLen;
    std::vector<uint8_t> palette;            // RGBA
    if (cmapType == 1) {
        int cb = (cmapBits + 7) / 8;
        if (p + (size_t)cmapLen * cb > len) return false;
        palette.resize((size_t)cmapLen * 4);
        for (int i = 0; i < cmapLen; ++i) {
            const uint8_t* s = d + p + (size_t)i * cb;
            uint8_t* t = &palette[(size_t)i * 4];
            if (cb >= 3) { t[0] = s[2]; t[1] = s[1]; t[2] = s[0]; t[3] = cb == 4 ? s[3] : 255; }
            else if (cb == 2) {
                uint16_t v = r16(s);
                t[0] = (uint8_t)(((v >> 10) & 31) * 255 / 31); t[1] = (uint8_t)(((v >> 5) & 31) * 255 / 31);
                t[2] = (uint8_t)((v & 31) * 255 / 31); t[3] = 255;
            } else { t[0] = t[1] = t[2] = s[0]; t[3] = 255; }
        }
        p += (size_t)cmapLen * cb;
    }
    bool rle = type >= 9;
    int base = type & 7;                     // 1 palette, 2 true colour, 3 grey
    int bytes = (bpp + 7) / 8;
    size_t n = (size_t)w * h;
    bool alpha = (base == 2 && bpp == 32) || (base == 1 && !palette.empty());
    int ch = base == 3 && bpp == 8 ? 1 : (alpha ? 4 : 3);
    out.width = w; out.height = h; out.channels = ch;
    out.pixels.assign(n * ch, 255);
    auto put = [&](size_t i, const uint8_t* s) {
        uint8_t* t = &out.pixels[i * ch];
        if (base == 3) {
            t[0] = s[0];
            if (ch > 1) t[1] = t[2] = s[0];
        } else if (base == 1) {
            int idx = bytes == 2 ? r16(s) : s[0];
            idx -= cmapFirst;
            if (idx >= 0 && (size_t)idx * 4 + 3 < palette.size()) memcpy(t, &palette[(size_t)idx * 4], (size_t)ch);
        } else if (bytes >= 3) {
            t[0] = s[2]; t[1] = s[1]; t[2] = s[0];
            if (ch == 4) t[3] = bytes == 4 ? s[3] : 255;
        } else if (bytes == 2) {
            uint16_t v = r16(s);
            t[0] = (uint8_t)(((v >> 10) & 31) * 255 / 31); t[1] = (uint8_t)(((v >> 5) & 31) * 255 / 31);
            t[2] = (uint8_t)((v & 31) * 255 / 31);
        }
    };
    size_t i = 0;
    if (!rle) {
        if (p + n * bytes > len) { out = Image(); return false; }
        for (; i < n; ++i) put(i, d + p + i * bytes);
    } else {
        while (i < n && p < len) {
            uint8_t c = d[p++];
            size_t run = (c & 0x7F) + 1;
            if (c & 0x80) {
                if (p + bytes > len) break;
                for (size_t k = 0; k < run && i < n; ++k) put(i++, d + p);
                p += bytes;
            } else {
                if (p + run * bytes > len) break;
                for (size_t k = 0; k < run && i < n; ++k) put(i++, d + p + k * bytes);
                p += run * bytes;
            }
        }
        if (i < n) { out = Image(); return false; }
    }
    // a Targa is bottom-up unless bit 5 of the descriptor says otherwise
    if (!(desc & 0x20)) flipImageVertically(out);
    if (desc & 0x10) {           // right-to-left: mirror each row
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w / 2; ++x)
                for (int c = 0; c < ch; ++c)
                    std::swap(out.pixels[((size_t)y * w + x) * ch + c],
                              out.pixels[((size_t)y * w + (w - 1 - x)) * ch + c]);
    }
    return true;
}

// ================================================================ KTX

namespace {

struct KtxCodec { uint32_t gl; const char* name; };
const KtxCodec kKtxNames[] = {
    { 0x8D64, "ETC1" }, { 0x9274, "ETC2 RGB" }, { 0x9275, "ETC2 sRGB" },
    { 0x9276, "ETC2 RGB A1" }, { 0x9277, "ETC2 sRGB A1" },
    { 0x9278, "ETC2 RGBA (EAC)" }, { 0x9279, "ETC2 sRGBA (EAC)" },
    { 0x83F0, "DXT1" }, { 0x83F1, "DXT1 A" }, { 0x83F2, "DXT3" }, { 0x83F3, "DXT5" },
    { 0x8C00, "PVRTC 4bpp RGB" }, { 0x8C01, "PVRTC 2bpp RGB" },
    { 0x8C02, "PVRTC 4bpp RGBA" }, { 0x8C03, "PVRTC 2bpp RGBA" },
    { 0x8058, "RGBA8" }, { 0x8051, "RGB8" }, { 0x1908, "RGBA" }, { 0x1907, "RGB" },
    { 0x1909, "Luminance" }, { 0x190A, "Luminance alpha" }, { 0x1906, "Alpha" },
    { 0x8D62, "RGB565" }, { 0x8056, "RGBA4" }, { 0x8057, "RGB5 A1" },
};

std::string ktxCodecName(uint32_t gl) {
    for (const KtxCodec& k : kKtxNames) if (k.gl == gl) return k.name;
    if (gl >= 0x93B0 && gl <= 0x93DD) return "ASTC";
    char b[24];
    snprintf(b, sizeof(b), "GL format 0x%04X", gl);
    return b;
}

// ASTC's GL formats, in order: 4x4, 5x4, 5x5, 6x5, 6x6, 8x5, 8x6, 8x8,
// 10x5, 10x6, 10x8, 10x10, 12x10, 12x12 (0x93B0..; sRGB from 0x93D0)
bool astcBlock(uint32_t gl, int& bw, int& bh) {
    static const int kB[14][2] = { {4,4},{5,4},{5,5},{6,5},{6,6},{8,5},{8,6},{8,8},
                                   {10,5},{10,6},{10,8},{10,10},{12,10},{12,12} };
    int i = -1;
    if (gl >= 0x93B0 && gl <= 0x93BD) i = (int)(gl - 0x93B0);
    else if (gl >= 0x93D0 && gl <= 0x93DD) i = (int)(gl - 0x93D0);
    if (i < 0) return false;
    bw = kB[i][0]; bh = kB[i][1];
    return true;
}

bool decodeEtcData(const uint8_t* d, size_t n, int w, int h, bool alpha, Image& out) {
    return decodeEtcBlocks(d, n, w, h, alpha, out);
}

} // namespace

bool decodeKtx(const uint8_t* data, size_t len, Image& out, std::string* info) {
    out = Image();
    static const uint8_t kId[12] = { 0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n' };
    if (len < 68 || memcmp(data, kId, 12) != 0) return false;
    bool be = r32(data + 12) != 0x04030201;
    auto U = [&](size_t o) { return be ? r32be(data + o) : r32(data + o); };
    uint32_t glType = U(16), glFormat = U(24), glInternal = U(28);
    uint32_t w = U(36), h = U(40), faces = U(52), mips = U(56), kvBytes = U(60);
    (void)faces;
    if (!w || w > 16384 || h > 16384) return false;
    if (!h) h = 1;
    size_t p = 64 + (size_t)kvBytes;
    if (p + 4 > len) return false;
    uint32_t size = U(p);
    p += 4;
    if (p + size > len) size = (uint32_t)(len - p);
    const uint8_t* body = data + p;
    uint32_t codec = glInternal ? glInternal : glFormat;
    if (info) {
        char b[160];
        snprintf(b, sizeof(b), "KTX %s, %u x %u, %u mip level(s)", ktxCodecName(codec).c_str(),
                 w, h, mips ? mips : 1);
        *info = b;
    }
    int W = (int)w, H = (int)h;
    bool ok = false;
    int bw = 0, bh = 0;
    switch (codec) {
    case 0x8D64: case 0x9274: case 0x9275:
        ok = decodeEtcData(body, size, W, H, false, out); break;
    case 0x9276: case 0x9277:     // punch-through alpha: decoded as RGB
        ok = decodeEtcData(body, size, W, H, false, out); break;
    case 0x9278: case 0x9279:
        ok = decodeEtcData(body, size, W, H, true, out); break;
    case 0x83F0: case 0x83F1:
        ok = decodeDxtBlocks(body, size, W, H, 1, out); break;
    case 0x83F2:
        ok = decodeDxtBlocks(body, size, W, H, 3, out); break;
    case 0x83F3:
        ok = decodeDxtBlocks(body, size, W, H, 5, out); break;
    case 0x8C00: case 0x8C02:
        ok = decodePvrtcBlocks(body, size, W, H, false, out); break;
    case 0x8C01: case 0x8C03:
        ok = decodePvrtcBlocks(body, size, W, H, true, out); break;
    default:
        if (astcBlock(codec, bw, bh)) { ok = decodeAstc(body, size, W, H, bw, bh, out); break; }
        // uncompressed: the format and type say the layout
        {
            size_t n = (size_t)W * H;
            uint32_t fmt = glFormat ? glFormat : (codec == 0x8058 ? 0x1908 : codec == 0x8051 ? 0x1907 : 0);
            if (glType == 0x1401 /* UNSIGNED_BYTE */) {
                int ch = fmt == 0x1908 ? 4 : fmt == 0x1907 ? 3 : fmt == 0x190A ? 2 : (fmt == 0x1909 || fmt == 0x1906) ? 1 : 0;
                if (!ch || n * ch > size) break;
                // rows are 4-byte aligned in a KTX
                size_t row = ((size_t)W * ch + 3) & ~(size_t)3;
                if (row * H > size) row = (size_t)W * ch;
                out.width = W; out.height = H;
                out.channels = ch == 2 ? 4 : ch;
                out.pixels.resize(n * out.channels);
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x) {
                        const uint8_t* s = body + (size_t)y * row + (size_t)x * ch;
                        uint8_t* t = &out.pixels[((size_t)y * W + x) * out.channels];
                        if (ch == 2) { t[0] = t[1] = t[2] = s[0]; t[3] = s[1]; }
                        else if (fmt == 0x1906) { t[0] = s[0]; }
                        else memcpy(t, s, (size_t)ch);
                    }
                ok = true;
            } else if (glType == 0x8363 || glType == 0x8033 || glType == 0x8034) {
                // 5-6-5, 4-4-4-4, 5-5-5-1
                if (n * 2 > size) break;
                size_t row = ((size_t)W * 2 + 3) & ~(size_t)3;
                if (row * H > size) row = (size_t)W * 2;
                out.width = W; out.height = H;
                out.channels = glType == 0x8363 ? 3 : 4;
                out.pixels.resize(n * out.channels);
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x) {
                        uint16_t v = r16(body + (size_t)y * row + (size_t)x * 2);
                        uint8_t* t = &out.pixels[((size_t)y * W + x) * out.channels];
                        if (glType == 0x8363) {
                            t[0] = (uint8_t)(((v >> 11) & 31) * 255 / 31);
                            t[1] = (uint8_t)(((v >> 5) & 63) * 255 / 63);
                            t[2] = (uint8_t)((v & 31) * 255 / 31);
                        } else if (glType == 0x8033) {
                            t[0] = (uint8_t)((v >> 12) * 17); t[1] = (uint8_t)(((v >> 8) & 15) * 17);
                            t[2] = (uint8_t)(((v >> 4) & 15) * 17); t[3] = (uint8_t)((v & 15) * 17);
                        } else {
                            t[0] = (uint8_t)(((v >> 11) & 31) * 255 / 31);
                            t[1] = (uint8_t)(((v >> 6) & 31) * 255 / 31);
                            t[2] = (uint8_t)(((v >> 1) & 31) * 255 / 31);
                            t[3] = (v & 1) ? 255 : 0;
                        }
                    }
                ok = true;
            }
        }
        break;
    }
    if (!ok) { out = Image(); return false; }
    return true;
}

// ================================================================ any texture

static bool decodeTextureDepth(const uint8_t* data, size_t len, Image& out, std::string* info, int depth);

// A SPLIT texture: a ZIP of rgb.ktx and alpha.ktx (each usually a GCBF). The
// alpha picture's grey level is the colour picture's alpha.
static bool decodeSplit(const uint8_t* data, size_t len, Image& out, std::string* info, int depth) {
    Bytes rgb, alpha;
    std::string rgbInfo, alphaInfo;
    bool haveRgb = zipReadNamed(data, len, "rgb.ktx", rgb);
    bool haveAlpha = zipReadNamed(data, len, "alpha.ktx", alpha);
    // GT Racing 2's pairs are PVR files
    if (!haveRgb) {
        haveRgb = zipReadNamed(data, len, "rgb.pvr", rgb);
        haveAlpha = zipReadNamed(data, len, "alpha.pvr", alpha);
    }
    if (!haveRgb) {
        // some other picture inside: the first one that decodes
        for (const ZipMember& m : zipMembers(data, len)) {
            Bytes b;
            if (zipRead(data, len, m, b) && decodeTextureDepth(b.data(), b.size(), out, info, depth + 1)) {
                if (info) *info = "ZIP (" + m.name + "): " + *info;
                return true;
            }
        }
        return false;
    }
    if (!decodeTextureDepth(rgb.data(), rgb.size(), out, &rgbInfo, depth + 1)) return false;
    Image a;
    bool merged = haveAlpha && decodeTextureDepth(alpha.data(), alpha.size(), a, &alphaInfo, depth + 1) &&
                  applyEtcAlpha(out, a);
    if (info) *info = "SPLIT texture: colour " + rgbInfo + (merged ? "; alpha " + alphaInfo : "; no alpha");
    return true;
}

// a Windows bitmap: 8 (palette), 24 or 32 bits, not packed
static bool decodeBmp(const uint8_t* d, size_t n, Image& out) {
    if (!d || n < 54 || d[0] != 'B' || d[1] != 'M') return false;
    auto r32 = [&](size_t o) { return (uint32_t)d[o] | (uint32_t)d[o + 1] << 8 | (uint32_t)d[o + 2] << 16 | (uint32_t)d[o + 3] << 24; };
    uint32_t at = r32(10), head = r32(14), bits = d[28] | d[29] << 8, packed = r32(30);
    int w = (int)r32(18), h = (int)r32(22);
    bool down = h < 0;
    if (down) h = -h;
    if (head < 40 || w < 1 || h < 1 || w > 16384 || h > 16384 || !(packed == 0 || (packed == 3 && bits == 32)) ||
        (bits != 8 && bits != 24 && bits != 32))
        return false;
    size_t row = ((size_t)w * bits + 31) / 32 * 4, pal = 14 + (size_t)head;
    if (at > n || row * h > n - at || (bits == 8 && pal + 4 > at)) return false;
    out.width = w; out.height = h; out.channels = bits == 32 ? 4 : 3;
    out.pixels.assign((size_t)w * h * out.channels, 255);
    bool alpha = false;
    for (int y = 0; y < h; ++y) {
        const uint8_t* s = d + at + row * (size_t)(down ? y : h - 1 - y);
        uint8_t* o = &out.pixels[(size_t)y * w * out.channels];
        for (int x = 0; x < w; ++x, o += out.channels) {
            const uint8_t* p = bits == 8 ? d + pal + std::min<size_t>(s[x], (at - pal) / 4 - 1) * 4 : s + x * (bits / 8);
            o[0] = p[2]; o[1] = p[1]; o[2] = p[0];
            if (bits == 32) { o[3] = p[3]; alpha |= p[3] != 0; }
        }
    }
    if (bits == 32 && !alpha) for (size_t i = 3; i < out.pixels.size(); i += 4) out.pixels[i] = 255;
    return true;
}

static bool decodeTextureDepth(const uint8_t* data, size_t len, Image& out, std::string* info, int depth) {
    if (decodeBmp(data, len, out)) {
        if (info) *info = "BMP, " + std::to_string(out.width) + " x " + std::to_string(out.height);
        return true;
    }
    out = Image();
    if (!data || len < 4 || depth > 4) return false;
    if (data[0] == 'C' && decodeCtrTexture(data, len, out, info)) return true;
    out = Image();
    // Asphalt 8's shadow maps (X_shadow_map_square.tga): u32 666, width,
    // height, channels, the pixels as they are
    if (len >= 16 && data[0] == 0x9A && data[1] == 2 && data[2] == 0 && data[3] == 0) {
        uint32_t w, h, ch;
        memcpy(&w, data + 4, 4);
        memcpy(&h, data + 8, 4);
        memcpy(&ch, data + 12, 4);
        if (w && h && w <= 16384 && h <= 16384 && (ch == 1 || ch == 3 || ch == 4) &&
            16 + (uint64_t)w * h * ch <= len) {
            out.width = (int)w;
            out.height = (int)h;
            out.channels = (int)ch;
            out.pixels.assign(data + 16, data + 16 + (size_t)w * h * ch);
            if (info) *info = "Asphalt 8 shadow map";
            return true;
        }
    }
    if (isGcbf(data, len)) {
        Bytes plain;
        std::string err, ginfo;
        if (!gcbfDecompress(data, len, plain, &err, &ginfo)) { if (info) *info = err; return false; }
        std::string inner;
        if (!decodeTextureDepth(plain.data(), plain.size(), out, &inner, depth + 1)) {
            if (info) *info = ginfo + " around an unknown picture";
            return false;
        }
        if (info) *info = inner + " (" + ginfo + ")";
        return true;
    }
    if (len > 8 && memcmp(data, "#LZ4", 4) == 0) {
        // "#LZ4", the unpacked size (u32), one LZ4 block - a KTX inside
        // (Gameloft's later games: Asphalt Street Storm, GT Racing 2)
        uint32_t plainSize = (uint32_t)data[4] | ((uint32_t)data[5] << 8) | ((uint32_t)data[6] << 16) |
                             ((uint32_t)data[7] << 24);
        Bytes plain;
        if (plainSize == 0 || plainSize > (256u << 20) ||
            !lz4DecompressBlock(data + 8, len - 8, plainSize, plain)) {
            if (info) *info = "#LZ4 block that did not unpack";
            return false;
        }
        std::string inner;
        if (!decodeTextureDepth(plain.data(), plain.size(), out, &inner, depth + 1)) {
            if (info) *info = "#LZ4 around an unknown picture";
            return false;
        }
        if (info) *info = inner + " (#LZ4)";
        return true;
    }
    if (isAoPacked(data, len)) {
        // Asphalt Overdrive: LZ4 around a PVR or a Targa
        Bytes plain;
        std::string inner;
        if (!aoUnpack(data, len, plain) || !decodeTextureDepth(plain.data(), plain.size(), out, &inner, depth + 1)) {
            if (info) *info = "Asphalt Overdrive LZ4 around an unknown picture";
            return false;
        }
        if (info) *info = inner + (data[1] == 0x75 ? " (LZMA)" : " (LZ4)");
        return true;
    }
    if (isJetTexture(data, len)) return decodeJetTexture(data, len, out, info);
    if (isA4Rle(data, len)) return decodeA4Rle(data, len, out, info);
    if (isGtrTexture(data, len)) return decodeGtrTexture(data, len, out, info);
    if (isPspBtx(data, len)) return decodePspBtx(data, len, out, info);
    if (isGxt(data, len)) return decodeGxt(data, len, out, info);
    if (isA5Texture(data, len)) return decodeA5Texture(data, len, out, info);
    if (isZip(data, len)) return decodeSplit(data, len, out, info, depth);
    if (len >= 12 && data[0] == 0xAB && data[1] == 'K' && data[2] == 'T' && data[3] == 'X') {
        // Gameloft stores its pictures top-down, the first row being the top
        // of the picture (and v = 0 in the game's UVs); the model reader
        // turns V round instead, so the picture is kept exactly as stored
        return decodeKtx(data, len, out, info);
    }
    if (len >= 8 && memcmp(data, "\x89PNG", 4) == 0) {
        if (info) *info = "PNG";
        return decodePng(data, len, out);
    }
    if (len >= 3 && data[0] == 0xFF && data[1] == 0xD8) {
        if (info) *info = "JPEG";
        return decodeJpeg(data, len, out);
    }
    if (len >= 4 && (memcmp(data, "PVR\x03", 4) == 0 || (len > 48 && memcmp(data + 44, "PVR!", 4) == 0))) {
        if (info) *info = "PVR";
        if (!decodePvrContainer(data, len, out)) return false;
        // kept as stored: the container's own flip flag is applied by
        // decodePvrContainer, and the games' UVs expect the rows as they are
        // (an extra flip here put GT Racing 2's rims and tyres upside down)
        return true;
    }
    if (len >= 4 && memcmp(data, "DDS ", 4) == 0) {
        if (info) *info = "DDS";
        return decodeDdsContainer(data, len, out);
    }
    if (looksLikeTga(data, len) && decodeTga(data, len, out)) {
        if (info) {
            char b[96];
            snprintf(b, sizeof(b), "Targa, %d x %d, %d bit", out.width, out.height, data[16]);
            *info = b;
        }
        return true;
    }
    return false;
}

bool decodeTextureFile(const uint8_t* data, size_t len, Image& out, std::string* info) {
    return decodeTextureDepth(data, len, out, info, 0);
}

// ================================================================ texture references

// "#paint:RRGGBB:path" - a texture whose paint key colour (Asphalt 5's
// magenta) becomes that paint, and its window key (cyan) dark glass
static bool parsePaintRef(const std::string& ref, uint8_t rgb[3], std::string& path) {
    if ((ref.compare(0, 7, "#paint:") != 0 && ref.compare(0, 6, "#tint:") != 0 && ref.compare(0, 7, "#maskr:") != 0 &&
         ref.compare(0, 7, "#maskb:") != 0 && ref.compare(0, 7, "#solid:") != 0 && ref.compare(0, 7, "#farpt:") != 0 &&
         ref.compare(0, 7, "#shade:") != 0 && ref.compare(0, 7, "#cmask:") != 0 &&
         ref.compare(0, 7, "#clear:") != 0 && ref.compare(0, 7, "#occmk:") != 0 && ref.compare(0, 7, "#occmg:") != 0 && ref.compare(0, 7, "#alpha:") != 0 &&
         ref.compare(0, 7, "#multp:") != 0 && ref.compare(0, 7, "#lamps:") != 0) ||
        ref.size() < 15 || ref[13] != ':') return false;
    unsigned v = (unsigned)strtoul(ref.substr(7, 6).c_str(), nullptr, 16);
    rgb[0] = (uint8_t)(v >> 16); rgb[1] = (uint8_t)(v >> 8); rgb[2] = (uint8_t)v;
    path = ref.substr(14);
    return true;
}

// "#tint:RRGGBB:path" - a grey paint picture (Street Storm's body shading)
// multiplied by the paint colour; same layout as #paint (6 + 1 + 6 + 1)
std::string tintTextureRef(const std::string& path, uint32_t rgb) {
    char b[16];
    snprintf(b, sizeof(b), "#tint::%06X:", (unsigned)(rgb & 0xFFFFFF));
    return b + path;
}

// "#maskr:RRGGBB:path" - a channel-packed mask (Street Storm's _Mask): its
// red channel, the shading, in the part's colour
std::string maskTextureRef(const std::string& path, uint32_t rgb) {
    char b[16];
    snprintf(b, sizeof(b), "#maskr:%06X:", (unsigned)(rgb & 0xFFFFFF));
    return b + path;
}

std::string paintTextureRef(const std::string& path, uint32_t rgb) {
    char b[16];
    snprintf(b, sizeof(b), "#paint:%06X:", (unsigned)(rgb & 0xFFFFFF));
    return b + path;
}

bool isLampBlue(const uint8_t* p) { return p[2] > 36 && p[2] > 3 * std::max(p[0], p[1]); }

std::string textureRefPath(const std::string& ref) {
    if (ref.compare(0, 7, "#glass:") == 0) return ref.substr(7);
    {
        uint8_t rgb[3];
        std::string p;
        if (parsePaintRef(ref, rgb, p)) return p;
    }
    std::string name, path;
    Bytes pal;
    if (a4ParsePaletteRef(ref, name, pal, path)) return path;
    return ref;
}

std::string textureRefName(const std::string& ref) {
    std::string name, path;
    Bytes pal;
    if (a4ParsePaletteRef(ref, name, pal, path)) return name;
    std::string stem = stripExtension(baseName(textureRefPath(ref)));
    if (ref.compare(0, 7, "#glass:") == 0) stem += "_glass";
    if (ref.compare(0, 7, "#paint:") == 0 || ref.compare(0, 6, "#tint:") == 0) stem += "_painted";
    if (ref.compare(0, 7, "#maskr:") == 0) stem += "_shaded";
    if (ref.compare(0, 7, "#clear:") == 0) stem += "_tinted";
    if (ref.compare(0, 7, "#shade:") == 0) stem += "_dark";
    if (ref.compare(0, 7, "#multp:") == 0) stem += "_multiply";
    if (ref.compare(0, 7, "#maskb:") == 0 || ref.compare(0, 7, "#farpt:") == 0 || ref.compare(0, 7, "#cmask:") == 0 ||
        ref.compare(0, 7, "#occmk:") == 0 || ref.compare(0, 7, "#occmg:") == 0)
        stem += "_painted";
    return stem;
}

static std::function<bool(const std::string&, Bytes&)>& sideReader() {
    static std::function<bool(const std::string&, Bytes&)> f;
    return f;
}

bool decodeTextureRef(const std::string& ref, const uint8_t* data, size_t len, Image& out, std::string* info) {
    std::string name, path;
    Bytes pal;
    if (a4ParsePaletteRef(ref, name, pal, path) && isA4Rle(data, len))
        return decodeA4Rle(data, len, out, info, pal.data(), pal.size() / 2);
    if (!decodeTextureFile(data, len, out, info)) return false;
    // Overdrive and the Netflix Xtreme keep a picture's transparency in a file
    // beside it (x.tga + x.tga__alpha): without it leaves are solid squares.
    // (A vehicle's is a gloss mask, its look does not want it.)
    if (out.ok() && out.channels != 4 && sideReader()) {
        std::string p = ref.empty() || ref[0] != '#' ? ref : textureRefPath(ref), l = lowerAscii(p), b = baseName(l);
        bool scenery = l.size() > 4 && l.compare(l.size() - 4, 4, ".tga") == 0 && b.compare(0, 4, "car_") != 0 && b.compare(0, 5, "bike_") != 0 &&
                       ref.compare(0, 7, "#solid:") != 0;
        Bytes raw;
        Image a;
        if (scenery && sideReader()(p + "__alpha", raw) && !(raw.size() == len && memcmp(raw.data(), data, len) == 0) &&
            decodeTextureFile(raw.data(), raw.size(), a) && a.ok()) {
            Image rgba = toRgba(out), a4 = toRgba(a);
            for (int y = 0; y < rgba.height; ++y)
                for (int x = 0; x < rgba.width; ++x) {
                    int mx = x * a4.width / rgba.width, my = y * a4.height / rgba.height;
                    rgba.pixels[((size_t)y * rgba.width + x) * 4 + 3] = a4.pixels[((size_t)my * a4.width + mx) * 4];
                }
            out = std::move(rgba);
        }
    }
    applyTextureRef(ref, out);
    return true;
}
void setTextureSideReader(std::function<bool(const std::string& path, Bytes& out)> fn) { sideReader() = std::move(fn); }

void applyTextureRef(const std::string& ref, Image& img) {
    uint8_t paint[3];
    std::string paintPath;
    // Asphalt 8: "#occmk:" the body's shading picture (X_occ), painted where
    // its mask (X_occ_mk, beside it) is red; the rest (decals, trims, the
    // carbon) stays as the picture has it
    // ("#occmg:": the same, the mask's green marking the paint: Asphalt Xtreme)
    if (img.ok() && (ref.compare(0, 7, "#occmk:") == 0 || ref.compare(0, 7, "#occmg:") == 0) && parsePaintRef(ref, paint, paintPath)) {
        const int ch = ref[5] == 'g' ? 1 : 0;
        Image rgba = toRgba(img);
        std::string lp = lowerAscii(paintPath);
        size_t at = lp.rfind("_occ.");
        if (at == std::string::npos) at = lp.rfind("_ooc.");     // (a spelling some cars have)
        Bytes raw;
        Image mk;
        if (at != std::string::npos && sideReader() &&
            sideReader()(paintPath.substr(0, at + 4) + "_mk" + paintPath.substr(at + 4), raw) &&
            decodeTextureFile(raw.data(), raw.size(), mk) && mk.ok()) {
            Image m4 = toRgba(mk);
            for (int y = 0; y < rgba.height; ++y)
                for (int x = 0; x < rgba.width; ++x) {
                    int mx = x * m4.width / rgba.width, my = y * m4.height / rgba.height;
                    int w = m4.pixels[((size_t)my * m4.width + mx) * 4 + ch];
                    uint8_t* p = &rgba.pixels[((size_t)y * rgba.width + x) * 4];
                    for (int c = 0; c < 3; ++c) p[c] = (uint8_t)((p[c] * (255 - w) + p[c] * paint[c] / 255 * w) / 255);
                    p[3] = 255;
                }
        }
        img = std::move(rgba);
        return;
    }
    if (img.ok() && (ref.compare(0, 6, "#tint:") == 0 || ref.compare(0, 7, "#maskr:") == 0) &&
        parsePaintRef(ref, paint, paintPath)) {
        // the grey paint mask's green (its red and blue carry the ETC
        // block noise that showed as pink speckles); a part mask's red
        bool tint = ref.compare(0, 6, "#tint:") == 0;
        int ch = tint ? 1 : 0;
        Image rgba = toRgba(img);
        // a part's mask packs different things in its channels from car to
        // car: the channel that varies most carries the part's shapes, and
        // its range is spread from half to full brightness, so the part
        // shows its detail in its colour and is never black
        int lo = 0, hi = 255;
        if (!tint) {
            size_t n = rgba.pixels.size() / 4, step = std::max<size_t>(1, n / 4096);
            double best = -1;
            for (int c = 0; c < 3; ++c) {
                std::vector<int> v;
                for (size_t i = 0; i < n; i += step) v.push_back(rgba.pixels[i * 4 + c]);
                if (v.empty()) continue;
                std::sort(v.begin(), v.end());
                int a = v[v.size() / 20], b = v[v.size() - 1 - v.size() / 20];
                double mean = 0, var = 0;
                for (int x : v) mean += x;
                mean /= v.size();
                for (int x : v) var += (x - mean) * (x - mean);
                if (var > best) { best = var; ch = c; lo = a; hi = b; }
            }
            if (hi - lo < 24) { lo = 0; hi = 0; }      // flat: the plain colour
        }
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
            int g = rgba.pixels[i + ch];
            if (!tint) g = hi > lo ? 115 + std::min(std::max(g - lo, 0), hi - lo) * 140 / (hi - lo) : 255;
            for (int c = 0; c < 3; ++c) rgba.pixels[i + c] = (uint8_t)(g * paint[c] / 255);
            rgba.pixels[i + 3] = 255;
        }
        img = std::move(rgba);
        return;
    }
    // Asphalt 9: "#maskb:" the paint mask (its blue is the shading) in the paint
    // colour; "#solid:" a picture whose alpha is not transparency; "#farpt:" the
    // far model's picture, its top left quarter the (white) paint
    if (img.ok() && ref.compare(0, 7, "#clear:") == 0 && parsePaintRef(ref, paint, paintPath)) {
        // glass the game draws with its reflections alone (alpha 0): a light
        // tint, so it can be seen; what is darker than that stays as it is
        const int least = 72;
        Image rgba = toRgba(img);
        // a picture that is not glass (mostly opaque: a car's glass named
        // after a parts sheet, the Fenyr's): plain tinted glass instead
        {
            size_t n = rgba.pixels.size() / 4, solid = 0;
            for (size_t i = 0; i < n; i += 7) if (rgba.pixels[i * 4 + 3] > 200) ++solid;
            if (n && solid * 7 * 10 > n * 6) {
                for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
                    for (int c = 0; c < 3; ++c) rgba.pixels[i + c] = paint[c];
                    rgba.pixels[i + 3] = (uint8_t)least;
                }
                img = std::move(rgba);
                return;
            }
        }
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
            uint8_t* p = &rgba.pixels[i];
            if (p[3] >= least) continue;
            for (int c = 0; c < 3; ++c) p[c] = (uint8_t)((p[c] * p[3] + paint[c] * (least - p[3])) / least);
            p[3] = (uint8_t)least;
        }
        img = std::move(rgba);
        return;
    }
    if (img.ok() && ref.compare(0, 7, "#cmask:") == 0 && parsePaintRef(ref, paint, paintPath)) {
        // a sheet with painted parts (the F40's, the Enzo's): the body colour on
        // what is white
        Image rgba = toRgba(img);
        for (int y = 0; y < rgba.height; ++y)
            for (int x = 0; x < rgba.width; ++x) {
                uint8_t* p = &rgba.pixels[((size_t)y * rgba.width + x) * 4];
                int lo = std::min(p[0], std::min(p[1], p[2])), hi = std::max(p[0], std::max(p[1], p[2]));
                if (lo > 120 && hi - lo < 24) for (int c = 0; c < 3; ++c) p[c] = (uint8_t)(p[c] * paint[c] / 255);
                p[3] = 255;
            }
        img = std::move(rgba);
        return;
    }
    // Asphalt 8: "#alpha:" the picture with its transparency from a second
    // file beside it (X_glow.tga + X_glow_alpha.tga: the decals), else from its
    // brightness (a glow, added in the game)
    if (img.ok() && ref.compare(0, 7, "#alpha:") == 0 && parsePaintRef(ref, paint, paintPath)) {
        Image rgba = toRgba(img);
        size_t dot = paintPath.rfind('.');
        std::string ap = dot == std::string::npos ? paintPath + "_alpha" : paintPath.substr(0, dot) + "_alpha" + paintPath.substr(dot);
        Bytes raw;
        Image a;
        if (sideReader() && sideReader()(ap, raw) && decodeTextureFile(raw.data(), raw.size(), a) && a.ok()) {
            Image a4 = toRgba(a);
            for (int y = 0; y < rgba.height; ++y)
                for (int x = 0; x < rgba.width; ++x) {
                    int mx = x * a4.width / rgba.width, my = y * a4.height / rgba.height;
                    rgba.pixels[((size_t)y * rgba.width + x) * 4 + 3] = a4.pixels[((size_t)my * a4.width + mx) * 4];
                }
        } else {
            // no such file: a glow picture, added in the game - its black is clear
            for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4)
                rgba.pixels[i + 3] = std::max(rgba.pixels[i], std::max(rgba.pixels[i + 1], rgba.pixels[i + 2]));
        }
        img = std::move(rgba);
        return;
    }
    // "#multp:" a picture that darkens what is behind it (a level's "Multiply"
    // decals): black, as clear as the picture is bright
    if (img.ok() && ref.compare(0, 7, "#multp:") == 0 && parsePaintRef(ref, paint, paintPath)) {
        Image rgba = toRgba(img);
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
            uint8_t* p = &rgba.pixels[i];
            p[3] = (uint8_t)(255 - (p[0] * 54 + p[1] * 183 + p[2] * 18) / 255);
            p[0] = p[1] = p[2] = 0;
        }
        img = std::move(rgba);
        return;
    }
    if (img.ok() && ref.compare(0, 7, "#shade:") == 0 && parsePaintRef(ref, paint, paintPath)) {
        // the picture in a colour, its transparency kept (a grille's holes)
        Image rgba = toRgba(img);
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4)
            for (int c = 0; c < 3; ++c) rgba.pixels[i + c] = (uint8_t)(rgba.pixels[i + c] * paint[c] / 160 > 255 ? 255 : rgba.pixels[i + c] * paint[c] / 160);
        img = std::move(rgba);
        return;
    }
    if (img.ok() && (ref.compare(0, 7, "#maskb:") == 0 || ref.compare(0, 7, "#solid:") == 0 ||
                     ref.compare(0, 7, "#farpt:") == 0) && parsePaintRef(ref, paint, paintPath)) {
        Image rgba = toRgba(img);
        bool mask = ref[1] == 'm', far = ref[1] == 'f';
        for (int y = 0; y < rgba.height; ++y)
            for (int x = 0; x < rgba.width; ++x) {
                uint8_t* p = &rgba.pixels[((size_t)y * rgba.width + x) * 4];
                if (mask) {
                    int k = 70 + p[2] * 185 / 255;
                    for (int c = 0; c < 3; ++c) p[c] = (uint8_t)(paint[c] * k / 255);
                } else if (far && x < rgba.width / 2 && y < rgba.height / 2) {
                    for (int c = 0; c < 3; ++c) p[c] = (uint8_t)(p[c] * paint[c] / 255);
                }
                p[3] = 255;
            }
        img = std::move(rgba);
        return;
    }
    if (img.ok() && ref.compare(0, 7, "#lamps:") == 0 && parsePaintRef(ref, paint, paintPath)) {
        // Asphalt 6's rear lamps, blue where they are red: red and blue
        // change places in the pure blue
        Image rgba = toRgba(img);
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
            uint8_t* p = &rgba.pixels[i];
            if (isLampBlue(p)) std::swap(p[0], p[2]);
        }
        img = std::move(rgba);
        return;
    }
    if (img.ok() && parsePaintRef(ref, paint, paintPath)) {
        Image rgba = toRgba(img);
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
            uint8_t* p = &rgba.pixels[i];
            int r = p[0], g = p[1], b = p[2];
            if (r > 60 && b > 60 && std::abs(r - b) < 48 && g * 4 < std::min(r, b) * 3) {
                // magenta: (255, 65, 255) the plain paint, darker for the
                // shading, more green for the highlights
                float m = (r + b) * 0.5f / 255.0f;
                float white = std::max(0.0f, (g / 255.0f - 0.255f * m) / std::max(0.05f, m * 0.745f));
                for (int c = 0; c < 3; ++c) {
                    float base = paint[c] * m;
                    p[c] = (uint8_t)std::min(255.0f, base + (255.0f * m - base) * white);
                }
            } else if (r < 48 && b > 150 && g > 110 && g < 215) {
                // cyan: the windows, which the game draws as reflecting glass
                float k = b / 255.0f;
                p[0] = (uint8_t)(28 * k + r * 0.3f);
                p[1] = (uint8_t)(38 * k + (g - 140) * 0.15f + 6);
                p[2] = (uint8_t)(50 * k);
            } else if (std::min(r, b) - g > 14 && b * 5 > r * 3) {
                // where the key meets a seam or a window the picture's
                // packing has mixed them: the magenta in it is paint too
                float mg = std::min(255.0f, (std::min(r, b) - g) * 255.0f / 190.0f);
                float rest[3] = { r - mg, g - mg * 65.0f / 255.0f, b - mg };
                if (rest[2] > 90 && rest[1] > 60) { rest[0] = 20; rest[1] = 30; rest[2] = 40; }     // the window's side
                for (int c = 0; c < 3; ++c) p[c] = (uint8_t)std::max(0.0f, std::min(255.0f, rest[c] + paint[c] * mg / 255.0f));
            }
        }
        img = std::move(rgba);
        return;
    }
    if (ref.compare(0, 7, "#glass:") != 0 || !img.ok()) return;
    // The glass mask: red marks the windows (a dark, see-through tint), blue
    // the clear lenses over the lights (head and tail lights show through
    // them), and what has neither is the rubber seal round them, solid black.
    Image rgba = toRgba(img);
    for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
        uint8_t* p = &rgba.pixels[i];
        float window = p[0] / 255.0f;
        float lens = std::min(1.0f, p[2] / 255.0f * 2.0f) * (1.0f - window);
        float seal = std::max(0.0f, 1.0f - window - lens);
        float r = seal * 18 + window * 52 + lens * 225;
        float g = seal * 18 + window * 62 + lens * 228;
        float b = seal * 20 + window * 72 + lens * 232;
        float a = seal * 255 + window * 96 + lens * 26;
        p[0] = (uint8_t)std::min(255.0f, r);
        p[1] = (uint8_t)std::min(255.0f, g);
        p[2] = (uint8_t)std::min(255.0f, b);
        p[3] = (uint8_t)std::min(255.0f, a);
    }
    img = std::move(rgba);
}

// ================================================================ names

std::string classifyByName(const std::string& name) {
    std::string e = extensionOf(name);
    if (e == "bdae" || e == "obj" || e == "vobj" || e == "bg" || e == "mesh" || e == "model" ||
        e == "track" || e == "pig" || e == "jmodel" || e == "jcol" || e == "ugt" || e == "jtrack" || isCtrModelPath(name) || isClaraLevelPath(name)) return "model";
    if (e == "tga" || e == "ktx" || e == "png" || e == "jpg" || e == "jpeg" || e == "pvr" ||
        e == "dds" || e == "bmp" || e == "rle" || e == "tex" || e == "tga__alpha" || e == "jtex" || e == "btx" || e == "gxt" ||
        e == "ctex" || e == "ctpk" || e == "bctex")
        return "texture";
    if (e == "tx" || e == "json" || e == "xml" || e == "txt" || e == "ini" || e == "xtra" ||
        e == "lua" || e == "csv" || e == "cfg" || e == "trk" || e == "p" || e == "rc" || e == "trf" ||
        e == "tab" || e == "bin" || e == "plist" || e == "strings" || e == "lvc" || e == "glsl" || e == "nfo" ||
        e == "dae" || e == "texmap" || e == "filemap")
        return "data";
    if (e == "mov" || e == "m4v" || e == "mp4" || e == "3gp" || e == "wav" || e == "mp3" || e == "m4a" ||
        e == "aac" || e == "caf" || e == "ogg")
        return "media";
    return "other";
}

std::string exportStem(const std::string& path) {
    // "x.tga__alpha" (Asphalt Overdrive's alpha planes) would land on x.png
    if (lowerAscii(extensionOf(path)) == "tga__alpha") return stripExtension(path) + "_alpha";
    return stripExtension(path);
}

std::vector<std::string> textureLeafVariants(const std::string& leaf) {
    std::vector<std::string> out;
    std::string e = lowerAscii(extensionOf(leaf));
    if (e != "tga" && e != "png" && e != "dds") return out;
    std::string stem = stripExtension(leaf);
    for (const char* v : { ".NOPVR.tga", ".PVRTC4.tga", ".PVRTC2.tga", ".ETC.tga", ".ETC1.tga", ".pvr", ".ktx", ".png", ".tex" })
        out.push_back(stem + v);
    return out;
}

bool isModelPath(const std::string& p) {
    return extensionOf(p) == "bdae" || isA4ModelPath(p) || isGtrModelPath(p) || isAoModelPath(p) || isClaraLevelPath(p) || isJetModelPath(p) || isJetCollisionPath(p) || isJetTrackPath(p) || isUgtModelPath(p) || isCtrModelPath(p);
}
bool isTexturePath(const std::string& p) { return classifyByName(p) == "texture"; }

std::vector<std::string> formatsFor(const std::string& assetPath) {
    if (isModelPath(assetPath)) return { "fbx", "obj", "glb" };
    if (isTexturePath(assetPath)) return { "png", "jpg", "bmp", "tga", "dds" };
    return {};
}

bool encodeImageAs(const Image& img, const std::string& format, Bytes& out) {
    out.clear();
    if (!img.ok()) return false;
    if (format == "png") out = encodePng(img);
    else if (format == "jpg") out = encodeJpeg(img, 92);
    else if (format == "bmp") out = encodeBmp(img);
    else if (format == "tga") out = encodeTga(img);
    else if (format == "dds") {
        // uncompressed 32-bit A8R8G8B8, which every DDS reader opens and
        // which loses nothing of the decoded picture
        Image rgba = toRgba(img);
        out.assign(128, 0);
        auto put = [&](size_t off, uint32_t v) { memcpy(out.data() + off, &v, 4); };
        memcpy(out.data(), "DDS ", 4);
        put(4, 124);
        put(8, 0x1 | 0x2 | 0x4 | 0x8 | 0x1000);           // caps, height, width, pitch, pixel format
        put(12, (uint32_t)rgba.height);
        put(16, (uint32_t)rgba.width);
        put(20, (uint32_t)rgba.width * 4);
        put(28, 1);
        put(76, 32);
        put(80, 0x40 | 0x1);                               // RGB with alpha
        put(88, 32);
        put(92, 0x00FF0000); put(96, 0x0000FF00); put(100, 0x000000FF); put(104, 0xFF000000);
        put(108, 0x1000);
        size_t at = out.size();
        out.resize(at + rgba.pixels.size());
        for (size_t i = 0; i + 3 < rgba.pixels.size(); i += 4) {
            out[at + i] = rgba.pixels[i + 2]; out[at + i + 1] = rgba.pixels[i + 1];
            out[at + i + 2] = rgba.pixels[i]; out[at + i + 3] = rgba.pixels[i + 3];
        }
    }
    return !out.empty();
}

// What an asset is for the quick filters: "car", "track", "music", "sound",
// "movie", "shader", "data", or "" (none of these). By its kind, its
// extension and the words in its path, as the games name things.
std::string assetCategory(const std::string& path, const std::string& kind) {
    std::string l = lowerAscii(path);
    std::string ext = extensionOf(l);
    std::string leaf = baseName(l);
    auto has = [&](const char* k) { return l.find(k) != std::string::npos; };
    auto leafHas = [&](const char* k) { return leaf.find(k) != std::string::npos; };
    auto starts = [&](const char* k) { return leaf.compare(0, strlen(k), k) == 0; };
    for (const char* e : { "glsl", "hlsl", "fs", "vs", "fsh", "vsh", "xsh", "cg", "fx", "shader", "jshader", "gx" })
        if (ext == e) return "shader";
    if (has("shaders.jpk/") || has("/shaders/")) return "shader";
    if (kind == "data") return "data";
    if (isClaraLevelPath(path) || isJetTrackPath(path)) return "track";
    if (kind == "media" || ext == "mpc" || ext == "mp3" || ext == "m4a" || ext == "ogg") {
        if (ext == "mp4" || ext == "mov" || ext == "m4v" || ext == "3gp") return "movie";
        // (Asphalt 8 keeps its sounds.jpk in a folder named music_pack)
        if (leafHas("music") || has("music.jpk/") || has("/music/") || has("music.voxdata") || has("bgm") || starts("m_") ||
            ext == "m4a" || ext == "mp3")
            return "music";
        return "sound";
    }
    if (ext == "vxvs" || ext == "voxpack" || ext == "voxarch" || ext == "xmlsound" || ext == "vxn") return "sound";
    if (kind != "model" && kind != "texture") return "";
    // effects and logos: neither; a track's pack, props, decorations and the
    // pieces named by their city first (a traffic light is not a car)
    if (starts("fx_") || leafHas("logo") || leafHas("particle") || starts("unlit") || starts("forward_") || starts("deferred_")) return "";
    if (has("mde.pack/") || leafHas("prop") || leafHas("_deco") || leafHas("levelshape") || leafHas("traffic_light") ||
        leafHas("trafficlight") || leafHas("traffic_sign") || leafHas("trafficsign") || leafHas("traffic_cone"))
        return "track";
    for (const char* c : { "ny_", "newyork", "paris_", "par_", "london", "ldn", "tokyo", "tok_", "alp_", "alps", "nev_", "sfo_",
                           "gen_", "arc_", "osk_", "him_", "ice_", "chn_", "arx_", "ftt_", "ten_", "pat_", "spc_", "guy_",
                           "sub_", "dub_", "san_", "bar_", "gar_", "ber_", "ven_", "mon_", "rio_", "trn_", "t20", "grg_" })
        if (starts(c)) return "track";
    // a car by its make, the start of its name (Asphalt 6 / 7:
    // "AstonMartin_One77_2010", Street Storm: "Porsche_911_GT3_RS_Body_0")
    {
        static const char* const makes[] = { "acura", "alfa", "aston", "audi", "bentley", "bmw", "bugatti", "buick", "bxr", "cadillac",
            "canam", "caterham", "chevrolet", "chevy", "chrysler", "citroen", "dodge", "ducati", "ferrari", "fiat", "ford", "gumpert",
            "hennessey", "honda", "hummer", "hyundai", "infiniti", "jaguar", "jeep", "kawasaki", "koenigsegg", "ktm", "lamborghini",
            "lancia", "lexus", "lotus", "lykan", "maserati", "mazda", "mclaren", "mercedes", "mitsubishi", "mosler", "nissan", "nio_",
            "pagani", "peugeot", "pininfarina", "pontiac", "porsche", "renault", "rimac", "saleen", "shelby", "spania", "subaru",
            "suzuki", "tesla", "toyota", "tvr", "venturi", "volkswagen", "vw_", "wmotors", "w_motors", "yamaha", "zenvo", "arash",
            "arrinera", "devel", "dmc_", "faraday", "genty", "ultima", "techrules", "tushek", "naran", "cizeta", "vencer", "savage",
            "ajlani", "apollo", "icona", "kepler", "marussia", "brabus", "glickenhaus", "datsun", "delorean", "polaris", "harley",
            "mv_agusta", "aprilia", "triumph", "smart_", "mini_", "tata", "noble", "ruf_", "morgan", "equus", "fordzilla", "w70",
            "zonda", "veyron", "agera", "regera", "jesko", "huracan", "aventador", "chiron" };
        size_t s = l.rfind('/');
        std::string lf = s == std::string::npos ? l : l.substr(s + 1);
        if (lf.compare(0, 4, "car_") == 0) lf = lf.substr(4);
        for (const char* mk : makes)
            if (lf.compare(0, strlen(mk), mk) == 0) return "car";
    }
    // a car (or bike, truck, the traffic): their packs and names
    for (const char* k : { "car_", "_car_", "_car.", "cars/", "/car", "bike_", "vehicle", "traffic", "truck", "wheel", "tyre", "tire",
                           "mdc.pack/", "security_", "cartga", "license", "licence", "carpaint", "_body", "body_", "rims" })
        if (has(k)) return "car";
    // Street Storm's car packs: Car_high.zip / Car_tex_high.zip, the cities aside
    static const char* const cities[] = { "newyork", "paris", "london", "tokyo", "shanghai", "rome", "moscow", "dubai", "rio",
                                          "nevada", "iceland", "alps", "alp_", "barcelona", "venice", "monaco", "cairo", "guiana",
                                          "tenerife", "patagonia", "berlin", "beijing", "chn_", "arx_", "ftt_", "ten_", "pat_",
                                          "tok_", "spc_", "guy_", "sub_", "ice_", "dub_", "nev_", "san_", "bar_", "ldn", "gar_",
                                          "ber_", "ven_", "mon_", "himalaya", "him_", "osk_", "arc_", "gen_", "miami", "havana",
                                          "dallas", "barcelona", "lagunaseca", "nurburg", "montreal", "lakecomo", "cote", "desert",
                                          "forest", "swamp", "oval", "sahara", "scotland", "kenya", "caribbean", "greenland" };
    bool city = false;
    for (const char* c : cities) if (has(c)) { city = true; break; }
    for (const char* k : { "track", "level", "mde.pack/", "_area", "area_", "terrain", "skybox", "skydome", "building",
                           "prop_", "_prop", "road", "minimap", "lightmap", "lm.pack/", "prb.pack/", "tracktga", "scene",
                           "environment", "vegetation", "tree", "fence", "barrier", "billboard", "ad_", "cubemap" })
        if (has(k)) city = true;
    if (city) return "track";
    if ((has("_high.") || has("_medium.") || has("_low.") || has("_vlow.") || has("_tex_")) &&
        (has(".zip/") || has(".dat/")))
        return "car";
    return "";
}

// A file that is a piece of a car or track rather than the thing itself: a
// lower detail level, the reflection / shadow / collision helpers, a wheel
// part, a cut-scene camera. The quick filters list the things themselves.
bool isSubPartFile(const std::string& path) {
    std::string l = lowerAscii(stripExtension(baseName(path)));
    // Street Storm's car packs (X_high.zip / .dat): the car is X_body_0, the rest its pieces
    {
        std::string lp = lowerAscii(path);
        for (const char* pk : { "_high.zip/", "_high.dat/", "_medium.zip/", "_medium.dat/", "_low.zip/", "_low.dat/", "_vlow.zip/", "_vlow.dat/" })
            if (lp.find(pk) != std::string::npos && lp.find("newyork") == std::string::npos && lp.find("paris") == std::string::npos)
                return l.find("body_0") == std::string::npos;
    }
    auto ends = [&](const char* k) { size_t n = strlen(k); return l.size() > n && l.compare(l.size() - n, n, k) == 0; };
    auto has = [&](const char* k) { return l.find(k) != std::string::npos; };
    for (const char* k : { "_low", "_vlow", "_rfx", "_refl", "_shadow", "_lod1", "_lod2", "_lod3", "_lod4", "_collision", "_col",
                           "boundingbox", "velocitymask", "_velocity", "_refection", "_reflection", "_body_1", "_body_2", "_body_3", "_eleron_1", "_eleron_2" })
        if (ends(k)) return true;
    for (const char* k : { "_wheel_", "wheel_", "_rim", "_tire", "_tyre", "_disk", "_etrier", "_caliper", "_lod2_", "_lod3_",
                           "camera", "dummy", "_bones", "velocity", "eleron", "breakdisk", "brakedisk" })
        if (has(k)) return true;
    return false;
}

std::string assetText(const std::string& assetPath, const uint8_t* d, size_t len) {
    (void)assetPath;
    if (!d || !len) return std::string();
    // a PS Vita / PSP param.sfo: "\0PSF", u32 version, u32 key table, u32 data
    // table, u32 entries; per entry { u16 key; u16 format (0x0204 text,
    // 0x0404 number); u32 length; u32 room; u32 data offset }
    if (len >= 20 && memcmp(d, "\0PSF", 4) == 0) {
        auto r32 = [&](size_t o) { return (uint32_t)d[o] | (uint32_t)d[o + 1] << 8 | (uint32_t)d[o + 2] << 16 | (uint32_t)d[o + 3] << 24; };
        uint32_t keys = r32(8), data = r32(12), n = r32(16);
        std::string out = "PlayStation param.sfo (the game's title and IDs):\r\n";
        for (uint32_t i = 0; i < n && 20 + (size_t)i * 16 + 16 <= len; ++i) {
            const uint8_t* e = d + 20 + (size_t)i * 16;
            size_t ko = keys + (size_t)(e[0] | e[1] << 8), dl = r32(20 + (size_t)i * 16 + 4), dof = data + r32(20 + (size_t)i * 16 + 12);
            uint16_t fmt = (uint16_t)(e[2] | e[3] << 8);
            if (ko >= len || dof + dl > len) continue;
            std::string key((const char*)d + ko, strnlen((const char*)d + ko, len - ko));
            std::string val;
            if (fmt == 0x0404 && dl >= 4) val = std::to_string(r32(dof));
            else val.assign((const char*)d + dof, strnlen((const char*)d + dof, dl));
            out += key + " = " + val + "\r\n";
        }
        return out;
    }
    // Street Storm packs its .json and .csv in "#LZ4" + size + LZ4 block
    if (len > 12 && memcmp(d, "#LZ4", 4) == 0) {
        uint32_t plain;
        memcpy(&plain, d + 4, 4);
        Bytes out;
        if (plain < (64u << 20) && lz4DecompressBlock(d + 8, len - 8, plain, out) && out.size() == plain && plain) {
            std::string t = assetText(assetPath, out.data(), out.size());
            if (!t.empty()) return "(#LZ4-packed text, " + std::to_string(plain) + " bytes unpacked)\r\n\r\n" + t;
        }
    }
    size_t n = std::min<size_t>(len, 4096), bad = 0;
    for (size_t i = 0; i < n; ++i) {
        uint8_t c = d[i];
        if (c < 9 || (c > 13 && c < 32)) ++bad;
    }
    if (bad * 50 > n) return std::string();
    std::string s;
    s.reserve(len + len / 16);
    for (size_t i = 0; i < len; ++i) {
        char c = (char)d[i];
        if (c == '\n' && (i == 0 || d[i - 1] != '\r')) s += '\r';
        s += c;
    }
    return s;
}

} // namespace gt
