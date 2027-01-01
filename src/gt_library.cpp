// gt_library.cpp - the asset library: index now, read later
//
// Opening a game reads names and sizes only. An asset's bytes are produced
// the moment something asks for them - a loose file straight off the disk, an
// entry of a .zip / .obb / .apk out of its archive - so nothing is unpacked
// anywhere and opening a game costs no disk space.
//
// Gameloft ships its Android games either as loose folders (what a modder has
// after copying the data off the phone) or inside the .obb expansion file,
// which is a plain zip. Both end up as the same kind of entry here.
#include "gt.h"
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <map>
#include <filesystem>
#include <atomic>
#include <thread>
#include <mutex>
#include <memory>

namespace gt {

// Read `length` bytes at `offset` without loading the whole file.
bool readRange(const std::string& path, size_t offset, size_t length, Bytes& out) {
    FILE* f = openFile(path, "rb");
    if (!f) return false;
    // an Android .obb can pass 2 GB, so the seek has to be 64-bit
#ifdef _WIN32
    if (_fseeki64(f, (long long)offset, SEEK_SET) != 0) { fclose(f); return false; }
#else
    if (fseeko(f, (off_t)offset, SEEK_SET) != 0) { fclose(f); return false; }
#endif
    // (a damaged archive can name a range of gigabytes: none is set aside for
    // bytes the file does not have)
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    unsigned long long end = (unsigned long long)_ftelli64(f);
    _fseeki64(f, (long long)offset, SEEK_SET);
#else
    fseeko(f, 0, SEEK_END);
    unsigned long long end = (unsigned long long)ftello(f);
    fseeko(f, (off_t)offset, SEEK_SET);
#endif
    if (offset > end || length > end - offset) { fclose(f); out.clear(); return false; }
    out.resize(length);
    size_t got = length ? fread(out.data(), 1, length, f) : 0;
    fclose(f);
    if (got != length) { out.clear(); return false; }
    return true;
}

bool indexZipArchive(const std::string& diskPath, const std::string& relPrefix, Library& lib) {
    size_t size = fileSizeOf(diskPath);
    if (size < 22) return false;
    // the end-of-central-directory record is in the last 64 KB + 22 bytes
    size_t tail = std::min<size_t>(size, 65557);
    Bytes t;
    if (!readRange(diskPath, size - tail, tail, t)) return false;
    size_t eocd = std::string::npos;
    for (size_t i = t.size() - 22 + 1; i-- > 0;)
        if (t[i] == 'P' && t[i + 1] == 'K' && t[i + 2] == 5 && t[i + 3] == 6) { eocd = i; break; }
    // Asphalt 8's music.jpk: a zip with its own signatures (0x12345678 ...):
    // taken when the last 22 bytes are a directory's end record that points
    // at a directory just before it
    bool ownSigs = false;
    if (eocd == std::string::npos && t.size() >= 22) {
        size_t e = t.size() - 22;
        uint32_t n0 = (uint32_t)(t[e + 10] | (t[e + 11] << 8)), n1 = (uint32_t)(t[e + 8] | (t[e + 9] << 8));
        uint32_t cs = (uint32_t)t[e + 12] | ((uint32_t)t[e + 13] << 8) | ((uint32_t)t[e + 14] << 16) | ((uint32_t)t[e + 15] << 24);
        uint32_t co = (uint32_t)t[e + 16] | ((uint32_t)t[e + 17] << 8) | ((uint32_t)t[e + 18] << 16) | ((uint32_t)t[e + 19] << 24);
        if (n0 && n0 == n1 && t[e + 20] == 0 && t[e + 21] == 0 && (uint64_t)co + cs + 22 == size) { eocd = e; ownSigs = true; }
    }
    if (eocd == std::string::npos) return false;
    auto r16 = [](const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8)); };
    auto r32 = [](const uint8_t* p) {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    };
    uint64_t count = r16(t.data() + eocd + 10);
    uint64_t cdSize = r32(t.data() + eocd + 12), cdOff = r32(t.data() + eocd + 16);
    // zip64 (a Windows .appx): the locator just before the record says where
    // the zip64 record is, which has the real count, size and offset
    bool zip64 = false;
    if (eocd >= 20 && r32(t.data() + eocd - 20) == 0x07064b50) {
        uint64_t at = (uint64_t)r32(t.data() + eocd - 12) | ((uint64_t)r32(t.data() + eocd - 8) << 32);
        Bytes z;
        if (at + 56 <= size && readRange(diskPath, (size_t)at, 56, z) && r32(z.data()) == 0x06064b50) {
            auto r64 = [&](size_t o) { return (uint64_t)r32(z.data() + o) | ((uint64_t)r32(z.data() + o + 4) << 32); };
            count = r64(32);
            cdSize = r64(40);
            cdOff = r64(48);
            zip64 = true;
        }
    }
    // Asphalt Overdrive's .dcmp zips have a few bytes in front of them; the
    // offsets in the directory count from the zip's own start
    size_t eocdAbs = size - tail + eocd;
    size_t shift = zip64 ? 0 : eocdAbs >= (size_t)cdOff + cdSize ? eocdAbs - cdOff - cdSize : 0;
    if (shift > 4096) shift = 0;
    cdOff += shift;
    if ((size_t)cdOff + cdSize > size || cdSize > (256u << 20)) return false;
    Bytes cd;
    if (!readRange(diskPath, cdOff, cdSize, cd)) return false;
    int archive = (int)lib.archives.size();
    Archive a;
    a.path = diskPath;
    a.size = size;
    lib.archives.push_back(std::move(a));
    size_t p = 0;
    uint32_t added = 0;
    for (uint64_t i = 0; i < count && p + 46 <= cd.size(); ++i) {
        const uint8_t* h = cd.data() + p;
        if (r32(h) != (ownSigs ? r32(cd.data()) : 0x02014b50u)) break;
        uint16_t method = (uint16_t)r16(h + 10);
        uint32_t comp = r32(h + 20), plain = r32(h + 24);
        uint32_t nameLen = r16(h + 28), extraLen = r16(h + 30), commentLen = r16(h + 32);
        uint64_t local = r32(h + 42) + (uint64_t)shift;
        if (p + 46 + nameLen > cd.size()) break;
        std::string name((const char*)h + 46, nameLen);
        // zip64: the sizes and the offset marked 0xFFFFFFFF are in the extra field
        if ((comp == 0xFFFFFFFFu || plain == 0xFFFFFFFFu || local == 0xFFFFFFFFu) && p + 46 + nameLen + extraLen <= cd.size()) {
            const uint8_t* x = h + 46 + nameLen;
            for (size_t q = 0; q + 4 <= extraLen;) {
                uint32_t id = r16(x + q), len = r16(x + q + 2);
                if (id == 1) {
                    size_t o = q + 4;
                    auto take = [&](uint64_t& v) {
                        if (o + 8 <= q + 4 + len) { v = (uint64_t)r32(x + o) | ((uint64_t)r32(x + o + 4) << 32); o += 8; }
                    };
                    uint64_t pl = plain, cp = comp, lo = local;
                    if (plain == 0xFFFFFFFFu) take(pl);
                    if (comp == 0xFFFFFFFFu) take(cp);
                    if (local == 0xFFFFFFFFu) take(lo);
                    if (pl > 0xFFFFFFFFu || cp > 0xFFFFFFFFu) { pl = cp = 0; }
                    plain = (uint32_t)pl; comp = (uint32_t)cp; local = lo;
                    break;
                }
                q += 4 + len;
            }
        }
        if (local > 0xFFFFFFFFu) { p += 46 + nameLen + extraLen + commentLen; continue; }   // the library's offsets are 32-bit
        p += 46 + nameLen + extraLen + commentLen;
        if (name.empty() || name.back() == '/') continue;
        if (method != 0 && method != 8) continue;          // nothing else is used
        LibraryEntry e;
        e.path = relPrefix.empty() ? name : relPrefix + "/" + name;
        e.kind = classifyByName(e.path);
        e.archive = archive;
        e.offset = (uint32_t)local;
        e.length = plain;
        e.packedLength = comp;
        e.zipMethod = method;
        e.zipped = true;
        if (ownSigs) e.unshift = 2;          // (its local headers are not "PK" either)
        lib.entries.push_back(std::move(e));
        ++added;
    }
    return added > 0;
}

// Asphalt 4's .bar archives: their files are listed under the archive's
// path, each read out of it (and inflated) when it is asked for.
static size_t addBarItems(Library& lib, const Bytes& bar, const std::string& relPath, int archive,
                          int parent) {
    std::vector<BarItem> items;
    if (!parseBarDirectory(bar.data(), bar.size(), items)) return 0;
    for (const BarItem& it : items) {
        LibraryEntry e;
        e.path = relPath + "/" + it.name;
        e.kind = classifyByName(e.path);
        e.archive = archive;
        e.parent = parent;
        e.inBar = true;
        e.barPacked = it.packed;
        e.offset = it.offset;
        e.packedLength = it.length;
        e.length = it.length;
        if (it.packed && it.length >= 4) {
            const uint8_t* q = bar.data() + it.offset;
            e.length = ((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) | ((uint32_t)q[2] << 8) | q[3];
        }
        lib.entries.push_back(std::move(e));
    }
    return items.size();
}

size_t expandBarEntries(Library& lib) {
    size_t added = 0, n = lib.entries.size();
    for (size_t i = 0; i < n; ++i) {
        if (lib.entries[i].hidden || extensionOf(lib.entries[i].path) != "bar") continue;
        Bytes bar;
        if (!lib.read(i, bar)) continue;
        std::string rel = lib.entries[i].path;
        int archive = lib.entries[i].archive;
        size_t k = addBarItems(lib, bar, rel, archive, (int)i);
        if (k) {
            lib.entries[i].hidden = true;
            added += k;
        }
    }
    return added;
}

struct GtItem { std::string name; uint32_t off, size; };
struct GtCarSource { std::string path; uint32_t off, size; std::string name; };
static bool indexGtItems(const std::string& diskPath, size_t size, const std::string& relPrefix,
                         const std::vector<GtItem>& items, const std::vector<GtCarSource>& cars, Library& lib);

// GT Racing: Motor Academy's .obb: a table of files, then the files. The
// .ba packs in it are opened too, their numbered resources becoming files.
bool indexGtObb(const std::string& diskPath, const std::string& relPrefix, Library& lib) {
    size_t size = fileSizeOf(diskPath);
    Bytes head;
    if (size < 4 + 264 || !readRange(diskPath, 0, 4, head)) return false;
    uint32_t count = (uint32_t)head[0] | ((uint32_t)head[1] << 8) | ((uint32_t)head[2] << 16) | ((uint32_t)head[3] << 24);
    if (count == 0 || count > 100000 || 4 + (size_t)count * 264 > size) return false;
    Bytes dir;
    if (!readRange(diskPath, 0, 4 + (size_t)count * 264, dir)) return false;
    auto r32 = [](const uint8_t* p) {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    };
    struct Item { std::string name; uint32_t off, size; };
    std::vector<Item> items;
    for (uint32_t k = 0; k < count; ++k) {
        const uint8_t* e = dir.data() + 4 + (size_t)k * 264;
        size_t L = 0;
        while (L < 256 && e[L]) ++L;
        if (L == 0 || L == 256) return false;
        for (size_t i = 0; i < L; ++i) if (e[i] < 32 || e[i] > 126) return false;
        Item it{ std::string((const char*)e, L), r32(e + 260), r32(e + 256) };
        if ((uint64_t)it.off + it.size > size || it.off < 4 + (size_t)count * 264) return false;
        items.push_back(it);
    }
    std::vector<GtCarSource> cars;
    for (const Item& it : items) if (extensionOf(it.name) == "ba0") cars.push_back({ diskPath, it.off, it.size, it.name });
    std::vector<GtItem> gi;
    for (const Item& it : items) gi.push_back({ it.name, it.off, it.size });
    return indexGtItems(diskPath, size, relPrefix, gi, cars, lib);
}

// the packs of a GT Racing file table (an .obb's, or one loose pack: the
// Android Free+ version keeps them as files of their own)
static bool indexGtItems(const std::string& diskPath, size_t size, const std::string& relPrefix,
                         const std::vector<GtItem>& items, const std::vector<GtCarSource>& cars, Library& lib) {
    typedef GtItem Item;
    auto r32 = [](const uint8_t* p) {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    };
    int archive = (int)lib.archives.size();
    Archive a;
    a.path = diskPath;
    a.size = size;
    lib.archives.push_back(std::move(a));
    auto add = [&](const std::string& path, uint32_t off, uint32_t len, int parent, bool hidden) {
        LibraryEntry e;
        e.path = path;
        e.kind = hidden ? "other" : classifyByName(path);
        e.archive = archive;
        e.parent = parent;
        e.inBar = true;
        e.offset = off;
        e.length = len;
        e.packedLength = len;
        e.hidden = hidden;
        lib.entries.push_back(std::move(e));
        return (int)lib.entries.size() - 1;
    };
    // the car packs (.ba0) say which model is their car
    std::map<uint32_t, std::string> carName;
    bool wantNames = false;
    for (const Item& it : items) if (extensionOf(it.name) == "ba5") wantNames = true;
    for (const GtCarSource& it : cars) {
        if (!wantNames || it.size < 16 || it.size > (4u << 20)) continue;
        Bytes pk;
        std::vector<GtPackItem> res;
        if (!readRange(it.path, it.off, it.size, pk) || !parseGtPack(pk.data(), pk.size(), pk.size(), res)) continue;
        for (const GtPackItem& r : res)
            if (r.id == 0 && r.length >= 5 && (pk[r.offset] == 'A' || pk[r.offset] == '2'))   // ('2': the Free+ version)
                carName[r32(pk.data() + r.offset + 1)] = stripExtension(gtrDecodeName(it.name));
    }
    for (const Item& it : items) {
        std::string nice = gtrDecodeName(it.name);
        std::string path = relPrefix.empty() ? nice : relPrefix + "/" + nice;
        std::string ext = extensionOf(it.name);
        bool pack = ext.size() == 3 && ext.compare(0, 2, "ba") == 0;
        if (!pack || it.size < 8) { add(path, it.off, it.size, -1, false); continue; }
        Bytes tbl;
        if (!readRange(diskPath, it.off, std::min<size_t>(it.size, 2), tbl)) continue;
        size_t want = std::min<size_t>(it.size, 2 + (size_t)(tbl[0] | (tbl[1] << 8)) * 8 + 16);
        std::vector<GtPackItem> res;
        if (!readRange(diskPath, it.off, want, tbl) ||
            (!parseGtPack(tbl.data(), tbl.size(), it.size, res) && !(pack && parseGtPack(tbl.data(), tbl.size(), it.size, res, true)))) {
            add(path, it.off, it.size, -1, false);
            continue;
        }
        int packIndex = add(path, it.off, it.size, -1, true);
        Bytes all;
        bool objects = ext == "ba5";
        bool track = ext == "ba2";
        if ((objects || track) && !readRange(diskPath, it.off, it.size, all)) objects = track = false;
        int layout = 0;
        for (const GtPackItem& r : res) {
            std::string leaf;
            if (ext == "ba4") {
                leaf = std::to_string(r.id) + ".tex";
            } else if (track && r.length > 14 && memcmp(all.data() + r.offset, "RDVER", 5) == 0) {
                // the track put together: every piece where the layout puts it
                leaf = "layout_" + std::to_string(++layout) + ".track";
            } else if (objects && r.length > 2) {
                uint8_t type = all[r.offset];
                if (type == 0x61) {
                    leaf = std::to_string(r.id / 1000 * 1000) + "/" + std::to_string(r.id) + ".mesh";
                } else if (type == 0x65) {
                    auto c = carName.find(r.id);
                    std::string label = c != carName.end() ? c->second
                                        : gtrModelLabel(all.data() + r.offset, r.length, r.id);
                    leaf = "models/" + std::to_string(r.id) + "_" + label + ".model";
                } else {
                    leaf = "data/" + std::to_string(r.id) + ".bin";
                }
            } else {
                leaf = std::to_string(r.id) + ".bin";
            }
            add(path + "/" + leaf, r.offset, r.length, packIndex, false);
        }
    }
    return true;
}

// GT Racing 2's "SB" pack: a zip, its local headers disguised. Each starts
// "SB", u16 length; the length bytes after it are the rest of the zip local
// header (version, flags, method, time, date, crc, sizes, name and extra
// lengths, the name) XORed with the pack's file name, repeated. The data
// follow as they are (DEFLATE or stored). A central directory ("SDIR") ends it.
bool isSbZip(const uint8_t* d, size_t n) {
    return d && n >= 4 + 26 && d[0] == 'S' && d[1] == 'B' && (size_t)(d[2] | (d[3] << 8)) >= 26;
}

static bool indexSbZipAt(const std::string& diskPath, size_t base, size_t packSize, const std::string& relPrefix,
                         const std::string& key, Library& lib, int archive) {
    if (key.empty() || packSize < 30) return false;
    size_t pos = 0;
    std::vector<LibraryEntry> found;
    while (pos + 4 <= packSize) {
        Bytes h;
        if (!readRange(diskPath, base + pos, 4, h) || h[0] != 'S' || h[1] != 'B') break;
        size_t n = h[2] | (h[3] << 8);
        if (n < 26 || pos + 4 + n > packSize) break;
        Bytes blk;
        if (!readRange(diskPath, base + pos + 4, n, blk)) break;
        for (size_t i = 0; i < n; ++i) blk[i] ^= (uint8_t)key[i % key.size()];
        auto u16 = [&](size_t o) { return (uint32_t)(blk[o] | (blk[o + 1] << 8)); };
        auto u32 = [&](size_t o) { return (uint32_t)(blk[o] | (blk[o + 1] << 8) | (blk[o + 2] << 16) | ((uint32_t)blk[o + 3] << 24)); };
        uint32_t method = u16(4), csize = u32(14), usize = u32(18), nl = u16(22), el = u16(24);
        if (26 + (size_t)nl + el != n || (method != 0 && method != 8)) break;
        bool ok = nl > 0;
        for (size_t i = 0; i < nl && ok; ++i) ok = blk[26 + i] >= 32 && blk[26 + i] < 127;
        if (!ok) break;
        size_t data = pos + 4 + n;
        if (data + csize > packSize) break;
        LibraryEntry e;
        e.path = relPrefix + "/" + std::string((const char*)blk.data() + 26, nl);
        e.kind = classifyByName(e.path);
        e.inBar = true;
        e.offset = (uint32_t)(base + data);
        e.packedLength = csize;
        e.length = usize;
        e.rawDeflate = method == 8;
        found.push_back(std::move(e));
        pos = data + csize;
    }
    if (found.empty()) return false;
    if (archive < 0) {
        archive = (int)lib.archives.size();
        Archive a;
        a.path = diskPath;
        a.size = fileSizeOf(diskPath);
        lib.archives.push_back(std::move(a));
    }
    for (LibraryEntry& e : found) {
        e.archive = archive;
        lib.entries.push_back(std::move(e));
    }
    return true;
}

// Gameloft's CustomPak (GT Racing 2's .obb files and the .gla packs inside
// them): big-endian u32 dummy, data offset, names offset, file count; then
// 16-byte entries { offset from the pack's start, size, name offset from the
// names block, dummy }; zero-terminated names. A .gla inside is the same
// thing again, so its files are listed at their place in the file on disk.
static bool parseCustomPak(const uint8_t* d, size_t len, size_t packSize,
                           std::vector<std::pair<std::string, std::pair<uint32_t, uint32_t>>>& out) {
    out.clear();
    if (len < 16) return false;
    auto be = [](const uint8_t* p) {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    };
    uint32_t dataOff = be(d + 4), namesOff = be(d + 8), n = be(d + 12);
    if (n == 0 || n > 200000) return false;
    if ((uint64_t)16 + (uint64_t)n * 16 > namesOff || namesOff > dataOff || dataOff > packSize) return false;
    if (dataOff > len) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t* e = d + 16 + (size_t)i * 16;
        uint32_t off = be(e), size = be(e + 4), noff = be(e + 8);
        if (off < dataOff || (uint64_t)off + size > packSize) return false;
        size_t p = (size_t)namesOff + noff;
        if (p >= dataOff) return false;
        size_t q = p;
        while (q < dataOff && d[q]) ++q;
        if (q == p || q >= dataOff) return false;
        for (size_t k = p; k < q; ++k) if (d[k] < 32 || d[k] > 126) return false;
        std::string name((const char*)d + p, q - p);
        for (char& c : name) if (c == '\\') c = '/';
        out.push_back({ name, { off, size } });
    }
    return true;
}

static bool indexCustomPakAt(const std::string& diskPath, size_t base, size_t packSize,
                             const std::string& relPrefix, Library& lib, int archive, int depth) {
    Bytes head;
    if (packSize < 16 || !readRange(diskPath, base, 16, head)) return false;
    uint32_t dataOff = ((uint32_t)head[4] << 24) | ((uint32_t)head[5] << 16) | ((uint32_t)head[6] << 8) | head[7];
    if (dataOff < 16 || dataOff > packSize || dataOff > (64u << 20)) return false;
    Bytes dir;
    if (!readRange(diskPath, base, dataOff, dir)) return false;
    std::vector<std::pair<std::string, std::pair<uint32_t, uint32_t>>> items;
    if (!parseCustomPak(dir.data(), dir.size(), packSize, items)) return false;
    if (archive < 0) {
        archive = (int)lib.archives.size();
        Archive a;
        a.path = diskPath;
        a.size = fileSizeOf(diskPath);
        lib.archives.push_back(std::move(a));
    }
    for (const auto& it : items) {
        std::string path = relPrefix + "/" + it.first;
        size_t at = base + it.second.first, len = it.second.second;
        // a pack in the pack: its files instead of it
        if (depth < 3 && extensionOf(it.first) == "gla" &&
            (indexCustomPakAt(diskPath, at, len, path, lib, archive, depth + 1) ||
             indexSbZipAt(diskPath, at, len, path, baseName(it.first), lib, archive)))
            continue;
        LibraryEntry e;
        e.path = path;
        e.kind = classifyByName(path);
        e.archive = archive;
        e.inBar = true;
        e.offset = (uint32_t)at;
        e.length = (uint32_t)len;
        e.packedLength = (uint32_t)len;
        lib.entries.push_back(std::move(e));
    }
    return true;
}

bool indexCustomPak(const std::string& diskPath, const std::string& relPrefix, Library& lib) {
    size_t size = fileSizeOf(diskPath);
    if (size > 0xFFFFFFFFull) return false;    // the entries' offsets are 32-bit
    return indexCustomPakAt(diskPath, 0, size, relPrefix, lib, -1, 0);
}

// ---- Asphalt 5's .bar ----
//
// u16 count, count x u32 offset (from the end of the table); an item runs to
// the next one. package_general.bar holds 16: the sounds (a .bar of RIFF
// files), the objects (meshes 0x61, models 0x65 - GT Racing's formats), the
// textures, the racing lines ... each a pack of numbered resources as in
// GT Racing's .ba files.
bool isA5Bar(const uint8_t* d, size_t n, size_t total) {
    if (!d || n < 6) return false;
    uint32_t cnt = (uint32_t)(d[0] | (d[1] << 8));
    if (cnt == 0 || cnt > 100000 || 2 + (size_t)cnt * 4 > total || 2 + (size_t)cnt * 4 > n) return false;
    auto r32 = [&](size_t o) { return (uint32_t)d[o] | ((uint32_t)d[o + 1] << 8) | ((uint32_t)d[o + 2] << 16) | ((uint32_t)d[o + 3] << 24); };
    if (r32(2) != 0) return false;
    size_t base = 2 + (size_t)cnt * 4;
    uint32_t prev = 0;
    for (uint32_t i = 1; i < cnt; ++i) {
        uint32_t v = r32(2 + 4 * (size_t)i);
        if (v < prev) return false;
        prev = v;
    }
    return base + prev <= total;
}

namespace {

using A5Reader = std::function<bool(size_t off, size_t len, Bytes& out)>;

bool a5Top(const A5Reader& rd, size_t base, size_t size, std::vector<std::pair<size_t, size_t>>& items) {
    Bytes h;
    if (size < 6 || !rd(base, 2, h)) return false;
    size_t cnt = h[0] | (h[1] << 8);
    if (!cnt || 2 + cnt * 4 > size || !rd(base, 2 + cnt * 4, h) || !isA5Bar(h.data(), h.size(), size)) return false;
    size_t tb = 2 + cnt * 4;
    for (size_t i = 0; i < cnt; ++i) {
        size_t a = (size_t)h[2 + 4 * i] | ((size_t)h[3 + 4 * i] << 8) | ((size_t)h[4 + 4 * i] << 16) | ((size_t)h[5 + 4 * i] << 24);
        size_t b = i + 1 < cnt ? ((size_t)h[6 + 4 * i] | ((size_t)h[7 + 4 * i] << 8) | ((size_t)h[8 + 4 * i] << 16) |
                                  ((size_t)h[9 + 4 * i] << 24))
                               : size - tb;
        items.push_back({ base + tb + a, b - a });
    }
    return true;
}

bool a5Ids(const A5Reader& rd, size_t base, size_t size, std::vector<GtPackItem>& res) {
    Bytes h;
    if (size < 8 || !rd(base, 2, h)) return false;
    size_t cnt = h[0] | (h[1] << 8);
    size_t want = std::min(size, 2 + cnt * 8 + 16);
    if (!rd(base, want, h)) return false;
    return parseGtPack(h.data(), h.size(), size, res) && !res.empty();
}

} // namespace

// the resources of an Asphalt 5 .bar, listed under relPath; `rd` reads the
// archive (a file, or the bar held in memory) at absolute offsets
static size_t indexA5Bar(Library& lib, const A5Reader& rd, size_t base, size_t size, const std::string& relPath,
                         int archive, int depth) {
    std::vector<std::pair<size_t, size_t>> items;
    if (depth > 3 || !a5Top(rd, base, size, items)) return 0;
    size_t added = 0;
    auto add = [&](const std::string& path, size_t off, size_t len) {
        LibraryEntry e;
        e.path = path;
        e.kind = classifyByName(path);
        e.archive = archive;
        e.inBar = true;
        e.offset = (uint32_t)off;
        e.length = (uint32_t)len;
        e.packedLength = (uint32_t)len;
        lib.entries.push_back(std::move(e));
        ++added;
    };
    for (size_t k = 0; k < items.size(); ++k) {
        size_t ib = items[k].first, il = items[k].second;
        std::vector<GtPackItem> res;
        if (il >= 8 && a5Ids(rd, ib, il, res)) {
            // what the pack holds, from its resources' first bytes
            std::vector<Bytes> heads(res.size());
            int wav = 0, obj = 0, tex = 0;
            for (size_t i = 0; i < res.size(); ++i) {
                rd(ib + res[i].offset, std::min<size_t>(res[i].length, 16), heads[i]);
                const Bytes& hd = heads[i];
                if (hd.size() >= 4 && memcmp(hd.data(), "RIFF", 4) == 0) ++wav;
                else if (hd.size() >= 2 && (hd[0] == 0x61 || hd[0] == 0x65) && hd[1] == 0) ++obj;
                else if (isA5Texture(hd.data(), hd.size())) ++tex;
            }
            std::string folder = relPath + "/" + std::to_string(k) +
                                 (obj * 2 > (int)res.size() ? "_objects" : tex * 2 > (int)res.size() ? "_textures"
                                  : wav * 2 > (int)res.size() ? "_sounds" : "_data");
            std::map<uint32_t, std::vector<size_t>> thousands;
            for (size_t i = 0; i < res.size(); ++i) {
                const Bytes& hd = heads[i];
                uint32_t id = res[i].id;
                std::string leaf;
                if (hd.size() >= 4 && memcmp(hd.data(), "RIFF", 4) == 0) leaf = std::to_string(id) + ".wav";
                else if (hd.size() >= 2 && hd[0] == 0x61 && hd[1] == 0)
                {
                    leaf = std::to_string(id / 1000 * 1000) + "/" + std::to_string(id) + ".mesh";
                    thousands[id / 1000 * 1000].push_back(i);
                }
                else if (hd.size() >= 2 && hd[0] == 0x65 && hd[1] == 0) {
                    Bytes more;
                    rd(ib + res[i].offset, std::min<size_t>(res[i].length, 4096), more);
                    std::string label = gtrModelLabel(more.data(), more.size(), id);
                    if (label == "car") label = "car_" + std::to_string(id);
                    leaf = "models/" + std::to_string(id) + "_" + label + ".model";
                } else if (isA5Texture(hd.data(), hd.size())) leaf = std::to_string(id) + ".tex";
                else leaf = std::to_string(id) + ".bin";
                add(folder + "/" + leaf, ib + res[i].offset, res[i].length);
            }
            // a whole track for each thousand of pieces (gt_a5track.cpp puts it together)
            for (const auto& t : thousands)
                if (t.second.size() >= 20 && folder.find("_objects") != std::string::npos)
                    add(relPath + "/tracks/track_" + std::to_string(t.first) + ".track", ib + res[t.second[0]].offset, res[t.second[0]].length);
            continue;
        }
        // a .bar in the .bar (the sounds)
        Bytes hd;
        rd(ib, std::min<size_t>(il, 16), hd);
        std::string sub = relPath + "/" + std::to_string(k);
        if (hd.size() >= 2) {
            // name the folder by what is in it: the sounds' bar holds WAVE files
            size_t first = 2 + 4 * (size_t)(hd[0] | (hd[1] << 8));
            Bytes h2;
            if (first + 4 <= il && rd(ib + first, 4, h2) && h2.size() >= 4 && memcmp(h2.data(), "RIFF", 4) == 0)
                sub += "_sounds";
        }
        if (il > 64 && indexA5Bar(lib, rd, ib, il, sub, archive, depth + 1)) continue;
        std::string ext = hd.size() >= 4 && memcmp(hd.data(), "RIFF", 4) == 0 ? ".wav" : ".bin";
        add(relPath + "/" + std::to_string(k) + ext, ib, il);
    }
    return added;
}

static bool indexA5BarFile(const std::string& diskPath, const std::string& relPath, Library& lib) {
    size_t size = fileSizeOf(diskPath);
    if (size > 0xFFFFFFFFull) return false;
    A5Reader rd = [&](size_t off, size_t len, Bytes& out) { return readRange(diskPath, off, len, out); };
    std::vector<std::pair<size_t, size_t>> items;
    if (!a5Top(rd, 0, size, items) || items.size() < 2) return false;
    int archive = (int)lib.archives.size();
    Archive a;
    a.path = diskPath;
    a.size = size;
    lib.archives.push_back(std::move(a));
    if (indexA5Bar(lib, rd, 0, size, relPath, archive, 0)) return true;
    lib.archives.pop_back();
    return false;
}

// an Asphalt 5 .bar inside an .ipa: inflated once and kept in memory
static bool indexA5BarBytes(std::shared_ptr<const Bytes> bytes, const std::string& name, const std::string& relPath,
                            Library& lib) {
    const Bytes& b = *bytes;
    A5Reader rd = [&](size_t off, size_t len, Bytes& out) {
        if (off > b.size() || len > b.size() - off) return false;
        out.assign(b.begin() + off, b.begin() + off + len);
        return true;
    };
    std::vector<std::pair<size_t, size_t>> items;
    if (!a5Top(rd, 0, b.size(), items) || items.size() < 2) return false;
    int archive = (int)lib.archives.size();
    Archive a;
    a.path = name;
    a.size = b.size();
    a.memory = bytes;
    lib.archives.push_back(std::move(a));
    if (indexA5Bar(lib, rd, 0, b.size(), relPath, archive, 0)) return true;
    lib.archives.pop_back();
    return false;
}

static uint32_t nzRd16(const uint8_t* p);
static uint32_t nzRd32(const uint8_t* p);
// Ferrari GT: Evolution's .bar: { u32 packed size, u32 size, zlib } round a pack
// of numbered resources as in GT Racing's .ba files, or a table of sounds as in
// Asphalt 5's .bar; textureslib.bar is the bare pack, its textures zlib each.
static const char* const kFerrariCars[] = { "Enzo_Ferrari", "Testarossa", "599_GTB_Fiorano", "250_GTO", "430_Scuderia", "F355_Berlinetta",
    "328_GTS", "F430", "F40", "Ferrari_California", "288_GTO", "Dino_246_GT", "F50", "575M_Maranello", "360_Modena", "208_GTB", "208_GTS",
    "308_GTB", "308_GTS", "308_GTSi", "328_GTB", "348_GTS", "F355_GTS", "F355_Challenge", "275_GTB_Competizione", "F430_Spider",
    "F430_Challenge", "F430_GTC", "512_TR", "F512M", "FXX_Evoluzione", "F40_Competizione" };

static const char* const kFerrariTracks[] = { "Test_track", "Los_Angeles", "Fiorano", "Rome", "Athens", "New_York", "Paris", "Madrid", "Berlin" };

static bool isFerrariBar(const Bytes& b) {
    if (b.size() < 16) return false;
    size_t packed = nzRd32(b.data()), size = nzRd32(b.data() + 4);
    return b[8] == 0x78 && packed > 4 && packed + 8 <= b.size() && b.size() - packed - 8 < 256 && size > 8 && size < (512u << 20);
}

static bool indexFerrariBar(Bytes& bar, const std::string& name, const std::string& relPath, Library& lib) {
    std::string leaf = lowerAscii(stripExtension(baseName(relPath)));
    Bytes plain;
    if (isFerrariBar(bar)) {
        if (!inflateZlib(bar.data() + 8, nzRd32(bar.data()), plain)) return false;
    } else if (leaf == "textureslib") {
        plain = std::move(bar);
    } else {
        return false;
    }
    auto held = std::make_shared<const Bytes>(std::move(plain));
    const Bytes& b = *held;
    if (leaf != "textureslib" && isA5Bar(b.data(), b.size(), b.size()) && indexA5BarBytes(held, name, relPath, lib)) return true;
    int archive = (int)lib.archives.size();
    Archive a;
    a.path = name;
    a.size = b.size();
    a.memory = held;
    lib.archives.push_back(std::move(a));
    auto add = [&](const std::string& path, size_t off, size_t len) {
        LibraryEntry e;
        e.path = path;
        e.kind = classifyByName(path);
        e.archive = archive;
        e.inBar = true;
        e.offset = (uint32_t)off;
        e.length = e.packedLength = (uint32_t)len;
        lib.entries.push_back(std::move(e));
    };
    std::vector<GtPackItem> res;
    if (!parseGtPack(b.data(), b.size(), b.size(), res) || res.empty()) {
        add(relPath + "/" + leaf + ".bin", 0, b.size());
        return true;
    }
    for (const GtPackItem& r : res) {
        std::string id = std::to_string(r.id);
        uint32_t type = r.length >= 2 ? nzRd16(b.data() + r.offset) : 0;
        std::string to = id + ".bin";
        if (leaf == "textureslib") to = id + ".tex";
        else if (leaf == "objectslib" && type == 0x61) to = std::to_string(r.id / 1000 * 1000) + "/" + id + ".mesh";
        else if (leaf == "objectslib" && type == 0x62)
            to = "models/" + (id.size() < 2 ? "0" + id : id) + "_" +
                 (r.id >= 1 && r.id <= sizeof(kFerrariCars) / sizeof(kFerrariCars[0]) ? kFerrariCars[r.id - 1] : "model") + ".model";
        else if (leaf == "sceneslib") to = (id.size() < 2 ? "0" + id : id) + "_" + (r.id >= 1 && r.id <= 9 ? kFerrariTracks[r.id - 1] : "empty") + ".track";
        add(relPath + "/" + to, r.offset, r.length);
    }
    return true;
}

// Asphalt 6 / 7 (iOS, Android) keep their data as numbered files
// (file000004.dat) whose first four bytes are raised: by 1, 2, 3, 4 for a
// zip (a .bdae model, or a pack of textures), a PNG or a shader text; by one
// each, at every local header, for the sound packs (file00a.bin).
static bool indexShiftedFile(const std::string& diskPath, const std::string& relPath, Library& lib) {
    size_t size = fileSizeOf(diskPath);
    Bytes head;
    if (size < 64 || !readRange(diskPath, 0, 8, head)) return false;
    uint8_t h4[4];
    int mode = unshiftHeader(head.data(), head.size(), h4);
    if (!mode) return false;
    std::string dir = relPath.substr(0, relPath.size() - baseName(relPath).size());
    std::string stem = stripExtension(baseName(relPath));
    if (mode == 2 && memcmp(h4, "PK\x03\x04", 4) == 0) {
        // every local header raised: walk them, the files stored one after another
        int archive = (int)lib.archives.size();
        Archive a;
        a.path = diskPath;
        a.size = size;
        lib.archives.push_back(std::move(a));
        size_t p = 0, added = 0;
        Bytes lh;
        while (p + 30 <= size && readRange(diskPath, p, 30, lh)) {
            if (lh[0] != 'Q' || lh[1] != 'L' || lh[2] != 4 || lh[3] != 5) break;
            uint16_t method = (uint16_t)(lh[8] | (lh[9] << 8));
            uint32_t comp = (uint32_t)lh[18] | ((uint32_t)lh[19] << 8) | ((uint32_t)lh[20] << 16) | ((uint32_t)lh[21] << 24);
            uint32_t plain = (uint32_t)lh[22] | ((uint32_t)lh[23] << 8) | ((uint32_t)lh[24] << 16) | ((uint32_t)lh[25] << 24);
            size_t nl = lh[26] | (lh[27] << 8), xl = lh[28] | (lh[29] << 8);
            Bytes nm;
            if (!readRange(diskPath, p + 30, nl, nm)) break;
            std::string name((const char*)nm.data(), nm.size());
            if ((method == 0 || method == 8) && !name.empty() && name.back() != '/') {
                LibraryEntry e;
                e.path = relPath + "/" + name;
                e.kind = classifyByName(e.path);
                e.archive = archive;
                e.offset = (uint32_t)p;
                e.length = plain;
                e.packedLength = comp;
                e.zipMethod = method;
                e.zipped = true;
                e.unshift = 2;
                lib.entries.push_back(std::move(e));
                ++added;
            }
            p += 30 + nl + xl + comp;
        }
        if (added) return true;
        lib.archives.pop_back();
        return false;
    }
    if (mode != 1) return false;
    if (memcmp(h4, "PK\x03\x04", 4) == 0) {
        size_t before = lib.entries.size();
        if (!indexZipArchive(diskPath, relPath, lib)) return false;
        bool model = false;
        for (size_t i = before; i < lib.entries.size(); ++i)
            if (extensionOf(lib.entries[i].path) == "bdae") model = true;
        if (!model || lib.entries.size() - before > 8) {
            for (size_t i = before; i < lib.entries.size(); ++i) lib.entries[i].unshift = 1;
            return true;
        }
        // a model: one .bdae zip (several builds of it inside), named after
        // the 3ds Max scene it was made from
        lib.entries.resize(before);
        LibraryEntry e;
        std::string scene;
        Bytes all;
        if (size < (256u << 20) && readFile(diskPath, all)) {
            for (int i = 0; i < 4; ++i) all[i] = h4[i];
            scene = bdaeSceneName(all.data(), all.size());
        }
        e.path = dir + (scene.empty() ? stem : scene + " (" + stem + ")") + ".bdae";
        e.whole = true;
        e.unshift = 1;
        e.archive = lib.archives.size() ? (int)lib.archives.size() - 1 : 0;   // the zip's own archive
        e.length = (uint32_t)size;
        e.kind = "model";
        lib.entries.push_back(std::move(e));
        return true;
    }
    const char* ext = memcmp(h4, "\x89PNG", 4) == 0 ? "png" : memcmp(h4, "<?xm", 4) == 0 ? "xml"
                    : memcmp(h4, "BRES", 4) == 0 ? "bdae" : "glsl";
    LibraryEntry e;
    e.path = dir + stem + "." + ext;
    if (memcmp(h4, "BRES", 4) == 0) {
        Bytes all;
        if (size < (256u << 20) && readFile(diskPath, all)) {
            for (int i = 0; i < 4; ++i) all[i] = h4[i];
            std::string scene = bdaeSceneName(all.data(), all.size());
            if (!scene.empty()) e.path = dir + scene + " (" + stem + ").bdae";
        }
    }
    e.whole = true;
    e.unshift = 1;
    e.archive = (int)lib.archives.size();
    e.length = (uint32_t)size;
    e.kind = classifyByName(e.path);
    Archive a;
    a.path = diskPath;
    a.size = size;
    lib.archives.push_back(std::move(a));
    lib.entries.push_back(std::move(e));
    return true;
}

// The zips inside a zip's entries (Asphalt Street Storm's Windows package:
// the .appx holds data/Car_high.dat, each a zip of the car's files, packed
// again by the .appx). Each such entry is inflated once, here, for its
// directory; its files are listed under it and read out of it later.
static uint32_t nzRd16(const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8)); }
static uint32_t nzRd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static void expandNestedZips(Library& lib, size_t from) {
    std::vector<size_t> cand;
    for (size_t i = from; i < lib.entries.size(); ++i) {
        const LibraryEntry& e = lib.entries[i];
        std::string ext = extensionOf(e.path);
        if (e.zipped && e.parent < 0 && e.length >= 22 && (ext == "dat" || ext == "zip")) cand.push_back(i);
    }
    if (cand.empty()) return;
    std::vector<std::vector<LibraryEntry>> found(cand.size());
    std::atomic<size_t> next{ 0 };
    auto work = [&] {
        for (size_t k; (k = next++) < cand.size();) {
            size_t idx = cand[k];
            const LibraryEntry pe = lib.entries[idx];
            // the first bytes first: only zips are worth inflating whole
            Bytes head;
            Bytes lh;
            if (!readRange(lib.archives[pe.archive].path, pe.offset, 30, lh) || lh[0] != 'P' || lh[1] != 'K') continue;
            Bytes d;
            if (pe.zipMethod == 0) {
                size_t skip = 30 + (size_t)(lh[26] | (lh[27] << 8)) + (size_t)(lh[28] | (lh[29] << 8));
                if (!readRange(lib.archives[pe.archive].path, (size_t)pe.offset + skip, 4, head) || memcmp(head.data(), "PK\3\4", 4)) continue;
            }
            if (!lib.read(idx, d) || d.size() < 22 || memcmp(d.data(), "PK\3\4", 4)) continue;
            size_t eocd = std::string::npos;
            for (size_t i = d.size() - 22 + 1, stop = d.size() > 65557 ? d.size() - 65557 : 0; i-- > stop;)
                if (d[i] == 'P' && d[i + 1] == 'K' && d[i + 2] == 5 && d[i + 3] == 6) { eocd = i; break; }
            if (eocd == std::string::npos) continue;
            uint32_t count = nzRd16(d.data() + eocd + 10), cdOff = nzRd32(d.data() + eocd + 16);
            size_t p = cdOff;
            for (uint32_t i = 0; i < count && p + 46 <= eocd; ++i) {
                const uint8_t* h = d.data() + p;
                if (nzRd32(h) != 0x02014b50) break;
                uint16_t method = nzRd16(h + 10);
                uint32_t comp = nzRd32(h + 20), plain = nzRd32(h + 24), local = nzRd32(h + 42);
                uint32_t nl = nzRd16(h + 28), xl = nzRd16(h + 30), cl = nzRd16(h + 32);
                if (p + 46 + nl > eocd) break;
                std::string name((const char*)h + 46, nl);
                p += 46 + nl + xl + cl;
                if (name.empty() || name.back() == '/' || (method != 0 && method != 8)) continue;
                if ((size_t)local + 30 > d.size() || nzRd32(d.data() + local) != 0x04034b50) continue;
                size_t data = (size_t)local + 30 + nzRd16(d.data() + local + 26) + nzRd16(d.data() + local + 28);
                if (data + comp > d.size()) continue;
                LibraryEntry e;
                e.path = pe.path + "/" + name;
                e.kind = classifyByName(e.path);
                e.archive = pe.archive;
                e.parent = (int)idx;
                e.inBar = true;
                e.offset = (uint32_t)data;
                e.packedLength = comp;
                e.length = plain;
                e.rawDeflate = method == 8;
                found[k].push_back(std::move(e));
            }
        }
    };
    unsigned n = std::max(1u, std::min(6u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < n; ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
    for (size_t k = 0; k < cand.size(); ++k) {
        if (found[k].empty()) continue;
        lib.entries[cand[k]].hidden = true;
        for (LibraryEntry& e : found[k]) lib.entries.push_back(std::move(e));
    }
}

// Asphalt 7's .ipa: its data are the numbered files (file000002.dat ...),
// packed by the .ipa, and they have to be read in place (their headers are
// shifted, the files inside are found by walking them). Each is unpacked
// once into G Tool's cache folder (%LOCALAPPDATA%/GTool/cache/<ipa>/) and
// read from there; nothing beside the game is written.
static bool isNumberedDataFile(const std::string& leaf) {
    std::string l = lowerAscii(leaf);
    if (l.compare(0, 4, "file") != 0) return false;
    size_t dot = l.rfind('.');
    if (dot == std::string::npos || dot < 5) return false;
    std::string ext = l.substr(dot + 1);
    if (ext != "dat" && ext != "bin") return false;
    for (size_t i = 4; i < dot; ++i) if (!isxdigit((unsigned char)l[i])) return false;
    return true;
}

static void unpackShiftedFromIpa(Library& lib, size_t from, const std::string& diskPath) {
    std::vector<size_t> cand;
    for (size_t i = from; i < lib.entries.size(); ++i)
        if ((lib.entries[i].zipped || lib.entries[i].inBar) && isNumberedDataFile(baseName(lib.entries[i].path))) cand.push_back(i);
    if (cand.size() < 8) return;          // not a game kept this way
    const char* base = getenv("LOCALAPPDATA");
    std::string cache = std::string(base ? base : ".") + "/GTool/cache/" + stripExtension(baseName(diskPath)) + "_" +
                        std::to_string(fileSizeOf(diskPath));
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(cache), ec);
    std::vector<bool> drop(lib.entries.size(), false);
    std::vector<std::pair<std::string, std::string>> unpacked;     // cache file, path in the tree
    for (size_t i : cand) {
        const LibraryEntry e = lib.entries[i];
        std::string file = cache + "/" + baseName(e.path);
        if (fileSizeOf(file) != e.length) {
            Bytes b;
            if (!lib.read(i, b) || b.size() != e.length || !writeFile(file, b)) continue;
        }
        unpacked.push_back({ file, e.path });
        drop[i] = true;
    }
    if (unpacked.empty()) return;
    lib.warnings.push_back(baseName(diskPath) + ": its " + std::to_string(unpacked.size()) +
                           " numbered data files are read from G Tool's cache folder (" + cache + ")");
    // the .ipa's own entries for them go; the unpacked files take their place
    std::vector<LibraryEntry> keep;
    for (size_t i = 0; i < lib.entries.size(); ++i) if (!drop[i]) keep.push_back(std::move(lib.entries[i]));
    lib.entries.swap(keep);
    for (const auto& u : unpacked) indexLooseFile(u.first, u.second, lib);
}

// The header: 0x10 u32 count, 0x18 the records, 0x24 a table with, per record,
// where its name starts (from 0x28, the names; they end at 0x3C). The names
// are stored in an order of their own, so they must go through that table.
// The archive's index (.voxdata) is a record too, and not Musepack: a pairing
// that calls a sound .voxdata, or the index .mpc, is a wrong one.
std::vector<std::string> voxarchNames(const uint8_t* d, size_t n, const std::vector<bool>& isMpc) {
    const size_t count = isMpc.size();
    std::vector<std::string> none(count);
    if (n < 0x80 || !count) return none;
    const uint32_t table = nzRd32(d + 0x24), names = nzRd32(d + 0x28), namesEnd = std::min<uint32_t>(nzRd32(d + 0x3C), (uint32_t)n);
    if (names >= namesEnd) return none;
    auto nameAt = [&](size_t p) {
        size_t z = p;
        while (z < namesEnd && d[z]) ++z;
        return std::string((const char*)d + p, z - p);
    };
    std::vector<std::vector<std::string>> ways;
    if (table >= 0x40 && (uint64_t)table + 4 * (uint64_t)count <= names) {
        std::vector<std::string> v(count);
        bool ok = true;
        for (size_t i = 0; i < count && ok; ++i) {
            uint32_t o = nzRd32(d + table + 4 * i);
            // (a name starts the block, or follows another's NUL)
            ok = o < namesEnd - names && (o == 0 || d[names + o - 1] == 0);
            if (ok) v[i] = nameAt((size_t)names + o);
        }
        if (ok) ways.push_back(std::move(v));
    }
    if (ways.empty()) {
        // no such table: in the names' own order, with or without the index first
        std::vector<std::string> nm;
        for (size_t p = names; p < namesEnd;) { nm.push_back(nameAt(p)); p += nm.back().size() + 1; }
        for (size_t first = 0; first < 2; ++first) {
            std::vector<std::string> v(count);
            for (size_t i = 0; i < count && i + first < nm.size(); ++i) v[i] = nm[i + first];
            ways.push_back(std::move(v));
        }
    }
    for (std::vector<std::string>& v : ways) {
        size_t wrong = 0;
        for (size_t i = 0; i < count; ++i) wrong += !v[i].empty() && (extensionOf(v[i]) == "mpc") != isMpc[i];
        if (wrong) continue;
        // two of the same name (from different folders) must not overwrite each other
        std::map<std::string, int> seen;
        for (std::string& s : v) {
            for (char& c : s) if (c == '/' || c == '\\' || c == ':') c = '_';
            int k = s.empty() ? 0 : seen[lowerAscii(s)]++;
            if (k) s = stripExtension(s) + "_" + std::to_string(k + 1) + "." + extensionOf(s);
        }
        return v;
    }
    return none;
}

// A Voxarch1 sound archive (Asphalt Street Storm's .voxpack; Asphalt 9's
// voxarch is listed by its pack reader): its Musepack sounds and music by
// name. At 0x10 u32 count, 0x1C the records' end, 0x28 / 0x3C the names;
// records of 16 bytes from 0x80: u64 hash, u32 size, u32 offset.
static void expandVoxarch(Library& lib, size_t from) {
    size_t end = lib.entries.size();
    for (size_t i = from; i < end; ++i) {
        std::string ext = extensionOf(lib.entries[i].path);
        if ((ext != "voxpack" && ext != "voxarch") || lib.entries[i].length < 0x80 || lib.entries[i].length > (160u << 20)) continue;
        Bytes v;
        if (!lib.readStored(i, v, nullptr) || v.size() < 0x80 || memcmp(v.data(), "Voxarch1", 8)) continue;
        uint32_t count = nzRd32(v.data() + 0x10), recEnd = nzRd32(v.data() + 0x1C), names = nzRd32(v.data() + 0x28),
                 namesEnd = nzRd32(v.data() + 0x3C);
        if (namesEnd <= names || namesEnd > v.size()) continue;
        std::vector<bool> isMpc;
        for (uint32_t r = 0; r < count && 0x80 + 16 * (size_t)(r + 1) <= std::min<size_t>(recEnd, v.size()); ++r) {
            const uint8_t* q = v.data() + 0x80 + 16 * (size_t)r;
            uint32_t len = nzRd32(q + 8), off = nzRd32(q + 12);
            isMpc.push_back(len >= 6 && (uint64_t)off + len <= v.size() && !memcmp(v.data() + off, "MPCKSH", 6));
        }
        std::vector<std::string> nm = voxarchNames(v.data(), v.size(), isMpc);
        std::string folder = stripExtension(lib.entries[i].path) + "/";
        std::vector<LibraryEntry> found;
        for (uint32_t r = 0; r < count && 0x80 + 16 * (size_t)(r + 1) <= std::min<size_t>(recEnd, v.size()); ++r) {
            const uint8_t* q = v.data() + 0x80 + 16 * (size_t)r;
            uint32_t len = nzRd32(q + 8), off = nzRd32(q + 12);
            if (!len || (uint64_t)off + len > v.size() || memcmp(v.data() + off, "MPCKSH", 6)) continue;
            std::string t = !nm[r].empty() ? nm[r] : "unnamed_" + std::to_string(r) + ".mpc";
            LibraryEntry se;
            se.path = folder + t;
            se.kind = "other";
            se.archive = lib.entries[i].archive;
            se.parent = (int)i;
            se.inBar = true;
            se.offset = off;
            se.length = se.packedLength = len;
            found.push_back(std::move(se));
        }
        if (found.empty()) continue;
        lib.entries[i].hidden = true;
        for (LibraryEntry& se : found) lib.entries.push_back(std::move(se));
    }
}

// Asphalt 8's sounds.jpk: its WAVs (MS-ADPCM mostly) handed out as PCM, and
// its .vxvs banks (Asphalt 9's kind: "Vxvs", at 16 the header's length, at 24
// "Segm", at 32 the count, records of 32 bytes from 36: id, type, rate,
// offset past the header, size ...) listed sound by sound, each a WAV
static void expandSoundBanks(Library& lib, size_t from, const std::string& diskPath) {
    (void)diskPath;
    size_t end = lib.entries.size();
    for (size_t i = from; i < end; ++i) {
        std::string ext = extensionOf(lib.entries[i].path);
        if (ext == "wav") { lib.entries[i].adpcm = true; continue; }
        if (ext != "vxvs" || lib.entries[i].length < 64 || lib.entries[i].length > (64u << 20)) continue;
        // the bank read whole once (packed in the .jpk); its sounds are read
        // out of it later the same way
        Bytes vh;
        if (!lib.readStored(i, vh, nullptr) || vh.size() < 64 || memcmp(vh.data(), "Vxvs", 4)) continue;
        uint32_t hl = nzRd32(vh.data() + 16);
        if (hl <= 36 || hl >= vh.size() || memcmp(vh.data() + 24, "Segm", 4)) continue;
        uint32_t count = nzRd32(vh.data() + 32);
        std::string folder = stripExtension(lib.entries[i].path) + "/";
        std::vector<LibraryEntry> found;
        // (version 0.1.0 has records of 36 bytes, 0.0.4 of 32: the table's size says)
        size_t rec = count && nzRd32(vh.data() + 28) == 4 + 36 * (uint64_t)count ? 36 : 32;
        for (uint32_t s = 0; s < count && 36 + rec * (size_t)(s + 1) <= hl; ++s) {
            const uint8_t* r = vh.data() + 36 + rec * (size_t)s;
            uint32_t sid = nzRd32(r), off = nzRd32(r + 12), len = nzRd32(r + 16);
            if (!len || (uint64_t)hl + off + len > vh.size() || memcmp(vh.data() + hl + off, "RIFF", 4)) continue;
            LibraryEntry se;
            se.path = folder + "sound_" + std::to_string(sid) + ".wav";
            se.kind = "media";
            se.archive = lib.entries[i].archive;
            se.parent = (int)i;
            se.inBar = true;
            se.adpcm = true;
            se.offset = hl + off;
            se.length = se.packedLength = len;
            found.push_back(std::move(se));
        }
        if (found.empty()) continue;
        lib.entries[i].hidden = true;
        for (LibraryEntry& se : found) lib.entries.push_back(std::move(se));
    }
}
// A zip stored (not packed) inside another file at `base` (an .apk in a
// Netflix .xapk): its files listed where they are, nothing unpacked
static bool indexZipRange(const std::string& diskPath, size_t base, size_t size, const std::string& relPrefix,
                          Library& lib, int archive) {
    if (size < 22) return false;
    size_t tail = std::min<size_t>(size, 65557);
    Bytes t;
    if (!readRange(diskPath, base + size - tail, tail, t)) return false;
    size_t eocd = std::string::npos;
    for (size_t i = t.size() - 22 + 1; i-- > 0;)
        if (t[i] == 'P' && t[i + 1] == 'K' && t[i + 2] == 5 && t[i + 3] == 6) { eocd = i; break; }
    if (eocd == std::string::npos) return false;
    uint32_t count = nzRd16(t.data() + eocd + 10), cdSize = nzRd32(t.data() + eocd + 12), cdOff = nzRd32(t.data() + eocd + 16);
    if ((size_t)cdOff + cdSize > size) return false;
    Bytes cd;
    if (!readRange(diskPath, base + cdOff, cdSize, cd)) return false;
    size_t p = 0, added = 0;
    for (uint32_t i = 0; i < count && p + 46 <= cd.size(); ++i) {
        const uint8_t* h = cd.data() + p;
        if (nzRd32(h) != 0x02014b50) break;
        uint16_t method = (uint16_t)nzRd16(h + 10);
        uint32_t comp = nzRd32(h + 20), plain = nzRd32(h + 24), local = nzRd32(h + 42);
        uint32_t nl = nzRd16(h + 28), xl = nzRd16(h + 30), cl = nzRd16(h + 32);
        if (p + 46 + nl > cd.size()) break;
        std::string name((const char*)h + 46, nl);
        p += 46 + nl + xl + cl;
        if (name.empty() || name.back() == '/' || (method != 0 && method != 8)) continue;
        if (base + local > 0xFFFFFFFFu) continue;
        LibraryEntry e;
        e.path = relPrefix + "/" + name;
        e.kind = classifyByName(e.path);
        e.archive = archive;
        e.offset = (uint32_t)(base + local);
        e.length = plain;
        e.packedLength = comp;
        e.zipMethod = method;
        e.zipped = true;
        lib.entries.push_back(std::move(e));
        ++added;
    }
    return added > 0;
}

// a PS Vita .vpk (a zip): its .psarc archives opened where they are stored.
// A .vpk dumped straight from the console still has its files under the
// Vita's PFS encryption (sce_pfs/ beside them): G Tool says so, and does
// not decrypt them.
static void expandVpk(Library& lib, size_t from, const std::string& diskPath) {
    size_t end = lib.entries.size(), checked = 0, unreadable = 0;
    bool pfs = false;
    for (size_t i = from; i < end; ++i) {
        std::string low = lowerAscii(lib.entries[i].path);
        if (low.find("/sce_pfs/") != std::string::npos) pfs = true;
        std::string ext = extensionOf(low);
        if (ext != "psarc" && ext != "png" && ext != "bdae" && ext != "xml") continue;
        LibraryEntry& e = lib.entries[i];
        Bytes head;
        bool readable = false;
        if (e.zipped && e.zipMethod == 0) {
            Bytes lh;
            if (readRange(diskPath, e.offset, 30, lh)) {
                size_t data = (size_t)e.offset + 30 + nzRd16(lh.data() + 26) + nzRd16(lh.data() + 28);
                if (readRange(diskPath, data, 8, head)) {
                    readable = (ext == "psarc" && memcmp(head.data(), "PSAR", 4) == 0) || (ext == "png" && head[0] == 0x89 && head[1] == 'P') ||
                               (ext == "bdae" && head[0] == 'P' && head[1] == 'K') || (ext == "xml" && (head[0] == '<' || head[0] == 0xEF));
                    if (ext == "psarc" && readable) {
                        // (copies: adding entries moves the list)
                        std::string path = e.path;
                        uint32_t len = e.length;
                        if (indexPsarcAt(diskPath, data, len, path, lib)) lib.entries[i].hidden = true;
                    }
                }
            }
        } else if (e.length < (ext == "psarc" ? 768u << 20 : 4u << 20) && lib.read(i, head) && head.size() >= 4) {   // (a big packed one is not unpacked to look)
            readable = (ext == "psarc" && memcmp(head.data(), "PSAR", 4) == 0) || (ext == "png" && head[0] == 0x89) ||
                       (ext == "bdae" && head[0] == 'P' && head[1] == 'K') || (ext == "xml" && (head[0] == '<' || head[0] == 0xEF));
            if (ext == "psarc" && readable) {
                // packed in the .vpk: held in memory and read from there
                // (copies: adding entries moves the list)
                std::string path = lib.entries[i].path;
                auto held = std::make_shared<const Bytes>(std::move(head));
                if (indexPsarcAt(diskPath, 0, held->size(), path, lib, held)) lib.entries[i].hidden = true;
            }
        }
        ++checked;
        if (!readable) ++unreadable;
    }
    if (pfs && checked && unreadable * 2 > checked)
        lib.warnings.push_back("This .vpk's files are still under the PS Vita's PFS encryption (a dump straight from the "
                               "console, with sce_pfs/): G Tool does not decrypt them. A copy whose files are already "
                               "decrypted opens: its .psarc archives, .bdae models and pictures.");
}

// Android split packages (.xapk: Netflix's Asphalt Xtreme): the apks in it,
// stored, opened where they are
static void expandStoredApks(Library& lib, size_t from, const std::string& diskPath) {
    size_t end = lib.entries.size();
    for (size_t i = from; i < end; ++i) {
        LibraryEntry& e = lib.entries[i];
        if (!e.zipped || e.zipMethod != 0 || extensionOf(e.path) != "apk" || e.length < 22) continue;
        Bytes lh;
        if (!readRange(diskPath, e.offset, 30, lh)) continue;
        size_t data = (size_t)e.offset + 30 + nzRd16(lh.data() + 26) + nzRd16(lh.data() + 28);
        std::string path = e.path;
        int archive = e.archive;
        if (indexZipRange(diskPath, data, e.length, path, lib, archive)) lib.entries[i].hidden = true;
    }
}

// the .bar archives of Asphalt 4, Asphalt 5 and Ferrari GT inside another file
static void expandBars(Library& lib, size_t before, const std::string& diskPath) {
    for (size_t i = before; i < lib.entries.size(); ++i) {
        if (extensionOf(lib.entries[i].path) != "bar" || lib.entries[i].parent >= 0) continue;
        Bytes bar;
        if (!lib.read(i, bar)) continue;
        // copies: adding entries moves the list
        std::string rel = lib.entries[i].path;
        int archive = lib.entries[i].archive;
        if (isBarArchive(bar.data(), bar.size())) {
            if (addBarItems(lib, bar, rel, archive, (int)i)) lib.entries[i].hidden = true;
        } else if (isA5Bar(bar.data(), bar.size(), bar.size())) {
            // Asphalt 5: the bar kept in memory, its resources read from there
            auto held = std::make_shared<const Bytes>(std::move(bar));
            if (indexA5BarBytes(held, diskPath + "|" + rel, rel, lib)) lib.entries[i].hidden = true;
        } else if (indexFerrariBar(bar, diskPath + "|" + rel, rel, lib)) {
            lib.entries[i].hidden = true;
        }
    }
}

// the textures of a 3DS .cgfx / .ctpk, listed in a folder beside it
static void expandCtrTextures(Library& lib, size_t i) {
    const LibraryEntry e = lib.entries[i];
    Bytes h;
    if (e.lz) {
        if (!lib.read(i, h)) return;
    } else if (e.zipped || !readRange(lib.archives[e.archive].path, e.offset, std::min<size_t>(e.length, 0x20), h) || h.size() < 0x20) return;
    const std::string type = ctrTypeOf(h.data(), h.size());
    if (type != "cgfx" && type != "ctpk") return;
    size_t size = e.length;
    if (e.lz) size = h.size();
    else {
        // the tables only, not the pictures: up to the end of DATA
        size_t want = type == "cgfx" ? (size_t)0x14 + nzRd32(&h[0x18]) : nzRd32(&h[8]);
        if (!readRange(lib.archives[e.archive].path, e.offset, std::min(want, size), h)) return;
    }
    LibraryEntry at = e;
    if (e.lz) at.offset = 0;
    for (LibraryEntry& t : ctrTextureEntries(at, h, size)) {
        if (e.lz) t.parent = (int)i;
        lib.entries.push_back(std::move(t));
    }
}

// what a 3DS image holds: files named by what they are, the packs in it opened
static void expandCtr(Library& lib, size_t before, const std::string& diskPath) {
    unpackShiftedFromIpa(lib, before, diskPath);
    const size_t end = lib.entries.size();
    for (size_t i = before; i < end; ++i) {
        // (a copy: adding entries moves the list)
        const LibraryEntry e = lib.entries[i];
        if (!e.inBar || e.parent >= 0 || e.length < 16 || lib.archives[e.archive].path != diskPath) continue;
        Bytes h;
        if (!readRange(diskPath, e.offset, 16, h)) continue;
        std::string type = ctrTypeOf(h.data(), h.size());
        // (packed: the first bytes of the plain file follow the flag byte)
        if (type.empty() && (h[0] == 0x10 || h[0] == 0x11) && !(h[4] & 0xf0)) {
            type = ctrTypeOf(&h[5], 4);
            if (!type.empty()) {
                lib.entries[i].lz = true;
                lib.entries[i].length = h[1] | (h[2] << 8) | ((uint32_t)h[3] << 16);
                if (extensionOf(e.path) == "lz") lib.entries[i].path = stripExtension(e.path);
            }
        }
        const std::string ext = extensionOf(lib.entries[i].path), kind = classifyByName(lib.entries[i].path);
        if (type == "zip" && ext != "bdae" && !lib.entries[i].lz) {
            const size_t from = lib.entries.size();
            if (indexZipRange(diskPath, e.offset, e.length, e.path, lib, e.archive)) {
                bool model = false;
                for (size_t k = from; k < lib.entries.size(); ++k) model |= extensionOf(lib.entries[k].path) == "bdae";
                if (model && lib.entries.size() - from <= 8) {      // one model, in several builds
                    lib.entries.resize(from);
                    lib.entries[i].path += ".bdae";
                    lib.entries[i].kind = "model";
                } else if (kind != "texture") lib.entries[i].hidden = true;
                else lib.entries.resize(from);
                continue;
            }
        }
        if (!type.empty() && type != "zip" && ext != type && kind != "model" && kind != "texture" && kind != "media") {
            lib.entries[i].path += "." + type;
            lib.entries[i].kind = classifyByName(lib.entries[i].path);
        }
        if (type == "cgfx" || type == "ctpk") expandCtrTextures(lib, i);
        else if (type.empty() && kind != "model" && kind != "texture" && ext != "bar") {
            if (indexCustomPakAt(diskPath, e.offset, e.length, e.path, lib, e.archive, 1) ||
                (memcmp(h.data(), "SB", 2) == 0 && indexSbZipAt(diskPath, e.offset, e.length, e.path, baseName(e.path), lib, e.archive)))
                lib.entries[i].hidden = true;
        }
    }
    expandBars(lib, before, diskPath);
    expandVoxarch(lib, before);
}

bool indexLooseFile(const std::string& diskPath, const std::string& relPath,
                    Library& lib, size_t sizeOnDisk) {
    // GT Racing (Android Free+): its packs as files of their own, named in
    // its code (REBWLOEZC4VWUK.ba5 = objects.ba5); the car packs (.ba0)
    // beside them name the models
    {
        std::string e = lowerAscii(extensionOf(relPath));
        size_t sz = fileSizeOf(diskPath);
        if (e.size() == 3 && e.compare(0, 2, "ba") == 0 && isdigit((unsigned char)e[2]) && sz >= 8 && sz < 0xFFFFFFFFu) {
            Bytes h;
            std::vector<GtPackItem> res;
            if (readRange(diskPath, 0, std::min<size_t>(sz, 2), h)) {
                size_t want = std::min<size_t>(sz, 2 + (size_t)(h[0] | (h[1] << 8)) * 8 + 16);
                if (readRange(diskPath, 0, want, h) && (parseGtPack(h.data(), h.size(), sz, res) || parseGtPack(h.data(), h.size(), sz, res, true))) {
                    std::vector<GtCarSource> cars;
                    if (e == "ba5") {
                        std::error_code ec;
                        std::filesystem::path dir = std::filesystem::u8path(diskPath).parent_path();
                        for (auto& de : std::filesystem::directory_iterator(dir, ec))
                            if (de.is_regular_file(ec) && lowerAscii(de.path().extension().u8string()) == ".ba0")
                                cars.push_back({ de.path().u8string(), 0, (uint32_t)de.file_size(ec), de.path().filename().u8string() });
                    }
                    std::string folder = relPath.substr(0, relPath.size() - baseName(relPath).size());
                    if (!folder.empty() && folder.back() == '/') folder.pop_back();
                    if (indexGtItems(diskPath, sz, folder,
                                     { GtItem{ baseName(relPath), 0, (uint32_t)sz } }, cars, lib))
                        return true;
                }
            }
        }
    }
    // GT Racing's packs under another name (renamed, or from a version whose
    // names are not known): known by what is in them
    {
        const std::string low = lowerAscii(diskPath);
        const size_t sz = fileSizeOf(diskPath);
        const std::string kind = classifyByName(relPath);
        if ((low.find("gtracing") != std::string::npos || low.find("gt racing") != std::string::npos || low.find("gloftgthy") != std::string::npos) &&
            kind != "model" && kind != "texture" && kind != "media" && sz >= 4096 && sz < 0xFFFFFFFFu) {
            Bytes h;
            std::vector<GtPackItem> res;
            if (readRange(diskPath, 0, 2, h) && readRange(diskPath, 0, std::min<size_t>(sz, 2 + (size_t)(h[0] | (h[1] << 8)) * 8 + 16), h) &&
                parseGtPack(h.data(), h.size(), sz, res)) {
                size_t seen = 0, models = 0, pics = 0, tracks = 0;
                for (size_t i = 0; i < res.size() && seen < 24; i += std::max<size_t>(1, res.size() / 24)) {
                    Bytes b;
                    if (res[i].length < 16 || !readRange(diskPath, res[i].offset, 16, b)) continue;
                    ++seen;
                    models += (b[0] == 0x61 || b[0] == 0x65) && b[1] == 0;
                    tracks += memcmp(b.data(), "RDVER", 5) == 0;
                    pics += b[8] == 0x78 && (uint64_t)nzRd32(b.data()) + 8 <= res[i].length;
                }
                const char* as = seen && models * 2 > seen ? "objects.ba5" : seen && pics * 2 > seen ? "textureshires.ba4" : tracks ? "track.ba2" : nullptr;
                if (as) {
                    std::string folder = relPath.substr(0, relPath.size() - baseName(relPath).size()) + stripExtension(baseName(relPath));
                    if (indexGtItems(diskPath, sz, folder, { GtItem{ as, 0, (uint32_t)sz } }, {}, lib)) return true;
                }
            }
        }
    }
    // a Windows Store package (.appx, a zip): its files, and the zips among
    // them opened as folders. The ARM package beside an x86 / x64 one holds
    // the same data: it is listed once. (.eappx is encrypted: a file only.)
    if (lowerAscii(extensionOf(relPath)) == "appx") {
        std::string low = lowerAscii(baseName(relPath));
        for (const char* arm : { "_arm_", "_arm64_" }) {
            size_t at = low.find(arm);
            if (at == std::string::npos) continue;
            size_t name = diskPath.size() - baseName(relPath).size();
            for (const char* other : { "_x86_", "_x64_" }) {
                std::string twin = diskPath;
                twin.replace(name + at, strlen(arm), other);
                if (fileSizeOf(twin) > 0) return true;
            }
        }
        size_t before = lib.entries.size();
        if (low.compare(0, 10, "microsoft.") != 0 && indexZipArchive(diskPath, relPath, lib)) {
            expandNestedZips(lib, before);
            expandVoxarch(lib, before);
            return true;
        }
    }
    {
        std::string e0 = lowerAscii(extensionOf(relPath));
        if ((e0 == "dat" || e0 == "bin") && indexShiftedFile(diskPath, relPath, lib)) return true;
    }
    // an Android expansion file or a zip is a folder of its own. A .bdae is a
    // zip too, but it is one model, not a folder, so it stays a file.
    std::string ext0 = extensionOf(relPath);
    if (ext0 == "iso" && indexIso(diskPath, relPath, lib)) return true;
    for (const char* k : { "3ds", "cci", "cia", "cxi", "app", "romfs", "bin" })
        if (ext0 == k) {
            const size_t before = lib.entries.size();
            if (!indexCtr(diskPath, relPath, lib)) break;
            expandCtr(lib, before, diskPath);
            return true;
        }
    if (ext0 == "nds") {
        const size_t before = lib.entries.size();
        if (indexNds(diskPath, relPath, lib)) { expandCtr(lib, before, diskPath); return true; }
    }
    if (ext0 == "psarc" && indexPsarcAt(diskPath, 0, fileSizeOf(diskPath), relPath, lib)) return true;
    if (ext0 == "pack" && indexJetPack(diskPath, relPath, lib)) return true;
    if (ext0 == "obb" && indexGtObb(diskPath, relPath, lib)) return true;
    if ((ext0 == "obb" || ext0 == "gla") && indexCustomPak(diskPath, relPath, lib)) return true;
    if (ext0 == "gla" && indexSbZipAt(diskPath, 0, fileSizeOf(diskPath), relPath, baseName(relPath), lib, -1))
        return true;
    if (ext0 == "obb" || ext0 == "zip" || ext0 == "apk" || ext0 == "ipa" || ext0 == "dcmp" || ext0 == "jpk" || ext0 == "xapk" || ext0 == "apks" || ext0 == "vpk" || ext0 == "jar") {
        size_t before = lib.entries.size();
        if (indexZipArchive(diskPath, relPath, lib)) {
            if (ext0 == "jpk") expandSoundBanks(lib, before, diskPath);
            if (ext0 == "ipa") unpackShiftedFromIpa(lib, before, diskPath);
            if (ext0 == "xapk" || ext0 == "apks") expandStoredApks(lib, before, diskPath);
            if (ext0 == "vpk") expandVpk(lib, before, diskPath);
            expandVoxarch(lib, before);
            // an iOS game's .bar archives inside the .ipa
            expandBars(lib, before, diskPath);
            return true;
        }
    }
    if (ext0 == "bar") {
        // Asphalt 5's first: its table says so, without reading the (big) file
        if (indexA5BarFile(diskPath, relPath, lib)) return true;
        Bytes bar;
        if (readFile(diskPath, bar) && isBarArchive(bar.data(), bar.size())) {
            int archive = (int)lib.archives.size();
            Archive a;
            a.path = diskPath;
            a.size = bar.size();
            lib.archives.push_back(std::move(a));
            if (addBarItems(lib, bar, relPath, archive, -1)) return true;
            lib.archives.pop_back();
        } else if (indexFerrariBar(bar, diskPath, relPath, lib)) {
            return true;
        }
    }
    LibraryEntry e;
    e.path = relPath;
    e.whole = true;
    e.archive = (int)lib.archives.size();
    e.length = (uint32_t)(sizeOnDisk ? sizeOnDisk : fileSizeOf(diskPath));
    e.kind = classifyByName(e.path);
    Archive a;
    a.path = diskPath;
    a.size = e.length;
    lib.archives.push_back(std::move(a));
    lib.entries.push_back(std::move(e));
    if (isCtrModelPath(relPath) || ext0 == "ctpk" || ext0 == "bctex") expandCtrTextures(lib, lib.entries.size() - 1);
    expandVoxarch(lib, lib.entries.size() - 1);
    return true;
}

// an ADPCM sound (MS or IMA) is handed out as 16-bit PCM, which every player plays
bool Library::read(size_t entryIndex, Bytes& out, std::string* error) {
    if (!readStored(entryIndex, out, error)) return false;
    if (entries[entryIndex].lz) {
        Bytes plain;
        if (!ctrUnpackLz(out, plain)) { if (error) *error = "the file did not unpack"; return false; }
        out.swap(plain);
    }
    if (const LibraryEntry& e = entries[entryIndex]; e.ctrFormat) out = ctrTextureBlob(e.ctrW, e.ctrH, e.ctrFormat - 1, out.data(), out.size());
    if (entries[entryIndex].adpcm || extensionOf(entries[entryIndex].path) == "wav") {
        Bytes pcm;
        if (msAdpcmToPcm(out, pcm)) out.swap(pcm);
    }
    return true;
}

bool Library::readStored(size_t entryIndex, Bytes& out, std::string* error) {
    out.clear();
    if (entryIndex >= entries.size()) {
        if (error) *error = "no such asset";
        return false;
    }
    const LibraryEntry& e = entries[entryIndex];
    if (e.archive < 0 || (size_t)e.archive >= archives.size()) {
        if (error) *error = "asset has no archive";
        return false;
    }
    Archive& arch = archives[e.archive];
    if (e.psarc) return readPsarcEntry(arch, e, out, error);
    if (e.inBar && arch.memory) {
        const Bytes& m = *arch.memory;
        if ((size_t)e.offset + e.packedLength > m.size()) {
            if (error) *error = "the file runs past the end of its archive";
            return false;
        }
        out.assign(m.begin() + e.offset, m.begin() + e.offset + e.packedLength);
        return true;
    }
    if (e.inBar) {
        Bytes stored;
        if (e.parent >= 0) {
            // the archive is itself inside another file (a zip, an .obb):
            // read once and kept, a few of them, while their files are read one
            // after another. Shared by the threads: a thread_local with a
            // destructor is freed too early at a thread's end by MinGW (it
            // crashed at random when many tracks were loaded at once).
            struct Slot { const Library* lib; int parent; std::string path; std::shared_ptr<const Bytes> bytes; uint64_t used; };
            static std::mutex& slotLock = *new std::mutex;
            static std::vector<Slot>& slots = *new std::vector<Slot>;
            static uint64_t slotClock = 0;
            std::shared_ptr<const Bytes> hit;
            {
                std::lock_guard<std::mutex> g(slotLock);
                for (Slot& sl : slots)
                    if (sl.lib == this && sl.parent == e.parent && sl.path == arch.path) { hit = sl.bytes; sl.used = ++slotClock; }
            }
            if (!hit) {
                Bytes b;
                if ((size_t)e.parent >= entries.size() || entries[e.parent].parent >= 0 ||
                    !read((size_t)e.parent, b)) {
                    if (error) *error = "cannot read the archive this file is in";
                    return false;
                }
                hit = std::make_shared<const Bytes>(std::move(b));
                std::lock_guard<std::mutex> g(slotLock);
                bool there = false;                 // (another thread was faster)
                for (const Slot& sl : slots) if (sl.lib == this && sl.parent == e.parent && sl.path == arch.path) there = true;
                if (!there) {
                    // the oldest go: at most 16, and 256 MB past the last 4
                    for (;;) {
                        size_t sum = hit->size(), old = 0;
                        for (size_t i = 0; i < slots.size(); ++i) {
                            sum += slots[i].bytes->size();
                            if (slots[i].used < slots[old].used) old = i;
                        }
                        if (slots.empty() || !(slots.size() >= 16 || (slots.size() >= 4 && sum > ((size_t)256 << 20)))) break;
                        slots.erase(slots.begin() + old);
                    }
                    slots.push_back(Slot{ this, e.parent, arch.path, hit, ++slotClock });
                }
            }
            const Bytes& cache = *hit;
            if ((size_t)e.offset + e.packedLength > cache.size()) {
                if (error) *error = "the file runs past the end of its archive";
                return false;
            }
            stored.assign(cache.begin() + e.offset, cache.begin() + e.offset + e.packedLength);
        } else if (!readRange(arch.path, e.offset, e.packedLength, stored)) {
            if (error) *error = "the file runs past the end of its archive";
            return false;
        }
        if (e.rawDeflate) {
            if (!inflateRaw(stored.data(), stored.size(), out) || (e.length && out.size() != e.length)) {
                if (error) *error = "the file did not inflate";
                return false;
            }
            return true;
        }
        if (!barUnpack(stored.data(), stored.size(), e.barPacked, out)) {
            if (error) *error = "the file did not inflate";
            return false;
        }
        return true;
    }
    if (e.zipped) {
        Bytes lh;
        // (Asphalt 6 / 7's renamed zips have their signatures raised by one)
        if (!readRange(arch.path, e.offset, 30, lh) || !((lh[0] == 'P' && lh[1] == 'K') || e.unshift || e.offset == 0)) {
            if (error) *error = "the zip entry's header is missing";
            return false;
        }
        size_t skip = 30 + (size_t)(lh[26] | (lh[27] << 8)) + (size_t)(lh[28] | (lh[29] << 8));
        Bytes packed;
        if (!readRange(arch.path, (size_t)e.offset + skip, e.packedLength, packed)) {
            if (error) *error = "the zip entry runs past the end of the file";
            return false;
        }
        if (e.zipMethod == 0) { out.swap(packed); return true; }
        if (!inflateRaw(packed.data(), packed.size(), out)) {
            if (error) *error = "the zip entry did not inflate";
            return false;
        }
        return true;
    }
    if (!readFile(arch.path, out)) {
        if (error) *error = "cannot read the file";
        return false;
    }
    if (e.unshift && out.size() >= 4)
        for (int i = 0; i < 4; ++i) out[i] = (uint8_t)(out[i] - (e.unshift == 1 ? i + 1 : 1));
    return true;
}

void Library::clear() {
    archives.clear();
    entries.clear();
    warnings.clear();
}

} // namespace gt
