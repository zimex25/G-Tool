# Gameloft file formats

* [Overdrive City](#overdrive-city) (Glitch engine, Android)
* [Asphalt 4 HD](#asphalt-4-hd) (Lib3D, iOS)
* [GT Racing: Motor Academy](#gt-racing-motor-academy) (Android, Hyundai edition)

# Overdrive City

Everything here was worked out from Overdrive City's Android data (`overdrive_cars/Cars/...`). All numbers are little-endian. Offsets are in hex.

## File layout

```
Cars/<Car>/<Car>.bdae                 the car, full detail (LOD0)
Cars/<Car>/<Car>.tx                   its materials (JSON)
Cars/<Car>/<Car>_LOD3_RACING.bdae     mid detail, for races (+ .tx)
Cars/<Car>/<Car>_LOD2_TYCOON.bdae     low detail, for the city view (+ .tx)
Cars/<Car>/<Car>_assembly.tx          which model the city's car controller uses
Cars/<Car>/Textures/*.tga             the car's textures
Cars/Common_Textures/*.tga            tyres, carbon, grids, plates, shadows, the city atlas
Cars/Common_Mesh/Driver.bdae          the driver
```

The models refer to files by the game's own root: `3d/Cars/BMW_507/Textures/car_BMW_507_details_ala.tga`.

## GCBF - chunked compression

Used around textures (KTX) and around the model inside a `.bdae`.

```
0   "GCBF"
4   u32  version (9 for textures, larger for models)
8   u32  0
C   u32  header size = 16 + 8 * chunks
10  per chunk: u32 end of its unpacked bytes, u32 end of its packed bytes in the file
    (the first chunk starts at the header size)

each chunk:
0   "padA"
4   codec tag, reversed: " 4zL" = "Lz4 "
8   u32  packed size
C   u32  unpacked size
10  8 bytes checksum
18  u32  unpacked size again
1C  8 bytes 0
24  the LZ4 block (raw block format, no frame header)
```

Chunks unpack to 21860 bytes (textures) or vary (models). Every chunk in Overdrive City is LZ4.

## Textures (`.tga`)

The extension is the same for three different things - the first bytes say which:

| Starts with | What it is |
|-------------|------------|
| `GCBF` | GCBF around a KTX |
| `PK\3\4` | a ZIP "SPLIT" texture: members `SPLIT` (4 bytes), `rgb.ktx`, `alpha.ktx`, each a GCBF around a KTX |
| anything else | a real Targa (type 2 or 10) |

A SPLIT texture keeps its alpha in a second ETC1 picture (ETC1 has none): the alpha picture's grey level is the colour picture's alpha.

KTX 1.1 as used: `glInternalFormat` 0x8D64 (ETC1) for almost everything, 0x8058 (RGBA8) for a few; full mip chains. The pictures are stored **top-down**: the first row is the top of the picture and v = 0 in the models' UVs. G Tool keeps the pictures as stored and turns V round in the models (v' = 1 - v), so exported models and PNGs match any 3D program.

Texture name suffixes: `_al` albedo, `_ala` albedo + alpha, `_ds` occlusion/details, `_mk` paint mask, `_ma` glass mask (red = window glass, blue = clear light lens or sticker, the rest = rubber seal; some cars also mark the seals green), `_dfa`/`_dsa` with alpha.

## `.bdae` - model

A ZIP (stored) of:

```
embedded_dependencies_hash.nfo     a hash, as text
event_sources.nfo                  empty
little_endian_quantized.bdae       GCBF around a BRES file
```

### BRES (version 0xFFFE)

A memory image the engine relocates in place.

```
0   "BRES"
4   u32  0xFFFE
8   u32  0x40 (header size)
C   u32  file size
10  u32  number of pointers in the relocation table
18  u64  -> relocation table: one u64 per pointer = the file offset of a field holding a pointer
20  u64  -> string table: each string is u32 length, then the bytes
28  u64  -> root record
30  u64  -> dependencies
38  u64  size of the buffer area at the end of the file
```

* A **pointer** is a u64 file offset; only fields listed in the relocation table are pointers.
* An **array** is `u32 count, s32 offset`, the offset counted from the offset field itself.
* A **buffer reference** is `u32 0, u32 flags, u64 offset, u64 size` from the file start; flags 0x01000000 = in this file, the low 16 bits count sub-meshes (in a mesh's reference).

### Root record (offsets from its start)

| Offset | Array of | Entry |
|--------|----------|-------|
| +9C | textures | 32 bytes: name, id, path ("3d/Cars/..."), 0 |
| +AC | effects (shaders) | not needed for export |
| +B4 | materials | 80 bytes: name +0, id +8, effect +18, parameters +20 |
| +BC | geometries | 24 bytes: name +0 ("carbody-mesh"), id +8, u32 0, s32 offset (from +14) of the mesh's buffer reference |
| +E4 | visual scenes | 24 bytes: name, id, root nodes +10 |

**Material parameter** (32 bytes): name ("diffuse-sampler"), -, u32 type +10 (0x10 = sampler, 0x15 = colour), u32 count, s32 offset (from +18) of the value. A sampler's value is `u32 1, u32 0, s32 offset` (from value + 8) of a texture entry.

### Mesh

The geometry's buffer reference points at the mesh block:

```
n × u64          offsets (each from its own field) to the n sub-meshes
u32              vertex streams (1)
u32              vertex count
5 × array        per attribute: stride, offset in the vertex, type, components, flags
buffer ref       the vertex buffer
array            the sub-meshes
6 × float        bounding box min, max
```

Attribute types: 0 byte, 1 unsigned byte, 2 short, 3 unsigned short, 6 float. The first attribute is the position; the others are told apart by type and component count. Layouts in Overdrive City:

| Stride | Attributes |
|--------|------------|
| 24 | position float3, uv float2 @0C, normal byte3 @14 |
| 28 | position, uv @0C, normal byte3 @14, colour ubyte4 @18 |
| 32 | position, uv0 @0C, uv1 @14, normal byte3 @1C |
| 16 | position, normal byte3 @0C (collision) |

plus versions with two or three UV sets.

**Sub-mesh** (0x58 bytes, the pointer lands 8 bytes in):

```
+0   u32 offset (from here) to its material's name
+8   u32 triangle count
+C   u32 attribute count
+10  u32 offset
+14  u32 first vertex   <- the indices count from here
+18  u32 last vertex
+1C  u32 index count
+20  buffer ref  the index buffer, 16-bit indices
```

**The indices are relative to the sub-mesh's first vertex** - add +14 to each.

### Nodes

96 bytes each:

```
+0   name ("carbody-node")   +8 id ("carbody")   +10 sid
+18  translation (3 floats)
+24  rotation quaternion x, y, z, w
+34  scale (3 floats)
+40  two words
+48  array: children (96 bytes each, back to back)
+50  array: instances; an instance has a type word (3 = geometry) and at +10 a
     pointer to "#<geometry name>"
```

A part's world matrix is the product of its ancestors' T·R·S. Nodes without an instance are helpers: `Front_Left_Wheel_CTRL`, `L_Front_Light_FX`, `R_Exhaust_FX`, `Pilot_CTRL` (the driver's seat) ... G Tool exports them as named empties.

Y is up, the car points along -Z, units are metres.

## `.tx` - materials (JSON)

```json
{ "$default": {
    "@base": "3d/Cars/BMW_507/BMW_507.bdae",
    "/Materials": {
        "/CarPaintRefl": { "Technique": "Paint_Blur_Medium",
                           "OcclusionSampler": "3d/Cars/BMW_507/Textures/car_BMW_507_carpaint_mk.tga",
                           "MainColor": [0.815, 0.004, 0.024, 1.0], ... },
        "/Glass": { "Technique": "DefaultGlass", "GlassSampler": ".../car_BMW_507_glass_ma.tga" },
        "/Components": { "AlbedoSampler": ".../car_BMW_507_details_ala.tga", ... } } } }
```

Material names match the sub-meshes' material names. G Tool takes, per part: `AlbedoSampler`, else `BaseSampler`, `GlassSampler` (made into see-through glass from its mask), `TileableSampler`; a `Paint` technique takes `MainColor` as the body colour. `"Texture2D:#FFFFFFFF"` is a constant colour, not a file.


# Asphalt 4 HD

Worked out from the iOS game, version 1.3.8 (`Payload/ASPHALT4.app` in the `.ipa`), and its program (ARMv6, with its C++ names: `CMap::LoadBGMesh`, `BG_OBJECT::Load`, `CCar::CCar`, `TTexture::LoadTexture` ...). Little-endian unless said.

## File layout

```
ASPHALT4.app/main.bar      menus, HUD, fonts, shared textures, game data
ASPHALT4.app/carsa.bar     police cars and bikes, their rims; car descriptions (.rc)
ASPHALT4.app/carsb.bar     the cars and bikes: Cars/<Car>.obj, _l.obj, .RLE, .cfg, .NN.p ...
ASPHALT4.app/tracksa.bar   Objects/ (garage, engines, helicopter, .vobj) and Trafic/ (traffic cars)
ASPHALT4.app/tracksb..n.bar  one track each: Tracks/TRACKnn/TRACKnn.bg .cfg .trk and its .rle
ASPHALT4.app/sounds.bar    sound effects
```

## `.bar` - archive

```
0   u32  directory size D
4   u32  data size
8   directory, per file:
      name, zero-ended, '\' separated
      u8   flags: 0x80 = zlib
      u24  big-endian offset of the file in the data
8+D data
```

A file runs to the next one's offset (the last to the data size). A zlib file starts with a big-endian u32 of its unpacked size, then the zlib stream.

## `.rle` - texture

```
0   u16  type
2   u16  width
4   u16  height
6   u16  0xCCCC
8   u32  size of the pixel data
12  palette: u16 colours, RGB444 in the low 12 bits; 0xFF0F (top bit set) is the transparent key
    pixels
```

| type & 0x3F | colours | pixels |
|---|---|---|
| 0 | 16 | 4 bits each, low nibble first |
| 1 | 16 | runs: one byte = (count - 1) << 4 \| colour |
| 2 | 64 | runs: one byte = (count - 1) << 6 \| colour |
| 3 | 256 | one byte each |
| 7 | - | a PVR v2 file (PVRTC 4 bpp) |
| 16 | - | RGB, 3 bytes each |

`+0x40`: an 8-bit alpha plane, width x height bytes, follows the pixels. `+0x80`: the picture uses its colour key. Rows are stored top first; the game's v = 0 is the last row.

## `.p` - palette

One byte, then 256 RGB444 colours (512 bytes). A car's paints are `Car.01.p`, `.02.p`, `.03.p` (`n`: the night version), the low-detail car's `Car_l.01.p` ...; a track's `1135_building.pal0.p` is `1135_building.rle` in other colours.

## `.obj` - car, bike, rider, traffic car

```
u8    groups
u32   vertices N
N x   s16 x, y, z          (front is -Z; about 45 units to the metre)
N x   u8 u, v              (/ 256)
u8    has normals
[N x  s16 nx, ny, nz]      (/ 4096)
per group: u32 index count, u16 indices (triangles)
10 x  s16 x, y, z          points: front lights, rear lights, and others (-13108 = unused)
```

A car with (almost) no vertex at x < 0 is half a car: the game draws it twice, mirrored in x.

The groups of a car: 0 the body (`Car.RLE`), 1 the wheels (`<rims>0.RLE`), 2 the underside or interior, 3 the wheels' other side (`<rims>1.RLE`). The names come from the end of the car's `.cfg`:

```
u8 count, then that many length-prefixed names: rims, body picture, underside / interior picture
u8 count, then per mesh a length-prefixed name and a flag byte: Car, Car_l
```

The rims name a set: `AstonMartinDB9_wheel0` + `0` / `1` / `2`. Group 1 takes `...0`, group 3 `...1`.

## `.vobj` - menu and garage object

Either the `.obj` layout (the garages: their groups take the garage pictures in a fixed order), or:

```
i32  1
i32  (unused)
i32  vertices N
N x  i32 x, y, z           (halved when read)
i32  1, i32 0, i32 0
i32  faces F
F x  49 bytes: 3 x (i32 vertex, i32 u, i32 v) (uv / 4096), i32 x 3 normal (/ 4096), u8
```

## `.bg` - track scenery

```
u16  objects
u16  (4)
per object:
  0   u16  vertices N
  2   u16  faces F
  4   s16  x, y, z         the object's place (x 4)
  10  s16  radius (x 4)
  12  s8   kind
  16  u16  (0xFFFF: none)
  18  s16  flags (top bit)
  20  N x s16 x, y, z     (x 4, from the object's place; y is up)
      F x 14 bytes: u16 a, b, c; u8 texture; u8 flags; u8 u, v per corner, in texels of the texture
u8   count, count x 4 s16 (not read by G Tool)
```

The game hands each triangle to GL as (b, a, c). The texture numbers index a list of length-prefixed names in the track's `.cfg` (an empty name keeps its place; a `.pal0.p` name is a picture drawn with that palette). Tracks 1 to 8 keep a second list there for the road, which the game builds from the `.trk` sections at run time.


# GT Racing: Motor Academy

Worked out from the Hyundai edition's `main.100.com.gameloft.android.ANMP.GloftGTHY.obb` (version 1.0.1h). Little-endian.

## The `.obb`

Not a zip:

```
u32  count
count x { char name[256]; u32 size; u32 offset }    offsets from the start of the file
```

The names are scrambled two ways. The `.ba` packs write each letter as a pair of characters (`VW` t, `EZ` e, `Y3` x, `WU` u, `TA` r, `UK` s ...: `VWEZY3VWWUTAEZUK.ba4` is `textures.ba4`; the digits are not worked out). The other files swap one character for another (`EdZBlNQMiNH.FAK` is `loadingmenu.swf`, `.TZX` the language files, `.TlN` `.bin`, `.wwK` `.ttf`).

| Pack | Holds |
|------|-------|
| `textures.ba4`, `textureshires.ba4` | the textures (288) |
| `objects.ba5`, `objectshires.ba5` | the models and track pieces (5678) |
| `drag`, `montecarlo`, `snowrally`, `testoval`, `testring`, `usalt` `.ba2` | the tracks' driving data |
| `licence*.ba3`, `*cgt.ba1` ... | events and licence tests |
| `hyundai*.ba0` ... `.baa` | a car's pack: its data (resource 0: `'A'`, u32 model number), its dashboard (Flash) |

## `.ba` - a pack of numbered resources

```
u16  n
n x  { u32 offset; u16 id }     (u32 id in the .ba5 object packs)
     the last entry ends the table: its offset is the end of the data
data offsets count from the end of the table
```

## Textures

```
u32  zlib size
u32  unpacked size
zlib:
   u32 0, u32 GL format (0x8D64 = ETC1), then a PVR v2 file (52-byte head: ETC1, RGBA4444 ...)
or u16 width, u16 height, u16 8, u16 1, u32 size, RGBA pixels
```

Rows are stored bottom first.

## Meshes (type 0x61): one piece

```
0   u16  0x61
2   u16  vertices N
4   u16  triangles
6   u16  sections
8   f32  centre xyz, radius
24  attributes: u8 id, u8 flag, u16 component size ... until 0xFF (4 bytes)
       9 position, 10 normal, 11 colour (bytes), 13 uv, 14 second uv
    N x f32 xyz positions
    per attribute present, in the order normal, uv, uv2, colour: u16 count, then the data
    u8 n, n x (u8 attribute, u8 index type: 2 = u8, 3 = u16)       the corners' layout
    per section: u8, u8 t, t x u32 texture, u32 length, polygons
polygon: 0x98, u16 corners, per corner one index per attribute: a triangle strip
```

## Models (type 0x65): a car, the steering wheel

```
u16  0x65
attributes as above (with eight uv sets, 13 to 20)
u32  materials; each u16 id, f32 (a u16 between them)
u8, u8 n, n x (u8 attribute, u8 index type)       index type 1: u8 (attribute 0)
parts, until something that is not a name:
   u8 length, name, 0
   u16 sections, u8, u8 n, n x (u8 attribute, u8 type)      per-part changes to the layout (type 0: absent)
   per section: u16, u8, u8 t, t x u16 texture, f32, u8 b, b x u16, u32 length, polygons (strips)
24 bytes
u8   nodes; each: u8 length, name, 0, u16 parent
u8   empties; each: u8 length, name, 0, u16 parent, f32 xyz, f32 quaternion
per node: its transform keys
the vertex data shared by every part:
   u16 count, f32 xyz positions
   u16 count, RGB colours
   8 x u16 counts, then the uv sets' f32 pairs
   u32 count, f32 xyz normals
```

The car's wheels are at the origin: the game puts them on the tyre-trail empties (`02_trail_FL` ...), raised by their radius. Units are centimetres, Z up, the front towards -Y.

## Track layouts (`RDVER`, in the track's `.ba2`)

Each track pack (`montecarlo.ba2`, `snowrally.ba2`, ...) holds 34 resources: a short header (0), then eight
triples - gameplay points (type 0x62: start grid, checkpoints), the layout (`RDVER`), and a 36 207-byte
block (sector visibility) - then the track's lighting and small tables.

```
"RDVER" u8 5, u8 0, u8 3, u16 count, u16 count, u16 0
count x {
  u32  mesh id            (objects.ba5 / objectshires.ba5: id / 1000 * 1000 / id.mesh)
  f32  x, y, z            position, centimetres, Z up
  f32  x, y, z, w         rotation (quaternion; 0,0,0,-1 = none)
  u8   flags              7 = a sector's box (visibility volume), not drawn
  u32  sector
  u8   n, n x u32         the sectors it is seen from
}
...then the sectors' own tables (not read)
```

The tool's axes are x -> -x, y <-> z, centimetres to metres, so a piece is turned by M R M with M that
swap, and moved to M p / 100.

# GT Racing 2

## CustomPak (`.obb`, `.gla`)

Big-endian. Both the main and the patch `.obb` are one pack; the `.gla` files inside are packs again.

```
u32 dummy, u32 data offset, u32 names offset, u32 count
count x { u32 offset (from the pack's start), u32 size, u32 name offset (from the names), u32 dummy }
names, zero-terminated
```

The patch holds the language packs (`AR.bar` ... `UK.bar`), `DataConfig.txt` (`TEXTURE_FORMAT=etc`),
`events.json`, `levels.gla` (the tracks' `.lvc` level files and `GameData.lvc`, "DICT" tables),
`swf.gla` (the Flash menus) and `swf_tex.gla` (their pictures; it starts "SB3\0" and is scrambled).

## `#LZ4` textures

`"#LZ4"`, u32 unpacked size, one LZ4 block: a KTX.

## "SB" packs (`car_meshes.gla`, `car_tex.gla` ...)

A zip whose local headers are disguised. Each file:

```
"SB", u16 n
n bytes: the rest of a zip local header (version, flags, method, time, date, crc,
         packed size, size, name length, extra length, name) XORed with the
         pack's own file name ("car_meshes.gla"), repeated
the data, as in a zip (DEFLATE or stored)
```

After the last file comes the central directory ("SDIR", disguised the same way; not needed).

## `.bdae` in GT Racing 2

The Glitch BRES of Overdrive City, an older layout (the `_64` member is read):

| | Overdrive City | GT Racing 2 |
|--|--|--|
| textures | root +9C, 32 bytes | root +84, 24 bytes (name, id, path) |
| materials | +B4, 0x50 bytes | +94, 0x40 bytes |
| geometries | +BC | +9C |
| visual scenes | +E4 | +C4 |
| sampler parameter | type 0x10, value -> texture entry | type 0x0D, value +0x20 = texture index |
| sub-mesh first vertex / index count / index buffer | +14 / +1C / +20 | +20 / +28 / +30 |
| node children / instances | +48 / +50 | +44 / +4C |

## Materials in GT Racing 2

A material's parameters hold its samplers (`DiffuseMapSampler` is the picture; `LightMapSampler`, `SpecularMapSampler` ... are not) and one named `<effect>-profile_GLES2/CurrentTechnique` (type 0x16), a string at value+16: `Opaque`, `LightMap_burn`, `LightMap_burn_specmap_alpha` (alpha = gloss) draw solid; `Alpha...`, `AT_...` cut out or blend. A track's node `Lod_low` is a far copy of the whole track.


# Ferrari GT: Evolution

A `.bar` is `u32 packed, u32 size, zlib` (padded up to 64 bytes) around a pack: `u16 n`, n x `{u32 offset, u16 id}`, the last one the end. `textureslib.bar` is such a pack unpacked, each texture `u32 packed, u32 size, zlib` around a GT Racing texture.

* `objectslib`: 0x61 a mesh, as GT Racing's; 0x62 a car, GT Racing's 0x65 without part names (19 parts in a fixed order: body, lod, 4 wheels, 4 rims, stop lights off, shadow, interior, head lights off, stop glow, head glow, head cone, stop lights on, head lights on); 0x5f particles. After a car's normals: 8 bytes, then for the root and each part `f32 xyz, f32 quaternion`, its place.
* `sceneslib`: `u16 count`, then 31 bytes per object: `u16 mesh id, f32 xyz, f32 quaternion, u8 flags`.


# Levels (`.bclara`, `.blibclara`)

Asphalt 8, Overdrive and Xtreme: see the comment at the top of `src/gt_clara.cpp`.


# Asphalt Overdrive

## `.dcmp`

A zip (stored), with a few bytes in front of it: the directory's offsets count from the zip's own start.

## Packed files

```
"\0w"  varint size, varint packed size, one LZ4 block
"\0u"  varint size, varint packed size, an "LZMA alone" stream
```

Unpacked, a `.tga` is a PVR v3 (top row first) or a Targa; `.tga__alpha` is the alpha of the `.tga` of the same name.

## `.pig` - model

```
u32 100, u16 node count
node:   u32 100, u16 + name, u8 type, u16 parent (FFFF: none),
        f32 position[3], rotation[4] (x y z w, stored conjugated), scale[3], radius, u16
u8, u16 entry count
entry:  u32 100, u32 node, u16 level count
level:  u8 level (0 / 1 = LOD0, 2, 3), u32 100, u16, f32 box[6], u16 part count
part:   u32 100, u32 flags, u32 attributes, f32[3],
        (flags & 1: f32 offset[3], f32 scale[3]),
        u16 vertices, u32 indices, u16 + material, u16 shader,
        6 x (u16 + texture, u16 + texture), u8, u32 block size, block
```

The block holds one stream per attribute bit, lowest first, then the u16 indices (a triangle list);
each stream starts with u16 n and n bytes of padding.

| bit | attribute | size |
|-----|-----------|------|
| 0 | position | f32 x3; with flags & 1, s16 x4: offset + v / 32767 x scale |
| 1, 2, 3 | normal, tangent, binormal | s8 x4 with flags & 8, else s16 x4 |
| 6 | colour | u8 x4 |
| 7, 8, 9 | uv sets | s16 x2 / 32768 with flags & 0x40 / 0x80 / 0x100, else f32 x2 |
| 4, 5, 10 | (not used) | 4 or 8 |

Z is up, the car faces -Y, metres. The detachable parts (`detach_door_L_70` ...) hang from a pivot whose
rotation undoes their own.


# Asphalt 5 HD

The iPad game keeps nearly everything in one file, `Asphalt5iPad.app/package_general.bar` (about 560 MB); the movies (`.mov`, `.m4v`: H.264 + AAC), the menu pictures (`.png`), `gamecfg.bar`, `strings.bar` and the `gll_*.pak` files lie beside it.

## `package_general.bar`

    u16 count
    u32 offset[count]        from the end of this table; offset[0] = 0

Each section either is another table of the same kind, or an **id pack** as in GT Racing (`u16 n; n x { u32 offset; u16 id }`, offsets from the end of the table, the last entry an end marker). The sections of the 1.1.1 build:

| # | What | G Tool names it |
|---|------|-----------------|
| 0 | game settings | `0.bin` |
| 1 | a table of 207 WAVE files (IMA ADPCM; the first are the music) | `1_sounds/N.wav` |
| 2, 3 | per car / per event data | `2_data`, `3_data` |
| 4 | `RLEM` pictures, one per track (palette + run-length; not decoded) | `4_data` |
| 5 | the objects: 0x61 meshes, 0x65 models | `5_objects/<thousand>/N.mesh`, `5_objects/models/N_<label>.model` |
| 6, 9, 11, 12 | per track data (props with positions and properties in 9) | `.bin` |
| 8 | the textures | `8_textures/N.tex` |
| 13 | racing lines (`ICAB`) | `13_data` |

## Textures

    u16 width, height
    u16 format               6: PVR v2 (PVRTC) from +12;  8, 0x400: RGBA8, width x height x 4
    u16 count
    u32 size
    ...data

Stored bottom row first, like GT Racing's.

## Models and meshes

The GT Racing layouts (see above) with two changes:

* 0x65 models: the materials are `u16 count`, then each `{ u16 flags; u16 texture; f32; extra }`, the extra u16s set by the flags (1: one, 2 and 4: two each - light-mapped and layered surfaces). With every flag 0 this is the GT Racing layout.
* 0x61 meshes carry a longer header (a bounding sphere, a box and a pivot) before the attribute list, which starts `09 01 04 00` (the positions).

A car model (`N_body.model`) names its parts by role: `0001_body`, `0002_lod` (the far model), `0003_Wheel_FL` ..., `0007_plane_FL` (the rims: the wheel parts are only the tyre, the disc and the caliper), `head_lights_off` / `_on`, `head_glow`, `head_cone`, `head_reflection`, `stop_lights_off` / `_brake` / `_all`, `seats`, `details`, `damage_*` (the dented panels shown after a crash) and `underglow`. The wheels are stored at the origin (some cars' rear wheels already out to the side); the game puts each wheel's centre at its tyre-trail point, a radius up. In some cars the meshes and the empties are not in the same frame: the body's middle a long way from the wheels' middle (cars 7, 11, 14, 18, 24, 31), or the body under the ground (3, 22 ...); G Tool moves the empties to the body. A bike's trails FL / FR are its front and back wheel; the rear wheel is in the BL / BR parts, at the origin. The per-node section after the empties is one identity key per node. Its empties: smoke, the tyre trails, the stop-light trails, the particle emitters. The body texture's paint areas are magenta, a key the game replaces with the car's colour.


# Asphalt Street Storm

The Android game downloads its data as `.zip` packs: a car in `X_high.zip`, `X_medium.zip`, `X_low.zip`, `X_vlow.zip` (models) and `X_tex_high.zip` ... (textures, with `X.texmap`: one `name.tex:0` per line); `CarsCommon_*.zip` (common rims, tyres, calipers, discs), `NewYork_*.zip` and `NewYork_tex.zip` (the city), `levels.zip` (traffic, props, garage), `commons.zip`, `Cars.zip` (the car database, `#LZ4` JSON), `export.zip` (the level entity lists as `#LZ4` CSV), `levelFiles.zip` (the levels' `.lvc` scenes), `.voxpack` sound banks.

## `#LZ4`

    "#LZ4"  u32 plain size  LZ4 block

Around whole `.bdae`, `.json`, `.csv`, `.lvc` files and the textures (a KTX inside: ETC2 RGB / RGBA).

## `.bdae`

Overdrive City's BRES with the root record 8 bytes shorter: textures at +0x94 (32 bytes each), materials +0xAC (0x50), geometries +0xB4, scene +0xDC. Exported Z-up from 3ds Max. The texture names are the artist's (`CarPaintVRayCompleteMap.tga`) and often not shipped; `x.tga` may ship as `x.tex`.

Vertex and index buffers are packed one by one: the blob reference points at

    "padA" " 4zL"  u32 packed  u32 plain  u32 checksum  u32 ?  u32 plain  u32 0  u32 0   LZ4 block

## Cars

`X_body_0.bdae`: the body. Its node tree has `bone_wheel_FL_position` ... (the right side turned 180 degrees), `lights_*`, `nitro_dummy_*`, `pilot_hands`, `pilot_torso`, `spoiler`. The wheels are files beside it: `X_Wheel_[FL_|F_|]Rim|Tire|Disk|Etrier[_0].bdae` (a corner's, an axle's, or all four's); `_refl` files are the reflection shells. A car with no tyre file uses `Common_Tire.bdae`. The body's paint is a grey mask (`X_Mask_BodyPaint.tex`, `X_CarBody.tex`) the game multiplies by the paint colour.

## Levels

`levelFiles.zip/NewYork.lvc` (`#LZ4`, then "DICT"): the scene, entity by entity, as records of `u32 size; u32 key hash; value` - position (`1e1e3f06`, 3 floats), rotation (`ed1c7208`, quaternion), scale (`c3a4f506`), model (`be798b09`, a `.bdae` name) - nested under their parents. `export.zip/NewYork.csv` lists the same entities (id, name, local position). Not read yet.

What is known of the nesting (0.9.0): every entity starts with the 4 bytes `55 84 7a 4c` followed by `39 37 68 4c` twice (its class), and its components (the transform `b4ed6201`-class block and others) follow the same shape: `u8 ?; u32 class; class again; 6 zero bytes; u8 n; u32 block size (with itself); records`. For plain groups and model entities the 6 bytes before an entity are `u32 child count; u16 kind` (2 group, 3 script group, 4 light probe, 5 model) and the children follow it depth first (`Root` 4, `LightProbes` 5, a traffic light 2: its sign and its snow version). Children's positions are local (two `Trecere` crossings at different places hold children with the same positions). Buildings (kind `0x40`), cameras and cinematic objects do not carry the count there - their last component's last record ends right before the entity - so their children cannot be counted yet, and the tree breaks after the first building.


# Asphalt 6: Adrenaline and Asphalt 7: Heat

## Numbered files

The data is a set of numbered files (`file000004.dat`, `file001088.dat`, `file00a.bin` ...). Their first four bytes are raised: by 1, 2, 3 and 4 (`PK\3\4` reads `QM\6\8`, a PNG `\x8aRQK`, `<?xm` reads `=A{q`), so subtracting gives a zip (a `.bdae` model zip, or a texture pack: `Data/#temp/CarTga/*.tga`, `TrackTga/*.PVRTC4.tga`), a PNG, an XML, a GLSL shader or a bare BRES. The sound packs (`file00a.bin`) are zips whose every local header signature is raised by one each (`QL\4\5`), files stored one after another.

## 32-bit BRES

    "BRES" fe ff 00 00   u32 0x3c   u32 size   u32 relocation count   u32 0
    u32 relocation table (0x3c)   u32 strings start   u32 strings end = root   ...

Pointers are u32 file offsets (each listed in the relocation table); a string is preceded by its u32 length; an array is u32 count + pointer; a data pointer points at a u32 before the data.

| | Asphalt 6 | Asphalt 7 |
|---|---|---|
| textures | +0x4c, 0x14 each (name, id, path) | +0x68, 0x10 each |
| materials (0x24 each: name, id, -, effect, params) | +0x5c | +0x78 |
| geometries (0x10: name, id, -, mesh) | +0x64 | +0x84 |
| controllers (0x0c: type, name, data -> source url) | +0x6c | |
| visual scenes (name, id, nodes) | +0x94 | +0xb0 |
| sampler parameter type / texture index | 0x0b, at value+8 | 0x0d, at *(value+4) |

Material parameters: 0x18 each (name, sid, type, count, value). A mesh: vertex count +4; Asphalt 6: sub-meshes +0x0c / +0x10, stride +0x2c, attribute offsets / types / components +0x30 / +0x38 / +0x40 (arrays), vertices +0x50; Asphalt 7: strides / offsets / types / components +0x08 / +0x10 / +0x18 / +0x20, vertices +0x30, sub-meshes +0x38 / +0x3c. A sub-mesh is 0x38 bytes: material name +4, first and last vertex +0x20 / +0x24, index count +0x28, u16 indices +0x2c. **Asphalt 7 counts the indices from the sub-mesh's first vertex, Asphalt 6 from the mesh's.** A material's effect name (+0x0c) says how it is drawn: `#Diffuse-Additive-fx`, `#Diffuse-AlphaTest-...`. A node is 0x50 bytes: name, id, sid, translation +0x0c, rotation (x y z w) +0x18, scale +0x28, children +0x38, instances +0x40 (0x20 each: type, -, -, url +0x0c, -, bindings).


# Asphalt Xtreme

Android, Gameloft's Asphalt Overdrive engine. Package `com.gameloft.android.ANMP.GloftAXHM`.

## Models (`.pig`)

Asphalt Overdrive's `.pig` (version 100: nodes, then entries per node, levels, parts), with one change after the u8 that ends a part's header (material, shader, six texture slots):

    zeros to the next 16-byte boundary (of the file)
    u32 0
    u8  packed (1; 0 = stored)
    u32 packed size
    u32 plain size        (when packed)
    LZ4 block

Unpacked: the vertex streams one after another, with no u16 padding in front (AO has it): bit 0 position (s16 x4 / 32767 times the part's scale, plus its offset, when flags & 1; else f32 x3), bits 1 - 6 four bytes each (normal s8 x4, tangent, binormal ...), bits 7 / 8 / 9 uv sets (s16 x2 / 32768 when flags has 0x40 / 0x80 / 0x100, else f32 x2), bit 10 four bytes (eight in a few lights: the size left over decides). The diffuse texture uses bit 7. Then the indices: u16 each, written as the difference from the one before (s16, starting at 0).

Skinned parts (`skinned_mesh`: the 911 Safari's mud flaps) have 8 bytes more per vertex: u8 x4 bone, u8 x4 weight (/ 255) after the other streams. After their block: u16 (2), u16 bone count, u32 0, and a second block packed the same way: per bone 6 floats (a box) and u16 node twice; then per bone a 4 x 4 inverse bind matrix (columns). A vertex goes to sum(weight * node world * inverse bind * position).

## Textures (`.tga`)

PVR v3, pixel format 34 (ASTC 8 x 8), with a metadata block FourCC `zstd` (key `jetc`): per mip level u32 offset (in the body), packed size, plain size. Each level is a zstd frame of the old v0.6 format (magic `26 B5 2F FD`), which current zstd reads only with its legacy support.

Each car has `_df` (details: wheels, interior, badges), `_df_mk` (its material mask), `_df_nm` (normal map), `_occ` (the body: livery and occlusion) and `_occ_mk`, `_liveryNN_occ` / `_liveryNN_occ_mk` (the other liveries), and `_glows`. Shared textures (`car_bottom_df`, `license_plates_df`, `car_tires_rally_df`) are elsewhere in the game's data.

# Asphalt 9: Legends

Steam (PC), Gameloft's Jet engine.

## Packs (`.pack`)

Two zero bytes, then a zip (the offsets in it count from the start of the file). Sizes and offsets are in zip64 fields. Files are stored and named by a 64-bit hash, 16 hex digits; their kind is told by their first bytes. The first entry (deflated) is the pack's index; it and the files that start with four zero bytes are encrypted and left alone. The files follow the game's own path order: in `tex`, a car's textures come together in the order its liveries, paint mask (BC7, blue = shading), details (BC3), details mask (BC7), normal map (BC5), rim mask (BC7, 256 x 256: red = the rims), lights (BC7), glass (BC3), far-model set - and the cars in the order of `mdc`. `tex` textures, `tex_lowres` their small levels, `lm` lightmaps, `prb` probes, `gin` menus, `mdc` cars, `mde` environment, `so` sound.

## Textures (`\x89jtex x`, little-endian)

    0x1B u16 x 2  width, height
    0x20 u8       format: 5 RGB8, 6 RGBA8, 11 BC1, 12 BC3, 34 BC7, 35 BC6H (unsigned), 36 BC5
    0x23 u8       2 sRGB, 8 normal map
    0x24 u8       3 = cube
    0x26 u16      mip levels
    0x33 u16 x 2  the full picture's width, height
    0x45 ...      the levels, largest first

A level: u32 size of the whole record, u32 that less 14, u32 unpacked size, u8 codec (0 plain, 3 zstd), u8, two floats (value range), then the data (the second size less 8 bytes). A cube's faces, and the second picture of a `gin` file, are blocks of the same kind (size, size less 14) around theirs.

## Models (`\x89jmox`)

0x11: five lists, u32 offset and u16 count each: nodes, materials, streams, meshes, skinned meshes. Names are u32 length and letters XORed with 0xAB.

* **Node**: name, s16 parent, position f32 x 3, rotation f32 x 4 (x y z w), scale f32 x 3, u16 count of extra values.
* **Material**: name, 53 bytes. No texture paths.
* **Stream**: u8 what, u8 codec (0 plain, 2 zstd), u32 packed, u32 plain, data. What: 0 position, 1 normal, 2 - 9 tangents, 10 colour, 11 - 18 uv sets, 19 bones, 20 weights, 21 indices.
* **Mesh**: u16 node, u32 LOD mask (bit 1 = best ... bit 5), u8, box f32 x 6, u16 parts, the parts.
* **Part**: three u32 attribute masks (bit = stream), box f32 x 6, u8, u8 index bits, u32, u32 triangles, u32 vertices, u32, u32 index count, u32 index byte offset, u32 material, u16. Then for each bit of the first mask (0 - 20) u8 format, u8 kind and:
  * kind 0, 2: offset and scale (one float per component each), u32 byte offset
  * kind 1: a constant (one float per component), no offset
  * kind 6: u8 bits per component, offset, scale, u32 byte offset
  * kind 7: 8 floats, u32 byte offset

  Components: 3 for bits 0 - 1, 2 for 11 - 18, 4 else. A skinned part is followed by u8 bone count and a stream of 90 bytes per bone: its box f32 x 6, the inverse of its place when bound (f32 x 16, columns), u16 node. A vertex goes to the sum of weight x (node place x inverse) x position, with bones from stream 19 (u8 x 4) and weights from 20 (u8 x 4 / 255). A bind matrix may carry a scale its node lacks (the Jesko's wing, 0.726): it is divided out.

Position, kind 0: format 2 f32 x 3, 6 s8 x 4 / 127, 10 s16 x 4 / 32767, times scale plus offset. Kind 6: each component signed, in as few bytes as hold its bits, / (2^(bits-1) - 1), times scale plus offset. UVs are kind 6, and the result is times 8. Normals: octahedral, s8 x 2.

Indices: triangle strips, stored as signed differences (index bits wide, in 1 or 2 bytes) from the index before. A zero difference ends a strip; as the first of a strip it is a vertex (the index the strip before ended on, or vertex 0 at the very start). Triangles with a repeated index are skipped.

Z is up, the front is +Y.

## Asphalt 9: collision (`\x89jclx`)

At 0x0C one byte each: ground meshes, boxes, spheres, cylinders, capsules, two unused, surfaces. At 0x1C u32 packed and plain sizes, then a zstd frame. Inside, in order (names: u32 length, bytes XOR 0xAB):

* surfaces: name (`coll_groundNoDragA_asphaltnew`, `coll_wall_air_respawn` ...), u32
* ground meshes: u32, u32 vertices, u32 triangles, f32 x y z per vertex, then per triangle three indices (u16, u32 from 65,536 vertices) and a u16 whose high byte is the surface (the low byte: flags)
* boxes: name, position (3 f32), rotation (x y z w), half size (3 f32), u8
* spheres: name, position, rotation, radius, u8
* cylinders and capsules: name, position, rotation, radius, half height along Z, u8

A shape named `Total` is the box round all the others.

## Asphalt 9: sounds

`Vxvs`: "Vxvs", u32, "0.0.4" ..., at 16 u32 header length, at 20 u32 data size; at 24 "Segm", at 32 u32 count, then 32-byte records from 36: u32 id, u32 type, u32 rate, u32 offset (from the end of the header), u32 size, u32 samples, u32 channels, f32 volume. Each sound is a RIFF WAVE, MS-ADPCM (format 2: 32 kHz mono, 1,024-byte blocks of 2,036 samples, the seven standard coefficients).

`Voxarch1`: at 0x10 u32 count, at 0x1C the end of the records, at 0x28 and 0x3C the start and end of the names. Records of 16 bytes from 0x80: u64 hash, u32 size, u32 offset. At 0x24 a table: per record, u32 where its name starts from the names' start (the names are in an order of their own). Each file is Musepack SV8 (`MPCK`, then the `SH` packet).

# Asphalt 8: Airborne

Packs: `files/assetpacks/<pack>/<version>/<version>/assets/data/*.jpk`, plain zips. `music.jpk` has Gameloft's own signatures (local 0x12345678, directory 0x10351d28, end 0x14311d28); its offsets are a zip's.

Models (`.pig`): Asphalt Overdrive's file, parts in Asphalt Xtreme's packed layout (see `gt_aoverdrive.cpp`), the packing byte 2: one zstd frame (u32 packed, u32 plain). Part flags gain bit 31. The textures' uv set is attribute bit 7.

The body (`carpaint`) takes `X_occ` (its shading, decals, liveries); `X_occ_mk`'s red marks where the paint colour goes.

Textures (`.tga`): PVR v3, ASTC (format 27 - 34) or ETC; a metadata block `zstd` (per level: u32 offset, packed, plain) or `jlz4` (one LZ4 block: offset, packed, plain). Shadow maps: u32 666, u32 width, u32 height, u32 channels, the pixels.

Sounds: RIFF WAVs (MS-ADPCM, IMA ADPCM, PCM) and `.vxvs` banks as in Asphalt 9.

# Sounds (all games)

WAV `fmt ` 2, MS-ADPCM: per block and channel a predictor, u16 delta, two u16 samples, then nibbles (high first). WAV `fmt ` 0x11, IMA-ADPCM: per block and channel u16 sample, u8 step index, u8; then per 4 bytes a channel's 8 samples, low nibble first. Both are handed out as 16-bit PCM.

`Voxarch1` (Street Storm's `.voxpack`, Asphalt 9's voxarch): see Asphalt 9's sounds.

`.vxvs` banks: version 0.0.4 has 32-byte sound records, 0.1.0 has 36-byte ones; the table's size at +28 is 4 + record x count.


# PVR v2: grey formats

Pixel type 0x16 (OGL I_8): a byte of grey per pixel. 0x17 (OGL AI_88): grey, alpha. GT Racing 2's minimaps are SPLIT zips of two such files (`rgb.pvr`, `alpha.pvr`).

# Asphalt Overdrive: skinned parts, unpacked layout

Flag bit 31: after the streams the attributes name, two more of 4 bytes a vertex (bone indices, weights / 255), then the indices. After the part's block: u16, u16 bones, u32 size (92 a bone), per bone a box (6 floats) and its node (u16, twice), then per bone the inverse bind matrix (16 floats, columns).

# Asphalt 9: `.janim`

`89 6A 61 6E 78` ("\x89janx"), 2 more letters, u32, u16, u16, u8 block count; per block u32, u32 packed size, u32 plain size, a zstd frame (the shell as published on ResHax). The inside is not known. G Tool looks for names (u32 length, letters XOR 0xAB) followed by u16/u32 key counts, rising f32 times, and unit quaternions (f32 or s16 / 32767) or f32x3, apart or interleaved, and takes nothing else.

# Nintendo 3DS

NCSD / NCCH / CIA, RomFS (IVFC), LZ10 / LZ11, CGFX, CTPK; PICA textures in 8x8 Z-order tiles, ETC1 and ETC1A4 included. An encrypted NCCH is reported, not decrypted.
