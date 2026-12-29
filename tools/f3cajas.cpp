// f3info cajas <Data> [--celda C] [--todas]: formas sin ninguna propiedad de sombreado (BSShader...). El motor del original no
//   tiene con qué pintarlas; aquí salían como cajas lisas sin textura.
//   (nada)      todos los modelos de los BSA que las tienen, y cuántas veces sale cada uno en el juego
//   --ver CARPETA [texto]   pinta cada modelo colocado al que se le quita algo (los que llevan ese texto en la ruta), con ello y
//               sin ello, desde dos lados
//   --celda C   las colocadas en esa celda interior, con su referencia y su sitio (con lo que se carga, no con lo que hay)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "preview.h"
#include "world/cell.h"
#include "world/relief.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
bool bare(const NifShape& s) { return s.propertyTypes.find("Shader") == std::string::npos; }

std::string describe(const NifShape& s) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t v = 0; v + 2 < s.positions.size(); v += 3)
        for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], s.positions[v + k]), hi[k] = std::max(hi[k], s.positions[v + k]);
    char b[400];
    std::snprintf(b, sizeof b, "'%s' %zu vértices, %.0f x %.0f x %.0f [%s] textura '%s'%s", s.name.c_str(), s.positions.size() / 3, hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2],
                  s.propertyTypes.c_str(), s.diffuse.c_str(), s.skinned ? " con piel" : "");
    return b;
}

// El modelo solo, con luz de día, desde un lado
bool draw(const GameData& gd, const std::string& path, float yaw, const std::string& png) {
    std::vector<uint8_t> buf;
    CellScene sc;
    sc.models.emplace_back();
    if (!gd.read(path, buf) || !loadNif(buf.data(), buf.size(), sc.models[0])) return false;
    sc.models[0].fx.reset();  // sin partículas
    sc.modelKeys = {path}, sc.modelRig = {-1}, sc.fxTexture = {{}}, sc.shapeTexture.emplace_back();
    std::vector<Image> imgs;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const NifShape& s : sc.models[0].shapes) {
        sc.shapeTexture[0].push_back(s.diffuse.empty() ? -1 : int(imgs.size()));
        if (!s.diffuse.empty()) {
            sc.textures.push_back(s.diffuse), imgs.emplace_back();
            if (gd.read(s.diffuse, buf)) decodeSceneTexture(s.diffuse, buf, imgs.back(), 256);
        }
        for (size_t v = 0; v + 2 < s.positions.size(); v += 3)
            for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], s.positions[v + k]), hi[k] = std::max(hi[k], s.positions[v + k]);
    }
    Placement p{};
    p.model = 0;
    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
    for (int k = 0; k < 3; ++k) p.center[k] = (lo[k] + hi[k]) / 2, p.radius = std::max(p.radius, hi[k] - lo[k]), sc.ambientG[k] = 0.7f;
    if (sc.models[0].shapes.empty()) p.radius = 100, p.center[0] = p.center[1] = p.center[2] = 0;
    sc.placements.push_back(p);
    PreviewCamera cam;
    cam.heading = yaw, cam.pitch = -0.45f, cam.fovDeg = 70;
    const float d = p.radius * 1.15f;
    cam.pos[0] = p.center[0] - std::sin(yaw) * std::cos(cam.pitch) * d, cam.pos[1] = p.center[1] - std::cos(yaw) * std::cos(cam.pitch) * d, cam.pos[2] = p.center[2] - std::sin(cam.pitch) * d;
    return renderPreview(sc, imgs, cam, 480, 320, png);
}
}  // namespace

int cajasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2];
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !openGameData(esm, dir, gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    size_t inherits = 0, gone = 0;
    if (argc > 4 && std::string(argv[3]) == "--celda") {
        CellScene sc;
        if (!buildCell(esm, gd, argv[4], sc, &err)) return std::printf("%s\n", err.c_str()), 1;
        int n = 0;
        for (const Placement& p : sc.placements)
            if (p.model >= 0)
                for (const NifShape& s : sc.models[size_t(p.model)].shapes)
                    if (bare(s)) ++n, std::printf("  %08X (base %08X %s) %s en (%.0f %.0f %.0f)%s: %s\n", p.refId, p.baseId, esm.byFormId(p.baseId) ? esm.editorId(*esm.byFormId(p.baseId)).c_str() : "?", sc.modelKeys[size_t(p.model)].c_str(),
                                                  p.m[12], p.m[13], p.m[14], p.hidden ? " escondida" : "", describe(s).c_str());
        std::printf("%d formas sin sombreado en %s\n", n, argv[4]);
        return n ? 1 : 0;
    }
    std::map<std::string, int> uses;  // modelo -> referencias
    {
        std::map<uint32_t, std::string> model;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            if (r.type == fourcc("REFR") || r.type == fourcc("ACHR") || r.type == fourcc("ACRE") || r.type == fourcc("LAND") || r.type == fourcc("NAVM") || !esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("MODL") && s.size > 4) { model[r.formId] = "meshes\\" + BsaArchive::normalize(std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size))); break; }
        }
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("REFR") || !esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("NAME") && s.size >= 4) {
                    uint32_t b;
                    std::memcpy(&b, s.data, 4);
                    if (auto it = model.find(b); it != model.end()) ++uses[it->second];
                    break;
                }
        }
    }
    if (argc > 4 && std::string(argv[3]) == "--ver") {
        std::vector<uint8_t> raw;
        for (const auto& [path, n] : uses) {
            NifModel m;
            nifKeepUnshaded = false;
            if ((argc > 5 && path.find(argv[5]) == std::string::npos) || !gd.read(path, raw) || !loadNif(raw.data(), raw.size(), m) || !m.skippedUnshaded) continue;
            const std::string name = std::string(argv[4]) + "/" + path.substr(path.find_last_of('\\') + 1);
            for (int side = 0; side < 2; ++side)
                for (int keep = 1; keep >= 0; --keep) nifKeepUnshaded = keep, draw(gd, path, 0.7f + 3.14159f * float(side), name + (side ? "_2" : "_1") + (keep ? "a.png" : "d.png"));
            std::printf("%s\n", path.c_str());
        }
        return 0;
    }
    size_t files = 0, with = 0;
    std::vector<uint8_t> raw;
    for (const std::string& path : gd.list("meshes\\", ".nif")) {
        NifModel m;
        if (!gd.read(path, raw)) continue;
        ++files;
        NifModel now;
        if (nifKeepUnshaded = false; !loadNif(raw.data(), raw.size(), now)) continue;
        nifKeepUnshaded = true;
        if (!loadNif(raw.data(), raw.size(), m)) continue;
        size_t own = 0;  // las que tienen propiedades, pero ningún sombreador suyo
        for (const NifShape& s : m.shapes) own += bare(s) && !s.propertyTypes.empty();
        gone += now.skippedUnshaded, inherits += own - now.skippedUnshaded;
        bool any = false;
        for (const NifShape& s : m.shapes)
            if (bare(s)) {
                if (!any) std::printf("%4d refs %s (%zu formas)\n", uses.count(path) ? uses.at(path) : 0, path.c_str(), m.shapes.size());
                any = true;
                std::printf("       %s\n", describe(s).c_str());
            }
        with += any;
    }
    std::printf("%zu modelos, %zu con formas sin sombreado; se quitan %zu formas, y %zu heredan el sombreador de un nodo\n", files, with, gone, inherits);
    std::printf("\nLas colocadas, por modelo:\n");
    for (const auto& [path, n] : uses) {
        NifModel m;
        nifKeepUnshaded = false;
        if (!gd.read(path, raw) || !loadNif(raw.data(), raw.size(), m) || !m.skippedUnshaded) continue;
        std::printf("%5d %s: quita %zu, deja %zu\n", n, path.c_str(), m.skippedUnshaded, m.shapes.size());
    }
    return 0;
}
