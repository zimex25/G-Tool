// gt_arches.cpp - where a car's wheels go, found from the body itself
//
// Some games keep the wheels at the origin and place them by data G Tool does
// not have (or that is off). The body seen from the side says it: a wheel
// arch is a round gap, a wheel's size, with bodywork over and beside it. The
// view is drawn into a small depth map (how far out the body reaches at each
// spot), so the liner inside an arch counts as a gap as well, and a bumper's
// overhang, open at one end, does not pass for an arch.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gt {

bool fitWheelArches(const std::vector<float>& tri, float rLow, float rHigh, ArchFit& out, float groundHint) {
    out = ArchFit();
    const size_t nt = tri.size() / 9;
    if (nt < 20 || !(rLow > 0) || !(rHigh > 0)) return false;
    if (!(std::max(rLow, rHigh) < 1.8f * std::min(rLow, rHigh))) return false;       // (no car's axles differ so)
    for (float v : tri) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return false;
    const float r = std::min(rLow, rHigh), h = r / 12;
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    for (size_t i = 0; i + 2 < tri.size(); i += 3) {
        x0 = std::min(x0, tri[i]); x1 = std::max(x1, tri[i]);
        y0 = std::min(y0, tri[i + 1]); y1 = std::max(y1, tri[i + 1]);
    }
    const float length = x1 - x0;
    if (length < 5 * r || length > 30 * r || y1 - y0 > 15 * r) return false;      // not a car with wheels this size
    const int W = (int)(length / h) + 1, H = (int)((y1 - y0) / h) + 1;
    std::vector<float> depth((size_t)W * H, 0.f);
    for (size_t t = 0; t < nt; ++t) {
        const float* p = &tri[t * 9];
        float ax = (p[0] - x0) / h, ay = (p[1] - y0) / h, bx = (p[3] - x0) / h, by = (p[4] - y0) / h,
              cx = (p[6] - x0) / h, cy = (p[7] - y0) / h;
        float za = std::fabs(p[2]), zb = std::fabs(p[5]), zc = std::fabs(p[8]);
        float den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
        if (std::fabs(den) < 1e-6f) continue;
        int i0 = std::max(0, (int)std::floor(std::min({ ax, bx, cx }))), i1 = std::min(W - 1, (int)std::ceil(std::max({ ax, bx, cx })));
        int j0 = std::max(0, (int)std::floor(std::min({ ay, by, cy }))), j1 = std::min(H - 1, (int)std::ceil(std::max({ ay, by, cy })));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                float x = i + 0.5f, y = j + 0.5f;
                float u = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / den, v = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / den;
                float w = 1 - u - v;
                if (u < -0.02f || v < -0.02f || w < -0.02f) continue;
                float& d = depth[(size_t)j * W + i];
                d = std::max(d, u * za + v * zb + w * zc);
            }
    }
    // the body's underside and side, without its mirrors: a stray low or wide
    // point does not count
    std::vector<float> lows, sides;
    for (int i = 0; i < W; ++i) {
        float s = 0;
        int low = -1;
        for (int j = 0; j < H; ++j) {
            float d = depth[(size_t)j * W + i];
            if (d <= 0) continue;
            if (low < 0) low = j;
            if (j * h < 2.2f * r) s = std::max(s, d);
        }
        if (low >= 0) lows.push_back(low * h);
        sides.push_back(s);
    }
    if (lows.size() < 20) return false;
    std::sort(lows.begin(), lows.end());
    std::vector<float> ss = sides;
    std::sort(ss.begin(), ss.end());
    const float sill = lows[lows.size() / 4], S = ss[ss.size() * 9 / 10];
    if (S <= 0) return false;
    struct Spot { float x, y, score, side; int ci; };
    auto sideOf = [&](int ci, float rad) {
        const int reach = (int)(1.5f * rad / h);
        float L = 0;
        for (int i = std::max(0, ci - reach); i <= std::min(W - 1, ci + reach); ++i) L = std::max(L, std::min(sides[i], S * 1.05f));
        return L;
    };
    // a wheel's disc all gap, the bodywork round its upper half all there: 1
    auto scoreAt = [&](int ci, float y, float rad, float L) {
        const float skin = L - 0.2f * S;
        auto covered = [&](float fx, float fy) {
            int i = (int)std::floor(ci + fx / h), j = (int)std::floor(fy / h);
            return i >= 0 && i < W && j >= 0 && j < H && depth[(size_t)j * W + i] > skin;
        };
        int gap = 0, all = 0, open = 0, ring = 0;
        for (float rr : { 0.15f, 0.35f, 0.55f, 0.75f, 0.9f })
            for (int a = 0; a < 24; ++a, ++all) {
                float t = a * 0.2617994f;
                gap += !covered(rr * rad * std::cos(t), y + rr * rad * std::sin(t));
            }
        for (float rr : { 1.2f, 1.32f, 1.44f })
            for (int a = 0; a <= 24; ++a, ++ring) {
                float t = a * 3.14159265f / 24;
                open += !covered(rr * rad * std::cos(t), y + rr * rad * std::sin(t));
            }
        return (float)gap / all - (float)open / ring;
    };
    auto search = [&](int half, float rad) {
        std::vector<Spot> best;
        const int reach = (int)(1.5f * rad / h);
        for (int ci = reach / 2; ci < W - reach / 2; ++ci) {
            if ((ci < W / 2) != (half == 0)) continue;
            Spot top{ ci * h, 0, -9, sideOf(ci, rad), ci };
            for (int k = 0; k <= 30; ++k) {
                const float y = sill + rad * (k / 26.0f - 0.1f);
                float score = scoreAt(ci, y, rad, top.side);
                if (score > top.score) { top.score = score; top.y = y; }
            }
            best.push_back(top);
        }
        std::sort(best.begin(), best.end(), [](const Spot& a, const Spot& b) { return a.score > b.score; });
        if (best.size() > 60) best.resize(60);
        return best;
    };
    const std::vector<Spot> lo = search(0, rLow), hi = search(1, rHigh);
    float best = -9;
    Spot a{}, b{};
    for (const Spot& p : lo)
        for (const Spot& q : hi) {
            const float base = q.x - p.x;
            if (base < length * 0.42f || base > length * 0.82f) continue;
            // the two stand on the same ground
            float s = p.score + q.score - 0.6f * std::fabs((p.y - rLow) - (q.y - rHigh)) / r;
            if (s > best) { best = s; a = p; b = q; }
        }
    if (best < -8 || a.score < 0.45f || b.score < 0.45f) return false;
    // an arch is wider than its wheel, so a few places fit as well as the
    // best: the middle of them along the car, then up
    auto settle = [&](Spot& p, float rad) {
        const float want = p.score - 0.04f;
        double sx = 0, sy = 0;
        int nx = 0, ny = 0;
        const int reach = (int)(0.4f * rad / h);
        for (int ci = std::max(0, p.ci - reach); ci <= std::min(W - 1, p.ci + reach); ++ci)
            if (scoreAt(ci, p.y, rad, p.side) >= want) { sx += ci * h; ++nx; }
        if (nx) { p.x = (float)(sx / nx); p.ci = (int)std::lround(p.x / h); }
        const float y0p = p.y;
        for (int k = -14; k <= 14; ++k) {
            const float y = y0p + k * 0.043f * rad;
            if (scoreAt(p.ci, y, rad, p.side) >= want) { sy += y; ++ny; }
        }
        if (ny) p.y = (float)(sy / ny);
    };
    settle(a, rLow);
    settle(b, rHigh);
    float ground = ((a.y - rLow) + (b.y - rHigh)) * 0.5f + y0;
    // the height the game gives stays where the arches allow it
    if (std::isfinite(groundHint)) {
        const float g = groundHint - y0;
        if (scoreAt(a.ci, g + rLow, rLow, a.side) >= a.score - 0.15f && scoreAt(b.ci, g + rHigh, rHigh, b.side) >= b.score - 0.15f) ground = groundHint;
    }
    out.ground = ground;
    out.at[0] = a.x + x0; out.at[1] = b.x + x0;
    out.side[0] = a.side; out.side[1] = b.side;
    out.score = std::min(a.score, b.score);
    return true;
}

// Wheels left at the origin (one for all four corners, or one a corner) put
// into the body's arches. along: the axis of the car's length (0 or 2; 1 is up).
int placeOriginWheels(Model& m, int along, const std::function<bool(const Mesh&)>& isBody, bool lowIsFront,
                      std::vector<std::string>* report, float groundHint) {
    const int across = 2 - along;
    std::vector<size_t> wheels;
    std::vector<float> tri;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const Mesh& me = m.meshes[i];
        const std::string l = lowerAscii(me.part);
        if (me.positions.empty()) continue;
        if (l.find("wheel") != std::string::npos || l.find("plane_") != std::string::npos) wheels.push_back(i);
        else if (isBody(me))
            for (uint32_t k : me.indices) {
                const float* p = &me.positions[k * 3];
                tri.insert(tri.end(), { p[along], p[1], p[across] });
            }
    }
    if (wheels.empty() || tri.empty()) return 0;
    float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    auto cornerOf = [](const std::string& part) {        // 0..3: FL FR BL BR, -1 none
        const char* k[4] = { "_fl", "_fr", "_bl", "_br" };
        std::string l = lowerAscii(part);
        for (int c = 0; c < 4; ++c) if (l.size() > 3 && l.compare(l.size() - 3, 3, k[c]) == 0) return c;
        return -1;
    };
    for (size_t i : wheels)
        for (size_t k = 0; k < m.meshes[i].positions.size(); ++k) {
            mn[k % 3] = std::min(mn[k % 3], m.meshes[i].positions[k]);
            mx[k % 3] = std::max(mx[k % 3], m.meshes[i].positions[k]);
        }
    const float r = (mx[1] - mn[1]) * 0.5f, halfW = (mx[across] - mn[across]) * 0.5f;
    // only wheels that lie on top of each other at the origin
    if (!(r > 0) || (mx[along] - mn[along]) > 2.4f * r || halfW > 1.2f * r || std::fabs(mx[along] + mn[along]) > r) return 0;
    if (std::fabs(mx[across] + mn[across]) > r) return 0;
    ArchFit fit;
    if (!fitWheelArches(tri, r, r, fit, groundHint)) return 0;
    std::vector<Mesh> placed;
    for (int end = 0; end < 2; ++end)
        for (int s = 0; s < 2; ++s) {                   // s 0: the + side
            const float out = std::max(fit.side[end] - halfW - r * 0.03f, fit.side[end] * 0.5f);
            for (size_t i : wheels) {
                const int c = cornerOf(m.meshes[i].part);
                // (the left: +x in the tool's axes for Asphalt 5's, whose parts name their corner)
                if (c >= 0 && ((c < 2) != ((end == 0) == lowIsFront) || (c & 1) != s)) continue;
                Mesh w = m.meshes[i];
                const bool mirror = c < 0 && s;
                for (size_t k = 0; k + 2 < w.positions.size(); k += 3) {
                    if (mirror) w.positions[k + across] = -w.positions[k + across];
                    w.positions[k + along] += fit.at[end] - (mn[along] + mx[along]) * 0.5f;
                    w.positions[k + 1] += fit.ground + r - (mn[1] + mx[1]) * 0.5f;
                    w.positions[k + across] += (s ? -out : out) - (mirror ? -1 : 1) * (mn[across] + mx[across]) * 0.5f;
                }
                if (mirror) {
                    for (size_t k = across; k < w.normals.size(); k += 3) w.normals[k] = -w.normals[k];
                    for (size_t t = 0; t + 2 < w.indices.size(); t += 3) std::swap(w.indices[t + 1], w.indices[t + 2]);
                }
                if (c < 0) w.name += std::string(end ? "_B" : "_A") + (s ? "_R" : "_L");
                placed.push_back(std::move(w));
            }
        }
    if (placed.empty()) return 0;
    for (size_t k = wheels.size(); k-- > 0;) m.meshes.erase(m.meshes.begin() + wheels[k]);
    for (Mesh& w : placed) m.meshes.push_back(std::move(w));
    if (report) {
        char b[96];
        snprintf(b, sizeof(b), "wheels fitted to the body's arches (fit %d%%)", (int)std::lround(fit.score * 100));
        report->push_back(b);
    }
    return 4;
}

} // namespace gt
