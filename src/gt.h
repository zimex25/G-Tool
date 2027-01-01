// gt.h - G Tool: asset viewer and exporter for Gameloft's racing games
//
// Portable C++17, no external dependencies. The command-line tool builds on
// Windows, Linux and macOS; the GUI is Windows-only.
//
// Gameloft's Glitch engine, as Overdrive City ships it:
//   .bdae  - a model: a ZIP holding little_endian_quantized.bdae, which is a
//            GCBF (chunked LZ4) around a "BRES" resource file - geometry,
//            materials, textures by path, and the node tree that places the
//            parts (wheels, lights, helpers)
//   .tga   - a texture, whatever the extension says: a GCBF around a KTX
//            (ETC1 / ETC2 / RGBA8), a ZIP "SPLIT" pair of rgb.ktx + alpha.ktx
//            (ETC1 has no alpha, so it rides in a second picture), or a plain
//            Targa
//   .tx    - JSON beside a model: which textures its materials take, the
//            paint colour, the technique
//
// The engine part of this code (image codecs, the FBX / OBJ / glTF writers,
// the viewer) comes from Monkey Tool, by the same author.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <string>
#include <set>
#include <memory>
#include <vector>
#include <map>
#include <array>
#include <functional>

#if defined(_WIN32) && !defined(__MINGW32__) && !defined(_MSC_VER)
// 64-bit file positions (_fseeki64 / _ftelli64) come from the Windows C
// runtime's stdio.h; this is only for the syntax check's stand-in headers
extern "C" int _fseeki64(FILE*, long long, int);
extern "C" long long _ftelli64(FILE*);
#endif

#define GT_VERSION "1.1.3"
#define GT_VERSION_LABEL "G Tool 1.1.3"

namespace gt {

using Bytes = std::vector<uint8_t>;

// ---------------------------------------------------------------- utility
// fopen for a UTF-8 path, on Windows as well
FILE* openFile(const std::string& path, const char* mode);
bool readFile(const std::string& path, Bytes& out);
bool writeFile(const std::string& path, const uint8_t* data, size_t len);
bool writeFile(const std::string& path, const Bytes& data);
void makeDirsFor(const std::string& filePath);
std::string joinPath(const std::string& a, const std::string& b);
std::string extensionOf(const std::string& path);    // lower case, no dot
std::string stripExtension(const std::string& path);
std::string baseName(const std::string& path);
size_t fileSizeOf(const std::string& path);
// `length` bytes at `offset` of a file, without reading the rest
bool readRange(const std::string& path, size_t offset, size_t length, Bytes& out);
std::string lowerAscii(std::string s);

// ------------------------------------------------------------- inflate
// Raw DEFLATE (RFC1951), zlib and gzip, written here so the library has no
// zlib dependency; and the other way, for the PNG writer.
bool inflateRaw(const uint8_t* src, size_t srcLen, Bytes& out, size_t* consumed = nullptr);
bool inflateZlib(const uint8_t* src, size_t srcLen, Bytes& out, size_t* consumed = nullptr);
bool inflateGzip(const uint8_t* src, size_t srcLen, Bytes& out, size_t* consumed = nullptr);
Bytes deflateRaw(const uint8_t* src, size_t len);
Bytes zlibCompress(const uint8_t* src, size_t len);
Bytes gzipCompress(const uint8_t* src, size_t len);
uint32_t crc32Of(const uint8_t* src, size_t len);
// The names of a Voxarch1 sound archive's records, one per record ("" where
// it cannot be told). d holds its header, tables and names; isMpc says, per
// record, whether its data is Musepack.
std::vector<std::string> voxarchNames(const uint8_t* d, size_t n, const std::vector<bool>& isMpc);
// Zstandard frames (RFC 8878); `expected` is the unpacked size (0 = unknown)
bool isZstd(const uint8_t* d, size_t n);
bool zstdDecompress(const uint8_t* d, size_t n, size_t expected, Bytes& out);
// LZ4 block (no frame header); `expected` is the unpacked size (0 = unknown)
bool lz4DecompressBlock(const uint8_t* src, size_t n, size_t expected, Bytes& out);

// ------------------------------------------------------------- Gameloft containers
// GCBF: Gameloft's chunked compression. "GCBF", a version, the size of the
// header, then one (unpacked end, packed end) pair per chunk; each chunk is
// "padA" + a codec tag (" 4zL" = LZ4), its sizes, a checksum and the data.
bool isGcbf(const uint8_t* data, size_t len);
bool gcbfDecompress(const uint8_t* data, size_t len, Bytes& out, std::string* error = nullptr,
                    std::string* info = nullptr);

// A ZIP held in memory (a .bdae, a SPLIT texture): its members and their bytes
struct ZipMember {
    std::string name;
    uint16_t method = 0;           // 0 stored, 8 deflate
    uint32_t localOffset = 0, packedSize = 0, size = 0;
};
bool isZip(const uint8_t* data, size_t len);
std::vector<ZipMember> zipMembers(const uint8_t* data, size_t len);
bool zipRead(const uint8_t* data, size_t len, const ZipMember& m, Bytes& out);
bool zipReadNamed(const uint8_t* data, size_t len, const std::string& name, Bytes& out);

// ------------------------------------------------------------- library
// Where an asset lives, rather than the asset itself. The bytes are produced
// when something asks for them, so nothing is ever written to disk.
struct LibraryEntry {
    std::string path;      // as the tree shows it
    std::string kind;      // texture | model | data | media | other
    int archive = -1;
    uint32_t offset = 0, length = 0;
    bool whole = false;    // a loose file: the archive is itself the asset
    // an entry of a .zip / .obb / .apk: `offset` is its local header,
    // `length` the unpacked size, `packedLength` what is stored
    bool zipped = false;
    uint16_t zipMethod = 0;
    uint32_t packedLength = 0;
    // a file inside another asset (an Asphalt 4 .bar): `offset` / `length`
    // are within the parent entry's bytes, and `barPacked` says it is zlib
    // there. A parent of -1 with barPacked set: the range is in the file on
    // disk itself.
    int parent = -1;
    bool barPacked = false;
    bool inBar = false;
    bool rawDeflate = false;   // a raw DEFLATE stream (GT Racing 2's "SB" zips)
    // Asphalt 6 / 7's renamed files (file000004.dat): their first four bytes
    // are raised by 1, 2, 3, 4 (unshift 1) or by 1 each (unshift 2)
    uint8_t unshift = 0;
    // a container listed so its files can be read: not shown in the tree
    bool hidden = false;
    bool adpcm = false;        // MS-ADPCM WAV, handed out as PCM (Asphalt 9's sounds)
    // a file of a .psarc (PS Vita): `offset` its first block in the file on
    // disk, `psarcBlock` that block's place in the archive's table
    bool psarc = false;
    uint32_t psarcBlock = 0;
    // Nintendo 3DS: packed with LZ10 / LZ11; a texture of a .cgfx / .ctpk
    // (its size, and its format + 1), handed out with a small header
    bool lz = false;
    uint16_t ctrW = 0, ctrH = 0;
    uint8_t ctrFormat = 0;
};

struct Archive {
    std::string path;
    size_t size = 0;          // its size on disk, for range checks
    // an archive held in memory (a big .bar inflated once out of an .ipa):
    // its entries' offsets are into these bytes
    std::shared_ptr<const Bytes> memory;
    // a .psarc: each block's stored size, and the size blocks unpack to
    std::shared_ptr<const std::vector<uint32_t>> psarcBlocks;
    uint32_t psarcBlockSize = 0;
};

struct Library {
    std::vector<Archive> archives;
    std::vector<LibraryEntry> entries;
    std::vector<std::string> warnings;

    bool read(size_t entryIndex, Bytes& out, std::string* error = nullptr);
    void clear();
    // the bytes as stored (read() hands sounds out as PCM)
    bool readStored(size_t entryIndex, Bytes& out, std::string* error);
};

// every file inside a .zip / .obb / .apk / .ipa, listed under `relPrefix`
bool indexZipArchive(const std::string& diskPath, const std::string& relPrefix, Library& lib);
// Asphalt 5's .bar: u16 count, count x u32 offset (from the end of the table);
// each item a pack of numbered resources (the GT Racing .ba layout) or a .bar again
bool isA5Bar(const uint8_t* d, size_t n, size_t total);
// GT Racing 2's "SB" packs: a zip whose local headers start "SB" instead of
// "PK\3\4" and are XORed with the pack's own file name (car_meshes.gla)
bool isSbZip(const uint8_t* d, size_t n);
// GT Racing 2's CustomPak (.obb, and the .gla packs inside, listed as folders)
bool indexCustomPak(const std::string& diskPath, const std::string& relPrefix, Library& lib);
// Asphalt 9's .pack: a zip of hash-named files, sorted by what they hold
bool indexJetPack(const std::string& diskPath, const std::string& relPath, Library& lib);
// one loose file; an .obb / .zip / .apk / .ipa, and an Asphalt 4 .bar, is
// opened as the folder it is
bool indexLooseFile(const std::string& diskPath, const std::string& relPath,
                    Library& lib, size_t sizeOnDisk = 0);
// the files of the .bar archives a library entry holds (an .ipa's), listed
// under the archive's own path; returns how many were added
size_t expandBarEntries(Library& lib);

// ---- Asphalt 4's .bar archive ----
struct BarItem {
    std::string name;          // '/' separated
    uint32_t offset = 0, length = 0;   // within the archive
    bool packed = false;       // zlib, after a big-endian u32 of its size
};
bool parseBarDirectory(const uint8_t* data, size_t len, std::vector<BarItem>& out);
bool isBarArchive(const uint8_t* data, size_t len);
bool barUnpack(const uint8_t* data, size_t len, bool packed, Bytes& out);

// ---- GT Racing: Motor Academy's .obb and its numbered .ba packs ----
struct GtPackItem {
    uint32_t id = 0;
    uint32_t offset = 0, length = 0;   // within the pack
};
// `data` holds at least the pack's table; `packSize` is the whole pack's size
bool parseGtPack(const uint8_t* data, size_t len, size_t packSize, std::vector<GtPackItem>& out, bool cut = false);
// the .obb's scrambled file names, unscrambled ("VWEZY3VWWUTAEZUK.ba4" ->
// "textures.ba4"); a name it cannot read comes back as it was
std::string gtrDecodeName(const std::string& name);
// every file of a GT Racing .obb, the packs' resources as files of their own
bool indexGtObb(const std::string& diskPath, const std::string& relPrefix, Library& lib);
std::string gtrModelLabel(const uint8_t* data, size_t len, uint32_t id);

// ------------------------------------------------------------- game profiles
// What the tool needs to know about one game. G Tool opens with a profile
// picker, so support for another of Gameloft's racing games is a profile
// plus whatever format readers it needs - not a second program.
struct GameProfile {
    std::string id;             // "overdrive_city"
    std::string name;           // "Overdrive City"
    std::string publisher;
    std::string engine;         // "Glitch (BDAE)"
    std::string folderHint;     // the folder the user is asked to point at
    std::string note;           // what is supported, shown when it is not yet
    bool supported = true;
    int iconResource = 0;       // the picker's app icon (PNG)
    int splashResource = 0;     // the loading screen's art (JPEG)
    int pickerRow = 0, pickerColumn = 0;   // where it sits in the picker
    std::string rowLabel;       // the label over its row in the picker
    // where the game's own files start under the folder the user picks
    std::vector<std::string> folderSteps;
};

const std::vector<GameProfile>& gameProfiles();
const GameProfile* findProfile(const std::string& id);
// Which game a folder holds, from its path and a sample of the names in it
// (lower case). Empty when it cannot tell.
std::string detectGameFolder(const std::string& path, const std::vector<std::string>& names);

std::string classifyByName(const std::string& name);
// other names a texture a model asks for may have in the packs
// ("body.tga" -> "body.NOPVR.tga", "body.PVRTC4.tga" ...)
std::vector<std::string> textureLeafVariants(const std::string& leaf);
// the path an exported copy is named after, its extension off ("x.tga__alpha" -> "x_alpha")
std::string exportStem(const std::string& path);

// ------------------------------------------------------------- images
struct Image {
    int width = 0, height = 0, channels = 0;   // channels: 1,3,4
    Bytes pixels;                              // row-major, top-down
    bool ok() const { return width > 0 && height > 0 && !pixels.empty(); }
};

// ASTC LDR: `bw` x `bh` blocks of 16 bytes to RGBA
bool decodeAstc(const uint8_t* data, size_t len, int width, int height, int bw, int bh, Image& out);

bool decodePng(const uint8_t* data, size_t len, Image& out);
// baseline / extended sequential JPEG (progressive goes through WIC)
bool decodeJpeg(const uint8_t* data, size_t len, Image& out);
// a picture file: PNG, JPEG, and on Windows anything WIC reads; the game's
// own texture formats too
bool decodeImageFile(const uint8_t* data, size_t len, Image& out);
// Truevision Targa: types 1/2/3 and their RLE versions 9/10/11
bool decodeTga(const uint8_t* data, size_t len, Image& out);
bool looksLikeTga(const uint8_t* data, size_t len);

// Pixels to 8-bit RGBA, and a resize (area average down, linear up)
Image toRgba(const Image& src);
Image resizeRgba(const Image& src, int w, int h);

Bytes encodePng(const Image& img);
Bytes encodeBmp(const Image& img);
Bytes encodeTga(const Image& img);
Bytes encodeJpeg(const Image& img, int quality = 90);
Bytes makeDds(int w, int h, const char fourcc[4], const uint8_t* payload, size_t len);

// A complete PVR (v3 or v2) / DDS file
bool decodePvrContainer(const uint8_t* data, size_t len, Image& out);
bool decodeDdsContainer(const uint8_t* data, size_t len, Image& out);
// Khronos KTX 1.1: the first mip level of the first face, decoded. `info`
// says what it held ("ETC1 512 x 512, 10 mip levels").
bool decodeKtx(const uint8_t* data, size_t len, Image& out, std::string* info = nullptr);

void flipImageVertically(Image& img);
// ETC1 / ETC2 / DXT1 / DXT5 / PVRTC block data, by size and a hint
bool decodeBlockCompressed(const uint8_t* data, size_t len, int w, int h,
                           const std::string& hint, Image& out);
bool decodePvrtcBlocks(const uint8_t* data, size_t len, int w, int h, bool twoBpp, Image& out);
// ETC1 / ETC2 RGB (withAlpha: ETC2 RGBA with its EAC alpha); DXT 1, 3 or 5
bool decodeEtcBlocks(const uint8_t* data, size_t len, int w, int h, bool withAlpha, Image& out);
bool decodeDxtBlocks(const uint8_t* data, size_t len, int w, int h, int variant, Image& out);
// BC7 (RGBA), BC5 (normalZ: a normal map, Z worked out), BC6H (light, brought to sRGB;
// `white` is the value shown as white) - and BC6H as it is
bool decodeBc7Blocks(const uint8_t* data, size_t len, int w, int h, Image& out);
bool decodeBc5Blocks(const uint8_t* data, size_t len, int w, int h, bool normalZ, Image& out);
bool decodeBc6hBlocks(const uint8_t* data, size_t len, int w, int h, Image& out, float* white = nullptr);
bool decodeBc6hFloats(const uint8_t* data, size_t len, int w, int h, std::vector<float>& rgb);
// a second picture's grey level becomes the first one's alpha
bool applyEtcAlpha(Image& color, const Image& alpha);

// Any texture the tool knows: Gameloft's GCBF / SPLIT / KTX / TGA, and PVR,
// DDS, PNG, JPEG. Top-down, the right way up. `info` describes the file.
bool decodeTextureFile(const uint8_t* data, size_t len, Image& out, std::string* info = nullptr);

// A mesh's texture reference is a game path ("3d/Cars/X/Textures/y.tga"), or
// one with a prefix saying the picture is made from that file:
//   #glass:<path>   the glass mask (red = window, blue = clear light lens,
//                   neither = rubber seal) as a see-through glass picture
// The file to read for a reference, what is done to the picture once it is
// decoded, and the name it is exported under (no extension).
//   #pal:<name>=<hex>:<path>   an Asphalt 4 picture drawn with another
//                   palette (a building's colour variant)
std::string textureRefPath(const std::string& ref);
// "#paint:RRGGBB:path": Asphalt 5's paint key (magenta) as that colour
struct Model;
std::string paintTextureRef(const std::string& path, uint32_t rgb);
bool isLampBlue(const uint8_t* rgb);     // ("#lamps:") a pure, deep blue
// the body paint every model loads with (-1: the game's own); repaintModel
// sets it on one model and says how many references took it
void setPaintOverride(int64_t rgb);
int64_t paintOverride();
// the tyre texture Asphalt 9's cars are shown and exported with (0: the car's own)
void setTyreOverride(uint64_t hash);
uint64_t tyreOverride();
std::vector<std::pair<uint64_t, std::string>> tyreChoices();
bool modelTakesTyres(const std::string& path);
// Asphalt 9's liveries: the ones a car has, the one it is shown and exported
// in (0: its paint), and one number for every car (the command line)
std::vector<std::string> liveryChoices(const std::string& path);
void setLivery(const std::string& path, int n);
void setLiveryForAll(int n);
int liveryOf(const std::string& path);
int repaintModel(Model& m, uint32_t rgb);
// "#tint::RRGGBB:path": a grey picture multiplied by that colour
std::string tintTextureRef(const std::string& path, uint32_t rgb);
// "#maskr:RRGGBB:path": a channel mask's red channel in that colour
std::string maskTextureRef(const std::string& path, uint32_t rgb);
void applyTextureRef(const std::string& ref, Image& img);
// how a texture reference reads a second picture it needs (Asphalt 8's
// "#occmk:": the paint mask beside the shading); set by the app (thread-safe)
void setTextureSideReader(std::function<bool(const std::string& path, Bytes& out)> fn);
std::string textureRefName(const std::string& ref);
// A referenced texture's bytes made into its picture: decodeTextureFile, the
// palette a #pal: reference carries, then applyTextureRef
bool decodeTextureRef(const std::string& ref, const uint8_t* data, size_t len, Image& out,
                      std::string* info = nullptr);

// ---- Asphalt 4 (Lib3D, iOS) ----
bool isA4Rle(const uint8_t* data, size_t len);
// palette: RGB444 colours to use in place of the picture's own (a .p file)
bool decodeA4Rle(const uint8_t* data, size_t len, Image& out, std::string* info = nullptr,
                 const uint8_t* palette = nullptr, size_t paletteColours = 0);
std::string a4PaletteRef(const std::string& texturePath, const std::string& paletteName, const Bytes& pal);
bool a4ParsePaletteRef(const std::string& ref, std::string& name, Bytes& pal, std::string& path);

// ---- GT Racing: Motor Academy ----
// Asphalt 5's textures: u16 width, u16 height, u16 format (6 PVR, 8 / 0x400 RGBA), u16, u32 size, data
bool isA5Texture(const uint8_t* d, size_t n);
bool decodeA5Texture(const uint8_t* d, size_t n, Image& out, std::string* info);
bool isGtrTexture(const uint8_t* data, size_t len);
bool decodeGtrTexture(const uint8_t* data, size_t len, Image& out, std::string* info = nullptr);

// ------------------------------------------------------------- models
// A mesh bent by bones: up to 4 a vertex. A vertex is the sum of
// weight x (the bone's node in the model) x bind[bone] x rest
struct Skin {
    std::vector<std::string> bones;     // node names
    std::vector<int> nodes;             // the same in Model::nodes (-1: not there)
    std::vector<float> bind;            // 16 a bone, column-major
    std::vector<uint8_t> joints;        // 4 a vertex
    std::vector<float> weights;         // 4 a vertex
    std::vector<float> rest, restNormals;
};

struct Mesh {
    std::string name;
    std::vector<float> positions;   // xyz triples
    std::vector<float> normals;     // xyz triples
    std::vector<float> uvs;         // uv pairs (may be empty)
    // Vertex colours, RGBA in 0..1, four per vertex (empty when the mesh has
    // none). The low-detail city cars carry baked shading here.
    std::vector<float> colors;
    std::vector<float> uvs2;        // second uv set (tiling details, decals)
    std::vector<float> uvs3;        // a third (Asphalt 9's, Asphalt 8's roads)
    std::vector<float> light;       // baked light per vertex, 0..1 (unused: empty)
    std::vector<uint32_t> indices;  // triangle list
    std::string material;           // material name as the file spells it
    std::string texture;            // diffuse texture path, as the game names it
    float color[4] = {1, 1, 1, 1};  // the material's colour (car paint)
    std::string lod;                // "LOD0", "LOD3_RACING", "HELPERS" ...
    std::string part;               // the part it belongs to: carbody, tireFL ...
    float bboxMin[3] = {0, 0, 0}, bboxMax[3] = {0, 0, 0};
    // how the game draws it, where its files say so (a level's materials):
    // 0 solid, 1 with its picture's transparency, 2 see-through, 3 a ground
    // laid over another one, fading into it; -1 not said
    int8_t blend = -1;
    bool fade = false;      // the colours' alpha fades it out (a road decal's edge)
    // a .pig part as it is stored, for the level that gives it its materials:
    // all twelve pictures, and which uv set came first (0, or 2: 2 0 1)
    std::vector<std::string> slots;
    int8_t uvFirst = 0;
    int node = -1;          // the node it hangs on (Model::nodes), for animations
    std::shared_ptr<const Skin> skin;   // or the bones that bend it
};

struct Material {
    std::string name;
    std::string diffuse;    // path as the model states it
    std::string normal;
    std::string specular;
    bool alphaBlend = false;
    bool additive = false;
    bool twoSided = false;
    bool noDepthWrite = false;
    int layer = 0;
    float color[4] = {1, 1, 1, 1};
    bool hasColor = false;
    std::string technique;  // the .tx's Technique: Paint_Blur_Medium, DefaultGlass ...
};

// A named point of the model: the scene's empty nodes (wheel controllers,
// light and exhaust effects, the driver's seat), already in model space
struct Hardpoint {
    std::string name;
    float pos[3] = {0, 0, 0};
    bool hinge = false;         // true: basis holds an orientation
    float basis[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // row-major 3x3
};

// a model's node tree as its file has it (parents come first)
struct AnimNode {
    std::string name;
    int parent = -1;
    float t[3] = { 0, 0, 0 }, q[4] = { 0, 0, 0, 1 }, s[3] = { 1, 1, 1 };
};

struct Model {
    std::vector<AnimNode> nodes;
    float nodeRoot[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    std::vector<Mesh> meshes;
    std::vector<std::string> warnings;
    std::vector<Material> materials;
    std::vector<Hardpoint> points;
    std::vector<Image> images;      // pictures the file carries itself (#img:N)
    bool valid = false;
    bool scene = false;             // a whole track, to be looked at from inside
    float unit = 1.0f;              // how many of its units are a metre (a scene's; Asphalt 6 and 7: 100)
};

// ---- Gameloft Glitch BDAE ----
struct BdaeInfo {
    std::string inner;              // the member of the ZIP that held it
    std::string compression;        // "GCBF / LZ4, 73 chunks"
    size_t bresSize = 0;
    int geometries = 0, materials = 0, textures = 0, nodes = 0;
    std::vector<std::string> texturePaths;   // as the file lists them
};
bool isBdae(const uint8_t* data, size_t len);
bool isBres32(const uint8_t* d, size_t n);
bool bdaeInner(const uint8_t* data, size_t len, Bytes& out);     // the BRES inside

// ---- pictures (gt_pictures.cpp) ----
struct PicturePick { std::string texture; int uv = 0; };        // "" keeps the picture; uv set 0, 1, 2
void setPicturePick(const std::string& model, const std::string& material, const PicturePick* p);
const PicturePick* picturePick(const std::string& model, const std::string& material);
std::string picturePicksText();
void readPicturePicks(const std::string& text);
int applyPicturePicks(const std::string& model, Model& m);
int autoPictures(Model& m, const std::vector<std::string>& pictures, const std::function<bool(const std::string&, Image&)>& decode,
                 std::vector<std::string>* report);

// ---- animations (gt_anim.cpp) ----
struct AnimTrack {
    enum Kind { Place, Turn, Size };
    std::string node;
    Kind kind = Place;
    int comps = 3, only = -1;       // only: one axis of it (x 0, y 1, z 2)
    bool hold = false;              // no blending between keys
    std::vector<float> times, values;
};
struct AnimClip { std::string name; float start = 0, end = 0; };
struct Animation {
    std::vector<AnimTrack> tracks;
    std::vector<AnimClip> clips;    // the named pieces (at least one)
    float length = 0;
    size_t skipped = 0;             // tracks that move something else (a colour, a light)
};
// gt_ctr.cpp: Nintendo 3DS images, CGFX models, textures
bool indexCtr(const std::string& diskPath, const std::string& relPath, Library& lib);
bool indexNds(const std::string& diskPath, const std::string& relPath, Library& lib);   // a Nintendo DS image
std::string ctrTypeOf(const uint8_t* head, size_t n);
bool ctrUnpackLz(const Bytes& in, Bytes& out);
std::vector<LibraryEntry> ctrTextureEntries(const LibraryEntry& e, const Bytes& head, size_t size);
Bytes ctrTextureBlob(int w, int h, int format, const uint8_t* d, size_t n);
bool decodeCtrTexture(const uint8_t* d, size_t n, Image& out, std::string* info = nullptr);
bool isCtrModelPath(const std::string& path);
bool isA5TrackPath(const std::string& path);              // gt_a5track.cpp: an Asphalt 5 track put together
bool loadBdaeAnimation(const uint8_t* data, size_t len, Animation& a);
bool isJetAnimation(const uint8_t* d, size_t n);           // gt_janim.cpp
bool loadJetAnimation(const uint8_t* d, size_t n, Animation& a, std::vector<std::string>* report = nullptr);
bool loadAnyAnimation(const uint8_t* d, size_t n, Animation& a, std::vector<std::string>* report = nullptr);
void sampleTrack(const AnimTrack& t, float sec, float out[4]);
size_t animationFit(const Model& m, const Animation& a);         // nodes of the model it moves
void bendModel(Model& m);                                        // skinned meshes into the pose of the nodes
void orderBones(const Model& m, Skin& s);                        // the bones' names the way round that fits their matrices
bool sameNode(const std::string& a, const std::string& b);
bool toNodeSpace(const Model& m, int node, Mesh& me);            // a mesh out of the model into its node's space
bool animationMoves(const Animation& a);                         // (one pose only: nothing to play)
void poseModel(const Model& bind, const Animation& a, float sec, Model& out);
std::vector<std::string> animationPartners(const std::string& path, const std::vector<std::string>& all);
// `lod` names the level every mesh is filed under ("LOD0"); the collision
// hull and the ground shadow card go to HELPERS.
Model loadBdae(const uint8_t* data, size_t len, const std::string& lod = "LOD0",
               BdaeInfo* info = nullptr);
// The level a model file is, from its name: Car.bdae -> LOD0,
// Car_LOD3_RACING.bdae -> LOD3_RACING
std::string bdaeLodName(const std::string& path);
// the 3ds Max scene a .bdae was exported from ("Mercedes_SLRMoss_2010_003"),
// "" if none is named
std::string bdaeSceneName(const uint8_t* data, size_t len);
// the first four bytes of an Asphalt 6 / 7 renamed file put back: returns
// the mode (1: +1 +2 +3 +4, 2: +1 each) when they then read as a known
// signature, writing them to `out4`; 0 otherwise
int unshiftHeader(const uint8_t* d, size_t n, uint8_t out4[4]);
// The car file a LOD file belongs to ("" when the name has no _LODn part)
std::string bdaeMainFor(const std::string& path);

// ---- the .tx beside a model (JSON) ----
struct TxMaterial {
    std::string name;
    std::string technique;
    std::map<std::string, std::string> samplers;    // AlbedoSampler -> path
    float mainColor[4] = {1, 1, 1, 1};
    bool hasMainColor = false;
};
struct TxFile {
    std::string base;                    // "@base": the model it describes
    std::vector<TxMaterial> materials;
    bool ok = false;
};
TxFile parseTx(const std::string& text);
// The materials of a .tx onto a model: each part's texture (the albedo, or
// the glass / base / tiling map) and the car paint's colour. Returns the
// parts changed.
int applyTx(Model& m, const TxFile& tx);

// ---- a model as the game assembles it ----
// How the tool reaches other files: by the path the tree shows (read), a
// texture or file reference as the game writes it ("3d/Cars/X/X.tx") to such
// a path (find, "" when absent), and the files of a folder (list).
struct AssetSource {
    std::function<bool(const std::string& path, Bytes& out)> read;
    std::function<std::string(const std::string& ref)> find;
    std::function<std::vector<std::string>(const std::string& folder)> list;
    // every file under a folder, its subfolders included (may be unset)
    std::function<std::vector<std::string>(const std::string& folder)> listDeep;
};
std::vector<std::string> modelPictures(const std::string& path, const Model& m, const AssetSource& src);  // the ones worth offering for it
// gt_arches.cpp: a car's wheel places, from the gaps in its body. tri: the body's triangles, 9 floats each
// (along the car, up, across); rLow / rHigh: the wheels' radius at the low and the high end
struct ArchFit { float at[2] = { 0, 0 }, side[2] = { 0, 0 }, ground = 0, score = 0; };
bool fitWheelArches(const std::vector<float>& tri, float rLow, float rHigh, ArchFit& out, float groundHint = NAN);
int placeOriginWheels(Model& m, int along, const std::function<bool(const Mesh&)>& isBody, bool lowIsFront,
                      std::vector<std::string>* report, float groundHint = NAN);
// gt_diagnose.cpp: why a folder shows little or nothing, in plain words
bool looksScrambled(const uint8_t* d, size_t n);                  // no known start, and as even as noise
std::string firstBytes(const uint8_t* d, size_t n, size_t k = 8);
void noteEncrypted(Library& lib);                                  // adds a warning when most files are
std::string whatIsThere(Library& lib);                             // the kinds of files, with how one starts
Model loadCgfx(const std::string& path, const Bytes& data, const AssetSource& src, std::vector<std::string>* report);
Model loadA5Track(const std::string& path, const AssetSource& src, std::vector<std::string>* report);
// A .bdae with the .tx beside it applied (textures, paint colour), and with
// allLods the car's other detail levels (Car_LOD3_RACING.bdae ...) added as
// LOD levels of their own. `report` gets one line per thing done.
Model loadGameModel(const std::string& path, const Bytes& data, const AssetSource& src, bool allLods,
                    std::vector<std::string>* report = nullptr, BdaeInfo* info = nullptr);
// the other detail levels of a car file, as paths beside it ("" list if none)
std::vector<std::string> bdaeSiblingLods(const std::string& path, const AssetSource& src);

// Asphalt 4: a car / bike / traffic .obj (half cars mirrored, each group with
// its picture from the car's .cfg), a garage .vobj, or a track's .bg scenery
// (its textures from the track's .cfg). loadGameModel calls it for these.
bool isA4ModelPath(const std::string& path);
// Asphalt Overdrive: a .pig model (cars, traffic, scenery), LZ4-packed or not
bool isAoModelPath(const std::string& path);
// Asphalt 8 / Xtreme / Overdrive: a whole track (.bclara), put together from
// the models, props and materials its level file names
bool isClaraLevelPath(const std::string& path);
Model loadClaraLevel(const std::string& path, const Bytes& data, const AssetSource& src,
                     std::vector<std::string>* report);
bool isAoPacked(const uint8_t* d, size_t n);
// an "LZMA alone" stream (props, dictionary, u64 size); `expected` when the size is not given
bool lzmaAloneDecode(const uint8_t* data, size_t len, Bytes& out, size_t expected = 0);
bool aoUnpack(const uint8_t* d, size_t n, Bytes& out);
Model loadPig(const std::string& path, const Bytes& data, const AssetSource& src,
              std::vector<std::string>* report = nullptr);
// Asphalt 9 (Jet engine): a .jmodel, and the .jtex textures
bool isJetModel(const uint8_t* d, size_t n);
bool isJetModelPath(const std::string& path);
Model loadJetModel(const std::string& path, const Bytes& data, const AssetSource& src,
                   std::vector<std::string>* report = nullptr);
bool isJetTexture(const uint8_t* d, size_t n);
bool decodeJetTexture(const uint8_t* d, size_t n, Image& out, std::string* info = nullptr);
// a .jcol: the collision shapes (boxes, capsules, spheres, ground meshes) as a model
// Asphalt 9: a whole city, put together from the pieces of mde.pack that carry
// their own place (an entry G Tool adds: <city>/_WHOLE_TRACK_<city>.jtrack)
bool isJetTrackPath(const std::string& path);
Model loadJetTrack(const std::string& path, const AssetSource& src, std::vector<std::string>* report);
bool isJetCollisionPath(const std::string& path);
Model loadJetCollision(const std::string& path, const Bytes& data, std::vector<std::string>* report = nullptr);
// an MS-ADPCM WAV made 16-bit PCM (false: it is not one)
bool msAdpcmToPcm(const Bytes& in, Bytes& out);
// GT Racing: a .mesh (one piece of a track ...) or a .model (a car, the
// steering wheel, the garage), from the packs of the .obb
bool isGtrModelPath(const std::string& path);
Model loadGtrModel(const std::string& path, const Bytes& data, const AssetSource& src,
                   std::vector<std::string>* report = nullptr);
Model loadA4Model(const std::string& path, const Bytes& data, const AssetSource& src,
                  std::vector<std::string>* report = nullptr);

// ---- export ----
// mtlName: the .mtl beside it, named on a "mtllib" line ("" for none)
std::string writeObjString(const Model& m, const std::string& mtlName = std::string());
// the OBJ's materials: diffuse colour, the texture (map_Kd), see-through
std::string writeMtlString(const Model& m);
std::string writeFbxString(const Model& m);
bool fbxTextToBinary(const std::string& text, Bytes& out);   // what writeModel saves: binary FBX 7.3
// "fbx", "obj" or "glb"
bool writeModel(const Model& m, const std::string& format, Bytes& out);
// Export > Highest LOD only (every format)
void setExportBestLodOnly(bool on);
bool exportBestLodOnly();
Model bestLodOf(const Model& m);
// An FBX or OBJ written to `path` - an OBJ with its .mtl beside it, so the
// textures are linked. False when something could not be written.
bool saveModelFile(const Model& m, const std::string& format, const std::string& path);
// glTF 2.0 binary (.glb): the FBX export's scene in one file. pngFor gives a
// texture's PNG bytes to put inside (empty: the file links <name>.png beside
// it instead). HELPERS are left out. note: what went in.
bool writeGlb(const Model& m, Bytes& out, const std::function<Bytes(const std::string&)>& pngFor,
              std::string* note = nullptr, const std::string& sceneName = "model", const Animation* anim = nullptr);
// Move every mesh and point by a 4x4 column-major matrix
void transformModel(Model& m, const float matrix[16]);

// ------------------------------------------------------------- viewer
struct RenderView {
    float yaw = 0.6f;          // radians, orbit around the vertical axis
    float pitch = 0.25f;       // radians, positive looks down at the model
    float distance = 5.0f;     // camera distance from the orbit centre
    float pan[2] = {0, 0};     // screen-space slide of the camera
    float modelPos[3] = {0, 0, 0};   // XYZ the user moves the model by
    float centre[3] = {0, 0, 0};     // orbit centre, set by frameModel
    float modelSize = 1.0f;    // largest bounding-box side, for sane step sizes
    float radius = 1.0f;       // bounding-sphere radius, what the framing fits
    float fovY = 0.9f;         // vertical field of view, radians
    float background[3] = {38, 40, 46};
    bool twoSided = true;
    bool textured = true;      // false shades in plain grey, like a viewport
    bool hideGlow = true;      // skip additive light-glow cards
    bool vertexColors = false; // multiply in the meshes' vertex colour
    std::string lodFilter;     // draw only this LOD; empty draws all of them
    bool showHelpers = false;  // draw the HELPERS level (collision, shadow card) over the model
    std::set<std::string> hiddenParts;   // parts switched off in the parts list
    int wire = 0;              // 0 shaded, 1 shaded with the wireframe over, 2 wireframe only
    std::string kit = "all";   // kept for the renderer's sake: G Tool has no kits
    bool sky = true;
    bool floor = true;
    bool shadow = true;
    bool scene = false;        // a track: no grid or shadow under it, the camera goes anywhere
    float unit = 1.0f;         // how many units are a metre
};

std::vector<uint8_t> visibleMeshes(const Model& m, const RenderView& view);
void viewAxes(const RenderView& view, float right[3], float up[3], float fwd[3]);
float floorHeight(const Model& m, const RenderView& view);
float gridStep(float radius);
void skyColours(float top[3], float horizon[3]);
struct AlphaStats { float clear = 0, mid = 0; bool has = false; };
AlphaStats alphaStats(const Image& img);
enum AlphaMode { ALPHA_OPAQUE = 0, ALPHA_CUTOUT = 1, ALPHA_BLEND = 2 };
AlphaMode meshAlphaMode(const Mesh& mesh, const AlphaStats* tex, float* alphaScale);
constexpr float kHelperAlpha = 0.28f;
constexpr float kHelperColour[3] = { 0.35f, 0.75f, 1.0f };
bool wantsShadow(const RenderView& view);
void shadowLight(int jitter, float L[3]);
bool modelFootprint(const Model& m, const RenderView& view, float lo[3], float hi[3]);
void frameModel(const Model& m, RenderView& view);
// A track: stand on its road, at the n-th of `of` spots spread over it, looking
// along it. False when it has no road to be told by its name.
bool standOnRoad(const Model& m, RenderView& view, int n, int of = 12);
void renderModel(const Model& model, const RenderView& view,
                 const std::vector<const Image*>* textures,
                 int width, int height, Image& out);
bool projectPoint(const RenderView& view, int width, int height, const float p[3],
                  float& sx, float& sy, float& depth);

// ------------------------------------------------------------- top level
// What a given asset can be saved as; the first entry is the default.
// Models: fbx, obj, glb. Textures: png, jpg, bmp, tga, dds.
std::vector<std::string> formatsFor(const std::string& assetPath);
// PS Vita: .psarc archives (a file on disk, or stored in a .vpk at `base`),
// .gxt pictures
// (held: the .psarc's own bytes, when it is packed inside another file; base is 0 then)
bool indexPsarcAt(const std::string& diskPath, size_t base, size_t size, const std::string& relPrefix, Library& lib,
                  std::shared_ptr<const Bytes> held = nullptr);

// ---- the checker (gt_audit.cpp) ----
// What looks wrong with a model: missing vertices or textures, broken UV
// maps, wheels missing / at the origin / off the body, parts far away or
// drawn twice, pieces of a track on top of each other. One line each.
std::vector<std::string> auditModel(const Model& m, bool car, bool track, const AssetSource& src);
// What looks wrong with a sound as it is handed out ("" when it is fine)
std::string auditSound(const Bytes& raw);
bool readPsarcEntry(const Archive& a, const LibraryEntry& e, Bytes& out, std::string* error);
bool isGxt(const uint8_t* d, size_t n);
bool decodeGxt(const uint8_t* d, size_t n, Image& out, std::string* info);
// Asphalt: Urban GT 2 (PSP): the .iso, edit.mfd's objects, .BTX pictures
bool indexIso(const std::string& diskPath, const std::string& relPath, Library& lib);
bool isPspBtx(const uint8_t* d, size_t n);
bool decodePspBtx(const uint8_t* d, size_t n, Image& out, std::string* info);
bool isUgtModelPath(const std::string& path);
Model loadUgtModel(const std::string& path, const Bytes& data, const AssetSource& src, std::vector<std::string>* report);
bool isModelPath(const std::string& assetPath);
bool isTexturePath(const std::string& assetPath);
// One texture to a picture format (png/jpg/bmp/tga/dds)
bool encodeImageAs(const Image& img, const std::string& format, Bytes& out);
// A text view of a data asset (.tx and other JSON / text), "" if it is not text
// the quick filters' group of an asset: car, track, music, sound, movie, shader, data or ""
std::string assetCategory(const std::string& path, const std::string& kind);
// a lower LOD, a helper (reflection, shadow, collision) or a wheel part: not listed by the quick filters
bool isSubPartFile(const std::string& path);
std::string assetText(const std::string& assetPath, const uint8_t* d, size_t len);

} // namespace gt
