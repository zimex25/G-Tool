// gt_core.cpp - file helpers, LZ4, DEFLATE in and out, CRC (from Monkey Tool)
#include "gt.h"

#include <cstring>
#include <cstdio>
#include <algorithm>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <direct.h>
#else
#  include <dlfcn.h>
#  include <sys/stat.h>
#  include <sys/types.h>
#endif

namespace gt {

// ================================================================ utility

#ifdef _WIN32
// past Windows' 260 characters (an export deep in a game's folders): the full
// path with the \\?\ prefix, which has no such limit
static std::wstring longPathW(const std::wstring& w) {
    if (w.size() < 240 || w.compare(0, 4, L"\\\\?\\") == 0) return w;
    std::vector<wchar_t> full(32768);
    DWORD k = GetFullPathNameW(w.c_str(), (DWORD)full.size(), full.data(), nullptr);
    if (k == 0 || k >= full.size()) return w;
    std::wstring f(full.data(), k);
    for (wchar_t& c : f) if (c == L'/') c = L'\\';
    return f.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + f.substr(2) : L"\\\\?\\" + f;
}
#endif

// Paths are UTF-8 throughout the tool. On Windows, fopen reads a narrow path
// in the ANSI code page instead, so a folder with a Polish, German or any
// other non-ASCII letter in its name could not be opened; the wide call takes
// the path as it really is.
FILE* openFile(const std::string& path, const char* mode) {
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), (int)path.size(), nullptr, 0);
    std::wstring w(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, path.c_str(), (int)path.size(), &w[0], n);
    std::wstring m;
    for (const char* c = mode; *c; ++c) m += (wchar_t)*c;
    w = longPathW(w);

    FILE* f = n > 0 ? _wfopen(w.c_str(), m.c_str()) : nullptr;
    return f ? f : fopen(path.c_str(), mode);      // a path that is ANSI after all
#else
    return fopen(path.c_str(), mode);
#endif
}

bool readFile(const std::string& path, Bytes& out) {
    FILE* f = openFile(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return false; }
    out.resize((size_t)n);
    size_t rd = n ? fread(out.data(), 1, (size_t)n, f) : 0;
    fclose(f);
    out.resize(rd);
    return true;
}

size_t fileSizeOf(const std::string& path) {
    FILE* f = openFile(path, "rb");
    if (!f) return 0;
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    long long n = (long long)_ftelli64(f);
#else
    fseeko(f, 0, SEEK_END);
    long long n = (long long)ftello(f);
#endif
    fclose(f);
    return n > 0 ? (size_t)n : 0;
}

static void makeOneDir(const std::string& d) {
    if (d.empty()) return;
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, d.c_str(), (int)d.size(), nullptr, 0);
    if (n > 0) {
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, d.c_str(), (int)d.size(), &w[0], n);
        if (_wmkdir(longPathW(w).c_str()) == 0) return;
    }
    _mkdir(d.c_str());
#else
    mkdir(d.c_str(), 0775);
#endif
}

void makeDirsFor(const std::string& filePath) {
    std::string cur;
    for (size_t i = 0; i < filePath.size(); ++i) {
        char c = filePath[i];
        if (c == '/' || c == '\\') {
            if (!cur.empty() && cur != "." && !(cur.size() == 2 && cur[1] == ':'))
                makeOneDir(cur);
        }
        cur.push_back(c);
    }
}

bool writeFile(const std::string& path, const uint8_t* data, size_t len) {
    makeDirsFor(path);
    FILE* f = openFile(path, "wb");
    if (!f) return false;
    if (len) fwrite(data, 1, len, f);
    fclose(f);
    return true;
}
bool writeFile(const std::string& path, const Bytes& d) {
    return writeFile(path, d.data(), d.size());
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    char last = a[a.size() - 1];
    if (last == '/' || last == '\\') return a + b;
#ifdef _WIN32
    return a + "\\" + b;
#else
    return a + "/" + b;
#endif
}

std::string extensionOf(const std::string& p) {
    size_t dot = p.find_last_of('.');
    size_t slash = p.find_last_of("/\\");
    if (dot == std::string::npos) return "";
    if (slash != std::string::npos && dot < slash) return "";
    std::string e = p.substr(dot + 1);
    for (auto& c : e) c = (char)tolower((unsigned char)c);
    return e;
}

std::string stripExtension(const std::string& p) {
    size_t dot = p.find_last_of('.');
    size_t slash = p.find_last_of("/\\");
    if (dot == std::string::npos) return p;
    if (slash != std::string::npos && dot < slash) return p;
    return p.substr(0, dot);
}

std::string baseName(const std::string& p) {
    size_t slash = p.find_last_of("/\\");
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

// ================================================================ LZ4
// Block format (no frame): what each chunk of a Gameloft GCBF holds.
bool lz4DecompressBlock(const uint8_t* src, size_t n, size_t expected, Bytes& out) {
    out.clear();
    out.reserve(expected);
    size_t i = 0;
    while (i < n) {
        uint8_t t = src[i++];
        size_t lit = t >> 4;
        if (lit == 15) {
            uint8_t b;
            do { if (i >= n) return false; b = src[i++]; lit += b; } while (b == 255);
        }
        if (i + lit > n) return false;
        out.insert(out.end(), src + i, src + i + lit);
        i += lit;
        if (i >= n) break;                      // the last sequence has no match
        if (i + 2 > n) return false;
        size_t off = src[i] | (src[i + 1] << 8);
        i += 2;
        if (off == 0 || off > out.size()) return false;
        size_t ml = t & 15;
        if (ml == 15) {
            uint8_t b;
            do { if (i >= n) return false; b = src[i++]; ml += b; } while (b == 255);
        }
        ml += 4;
        if (out.size() + ml > expected + 64 && expected) return false;
        size_t from = out.size() - off;
        for (size_t k = 0; k < ml; ++k) out.push_back(out[from + k]);
    }
    return !expected || out.size() == expected;
}

// ================================================================ inflate
// Straightforward RFC1951 implementation.

namespace {

struct BitReader {
    const uint8_t* src;
    size_t len;
    size_t pos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;
    bool error = false;

    BitReader(const uint8_t* s, size_t l) : src(s), len(l) {}

    int getBit() {
        if (bitCount == 0) {
            if (pos >= len) { error = true; return 0; }
            bitBuf = src[pos++];
            bitCount = 8;
        }
        int b = bitBuf & 1;
        bitBuf >>= 1;
        bitCount--;
        return b;
    }
    uint32_t getBits(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) v |= (uint32_t)getBit() << i;
        return v;
    }
    void alignByte() { bitCount = 0; bitBuf = 0; }
};

// Canonical Huffman decoder
struct Huffman {
    // counts[i] = number of codes of length i; symbols sorted by code
    std::vector<uint16_t> counts;
    std::vector<uint16_t> symbols;

    void build(const uint8_t* lengths, int n) {
        counts.assign(16, 0);
        for (int i = 0; i < n; ++i) counts[lengths[i]]++;
        counts[0] = 0;
        std::vector<uint16_t> offs(16, 0);
        for (int i = 1; i < 16; ++i) offs[i] = offs[i - 1] + counts[i - 1];
        symbols.assign(n, 0);
        for (int i = 0; i < n; ++i)
            if (lengths[i]) symbols[offs[lengths[i]]++] = (uint16_t)i;
    }

    int decode(BitReader& br) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; ++len) {
            code |= br.getBit();
            if (br.error) return -1;
            int count = counts[len];
            if (code - first < count) return symbols[index + (code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

const uint16_t kLenBase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,
                               67,83,99,115,131,163,195,227,258};
const uint8_t  kLenExtra[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
const uint16_t kDistBase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
                                1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
const uint8_t  kDistExtra[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

bool inflateBlockData(BitReader& br, const Huffman& lit, const Huffman& dist, Bytes& out) {
    for (;;) {
        int sym = lit.decode(br);
        if (sym < 0) return false;
        if (sym < 256) {
            out.push_back((uint8_t)sym);
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            int length = kLenBase[sym] + (int)br.getBits(kLenExtra[sym]);
            int dsym = dist.decode(br);
            if (dsym < 0 || dsym >= 30) return false;
            int d = kDistBase[dsym] + (int)br.getBits(kDistExtra[dsym]);
            if ((size_t)d > out.size()) return false;
            size_t start = out.size() - d;
            for (int i = 0; i < length; ++i) out.push_back(out[start + i]);
        }
        if (br.error) return false;
    }
}

void buildFixedTrees(Huffman& lit, Huffman& dist) {
    uint8_t l[288];
    for (int i = 0; i < 144; ++i) l[i] = 8;
    for (int i = 144; i < 256; ++i) l[i] = 9;
    for (int i = 256; i < 280; ++i) l[i] = 7;
    for (int i = 280; i < 288; ++i) l[i] = 8;
    lit.build(l, 288);
    uint8_t d[30];
    for (int i = 0; i < 30; ++i) d[i] = 5;
    dist.build(d, 30);
}

bool readDynamicTrees(BitReader& br, Huffman& lit, Huffman& dist) {
    int hlit = (int)br.getBits(5) + 257;
    int hdist = (int)br.getBits(5) + 1;
    int hclen = (int)br.getBits(4) + 4;
    static const int order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    uint8_t clen[19] = {0};
    for (int i = 0; i < hclen; ++i) clen[order[i]] = (uint8_t)br.getBits(3);
    Huffman cl;
    cl.build(clen, 19);

    std::vector<uint8_t> lengths(hlit + hdist, 0);
    int i = 0;
    while (i < hlit + hdist) {
        int sym = cl.decode(br);
        if (sym < 0) return false;
        if (sym < 16) {
            lengths[i++] = (uint8_t)sym;
        } else if (sym == 16) {
            if (i == 0) return false;
            uint8_t prev = lengths[i - 1];
            int rep = 3 + (int)br.getBits(2);
            while (rep-- && i < hlit + hdist) lengths[i++] = prev;
        } else if (sym == 17) {
            int rep = 3 + (int)br.getBits(3);
            while (rep-- && i < hlit + hdist) lengths[i++] = 0;
        } else {
            int rep = 11 + (int)br.getBits(7);
            while (rep-- && i < hlit + hdist) lengths[i++] = 0;
        }
        if (br.error) return false;
    }
    lit.build(lengths.data(), hlit);
    dist.build(lengths.data() + hlit, hdist);
    return true;
}

} // namespace

bool inflateRaw(const uint8_t* src, size_t srcLen, Bytes& out, size_t* consumed) {
    BitReader br(src, srcLen);
    for (;;) {
        int final = br.getBit();
        int type = (int)br.getBits(2);
        if (br.error) return false;
        if (type == 0) {
            br.alignByte();
            if (br.pos + 4 > br.len) return false;
            uint16_t len = (uint16_t)(src[br.pos] | (src[br.pos + 1] << 8));
            br.pos += 4;
            if (br.pos + len > br.len) return false;
            out.insert(out.end(), src + br.pos, src + br.pos + len);
            br.pos += len;
        } else if (type == 1) {
            Huffman lit, dist;
            buildFixedTrees(lit, dist);
            if (!inflateBlockData(br, lit, dist, out)) return false;
        } else if (type == 2) {
            Huffman lit, dist;
            if (!readDynamicTrees(br, lit, dist)) return false;
            if (!inflateBlockData(br, lit, dist, out)) return false;
        } else {
            return false;
        }
        if (final) break;
    }
    if (consumed) {
        // round up to the next whole byte
        *consumed = br.pos;
    }
    return true;
}

bool inflateZlib(const uint8_t* src, size_t srcLen, Bytes& out, size_t* consumed) {
    if (srcLen < 2) return false;
    size_t used = 0;
    if (!inflateRaw(src + 2, srcLen - 2, out, &used)) return false;
    if (consumed) *consumed = used + 2 + 4;  // header + adler32
    return true;
}

bool inflateGzip(const uint8_t* src, size_t srcLen, Bytes& out, size_t* consumed) {
    if (srcLen < 18) return false;
    if (src[0] != 0x1f || src[1] != 0x8b || src[2] != 8) return false;
    uint8_t flg = src[3];
    size_t p = 10;
    if (flg & 4) {                       // FEXTRA
        if (p + 2 > srcLen) return false;
        uint16_t xlen = (uint16_t)(src[p] | (src[p + 1] << 8));
        p += 2 + xlen;
    }
    if (flg & 8)  { while (p < srcLen && src[p]) p++; p++; }   // FNAME
    if (flg & 16) { while (p < srcLen && src[p]) p++; p++; }   // FCOMMENT
    if (flg & 2)  { p += 2; }                                  // FHCRC
    if (p >= srcLen) return false;
    size_t used = 0;
    if (!inflateRaw(src + p, srcLen - p, out, &used)) return false;
    if (consumed) *consumed = p + used + 8;  // + crc32 + isize
    return true;
}

// ================================================================ deflate

namespace {

struct BitWriter {
    Bytes& out;
    uint32_t acc = 0;
    int n = 0;
    explicit BitWriter(Bytes& o) : out(o) {}
    void bits(uint32_t v, int count) {          // LSB first
        acc |= v << n;
        n += count;
        while (n >= 8) { out.push_back((uint8_t)acc); acc >>= 8; n -= 8; }
    }
    void huff(uint32_t code, int len) {         // Huffman codes go MSB first
        uint32_t r = 0;
        for (int i = 0; i < len; ++i) r |= ((code >> i) & 1) << (len - 1 - i);
        bits(r, len);
    }
    void flush() { if (n > 0) { out.push_back((uint8_t)acc); acc = 0; n = 0; } }
};

void fixedLiteral(BitWriter& w, int sym) {
    if (sym < 144)      w.huff(0x30 + sym, 8);
    else if (sym < 256) w.huff(0x190 + sym - 144, 9);
    else if (sym < 280) w.huff(sym - 256, 7);
    else                w.huff(0xC0 + sym - 280, 8);
}

const uint16_t kDfLenBase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,
                               67,83,99,115,131,163,195,227,258};
const uint8_t kDfLenExtra[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
const uint16_t kDfDistBase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
                                1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
const uint8_t kDfDistExtra[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

void writeMatch(BitWriter& w, int len, int dist) {
    int li = 28;
    while (li > 0 && kDfLenBase[li] > len) --li;
    fixedLiteral(w, 257 + li);
    if (kDfLenExtra[li]) w.bits((uint32_t)(len - kDfLenBase[li]), kDfLenExtra[li]);
    int di = 29;
    while (di > 0 && kDfDistBase[di] > dist) --di;
    w.huff((uint32_t)di, 5);
    if (kDfDistExtra[di]) w.bits((uint32_t)(dist - kDfDistBase[di]), kDfDistExtra[di]);
}

} // namespace

Bytes deflateRaw(const uint8_t* src, size_t len) {
    Bytes out;
    out.reserve(len / 2 + 64);
    BitWriter w(out);
    const size_t kWindow = 32768, kHashSize = 1 << 15;
    const int kMaxChain = 48;
    std::vector<int32_t> head(kHashSize, -1), prev(len ? len : 1, -1);
    auto hash3 = [&](size_t i) {
        return ((uint32_t)src[i] * 506832829u ^ (uint32_t)src[i + 1] * 2654435761u ^
                (uint32_t)src[i + 2] * 40503u) & (kHashSize - 1);
    };
    // one final block with the fixed codes; a block may be any length
    w.bits(1, 1);
    w.bits(1, 2);
    size_t i = 0;
    auto insert = [&](size_t at) {
        if (at + 2 >= len) return;
        uint32_t h = hash3(at);
        prev[at] = head[h];
        head[h] = (int32_t)at;
    };
    auto longest = [&](size_t at, int& bestDist) {
        int best = 0;
        if (at + 2 >= len) return 0;
        int32_t c = head[hash3(at)];
        int chain = kMaxChain;
        size_t maxLen = std::min<size_t>(258, len - at);
        while (c >= 0 && chain-- > 0 && at - (size_t)c <= kWindow) {
            const uint8_t* a = src + c;
            const uint8_t* b = src + at;
            if (a[best] == b[best]) {
                size_t l = 0;
                while (l < maxLen && a[l] == b[l]) ++l;
                if ((int)l > best) {
                    best = (int)l;
                    bestDist = (int)(at - (size_t)c);
                    if (l == maxLen) break;
                }
            }
            c = prev[c];
        }
        return best >= 3 ? best : 0;
    };
    while (i < len) {
        int dist = 0;
        int l = longest(i, dist);
        if (l) {
            // one step of lazy matching: a longer match one byte on wins
            int dist2 = 0;
            insert(i);
            int l2 = (i + 1 < len) ? longest(i + 1, dist2) : 0;
            if (l2 > l + 1) {
                fixedLiteral(w, src[i]);
                ++i;
                continue;
            }
            writeMatch(w, l, dist);
            for (size_t k = 1; k < (size_t)l; ++k) insert(i + k);
            i += (size_t)l;
        } else {
            fixedLiteral(w, src[i]);
            insert(i);
            ++i;
        }
    }
    fixedLiteral(w, 256);
    w.flush();
    return out;
}

static uint32_t adler32Of(const uint8_t* d, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) { a = (a + d[i]) % 65521; b = (b + a) % 65521; }
    return (b << 16) | a;
}

uint32_t crc32Of(const uint8_t* d, size_t n) {
    // built once; a function-local static is thread-safe
    struct Table { uint32_t v[256]; Table() {
        for (uint32_t k = 0; k < 256; ++k) {
            uint32_t c = k;
            for (int j = 0; j < 8; ++j) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            v[k] = c;
        }
    } };
    static const Table t;
    const uint32_t* table = t.v;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ d[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

Bytes zlibCompress(const uint8_t* src, size_t len) {
    Bytes out = { 0x78, 0x9C };
    Bytes body = deflateRaw(src, len);
    out.insert(out.end(), body.begin(), body.end());
    uint32_t a = adler32Of(src, len);
    for (int k = 3; k >= 0; --k) out.push_back((uint8_t)(a >> (8 * k)));
    return out;
}

Bytes gzipCompress(const uint8_t* src, size_t len) {
    Bytes out = { 0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 0x0B };
    Bytes body = deflateRaw(src, len);
    out.insert(out.end(), body.begin(), body.end());
    uint32_t c = crc32Of(src, len);
    for (int k = 0; k < 4; ++k) out.push_back((uint8_t)(c >> (8 * k)));
    uint32_t n = (uint32_t)len;
    for (int k = 0; k < 4; ++k) out.push_back((uint8_t)(n >> (8 * k)));
    return out;
}

} // namespace gt
