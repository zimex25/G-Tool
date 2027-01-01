// gt_profiles.cpp - the games G Tool knows
//
// The picker shows one tile per profile. A new Gameloft racing game is a new
// entry here plus whatever readers its formats need; the rest of the tool -
// the tree, the viewer, the exports - is shared.
#include "gt.h"
#include "resource.h"
#include <cstring>

namespace gt {

const std::vector<GameProfile>& gameProfiles() {
    static const std::vector<GameProfile> list = [] {
        std::vector<GameProfile> v;
        GameProfile odc;
        odc.id = "overdrive_city";
        odc.name = "Overdrive City";
        odc.publisher = "Gameloft";
        odc.engine = "Glitch (BDAE)";
        odc.folderHint = "Overdrive City's car folder (overdrive_cars, or the game's .obb)";
        odc.note = "Cars (.bdae) with their LOD levels, and every texture (.tga): GCBF, KTX "
                   "ETC1 / ETC2 / RGBA, SPLIT alpha, Targa.";
        odc.supported = true;
        odc.iconResource = IDR_ICON_ODC;
        odc.splashResource = IDR_SPLASH_ODC;
        odc.pickerRow = 0;
        odc.pickerColumn = 0;
        odc.rowLabel = "GAMELOFT RACING";
        // the folder the user picks may be above the cars
        odc.folderSteps = { "\\overdrive_cars", "\\files\\overdrive_cars", "\\assets\\overdrive_cars" };
        v.push_back(odc);

        GameProfile gtr;
        gtr.id = "gt_racing";
        gtr.name = "GT Racing: Motor Academy";
        gtr.publisher = "Gameloft";
        gtr.engine = "Gameloft .obb packs (.ba)";
        gtr.folderHint = "the folder with GT Racing's .obb (main.100.com.gameloft.android.ANMP.GloftGTHY.obb), or its downloaded GTRacing folder (.ba0 - .ba5 files)";
        gtr.note = "The cars (Hyundai Genesis Coupe and the concept car), the steering wheels, the menu "
                   "track, the tracks put together from their layouts (.track), every piece of them (.mesh) "
                   "and every texture (.tex: ETC1, RGBA4444, RGBA).";
        gtr.supported = true;
        gtr.iconResource = IDR_ICON_GTR;
        gtr.splashResource = IDR_SPLASH_GTR;
        gtr.pickerRow = 0;
        gtr.pickerColumn = 1;
        gtr.rowLabel = "GAMELOFT RACING";
        gtr.folderSteps = { "\\Android\\obb\\com.gameloft.android.ANMP.GloftGTHY",
                            "\\obb\\com.gameloft.android.ANMP.GloftGTHY",
                            "\\com.gameloft.android.ANMP.GloftGTHY" };
        v.push_back(gtr);

        GameProfile gt2;
        gt2.id = "gt_racing2";
        gt2.name = "GT Racing 2";
        gt2.publisher = "Gameloft";
        gt2.engine = "Glitch (BDAE) in CustomPak / .gla packs";
        gt2.folderHint = "the folder with GT Racing 2's .obb files (com.gameloft.android.ANMP.GloftRAHM)";
        gt2.note = "All the cars (.bdae: hires, fullres with its detail levels, cockpit, shadow) and their "
                   "textures (PVR, Targa, PNG), read inside the .obb and its .gla packs, plain or disguised; "
                   "the level, event and language data.";
        gt2.supported = true;
        gt2.iconResource = IDR_ICON_GTR2;
        gt2.splashResource = IDR_SPLASH_GTR2;
        gt2.pickerRow = 0;
        gt2.pickerColumn = 2;
        gt2.rowLabel = "GAMELOFT RACING";
        gt2.folderSteps = { "\\Android\\obb\\com.gameloft.android.ANMP.GloftRAHM",
                            "\\obb\\com.gameloft.android.ANMP.GloftRAHM",
                            "\\com.gameloft.android.ANMP.GloftRAHM" };
        v.push_back(gt2);

        GameProfile fgt;
        fgt.id = "ferrari_gt";
        fgt.name = "Ferrari GT: Evolution";
        fgt.publisher = "Gameloft";
        fgt.engine = "Gameloft .bar (id packs)";
        fgt.folderHint = "the folder with the game's .ipa, or the Ferrari.app folder unpacked from it";
        fgt.note = "The 32 Ferraris, the tracks put together from their scenes (.track), every piece of them "
                   "(.mesh), every texture (.tex) and the sounds, read inside the .ipa and its .bar packs.";
        fgt.supported = true;
        fgt.iconResource = IDR_ICON_FGT;
        fgt.splashResource = IDR_SPLASH_FGT;
        fgt.pickerRow = 0;
        fgt.pickerColumn = 3;
        fgt.rowLabel = "GAMELOFT RACING";
        fgt.folderSteps = { "\\Payload\\Ferrari.app", "\\Ferrari.app" };
        v.push_back(fgt);

        GameProfile aod;
        aod.id = "asphalt_overdrive";
        aod.name = "Asphalt Overdrive";
        aod.publisher = "Gameloft";
        aod.engine = "Gameloft .dcmp (zip) + .pig";
        aod.folderHint = "Asphalt Overdrive's data folder (com.gameloft.android.ANMP.GloftAEHM, with files/data inside)";
        aod.note = "The cars (each in its dlcs/*.dcmp), traffic and police, the track chunks, props and sky "
                   "(.pig, LZ4), and every texture (.tga: PVR, Targa, LZ4 / LZMA) in models.dcmp, "
                   "textures.dcmp and the menus.";
        aod.supported = true;
        aod.iconResource = IDR_ICON_AOD;
        aod.splashResource = IDR_SPLASH_AOD;
        aod.pickerRow = 1;
        aod.pickerColumn = 7;
        aod.rowLabel = "ASPHALT";
        aod.folderSteps = { "\\Android\\data\\com.gameloft.android.ANMP.GloftAEHM\\files",
                            "\\com.gameloft.android.ANMP.GloftAEHM\\files", "\\files" };
        v.push_back(aod);

        GameProfile a4;
        a4.id = "asphalt4_hd";
        a4.name = "Asphalt 4 HD";
        a4.publisher = "Gameloft";
        a4.engine = "Lib3D (.bar)";
        a4.folderHint = "the folder with the game's .ipa, or the ASPHALT4.app folder unpacked from it";
        a4.note = "Cars, bikes and riders, traffic, garage and menu objects (.obj / .vobj), the "
                  "tracks' scenery (.bg), and every texture (.rle: palette, run-length, PVRTC), "
                  "read inside the .ipa and its .bar archives.";
        a4.supported = true;
        a4.iconResource = IDR_ICON_A4HD;
        a4.splashResource = IDR_SPLASH_A4HD;
        a4.pickerRow = 1;
        a4.pickerColumn = 2;
        a4.rowLabel = "ASPHALT";
        // the folder picked may be the unpacked .ipa
        a4.folderSteps = { "\\Payload\\ASPHALT4.app", "\\ASPHALT4.app" };
        v.push_back(a4);

        GameProfile a5;
        a5.id = "asphalt5_hd";
        a5.name = "Asphalt 5 HD";
        a5.publisher = "Gameloft";
        a5.engine = "Gameloft .bar (id packs)";
        a5.folderHint = "the folder with the game's .ipa, or the Asphalt5iPad.app folder unpacked from it";
        a5.note = "Everything in package_general.bar: the 44 cars, traffic and scenery models, the "
                  "track meshes, every texture (PVRTC / RGBA) and the game's sounds (.wav), read "
                  "straight from the .ipa; the trailer and menu movies (.mov / .m4v) play in G Tool.";
        a5.supported = true;
        a5.iconResource = IDR_ICON_A5HD;
        a5.splashResource = IDR_SPLASH_A5HD;
        a5.pickerRow = 1;
        a5.pickerColumn = 3;
        a5.rowLabel = "ASPHALT";
        a5.folderSteps = { "\\Payload\\Asphalt5iPad.app", "\\Asphalt5iPad.app" };
        v.push_back(a5);

        GameProfile a6;
        a6.id = "asphalt6_hd";
        a6.name = "Asphalt 6: Adrenaline";
        a6.publisher = "Gameloft";
        a6.engine = "Glitch (32-bit BRES) in renamed zips";
        a6.folderHint = "the game's data folder (com.gameloft.android.ANMP.GloftA6HP): the numbered file0000xx.dat files";
        a6.note = "The game's numbered files (file000004.dat ...) read as what they are - the cars (.bdae in a "
                  "zip, the older 32-bit BRES: body, LOD levels, wheels, lights), named after their scene; the "
                  "track textures (PVRTC .tga) and the sounds (.wav).";
        a6.supported = true;
        a6.iconResource = IDR_ICON_A6HD;
        a6.splashResource = IDR_SPLASH_A6HD;
        a6.pickerRow = 1;
        a6.pickerColumn = 4;
        a6.rowLabel = "ASPHALT";
        a6.folderSteps = { "\\files", "\\data" };
        v.push_back(a6);

        GameProfile a7;
        a7.id = "asphalt7_heat";
        a7.name = "Asphalt 7: Heat";
        a7.publisher = "Gameloft";
        a7.engine = "Glitch (32-bit BRES) in renamed zips";
        a7.folderHint = "the game's folder: the .app (Asphalt7, file000xxx.dat) or the Android data folder";
        a7.note = "The numbered files read as what they are: the tracks (London, Miami, Havana ... the older "
                  "32-bit BRES, every piece placed by its node tree), the props and pick-ups, the 870 car "
                  "textures (Targa), the menus' pictures, the shaders; the movies.";
        a7.supported = true;
        a7.iconResource = IDR_ICON_A7;
        a7.splashResource = IDR_SPLASH_A7;
        a7.pickerRow = 1;
        a7.pickerColumn = 5;
        a7.rowLabel = "ASPHALT";
        a7.folderSteps = { "\\Payload\\Asphalt7.app", "\\Asphalt7.app", "\\files" };
        v.push_back(a7);

        GameProfile a8;
        a8.id = "asphalt8_airborne";
        a8.name = "Asphalt 8: Airborne";
        a8.publisher = "Gameloft";
        a8.engine = "Gameloft .pig + PVR (ASTC, zstd / LZ4) in .jpk packs";
        a8.folderHint = "the game's data folder (com.gameloft.android.ANMP.GloftA8HM, with files/assetpacks inside), "
                        "or its assetpacks folder";
        a8.note = "The cars (.pig: Asphalt Xtreme's layout, the streams packed with zstd) with their wheels, lights, "
                  "glass and detachable parts, painted; the tracks' pieces and props in their places; every texture "
                  "(.tga: PVR with ASTC, packed with zstd or LZ4; the shadow maps); the sounds (as WAV) and the "
                  "music (Musepack), read inside the game's .jpk packs.";
        a8.supported = true;
        a8.iconResource = IDR_ICON_A8;
        a8.splashResource = IDR_SPLASH_A8;
        a8.pickerRow = 1;
        a8.pickerColumn = 6;
        a8.rowLabel = "ASPHALT";
        // only the game's packs: the app folder beside them holds the
        // player's account, settings and web data
        a8.folderSteps = { "\\files\\assetpacks", "\\Android\\data\\com.gameloft.android.ANMP.GloftA8HM\\files\\assetpacks",
                           "\\com.gameloft.android.ANMP.GloftA8HM\\files\\assetpacks", "\\assetpacks" };
        v.push_back(a8);

        GameProfile ass;
        ass.id = "asphalt_street_storm";
        ass.name = "Asphalt Street Storm";
        ass.publisher = "Gameloft";
        ass.engine = "Glitch (BDAE) + .zip packs";
        ass.folderHint = "the folder with the game's downloaded .zip packs (CarsCommon_high.zip, NewYork_high.zip ...), "
                         "or the Windows version's folder (the .appx package)";
        ass.note = "The cars put together - body, rims, tyres, brake discs and calipers at the wheel nodes, "
                   "painted - in their four detail levels, the traffic, New York's buildings and props, and "
                   "every texture (#LZ4 / KTX ETC2, or DDS on Windows), read inside the game's .zip packs. "
                   "The Windows version: read inside its .appx (New York and Paris, 52 cars); its encrypted "
                   ".eappx update cannot be read.";
        ass.supported = true;
        ass.iconResource = IDR_ICON_ASS;
        ass.splashResource = IDR_SPLASH_ASS;
        ass.pickerRow = 1;
        ass.pickerColumn = 8;
        ass.rowLabel = "ASPHALT";
        ass.folderSteps = { "\\files", "\\dlc" };
        v.push_back(ass);

        GameProfile ax;
        ax.id = "asphalt_xtreme";
        ax.name = "Asphalt Xtreme";
        ax.publisher = "Gameloft";
        ax.engine = "Gameloft .pig + PVR (ASTC, zstd)";
        ax.folderHint = "Asphalt Xtreme's data folder (com.gameloft.android.ANMP.GloftAXHM, with files/data inside), "
                        "or a folder of its .pig and .tga files";
        ax.note = "The cars (.pig: Asphalt Overdrive's layout, the vertices and indices packed with LZ4) "
                  "with their wheels, lights, glass and detachable parts, and every texture (.tga: PVR "
                  "with ASTC blocks, each level packed with zstd), liveries and masks included.";
        ax.supported = true;
        ax.iconResource = IDR_ICON_AX;
        ax.splashResource = IDR_SPLASH_AX;
        ax.pickerRow = 1;
        ax.pickerColumn = 9;
        ax.rowLabel = "ASPHALT";
        ax.folderSteps = { "\\Android\\data\\com.gameloft.android.ANMP.GloftAXHM\\files",
                           "\\com.gameloft.android.ANMP.GloftAXHM\\files", "\\files" };
        v.push_back(ax);

        GameProfile a9;
        a9.id = "asphalt9_legends";
        a9.name = "Asphalt 9: Legends";
        a9.publisher = "Gameloft";
        a9.engine = "Jet (.pack: jmodel, jtex)";
        a9.folderHint = "the game's folder (steamapps/common/Asphalt 9 Legends, with mdc.pack and tex.pack in it)";
        a9.note = "The cars with their textures (mdc.pack), the tracks' pieces and props (mde.pack) - .jmodel, with their LOD levels - "
                  "and every texture (.jtex: BC1 - BC7, zstd): tex, lightmaps, probes and the menus, read inside "
                  "the game's .pack files. Encrypted files are left out.";
        a9.supported = true;
        a9.iconResource = IDR_ICON_A9;
        a9.splashResource = IDR_SPLASH_A9;
        a9.pickerRow = 1;
        a9.pickerColumn = 10;
        a9.rowLabel = "ASPHALT";
        a9.folderSteps = { "\\steamapps\\common\\Asphalt 9 Legends", "\\common\\Asphalt 9 Legends", "\\Asphalt 9 Legends" };
        v.push_back(a9);

        GameProfile ug;
        ug.id = "asphalt_urban_gt2";
        ug.name = "Asphalt: Urban GT 2";
        ug.publisher = "Gameloft";
        ug.engine = "PSP UMD (.iso): edit.mfd";
        ug.folderHint = "the folder with the game's PSP image (.iso)";
        ug.note = "The PSP version: the cars (with their liveries, the wheel set at the four arches), the "
                  "tracks' graphic objects and the other models, and every picture (.BTX: 16 / 256 colours, "
                  "swizzled), read inside the .iso's edit.mfd; the videos (.pmf) and music (.at3) as files.";
        ug.supported = true;
        ug.iconResource = IDR_ICON_UGT2;
        ug.splashResource = IDR_SPLASH_UGT2;
        ug.pickerRow = 1;
        ug.pickerColumn = 1;
        ug.rowLabel = "ASPHALT";
        ug.folderSteps = {};
        v.push_back(ug);

        GameProfile ug1;
        ug1.id = "asphalt_urban_gt";
        ug1.name = "Asphalt: Urban GT";
        ug1.publisher = "Gameloft";
        ug1.engine = "Nintendo DS (.nds), phones (.jar)";
        ug1.folderHint = "the folder with the game's Nintendo DS image (.nds) or its phone version (.jar)";
        ug1.note = "The first Asphalt. Its files are listed and saved as they are, the packed ones (LZ10 / LZ11) unpacked; "
                   "pictures in a common format (.png ...) show. The game's own models and pictures are not read yet.";
        ug1.supported = true;
        ug1.iconResource = IDR_ICON_UGT;
        ug1.splashResource = IDR_SPLASH_UGT;
        ug1.pickerRow = 1;
        ug1.pickerColumn = 0;
        ug1.rowLabel = "ASPHALT";
        ug1.folderSteps = {};
        v.push_back(ug1);

        GameProfile inj;
        inj.id = "asphalt_injection";
        inj.name = "Asphalt: Injection";
        inj.publisher = "Gameloft";
        inj.engine = "Glitch (BDAE), PS Vita";
        inj.folderHint = "the folder with Asphalt: Injection's files (a decrypted copy, its .psarc archives, or the .vpk)";
        inj.note = "The PS Vita version: the models (.bdae), the pictures (.gxt, .png) and the sounds, loose or inside "
                   "the .vpk and its .psarc archives. A copy straight from the console is encrypted: its name and version "
                   "show, its files do not open.";
        inj.supported = true;
        inj.iconResource = IDR_ICON_INJ;
        inj.splashResource = IDR_SPLASH_INJ;
        inj.pickerRow = 1;
        inj.pickerColumn = 11;
        inj.rowLabel = "ASPHALT";
        inj.folderSteps = {};
        v.push_back(inj);

        return v;
    }();
    return list;
}

const GameProfile* findProfile(const std::string& id) {
    for (const GameProfile& p : gameProfiles())
        if (p.id == id) return &p;
    return nullptr;
}

std::string detectGameFolder(const std::string& path, const std::vector<std::string>& names) {
    std::string low = lowerAscii(path);
    if (low.find("injection") != std::string::npos || low.find("pcsb00040") != std::string::npos)
        return "asphalt_injection";
    for (const std::string& n : names)
        if (n.find("pcsb00040") != std::string::npos || (n.find("injection") != std::string::npos && n.find("asphalt") != std::string::npos))
            return "asphalt_injection";
    {
        // the first Urban GT: named so without a 2, and no PSP image there
        auto first = [](const std::string& s) {
            for (const char* k : { "urban gt", "urbangt", "urban_gt", "urban-gt" }) {
                size_t at = s.find(k);
                if (at == std::string::npos) continue;
                at = s.find_first_not_of(" _-", at + strlen(k));
                return at == std::string::npos || (s[at] != '2' && s.compare(at, 2, "ii") != 0);
            }
            return false;
        };
        std::string leaf = low;
        while (!leaf.empty() && (leaf.back() == '/' || leaf.back() == '\\')) leaf.pop_back();
        leaf = leaf.substr(leaf.find_last_of("\\/") + 1);
        bool iso = false, ds = false;
        for (const std::string& n : names) {
            const std::string e = extensionOf(n);
            iso |= e == "iso";
            ds |= (e == "nds" || e == "jar") && first(n);
        }
        if (ds || (!iso && first(leaf))) return "asphalt_urban_gt";
    }
    if (low.find("urban gt") != std::string::npos || low.find("urbangt") != std::string::npos || low.find("urban_gt") != std::string::npos)
        return "asphalt_urban_gt2";
    for (const std::string& n : names)
        if (extensionOf(n) == "iso" && (n.find("urban gt") != std::string::npos || n.find("urbangt") != std::string::npos))
            return "asphalt_urban_gt2";
    if (low.find("asphalt 9") != std::string::npos || low.find("asphalt9") != std::string::npos ||
        low.find("asphalt_9") != std::string::npos)
        return "asphalt9_legends";
    for (const std::string& n : names)
        if (n == "mdc.pack" || n == "mde.pack" || n == "tex_lowres.pack" || n == "asphalt9_steam_x64_rtl.exe")
            return "asphalt9_legends";
    if (low.find("glofta8hm") != std::string::npos || low.find("asphalt 8") != std::string::npos ||
        low.find("asphalt8") != std::string::npos || low.find("asphalt_8") != std::string::npos)
        return "asphalt8_airborne";
    for (const std::string& n : names)
        if (n.find("glofta8hm") != std::string::npos || n == "models1.jpk" || n == "textures1.jpk" || n == "common_pack" ||
            n == "models_pack" || n == "textures_pack1")
            return "asphalt8_airborne";
    if (low.find("gloftaxhm") != std::string::npos || low.find("xtreme") != std::string::npos)
        return "asphalt_xtreme";
    for (const std::string& n : names)
        if (n.find("gloftaxhm") != std::string::npos || n.find("asphalt+xtreme") != std::string::npos ||
            n.find("asphaltxtreme") != std::string::npos || n.find("asphalt_xtreme") != std::string::npos ||
            ((n.compare(0, 10, "car_rally_") == 0 || n.compare(0, 12, "car_monster_") == 0 ||
              n.compare(0, 10, "car_buggy_") == 0 || n.compare(0, 10, "car_truck_") == 0) &&
             extensionOf(n) == "pig"))
            return "asphalt_xtreme";
    if (low.find("ferrari gt") != std::string::npos || low.find("ferrari_gt") != std::string::npos ||
        low.find("ferrari.app") != std::string::npos)
        return "ferrari_gt";
    for (const std::string& n : names)
        if (n == "ferrari.app" || (n.find("ferrari") != std::string::npos && extensionOf(n) == "ipa"))
            return "ferrari_gt";
    if (low.find("gloftrahm") != std::string::npos || low.find("gt racing 2") != std::string::npos ||
        low.find("gt_racing_2") != std::string::npos || low.find("gtracing2") != std::string::npos)
        return "gt_racing2";
    for (const std::string& n : names)
        if (n.find("gloftrahm") != std::string::npos) return "gt_racing2";
    if (low.find("gloftgthy") != std::string::npos || low.find("gt racing") != std::string::npos ||
        low.find("gt_racing") != std::string::npos)
        return "gt_racing";
    for (const std::string& n : names)
        if (n.find("gloftgthy") != std::string::npos) return "gt_racing";
    if (low.find("gloftaehm") != std::string::npos ||
        (low.find("overdrive") != std::string::npos && low.find("city") == std::string::npos &&
         low.find("asphalt") != std::string::npos))
        return "asphalt_overdrive";
    for (const std::string& n : names)
        if (n.find("gloftaehm") != std::string::npos || n == "ae_track_streaming.data") return "asphalt_overdrive";
    if (low.find("glofta7") != std::string::npos || low.find("asphalt7") != std::string::npos ||
        low.find("asphalt_7") != std::string::npos || low.find("asphalt 7") != std::string::npos)
        return "asphalt7_heat";
    for (const std::string& n : names)
        if (n == "as7.json" || n == "asphalt7" || n == "asphalt7.app") return "asphalt7_heat";
    if (low.find("glofta6") != std::string::npos || low.find("asphalt6") != std::string::npos ||
        low.find("asphalt_6") != std::string::npos || low.find("asphalt 6") != std::string::npos)
        return "asphalt6_hd";
    if (low.find("street storm") != std::string::npos || low.find("streetstorm") != std::string::npos ||
        low.find("street_storm") != std::string::npos)
        return "asphalt_street_storm";
    for (const std::string& n : names)
        if (n == "carscommon_high.zip" || n == "carscommon_medium.zip" || n == "carscommon_low.zip" ||
            n == "sounds_engines.voxpack" || n == "newyork_high.zip")
            return "asphalt_street_storm";
    if (low.find("asphalt5") != std::string::npos || low.find("asphalt_5") != std::string::npos ||
        low.find("asphalt 5") != std::string::npos)
        return "asphalt5_hd";
    for (const std::string& n : names)
        if (n == "package_general.bar" || n == "asphalt5ipad.app" ||
            ((n.find("asphalt_5") != std::string::npos || n.find("asphalt5") != std::string::npos) &&
             extensionOf(n) == "ipa"))
            return "asphalt5_hd";
    if (low.find("asphalt4") != std::string::npos || low.find("asphalt_4") != std::string::npos ||
        low.find("asphalt 4") != std::string::npos)
        return "asphalt4_hd";
    for (const std::string& n : names)
        if (n == "carsa.bar" || n == "tracksa.bar" || n == "asphalt4.app" ||
            (n.find("asphalt") != std::string::npos && extensionOf(n) == "ipa"))
            return "asphalt4_hd";
    if (low.find("overdrive") != std::string::npos)
        return "overdrive_city";
    int bdae = 0, cars = 0;
    for (const std::string& n : names) {
        if (n.find("overdrive") != std::string::npos) return "overdrive_city";
        if (extensionOf(n) == "bdae") ++bdae;
        if (n == "cars" || n == "common_textures") ++cars;
    }
    if (bdae && cars) return "overdrive_city";
    return std::string();
}

} // namespace gt
