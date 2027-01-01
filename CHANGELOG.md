# Changelog

## 1.1.3 - January 2027

* **Wheels** (Asphalt 5, Urban GT 2): placed by the arches themselves, seen from the side, lengthways and in height. The old search took the lowest edge of the body, so an arch with a liner behind it, or a bumper, sent a wheel to the door (car 22) or up beside the cabin (car 40). Asphalt 5's traffic and police cars, whose wheels all lay in the middle, get theirs at the four corners.
* **Asphalt 5 rims**: the `plane_FL` ... cards are the rims, not a blur effect; they were hidden with the helpers. Shown, on the tyre's outer face (bikes too). One without a picture in the model stays hidden.
* **Asphalt 5 / Urban GT 2 paint**: no purple edges where the paint key meets a seam or a window.
* **Asphalt 6**: the rear lamps, blue in the game's picture (red and blue swapped), are red. Blue cars and police beacons stay as they are.
* **Asphalt: Injection**: a folder (not only a `.vpk`) whose files are still under the Vita's encryption says so when it opens. Before, each file just did not show.
* **GT Racing: Motor Academy**: packs under another name are known by what is in them, and a pack that is cut short opens as far as it goes. A game folder with no 3D model lists what is there instead.
* **Asphalt 3D** is off the game list.

## 1.1.2 - January 2027

* **Asphalt: Urban GT** (the first one) is in the game list, with its icon and loading screen. Its Nintendo DS image (`.nds`) and phone version (`.jar`) open as folders: files are listed and saved, LZ-packed ones unpacked. Its own models and pictures are not read yet. Tried on homebrew `.nds` files, not on the game.

## 1.1.1 - January 2027

Found by exporting 972 real Glitch models and loading every one into Blender 5.3:

* **FBX files open in Blender**: they were written as text FBX, which Blender's importer refuses. They are binary FBX 7.3 now, and the same size as the OBJ and the GLB (they came in 100 times smaller).
* **OBJ: wrong UVs or missing faces** on every part that came after a part without a UV map.

## 1.1.0 - January 2027

* **Animations play**: a player under the 3D view (Play / Pause, clip, time, Loop) for the `.bdae` games. Opening an animation file finds the model it moves. `.glb` exports carry the animations. Tried on real Glitch files.
* **Asphalt 9 `.janim`**: unpacked, with the names of what they move. Their inside is not documented: they play only where the keys prove themselves. Tried on made-up files only.
* **Peugeot Inception, Bugatti Bolide**: a seat takes the UV map that fits its picture, and a decal without a picture takes the car's picture its UV map was cut for. Display > **Pictures** sets either by hand. Not tried on the game's files.
* **Asphalt 5 tracks** open and export as one model (`tracks/track_N.track`). Not tried on the game's files.
* **Asphalt 3D** (Nintendo 3DS): decrypted `.3ds` / `.cci` / `.cxi` / `.cia` / RomFS, CGFX models, CTPK and CGFX textures. Tried on homebrew `.cia` files, not on the game.
* Asphalt: Injection has its own icon and splash.
* `MAKE_SAMPLES.bat`: collects the few small files needed to mend the above into `GTool_samples.zip`.

## 1.0.0 - January 2027

None of this was tried on the games' own files: on made-up and deliberately damaged ones only.

* **Asphalt: Injection** (PS Vita) is in the game list. `.psarc` archives open also when they are packed inside the `.vpk`, and with LZMA blocks. A dump straight from the console is encrypted and stays closed: G Tool says so and does not decrypt it.
* **Check this game** (Help tab), `CHECK_ALL_GAMES.bat` and `gtool_cli audit`: goes through every car, track, picture and sound and writes `GTool_check.txt`: textures not found, missing / collapsed UV maps, wheels missing, in the car's middle, too high or sticking out, parts far away or drawn twice, faces inside out, track pieces on top of each other, sounds that are noise or silent. It measures, so a line can be a false alarm. It does not look at animations.
* **Start page**: in a smaller window it left out the last games (8 of 15 at 1092 x 670); every one is shown. The game picker breaks a long series into two lines.
* A damaged archive could make G Tool ask for up to 4 GB of memory.
* `gtool_cli` on Windows takes folder names with any letters (Wyścigi).

## 0.9.9.3 - December 2026

* **Sound names on the wrong sounds** (Asphalt 9's `.voxarch`, Street Storm's `.voxpack`): the names were handed out in the order they are stored; the archive has a table that says which is whose, now read. Sounds whose name cannot be told are `unnamed_N.mpc` instead of taking another's, and two of one name no longer overwrite each other. Tried on made-up archives, not on the games'.

## 0.9.9.2 - December 2026

Asphalt: Urban GT 2 (PSP). Written without the game at hand and tried on made-up files only:

* **Red windows, lamps and bonnets**: magenta that covers a small part of a car (it wears its own picture) is drawn as dark glass; magenta over most of the car is still its paint.
* **Grass and photos on cars**: a `DynamicTexture` layer on its own is always the game's stand-in, also where few cars share it: the car's own paint, or a plain paint colour, instead.
* **Tracks**: each object's place is looked for (beside its name in the model, then in its `H3DF` hierarchy) and used when it proves itself on nearly all objects. The line under the view says whether it was found.
* The game's hierarchies, texture lists and property trees are listed (`edit.mfd/data/`), to save as they are.

## 0.9.9 - December 2026

Whole tracks, to walk and fly through:

* **Asphalt 9: Legends**: every city opens as one model, `mde.pack/<city>/_WHOLE_TRACK_<name>.jtrack` (22 of them: Cairo, Los Angeles, San Diego Harbor, San Francisco ...): the roads, ground, buildings and fences that carry their own place, in plain colours by material. Trees, lamps and repeated houses, and which picture a material takes, are in the game's encrypted database and are left out.
* **Asphalt 8, Overdrive, Xtreme (Android and Netflix)**: the levels (`.bclara`, `.blibclara`) are read and put together with their pictures. The reverse, event and advert objects are separate entries in the list under the view.
* **GT Racing 2**: the tracks show their real pictures (they showed the light map), solid roads and walls, and the far-away copy of the track that covered the real one is a level of its own (LOD1_LOW).
* **In the viewer**: **G** stands you on the road (again: another spot), the right button looks round, with W A S D / E Q to fly (Shift: faster), **F** shows it all.

New game:

* **Ferrari GT: Evolution** (iPhone `.ipa`): the 32 cars, 9 tracks put together, 1340 track pieces, 1044 textures and the sounds.

Asphalt 9: Legends, latest update:

* The new cars have their names and textures: Aston Martin Valiant, Bertone Runabout, Ferrari Amalfi, Koenigsegg Sadair's Spear, Lamborghini Manifesto, Peugeot Inception, Porsche 963.
* 18 liveries went to the car they belong to: the King one is on the Mitsubishi Lancer Tekken Edition (its default), the Turtles ones on the Ford GT MK IV.
* A later update's cars that G Tool does not know are matched to their textures by themselves and listed as `New_Car_NN`.

Fixes:

* **Asphalt 7: broken cars and tracks.** Every part of a model after the first took its triangles from the wrong vertices (holes, black patches, missing windows): 9,962 parts. The cars' second body (FullRes) no longer lies over the first (it is LOD1_MID), the lamps' glow is light instead of a black card, and the tracks' roads show their own picture.
* **Sounds**: 486 of Legends' sounds and 281 of Asphalt 8's were garbage or not listed (the newer sound bank has longer records).
* A crash while checking or converting GT Racing: Motor Academy on several cores.
* **GLB export**: trees, fences and badges are cut out, and a solid picture whose alpha is a gloss mask is solid.
* `.bmp` pictures open. `BUILD.ps1` downloads its compiler from a link that works.

## 0.9.8.2 - December 2026

* **PS Vita / PSP `param.sfo`** shows as text: the game's title, title ID, content ID and version (it stays readable in an encrypted `.vpk`: Asphalt Injection's says `TITLE_ID = PCSB00040`, version 01.01). A `.vpk` is a plain zip (homebrew packers store its files), which G Tool already opens; the `.psarc` and `.gxt` readers of 0.9.8.1 cover what a decrypted game keeps inside.

## 0.9.8.1 - December 2026

Asphalt: Urban GT 2 (PSP):

* **In the Asphalt list**: the game's tile is now the first of the Asphalt games, not under Gameloft racing.
* **Real paint and rims**: the "camouflage" was the game's placeholder picture (a puppy photo) that it swaps for the paint chosen in the garage, and the wheels' was a turtle photo swapped for the rim. The game's car list gives each car's paints and rims: a car model that uses one of those pictures is that car's, and shows its first paint and its first rim, with its name (`car_3020_MonsterS4R`, `car_2725_CLSCoupe`, `car_2821_CHPCruiser` ...: 26 models). The others show a plain paint colour and one of the game's rims instead of the placeholders.
* **Materials**: each object's material list is read in the file's order (copies such as block_03 ... after block_02, or a bike's rear wheel, reuse the one before); a model with more lists than objects (the bikes) no longer loses them. No model is wholly plain now (24 were); 287 of 339 are fully textured.
* **Bikes**: the front and rear wheel, kept by the game at the origin, are put a wheel's radius in from the bike's ends, and the fork goes with the front wheel (its lowest point on the axle). Cars still get their wheel at the four arches.
* **Part names**: a name is letters, digits, `_ - .` and spaces only, so a stray byte run is no longer taken for one (a bike's fork was named `k\`).

PS Vita (Asphalt Injection and other Vita games):

* **`.vpk`** is opened as a package (a zip), and the **`.psarc`** archives in it (stored) or beside it are opened as folders: the manifest's names, each file unpacked block by block (zlib). **`.gxt`** pictures decode (BC1 - BC3, PVRTC, RGBA 8888, 16 / 256 colours; swizzled ones in Morton order: written from the published layout and tried on a test file, not yet on a game's).
* A `.vpk` dumped straight from the console still has its files under the Vita's PFS encryption: G Tool now says so when it opens (Asphalt Injection's `PCSB00040.vpk` is one). It does not decrypt them; a copy whose files are already decrypted opens.
## 0.9.8.0 - December 2026

New game:

* **Asphalt: Urban GT 2 (PSP)**: open the folder with the game's `.iso`. The UMD image is read in place (ISO 9660), and its one data file, `edit.mfd`, as a folder: 5,125 pictures (`.BTX`, 16 or 256 colours, PSP-swizzled), 339 graphic objects (cars, tracks, objects; triangle lists with UVs, normals or vertex colours: 229 fully textured, 86 partly, 24 plain), the videos and music as files.
  * The cars show their own picture - the police cars' livery, the flames, the stripes - where the game paints them over a placeholder (`DynamicTexture1`); the magenta the game colours is painted. Cars whose paint is chosen in the game show the game's default (a green camouflage). The one wheel the game keeps at the origin is put at the four arches (found from the body's underside), standing on the ground.
  * Each mesh block takes the material its object's list gives (the lists follow the objects' ids); copies of an object (Building_155 after Building_154 ...) share its. About 70% of the tracks' blocks are textured this way; the rest (repeated pieces whose shared list G Tool cannot tell) are drawn plain grey.
  * The cars are named by their id (`car_3213`): the game's car names are in its database, linked to the models in a way not read yet.
* **Asphalt Injection (PS Vita)**: not supported. The `.vpk`'s files (models, textures, even its PNGs) are still under the Vita's PFS encryption, which G Tool does not decrypt.

Fixes:

* **Asphalt 8 roads (Munich and others)**: a road blend lays its first slot's picture on the first UV set and its second slot's on the third; Munich's put an asphalt atlas in the first slot, which was drawn on the third set. Now each slot's picture goes on its own set, and the blend's pictures (their alpha is the blend's mask) are drawn solid instead of see-through.
* **Asphalt Xtreme tracks showing the lightmap**: Xtreme's lightmaps are named after the road (`phu_area_10_road_lm`, `alp_lm_area_01_road`), so the road rule took them for the road's picture. Lightmaps are left out of it: no track part shows one now (4,535 checked).
## 0.9.7.4 - November 2026

GT Racing: Motor Academy:

* **Wheels in their arches**: the wheels went to the tyre-trail points, which on many cars (66 of 110: the Z3, the Focus, the Megane ...) are 10 - 20 cm off the body's wheel arches, and further out than the body's sides. Each wheel now goes along the car to its arch (found from the body's underside, highest over a wheel's length) and in to the body's side there; its height still stands it on the ground. Every car was looked at from the side.
* **Parts under the car** (the Focus's and the DS's cockpit seats and trim, made in another frame; stop lights and the driver left at the origin for the game to place): under Helpers.
## 0.9.7.3 - November 2026

From the modders' feedback:

**Asphalt 8 roads** (Alps, Area 51 / sector 8, China, Dubai, Terra 9, French Guiana, Iceland, Nevada, San Diego, Tenerife, Transylvania, Orbital Loop ...): the lane picture is on the parts' third UV set, which G Tool did not read; it was drawn with the first, a top-down projection meant for the ground blended in. The road parts (a road, asphalt or lane picture in any of their slots) now show their lanes along the road. **Every Asphalt 8 / Xtreme part carries all its UV sets** in FBX (UVChannel_1 - 3) and glTF (TEXCOORD_0 - 2): the picture's set first, then the others in the game's order (the second is the lightmap's).

**Inverted faces**: a part whose node mirrors it (a negative scale: Area 51's pieces) had its triangles turned the wrong way (Asphalt 8, Overdrive, Xtreme).

**Asphalt 9 - a third UV set**: the cars' parts have three; G Tool read two. All three are exported (UVChannel_3, TEXCOORD_2). The **Tekken Lancer Evo** wears its own design (Lili, `part_3`) on the third set, as in the game.

**Asphalt 9 - the Fenyr's windshield** showed a parts sheet: its "glass" picture (and the Vision One-Eleven's, the LEGO M4's) is not glass. A glass picture that is mostly opaque gives way to plain tinted glass.

**Export > Highest LOD only** (and `--best-lod`): exports write the best detail level alone, without the lower LODs, the helpers and the damage shapes. Every game, every format.

**Asphalt Xtreme from Netflix** (`.xapk`): opens; the apks inside it are read where they are, nothing unpacked (10,406 assets). Its cars - and the Play Store version's - are painted where their mask's green says (Xtreme's masks are green where Asphalt 8's are red); tyres and plates named nowhere take the shared ones (`car_tires_df`, `grg_tires_monster_df` for the monsters, `license_plates_df`); a car with liveries only (the Gharial, whose own pictures are developer test files the game lacks) takes its first.

**GT Racing: Motor Academy Free+ (Android, 1.4.x)**: its downloaded packs (the `GTRacing` folder of `.ba0` - `.ba5` files) open: 125 cars named from their packs (`1_nissangtr2009`, `39_audiquattro2000` ...), the garage and steering wheels, 5,477 track meshes, 636 of 647 textures (the PVR in a header 4 bytes longer). The names' code is decoded further (f, k, q, z and the digits), which names the Hyundai edition's packs better too.

Not done: Asphalt 9's tracks put together and its garage's textures (both in the encrypted database); a few GT Racing Free+ tracks whose pieces are in packs that are not on the device.
## 0.9.7.2 - November 2026

**Find** (Home tab): a plain list of the things themselves, no folders. Cars and Tracks list the models, not their textures, lower levels, reflection / shadow / collision helpers and wheel parts; a car kept in several files (Asphalt 6) is listed once. Clicking the lit button again shows every asset. Cars are also found by their make (Asphalt 6 / 7: `AstonMartin_One77_2010`, Street Storm: only `X_body_0`); props, traffic lights and signs, `_deco` pieces and a track pack's (`mde.pack`) models are tracks; effects, logos and material files are neither. `gtool find <folder> car` shows the list.

Asphalt 8: Airborne:

* **Black and silver trims** (the 911 Targa's roof frame, the Jaguar F-Type SVR's grille and sills): they reuse the body's shading picture, which the game tints by material (`Plastik_black`, `Plastik_silver`, `palstic`, `chrome`); G Tool tints them too. A black part that names no picture (the Jaguar's `plastic_black`) stays black instead of taking the details sheet.
* **Decals** (the Taycan Turbo S's "Porsche Design 50"): the car's own `car_X_glow` picture, the glow pictures see-through where black (the game adds them).

Asphalt Xtreme:

* **Cars painted and textured like Asphalt 8's** (the same `_occ` / `_occ_mk` pictures), trims tinted. A mask named where the picture goes (`_occ_mk`, `_df_mk`, `car_tires_mk`: the VW Type 2 monster's pink body and tyres) takes the picture beside it. The Gharial names pictures the game does not ship (`test_car_vitalii...`): it stays plain.

Asphalt Street Storm:

* **Wheels doubled**: every wheel part was placed twice, the second turned and off the car (the `bone_wheel_XX_position_PIVOT` node); once now, and only the wheel file's first detail level.
* **The Carrera S's spoiler** was made about its own pivot and sat under the bumper: it goes to the body's `eleron` node, folded into the deck (the game raises it in code).
* **The GT3 RS's gold patches**: its black and chrome trims (`Nonrm_Black`, `Nonrm_Chrome`) take their own `NoNrm_Mask` in their colour, not the details' picture.

Asphalt 5 HD:

* **Bikes**: their wheels are modelled at the origin and go to the front and back trail points; the `Wheel_FR` group (the fork, the handlebars) stays where it is. The rear used to get two wheels and the front none.

Asphalt 6: Adrenaline:

* **Doubled, see-through cars**: the body's tilted copies (`HiRes_B`, `HiRes_F`, for the game's suspension) and the low wheels beside the high ones are no longer shown over the car (Display > Helpers / the LOD list show them); `Body_Refl`, the body itself, is solid (its picture's alpha is a reflection mask).
* **Bikes with seven riders**: the rider's poses (`Driver_Accel`, `_Jump`, `_Left`, `_Right`, `_Slow`, `_Stopped`, `_Willy`) are helpers; one rider rides.

Asphalt 7: Heat:

* **Wrong textures** (the buses, the traffic): a material's name won over another's id with the same text (`Body_Refl1`'s id is `Body_Refl`), so the body took the glow picture.
* Files with no meshes say what they are: 50 particle effects, 3 cameras, 74 shader effects, 19 animations (2 remain unknown).

`gtool check <folder> --list` names every file that does not load.
## 0.9.7.1 - November 2026

**Find** (Home tab, and the View menu): Cars, Tracks, Music, Sounds, Movies, Shaders - every asset of the game in that group, from any pack, a click away. The groups come from each file's kind, extension and the words in its path (car_, Cars/, mdc.pack, track, area_, the cities ...); the games that number their files (Asphalt 5, GT Racing: Motor Academy) group less.

**`gtool check <folder> [words]`**: every asset opened the way the viewer opens it - models loaded (and parts left without a texture counted), textures decoded, sounds and movies looked at - one line per result with an example. Every game was run through it; what it found is fixed below.

Asphalt 8: Airborne:

* **Cars without textures**: a part that names no texture (the Geely GC9's body, chrome, glows ...) or one the game does not ship (`License_Plates.PVRTC4.tga`, `.psd`, misspellings) takes the car's by the game's naming (`car_X_occ` for the body, `_df` for details, `_glows`, the shared tyres, plates, carbon). The cars with a bare part went from 199 to 84 (mostly a part or two of a `_low` model).
* **The Alfa Romeo 4C** and the others whose body is `_ooc` (a spelling of `_occ`) are painted.
* `car_renault_zoe_sport_low.pig` is a 142-byte file the game ships empty; G Tool says so.
* The models are smooth-shaded with the game's own normals; what looked flat was the missing textures and paint.

Asphalt 9: Legends:

* **Traffic_Ramp_Barrier** has a texture: the track texture its UV layout fits (scored against all 3,041 unnamed ones, then checked by eye; the game names it nowhere G Tool can read).
* **Roofs** (`roof`, `roof_bars`, `roof_black`) take the car's details sheet: the BMW i8 Roadster's soft top was grey.
* The sound player's clock keeps the length of a clip that has ended (it showed 0:00 / 0:00).

Asphalt 7: Heat:

* **The `.ipa` opens whole**: its numbered data files (1.5 GB, packed in the `.ipa`) are unpacked once into G Tool's cache folder (`%LOCALAPPDATA%\GTool\cache`) and read from there: 732 models, 2,850 textures, 466 sounds (only 151 pictures were listed before). The first opening takes about a minute; later ones a second.

Asphalt Overdrive:

* **38 models that did not open** (the traffic cones and barriers, the oil and trees trucks, the airplane, the mobile crane, billboards ...): skinned parts in the unpacked layout, their bone streams and bones read and the parts posed.
* Its 240 sounds (MS-ADPCM) play.

Sounds everywhere:

* **IMA-ADPCM WAVs are decoded** (Asphalt 5's 53, Asphalt 6's 307, the music included) and **MS-ADPCM WAVs are converted** wherever they are (Overdrive's were not): every WAV in the games tested is handed out as 16-bit PCM, which Windows plays.
* **Street Storm's `.voxpack`** (Android and Windows): its 377 sounds and music listed by name (Musepack `.mpc`, exported as they are).

GT Racing 2:

* **The minimaps** (`minimap_*.OGL88.tga`, 15): PVR's grey + alpha formats (OGL I_8, AI_88) are decoded.

General:

* **Long paths**: exporting deep in a game's folders past Windows' 260 characters failed (5 of GT Racing 2's minimaps, Asphalt 8's packs); files and folders now take the long-path form.
* A model with no geometry says what it is: a shader effect (GLSL / Cg programs), an animation (moving nodes, a camera path) or a particle effect.
## 0.9.7.0 - November 2026

**Asphalt 8: Airborne** (Android) is supported. Pick the game's data folder (`com.gameloft.android.ANMP.GloftA8HM`) or its `files/assetpacks`; only the game's packs are read, never the account, settings and web data beside them.

* The `.jpk` packs (zips) open in place: 23,196 assets.
* **Cars** (392 models, beside their `_low` levels and decal variants) and **track pieces and props** (Alps, Barcelona, Tokyo, Iceland, Venice ... in their places): `.pig` in Asphalt Xtreme's layout, the vertex blocks packed with zstd. 6,923 of the 6,925 models load (the other two are cameras). The cars carry their textures, the body in a paint colour where the game's `_occ_mk` mask marks paint (`--paint` changes it); decals, liveries and bare carbon stay as the game draws them.
* **Textures**: all 9,957 decode: PVR with ASTC, packed with zstd (one entry per level) or LZ4 (`jlz4`), and the shadow maps (raw RGB with a header of their own).
* **Sounds**: 582 WAVs, handed out as 16-bit PCM (the game's are MS-ADPCM), and the 54 `.vxvs` banks listed sound by sound (492). **Music**: `music.jpk` (a zip with Gameloft's own signatures) gives its 105 tracks, Musepack `.mpc`, exported as they are.
* Not read: the collision (`.coll`, `.shapedefx`), animations, particle systems, the track layouts (`.bclara`) and the encrypted shop data (`.xtea`).

General:

* MS-ADPCM WAVs are converted to PCM wherever they come from (zips included), so Windows plays them.
## 0.9.6.6 - November 2026

Asphalt Street Storm:

* **The Windows version** (the Microsoft Store package): pick the folder with its `.appx` and the game opens from it as it is, nothing unpacked to disk. Its packs (`data/Car_high.dat`, `Car_tex_high.dat`, `NewYork_high.dat`, `Paris_high_0.dat` ...) are zips inside the package, listed as folders. 52 cars in their four detail levels, New York and Paris, the traffic, every texture (DDS packed with LZ4 there; all 4,214 decode). Opening takes a few seconds: each pack is unpacked once to read its list.
* New York's buildings and props have their textures: they are in `NewYork_tex` beside the models, not in the (empty) `.texmap`.
* The ARM package beside the x86 one is the same data and is listed once. The `.eappx` update (1.3.15.70) is encrypted and is not read; the `.appx` (1.3.15.0) is.

General:

* Zip64 archives open (the `.appx` packages use it).
## 0.9.6.5 - November 2026

Asphalt 9: Legends:

* **Collision files open** (`mde.pack/collision/*.jcol`, all 1,845): the ground meshes, boxes, spheres and capsules the game collides with, as a model, in the viewer and in every export. Each part is coloured by its surface (asphalt, sidewalk, grass, dirt, walls ...); the invisible walls and the box round a prop's shapes are see-through. A track's collision is the whole road laid out in one piece.
* **Sounds open**: the sound banks (`so.pack/sounds/*.vxvs`) list their sounds, 464 of them, as `.wav` files that play in the viewer and export as ordinary 16-bit WAVs (the game keeps them as MS-ADPCM).
* **Music and the other sounds are listed by name**: the voxarch archives give 1,079 Musepack files (`m_bgm_..._outro.mpc`, `sfx_...mpc`), exported as they are; Windows cannot play Musepack, VLC and foobar2000 can.
* Animations (`.janim`) are listed and exported as they are; G Tool does not play them.
* `Porsche_Taycan_Special` has the Taycan Turbo S's pictures (it has none of its own).
* The licence plates are back as they were in 0.9.6.3.
## 0.9.6.4 - November 2026

Asphalt 9: Legends:

* **Liveries** (Display and Export tabs; `--livery N` on the command line): a menu of the ones the car in the view has, shown and exported with its far-model picture where that is known. The traffic, taxis and security cars have their other versions there too. Their owners are worked out (the far-model thumbnail, the UV layout, else the order of the files) and every one was looked at; those that were something else were dropped.
* The car hauler trailer has its texture.
* More track and prop materials have their texture: those where the pack's order and the UV layout agree.
## 0.9.6.3 - November 2026

Asphalt 9: Legends:

* **The cars' windows can be seen**: glass whose texture is fully clear (the game draws only its reflections) gets a light tint, in the viewer and in the exports (`..._glass (...)_tinted.png`). Glass that is already tinted, and the black surrounds, stay as they are. The clear covers of the lights stay clear: they are parts and a material of their own now (`glass_lens`).

## 0.9.6.2 - November 2026

Asphalt 9: Legends:

* **The 911 Targa's roof arms stood up** through the car: a car's skinned parts were shown as they were bound. They are posed by their bones now (the arms fold away, the Corvette American Patriot's soft top closes on the deck, small moves on four more cars). The track props stay as they were: their bones wait for an animation.
* **Taken back from 0.9.6.1**: the "body colour on the details". The mask it used marks the rims, not the painted parts; it hid badges and coloured pieces of the wheels on 43 cars. The badges are whole again.
* Names read off the badges: `Porsche_911_Targa_4S` (was Targa_GTS), `Porsche_911_Carrera_4_GTS` (was GTS).

## 0.9.6.1 - November 2026

Asphalt 9: Legends:

* **Wrong textures corrected.** Ferrari 488 GTB (a livery was on its details), F40, LaFerrari Aperta, SF90 Stradale, Enzo, 599XX Evo, Corvette Grand Sport (both), BXR Bailey Blade, Agera RS, Zonda HP Barchetta, Huayra R, Renault Trezor, Vision One-Eleven, Formula E Gen4 and the LEGO cars: materials that have a sheet of their own (`details_02`, `interior`, `details_stickers` ...) take that one. Every material of every car was scored against the sheets around its own, and all 387 vehicles looked at from the front and the back.
* **Body colour on the details**: the game's small mask says which part of a car's details takes the body colour (mirrors, trims, bumpers); those were white. They follow the paint colour. The rims, drawn white for the game to colour, are silver.
* **Tyre texture** (Display and Export tabs): 30 of the game's tyres - Bridgestone, Hankook, Michelin, Pirelli, Gripmotion, Legends, white walls and rings - on any car, in the viewer and in every export, with their normal map; *The car's own tyre* to undo. Command line: `--tyre NAME`.
* The status bar no longer keeps "Decoding 9 textures ..." after a model has opened.

## 0.9.6 - November 2026

Asphalt 9: Legends:

* **Every vehicle has a name** (387): the shells' names where the shape matches, the rest told by looking at the car, its badges and its place in the alphabetical order. A few are descriptive (`Pininfarina_Concept`, `Porsche_Mystery`, `Traffic_Van`); a second version of a car ends in `_2`.
* **Textures on the cars that had none**: the LEGO cars, the Bentley GT3, the AMG GT S, the 370Z Nismo, the Temerario, the Battista and Nevera versions and others; the traffic, the security cars and the tram. 384 of 387 have textures now.
* Carbon, grilles (with their holes) and more of the interior have pictures; bricks and panels painted black, white, red ... by name have their colour.
* The garage's body kits (`custom_3d_01` ...) lay over the car's own panels; they are levels of their own now (`LOD0_KIT_01`).
* The shared tyres, carbon weaves, grilles, traffic and security textures have names. Files whose names are not known are listed by their place in the pack - the game's own order - and what they are (`05912_texture (...)`, `00045_lightmap (...)`), so related ones stay together.

## 0.9.5 - November 2026

Asphalt 9: Legends:

* **Missing polygons fixed.** A zero at the start of a triangle strip is a vertex, not another strip's end; every part now has exactly the triangles its file says.
* **Smoother shading.** The game stores normals in two bytes (about half a degree off); they are refined with the model's own faces, within that half degree, so hard edges stay.
* **Textures on the cars** (339 of 387 vehicles): paint (shaded by the car's mask, in a colour of your choice), details - lights, badges, interior, rims, brakes - with their normal map, glass, tyres, the far model. They are found by the order of the files: the packs keep the game's own path order, and a car's UV layout picks its paint mask out of it.
* **Car names** for 164 cars, matched by their shape to the shells that carry the names; only sure matches are named. A car's textures are listed together under its name (`tex.pack/cars/Bugatti_Chiron/Bugatti_Chiron_details (...)`, the liveries too): 5071 textures.
* A hundred track and prop materials have their texture, where the UV layout leaves no doubt.
* The glow of hot brakes and the exhaust is under HELPERS.
* Encrypted files are no longer listed.

## 0.9.4 - November 2026

**Asphalt 9: Legends** (Steam, PC) joins:

* The game's `.pack` files open as folders and are read where they are (41 176 files, indexed in a few seconds). The files are named by a hash, so each is listed by what it is; a track piece or prop under the name its model carries (`osk_area_06_banner_28_c_deco (E937E1C43F90BDFA).jmodel`), gathered by the first word of it.
* **Models** (`.jmodel`, 11 537): the cars in `mdc.pack` with wheels, calipers, interior, glass and detachable parts placed, up to five LOD levels, empties; the tracks' pieces and props in `mde.pack`, skinned ones as they rest; two UV sets, vertex colours; FBX / OBJ / GLB.
* **Textures** (`.jtex`): BC1, BC3, BC5 (normal maps, Z worked out), BC6H (lightmaps and probes, brought to sRGB), BC7, RGB, RGBA; levels plain or zstd.
* A zstd decoder and BC5 / BC6H / BC7 decoders of its own (checked pixel for pixel against Direct3D).
* Paint colour works on the cars.
* `BUILD.ps1` compiles the zstd v0.6 decoder Asphalt Xtreme needs (0.9.3's did not build without CMake).

## 0.9.3 - November 2026

Asphalt Street Storm, with loose folders (`Car/high`, `Car/medium`, `Car/low`, `Car/vlow`) as well as the game's zip packs:

* **Texture quality**: two faults in the ETC2 decoder (the T mode's first colour and distance, the planar mode's blue) gave the blocky grey / pink noise on the cars' paint. Fixed for every game with ETC2 textures.
* **Textures found**: a model's textures are looked for in its own folder, its `.texmap`, and the car's other quality folders (a `vlow` or `low` folder with models only takes them from `medium` / `high`); game formats (`.tex`, `.ktx`) before a picture exported beside them. The name a material carries from 3ds Max (`Carpaint.tga`, `BMW_M4_GTS_CarPaint_Diff.tga`) is matched to the shipped one without the car in front and with another ending (`Porsche_918_Carpaint_Mk`); the picture of a part before its mask, never its normal map.
* **What a texture is** is told from its pixels when the name does not say (`X` beside `X_diff`, a plain `Chrome` that is a mask): a mask on the lights or the trim no longer shows as yellow-green. A mask is shown by the channel that carries the part's shapes, from half to full brightness, in the part's colour - never black.
* Lights (`Emissive`: headlight, lights), calipers, brake discs, tyres, the pilot and the common wheels (`CarsCommon`: `Caliper`, `BreakDisk`, `Common_Rim_02` ...) get their textures; a key matches a whole word first (`rim` is `Rim_M`, not `rimLogo_D`).
* **Reflection models** (`X_refl`) are stored mirrored under the ground; they are shown the right way up.
* The 720-byte `WheelMotionBlurMesh_L / _R` are empty in the game: G Tool says so instead of "not a model".
* A car has one paint colour in all its quality folders.

## 0.9.2 - November 2026

* **Start page rebuilt**: the games are tiles, two across, in their rows (Gameloft Racing, Asphalt), and shrink to fit the window, so every game shows - Asphalt Street Storm and Asphalt Xtreme no longer fall off the bottom. A click anywhere on a tile opens the game.
* Asphalt Xtreme's `_low` cars open: they hold the lower levels only (from LOD1, with a light or two at LOD0), and showed just those lights; the first level with most of the car is now LOD0.
* Asphalt Xtreme's `_rfx` models are the cars' reflection hulls - a rough shell with no texture of its own (the Mitsubishi's names `car_Rally_Mitsubishi_R5_rfx.tga`, not in the files sent) - and show grey, as they are.

## 0.9.1 - November 2026

* **Asphalt Xtreme** (Android): a new game in the picker. Its cars (`.pig`) open whole - body, wheels, tyres, calipers, lights, glass, the detachable doors, hood, bumpers and wing, with their LODs, the `_low` and `_rfx` versions - and the skinned parts (the 911's mud flaps) are put on their bones. The textures (`.tga`): PVR with ASTC blocks, each level packed with zstd's old v0.6 format, decoded with zstd's own v0.6 decoder (BSD, in `src/third_party/zstd`). A car with liveries only (`_livery01_occ`) wears its first on the body; textures named after the car's other class are found under its own.
* PVR v3 files with ASTC blocks (4 x 4 to 12 x 12) are read in every game.
* `gtool_cli` on a loose file indexes the file's own folder (not the one above it, which could be anything - a download folder took minutes).

## 0.9.0 - October 2026

* **Viewer tools** (Display tab): *Wireframe* (W) cycles the wireframe over the model, the wireframe alone, and off - kept from model to model; *Parts* (P, or a right click in the 3D view) lists the parts with a tick each to show or hide them, *Show all*, *Hide all*, *Swap*, and Ctrl + click shows one part alone. *Reset view* keeps the parts and the wireframe.
* **Texture view**: the mouse wheel zooms at the pointer (to 6400 %), a drag slides the picture, *Fit* (F) and *Actual size* (1); *Channel* (C) shows red, green, blue or alpha alone as grey, or the colour without alpha - for the games' channel-packed masks and normal maps. The corner label gives the zoom and channel.
* **Paint colour** (Display and Export tabs): a colour picker for the cars' body paint (Asphalt 5's paint key, Street Storm's paint mask), used in the viewer and in every export until *Game paint* puts the games' own colours back. Command line: `--paint RRGGBB`.
* **Batch export**: models as FBX, glTF (.glb, textures inside) or OBJ (Export tab, *Models as*); the files are exported by one worker per core; *Stop* (or Esc) ends a running export, keeping what is written.
* **Normal maps** go with the models: Street Storm's `_NRM` textures are given to their materials, written into the .glb as the material's normal texture and beside FBX / OBJ exports as PNG, linked as the FBX material's NormalMap.
* `gtool convert` runs one worker per core (`--jobs N` to choose); `gtool render` takes `--wire`, `--wire-only` and `--hide part,part`.
* Fixes: a track's sun (Asphalt 7's London, two million units out) and lens flares are HELPERS; the framing of a model leaves out a part far from all the others, so a whole track fills the view instead of a dot.

## 0.8.0 - October 2026

* **Asphalt 6: Adrenaline** and **Asphalt 7: Heat** profiles, with the games' icons and art, in the ASPHALT row (now Asphalt 4, 5, 6, 7, Overdrive, Street Storm).
* The games' numbered files: the first four bytes raised by 1, 2, 3, 4 (zips, PNG, XML, shaders, BRES) or every zip signature by one (the sound packs `file00a.bin`) - read back as what they are. A `.bdae` zip is listed under its 3ds Max scene's name; a texture pack is a folder.
* **The 32-bit BRES** of Asphalt 6 and 7: 4-byte pointers, arrays as count + pointer, two root layouts; geometries (vertex layouts by stride / offset / type / components, u16 indices), materials and their samplers' textures, the node tree with translation / rotation / scale, Asphalt 6's morph controllers. Asphalt 6 cars: FullRes LOD0, LowRes LOD1_LOW, BoxRes LOD3_BOX; the rank card, glows and lit lights under HELPERS.
* A `.bdae` zip with several builds inside opens its little-endian, not quantized one.
* **Street Storm cars**: wheel, tyre, disc and caliper files found whatever they are called (`_rim_0`, `_rim_B_0`, `_Tire_0`, `_Caliper_F_0`, `_Disk_B_0`), so no car is left without wheels; the spoiler file at the body; a body found by its wheel nodes, not its name (`AlfaRomeo_4C_0.bdae`).
* **Street Storm textures**: badges and logos, lights (`_Lights_DIFF`, `_Emissive_D`), interiors, grilles and rims matched to their parts; a part with only a channel mask (`_Mask`) shown by the mask's shading in the part's colour, the rest in a colour by what they are (chrome, black, red, white ...). The body's paint mask read by its green channel: the pink speckles of its red and blue (ETC2 block noise) are gone.

## 0.7.0 - October 2026

* **Asphalt Street Storm** (Android) profile, with the game's icon and art, at the end of the ASPHALT row. Its downloaded `.zip` packs are read in place.
* Street Storm's `.bdae`: Overdrive City's records with the root 8 bytes shorter, Z-up (turned to the tool's Y-up), vertex and index buffers packed one by one inside the file ("padA 4zL" + sizes + an LZ4 block), some whole files in "#LZ4" + size + an LZ4 block.
* **Street Storm cars put together**: the body with its rims, tyres, brake discs and calipers at the `bone_wheel_XX_position` nodes (corner, axle or all-wheel files, the common tyre when the car has none), the textures from the car's `.texmap` given to the materials by name (normal maps and channel masks left out), the body painted: its grey paint mask times a colour.
* `#LZ4`-packed `.json` and `.csv` files show as text.
* **Asphalt 5 wheels and parts**: each wheel's centre goes to its tyre-trail point (some cars keep their rear wheels already out to the side, which put them a whole track width off). Cars whose body sits in another frame than their empties (7, 11, 14, 18, 24, 31: the body a long way off the wheels' middle; 3, 22 and others: the body under the ground) have their empties, wheels and effect cards brought to the body's frame; a seat or cockpit that does not fit such a body goes to HELPERS. Bikes keep their front wheel at the front trail point and get their rear wheel (stored at the origin) at the back one. The wheel blur cards and parts far from the body are HELPERS.
* **Asphalt 5 paint**: the cars' magenta paint key becomes a paint colour (one per car), their cyan window key dark glass - in the viewer and in the exported textures (`..._painted.png`).

## 0.6.0 - October 2026

* **Asphalt 5 HD** (iPad) profile, with the game's icon and art, in the ASPHALT row between Asphalt 4 HD and Asphalt Overdrive. Read straight from the `.ipa` (or the unpacked `Asphalt5iPad.app`).
* **Asphalt 5's `.bar`**: `package_general.bar` is a table of 16 sections (u16 count, u32 offsets), most of them id packs as in GT Racing (u16 count; u32 offset + u16 id). Listed as folders named by what they hold: `1_sounds` (207 WAVE files, IMA ADPCM, the music too), `5_objects` (2858 track meshes in `1000` ... `7000`, 122 models in `models`: the 44 cars as `N_body.model`, traffic, scenery, props), `8_textures` (1338), the data sections as `.bin`.
* Asphalt 5 textures (u16 width, height, format; PVR v2 PVRTC or RGBA8) and models: the GT Racing 0x65 layout with flagged multi-texture materials, the 0x61 meshes with a longer header. A car's parts sorted by role: LOD0 the car, LOD1 the far model, DAMAGE the dented panels, HELPERS the lit, glow, cone and reflection shells.
* **Movie and sound player** in the viewer pane: `.mov`, `.m4v`, `.mp4`, `.wav`, `.mp3` and others play through Windows' Media Foundation, with Play / Pause, Stop, a seek bar, the time and Loop; *Open in player* when Windows cannot play a file itself. A new *Movies & sounds* filter (ribbon and View menu); `media` is a kind of its own on the command line.
* **Asphalt Overdrive**: the new loading art.
* **GT Racing 2 UV fix**: the PVR textures were turned upside down twice (once by the container's own flag, once more on top), so the tyres, rims and every PVR-textured part had their textures mirrored top to bottom. Now only the container's flag applies.

## 0.5.0 - October 2026

* **GT Racing 2 cars**. Its `.gla` packs turned out to be zips in disguise: each local header starts "SB" instead of "PK\3\4" and is XORed with the pack's own file name. Read in place, inside the `.obb` or loose: `car_meshes.gla` (412 `.bdae`), `car_tex.gla` (751), `car_interior_tex.gla` (170), `car_shadow_tex.gla` (80).
* GT Racing 2's `.bdae` is an older Glitch layout: textures 24 bytes, materials 0x40, the root record arrays earlier, 12 more bytes in each sub-mesh, children and instances 4 bytes earlier in a node, samplers by texture index. Read beside Overdrive City's; all 412 models load, with their textures. `_fullres` files keep FullRes, MidRes, LowRes and BoxRes as LOD0 - LOD3.
* A texture a model names is found under the other names the packs use (`x.tga` -> `x.NOPVR.tga`, `x.PVRTC4.tga` ...). SPLIT textures with `rgb.pvr` / `alpha.pvr` pairs.
* **Asphalt Overdrive** (Android) profile, with the game's own loading art. `.dcmp` archives (zips with a few bytes in front), LZ4-packed files ("\0w") and LZMA-packed ones ("\0u", a new LZMA decoder), PVR v3 and Targa textures (all 1489), `.pig` models: the node tree, three LOD levels, quantised positions, every vertex layout the game uses (532 of the 571 models; the skinned breakable props are skipped).
* PVR v3 pictures are no longer turned upside down (only the old v2 "PVR!" ones are stored bottom row first).
* `x.tga__alpha` exports as `x_alpha.png` instead of overwriting `x.png`.

## 0.4.1 - October 2026

* **Interface redone, G Tool's own**: the side pane, banner and cards of 0.4.0 are gone. Instead, **game tabs** along the top: every game opens in a tab of its own (Asphalt in one, GT Racing in the next), each keeping its own tree, search, filter, sort and selection; `+` or Ctrl+T for a new tab, the cross, a middle click or Ctrl+W to close one, Ctrl+Tab / Ctrl+Shift+Tab to move between them. Under the tabs the ribbon (a taller body, so the two-line labels fit) with a new Tabs group; the theme and About buttons at the right of the tab strip. Graphite and amber instead of blue.
* **Start page** for a new tab: the games with their icon, engine and what is read, and the **folders opened before** (the last eight, remembered between runs) to open again with one click; the keys.
* **Original files**: save any file, a folder, or the rows picked exactly as they are in the game - out of the `.obb` / `.ipa` / `.bar` / `.ba` / `.gla` packs, unconverted. Right-click → *Save the original file*, Ctrl+Shift+E, Export → *Original files*, File → *Save every original file shown*. Command line: `gtool_cli extract <gameFolder> <outFolder> [words]`.
* Scripted runs: `GTOOL_OPEN` takes several games (`id|folder;id|folder`), one tab each.

## 0.4.0 - October 2026

* **New interface**, after ForzaTechStudio and 3DSimED: a Windows 11 navigation pane (Home, Asset browser, Textures, 3D models, Data files; Open game, Export selected, Batch export; Settings, About and the version at the foot; the loaded game as a badge; the hamburger folds it to icons), a **Home** page (banner with the loaded game's art, cards for what the tool does, a tile per game that opens it), and over the browser an Office-style **ribbon**: a File tab, then Home (open game / folder, show all / textures / models / data, export, show in Explorer), Export (selected, everything shown, all textures, all models), View (reset view, dark / light, side pane), Display (textures, vertex colours, helpers), Help (viewer controls, about). A status strip with the mouse hints; a flat tree header and a rounded search box. Painted through one back buffer, so nothing flickers. Icons: Fluent System Icons (MIT).
* The tool starts on Home rather than the picker.
* **GT Racing 2** (Android) profile, with its icon and art. Gameloft's CustomPak `.obb` (main and patch) and the `.gla` packs inside it listed as folders and read in place. `#LZ4` textures (an LZ4 block around a KTX). `.lvc` files listed as data.
* **GT Racing: Motor Academy tracks** put together: the `RDVER` layouts in each track's `.ba2` (eight per track) become `layout_N.track` models with every piece placed and turned where the game puts it, merged by texture. Monte Carlo, the snow rally, the US road course (`usalt`), the test ring, the drag strip (the test oval's pieces are not in this edition's `.obb`). The sector boxes are HELPERS.
* Scripted runs: `GTOOL_OPEN=<profile>|<folder>`, `GTOOL_SELECT=<part of a path>`, `GTOOL_THEME=dark|light`, `GTOOL_SOFTWARE=1` (software viewer).

## 0.3.0 - October 2026

* **GT Racing: Motor Academy** (Hyundai edition, Android) profile, with the game's icon and loading art, next to Overdrive City in the picker.
* GT Racing's `.obb` pack (not a zip) read where it is, its scrambled file names read back, the numbered `.ba` packs inside it opened as folders.
* GT Racing textures (`.tex`): zlib around ETC1 / RGBA4444 PVR, or plain RGBA; stored bottom row first, shown the right way up.
* GT Racing models (`.model`): the cars with all their parts sorted into LOD0 (showroom), LOD1_RACE, LOD2 and HELPERS, the wheels placed at the tyre-trail points, the empties; the steering wheels, the menu track, the sky box, the garage. Track pieces (`.mesh`): all 5642.
* Asphalt 4: the police Gallardo, the police bike and the other cars whose `.cfg` names no rims (or rims that are not there) get their own wheel pictures (`w_gal`, `w_POM`, `w_ng4_...`, `FerrariEnzo_wheel..` for the Enzo) instead of the body's.
* Files inside archives in another file (an `.ipa`, an `.obb`) are read faster: the last few archives are kept unpacked while their files are read.

## 0.2.0 - October 2026

* **Asphalt 4 HD** (iPhone / iPod touch) profile, with the game's own icon and loading art, in a new ASPHALT row of the picker.
* Archives as folders: the iOS `.ipa`, and Asphalt 4's `.bar` archives (zlib entries) inside it or unpacked from it. Nothing is unpacked to disk; an archive in the `.ipa` is inflated once while its files are read.
* `.rle` textures: 16-colour packed and run-length, 64-colour run-length, 256-colour, with the transparent colour key and 8-bit alpha planes; PVRTC; RGB24. `.p` palettes for the scenery's colour variants.
* Cars and bikes (`.obj`): half-stored cars mirrored, body / wheel / underside / interior pictures from the car's `.cfg` (the nearest rim set when the named one is missing), light points as empties, `Car_l.obj` as LOD1_LOW.
* Riders' poses, traffic cars, the garage and menu objects (`.vobj`, both layouts).
* Track scenery (`.bg`): every object placed, the textures from the track's `.cfg` list.
* Command line: an asset inside an archive is named by a path through it (`ASPHALT4.app/carsb.bar/Cars/BMWM6.obj`); `list` and `convert` read inside the archives.
* Tested on all 141 models and 1901 textures of Asphalt 4 HD 1.3.8: all read and export.

## 0.1.1 - October 2026

* Viewer and exports: the clear lenses over the head and tail lights are see-through. The glass
  mask's blue marks them; they were drawn as black rubber seals, hiding the red tail lights
  (Ford Focus RS and others).
* Version numbering follows Monkey Tool's: 0.1.0 was the first release.

## 0.1.0 - October 2026

First version. The window, picker, loading screen, tree, search, viewer and exporters are Monkey Tool's; import and editing are left out on purpose.

* **Overdrive City** profile, with the game's own icon and loading art.
* `.bdae` models (Glitch engine BRES inside GCBF inside ZIP): every part placed by the node tree, normals, UV sets, vertex colours, materials and their textures; helper nodes as empties; collision hull and shadow card as HELPERS.
* `.tx` material files applied: albedo / glass / tiling textures, the car paint colour.
* A car opens with its `_LOD3_RACING` and `_LOD2_TYCOON` files as extra LOD levels.
* Textures: GCBF (LZ4), KTX (ETC1, ETC2, EAC, DXT, PVRTC, ASTC, raw), SPLIT alpha pairs, Targa.
* Export: FBX, OBJ (+ .mtl), GLB; PNG, JPG, BMP, TGA, DDS. Batch export of folders and selections.
* Command line: `list`, `convert`, `one`, `render`, `info`.
* Tested on all 254 models and 359 textures of Overdrive City: all read and export.
