// main_cli.cpp - G Tool's command line (Windows, Linux and macOS)
//
// The same readers and writers as the window, for batch work: list a game,
// export every model and texture of it, convert one file, or render the
// viewer's picture of a model to a PNG.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

using namespace gt;
namespace fs = std::filesystem;

static int g_jobs = 0;   // --jobs: 0 = every core

static void usage() {
    printf(
"G Tool " GT_VERSION " (command line) - Gameloft racing games, by GM25\n"
"\n"
"  gtool list    <gameFolder>                         every asset, its kind and size\n"
           "  gtool check   <gameFolder>   [words]             every asset opened: what loads, what does not\n"
           "  gtool find    <gameFolder>   <group>             what Find shows: car, track, music, sound, movie, shader\n"
"  gtool convert <gameFolder> <outFolder> [opts]      every model and texture, converted\n"
"  gtool extract <gameFolder> <outFolder> [words]     the original files, unconverted (path holds every word)\n"
"  gtool one     <assetFile>  <outFile>   [opts]      one model (.bdae, .obj, .bg ...) or texture (.tga, .rle ...)\n"
"  gtool render  <modelFile>  <outPng>    [opts]      the viewer's picture of a model\n"
"  gtool anim    <animFile> [modelFile] [out.glb]     an animation: its clips; on a model; saved as .glb\n"
"  gtool samples <gamesFolder> <outFolder>            the few files that help mend what G Tool cannot read yet\n"
"  gtool info    <file>                               what G Tool reads in a file\n"
"\n"
"A file inside an archive (.ipa, .obb, .zip, Asphalt 4's .bar) is named by a path\n"
"through it: ASPHALT4.app/carsb.bar/Cars/BMWM6.obj\n"
"\n"
"Options for convert:\n"
"  --tex  png|jpg|bmp|tga|dds     texture format   (default png)\n"
"  --mdl  fbx|obj|glb             model format     (default fbx)\n"
"  --only textures|models         one kind only\n"
"  --no-model-textures            models without their textures beside them\n"
"\n"
"Options for one:\n"
"  --format F                     fbx, obj, glb / png, jpg, bmp, tga, dds (default: from outFile)\n"
"  --all-lods                     a car with its other LOD files in one model\n"
"  --textures                     the model's textures as PNG beside it, linked\n"
"\n"
"Options for render:\n"
"  --size W H                     image size (default 960 540)\n"
"  --yaw D --pitch D              camera angles, degrees\n"
"  --dist D                       camera distance\n"
"  --at X Y Z                     the point looked at (a spot on a track)\n"
    "  --road N                       stand on a track's road, at spot N of 12\n"
"  --lod NAME                     draw one LOD only (LOD0, LOD3_RACING, HELPERS ...)\n"
"  --all-lods                     load the car's other LOD files too\n"
"  --plain                        no textures\n"
"  --wire / --wire-only           the wireframe over the model / alone\n"
"  --hide part,part               leave these parts out\n"
"  --vcolor                       multiply in the vertex colours\n"
"\n"
"Options for every command:\n"
"  --paint RRGGBB                 the cars' body paint in this colour (hex)\n"
"  --livery N                     Asphalt 9: the cars in their livery N (1, 2 ...)\n"
"  --tyre NAME                    Asphalt 9: the cars' tyre texture (a wrong name lists them)\n"
           "  --best-lod                     exports: the highest detail level only (no lower LODs, helpers)\n"
"  --jobs N                       worker threads for convert (default: all cores)\n"
"\n");
}

// ---- the game's files, by the paths the game uses ----
// Everything under a folder through the library: loose files, and the files
// inside the archives there (.obb / .zip / .apk / .ipa, Asphalt 4's .bar).
struct DiskIndex {
    std::string root;                                   // with a trailing separator
    Library lib;
    std::vector<std::string> rel;                       // relative, '/' separated
    std::vector<size_t> entryOf;                        // rel -> library entry
    std::map<std::string, size_t> byPath;
    std::map<std::string, std::vector<size_t>> byLeaf;  // lower-case leaf -> rel
    void build(const std::string& r) {
        root = r;
        if (!root.empty() && root.back() != '/' && root.back() != '\\') root += "/";
        std::error_code ec;
        std::vector<std::string> files;
        for (auto it = fs::recursive_directory_iterator(fs::u8path(root), fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            std::string p = fs::relative(it->path(), fs::u8path(root), ec).generic_u8string();
            if (ec) continue;
            files.push_back(p);
            if (files.size() > 400000) break;
        }
        std::sort(files.begin(), files.end());
        for (const std::string& p : files) indexLooseFile(root + p, p, lib);
        noteEncrypted(lib);
        setTextureSideReader([this](const std::string& path, Bytes& out) {
            std::string p = byPath.count(path) ? path : find(path);
            return !p.empty() && read(p, out);
        });
        for (size_t i = 0; i < lib.entries.size(); ++i) {
            const LibraryEntry& e = lib.entries[i];
            if (e.hidden) continue;
            byLeaf[lowerAscii(baseName(e.path))].push_back(rel.size());
            byPath[e.path] = rel.size();
            rel.push_back(e.path);
            entryOf.push_back(i);
        }
    }
    bool read(const std::string& p, Bytes& out) {
        auto it = byPath.find(p);
        return it != byPath.end() && lib.read(entryOf[it->second], out);
    }
    // a reference as the game writes it ("3d/Cars/X/Textures/y.tga"): the
    // file whose path ends the same way, else the first of that name
    std::string find(const std::string& ref) const {
        std::string r = ref;
        for (char& c : r) if (c == '\\') c = '/';
        auto it = byLeaf.find(lowerAscii(baseName(r)));
        if (it == byLeaf.end()) {
            // the name the model gives, in another of the game's spellings
            for (const std::string& v : textureLeafVariants(baseName(r))) {
                auto jt = byLeaf.find(lowerAscii(v));
                if (jt != byLeaf.end()) return rel[jt->second[0]];
            }
            return std::string();
        }
        std::string lr = lowerAscii(r);
        size_t best = it->second[0], bestLen = 0;
        for (size_t i : it->second) {
            std::string lp = lowerAscii(rel[i]);
            size_t k = 0;
            while (k < lp.size() && k < lr.size() && lp[lp.size() - 1 - k] == lr[lr.size() - 1 - k]) ++k;
            if (k > bestLen) { bestLen = k; best = i; }
        }
        return rel[best];
    }
    AssetSource source() {
        AssetSource s;
        s.read = [this](const std::string& p, Bytes& out) { return read(p, out); };
        s.find = [this](const std::string& ref) { return find(ref); };
        s.list = [this](const std::string& folder) {
            std::vector<std::string> out;
            std::string pre = folder.empty() ? std::string() : folder + "/";
            for (const std::string& p : rel)
                if (p.compare(0, pre.size(), pre) == 0 && p.find('/', pre.size()) == std::string::npos) out.push_back(p);
            return out;
        };
        s.listDeep = [this](const std::string& folder) {
            std::vector<std::string> out;
            std::string pre = folder.empty() ? std::string() : folder + "/";
            for (const std::string& p : rel)
                if (p.compare(0, pre.size(), pre) == 0) out.push_back(p);
            return out;
        };
        return s;
    }
};

// the folder above a file that holds the game (where "Cars" is), else its own
static std::string gameRootFor(const std::string& file) {
    fs::path p = fs::absolute(fs::u8path(file)).parent_path();
    for (fs::path q = p; !q.empty(); q = q.parent_path()) {
        std::string leaf = lowerAscii(q.filename().u8string());
        if (leaf == "cars") return q.parent_path().u8string();
        if (q == q.parent_path()) break;
    }
    // the file's own folder, or the one above a folder of one kind of asset
    // (never more: the folder above a loose download can be anything)
    std::string leaf = lowerAscii(p.filename().u8string());
    for (const char* k : { "models", "textures", "meshes", "mesh", "tex", "texture", "model",
                           "high", "medium", "low", "vlow" })     // Street Storm: a car's quality folders
        if (leaf == k) return p.parent_path().u8string();
    return p.u8string();
}

static std::string relTo(const std::string& root, const std::string& file) {
    std::error_code ec;
    return fs::relative(fs::absolute(fs::u8path(file)), fs::absolute(fs::u8path(root)), ec).generic_u8string();
}

static bool isContainerName(const std::string& p) {
    std::string e = extensionOf(p);
    return e == "bar" || e == "ipa" || e == "obb" || e == "zip" || e == "apk" || e == "pack";
}

// The asset a command names: a file on disk, or a file inside an archive
// written as a path through it ("ASPHALT4.app/carsb.bar/Cars/BMWM6.obj").
// Builds the index of the game around it and gives its path there.
static bool openAsset(const std::string& in, DiskIndex& idx, std::string& rel, Bytes& raw) {
    std::error_code ec;
    fs::path p = fs::absolute(fs::u8path(in), ec);
    if (fs::is_regular_file(p, ec) && !isContainerName(in)) {
        std::string root = gameRootFor(in);
        idx.build(root);
        rel = relTo(idx.root, in);
        if (idx.read(rel, raw)) return true;
        return readFile(in, raw);
    }
    // the part of the path that is a file on disk: the archive
    fs::path archive = p, rest;
    while (!archive.empty() && !fs::is_regular_file(archive, ec)) {
        if (fs::is_directory(archive, ec)) {
            // a name the index makes up (Asphalt 7's "Scene (file000004).bdae"):
            // the folder is indexed and the asset found in it
            idx.build(archive.u8string());
            rel = rest.generic_u8string();
            while (!rel.empty() && rel.back() == '/') rel.pop_back();
            return idx.read(rel, raw);
        }
        rest = archive.filename() / rest;
        if (archive == archive.parent_path()) return false;
        archive = archive.parent_path();
    }
    if (archive.empty() || !fs::is_regular_file(archive, ec)) return false;
    fs::path top = archive.parent_path();
    // Asphalt 8: the packs are spread over files/assetpacks/<pack>/.../data;
    // the whole of assetpacks is the game (the textures are in other packs)
    for (fs::path q = top; !q.empty(); q = q.parent_path()) {
        if (lowerAscii(q.filename().u8string()) == "assetpacks") { top = q; break; }
        if (q == q.parent_path()) break;
    }
    // the game's folder: above the .app an .ipa unpacks to, else the archive's own
    idx.build(top.u8string());
    rel = relTo(top.u8string(), archive.u8string());
    if (!rest.empty()) rel += "/" + rest.generic_u8string();
    while (!rel.empty() && rel.back() == '/') rel.pop_back();
    return idx.read(rel, raw);
}

static bool decodeRef(DiskIndex& idx, const std::string& ref, Image& img) {
    std::string p = idx.find(textureRefPath(ref));
    Bytes raw;
    if (p.empty() || !idx.read(p, raw)) return false;
    return decodeTextureRef(ref, raw.data(), raw.size(), img);
}

// a model, and its textures beside it as PNG (linked by file name)
static bool writeModelWithTextures(Model m, const std::string& fmt, const std::string& outFile,
                                   DiskIndex& idx, bool textures, int* texWritten, const Animation* anim = nullptr) {
    if (texWritten) *texWritten = 0;
    Bytes out;
    std::string dir = outFile.substr(0, outFile.find_last_of("/\\") + 1);
    if (fmt == "glb") {
        std::string note;
        bool ok = writeGlb(m, out, [&](const std::string& ref) -> Bytes {
            Image img;
            return decodeRef(idx, ref, img) ? encodePng(img) : Bytes();
        }, &note, stripExtension(baseName(outFile)), anim);
        if (!ok) return false;
        printf("  glb: %s\n", note.c_str());
        return writeFile(outFile, out);
    }
    std::map<std::string, std::string> pngFor;
    if (textures) {
        std::map<std::string, int> taken;
        std::vector<std::string> refs;
        for (const Mesh& me : m.meshes) refs.push_back(me.texture);
        for (const Material& mt : m.materials) refs.push_back(mt.normal);
        for (const std::string& ref : refs) {
            if (ref.empty() || pngFor.count(ref)) continue;
            Image img;
            if (!decodeRef(idx, ref, img)) continue;
            std::string leaf = textureRefName(ref);
            std::string png = leaf + ".png";
            for (int k = 2; taken.count(png); ++k) png = leaf + "_" + std::to_string(k) + ".png";
            taken[png] = 1;
            if (writeFile(dir + png, encodePng(img))) {
                pngFor[ref] = png;
                if (texWritten) ++*texWritten;
            }
        }
        for (Mesh& me : m.meshes) { auto it = pngFor.find(me.texture); if (it != pngFor.end()) me.texture = it->second; }
        for (Material& mt : m.materials) {
            auto it = pngFor.find(mt.diffuse); if (it != pngFor.end()) mt.diffuse = it->second;
            it = pngFor.find(mt.normal); if (it != pngFor.end()) mt.normal = it->second;
        }
    }
    return saveModelFile(m, fmt, outFile);
}

// anim <animation.bdae>                          what is in it
// anim <animation> <model> <out.glb>              the model with every animation
// (one moment as a picture: render <model> <out.png> --anim <file> [--clip name] [--time s])
static int cmdAnim(int argc, char** argv) {
    Bytes raw;
    Animation a;
    if (!readFile(argv[2], raw)) { printf("cannot read %s\n", argv[2]); return 1; }
    std::vector<std::string> said;
    const bool any = loadAnyAnimation(raw.data(), raw.size(), a, &said);
    for (const std::string& s : said) printf("  %s\n", s.c_str());
    if (!any) { printf("no animation that can be played in it\n"); return 1; }
    printf("%zu track(s), %zu clip(s), %.2f s, %zu track(s) of other things%s\n", a.tracks.size(), a.clips.size(), a.length, a.skipped,
           animationMoves(a) ? "" : "; one pose, nothing moves");
    if (argc < 5) {
        for (const AnimClip& c : a.clips) printf("  clip  %8.3f %8.3f  %s\n", c.start, c.end, c.name.c_str());
        for (const AnimTrack& t : a.tracks)
            printf("  %-6s %6zu keys  %s\n", t.kind == AnimTrack::Place ? "place" : t.kind == AnimTrack::Turn ? "turn" : "size", t.times.size(), t.node.c_str());
        return 0;
    }
    DiskIndex idx;
    std::string rel;
    if (!openAsset(argv[3], idx, rel, raw)) { printf("cannot read %s\n", argv[3]); return 1; }
    Model m = loadGameModel(rel, raw, idx.source(), false, nullptr);
    if (!m.valid) { printf("the model did not load\n"); return 1; }
    size_t bent = 0;
    for (const Mesh& me : m.meshes) if (me.skin) ++bent;
    printf("%zu of the animation's nodes are in the model (%zu nodes, %zu mesh(es), %zu bent by bones)\n", animationFit(m, a), m.nodes.size(), m.meshes.size(), bent);
    return writeModelWithTextures(m, "glb", argv[4], idx, true, nullptr, &a) ? 0 : 1;
}

static int cmdList(const std::string& folder) {
    DiskIndex idx;
    idx.build(folder);
    size_t models = 0, textures = 0;
    std::map<std::string, size_t> cats;
    for (size_t i : idx.entryOf) {
        const LibraryEntry& e = idx.lib.entries[i];
        printf("%-8s %10u  %s\n", e.kind.c_str(), (unsigned)e.length, e.path.c_str());
        if (e.kind == "model") ++models;
        if (e.kind == "texture") ++textures;
        ++cats[assetCategory(e.path, e.kind)];
    }
    printf("by group:");
    for (const char* k : { "car", "track", "music", "sound", "movie", "shader", "data" }) printf("  %s %zu", k, cats[k]);
    printf("\n");
    printf("%zu asset(s): %zu model(s), %zu texture(s)\n", idx.rel.size(), models, textures);
    for (const std::string& w : idx.lib.warnings) printf("note: %s\n", w.c_str());
    return 0;
}

// what Home > Find shows for a group: car, track, music, sound, movie, shader
static int cmdFind(const std::string& folder, const std::string& group) {
    DiskIndex idx;
    idx.build(folder);
    size_t n = 0;
    std::set<std::string> seen;
    for (size_t i : idx.entryOf) {
        const LibraryEntry& e = idx.lib.entries[i];
        if (assetCategory(e.path, e.kind) != group) continue;
        if ((group == "car" || group == "track") && (e.kind != "model" || isSubPartFile(e.path))) continue;
        std::string key = lowerAscii(baseName(e.path));
        if (key.find(" (file") != std::string::npos) key.resize(key.find(" (file"));
        if (!seen.insert(key).second) continue;       // (Asphalt 6: one car in several files)
        printf("%s\n", baseName(e.path).c_str());
        ++n;
    }
    printf("%zu %s asset(s)\n", n, group.c_str());
    return 0;
}

// Every asset of a game opened the way the viewer opens it: models loaded
// (and their parts without a texture counted), textures decoded, sounds and
// movies looked at. One line per kind of result, with an example.
static int cmdCheck(const std::string& folder, int argc, char** argv, int at) {
    std::vector<std::string> words;
    bool listAll = false;      // --list: every file that does not load, by name
    for (int k = at; k < argc; ++k) {
        if (std::string(argv[k]) == "--list") listAll = true;
        else words.push_back(lowerAscii(argv[k]));
    }
    DiskIndex idx;
    idx.build(folder);
    AssetSource src = idx.source();
    std::mutex mu;
    std::map<std::string, size_t> st;
    std::map<std::string, std::string> ex;
    std::atomic<size_t> next{ 0 };
    auto add = [&](const std::string& k, const std::string& p) {
        std::lock_guard<std::mutex> g(mu);
        ++st[k];
        ex.emplace(k, p);
    };
    auto work = [&] {
        for (size_t i; (i = next++) < idx.rel.size();) {
            const std::string& p = idx.rel[i];
            std::string low = lowerAscii(p);
            bool want = true;
            for (const std::string& w : words) if (low.find(w) == std::string::npos) want = false;
            if (!want) continue;
            const LibraryEntry& e = idx.lib.entries[idx.entryOf[i]];
            std::string ext = extensionOf(p);
            Bytes raw;
            if (e.kind != "model" && e.kind != "texture" && e.kind != "media") { add("listed  ." + ext, p); continue; }
            if (!idx.read(p, raw)) { add(e.kind + "  UNREADABLE ." + ext, p); continue; }
            if (e.kind == "model") {
                Model m = loadGameModel(p, raw, src, false, nullptr, nullptr);
                if (!m.valid) {
                    std::string w = m.warnings.empty() ? "?" : m.warnings[0];
                    if (w.size() > 60) w.resize(60);
                    add("model   no geometry ." + ext + ": " + w, p);
                    if (listAll) { std::lock_guard<std::mutex> g(mu); printf("  %s :: %s\n", p.c_str(), m.warnings.empty() ? "?" : m.warnings[0].c_str()); }
                    continue;
                }
                size_t bare = 0, parts = 0;
                for (const Mesh& me : m.meshes) {
                    if (me.lod == "HELPERS") continue;
                    std::string l = lowerAscii(me.material);
                    if (l.find("glass") != std::string::npos || l.find("shadow") != std::string::npos) continue;
                    ++parts;
                    std::string t = textureRefPath(me.texture);
                    // a part in a colour of its own (paint) or vertex colours is meant so
                    bool white = me.color[0] > 0.97f && me.color[1] > 0.97f && me.color[2] > 0.97f && me.colors.empty();
                    if ((me.texture.empty() || src.find(t).empty()) && white) ++bare;
                }
                add(std::string("model   ok ") + (bare == 0 ? "textured" : bare == parts ? "PLAIN" : "some parts plain") + " ." + ext, p);
            } else if (e.kind == "texture") {
                Image img;
                std::string info;
                if (decodeTextureFile(raw.data(), raw.size(), img, &info) && img.ok()) add("texture ok ." + ext, p);
                else add("texture FAIL ." + ext + ": " + info.substr(0, 50), p);
            } else {
                // what Windows' player is given: a WAV it plays (PCM, IEEE,
                // MS-ADPCM converted), an MP4 / MOV, an MP3 ...
                std::string what = "?";
                if (raw.size() >= 12 && !memcmp(raw.data(), "RIFF", 4) && !memcmp(raw.data() + 8, "WAVE", 4)) {
                    uint16_t f = 0;
                    for (size_t q = 12; q + 10 <= raw.size() && q < 4096;) {
                        uint32_t n;
                        memcpy(&n, raw.data() + q + 4, 4);
                        if (!memcmp(raw.data() + q, "fmt ", 4)) { memcpy(&f, raw.data() + q + 8, 2); break; }
                        q += 8 + n + (n & 1);
                    }
                    what = f == 1 ? "WAV PCM" : f == 3 ? "WAV float" : f == 2 ? "WAV MS-ADPCM (not converted)" : f == 0x11 ? "WAV IMA-ADPCM" : "WAV format " + std::to_string(f);
                } else if (raw.size() >= 8 && !memcmp(raw.data() + 4, "ftyp", 4)) what = "MP4 / MOV";
                else if (raw.size() >= 3 && (!memcmp(raw.data(), "ID3", 3) || (raw[0] == 0xFF && (raw[1] & 0xE0) == 0xE0))) what = "MP3 / AAC";
                else if (raw.size() >= 4 && !memcmp(raw.data(), "OggS", 4)) what = "Ogg";
                else if (raw.size() >= 4 && !memcmp(raw.data(), "caff", 4)) what = "CAF";
                add("media   " + what + " ." + ext, p);
            }
        }
    };
    unsigned n = g_jobs > 0 ? (unsigned)g_jobs : std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < n; ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
    for (const auto& kv : st) printf("%7zu  %s   e.g. %s\n", kv.second, kv.first.c_str(), ex[kv.first].c_str());
    return 0;
}

// one game gone through: every model measured (gt_audit.cpp), every picture
// and sound decoded; written to `f` as text
static void auditGame(const std::string& folder, FILE* f) {
    DiskIndex idx;
    idx.build(folder);
    AssetSource src = idx.source();
    printf("%s: %zu assets\n", folder.c_str(), idx.rel.size());
    fprintf(f, "\n==== %s\n%zu assets\n", folder.c_str(), idx.rel.size());
    for (const std::string& w : idx.lib.warnings) fprintf(f, "note: %s\n", w.c_str());
    struct Line { std::string path, text; };
    std::vector<Line> cars, models;
    std::map<std::string, std::vector<std::string>> bad;    // what -> which
    std::map<std::string, size_t> good;
    std::mutex mu;
    std::atomic<size_t> next{ 0 }, done{ 0 };
    auto one = [&](size_t i) {
        const std::string& p = idx.rel[i];
        const LibraryEntry& e = idx.lib.entries[idx.entryOf[i]];
        std::string ext = lowerAscii(extensionOf(p));
        bool model = e.kind == "model", texture = e.kind == "texture", sound = e.kind == "media" || ext == "mpc";
        if (!model && !texture && !sound) return;
        auto fault = [&](const std::string& what) { std::lock_guard<std::mutex> g(mu); bad[what].push_back(p); };
        auto fine = [&](const char* what) { std::lock_guard<std::mutex> g(mu); ++good[what]; };
        Bytes raw;
        if (!idx.read(p, raw)) { fault("cannot be read (." + ext + ")"); return; }
        if (model) {
            std::string cat = assetCategory(p, e.kind);
            Model m = loadGameModel(p, raw, src, false, nullptr, nullptr);
            if (!m.valid) { fault("model does not open (." + ext + "): " + (m.warnings.empty() ? "?" : m.warnings[0]).substr(0, 70)); return; }
            std::vector<std::string> w = auditModel(m, cat == "car", cat == "track" || m.scene, src);
            size_t tris = 0, parts = 0, pictured = 0;
            for (const Mesh& me : m.meshes) if (me.lod == "LOD0") { tris += me.indices.size() / 3; ++parts; pictured += !me.texture.empty(); }
            std::string t;
            for (const std::string& s : w) t += "\n        ! " + s;
            char head[128];
            snprintf(head, sizeof(head), "%zu parts, %zu with a picture, %zu triangles", parts, pictured, tris);
            std::lock_guard<std::mutex> g(mu);
            if (cat == "car") cars.push_back({ p, (w.empty() ? "ok     " : "LOOK   ") + p + "  (" + head + ")" + t });
            else if (!w.empty()) models.push_back({ p, "LOOK   " + p + "  (" + head + ")" + t });
            ++good[w.empty() ? "models with nothing odd" : "models to look at"];
        } else if (texture) {
            Image img;
            std::string info;
            if (decodeTextureFile(raw.data(), raw.size(), img, &info) && img.ok()) fine("pictures decoded");
            else fault("picture does not decode (." + ext + "): " + info.substr(0, 60));
        } else if (ext == "mpc") {
            if (raw.size() > 4 && (!memcmp(raw.data(), "MPCK", 4) || !memcmp(raw.data(), "MP+", 3))) fine("Musepack sounds whole");
            else fault("sound is not the Musepack its name says");
        } else {
            std::string s = auditSound(raw);
            if (s.empty()) fine("sounds and movies with nothing odd"); else fault("sound: " + s.substr(0, s.find(':')));
        }
    };
    auto work = [&] {
        for (size_t i; (i = next++) < idx.rel.size();) {
            try { one(i); }
            catch (const std::exception& x) { std::lock_guard<std::mutex> g(mu); bad[std::string("failed: ") + x.what()].push_back(idx.rel[i]); }
            size_t n = ++done;
            if (n % 500 == 0) { std::lock_guard<std::mutex> g(mu); printf("  %zu of %zu\r", n, idx.rel.size()); fflush(stdout); }
        }
    };
    unsigned n = g_jobs > 0 ? (unsigned)g_jobs : std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < n; ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
    auto byPath = [](const Line& a, const Line& b) { return a.path < b.path; };
    std::sort(cars.begin(), cars.end(), byPath);
    std::sort(models.begin(), models.end(), byPath);
    for (const auto& g : good) { fprintf(f, "%7zu  %s\n", g.second, g.first.c_str()); printf("%7zu  %s\n", g.second, g.first.c_str()); }
    for (auto& b : bad) {
        std::sort(b.second.begin(), b.second.end());
        printf("%7zu  %s\n", b.second.size(), b.first.c_str());
        fprintf(f, "%7zu  %s\n", b.second.size(), b.first.c_str());
        for (size_t i = 0; i < b.second.size() && i < 10; ++i) fprintf(f, "             %s\n", b.second[i].c_str());
        if (b.second.size() > 10) fprintf(f, "             ... and %zu more\n", b.second.size() - 10);
    }
    fprintf(f, "\n-- every car (%zu)\n", cars.size());
    for (const Line& l : cars) fprintf(f, "%s\n", l.text.c_str());
    fprintf(f, "\n-- tracks and other models to look at (%zu)\n", models.size());
    for (size_t i = 0; i < models.size() && i < 400; ++i) fprintf(f, "%s\n", models[i].text.c_str());
    if (models.size() > 400) fprintf(f, "... and %zu more\n", models.size() - 400);
    fflush(f);
}

// audit <folder> <report.txt> [--each]: a game, or with --each every game
// folder inside it
static int cmdAudit(const std::string& folder, const std::string& report, bool each) {
    std::vector<std::string> games;
    if (each) {
        std::error_code ec;
        for (auto& d : fs::directory_iterator(fs::u8path(folder), ec)) if (d.is_directory(ec)) games.push_back(d.path().u8string());
        std::sort(games.begin(), games.end());
        if (games.empty()) { printf("no game folders in %s\n", folder.c_str()); return 1; }
    } else games.push_back(folder);
    FILE* f = openFile(report, "wb");
    if (!f) { printf("cannot write %s\n", report.c_str()); return 1; }
    fprintf(f, "%s - check\nLOOK marks what was measured as odd; it can be a false alarm.\n", GT_VERSION_LABEL);
    for (const std::string& g : games) auditGame(g, f);
    fclose(f);
    printf("\nReport: %s\n", report.c_str());
    return 0;
}

// every file (or those whose path holds one of the words) as it is in the
// game - out of the .obb / .ipa / packs, unconverted
// the few files that show what G Tool cannot read or place yet, as they are
// in the game, for sending to whoever mends it: small, and nothing else
static int cmdSamples(const std::string& folder, const std::string& outDir) {
    DiskIndex idx;
    idx.build(folder);
    struct Want { const char* dir; size_t most, bytes; std::vector<std::string> from; };
    Want want[] = { { "animations", 12, 8u << 20, {} }, { "inception", 60, 40u << 20, {} }, { "bolide", 60, 40u << 20, {} },
                    { "asphalt5", 400, 25u << 20, {} }, { "cars", 200, 40u << 20, {} } };
    for (const std::string& r : idx.rel) {
        const std::string l = lowerAscii(r), ext = lowerAscii(extensionOf(r)), pad = "/" + l;
        if (ext == "janim") want[0].from.push_back(r);
        const bool pic = ext == "jmodel" || isTexturePath(r);
        if (pic && l.find("inception") != std::string::npos) want[1].from.push_back(r);
        if (pic && l.find("bolide") != std::string::npos) want[2].from.push_back(r);
        // Asphalt 5: the numbered data, and the first track's pieces
        if (l.find("package_general.bar/") != std::string::npos && (ext == "bin" || pad.find("/1000") != std::string::npos || pad.find("/1001") != std::string::npos || pad.find("/1002") != std::string::npos))
            want[3].from.push_back(r);
        // cars whose wheels, rims or lamps were wrong, with their pictures
        bool car = l.find("/car_2741.ugt") != std::string::npos || l.find("audi_r8gt_2010") != std::string::npos;
        for (const char* k : { "10_body", "17_body", "22_body", "40_body", "80_body", "83_car_83" })
            car |= pad.find("_objects/models/" + std::string(k) + ".model") != std::string::npos;
        if (car && isModelPath(r)) {
            Bytes raw;
            if (!idx.read(r, raw)) continue;
            want[4].from.push_back(r);
            const AssetSource src = idx.source();
            std::set<std::string> pics;
            for (const Mesh& me : loadGameModel(r, raw, src, false).meshes) {
                const std::string p = textureRefPath(me.texture), at = p.empty() ? p : idx.byPath.count(p) ? p : src.find(p);
                if (!at.empty()) pics.insert(at);
            }
            want[4].from.insert(want[4].from.end(), pics.begin(), pics.end());
        }
    }
    int files = 0;
    for (Want& w : want) {
        size_t n = 0, bytes = 0;
        const size_t step = !strcmp(w.dir, "animations") ? std::max<size_t>(1, w.from.size() / w.most) : 1;     // from all over, not one car's
        for (size_t i = 0; i < w.from.size() && n < w.most; i += step) {
            Bytes raw;
            if (!idx.read(w.from[i], raw) || bytes + raw.size() > w.bytes) continue;
            const std::string target = joinPath(joinPath(outDir, w.dir), w.from[i]);
            makeDirsFor(target);
            if (writeFile(target, raw)) { ++n; bytes += raw.size(); }
        }
        files += (int)n;
        printf("%-12s %3zu file(s), %zu KB%s\n", w.dir, n, bytes / 1024, w.from.empty() ? "  (not found in this folder)" : "");
    }
    return files ? 0 : 1;
}

static int cmdExtract(const std::string& folder, const std::string& outDir, int argc, char** argv, int at) {
    std::vector<std::string> words;
    for (int k = at; k < argc; ++k) words.push_back(lowerAscii(argv[k]));
    DiskIndex idx;
    idx.build(folder);
    int ok = 0, bad = 0;
    size_t bytes = 0;
    for (const std::string& r : idx.rel) {
        std::string low = lowerAscii(r);
        bool want = true;
        for (const std::string& w : words) if (low.find(w) == std::string::npos) want = false;
        if (!want) continue;
        Bytes raw;
        std::string target = joinPath(outDir, r);
        makeDirsFor(target);
        if (idx.read(r, raw) && writeFile(target, raw)) {
            ++ok;
            bytes += raw.size();
            printf("file    %s (%zu bytes)\n", r.c_str(), raw.size());
        } else {
            ++bad;
            printf("FAILED  %s\n", r.c_str());
        }
    }
    printf("%d file(s) written (%zu bytes), %d failed\n", ok, bytes, bad);
    return bad ? 2 : 0;
}

static int cmdConvert(const std::string& folder, const std::string& outDir, int argc, char** argv, int at) {
    std::string tex = "png", mdl = "fbx", only;
    bool modelTextures = true;
    for (int k = at; k < argc; ++k) {
        std::string a = argv[k];
        if (a == "--tex" && k + 1 < argc) tex = argv[++k];
        else if (a == "--mdl" && k + 1 < argc) mdl = argv[++k];
        else if (a == "--only" && k + 1 < argc) only = argv[++k];
        else if (a == "--no-model-textures") modelTextures = false;
    }
    DiskIndex idx;
    idx.build(folder);
    AssetSource src = idx.source();
    std::vector<const std::string*> work;
    for (const std::string& r : idx.rel) {
        bool model = isModelPath(r), texture = isTexturePath(r);
        if (!model && !texture) continue;
        if (only == "textures" && !texture) continue;
        if (only == "models" && !model) continue;
        work.push_back(&r);
    }
    // every file on its own: the workers take the next one in turn, and the
    // lines come out whole
    std::atomic<int> ok{0}, bad{0}, texs{0};
    std::atomic<size_t> next{0};
    std::mutex printLock;
    auto say = [&](const std::string& line) { std::lock_guard<std::mutex> g(printLock); fputs(line.c_str(), stdout); };
    auto worker = [&]() {
        for (;;) {
            size_t i = next++;
            if (i >= work.size()) return;
            const std::string& r = *work[i];
            bool model = isModelPath(r);
            Bytes raw;
            if (!idx.read(r, raw)) { ++bad; say("FAILED  " + r + ": unreadable\n"); continue; }
            if (model) {
                std::vector<std::string> rep;
                Model m = loadGameModel(r, raw, src, false, &rep);
                std::string out = joinPath(outDir, stripExtension(r) + "." + mdl);
                makeDirsFor(out);
                int nt = 0;
                if (m.valid && writeModelWithTextures(m, mdl, out, idx, modelTextures, &nt)) {
                    ++ok;
                    texs += nt;
                    say("model   " + r + " -> " + out + " (" + std::to_string(m.meshes.size()) + " parts)\n");
                } else {
                    ++bad;
                    say("FAILED  " + r + ": " + (m.warnings.empty() ? std::string("?") : m.warnings[0]) + "\n");
                }
            } else {
                Image img;
                std::string info;
                Bytes out;
                std::string target = joinPath(outDir, exportStem(r) + "." + tex);
                if (decodeTextureFile(raw.data(), raw.size(), img, &info) && encodeImageAs(img, tex, out)) {
                    makeDirsFor(target);
                    if (writeFile(target, out)) {
                        ++ok;
                        say("texture " + r + " -> " + target + " (" + info + ")\n");
                        continue;
                    }
                }
                ++bad;
                say("FAILED  " + r + ": " + (info.empty() ? std::string("not a picture G Tool decodes") : info) + "\n");
            }
        }
    };
    int n = g_jobs > 0 ? g_jobs : (int)std::max(1u, std::thread::hardware_concurrency());
    n = (int)std::min<size_t>((size_t)n, std::max<size_t>(1, work.size()));
    std::vector<std::thread> pool;
    for (int t = 1; t < n; ++t) pool.emplace_back(worker);
    worker();
    for (auto& t : pool) t.join();
    printf("%d written, %d failed%s\n", ok.load(), bad.load(),
           texs ? (", " + std::to_string(texs.load()) + " model texture(s) beside the models").c_str() : "");
    return bad ? 2 : 0;
}

static int cmdOne(const std::string& in, const std::string& outFile, int argc, char** argv, int at) {
    std::string fmt = extensionOf(outFile);
    bool allLods = false, textures = false;
    for (int k = at; k < argc; ++k) {
        std::string a = argv[k];
        if (a == "--format" && k + 1 < argc) fmt = argv[++k];
        else if (a == "--all-lods") allLods = true;
        else if (a == "--textures") textures = true;
    }
    Bytes raw;
    DiskIndex idx;
    std::string rel;
    if (!openAsset(in, idx, rel, raw)) { printf("cannot read %s\n", in.c_str()); return 1; }
    if (isModelPath(in) || isBdae(raw.data(), raw.size())) {
        if (fmt != "fbx" && fmt != "obj" && fmt != "glb") fmt = "fbx";
        std::vector<std::string> rep;
        BdaeInfo info;
        Model m = loadGameModel(rel, raw, idx.source(), allLods, &rep, &info);
        for (const std::string& w : m.warnings) printf("  note: %s\n", w.c_str());
        for (const std::string& r : rep) printf("  %s\n", r.c_str());
        if (!m.valid) { printf("%s: not a model G Tool reads\n", in.c_str()); return 1; }
        if (exportBestLodOnly()) m = bestLodOf(m);      // (so the counts below are what is written)
        std::string out = outFile;
        if (extensionOf(out) != fmt) out = stripExtension(out) + "." + fmt;
        int nt = 0;
        if (!writeModelWithTextures(m, fmt, out, idx, textures, &nt)) { printf("could not write %s\n", out.c_str()); return 1; }
        size_t tris = 0, verts = 0;
        for (const Mesh& me : m.meshes) { tris += me.indices.size() / 3; verts += me.positions.size() / 3; }
        printf("wrote %s: %zu part(s), %zu triangles, %zu vertices, %zu empties%s\n", out.c_str(),
               m.meshes.size(), tris, verts, m.points.size(),
               nt ? (", " + std::to_string(nt) + " texture(s)").c_str() : "");
        return 0;
    }
    Image img;
    std::string info;
    if (!decodeTextureFile(raw.data(), raw.size(), img, &info)) {
        printf("%s: %s\n", in.c_str(), info.empty() ? "not a picture G Tool decodes" : info.c_str());
        return 1;
    }
    if (fmt != "png" && fmt != "jpg" && fmt != "bmp" && fmt != "tga" && fmt != "dds") fmt = "png";
    Bytes out;
    std::string target = outFile;
    if (extensionOf(target) != fmt) target = stripExtension(target) + "." + fmt;
    if (!encodeImageAs(img, fmt, out) || !writeFile(target, out)) { printf("could not write %s\n", target.c_str()); return 1; }
    printf("wrote %s: %d x %d, %d channels (%s)\n", target.c_str(), img.width, img.height, img.channels, info.c_str());
    return 0;
}

static int cmdRender(const std::string& in, const std::string& outPng, int argc, char** argv, int at) {
    int W = 960, H = 540;
    float yaw = 35, pitch = 14, dist = -1, look[3] = { 0, 0, 0 };
    bool lookAt = false;
    int road = -1;
    std::string lod, animFile, clip;
    float when = 0;
    bool allLods = false, plain = false, vcolor = false, lodGiven = false;
    int wire = 0;
    std::set<std::string> hide;
    for (int k = at; k < argc; ++k) {
        std::string a = argv[k];
        if (a == "--size" && k + 2 < argc) { W = atoi(argv[++k]); H = atoi(argv[++k]); }
        else if (a == "--yaw" && k + 1 < argc) yaw = (float)atof(argv[++k]);
        else if (a == "--pitch" && k + 1 < argc) pitch = (float)atof(argv[++k]);
        else if (a == "--dist" && k + 1 < argc) dist = (float)atof(argv[++k]);
        else if (a == "--at" && k + 3 < argc) { for (float& c : look) c = (float)atof(argv[++k]); lookAt = true; }
        else if (a == "--lod" && k + 1 < argc) { lod = argv[++k]; lodGiven = true; }
        else if (a == "--road" && k + 1 < argc) road = atoi(argv[++k]);
        else if (a == "--anim" && k + 1 < argc) animFile = argv[++k];
        else if (a == "--clip" && k + 1 < argc) clip = argv[++k];
        else if (a == "--time" && k + 1 < argc) when = (float)atof(argv[++k]);
        else if (a == "--all-lods") allLods = true;
        else if (a == "--plain") plain = true;
        else if (a == "--vcolor") vcolor = true;
        else if (a == "--wire") wire = 1;
        else if (a == "--wire-only") wire = 2;
        else if (a == "--hide" && k + 1 < argc) {
            std::string list = argv[++k], w;
            for (char c : list + ",") { if (c == ',') { if (!w.empty()) hide.insert(w); w.clear(); } else w += c; }
        }
    }
    Bytes raw;
    DiskIndex idx;
    std::string rel;
    if (!openAsset(in, idx, rel, raw)) { printf("cannot read %s\n", in.c_str()); return 1; }
    std::vector<std::string> rep;
    Model m = loadGameModel(rel, raw, idx.source(), allLods, &rep);
    for (const std::string& r : rep) printf("  %s\n", r.c_str());
    if (!m.valid) { printf("%s: not a model\n", in.c_str()); return 1; }
    RenderView v;
    v.textured = !plain;
    v.vertexColors = vcolor;
    v.wire = wire;
    v.hiddenParts = hide;
    v.lodFilter = lodGiven ? lod : bdaeLodName(in);
    frameModel(m, v);
    v.yaw = yaw * 3.14159265f / 180.0f;
    v.pitch = pitch * 3.14159265f / 180.0f;
    if (dist > 0) v.distance = dist;
    if (lookAt) for (int k = 0; k < 3; ++k) v.centre[k] = look[k];
    if (road >= 0) standOnRoad(m, v, road);
    if (!animFile.empty()) {
        Bytes ar;
        Animation an;
        if (!readFile(animFile, ar) || !loadAnyAnimation(ar.data(), ar.size(), an)) { printf("%s: no animation\n", animFile.c_str()); return 1; }
        AnimClip c = an.clips[0];
        for (const AnimClip& x : an.clips) if (x.name == clip) c = x;
        Model p;
        poseModel(m, an, c.start + when, p);
        m = std::move(p);
    }
    std::vector<Image> store(m.meshes.size());
    std::vector<const Image*> tex(m.meshes.size(), nullptr);
    std::map<std::string, size_t> done;
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        const std::string& t = m.meshes[i].texture;
        if (t.empty()) continue;
        auto it = done.find(t);
        if (it != done.end()) { tex[i] = store[it->second].ok() ? &store[it->second] : nullptr; continue; }
        done[t] = i;
        if (decodeRef(idx, t, store[i])) tex[i] = &store[i];
    }
    Image frame;
    renderModel(m, v, plain ? nullptr : &tex, W, H, frame);
    if (!writeFile(outPng, encodePng(frame))) { printf("cannot write %s\n", outPng.c_str()); return 1; }
    printf("wrote %s\n", outPng.c_str());
    return 0;
}

static int cmdInfo(const std::string& in) {
    Bytes raw;
    if (!readFile(in, raw)) {
        DiskIndex idx;
        std::string rel;
        if (!openAsset(in, idx, rel, raw)) { printf("cannot read %s\n", in.c_str()); return 1; }
    }
    if (isA4ModelPath(in) || isGtrModelPath(in) || isAoModelPath(in) || isClaraLevelPath(in) || isJetTrackPath(in) || isJetModelPath(in) || isUgtModelPath(in) ||
        (extensionOf(in) == "bdae" && getenv("GT_INFO_FULL"))) {
        DiskIndex idx;
        std::string rel;
        Bytes again;
        openAsset(in, idx, rel, again);
        std::vector<std::string> rep;
        Model m = loadGameModel(rel, raw, idx.source(), false, &rep);
        for (const std::string& r : rep) printf("  %s\n", r.c_str());
        for (const Mesh& me : m.meshes)
            printf("  part %-28s %-10s %6zu tris %6zu verts  %s\n", me.name.c_str(), me.lod.c_str(), me.indices.size() / 3,
                   me.positions.size() / 3, textureRefPath(me.texture).c_str());
        for (const Hardpoint& h : m.points)
            printf("  empty %-30s %8.3f %8.3f %8.3f\n", h.name.c_str(), h.pos[0], h.pos[1], h.pos[2]);
        for (const std::string& w : m.warnings) printf("  note: %s\n", w.c_str());
        return m.valid ? 0 : 1;
    }
    if (isBdae(raw.data(), raw.size())) {
        BdaeInfo info;
        Model m = loadBdae(raw.data(), raw.size(), bdaeLodName(in), &info);
        printf("Glitch BDAE: %s, %s, BRES %zu bytes\n", info.inner.c_str(), info.compression.c_str(), info.bresSize);
        printf("%d geometries, %d materials, %d textures, %d nodes\n", info.geometries, info.materials,
               info.textures, info.nodes);
        for (const std::string& t : info.texturePaths) printf("  texture %s\n", t.c_str());
        for (const Mesh& me : m.meshes)
            printf("  part %-28s lod %-12s material %-24s %6zu tris %6zu verts%s%s  %s\n", me.part.c_str(),
                   me.lod.c_str(), me.material.c_str(), me.indices.size() / 3, me.positions.size() / 3,
                   me.uvs.empty() ? "" : " uv", me.colors.empty() ? "" : " colour", me.texture.c_str());
        for (const Hardpoint& h : m.points)
            printf("  empty %-30s %8.3f %8.3f %8.3f\n", h.name.c_str(), h.pos[0], h.pos[1], h.pos[2]);
        for (const std::string& w : m.warnings) printf("  note: %s\n", w.c_str());
        return m.valid ? 0 : 1;
    }
    Image img;
    std::string info;
    if (decodeTextureFile(raw.data(), raw.size(), img, &info)) {
        printf("%s\n%d x %d, %d channels\n", info.c_str(), img.width, img.height, img.channels);
        return 0;
    }
    std::string t = assetText(in, raw.data(), raw.size());
    if (!t.empty()) {
        TxFile tx = parseTx(t);
        if (tx.ok && !tx.materials.empty()) {
            printf("model description for %s: %zu material(s)\n", tx.base.c_str(), tx.materials.size());
            for (const TxMaterial& m : tx.materials) {
                printf("  %-28s %s", m.name.c_str(), m.technique.c_str());
                if (m.hasMainColor) printf("  colour %.2f %.2f %.2f", m.mainColor[0], m.mainColor[1], m.mainColor[2]);
                printf("\n");
                for (auto& s : m.samplers) printf("      %-20s %s\n", s.first.c_str(), s.second.c_str());
            }
            return 0;
        }
        printf("text, %zu bytes\n", raw.size());
        return 0;
    }
    printf("%s: %zu bytes, not a format G Tool reads\n", in.c_str(), raw.size());
    return 1;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    // the arguments as UTF-8: a folder's name can have letters outside the
    // system's code page
    std::vector<std::string> utf8;
    std::vector<char*> ptrs;
    {
        int n = 0;
        if (wchar_t** w = CommandLineToArgvW(GetCommandLineW(), &n)) {
            for (int i = 0; i < n; ++i) {
                int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
                std::string s((size_t)std::max(len, 1), 0);
                WideCharToMultiByte(CP_UTF8, 0, w[i], -1, &s[0], len, nullptr, nullptr);
                s.resize(strlen(s.c_str()));
                utf8.push_back(s);
            }
            LocalFree(w);
            for (std::string& s : utf8) ptrs.push_back(&s[0]);
            ptrs.push_back(nullptr);
            argc = n;
            argv = ptrs.data();
        }
    }
    SetConsoleOutputCP(CP_UTF8);
#endif
    // the options every command takes, taken out before the command reads its own
    {
        int w = 1;
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--paint" && i + 1 < argc) {
                std::string h = argv[++i];
                if (!h.empty() && h[0] == '#') h = h.substr(1);
                setPaintOverride((int64_t)strtoul(h.c_str(), nullptr, 16));
                continue;
            }
            if (a == "--livery" && i + 1 < argc) { setLiveryForAll(atoi(argv[++i])); continue; }
            if (a == "--tyre" && i + 1 < argc) {
                std::string want = lowerAscii(argv[++i]);
                bool found = false;
                for (const auto& y : tyreChoices())
                    if (lowerAscii(y.second) == want) { setTyreOverride(y.first); found = true; }
                if (!found) {
                    printf("no such tyre; there are:\n");
                    for (const auto& y : tyreChoices()) printf("  %s\n", y.second.c_str());
                    return 1;
                }
                continue;
            }
            if (a == "--jobs" && i + 1 < argc) { g_jobs = std::max(1, atoi(argv[++i])); continue; }
            if (a == "--best-lod") { setExportBestLodOnly(true); continue; }
            argv[w++] = argv[i];
        }
        argc = w;
    }
    if (argc < 3) { usage(); return 1; }
    std::string cmd = argv[1];
    try {
        if (cmd == "list") return cmdList(argv[2]);
        if (cmd == "anim") return cmdAnim(argc, argv);
        if (cmd == "check") return cmdCheck(argv[2], argc, argv, 3);
        if (cmd == "find" && argc >= 4) return cmdFind(argv[2], argv[3]);
        if (cmd == "info") return cmdInfo(argv[2]);
        if (argc < 4) { usage(); return 1; }
        if (cmd == "audit") return cmdAudit(argv[2], argv[3], argc > 4 && std::string(argv[4]) == "--each");
        if (cmd == "convert") return cmdConvert(argv[2], argv[3], argc, argv, 4);
        if (cmd == "samples") return cmdSamples(argv[2], argv[3]);
        if (cmd == "extract") return cmdExtract(argv[2], argv[3], argc, argv, 4);
        if (cmd == "one") return cmdOne(argv[2], argv[3], argc, argv, 4);
        if (cmd == "render") return cmdRender(argv[2], argv[3], argc, argv, 4);
    } catch (const std::exception& e) {
        printf("error: %s\n", e.what());
        return 3;
    }
    usage();
    return 1;
}
