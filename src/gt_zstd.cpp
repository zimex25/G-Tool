// gt_zstd.cpp - Zstandard (RFC 8878) frames, decoded
//
// Asphalt 9's textures and models are packed with today's zstd. (Asphalt
// Xtreme's v0.6 frames are another format; third_party/zstd reads those.)
// No dictionaries: the game uses none.
#include "gt.h"
#include <cstring>
#include <algorithm>

namespace gt {
namespace {

int highBit(uint32_t v) { int n = -1; while (v) { v >>= 1; ++n; } return n; }

// bits read from the end of a buffer towards its start
struct BackBits {
    const uint8_t* d = nullptr;
    size_t n = 0;
    int64_t pos = 0;      // bits left; negative once read past the start
    bool init(const uint8_t* src, size_t len) {
        if (!len || !src[len - 1]) return false;
        d = src; n = len;
        pos = (int64_t)(len - 1) * 8 + highBit(src[len - 1]);
        return true;
    }
    uint32_t read(int bits) {
        if (bits <= 0) return 0;
        pos -= bits;
        int64_t at = pos;
        int take = bits, lift = 0;
        if (at < 0) { lift = (int)std::min<int64_t>(-at, bits); take = bits - lift; at = 0; }
        if (take <= 0) return 0;
        size_t b = (size_t)(at >> 3);
        uint64_t v = 0;
        size_t have = b < n ? std::min<size_t>(8, n - b) : 0;
        memcpy(&v, d + b, have);
        v = (v >> (at & 7)) & ((1ull << take) - 1);
        return (uint32_t)(v << lift);
    }
};

struct FseEntry { uint16_t base; uint8_t sym, bits; };
struct FseTable {
    int log = 0;
    std::vector<FseEntry> t;
    bool ok() const { return !t.empty(); }
};

bool buildFse(const int16_t* norm, int count, int log, FseTable& out) {
    int size = 1 << log;
    out.log = log;
    out.t.assign(size, FseEntry{ 0, 0, 0 });
    std::vector<uint16_t> desc(count, 0);
    int high = size;
    for (int s = 0; s < count; ++s)
        if (norm[s] == -1) {
            if (high <= 0) return false;
            out.t[--high].sym = (uint8_t)s;
            desc[s] = 1;
        }
    int step = (size >> 1) + (size >> 3) + 3, mask = size - 1, p = 0;
    for (int s = 0; s < count; ++s) {
        if (norm[s] <= 0) continue;
        desc[s] = (uint16_t)norm[s];
        for (int i = 0; i < norm[s]; ++i) {
            out.t[p].sym = (uint8_t)s;
            do { p = (p + step) & mask; } while (p >= high);
        }
    }
    if (p != 0) return false;
    for (int i = 0; i < size; ++i) {
        uint16_t next = desc[out.t[i].sym]++;
        if (!next) return false;
        int b = log - highBit(next);
        out.t[i].bits = (uint8_t)b;
        out.t[i].base = (uint16_t)(((uint32_t)next << b) - size);
    }
    return true;
}

// an FSE table's description; the bytes it took, 0 when it is not one
size_t readFse(const uint8_t* s, size_t n, int maxLog, int maxSym, FseTable& out) {
    size_t bit = 0, total = n * 8;
    auto peek = [&](int k) {
        uint32_t v = 0;
        for (int i = 0; i < k; ++i)
            if (bit + i < total) v |= (uint32_t)((s[(bit + i) >> 3] >> ((bit + i) & 7)) & 1) << i;
        return v;
    };
    if (n < 1) return 0;
    int log = (int)peek(4) + 5;
    bit += 4;
    if (log > maxLog) return 0;
    int remaining = 1 << log, sym = 0;
    int16_t norm[256] = {};
    while (remaining > 0 && sym <= maxSym) {
        int bits = highBit((uint32_t)remaining + 1) + 1;
        uint32_t v = peek(bits);
        uint32_t lower = (1u << (bits - 1)) - 1;
        uint32_t thr = (1u << bits) - 1 - (uint32_t)(remaining + 1);
        if ((v & lower) < thr) { bit += bits - 1; v &= lower; }
        else { bit += bits; if (v > lower) v -= thr; }
        int pr = (int)v - 1;
        remaining -= pr < 0 ? -pr : pr;
        norm[sym++] = (int16_t)pr;
        if (pr == 0)
            for (;;) {
                uint32_t r = peek(2);
                bit += 2;
                sym += (int)r;
                if (r != 3 || sym > maxSym) break;
            }
        if (bit > total) return 0;
    }
    if (remaining != 0 || sym > maxSym + 1) return 0;
    if (!buildFse(norm, sym, log, out)) return 0;
    return (bit + 7) / 8;
}

struct HufTable {
    int maxBits = 0;
    std::vector<uint8_t> sym, bits;
    bool ok() const { return maxBits > 0; }
};

size_t readHuf(const uint8_t* s, size_t n, HufTable& out) {
    if (n < 1) return 0;
    uint8_t w[256] = {};
    int count = 0;
    size_t used;
    uint8_t h = s[0];
    if (h >= 128) {
        count = h - 127;
        size_t bytes = (size_t)(count + 1) / 2;
        if (1 + bytes > n) return 0;
        for (int i = 0; i < count; ++i) w[i] = i & 1 ? (s[1 + i / 2] & 15) : (s[1 + i / 2] >> 4);
        used = 1 + bytes;
    } else {
        if (1 + (size_t)h > n || !h) return 0;
        FseTable f;
        size_t k = readFse(s + 1, h, 7, 255, f);
        if (!k || k >= h) return 0;
        BackBits b;
        if (!b.init(s + 1 + k, h - k)) return 0;
        uint32_t s1 = b.read(f.log), s2 = b.read(f.log);
        for (;;) {
            if (count >= 254) return 0;
            w[count++] = f.t[s1].sym;
            s1 = f.t[s1].base + b.read(f.t[s1].bits);
            if (b.pos < 0) { w[count++] = f.t[s2].sym; break; }
            if (count >= 254) return 0;
            w[count++] = f.t[s2].sym;
            s2 = f.t[s2].base + b.read(f.t[s2].bits);
            if (b.pos < 0) { w[count++] = f.t[s1].sym; break; }
        }
        used = 1 + (size_t)h;
    }
    uint32_t sum = 0;
    for (int i = 0; i < count; ++i) {
        if (w[i] > 13) return 0;
        if (w[i]) sum += 1u << (w[i] - 1);
    }
    if (!sum || count > 255) return 0;
    int maxBits = highBit(sum) + 1;
    uint32_t left = (1u << maxBits) - sum;
    if (maxBits > 13 || (left & (left - 1))) return 0;
    w[count++] = (uint8_t)(highBit(left) + 1);
    uint32_t cnt[16] = {}, at[16] = {};
    uint8_t len[256] = {};
    for (int i = 0; i < count; ++i) {
        len[i] = w[i] ? (uint8_t)(maxBits + 1 - w[i]) : 0;
        if (len[i]) ++cnt[len[i]];
    }
    out.maxBits = maxBits;
    out.sym.assign((size_t)1 << maxBits, 0);
    out.bits.assign((size_t)1 << maxBits, 0);
    at[maxBits] = 0;
    for (int i = maxBits; i >= 1; --i) at[i - 1] = at[i] + cnt[i] * (1u << (maxBits - i));
    if (at[0] != (1u << maxBits)) { out.maxBits = 0; return 0; }
    for (int i = 0; i < count; ++i) {
        if (!len[i]) continue;
        uint32_t span = 1u << (maxBits - len[i]);
        memset(out.sym.data() + at[len[i]], i, span);
        memset(out.bits.data() + at[len[i]], len[i], span);
        at[len[i]] += span;
    }
    return used;
}

bool hufStream(const HufTable& h, const uint8_t* s, size_t n, uint8_t* dst, size_t want) {
    BackBits b;
    if (!b.init(s, n)) return false;
    uint32_t mask = (1u << h.maxBits) - 1, st = b.read(h.maxBits);
    size_t o = 0;
    while (b.pos > -h.maxBits) {
        if (o >= want) return false;
        dst[o++] = h.sym[st];
        int k = h.bits[st];
        st = ((st << k) + b.read(k)) & mask;
    }
    return o == want && b.pos == -h.maxBits;
}

const int16_t kLL[36] = { 4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1 };
const int16_t kOF[29] = { 1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1 };
const int16_t kML[53] = { 1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                          1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1 };
const uint32_t kLLBase[36] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 20, 22, 24, 28, 32, 40, 48, 64, 128,
                               256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536 };
const uint8_t kLLBits[36] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12,
                              13, 14, 15, 16 };
const uint32_t kMLBase[53] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28,
                               29, 30, 31, 32, 33, 34, 35, 37, 39, 41, 43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051,
                               4099, 8195, 16387, 32771, 65539 };
const uint8_t kMLBits[53] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                              1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };

struct FrameState {
    HufTable huf;
    FseTable ll, of, ml;
    uint32_t rep[3] = { 1, 4, 8 };
};

bool seqTable(int mode, const uint8_t*& s, const uint8_t* e, const int16_t* def, int defCount, int defLog, int maxLog,
              int maxSym, FseTable& t) {
    if (mode == 0) return buildFse(def, defCount, defLog, t);
    if (mode == 1) {
        if (s >= e || *s > maxSym) return false;
        t.log = 0;
        t.t.assign(1, FseEntry{ 0, *s++, 0 });
        return true;
    }
    if (mode == 2) {
        size_t k = readFse(s, (size_t)(e - s), maxLog, maxSym, t);
        s += k;
        return k != 0;
    }
    return t.ok();      // the table before
}

bool decodeBlock(const uint8_t* s, size_t n, FrameState& fs, Bytes& out, size_t frameStart, size_t limit) {
    const uint8_t* e = s + n;
    if (n < 1) return false;
    // the literals
    int type = s[0] & 3, sf = (s[0] >> 2) & 3;
    Bytes lit;
    if (type <= 1) {
        size_t size, hd;
        if ((sf & 1) == 0) { size = s[0] >> 3; hd = 1; }
        else if (sf == 1) { if (n < 2) return false; size = (s[0] >> 4) | ((size_t)s[1] << 4); hd = 2; }
        else { if (n < 3) return false; size = (s[0] >> 4) | ((size_t)s[1] << 4) | ((size_t)s[2] << 12); hd = 3; }
        if (size > (128u << 10)) return false;
        s += hd;
        if (type == 0) {
            if ((size_t)(e - s) < size) return false;
            lit.assign(s, s + size);
            s += size;
        } else {
            if (s >= e) return false;
            lit.assign(size, *s++);
        }
    } else {
        size_t hd = sf <= 1 ? 3 : sf == 2 ? 4 : 5;
        int bits = sf <= 1 ? 10 : sf == 2 ? 14 : 18;
        if (n < hd) return false;
        uint64_t v = 0;
        for (size_t i = 0; i < hd; ++i) v |= (uint64_t)s[i] << (8 * i);
        v >>= 4;
        size_t size = (size_t)(v & ((1u << bits) - 1)), comp = (size_t)((v >> bits) & ((1u << bits) - 1));
        s += hd;
        if ((size_t)(e - s) < comp || size > (128u << 10)) return false;
        const uint8_t* ls = s;
        size_t ln = comp;
        s += comp;
        if (type == 2) {
            size_t k = readHuf(ls, ln, fs.huf);
            if (!k) return false;
            ls += k; ln -= k;
        }
        if (!fs.huf.ok()) return false;
        lit.resize(size);
        if (sf == 0) {
            if (!hufStream(fs.huf, ls, ln, lit.data(), size)) return false;
        } else {
            if (ln < 6) return false;
            size_t a = ls[0] | (ls[1] << 8), b = ls[2] | (ls[3] << 8), c = ls[4] | (ls[5] << 8);
            if (6 + a + b + c > ln) return false;
            size_t d = ln - 6 - a - b - c, q = (size + 3) / 4;
            if (q * 3 > size) return false;
            const uint8_t* p = ls + 6;
            if (!hufStream(fs.huf, p, a, lit.data(), q) || !hufStream(fs.huf, p + a, b, lit.data() + q, q) ||
                !hufStream(fs.huf, p + a + b, c, lit.data() + 2 * q, q) ||
                !hufStream(fs.huf, p + a + b + c, d, lit.data() + 3 * q, size - 3 * q))
                return false;
        }
    }
    // the sequences
    if (s >= e) return false;
    size_t count = *s++;
    if (count >= 128) {
        if (count < 255) { if (s >= e) return false; count = ((count - 128) << 8) + *s++; }
        else { if (e - s < 2) return false; count = s[0] + ((size_t)s[1] << 8) + 0x7F00; s += 2; }
    }
    size_t lp = 0;
    if (count) {
        if (s >= e) return false;
        uint8_t modes = *s++;
        if (!seqTable(modes >> 6, s, e, kLL, 36, 6, 9, 35, fs.ll) ||
            !seqTable((modes >> 4) & 3, s, e, kOF, 29, 5, 8, 31, fs.of) ||
            !seqTable((modes >> 2) & 3, s, e, kML, 53, 6, 9, 52, fs.ml))
            return false;
        BackBits b;
        if (!b.init(s, (size_t)(e - s))) return false;
        uint32_t sl = b.read(fs.ll.log), so = b.read(fs.of.log), sm = b.read(fs.ml.log);
        for (size_t i = 0; i < count; ++i) {
            int oc = fs.of.t[so].sym, lc = fs.ll.t[sl].sym, mc = fs.ml.t[sm].sym;
            if (oc > 31 || lc > 35 || mc > 52) return false;
            uint32_t ov = (1u << oc) + b.read(oc);
            uint32_t ml = kMLBase[mc] + b.read(kMLBits[mc]);
            uint32_t ll = kLLBase[lc] + b.read(kLLBits[lc]);
            if (b.pos < 0) return false;
            if (i + 1 < count) {
                sl = fs.ll.t[sl].base + b.read(fs.ll.t[sl].bits);
                sm = fs.ml.t[sm].base + b.read(fs.ml.t[sm].bits);
                so = fs.of.t[so].base + b.read(fs.of.t[so].bits);
            }
            uint32_t off;
            if (ov > 3) {
                off = ov - 3;
                fs.rep[2] = fs.rep[1]; fs.rep[1] = fs.rep[0]; fs.rep[0] = off;
            } else {
                uint32_t k = ov - 1 + (ll == 0 ? 1 : 0);
                if (k == 0) off = fs.rep[0];
                else {
                    off = k == 3 ? fs.rep[0] - 1 : fs.rep[k];
                    if (k > 1) fs.rep[2] = fs.rep[1];
                    fs.rep[1] = fs.rep[0];
                    fs.rep[0] = off;
                }
            }
            if (lp + ll > lit.size() || out.size() + ll + ml > limit) return false;
            out.insert(out.end(), lit.begin() + lp, lit.begin() + lp + ll);
            lp += ll;
            if (!off || off > out.size() - frameStart) return false;
            size_t at = out.size();
            out.resize(at + ml);
            uint8_t* w = out.data() + at;
            const uint8_t* r = w - off;
            if (off >= ml) memcpy(w, r, ml);
            else for (uint32_t k = 0; k < ml; ++k) w[k] = r[k];
        }
    }
    if (out.size() + (lit.size() - lp) > limit) return false;
    out.insert(out.end(), lit.begin() + lp, lit.end());
    return true;
}

} // namespace

bool isZstd(const uint8_t* d, size_t n) {
    return d && n >= 6 && d[0] == 0x28 && d[1] == 0xB5 && d[2] == 0x2F && d[3] == 0xFD;
}

bool zstdDecompress(const uint8_t* d, size_t n, size_t expected, Bytes& out) {
    out.clear();
    const size_t limit = expected ? expected : ((size_t)512 << 20);
    if (expected) out.reserve(expected);
    size_t p = 0;
    bool any = false;
    while (p + 5 <= n) {
        uint32_t magic;
        memcpy(&magic, d + p, 4);
        if ((magic & 0xFFFFFFF0u) == 0x184D2A50u) {     // a skippable frame
            if (p + 8 > n) return false;
            uint32_t k;
            memcpy(&k, d + p + 4, 4);
            if (k > n - p - 8) return false;
            p += 8 + (size_t)k;
            continue;
        }
        if (magic != 0xFD2FB528u) return false;
        uint8_t f = d[p + 4];
        p += 5;
        bool single = (f >> 5) & 1, check = (f >> 2) & 1;
        static const int kDict[4] = { 0, 1, 2, 4 }, kFcs[4] = { 0, 2, 4, 8 };
        size_t hd = (single ? 0 : 1) + kDict[f & 3] + ((f >> 6) == 0 ? (single ? 1 : 0) : kFcs[f >> 6]);
        if (p + hd > n) return false;
        p += hd;
        FrameState fs;
        size_t start = out.size();
        for (;;) {
            if (p + 3 > n) return false;
            uint32_t bh = d[p] | (d[p + 1] << 8) | ((uint32_t)d[p + 2] << 16);
            p += 3;
            bool last = bh & 1;
            int type = (bh >> 1) & 3;
            size_t size = bh >> 3;
            if (type == 0) {
                if (p + size > n || out.size() + size > limit) return false;
                out.insert(out.end(), d + p, d + p + size);
                p += size;
            } else if (type == 1) {
                if (p >= n || out.size() + size > limit) return false;
                out.insert(out.end(), size, d[p++]);
            } else if (type == 2) {
                if (p + size > n || !decodeBlock(d + p, size, fs, out, start, limit)) return false;
                p += size;
            } else return false;
            if (last) break;
        }
        if (check) p += 4;
        any = true;
    }
    return any && (!expected || out.size() == expected);
}

} // namespace gt
