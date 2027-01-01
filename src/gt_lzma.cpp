// gt_lzma.cpp - an LZMA decoder (the "LZMA alone" stream), written after
// Igor Pavlov's public-domain LZMA specification. Asphalt Overdrive packs its
// menu pictures with it.
#include "gt.h"
#include <cstring>
#include <vector>

namespace gt {

namespace {

const int kNumBitModelTotalBits = 11, kNumMoveBits = 5;
const uint32_t kBitModelTotal = 1u << kNumBitModelTotalBits;
typedef uint16_t Prob;
const Prob kProbInit = kBitModelTotal / 2;

struct RangeDec {
    const uint8_t* in;
    size_t n, p = 0;
    uint32_t range = 0xFFFFFFFF, code = 0;
    bool bad = false;
    uint8_t byte() { if (p >= n) { bad = true; return 0; } return in[p++]; }
    bool init() {
        if (byte() != 0) bad = true;
        for (int i = 0; i < 4; ++i) code = (code << 8) | byte();
        if (code == range) bad = true;
        return !bad;
    }
    void normalize() {
        if (range < (1u << 24)) { range <<= 8; code = (code << 8) | byte(); }
    }
    uint32_t direct(unsigned num) {
        uint32_t res = 0;
        do {
            range >>= 1;
            code -= range;
            uint32_t t = 0u - (code >> 31);
            code += range & t;
            if (code == range) bad = true;
            normalize();
            res <<= 1;
            res += t + 1;
        } while (--num);
        return res;
    }
    unsigned bit(Prob* prob) {
        unsigned v = *prob;
        uint32_t bound = (range >> kNumBitModelTotalBits) * v;
        unsigned symbol;
        if (code < bound) {
            v += (kBitModelTotal - v) >> kNumMoveBits;
            range = bound;
            symbol = 0;
        } else {
            v -= v >> kNumMoveBits;
            code -= bound;
            range -= bound;
            symbol = 1;
        }
        *prob = (Prob)v;
        normalize();
        return symbol;
    }
};

unsigned treeDecode(Prob* probs, unsigned numBits, RangeDec& rc) {
    unsigned m = 1;
    for (unsigned i = 0; i < numBits; ++i) m = (m << 1) + rc.bit(&probs[m]);
    return m - (1u << numBits);
}
unsigned treeReverse(Prob* probs, unsigned numBits, RangeDec& rc) {
    unsigned m = 1, sym = 0;
    for (unsigned i = 0; i < numBits; ++i) {
        unsigned b = rc.bit(&probs[m]);
        m = (m << 1) + b;
        sym |= b << i;
    }
    return sym;
}

struct LenDec {
    Prob choice = kProbInit, choice2 = kProbInit;
    Prob low[16][1 << 3], mid[16][1 << 3], high[1 << 8];
    LenDec() {
        for (auto& a : low) for (Prob& p : a) p = kProbInit;
        for (auto& a : mid) for (Prob& p : a) p = kProbInit;
        for (Prob& p : high) p = kProbInit;
    }
    unsigned decode(RangeDec& rc, unsigned posState) {
        if (!rc.bit(&choice)) return treeDecode(low[posState], 3, rc);
        if (!rc.bit(&choice2)) return 8 + treeDecode(mid[posState], 3, rc);
        return 16 + treeDecode(high, 8, rc);
    }
};

} // namespace

bool lzmaAloneDecode(const uint8_t* data, size_t len, Bytes& out, size_t expected) {
    out.clear();
    if (len < 13) return false;
    unsigned d = data[0];
    if (d >= 9 * 5 * 5) return false;
    unsigned lc = d % 9, lp = (d / 9) % 5, pb = d / 45;
    uint32_t dictSize = (uint32_t)data[1] | ((uint32_t)data[2] << 8) | ((uint32_t)data[3] << 16) | ((uint32_t)data[4] << 24);
    uint64_t unpackSize = 0;
    bool sizeKnown = false;
    for (int i = 0; i < 8; ++i) {
        if (data[5 + i] != 0xFF) sizeKnown = true;
        unpackSize |= (uint64_t)data[5 + i] << (8 * i);
    }
    if (!sizeKnown) unpackSize = expected;
    if (unpackSize > (512u << 20)) return false;
    if (dictSize < (1u << 12)) dictSize = 1u << 12;
    out.reserve((size_t)unpackSize);

    RangeDec rc{ data + 13, len - 13 };
    if (!rc.init()) return false;
    std::vector<Prob> lit((size_t)0x300 << (lc + lp), kProbInit);
    Prob isMatch[12 << 4], isRep[12], isRepG0[12], isRepG1[12], isRepG2[12], isRep0Long[12 << 4];
    Prob posSlot[4][1 << 6], posDec[1 + 128 - 14], align[1 << 4];
    for (Prob& p : isMatch) p = kProbInit;
    for (Prob& p : isRep0Long) p = kProbInit;
    for (int i = 0; i < 12; ++i) isRep[i] = isRepG0[i] = isRepG1[i] = isRepG2[i] = kProbInit;
    for (auto& a : posSlot) for (Prob& p : a) p = kProbInit;
    for (Prob& p : posDec) p = kProbInit;
    for (Prob& p : align) p = kProbInit;
    LenDec lenDec, repLenDec;
    uint32_t rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
    unsigned state = 0;
    const unsigned pbMask = (1u << pb) - 1, lpMask = (1u << lp) - 1;
    auto at = [&](size_t dist) -> uint8_t { return out[out.size() - dist]; };
    while (out.size() < unpackSize) {
        if (rc.bad) return false;
        unsigned posState = (unsigned)out.size() & pbMask;
        if (!rc.bit(&isMatch[(state << 4) + posState])) {
            // a literal
            unsigned prev = out.empty() ? 0 : out.back();
            unsigned litState = (((unsigned)out.size() & lpMask) << lc) + (prev >> (8 - lc));
            Prob* probs = &lit[(size_t)0x300 * litState];
            unsigned sym = 1;
            if (state >= 7 && rep0 < out.size()) {
                unsigned matchByte = at(rep0 + 1);
                do {
                    unsigned matchBit = (matchByte >> 7) & 1;
                    matchByte <<= 1;
                    unsigned b = rc.bit(&probs[((1 + matchBit) << 8) + sym]);
                    sym = (sym << 1) | b;
                    if (matchBit != b) break;
                } while (sym < 0x100);
            }
            while (sym < 0x100) sym = (sym << 1) | rc.bit(&probs[sym]);
            out.push_back((uint8_t)(sym - 0x100));
            state = state < 4 ? 0 : (state < 10 ? state - 3 : state - 6);
            continue;
        }
        unsigned len2;
        if (rc.bit(&isRep[state])) {
            if (out.empty()) return false;
            if (!rc.bit(&isRepG0[state])) {
                if (!rc.bit(&isRep0Long[(state << 4) + posState])) {
                    state = state < 7 ? 9 : 11;
                    out.push_back(at(rep0 + 1));
                    continue;
                }
            } else {
                uint32_t dist;
                if (!rc.bit(&isRepG1[state])) dist = rep1;
                else {
                    if (!rc.bit(&isRepG2[state])) dist = rep2;
                    else { dist = rep3; rep3 = rep2; }
                    rep2 = rep1;
                }
                rep1 = rep0;
                rep0 = dist;
            }
            len2 = repLenDec.decode(rc, posState);
            state = state < 7 ? 8 : 11;
        } else {
            rep3 = rep2;
            rep2 = rep1;
            rep1 = rep0;
            len2 = lenDec.decode(rc, posState);
            state = state < 7 ? 7 : 10;
            // the distance
            unsigned lenState = len2 < 3 ? len2 : 3;
            unsigned slot = treeDecode(posSlot[lenState], 6, rc);
            if (slot < 4) rep0 = slot;
            else {
                unsigned numDirect = (slot >> 1) - 1;
                uint32_t dist = (2 | (slot & 1)) << numDirect;
                if (slot < 14) dist += treeReverse(posDec + dist - slot, numDirect, rc);
                else {
                    dist += rc.direct(numDirect - 4) << 4;
                    dist += treeReverse(align, 4, rc);
                }
                rep0 = dist;
            }
            if (rep0 == 0xFFFFFFFF) break;          // the end marker
            if (rep0 >= dictSize || rep0 >= out.size()) return false;
        }
        len2 += 2;
        if (rep0 >= out.size()) return false;
        for (unsigned i = 0; i < len2 && out.size() < unpackSize; ++i) out.push_back(at(rep0 + 1));
    }
    return out.size() == unpackSize;
}

} // namespace gt
