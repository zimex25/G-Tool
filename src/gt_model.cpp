// gt_model.cpp - the model writers: Wavefront OBJ and Autodesk FBX (binary 7.3)
//
// Both come from Monkey Tool and write the same scene: one null per detail
// level (LOD0, LOD3_RACING ... HELPERS), one per part under it (carbody,
// tireFL ...), the meshes with their normals, UVs and vertex colours, one
// material per name with its diffuse texture, and the scene's empty nodes
// (wheel controllers, light and exhaust effects) as named empties.
#include "gt.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <map>

namespace gt {


static const char* const kHelperMaterial = "MT_HELPER_not_drawn_in_game";

// ================================================================ writers

namespace {
void appendf(std::string& s, const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) s.append(buf, (size_t)std::min<int>(n, (int)sizeof(buf) - 1));
}

// The writers' hot loop: a number as "%.*f" writes it, without the trailing
// zeros ("0", "0.5", "-1.25") and without a vsnprintf per number. The value
// is the same to the last decimal; the file is a fifth smaller and written
// several times faster.
void appendNum(std::string& s, float value, int dec) {
    static const long long kPow[] = { 1, 10, 100, 1000, 10000, 100000, 1000000 };
    double v = value;
    if (v != v) { s += '0'; return; }                       // NaN
    if (dec < 0 || dec > 6 || v > 1e12 || v < -1e12) { appendf(s, "%.*f", dec < 0 ? 6 : dec, v); return; }
    bool neg = v < 0;
    if (neg) v = -v;
    long long p = kPow[dec];
    long long q = llround(v * (double)p);
    if (q == 0) { s += '0'; return; }
    char buf[48];
    int n = 0;
    if (neg) buf[n++] = '-';
    long long ip = q / p, fp = q % p;
    char ib[24];
    int ni = 0;
    do { ib[ni++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
    while (ni) buf[n++] = ib[--ni];
    if (fp) {
        char fr[8];
        for (int i = dec - 1; i >= 0; --i) { fr[i] = (char)('0' + fp % 10); fp /= 10; }
        int nf = dec;
        while (nf && fr[nf - 1] == '0') --nf;
        buf[n++] = '.';
        memcpy(buf + n, fr, (size_t)nf);
        n += nf;
    }
    s.append(buf, (size_t)n);
}

void appendInt(std::string& s, long long v) {
    char buf[24];
    int n = 0;
    bool neg = v < 0;
    unsigned long long u = neg ? 0ull - (unsigned long long)v : (unsigned long long)v;
    do { buf[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (neg) s += '-';
    while (n) s += buf[--n];
}

// count numbers from a float array, comma separated
void appendNums(std::string& s, const float* v, size_t count, int dec) {
    for (size_t i = 0; i < count; ++i) {
        if (i) s += ',';
        appendNum(s, v[i], dec);
    }
}
}

std::string writeObjString(const Model& m, const std::string& mtlName) {
    std::string s;
    s.reserve(1 << 20);
    s += "# exported by " GT_VERSION_LABEL " by GM25\n";
    if (!mtlName.empty()) appendf(s, "mtllib %s\n", mtlName.c_str());
    size_t baseV = 1, baseT = 1, baseN = 1;     // (a part without UVs or normals moves only the first on)
    for (const Mesh& mesh : m.meshes) {
        // group by LOD so an OBJ viewer shows the same tree the FBX does
        appendf(s, "g %s/%s\n", (mesh.lod.empty() ? std::string("MESHES") : mesh.lod).c_str(),
                (mesh.part.empty() ? std::string("parts") : mesh.part).c_str());
        appendf(s, "o %s\n", mesh.name.c_str());
        if (!mesh.material.empty()) appendf(s, "usemtl %s\n", mesh.material.c_str());
        size_t nv = mesh.positions.size() / 3;
        // Vertex colour rides on the "v" line as three extra numbers - the
        // extension Blender, MeshLab, ZBrush and 3ds Max all read. OBJ has no
        // alpha, so only RGB goes here; the FBX keeps all four channels.
        bool hasCol = mesh.colors.size() / 4 == nv && nv;
        for (size_t i = 0; i < nv; ++i) {
            s += "v ";
            appendNum(s, mesh.positions[i*3], 6);     s += ' ';
            appendNum(s, mesh.positions[i*3+1], 6);   s += ' ';
            appendNum(s, mesh.positions[i*3+2], 6);
            if (hasCol) {
                for (int c = 0; c < 3; ++c) { s += ' '; appendNum(s, mesh.colors[i*4+c], 4); }
            }
            s += '\n';
        }
        bool hasUv = mesh.uvs.size() / 2 == nv;
        if (hasUv)
            for (size_t i = 0; i < nv; ++i) {
                s += "vt ";
                appendNum(s, mesh.uvs[i*2], 6);  s += ' ';
                appendNum(s, mesh.uvs[i*2+1], 6); s += '\n';
            }
        bool hasN = mesh.normals.size() / 3 == nv;
        if (hasN)
            for (size_t i = 0; i < nv; ++i) {
                s += "vn ";
                appendNum(s, mesh.normals[i*3], 6);   s += ' ';
                appendNum(s, mesh.normals[i*3+1], 6); s += ' ';
                appendNum(s, mesh.normals[i*3+2], 6); s += '\n';
            }
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            s += 'f';
            for (int k = 0; k < 3; ++k) {
                const long long a = mesh.indices[i + k];
                s += ' ';
                appendInt(s, (long long)baseV + a);    // v, v/t, v//n or v/t/n
                if (hasUv || hasN) {
                    s += '/';
                    if (hasUv) appendInt(s, (long long)baseT + a);
                    if (hasN) { s += '/'; appendInt(s, (long long)baseN + a); }
                }
            }
            s += '\n';
        }
        baseV += nv;
        if (hasUv) baseT += nv;
        if (hasN) baseN += nv;
    }

    // Hardpoints, as a group of single loose vertices. OBJ has no concept of
    // an empty, but a point element survives every importer and keeps the
    // name, so a wheel can still be snapped onto POINT_WHEEL_FL by eye.
    if (!m.points.empty()) {
        s += "# hardpoints from the model's .points file\n";
        for (const Hardpoint& h : m.points) {
            appendf(s, "g HARDPOINTS\no %s\n", h.name.c_str());
            appendf(s, "v %.6f %.6f %.6f\n", h.pos[0], h.pos[1], h.pos[2]);
            appendf(s, "p %zu\n", baseV);
            baseV += 1;
        }
    }
    return s;
}

// meshes whose name carries no _lodNN still need a parent
static const char* const kNoLod = "MESHES";

std::string writeFbxString(const Model& m) {
    std::string s;
    s.reserve(1 << 22);
    s += "; FBX 7.3.0 project file\n"
         "; Exported by " GT_VERSION_LABEL "\n\n"
         "FBXHeaderExtension:  {\n"
         "    FBXHeaderVersion: 1003\n"
         "    FBXVersion: 7300\n"
         "    Creator: \"" GT_VERSION_LABEL " by GM25\"\n"
         "}\n"
         "GlobalSettings:  {\n"
         "    Version: 1000\n"
         "    Properties70:  {\n"
         "        P: \"UpAxis\", \"int\", \"Integer\", \"\",1\n"
         "        P: \"UpAxisSign\", \"int\", \"Integer\", \"\",1\n"
         "        P: \"FrontAxis\", \"int\", \"Integer\", \"\",2\n"
         "        P: \"FrontAxisSign\", \"int\", \"Integer\", \"\",1\n"
         "        P: \"CoordAxis\", \"int\", \"Integer\", \"\",0\n"
         "        P: \"CoordAxisSign\", \"int\", \"Integer\", \"\",1\n"
         "        P: \"UnitScaleFactor\", \"double\", \"Number\", \"\",100\n"   // metres, as in the OBJ and the GLB
         "    }\n"
         "}\n\n";

    // The HELPERS level - the collision hull and the ground shadow card - is
    // not part of the car's look. It goes out hidden and on a see-through
    // material of its own, so a program that ignores the hidden flag still
    // shows it as glass rather than a shell round the car. Its geometry is
    // untouched.
    {
        bool remap = false;
        for (const Mesh& me : m.meshes)
            if (me.lod == "HELPERS" && me.material != kHelperMaterial) remap = true;
        if (remap) {
            Model h = m;
            for (Mesh& me : h.meshes) if (me.lod == "HELPERS") me.material = kHelperMaterial;
            bool have = false;
            for (const Material& mt : h.materials) if (mt.name == kHelperMaterial) have = true;
            if (!have) {
                Material mt;
                mt.name = kHelperMaterial;
                mt.alphaBlend = true;
                mt.hasColor = true;
                mt.color[0] = 0.35f; mt.color[1] = 0.75f; mt.color[2] = 1.0f; mt.color[3] = 0.15f;
                h.materials.push_back(mt);
            }
            return writeFbxString(h);
        }
    }

    // Meshes are grouped under one null per LOD, so a viewer shows
    //   LOD00 -> its meshes,  LOD01 -> its meshes, ...
    std::vector<std::string> lodNames;
    for (const Mesh& mesh : m.meshes) {
        const std::string& l = mesh.lod.empty() ? kNoLod : mesh.lod;
        if (std::find(lodNames.begin(), lodNames.end(), l) == lodNames.end())
            lodNames.push_back(l);
    }
    std::sort(lodNames.begin(), lodNames.end());

    // Under each LOD sits one null per part, so the scene tree reads
    //   LOD00 -> bumper_rear_a -> its meshes
    // which is how the parts are grouped in the game's own art.
    std::vector<std::string> groupKeys;     // "LOD00\x1fbumper_rear_a"
    auto groupKey = [](const Mesh& mesh) {
        std::string l = mesh.lod.empty() ? std::string(kNoLod) : mesh.lod;
        std::string part = mesh.part.empty() ? std::string("parts") : mesh.part;
        return l + "\x1f" + part;
    };
    for (const Mesh& mesh : m.meshes) {
        std::string k = groupKey(mesh);
        if (std::find(groupKeys.begin(), groupKeys.end(), k) == groupKeys.end())
            groupKeys.push_back(k);
    }
    std::sort(groupKeys.begin(), groupKeys.end());

    // one material per distinct name actually used, with every map it has
    std::vector<Material> mats;
    for (const Mesh& mesh : m.meshes) {
        if (mesh.material.empty()) continue;
        bool seen = false;
        for (auto& x : mats) if (x.name == mesh.material) { seen = true; break; }
        if (seen) continue;
        const Material* src = nullptr;
        for (const Material& mm : m.materials)
            if (mm.name == mesh.material) { src = &mm; break; }
        if (src) mats.push_back(*src);
        else { Material mm; mm.name = mesh.material; mm.diffuse = mesh.texture; mats.push_back(mm); }
    }
    auto mapsOf = [](const Material& x) {
        size_t n = 0;
        if (!x.diffuse.empty()) ++n;
        if (!x.normal.empty()) ++n;
        if (!x.specular.empty()) ++n;
        return n;
    };
    size_t nTextures = 0;
    for (auto& x : mats) nTextures += mapsOf(x);

    appendf(s, "Definitions:  {\n    Version: 100\n    Count: %zu\n",
            m.meshes.size() * 2 + lodNames.size() + mats.size() + nTextures + 1);
    s += "    ObjectType: \"GlobalSettings\" {\n        Count: 1\n    }\n";
    appendf(s, "    ObjectType: \"Model\" {\n        Count: %zu\n    }\n",
            m.meshes.size() + lodNames.size() + groupKeys.size());
    appendf(s, "    ObjectType: \"Geometry\" {\n        Count: %zu\n    }\n", m.meshes.size());
    if (!mats.empty())
        appendf(s, "    ObjectType: \"Material\" {\n        Count: %zu\n    }\n", mats.size());
    if (nTextures)
        appendf(s, "    ObjectType: \"Texture\" {\n        Count: %zu\n    }\n", nTextures);
    s += "}\n\nObjects:  {\n";

    long long id = 1000000;
    std::vector<std::pair<long long,long long>> ids;
    for (size_t k = 0; k < m.meshes.size(); ++k) {
        ids.push_back({id, id + 1});
        id += 2;
    }
    std::map<std::string, long long> lodId;
    for (const std::string& l : lodNames) lodId[l] = id++;
    std::map<std::string, long long> groupId;
    for (const std::string& g : groupKeys) groupId[g] = id++;
    std::map<std::string, long long> matId;
    std::map<std::string, long long> texDiffuse, texNormal, texSpecular;
    for (auto& x : mats) {
        matId[x.name] = id++;
        if (!x.diffuse.empty()) texDiffuse[x.name] = id++;
        if (!x.normal.empty()) texNormal[x.name] = id++;
        if (!x.specular.empty()) texSpecular[x.name] = id++;
    }

    for (size_t k = 0; k < m.meshes.size(); ++k) {
        const Mesh& mesh = m.meshes[k];
        std::string name = mesh.name;
        for (auto& c : name) if (c == '"') c = '\'';
        size_t nv = mesh.positions.size() / 3;

        appendf(s, "    Geometry: %lld, \"Geometry::%s\", \"Mesh\" {\n", ids[k].first, name.c_str());
        appendf(s, "        Vertices: *%zu {\n            a: ", nv * 3);
        appendNums(s, mesh.positions.data(), nv * 3, 6);
        s += "\n        }\n";

        // whole triangles only: a stray index or two at the end would make
        // the count disagree with the list and the importer drop the mesh
        size_t nIdx = mesh.indices.size() / 3 * 3;
        appendf(s, "        PolygonVertexIndex: *%zu {\n            a: ", nIdx);
        for (size_t i = 0; i + 2 < nIdx + 1 && i < nIdx; i += 3) {
            if (i) s += ',';
            appendInt(s, mesh.indices[i]);     s += ',';
            appendInt(s, mesh.indices[i+1]);   s += ',';
            appendInt(s, ~(long long)mesh.indices[i+2]);
        }
        s += "\n        }\n        GeometryVersion: 124\n";

        if (mesh.normals.size() == nv * 3) {
            s += "        LayerElementNormal: 0 {\n            Version: 101\n"
                 "            Name: \"\"\n"
                 "            MappingInformationType: \"ByVertice\"\n"
                 "            ReferenceInformationType: \"Direct\"\n";
            appendf(s, "            Normals: *%zu {\n                a: ", nv * 3);
            appendNums(s, mesh.normals.data(), nv * 3, 6);
            s += "\n            }\n        }\n";
        }
        if (mesh.uvs.size() == nv * 2) {
            s += "        LayerElementUV: 0 {\n            Version: 101\n"
                 "            Name: \"UVMap\"\n"
                 "            MappingInformationType: \"ByVertice\"\n"
                 "            ReferenceInformationType: \"Direct\"\n";
            appendf(s, "            UV: *%zu {\n                a: ", nv * 2);
            appendNums(s, mesh.uvs.data(), nv * 2, 6);
            s += "\n            }\n        }\n";
        }

        bool hasUv2 = nv && mesh.uvs2.size() == nv * 2;
        if (hasUv2) {
            s += "        LayerElementUV: 1 {\n            Version: 101\n"
                 "            Name: \"UVChannel_2\"\n"
                 "            MappingInformationType: \"ByVertice\"\n"
                 "            ReferenceInformationType: \"Direct\"\n";
            appendf(s, "            UV: *%zu {\n                a: ", nv * 2);
            appendNums(s, mesh.uvs2.data(), nv * 2, 6);
            s += "\n            }\n        }\n";
        }        bool hasUv3 = nv && mesh.uvs3.size() == nv * 2;
        if (hasUv3) {
            appendf(s, "        LayerElementUV: %d {\n            Version: 101\n", hasUv2 ? 2 : 1);
            s += "            Name: \"UVChannel_3\"\n"
                 "            MappingInformationType: \"ByVertice\"\n"
                 "            ReferenceInformationType: \"Direct\"\n";
            appendf(s, "            UV: *%zu {\n                a: ", nv * 2);
            appendNums(s, mesh.uvs3.data(), nv * 2, 6);
            s += "\n            }\n        }\n";
        }
        bool hasCol = nv && mesh.colors.size() == nv * 4;
        if (hasCol) {
            s += "        LayerElementColor: 0 {\n            Version: 101\n"
                 "            Name: \"Col\"\n"
                 "            MappingInformationType: \"ByVertice\"\n"
                 "            ReferenceInformationType: \"Direct\"\n";
            appendf(s, "            Colors: *%zu {\n                a: ", nv * 4);
            appendNums(s, mesh.colors.data(), nv * 4, 4);
            s += "\n            }\n        }\n";
        }

        s += "        Layer: 0 {\n            Version: 100\n";
        if (mesh.normals.size() == nv * 3)
            s += "            LayerElement:  {\n"
                 "                Type: \"LayerElementNormal\"\n"
                 "                TypedIndex: 0\n            }\n";
        if (mesh.uvs.size() == nv * 2)
            s += "            LayerElement:  {\n"
                 "                Type: \"LayerElementUV\"\n"
                 "                TypedIndex: 0\n            }\n";
        if (hasCol)
            s += "            LayerElement:  {\n"
                 "                Type: \"LayerElementColor\"\n"
                 "                TypedIndex: 0\n            }\n";
        s += "        }\n";
        // a second layer carries the second UV set, the way FBX expects it
        if (hasUv2)
            s += "        Layer: 1 {\n            Version: 100\n"
                 "            LayerElement:  {\n"
                 "                Type: \"LayerElementUV\"\n"
                 "                TypedIndex: 1\n            }\n        }\n";
        if (hasUv3)
            appendf(s, "        Layer: %d {\n            Version: 100\n"
                       "            LayerElement:  {\n"
                       "                Type: \"LayerElementUV\"\n"
                       "                TypedIndex: %d\n            }\n        }\n", hasUv2 ? 2 : 1, hasUv2 ? 2 : 1);
        s += "    }\n";

        appendf(s, "    Model: %lld, \"Model::%s\", \"Mesh\" {\n", ids[k].second, name.c_str());
        s += "        Version: 232\n        Properties70:  {\n"
             "            P: \"DefaultAttributeIndex\", \"int\", \"Integer\", \"\",0\n";
        if (mesh.lod == "HELPERS")      // never drawn by the game
            s += "            P: \"Visibility\", \"Visibility\", \"\", \"A\",0\n"
                 "            P: \"Primary Visibility\", \"bool\", \"\", \"\",0\n";
        s += "        }\n    }\n";
    }

    for (const std::string& l : lodNames) {
        appendf(s, "    Model: %lld, \"Model::%s\", \"Null\" {\n", lodId[l], l.c_str());
        s += "        Version: 232\n        Properties70:  {\n"
             "            P: \"DefaultAttributeIndex\", \"int\", \"Integer\", \"\",0\n"
             "        }\n    }\n";
    }
    for (const std::string& g : groupKeys) {
        std::string part = g.substr(g.find('\x1f') + 1);
        appendf(s, "    Model: %lld, \"Model::%s\", \"Null\" {\n", groupId[g], part.c_str());
        s += "        Version: 232\n        Properties70:  {\n"
             "            P: \"DefaultAttributeIndex\", \"int\", \"Integer\", \"\",0\n"
             "        }\n    }\n";
    }

    // Hardpoints become empties under one "HARDPOINTS" null, positioned where
    // the game puts them. A wheel, a mirror or a driver dropped onto one of
    // these lands exactly where the game would put it, which is the whole
    // point of shipping them rather than describing them in a text file.
    std::vector<long long> pointIds;
    long long pointsRoot = 0;
    if (!m.points.empty()) {
        pointsRoot = id++;
        for (size_t k = 0; k < m.points.size(); ++k) pointIds.push_back(id++);
        appendf(s, "    Model: %lld, \"Model::HARDPOINTS\", \"Null\" {\n", pointsRoot);
        s += "        Version: 232\n        Properties70:  {\n"
             "            P: \"DefaultAttributeIndex\", \"int\", \"Integer\", \"\",0\n"
             "        }\n    }\n";
        for (size_t k = 0; k < m.points.size(); ++k) {
            const Hardpoint& h = m.points[k];
            std::string name = h.name;
            for (auto& c : name) if (c == '"') c = '\'';
            appendf(s, "    Model: %lld, \"Model::%s\", \"Null\" {\n", pointIds[k], name.c_str());
            s += "        Version: 232\n        Properties70:  {\n"
                 "            P: \"DefaultAttributeIndex\", \"int\", \"Integer\", \"\",0\n";
            // drawn small: Blender shows an empty as a cross one unit across,
            // which on a car a few units long is a forest of lines through
            // the body. A hardpoint has no children, so its scale moves
            // nothing; set it back to 1 before parenting a part to it.
            s += "            P: \"Lcl Scaling\", \"Lcl Scaling\", \"\", \"A\",0.05,0.05,0.05\n";
            appendf(s, "            P: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\",%.6f,%.6f,%.6f\n",
                    h.pos[0], h.pos[1], h.pos[2]);
            if (h.hinge) {
                // the axis the part swings about, kept as data rather than
                // baked into a rotation that an importer might reinterpret
                appendf(s, "            P: \"GT_HingeX\", \"Vector3D\", \"Vector\", \"\",%.6f,%.6f,%.6f\n",
                        h.basis[0], h.basis[1], h.basis[2]);
                appendf(s, "            P: \"GT_HingeY\", \"Vector3D\", \"Vector\", \"\",%.6f,%.6f,%.6f\n",
                        h.basis[3], h.basis[4], h.basis[5]);
                appendf(s, "            P: \"GT_HingeZ\", \"Vector3D\", \"Vector\", \"\",%.6f,%.6f,%.6f\n",
                        h.basis[6], h.basis[7], h.basis[8]);
            }
            s += "        }\n    }\n";
        }
    }

    // A texture object, named the way the model refers to the file, with the
    // extension this tool actually writes.
    auto writeTexture = [&](long long tid, const std::string& rel, const char* use) {
        // the PNG the texture export writes, beside the model: its name alone,
        // so any 3D program finds it there
        std::string file = textureRefName(rel) + ".png";
        std::string png = file;
        appendf(s, "    Texture: %lld, \"Texture::%s\", \"\" {\n", tid, file.c_str());
        s += "        Type: \"TextureVideoClip\"\n        Version: 202\n";
        appendf(s, "        TextureName: \"Texture::%s\"\n", file.c_str());
        appendf(s, "        Properties70:  {\n"
                   "            P: \"UseMaterial\", \"bool\", \"\", \"\",1\n"
                   "        }\n");
        appendf(s, "        FileName: \"%s\"\n", png.c_str());
        appendf(s, "        RelativeFilename: \"%s\"\n", png.c_str());
        s += "        ModelUVTranslation: 0,0\n        ModelUVScaling: 1,1\n";
        appendf(s, "        Texture_Alpha_Source: \"%s\"\n",
                strcmp(use, "DiffuseColor") == 0 ? "Alpha_Black" : "None");
        s += "        Cropping: 0,0,0,0\n    }\n";
    };

    for (const Material& x : mats) {
        appendf(s, "    Material: %lld, \"Material::%s\", \"\" {\n", matId[x.name],
                x.name.c_str());
        // phong when the game gives it a reflection map, lambert otherwise
        appendf(s, "        Version: 102\n        ShadingModel: \"%s\"\n",
                x.specular.empty() ? "lambert" : "phong");
        s += "        MultiLayer: 0\n        Properties70:  {\n";
        // untextured materials (bronze chrome, gloss black) carry their colour
        if (x.hasColor && x.diffuse.empty())
            appendf(s, "            P: \"DiffuseColor\", \"Color\", \"\", \"A\",%.4f,%.4f,%.4f\n",
                    x.color[0], x.color[1], x.color[2]);
        else
            s += "            P: \"DiffuseColor\", \"Color\", \"\", \"A\",1,1,1\n";
        s += "            P: \"DiffuseFactor\", \"Number\", \"\", \"A\",1\n";
        if (!x.specular.empty())
            s += "            P: \"SpecularColor\", \"Color\", \"\", \"A\",1,1,1\n"
                 "            P: \"ShininessExponent\", \"Number\", \"\", \"A\",40\n";
        if (x.additive) {
            // the engine adds this one to the frame; nothing occludes it
            s += "            P: \"EmissiveColor\", \"Color\", \"\", \"A\",1,1,1\n"
                 "            P: \"EmissiveFactor\", \"Number\", \"\", \"A\",1\n";
        }
        if (x.name == kHelperMaterial)
            s += "            P: \"TransparencyFactor\", \"Number\", \"\", \"A\",0.85\n"
                 "            P: \"TransparentColor\", \"Color\", \"\", \"A\",1,1,1\n"
                 "            P: \"Opacity\", \"double\", \"Number\", \"\",0.15\n";
        else if (x.alphaBlend)
            s += "            P: \"TransparencyFactor\", \"Number\", \"\", \"A\",0.5\n"
                 "            P: \"TransparentColor\", \"Color\", \"\", \"A\",1,1,1\n";
        // the render states the name spells out, kept verbatim so an importer
        // (or a person) can act on them
        appendf(s, "            P: \"GT_BlendMode\", \"KString\", \"\", \"\", \"%s\"\n",
                x.additive ? "additive" : (x.alphaBlend ? "alpha" : "opaque"));
        appendf(s, "            P: \"GT_TwoSided\", \"bool\", \"\", \"\",%d\n", x.twoSided ? 1 : 0);
        appendf(s, "            P: \"GT_DepthWrite\", \"bool\", \"\", \"\",%d\n", x.noDepthWrite ? 0 : 1);
        appendf(s, "            P: \"GT_Layer\", \"int\", \"Integer\", \"\",%d\n", x.layer);
        s += "        }\n    }\n";

        if (!x.diffuse.empty())  writeTexture(texDiffuse[x.name],  x.diffuse,  "DiffuseColor");
        if (!x.normal.empty())   writeTexture(texNormal[x.name],   x.normal,   "NormalMap");
        if (!x.specular.empty()) writeTexture(texSpecular[x.name], x.specular, "SpecularColor");
    }

    s += "}\n\nConnections:  {\n";
    for (size_t k = 0; k < ids.size(); ++k) {
        const Mesh& mesh = m.meshes[k];
        appendf(s, "    C: \"OO\",%lld,%lld\n", ids[k].first, ids[k].second);
        appendf(s, "    C: \"OO\",%lld,%lld\n", ids[k].second, groupId[groupKey(mesh)]);
        if (!mesh.material.empty() && matId.count(mesh.material))
            appendf(s, "    C: \"OO\",%lld,%lld\n", matId[mesh.material], ids[k].second);
    }
    for (const std::string& g : groupKeys) {
        std::string l = g.substr(0, g.find('\x1f'));
        appendf(s, "    C: \"OO\",%lld,%lld\n", groupId[g], lodId[l]);
    }
    for (const std::string& l : lodNames)
        appendf(s, "    C: \"OO\",%lld,0\n", lodId[l]);
    if (pointsRoot) {
        for (size_t k = 0; k < pointIds.size(); ++k)
            appendf(s, "    C: \"OO\",%lld,%lld\n", pointIds[k], pointsRoot);
        appendf(s, "    C: \"OO\",%lld,0\n", pointsRoot);
    }
    for (const Material& x : mats) {
        if (texDiffuse.count(x.name))
            appendf(s, "    C: \"OP\",%lld,%lld, \"DiffuseColor\"\n",
                    texDiffuse[x.name], matId[x.name]);
        if (texNormal.count(x.name))
            appendf(s, "    C: \"OP\",%lld,%lld, \"NormalMap\"\n",
                    texNormal[x.name], matId[x.name]);
        if (texSpecular.count(x.name))
            appendf(s, "    C: \"OP\",%lld,%lld, \"SpecularColor\"\n",
                    texSpecular[x.name], matId[x.name]);
    }
    s += "}\n";
    return s;
}

// The text above as a binary FBX: Blender's importer, Unity and others take
// only that kind. It reads G Tool's own text, not any ASCII FBX.
namespace {
struct FbxPacker {
    const char *p, *e;
    Bytes& o;
    void raw(const void* d, size_t n) { const uint8_t* b = (const uint8_t*)d; o.insert(o.end(), b, b + n); }
    void u32(uint32_t v) { raw(&v, 4); }
    void at32(size_t at, size_t v) { uint32_t x = (uint32_t)v; memcpy(&o[at], &x, 4); }
    void space() {
        for (;;) {
            while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p;
            if (p < e && *p == ';') while (p < e && *p != '\n') ++p;
            else return;
        }
    }
    void line() { while (p < e && (*p == ' ' || *p == '\t')) ++p; }
    // a quote ends a string only where the line goes on as it should (names may hold one)
    std::string str() {
        std::string s;
        for (++p; p < e; ++p) {
            if (*p == '"' && (p + 1 == e || p[1] == ',' || p[1] == '\n' || p[1] == ' ' || p[1] == '\r')) { ++p; break; }
            s += *p;
        }
        return s;
    }
    void text(std::string s, bool named) {
        const size_t c = named ? s.find("::") : std::string::npos;
        if (c != std::string::npos) s = s.substr(c + 2) + std::string("\0\1", 2) + s.substr(0, c);
        o.push_back('S');
        u32((uint32_t)s.size());
        raw(s.data(), s.size());
    }
    void number(char kind) {
        char* end = nullptr;
        o.push_back((uint8_t)kind);
        if (kind == 'D') { double v = strtod(p, &end); raw(&v, 8); }
        else if (kind == 'L') { int64_t v = strtoll(p, &end, 10); raw(&v, 8); }
        else { int32_t v = (int32_t)strtoll(p, &end, 10); raw(&v, 4); }
        if (end == p) ++p; else p = end;
    }
    // name: values { children }
    void node() {
        std::string name;
        while (p < e && *p != ':') name += *p++;
        ++p;
        const size_t head = o.size();
        raw("\0\0\0\0\0\0\0\0\0\0\0\0", 12);
        o.push_back((uint8_t)name.size());
        raw(name.data(), name.size());
        const size_t props = o.size();
        uint32_t count = 0;
        const bool object = name == "Geometry" || name == "Model" || name == "Material" || name == "Texture";
        const bool real = name == "ModelUVTranslation" || name == "ModelUVScaling";
        std::string type;       // of a P
        line();
        if (p < e && *p == '*') {                 // an array: *count { a: values }
            const size_t n = (size_t)strtoull(p + 1, nullptr, 10);
            const bool ints = name == "PolygonVertexIndex";
            while (p < e && *p != ':') ++p;
            ++p;
            o.push_back(ints ? 'i' : 'd');
            u32((uint32_t)n); u32(0); u32((uint32_t)(n * (ints ? 4 : 8)));
            o.reserve(o.size() + n * (ints ? 4 : 8));
            for (size_t i = 0; i < n; ++i) {
                while (p < e && (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r')) ++p;
                char* end = nullptr;
                if (ints) { int32_t v = (int32_t)strtol(p, &end, 10); raw(&v, 4); }
                else { double v = strtod(p, &end); raw(&v, 8); }
                if (end != p) p = end;
            }
            while (p < e && *p != '}') ++p;
            ++p;
            count = 1;
        } else {
            while (p < e && *p != '\n' && *p != '\r' && *p != '{') {
                if (*p == ',' || *p == ' ') { ++p; continue; }
                if (*p == '"') {
                    const std::string s = str();
                    if (name == "P" && count == 1) type = s;
                    text(s, (object && count == 1) || name == "TextureName");
                } else number(object || name == "C" ? 'L' : real ? 'D'
                              : name == "P" && type != "int" && type != "bool" && type != "enum" ? 'D' : 'I');
                ++count;
            }
        }
        at32(head + 4, count);
        at32(head + 8, o.size() - props);
        if (p < e && *p == '{') {
            for (++p, space(); p < e && *p != '}'; space()) node();
            ++p;
            raw("\0\0\0\0\0\0\0\0\0\0\0\0\0", 13);
        }
        at32(head, o.size());
    }
};
}  // namespace

// false: too big for the format's 32-bit offsets
bool fbxTextToBinary(const std::string& s, Bytes& out) {
    out.clear();
    FbxPacker k{ s.data(), s.data() + s.size(), out };
    k.raw("Kaydara FBX Binary  \0\x1A\0", 23);
    k.u32(7300);
    auto leaf = [&](const char* name, const void* d, size_t n, char kind) {
        const size_t head = out.size(), l = strlen(name);
        k.u32((uint32_t)(head + 13 + l + 5 + n)); k.u32(1); k.u32((uint32_t)(5 + n));
        out.push_back((uint8_t)l); k.raw(name, l);
        out.push_back((uint8_t)kind); k.u32((uint32_t)n); k.raw(d, n);
    };
    for (k.space(); k.p < k.e; k.space()) {
        const bool first = out.size() == 27;
        k.node();
        // the file's id goes with its time and footer: the fixed trio every
        // writer without Autodesk's library uses
        if (first) {
            leaf("FileId", "\x28\xB3\x2A\xEB\xB6\x24\xCC\xC2\xBF\xC8\xB0\x2A\xA9\x2B\xFC\xF1", 16, 'R');
            leaf("CreationTime", "1970-01-01 10:00:00:000", 23, 'S');
        }
    }
    k.raw("\0\0\0\0\0\0\0\0\0\0\0\0\0", 13);
    k.raw("\xFA\xBC\xAB\x09\xD0\xC8\xD4\x66\xB1\x76\xFB\x83\x1C\xF7\x26\x7E", 16);
    k.u32(0);
    out.insert(out.end(), 16 - out.size() % 16, 0);
    k.u32(7300);
    out.insert(out.end(), 120, 0);
    k.raw("\xF8\x5A\x8C\x6A\xDE\xF5\xD9\x7E\xEC\xE9\x0C\xE3\x75\x8F\x29\x0B", 16);
    return out.size() < 0xFFFFFFF0u;
}

// Export > Highest LOD only: the best detail level of a model, without the
// lower ones, the helpers (shadow card, collision) and the damage shapes
static bool g_bestLodOnly = false;
void setExportBestLodOnly(bool on) { g_bestLodOnly = on; }
bool exportBestLodOnly() { return g_bestLodOnly; }
Model bestLodOf(const Model& m) {
    std::string best;
    // (a track has views beside its levels: ADS, EVENTS, REVERSE ...)
    bool levels = false;
    for (const Mesh& me : m.meshes) if (me.lod.compare(0, 3, "LOD") == 0) levels = true;
    for (const Mesh& me : m.meshes) {
        if (me.lod == "HELPERS" || me.lod == "DAMAGE") continue;
        if (levels && me.lod.compare(0, 3, "LOD") != 0) continue;
        if (best.empty() || me.lod < best) best = me.lod;
    }
    Model o = m;
    o.meshes.clear();
    for (const Mesh& me : m.meshes)
        if (me.lod == best || me.lod.empty()) o.meshes.push_back(me);
    if (o.meshes.empty()) return m;
    return o;
}

bool writeModel(const Model& mIn, const std::string& format, Bytes& out) {
    const Model& m = g_bestLodOnly ? bestLodOf(mIn) : mIn;
    // a file of empties alone still exports: they become nulls
    if ((!m.valid || m.meshes.empty()) && m.points.empty()) return false;
    if (format == "glb") return writeGlb(m, out, nullptr);
    std::string s = (format == "obj") ? writeObjString(m) : writeFbxString(m);
    if (format != "obj") return fbxTextToBinary(s, out);
    out.assign(s.begin(), s.end());
    return !out.empty();
}

std::string writeMtlString(const Model& m) {
    std::string s = "# materials, exported by " GT_VERSION_LABEL " by GM25\n";
    std::vector<std::string> done;
    for (const Mesh& mesh : m.meshes) {
        if (mesh.material.empty() || std::find(done.begin(), done.end(), mesh.material) != done.end()) continue;
        done.push_back(mesh.material);
        const Material* mt = nullptr;
        for (const Material& x : m.materials) if (x.name == mesh.material) { mt = &x; break; }
        std::string tex = mt && !mt->diffuse.empty() ? mt->diffuse : mesh.texture;
        float col[4] = { 1, 1, 1, 1 };
        if (mt && mt->hasColor) memcpy(col, mt->color, sizeof(col));
        else if (tex.empty()) memcpy(col, mesh.color, sizeof(col));
        appendf(s, "\nnewmtl %s\n", mesh.material.c_str());
        appendf(s, "Ka 0 0 0\nKd %.4f %.4f %.4f\nKs 0.2 0.2 0.2\nNs 40\n", col[0], col[1], col[2]);
        bool see = mesh.lod == "HELPERS" || (mt && mt->alphaBlend);
        appendf(s, "d %.3f\n", mesh.lod == "HELPERS" ? 0.15f : see ? 0.6f : 1.0f);
        if (!tex.empty()) {
            std::string file = textureRefName(tex) + ".png";
            appendf(s, "map_Kd %s\n", file.c_str());
            if (see) appendf(s, "map_d %s\n", file.c_str());
        }
    }
    return s;
}

bool saveModelFile(const Model& m, const std::string& format, const std::string& path) {
    if ((!m.valid || m.meshes.empty()) && m.points.empty()) return false;
    if (format == "obj") {
        std::string mtl = stripExtension(path) + ".mtl";
        std::string obj = writeObjString(m, baseName(mtl));
        std::string mats = writeMtlString(m);
        return writeFile(path, (const uint8_t*)obj.data(), obj.size()) &&
               writeFile(mtl, (const uint8_t*)mats.data(), mats.size());
    }
    Bytes out;
    return writeModel(m, format, out) && writeFile(path, out);
}

void transformModel(Model& m, const float M[16]) {
    float root[16];
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 4; ++i) {
            root[c * 4 + i] = 0;
            for (int j = 0; j < 4; ++j) root[c * 4 + i] += M[j * 4 + i] * m.nodeRoot[c * 4 + j];
        }
    memcpy(m.nodeRoot, root, sizeof(root));
    // normals by the inverse transpose of the 3x3 part
    float a = M[0], b = M[4], c = M[8], d = M[1], e = M[5], f = M[9], g = M[2], h = M[6], k = M[10];
    float det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
    float inv[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (std::fabs(det) > 1e-12f) {
        float id = 1.0f / det;
        inv[0] = (e * k - f * h) * id; inv[1] = (c * h - b * k) * id; inv[2] = (b * f - c * e) * id;
        inv[3] = (f * g - d * k) * id; inv[4] = (a * k - c * g) * id; inv[5] = (c * d - a * f) * id;
        inv[6] = (d * h - e * g) * id; inv[7] = (b * g - a * h) * id; inv[8] = (a * e - b * d) * id;
    }
    for (Mesh& me : m.meshes) {
        for (size_t i = 0; i + 2 < me.positions.size(); i += 3) {
            float x = me.positions[i], y = me.positions[i + 1], z = me.positions[i + 2];
            me.positions[i]     = M[0] * x + M[4] * y + M[8] * z + M[12];
            me.positions[i + 1] = M[1] * x + M[5] * y + M[9] * z + M[13];
            me.positions[i + 2] = M[2] * x + M[6] * y + M[10] * z + M[14];
        }
        for (size_t i = 0; i + 2 < me.normals.size(); i += 3) {
            float x = me.normals[i], y = me.normals[i + 1], z = me.normals[i + 2];
            // (inverse)^T applied: row i of the inverse's transpose = column i
            float nx = inv[0] * x + inv[3] * y + inv[6] * z;
            float ny = inv[1] * x + inv[4] * y + inv[7] * z;
            float nz = inv[2] * x + inv[5] * y + inv[8] * z;
            float l = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (l > 1e-12f) { nx /= l; ny /= l; nz /= l; }
            me.normals[i] = nx; me.normals[i + 1] = ny; me.normals[i + 2] = nz;
        }
        for (int q = 0; q < 3; ++q) { me.bboxMin[q] = 1e30f; me.bboxMax[q] = -1e30f; }
        for (size_t i = 0; i + 2 < me.positions.size(); i += 3)
            for (int q = 0; q < 3; ++q) {
                me.bboxMin[q] = std::min(me.bboxMin[q], me.positions[i + q]);
                me.bboxMax[q] = std::max(me.bboxMax[q], me.positions[i + q]);
            }
    }
    for (Hardpoint& p : m.points) {
        float x = p.pos[0], y = p.pos[1], z = p.pos[2];
        p.pos[0] = M[0] * x + M[4] * y + M[8] * z + M[12];
        p.pos[1] = M[1] * x + M[5] * y + M[9] * z + M[13];
        p.pos[2] = M[2] * x + M[6] * y + M[10] * z + M[14];
    }
}

} // namespace gt
