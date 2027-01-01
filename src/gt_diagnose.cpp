// gt_diagnose.cpp - why a folder shows little or nothing, in plain words
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gt {

std::string firstBytes(const uint8_t* d, size_t n, size_t k) {
    std::string s;
    char b[8];
    for (size_t i = 0; i < n && i < k; ++i) { snprintf(b, sizeof(b), i ? " %02X" : "%02X", d[i]); s += b; }
    return s.empty() ? "(empty)" : s;
}

// Encrypted data is as even as noise: every byte value about as often as any
// other. So is packed data, but that starts with its format's own mark.
bool looksScrambled(const uint8_t* d, size_t n) {
    if (!d || n < 2048) return false;
    n = std::min<size_t>(n, 16384);
    static const char* const marks[] = { "PK", "BRES", "GCBF", "#LZ4", "\x89PNG", "QM\x06", "RIFF", "GXT", "PSAR", "OggS", "\x1f\x8b", "KTX", "DDS", "\xABKTX",
                                         "\x28\xB5\x2F\xFD", "\x78\x9C", "\x78\xDA", "\x78\x01", "SB", "ID3", "\xFF\xD8", "\xE9\xF9\xEE\xF8", "7z", "Rar" };
    for (const char* m : marks) if (!memcmp(d, m, strlen(m))) return false;
    double count[256] = {}, chi = 0;
    for (size_t i = 0; i < n; ++i) ++count[d[i]];
    for (double c : count) { double e = n / 256.0; chi += (c - e) * (c - e) / e; }
    return chi < 360;          // (255 on average for noise; 360 once in 50 000)
}

static bool headOf(Library& lib, size_t i, Bytes& out) {
    const LibraryEntry& e = lib.entries[i];
    if (e.zipped || e.parent >= 0 || e.archive < 0 || (size_t)e.archive >= lib.archives.size() || e.length > (64u << 20)) return false;
    return lib.read(i, out) && !out.empty();
}

void noteEncrypted(Library& lib) {
    size_t tried = 0, bad = 0;
    std::string example;
    std::map<std::string, int> perKind;
    for (size_t i = 0; i < lib.entries.size() && tried < 24; ++i) {
        const LibraryEntry& e = lib.entries[i];
        const std::string ext = extensionOf(e.path);
        bool known = false;
        for (const char* k : { "bdae", "png", "gxt", "xml", "psarc", "lua", "ttf", "json", "txt", "at9" }) known |= ext == k;
        if (!known || e.length < 4096 || perKind[ext] >= 6) continue;
        Bytes b;
        if (!headOf(lib, i, b)) continue;
        ++perKind[ext];
        ++tried;
        if (looksScrambled(b.data(), b.size())) {
            ++bad;
            if (example.empty()) example = baseName(e.path) + " starts " + firstBytes(b.data(), b.size());
        }
    }
    if (tried < 4 || bad * 5 < tried * 4) return;
    lib.warnings.push_back("These files are still under encryption, so their models, pictures and sounds cannot be shown (" +
                           std::to_string(bad) + " of " + std::to_string(tried) + " checked; " + example +
                           "). That is how a game folder copied straight from a PS Vita is. G Tool does not decrypt: "
                           "a copy whose files are already decrypted opens here.");
}

std::string whatIsThere(Library& lib) {
    struct Kind { size_t n = 0, bytes = 0, first = 0; };
    std::map<std::string, Kind> kinds;
    for (size_t i = 0; i < lib.entries.size(); ++i) {
        const LibraryEntry& e = lib.entries[i];
        if (e.hidden) continue;
        std::string ext = extensionOf(e.path);
        Kind& k = kinds[ext.empty() || ext.size() > 8 ? "(no ending)" : "." + ext];
        if (!k.n++ || e.length > lib.entries[k.first].length) k.first = i;       // (its biggest file)
        k.bytes += e.length;
    }
    std::vector<std::pair<std::string, Kind>> v(kinds.begin(), kinds.end());
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.bytes > b.second.bytes; });
    std::string s = "What is in the folder:";
    for (size_t i = 0; i < v.size() && i < 8; ++i) {
        Bytes b;
        const LibraryEntry& e = lib.entries[v[i].second.first];
        s += "\n" + std::to_string(v[i].second.n) + " x " + v[i].first + " (" + (v[i].second.bytes >> 20 ? std::to_string(v[i].second.bytes >> 20) + " MB), " : std::to_string((v[i].second.bytes + 1023) >> 10) + " KB), ") + baseName(e.path);
        if (headOf(lib, v[i].second.first, b)) s += " starts " + firstBytes(b.data(), b.size());
    }
    if (v.size() > 8) s += "\n... and " + std::to_string(v.size() - 8) + " other kinds";
    return s;
}

} // namespace gt
