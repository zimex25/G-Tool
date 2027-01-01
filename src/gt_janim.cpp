// gt_janim.cpp - Asphalt 9's animations (.janim, "\x89janx")
//
// The shell is known: u8 0x89, 6 letters, u32, u16, u16, u8 count, then per
// block u32, u32 packed, u32 plain, a zstd frame. What is inside a block is
// not described anywhere, so nothing is taken on trust: a track counts only
// when its name is one (u32 length, letters XOR 0xAB, as in the models), its
// key times rise, and its turns are turns (length 1). Anything else is
// reported as it is, not played wrongly.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace gt {
namespace {
uint32_t u32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
float f32(const uint8_t* p) { float f; memcpy(&f, p, 4); return f; }

struct Name { size_t at, end; std::string s; };
std::vector<Name> namesIn(const Bytes& b) {
    std::vector<Name> out;
    for (size_t o = 0; o + 6 <= b.size();) {
        const uint32_t l = u32(&b[o]);
        bool ok = l >= 2 && l <= 128 && o + 4 + l <= b.size();
        std::string s;
        for (uint32_t i = 0; ok && i < l; ++i) {
            const char c = (char)(b[o + 4 + i] ^ 0xAB);
            ok = isalnum((unsigned char)c) || strchr("_-. :|/()[]#", c);
            if (ok && !c) ok = false;
            s += c;
        }
        if (ok) { out.push_back({ o, o + 4 + l, s }); o += 4 + l; }
        else ++o;
    }
    return out;
}

// keys at `o`: `step` bytes from one time to the next
bool risingTimes(const Bytes& b, size_t o, size_t n, size_t step, std::vector<float>& t) {
    t.clear();
    if (n < 2 || n > 100000 || o + (n - 1) * step + 4 > b.size()) return false;
    for (size_t i = 0; i < n; ++i) {
        const float f = f32(&b[o + i * step]);
        if (!(f >= 0 && f < 3600) || (f != 0 && f < 1e-6f) || (i && f <= t.back())) return false;
        t.push_back(f);
    }
    return t[0] < 1;
}
// comps values a key as floats, or a turn as 4 signed 16-bit numbers (comps = -4)
bool values(const Bytes& b, size_t o, size_t n, size_t step, int comps, std::vector<float>& v) {
    const size_t size = comps == -4 ? 8 : 4 * (size_t)comps;
    v.clear();
    if (o + (n - 1) * step + size > b.size()) return false;
    const int c = std::abs(comps);
    for (size_t i = 0; i < n; ++i) {
        float l = 0;
        for (int k = 0; k < c; ++k) {
            const float f = comps == -4 ? (int16_t)u16(&b[o + i * step + 2 * k]) / 32767.0f : f32(&b[o + i * step + 4 * k]);
            if (!std::isfinite(f) || std::fabs(f) > 1e5f || (comps > 0 && f != 0 && std::fabs(f) < 1e-20f)) return false;
            l += f * f;
            v.push_back(f);
        }
        if (c == 4 && std::fabs(l - 1) > 2e-3f) return false;
    }
    return true;
}
}  // namespace

bool isJetAnimation(const uint8_t* d, size_t n) { return n > 20 && memcmp(d, "\x89janx", 5) == 0; }

bool loadJetAnimation(const uint8_t* d, size_t n, Animation& a, std::vector<std::string>* report) {
    a = Animation();
    if (!isJetAnimation(d, n)) return false;
    const int count = d[15];
    size_t p = 16, plain = 0, opened = 0;
    std::set<std::string> names;
    for (int i = 0; i < count && p + 12 <= n; ++i) {
        const uint32_t packed = u32(d + p + 4), size = u32(d + p + 8);
        p += 12;
        if (packed > n - p || size > (256u << 20)) break;
        Bytes b;
        const bool ok = zstdDecompress(d + p, packed, size, b);
        p += packed;
        if (!ok) continue;
        ++opened;
        plain += b.size();
        const std::vector<Name> in = namesIn(b);
        for (size_t k = 0; k < in.size(); ++k) {
            names.insert(in[k].s);
            const size_t end = k + 1 < in.size() ? in[k + 1].at : b.size();
            std::set<int> have;
            for (size_t o = in[k].end; o + 8 < end;) {
                size_t used = 0;
                for (int wide = 0; wide < 2 && !used; ++wide) {
                    const size_t c = wide ? u32(&b[o]) : u16(&b[o]), from = o + (wide ? 4 : 2);
                    std::vector<float> t, v;
                    if (c < 2 || c > 100000) continue;
                    // all the times and then the values, or time and value key by key
                    for (int comps : { 4, -4, 3 }) {
                        const size_t size1 = comps == -4 ? 8 : 4 * (size_t)comps, at = from;
                        size_t stop = at + c * (4 + size1);
                        if (stop > end) continue;
                        const bool apart = risingTimes(b, at, c, 4, t) && values(b, at + 4 * c, c, size1, comps, v);
                        if (!apart && !(risingTimes(b, at, c, 4 + size1, t) && values(b, at + 4, c, 4 + size1, comps, v))) continue;
                        AnimTrack tr;
                        tr.node = in[k].s;
                        tr.comps = std::abs(comps);
                        tr.kind = tr.comps == 4 ? AnimTrack::Turn : !have.count(AnimTrack::Place) ? AnimTrack::Place : AnimTrack::Size;
                        if (!have.insert(tr.kind).second) continue;
                        tr.times = t;
                        tr.values = v;
                        a.length = std::max(a.length, t.back());
                        a.tracks.push_back(std::move(tr));
                        used = stop - o;
                        break;
                    }
                }
                o += used ? used : 1;
            }
        }
    }
    // (one lone hit in a big block can be chance; a turn in it cannot)
    bool turn = false;
    for (const AnimTrack& t : a.tracks) turn |= t.kind == AnimTrack::Turn;
    if (!turn) a.tracks.clear();
    if (!a.tracks.empty()) a.clips.push_back({ "whole animation", 0, a.length });
    if (report) {
        report->push_back("Asphalt 9 animation: " + std::to_string(opened) + " of " + std::to_string(count) + " block(s) unpacked, " +
                          std::to_string(plain) + " bytes, " + std::to_string(names.size()) + " name(s), " + std::to_string(a.tracks.size()) + " track(s) read");
        if (a.tracks.empty()) report->push_back("How its keys are stored is not known yet, so it cannot be played");
        std::string l;
        size_t k = 0;
        for (const std::string& s : names) if (k++ < 60) l += (l.empty() ? "" : ", ") + s;
        if (!l.empty()) report->push_back("Moves: " + l);
    }
    return !a.tracks.empty();
}

bool loadAnyAnimation(const uint8_t* d, size_t n, Animation& a, std::vector<std::string>* report) {
    return isJetAnimation(d, n) ? loadJetAnimation(d, n, a, report) : loadBdaeAnimation(d, n, a);
}

}  // namespace gt
