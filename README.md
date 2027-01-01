# G Tool

**A viewer and exporter for Gameloft's racing games: browse the game files, look at the cars in 3D, and export models and textures.**

by **GM25** · Windows (GUI + command line) · the command-line core also builds on Linux and macOS

G Tool is Monkey Tool's twin for Gameloft: the same window, profile picker, loading screen, tree, search, 3D viewer and exports. It only reads: there is no import and no editing, and it never changes the game's files.

| Series | Games |
|--------|-------|
| Gameloft racing | Overdrive City, GT Racing: Motor Academy (Hyundai edition and Free+, Android), GT Racing 2 (Android), Ferrari GT: Evolution (iPhone), Asphalt: Urban GT 2 (PSP), Asphalt: Injection (PS Vita, decrypted) |
| Asphalt | Asphalt 4 HD (iPhone / iPod touch), Asphalt 5 HD (iPad), Asphalt 6: Adrenaline (Android), Asphalt 7: Heat (iOS / Android), Asphalt 8: Airborne (Android), Asphalt Overdrive (Android), Asphalt Street Storm (Android, Windows), Asphalt Xtreme (Android, Netflix), Asphalt 9: Legends (Steam) |

**Several games at once, one per tab.** Each game opens in a tab of its own, as documents do in an editor: Asphalt 4 in one tab, GT Racing 2 in the next, each with its own tree, search, filter and selection; Ctrl+T, Ctrl+W and Ctrl+Tab as in a browser. Under the tabs an Office-style **ribbon** (File, Home, Export, View, Display, Help: groups of large buttons, a caption under each group), then the tree and the viewer, and a status strip with the mouse hints. A new tab opens on the **Start page**: the games, and the folders opened before (one click opens them again). Graphite and amber, light or dark.

It opens on a **game profile**: you pick the game and point it at that game's files, and they are indexed where they are. **Nothing is unpacked to disk**, not even the archives: an Android `.obb` (a zip, or GT Racing's own pack format), an iOS `.ipa`, Asphalt 4's `.bar` archives and GT Racing's numbered `.ba` packs are listed as folders, and an asset's bytes are read the moment you click it.

## Features

* **3D viewer** with textures, the paint colour from the car's `.tx`, see-through glass, LOD levels (a car opens with its `_LOD3_RACING` and `_LOD2_TYCOON` files as extra levels), vertex colours and the helper meshes (collision hull, ground shadow card).
* **Export models** to **FBX / OBJ** (with textures as PNG beside them, already linked; the OBJ gets its `.mtl`) or **glTF 2.0 .glb** (textures inside). The wheels and every part are placed where the game's node tree puts them, and the scene's empty nodes (wheel controllers, light and exhaust effects, the driver's seat) come along as named empties.
* **Export textures** to **PNG / JPG / BMP / TGA / DDS**. Every Overdrive City texture format is decoded: GCBF (chunked LZ4) around KTX ETC1, ETC2, RGBA8; SPLIT pairs (`rgb.ktx` + `alpha.ktx`, merged into one RGBA picture); plain Targa. So is every Asphalt 4 `.rle`: palettes of 16, 64 or 256 colours, packed or run-length, the transparent colour key, alpha planes, PVRTC and RGB.
* **GT Racing: Motor Academy**: the two Hyundai cars with every part (showroom LOD0, race LOD1_RACE, far LOD2; lights, glows and reflection cards under HELPERS), the wheels placed where the car's tyre-trail points put them, the empties (smoke, trails, cameras); the steering wheels with the driver's hands, the menu track, the sky box, and every one of the 5642 track pieces (`.mesh`). Textures: ETC1, RGBA4444 and RGBA, turned the right way up. The `.obb`'s scrambled names are read back (`VWEZY3VWWUTAEZUK.ba4` is `textures.ba4`).
* **GT Racing: Motor Academy tracks put together**: each track's layout (`montecarlo.ba2/layout_1.track` ...) places all of its pieces where the game puts them - Monte Carlo's harbour, the snow rally, the US road course (`usalt`), the test ring and the drag strip - eight layouts per track (the test oval's pieces are not in this edition's `.obb`). The big boxes round the track's sectors (visibility volumes) are under HELPERS.
* **GT Racing 2**: the main and patch `.obb` (Gameloft's CustomPak) and the `.gla` packs inside them are listed as folders and read where they are - including the disguised zips (`car_meshes.gla`, `car_tex.gla`, `car_interior_tex.gla`, `car_shadow_tex.gla`), also as loose files. All 412 car models (`.bdae`, the older Glitch layout: the car, `_hires`, `_fullres` with its FullRes / MidRes / LowRes / BoxRes levels as LOD0 - LOD3, the `_camview` cockpit, the shadow) with their textures, and all 1149 textures (PVR, SPLIT PVR pairs, Targa, PNG).
* **Asphalt Overdrive**: the game's `.dcmp` archives read in place; the cars (one `.dcmp` each in `dlcs`), traffic and police cars, the track chunks, props and sky (`.pig`: every part placed by the node tree, the detachable doors, hood and boot where they belong, the wheels, three LOD levels, the effect points as empties); every texture, the menus' too (`.tga`: PVR, Targa; LZ4 or LZMA packed; `.tga__alpha` planes).
* **Asphalt 5 HD**: everything in its `package_general.bar`, read straight from the `.ipa`: the 44 cars (body, wheels, lights, seats and details as LOD0, the far model as LOD1, the crash-dented panels as DAMAGE, the lit / glow / reflection shells as HELPERS; the wheels placed at the tyre-trail points; the paint in a colour instead of the game's magenta key, the windows dark glass instead of its cyan one), the traffic and police cars, the scenery and props, all 2858 track meshes, all 1338 textures (PVRTC and RGBA) and the game's 207 sounds (`.wav`, music included).
* **Asphalt 6: Adrenaline and Asphalt 7: Heat**: the games keep their data as numbered files (`file000004.dat` ...) whose first bytes are disguised; G Tool reads each as what it is. A model (a `.bdae` zip) shows under the name of the 3ds Max scene it was made from - `Mercedes_SLRMoss_2010_003 (file000004).bdae`, `London_freemium (file000879).bdae` - and opens in the viewer: the older, 32-bit Glitch BRES (Asphalt 6's and Asphalt 7's two layouts), every part placed by the node tree, materials with their textures, Asphalt 6's cars with FullRes / LowRes / BoxRes as LOD levels and the damage morphers' base mesh, the race-position card and glows under HELPERS; Asphalt 7's tracks (London, Miami, Havana), props, pick-ups. The texture packs (Asphalt 6's track textures, Asphalt 7's 870 car textures and the menus) open as folders; the sound packs (`file00a.bin`) list their `.wav` files, which play; PNG pictures and the shaders show as what they are.
* **Asphalt Street Storm**: the game's downloaded `.zip` packs read in place. Each car's body (`X_body_0.bdae`, `X_Body_0.bdae`, `X_0.bdae`, in its `_high`, `_medium`, `_low` and `_vlow` pack) opens **put together**: the rims, tyres, brake discs and calipers (whatever the car's files call them: `_Wheel_BL_Rim_0`, `_rim_B_0`, `_Caliper_F_0`, `_Tire_0` ...; or the common tyre) placed at the body's `bone_wheel_XX_position` nodes, the spoiler (`_eleron_0`), the textures its `.texmap` lists given to the right materials - lights, badges and logos, interior, grille, rims; a part that only has a channel mask shown by the mask's shading in the part's colour - the body painted (the game's grey paint mask times a colour). The traffic, New York's buildings, props and decals, the garage and showroom, and every texture (`#LZ4` around KTX ETC2). The `.json` / `.csv` files (`#LZ4`-packed text) show as text.
* **Movies and sounds play in G Tool**: select a `.mov`, `.m4v`, `.mp4` or `.wav` (Asphalt 5's trailer and its menu movies, its music and effects) and it plays in the viewer pane - Play / Pause (or click the picture), Stop, a seek bar, the time, Loop. Windows' own Media Foundation does the decoding (Windows 10 and 11 play H.264 .mov / .m4v out of the box); where it cannot, *Open in player* hands the file to the program Windows uses. Ribbon → Home → *Movies & sounds* lists only these.
* **Asphalt 4 HD**: the cars and bikes with their wheels, underside and interior pictures (the rims the car's `.cfg` names, or the nearest set when that one is missing), half-stored cars mirrored into whole ones as the game draws them, the low-detail `_l` version as a second LOD level, the light points as empties; the riders' poses, the traffic, the garage and menu objects (`.vobj`), and the tracks' scenery (`.bg`, every object in place with the textures the track's `.cfg` lists, colour variants made with their `.p` palettes).
* **Asphalt 8: Airborne** (Android): the game's `.jpk` packs read in place (`files/assetpacks`; the app's account and web data beside them are never listed). The cars (`.pig`, Asphalt Xtreme's layout with the streams packed with zstd) open whole with their wheels, lights, glass and detachable parts, the body in a paint colour where the game's `_occ_mk` mask says (decals, liveries and carbon stay); the tracks' pieces and props in their places; every texture (`.tga`: PVR, ASTC packed with zstd or LZ4, and the raw shadow maps); the sounds as WAV (the `.vxvs` banks sound by sound) and the music (Musepack `.mpc`, exported as it is).
* **Asphalt: Urban GT 2** (PSP): the game's `.iso` read in place, and its one data file, `PSP_GAME/USRDIR/DataPSP/edit.mfd`, opened as a folder. The cars (`models/cars/car_<id>.ugt`) with their liveries, the one wheel the game keeps set at the four arches; the tracks' graphic objects (`models/tracks`) and the other models; every picture (`.BTX`: 16 or 256 colours, PSP-swizzled). The videos (`.pmf`) and music (`.at3`) are listed as files. Cars the game's car list can be matched to carry their name and first paint (`car_3020_MonsterS4R`); the others are named by their id and shown in a plain paint colour.
* **Ferrari GT: Evolution** (iPhone / iPod touch): the 32 cars with their rims, 9 tracks put together from their scenes, every track piece, texture and sound, read inside the `.ipa`.
* **Whole tracks**: Asphalt 9 Legends' cities (`_WHOLE_TRACK_...jtrack`, plain colours), the levels of Asphalt 8, Overdrive and Xtreme (`.bclara`), and the tracks of Asphalt 4, 6, 7, GT Racing, GT Racing 2 and Ferrari GT open as one model to fly through, and export as one.
* **Asphalt: Injection** (PS Vita): a decrypted copy's folder, its `.psarc` archives or its `.vpk`: the `.bdae` models, `.gxt` pictures and sounds. Not yet tried on the game's own files.
* **Check this game** (Help tab; `CHECK_ALL_GAMES.bat` for every folder in `Games`): measures every car, track, picture and sound and writes what looks wrong to `GTool_check.txt`.
* **PS Vita packages**: a `.vpk` and the `.psarc` archives in it open as folders, `.gxt` pictures decode. A `.vpk` dumped straight from the console is still encrypted (PFS): G Tool says so and does not decrypt it.
* **Asphalt Xtreme**: the cars (`.pig`, Asphalt Overdrive's layout with the vertices and indices packed) open **whole**: body, wheels and tyres, calipers, lights, glass, the detachable doors, hood, bumpers and wing, and the skinned parts (mud flaps) put on their bones; LOD1 - LOD3 and the `_low` / `_rfx` versions too. Every texture (`.tga`: PVR with ASTC 8 x 8 blocks, each level packed with zstd) - diffuse, masks (`_mk`), normal maps (`_nm`), glows, liveries. A car with liveries only shows its first on the body; a texture named after the car's other class (`Car_Monster_..._glows`) is found under its own.
* **Asphalt 9: Legends** (Steam): the game's `.pack` files read in place. The cars (`mdc.pack`, `.jmodel`) open whole - wheels, calipers, glass, interior, doors and the other detachable parts placed by the node tree - with up to five LOD levels and the effect points as empties; the tracks' pieces and props (`mde.pack`) under their own names; every texture (`.jtex`: BC1 - BC7, zstd) of `tex.pack`, the lightmaps (`lm.pack`), the reflection probes (`prb.pack`) and the menus (`gin.pack`). The cars carry their textures (paint mask in the paint colour, details with normal map, glass, tyres), and their textures and liveries are listed under the car.
* **Animations play in the viewer**: open a model and press Play (or the space bar), or open an animation file and it plays on the model it moves. Pick the clip, drag to any moment, Loop. A `.glb` takes the animations along, skeleton and all; FBX and OBJ are the model at rest. Works for `.bdae` animations; Asphalt 9's `.janim` play only where their keys can be made out (see below).
* **Pictures** (Display tab): give any material another picture of the car's, or another of its UV maps. It is remembered in `GTool_pictures.txt` beside the program and used in every export from the window.
* **Asphalt: Urban GT** (the first one; Nintendo DS `.nds`, phone `.jar`): the files are listed and saved, LZ-packed ones unpacked, `.png` pictures shown. Its own models and pictures are not read yet. Not tried on the game itself.
* **Asphalt 5 tracks**: `package_general.bar/tracks/track_1000.track` and on: every piece of a track in one model. Where the places of the pieces are not found, they lie side by side, each an object of its own, and the line under the view says so.
* **Viewer tools**: wireframe over the model or alone (W); a list of the parts to show or hide one by one, or one alone (P, or right-click the view); a **paint colour** of your choice for the cars' bodies (Asphalt 5, Street Storm), in the viewer and in every export. Textures zoom at the pointer and slide, and show one channel at a time - red, green, blue, alpha - for the games' channel-packed masks (C, F, 1).
* **Fast batch export** with one worker per core, the model format chosen in the ribbon (FBX, glTF or OBJ), a progress bar and *Stop* (Esc). Normal maps go with the models (Street Storm's `_NRM`): inside the .glb, beside and linked from the FBX.
* **Original files**: any file, a folder, or the rows picked, saved exactly as they are in the game - out of the `.obb`, `.ipa`, `.bar`, `.ba` and `.gla` packs, unconverted (right-click → *Save the original file*, Ctrl+Shift+E, or Export → Original files). That is also the way to send a sample of a format G Tool does not read yet.
* **Several assets at once**: Ctrl+click and Shift+click select rows as in Windows Explorer; right-click a folder to export every model and texture in it.
* **Search, sort, filter**: type in the search box (several words: all must match), sort by name, extension, size or date, show only textures, models or data.
* **Light and dark theme**, remembered between runs.
* A **command-line tool** (`gtool_cli`) for batch work.

```
Cars/BMW_507/BMW_507.bdae                      ->  .fbx / .obj / .glb (+ its LOD files)
Cars/BMW_507/Textures/car_BMW_507_details_ala.tga  ->  .png / .jpg / .bmp / .tga / .dds
carsb.bar/Cars/BMWM6.obj                       ->  .fbx / .obj / .glb (+ BMWM6_l.obj)
tracksk.bar/Tracks/TRACK09/TRACK09.bg          ->  .fbx / .obj / .glb (the track's scenery)
carsb.bar/Cars/BMWM6.RLE                       ->  .png / .jpg / .bmp / .tga / .dds
objectshires.ba5/models/342_hyundaigenesiscoupe...model  ->  .fbx / .obj / .glb
textureshires.ba4/36300.tex                    ->  .png / .jpg / .bmp / .tga / .dds
```

## Building it yourself

### Windows: double-click `BUILD.bat`

You need nothing installed. If no C++ compiler is found, the script downloads a portable one (w64devkit, about 75 MB) into this folder, uses it from there and installs nothing on your system.

```
dist\GTool.exe          the program
dist\gtool_cli.exe      the command-line version
```

No DLLs are needed: every decoder is compiled in.

> Don't click inside the build window while it runs. Selecting text makes Windows pause the console, and the build looks frozen until you press **Esc**.

### CMake (Visual Studio, MinGW, or Linux/macOS for the command-line tool)

```
cmake -B build
cmake --build build --config Release
```

On Linux and macOS only `gtool_cli` is built; the GUI is Windows-only.

## Using it

1. **Choose a game.** The tool starts on the **Start page**: click a game's *Open...*, a folder you opened before, or **Open game** (Ctrl+O) for the profile picker. A game opened while the tab already holds one gets a new tab.

2. **Point it at the game's files.** For Overdrive City, pick the `overdrive_cars` folder (or the folder above it, or the game's `.obb`). For GT Racing, pick the folder with its `.obb` (`Android/obb/com.gameloft.android.ANMP.GloftGTHY`, or the folder above `Android`); if you have it as a .zip, unzip it first. For GT Racing 2, pick the folder with its `.obb` files (`Android/obb/com.gameloft.android.ANMP.GloftRAHM`), or a folder of `.gla` files taken out of them. For Asphalt 6 and 7, pick the folder with the numbered `file0000xx.dat` files (the game's data folder, or the iOS `.app`), or the folder with Asphalt 7's `.ipa` (its data files are unpacked once into G Tool's cache folder). For Asphalt Street Storm on Windows, pick the folder with its `.appx` package; on Android, pick the folder with its downloaded `.zip` packs (`CarsCommon_high.zip`, `NewYork_high.zip`, the cars' packs), or a folder of the packs unzipped (a folder per car with `high`, `medium`, `low`, `vlow` inside, `CarsCommon_high` beside them). For Asphalt Xtreme, pick the game's data folder (`Android/data/com.gameloft.android.ANMP.GloftAXHM`) or any folder of its `.pig` and `.tga` files. For Asphalt: Urban GT 2, pick the folder with its PSP `.iso`. For Asphalt: Injection, pick the folder with its decrypted files or `.vpk`. For Asphalt 9, pick the game's Steam folder (`steamapps/common/Asphalt 9 Legends`). For Asphalt 8, pick the game's data folder (`com.gameloft.android.ANMP.GloftA8HM`) or its `files/assetpacks`. For Asphalt Overdrive, pick the game's data folder (`Android/data/com.gameloft.android.ANMP.GloftAEHM`, the one with `files/data` in it), unzipped. For Asphalt 4 HD and Asphalt 5 HD, pick the folder the `.ipa` is in, or the `ASPHALT4.app` / `Asphalt5iPad.app` folder unpacked from it (or the folder above `Payload`). Only names and sizes are read, so the tree is ready in a moment.

3. The tree shows every asset under its path. **Type in the Search box** to narrow the list: `bmw` leaves only the BMW assets, `lamborghini lod2` only the Lamborghinis' city-builder models. Clear the box to get the whole tree back.

4. **Select a movie or a sound** and it plays (see above). **Select a texture** and it is previewed (the size and format are shown under it). **Select a model** and it opens in the 3D viewer:

   | Action | What it does |
   |--------|--------------|
   | drag | turn the model |
   | right-drag | slide the view |
   | wheel | zoom |
   | **G** (a whole track) | stand on its road; again: another spot |
   | right button + W A S D, E / Q (a whole track) | look round and fly, Shift: faster |
   | **Ctrl** + drag | move the model, X and Y |
   | X / Y / Z boxes | move the model by an exact amount |
   | LOD dropdown | LOD0, LOD3_RACING, LOD2_TYCOON, HELPERS - or all at once |
   | Display → Textures (ribbon) | switch between textured and plain shading |
   | Display → Vertex colours | multiply in the mesh colours (the city cars' shading) |
   | Export → Highest LOD only | exports write the best detail level alone (no lower LODs, helpers, damage) |
| Home → Find | Cars, Tracks, Music, Sounds, Movies, Shaders: a plain list of that group (cars and tracks: the models themselves); click again for every asset |
| Display → Helpers | show the collision hull and the ground shadow card |
   | Display → Wireframe, **W** | the wireframe over the model, alone, off |
   | Display → Parts, **P**, right click | tick parts to show or hide them; Ctrl + click: that part alone |
   | Display → Tyre texture | Asphalt 9: the cars' tyres, here and in the exports (30 to choose from) |
   | Display → Paint colour | the cars' body paint, here and in the exports (*Game paint* to undo) |
   | wheel / drag on a texture | zoom at the pointer / slide it; **C** channel, **F** fit, **1** actual size |
   | Reset view | back to the starting camera and position 0,0,0 |

5. **Double-click any model or texture to export it.** The file-type dropdown in the Save dialog chooses the format:

   | Asset | Formats offered |
   |-------|-----------------|
   | `.bdae` model | FBX, OBJ, GLB |
   | `.obj` / `.vobj` / `.bg` model (Asphalt 4) | FBX, OBJ, GLB |
   | `.model` / `.mesh` / `.track` (GT Racing) | FBX, OBJ, GLB |
   | `.pig` (Asphalt Overdrive) | FBX, OBJ, GLB |
   | `.model` / `.mesh` (Asphalt 5, in `package_general.bar`) | FBX, OBJ, GLB |
   | `.jmodel` (Asphalt 9) | FBX, OBJ, GLB |
| `.jcol` (Asphalt 9 collision) | FBX, OBJ, GLB |
   | `.tga` / `.rle` / `.tex` / `.jtex` texture | PNG, JPEG, BMP, TGA, DDS |

   For a car, G Tool asks whether to take its other LOD files along (each under its own group; an Asphalt 4 car's `_l` file is its LOD1_LOW) and whether to write its textures beside the model.

6. **Export many**: Ctrl / Shift + click rows, or right-click a folder, then *Export*. Models go out as FBX with their textures beside them, textures as PNG, in the folder structure of the tree.

7. **Right-click → Show the file this asset is in** (Ctrl+L) opens Explorer on the file.

`GTool.log` next to the program records each step, so a problem can be traced.

## Command line

```
gtool_cli list    <gameFolder>                     every asset, its kind and size
gtool_cli convert <gameFolder> <outFolder> [opts]  every model and texture, converted
gtool_cli extract <gameFolder> <outFolder> [words] the original files, unconverted (path holds every word)
                  --tex png|jpg|bmp|tga|dds  --mdl fbx|obj|glb  --only textures|models
                  --no-model-textures
gtool_cli one     <assetFile> <outFile> [--format F] [--all-lods] [--textures]
gtool_cli render  <modelFile> <outPng> [--size W H] [--yaw D] [--pitch D] [--lod NAME]
                  [--at X Y Z] [--dist D] [--road N]  (a spot on a track)
                  [--all-lods] [--plain] [--vcolor] [--wire | --wire-only] [--hide part,part]
gtool check <folder> [words] [--list]   every asset opened: what loads, what does not
gtool_cli audit <folder> <report.txt> [--each]   measures every model and sound (--each: every game folder in it)
gtool find <folder> <group>   what Find lists: car, track, music, sound, movie, shader
every command:    [--paint RRGGBB] (the cars' body paint)  [--tyre NAME] (Asphalt 9)  [--jobs N] (convert's workers)
gtool_cli info    <file>                           what G Tool reads in a file
```

A file inside an archive is named by a path through it:

```
gtool_cli render  ASPHALT4.app/carsb.bar/Cars/BMWM6.obj m6.png --all-lods --lod LOD1_LOW
gtool_cli one     Asphalt_4.ipa/Payload/ASPHALT4.app/tracksk.bar/Tracks/TRACK09/TRACK09.bg t9.glb
```

## How the files work

The formats are described in [docs/FORMATS.md](docs/FORMATS.md): for Overdrive City GCBF, the SPLIT textures, KTX, the BDAE / BRES model layout (relocation table, geometry, sub-meshes, node tree, materials) and the `.tx` sidecars; for Asphalt 4 HD the `.bar` archive, the `.rle` textures and `.p` palettes, the `.obj` / `.vobj` meshes, the car `.cfg` and the `.bg` track scenery; for GT Racing the `.obb` pack and its scrambled names, the `.ba` packs, the textures, and the mesh and model layouts; for GT Racing 2 the CustomPak and "SB" packs; for Asphalt Overdrive `.dcmp`, the LZ4 / LZMA packing and `.pig`; for Asphalt 5 HD the `.bar` package, its textures, models and sounds.

## Not yet

* Asphalt 9: the files' own names are hashes, and which textures a material takes is in the game's encrypted database, which G Tool does not open. The vehicles' names and textures are worked out instead (the order of the files, UV layouts, shapes, by eye); a few names are descriptive. Most track pieces are in plain colours (their textures are named only in the encrypted database), and textures, sound banks, collision and animation files without a known name are numbered in the game's order. Which tyre a car wears is not known but for four of them (choose one under Display → Tyre texture); all share a carbon weave and a grille; licence plates are plain and the callipers share the game's two caliper pictures; the paint colour is G Tool's; liveries are chosen under Display > Livery, and a few may be missing. Tracks are not put together: where each piece goes is in the encrypted files (a track's collision file shows its road in one piece). Collision (`.jcol`) files open as models; the sound banks' sounds play and export as WAV; the music and other `.voxarch` sounds are Musepack, exported as they are; animation (`.janim`) files are unpacked and the parts they move are listed, but how their keys are stored is not documented: they play only where G Tool can prove it read them right. A game update that adds cars adds them unnamed and plain.
* GT Racing 2: the car paint colours (`_body_color_0` ... `_8`) are not offered as choices: a car shows colour 0.
* Asphalt 5 HD: where each track piece goes is searched for, not known; the search was tried on made-up files only. The `RLEM` pictures (`4_data`) are not decoded. The paint colour is G Tool's (one per car): the game's own colour choices are not read. The `gll_*.pak` files (fonts, strings) are listed but not opened.
* Asphalt 6 / 7: the car and track textures that are not in the files given are shown plain. The `.vxvs` engine sounds and a few numbered files (`file000000.dat`, `file000006.dat`) are not read.
* Asphalt Street Storm: the city is not put together yet - New York's buildings and props open one by one. The level's `.lvc` scene is partly read (every object's name, position, rotation, scale and model file are known), but how its objects nest is not: put together with what is known, the props land in the wrong places, so it is left out until the nesting is understood. The paint colour is G Tool's, not the game's; the `.voxpack` sound banks are listed but not opened.
* Asphalt Overdrive: the body paint is a colour the game sets (the car shows its grey occlusion map); the breakable props with bones (cones, barrels) and a few skinned parts are skipped.
* GT Racing: a track's start grid, checkpoints and the other gameplay points (the first resource of each `.ba2`) are not shown. The cars come in the plain grey the game paints over. This Hyundai edition's `.obb` holds two cars; the menus are Flash (`.swf`) files, listed but not opened.

* Asphalt 4: the road surface of tracks 1 to 8 is not in their `.bg`; the game builds it at run time from the track's `.trk` road sections, which G Tool does not read yet (tracks 9, 10 and 12 have their road in the `.bg`). The paint colours (`Car.01.p` ...) are not offered as choices: a car shows the paint its `.RLE` carries.

## Credits

Interface icons: [Fluent System Icons](https://github.com/microsoft/fluentui-system-icons) by Microsoft (MIT), drawn into `src/ui_icons_*.png` by `tools/make_ui_icons.py`.

The image codecs, the FBX / OBJ / glTF writers, the viewer and the window come from [Monkey Tool](https://github.com/zimex25/Monkey-Tool), by the same author. MIT licensed.

Asphalt Xtreme's textures are unpacked with zstd's v0.6 legacy decoder (`src/third_party/zstd`, from [zstd](https://github.com/facebook/zstd) 1.5.5 by Meta Platforms, BSD license - see its `LICENSE`).
