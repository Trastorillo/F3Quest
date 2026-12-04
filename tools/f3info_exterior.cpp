// Órdenes de f3info para los exteriores:
//   f3info worlds   <Data>                               espacios de mundo, nº de celdas y límites
//   f3info exterior <Data> <mundo> <x> <y> [radio]       monta las celdas de alrededor y da cifras
//   f3info extrender <Data> <mundo> <x> <y> <salida.png> [giro] [altura extra] [inclinación]
//   f3info lod      <Data> <mundo>                       ficheros de LOD del mundo en los BSA
//   f3info extdoors <Data> <celda interior>              puertas de una celda que llevan al exterior
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "preview.h"
#include "world/cell.h"
#include "world/exterior.h"

using namespace f3;

namespace {

bool openData(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
        gd.addArchive(std::move(a));
    }
    return true;
}

// Junta varias escenas en una (para la vista previa, que pinta una sola)
void mergeScene(CellScene& dst, CellScene&& src) {
    int modelBase = int(dst.models.size()), texBase = int(dst.textures.size()), lightBase = int(dst.lights.size());
    for (auto& m : src.models) dst.models.push_back(std::move(m));
    for (auto& t : src.textures) dst.textures.push_back(std::move(t));
    for (auto st : src.shapeTexture) {
        for (int& t : st)
            if (t >= 0) t += texBase;
        dst.shapeTexture.push_back(std::move(st));
    }
    for (size_t i = 0; i < src.modelRig.size(); ++i) dst.modelRig.push_back(-1);  // la vista previa no anima
    for (auto& l : src.lights) dst.lights.push_back(l);
    for (Placement p : src.placements) {
        p.model += modelBase;
        for (int i = 0; i < p.lightCount; ++i) p.lights[i] += lightBase;
        dst.placements.push_back(p);
    }
}

}  // namespace

int exteriorCommand(const std::string& cmd, int argc, char** argv) {
    auto t0 = std::chrono::steady_clock::now();
    auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    std::string err;

    if (cmd == "worlds") {
        if (argc < 3) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("WRLD")) continue;
            Worldspace ws;
            if (!ws.open(esm, r.formId, &err)) {
                std::printf("%08X %-28s (%s)\n", r.formId, esm.editorId(r).c_str(), err.c_str());
                continue;
            }
            int x0, y0, x1, y1;
            ws.bounds(x0, y0, x1, y1);
            size_t land = 0;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                    if (const auto* c = ws.cell(x, y); c && c->land) ++land;
            std::printf("%08X %-28s %6zu celdas (%zu con terreno), x %d..%d, y %d..%d, %zu persistentes, "
                        "suelo %.0f, agua %.0f\n",
                        r.formId, ws.editorId().c_str(), ws.cellCount(), land, x0, x1, y0, y1, ws.persistentRefs(),
                        ws.defaultLandHeight(), ws.defaultWaterHeight());
        }
        std::printf("%.1f s\n", secs());
        return 0;
    }

    if (cmd == "lod") {
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        std::string w = BsaArchive::normalize(argv[3]);
        for (const char* pre : {"meshes\\landscape\\lod\\", "textures\\landscape\\lod\\"}) {
            std::vector<std::string> all = gd.list(std::string(pre) + w + "\\", "");
            std::printf("%s%s\\: %zu ficheros\n", pre, w.c_str(), all.size());
            for (size_t i = 0; i < all.size() && i < 40; ++i) std::printf("  %s\n", all[i].c_str());
        }
        return 0;
    }

    if (cmd == "extdoors") {
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        CellScene sc;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        for (const Door& d : sc.doors) {
            if (!d.teleport || d.destInterior) continue;
            const Record* w = esm.byFormId(d.destWorld);
            std::printf("%08X '%s' -> mundo %s, celda %d,%d, en (%.0f, %.0f, %.0f)\n", d.refId, d.name.c_str(),
                        w ? esm.editorId(*w).c_str() : "?", cellCoord(d.destPos[0]), cellCoord(d.destPos[1]),
                        d.destPos[0], d.destPos[1], d.destPos[2]);
        }
        return 0;
    }

    if (cmd == "exterior" || cmd == "extrender") {
        if (argc < 6 || (cmd == "extrender" && argc < 7)) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        double tIndex = secs();
        int cx = std::atoi(argv[4]), cy = std::atoi(argv[5]);
        int radius = cmd == "exterior" && argc > 6 ? std::atoi(argv[6]) : 1;
        LandTextures tex(esm, gd);
        std::printf("%s: %zu celdas, índice en %.2f s; textura por defecto del suelo: %s\n", ws.editorId().c_str(),
                    ws.cellCount(), tIndex, tex.defaultPath().empty() ? "(ninguna)" : tex.defaultPath().c_str());
        CellScene all;
        bool firstScene = true;
        size_t placements = 0, models = 0, refs = 0, doors = 0, collTris = 0;
        std::map<std::string, size_t> missing, diag;
        float spawn[3] = {0, 0, 0};
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                int x = cx + dx, y = cy + dy;
                double ts = secs();
                ExteriorCell c;
                if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, c, &err)) {
                    std::printf("  %d,%d: %s\n", x, y, err.c_str());
                    continue;
                }
                c.collision.build(c.scene);
                placeActorsOnGround(c.scene, c.collision);
                const TerrainChunk& t = c.terrain;
                int layers = 0, dropped = 0;
                for (const auto& q : t.quad) { layers += q.layerCount; dropped += q.droppedLayers; }
                std::printf("  %d,%d %-34s terreno %s z %.0f..%.0f, %zu texturas de suelo, %d capas (%d quitadas), "
                            "agua %s %.0f, %zu refs -> %zu colocadas, %zu modelos, %zu puertas, %zu triángulos de "
                            "colisión, %.2f s\n",
                            x, y, c.scene.cellEditorId.c_str(), c.hasLand ? "sí" : "NO", t.minZ, t.maxZ,
                            t.textures.size(), layers, dropped, c.hasWater ? "sí" : "no", c.waterHeight,
                            c.scene.refsTotal, c.scene.placements.size(), c.scene.models.size(), c.scene.doors.size(),
                            c.collision.triangleCount(), secs() - ts);
                if (dx == 0 && dy == 0) std::memcpy(spawn, c.scene.spawn, sizeof(spawn));
                placements += c.scene.placements.size();
                models += c.scene.models.size();
                refs += c.scene.refsTotal;
                doors += c.scene.doors.size();
                collTris += c.collision.triangleCount();
                for (const auto& p : t.textures)
                    if (!gd.exists(p)) missing[p]++;
                for (const auto& p : c.scene.textures)
                    if (!gd.exists(p)) missing[p]++;
                for (auto& [k, n] : c.scene.diagnostics) diag[k.substr(0, k.find(':'))] += n;
                if (cmd == "extrender") {
                    if (firstScene) { all = std::move(c.scene); firstScene = false; }
                    else mergeScene(all, std::move(c.scene));
                }
            }
        std::printf("total: %zu refs, %zu colocadas, %zu modelos (con repetidos entre celdas), %zu puertas, %zu "
                    "triángulos de colisión\n", refs, placements, models, doors, collTris);
        for (auto& [p, n] : missing) std::printf("  textura que falta: %s\n", p.c_str());
        std::puts("resumen de lo que no se pinta:");
        for (auto& [k, n] : diag) std::printf("  %5zu  %s\n", n, k.c_str());
        std::printf("centro: (%.0f, %.0f, %.0f), %.1f s\n", spawn[0], spawn[1], spawn[2], secs());
        if (cmd == "exterior") return 0;

        exteriorDaylight(all);
        std::vector<Image> imgs(all.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < all.textures.size(); ++i)
            if (gd.read(all.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
        PreviewCamera cam;
        std::memcpy(cam.pos, spawn, sizeof(spawn));
        cam.pos[2] += 112 + (argc > 8 ? float(std::atof(argv[8])) : 0.0f);
        cam.heading = argc > 7 ? float(std::atof(argv[7])) * 3.14159265f / 180 : 0.0f;
        if (argc > 9) cam.pitch = float(std::atof(argv[9])) * 3.14159265f / 180;
        if (!renderPreview(all, imgs, cam, 1280, 720, argv[6])) { std::fprintf(stderr, "no se pudo escribir\n"); return 1; }
        std::printf("%s (%.1f s)\n", argv[6], secs());
        return 0;
    }
    return -1;  // no es una orden de exteriores
}
