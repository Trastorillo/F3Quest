// Órdenes de f3info para los exteriores:
//   f3info worlds   <Data>                               espacios de mundo, nº de celdas y límites
//   f3info exterior <Data> <mundo> <x> <y> [radio]       monta las celdas de alrededor y da cifras
//   f3info extrender <Data> <mundo> <x> <y> <salida.png> [giro] [altura extra] [inclinación]
//   f3info lod      <Data> <mundo>                       ficheros de LOD del mundo en los BSA
//   f3info extdoors <Data> <celda interior>              puertas de una celda que llevan al exterior
//   f3info exttrip  <Data> <celda interior>              ida y vuelta por esas puertas: suelo al llegar y puerta de vuelta
//   f3info extnear  <Data> <mundo> <x> <y> <z> [radio]   objetos cerca de un punto (unidades del juego)
//   f3info doorinfo <Data> <celda>                       puertas de la celda, su modelo y sus animaciones
//   f3info doorrender <Data> <celda> <ref> <0-1> <salida.png> [lado] [cerrar]   la puerta a medio abrir
//   f3info partidavista <Data> <segundos> <salida.png> [giro] [inclinación]   partida nueva y lo que ve el jugador
//   f3info nifinfo  <Data> <ruta.nif>...                 formas de un modelo: textura, propiedades, sentido de los triángulos
//   f3info lodcheck <Data> <mundo> <x> <y>               bloques de LOD que se eligen desde esa celda y qué traen
//   f3info lodrender <Data> <mundo> <x> <y> <salida.png> [giro] [altura extra] [inclinación]   solo el LOD
#include <algorithm>
#include <cctype>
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
#include "world/collision.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/nif.h"
#include "preview.h"
#include "script/opcodes.h"
#include "script/quest_runtime.h"
#include "world/quest.h"
#include "world/cell.h"
#include "world/door_anim.h"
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

    // Ida y vuelta por las puertas que dan al exterior, como en las gafas: celda interior -> puerta -> mundo
    // (celdas de alrededor del destino, suelo en el punto de llegada) -> la puerta del otro lado -> de vuelta dentro.
    if (cmd == "exttrip") {
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        const std::string from = argv[3];
        CellScene sc;
        if (!buildCell(esm, gd, from, sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        int fails = 0, tested = 0;
        // Suelo como en las gafas (ExteriorView::move): objetos de la celda y sus vecinas, y el terreno
        auto exteriorGround = [&](const Worldspace& ws, LandTextures& tex, const float p[3],
                                  std::vector<std::unique_ptr<ExteriorCell>>& cells, float& ground) {
            int cx = cellCoord(p[0]), cy = cellCoord(p[1]);
            bool has = false;
            ground = -1e30f;
            for (int oy = -1; oy <= 1; ++oy)
                for (int ox = -1; ox <= 1; ++ox) {
                    auto c = std::make_unique<ExteriorCell>();
                    if (!buildExteriorCell(esm, gd, ws, tex, cx + ox, cy + oy, true, *c, &err)) continue;
                    CollisionWorld cw;
                    cw.build(c->scene);
                    if (c->terrainPlacement >= 0) cw.setEnabled(c->terrainPlacement, false);
                    float g;
                    if (cw.groundHeight(p[0], p[1], p[2] + 56.0f, p[2] - 4096.0f, g) && g > ground) { ground = g; has = true; }
                    if (ox == 0 && oy == 0 && c->hasLand) {
                        float h = c->terrain.heightAt(p[0], p[1]);
                        if (h <= p[2] + 56.0f && h > ground) { ground = h; has = true; }
                    }
                    cells.push_back(std::move(c));
                }
            return has;
        };
        for (const Door& d : sc.doors) {
            if (!d.teleport) continue;
            if (d.destInterior) {
                std::printf("%08X '%s' -> interior %s (no se prueba aquí)\n", d.refId, d.name.c_str(), d.destCell.c_str());
                continue;
            }
            ++tested;
            Worldspace ws;
            if (!d.destWorld || !ws.open(esm, d.destWorld, &err)) {
                std::printf("%08X '%s' -> exterior sin mundo: FALLO (%s)\n", d.refId, d.name.c_str(), err.c_str());
                ++fails;
                continue;
            }
            LandTextures tex(esm, gd);
            std::vector<std::unique_ptr<ExteriorCell>> cells;
            float ground = 0;
            bool has = exteriorGround(ws, tex, d.destPos, cells, ground);
            const Worldspace::CellInfo* ci = ws.cell(cellCoord(d.destPos[0]), cellCoord(d.destPos[1]));
            std::printf("%08X '%s' -> %s celda %d,%d (CELL %08X) en (%.0f, %.0f, %.0f), giro %.0f grados\n", d.refId,
                        d.name.c_str(), ws.editorId().c_str(), cellCoord(d.destPos[0]), cellCoord(d.destPos[1]),
                        ci && ci->cell ? ci->cell->formId : 0u, d.destPos[0], d.destPos[1], d.destPos[2], d.destRot[2] * 57.2958f);
            if (!has || std::fabs(ground - d.destPos[2]) > 128.0f) {
                std::printf("  suelo: %s%.0f  FALLO (lejos del punto de llegada)\n", has ? "" : "NADA ", has ? ground : 0.0f);
                ++fails;
            } else {
                std::printf("  suelo a %.0f (%+.0f): el jugador cae %.0f y queda de pie\n", ground, ground - d.destPos[2],
                            std::max(0.0f, d.destPos[2] - ground));
            }
            // La puerta del otro lado (XTEL de esta puerta) tiene que estar entre las celdas montadas y llevar de vuelta
            const Door* back = nullptr;
            for (const auto& c : cells)
                for (const Door& e : c->scene.doors)
                    if (e.refId == d.destRef) back = &e;
            if (!back) {
                std::printf("  puerta de vuelta %08X: no está en las celdas de alrededor  FALLO\n", d.destRef);
                ++fails;
                continue;
            }
            bool returns = back->teleport && back->destInterior &&
                           BsaArchive::normalize(back->destCell) == BsaArchive::normalize(from);
            std::printf("  puerta de vuelta %08X '%s' en (%.0f, %.0f, %.0f) -> %s %s\n", back->refId, back->name.c_str(),
                        back->pos[0], back->pos[1], back->pos[2], back->destCell.empty() ? "?" : back->destCell.c_str(),
                        returns ? "" : " FALLO (no lleva a la celda de partida)");
            if (!returns) { ++fails; continue; }
            // De vuelta dentro: suelo en el punto de llegada de la celda interior
            CollisionWorld icw;
            icw.build(sc);
            float g;
            if (icw.groundHeight(back->destPos[0], back->destPos[1], back->destPos[2] + 64.0f, back->destPos[2] - 512.0f, g))
                std::printf("  dentro: aparece en (%.0f, %.0f, %.0f), suelo a %.0f\n", back->destPos[0], back->destPos[1],
                            back->destPos[2], g);
            else {
                std::printf("  dentro: aparece en (%.0f, %.0f, %.0f) SIN suelo  FALLO\n", back->destPos[0], back->destPos[1],
                            back->destPos[2]);
                ++fails;
            }
        }
        std::printf("%d puertas al exterior probadas, %d fallos\n", tested, fails);
        return fails ? 1 : 0;
    }

    if (cmd == "doorinfo") {
        // Modelos de las puertas de una celda y los bloques de animación que traen dentro
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        CellScene sc;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        std::map<std::string, int> seen;
        // Otros objetos con "door" o "gear" en el modelo que no son puertas (activadores: la del Refugio)
        for (const Placement& p : sc.placements) {
            const std::string& k = sc.modelKeys[size_t(p.model)];
            bool isDoor = false;
            for (const Door& d : sc.doors) isDoor |= d.refId == p.refId;
            if (!isDoor && (k.find("door") != std::string::npos || k.find("gear") != std::string::npos)) {
                const Record* b = esm.byFormId(p.baseId);
                std::printf("(no es puerta) %08X base %08X %s %s %s\n", p.refId, p.baseId,
                            b ? fourccStr(b->type).c_str() : "?", b ? esm.editorId(*b).c_str() : "", k.c_str());
                std::vector<uint8_t> bytes;
                NifSequences seqs;
                if (gd.read(k, bytes) && loadNifSequences(bytes.data(), bytes.size(), seqs))
                    for (const auto& q : seqs.sequences)
                        std::printf("      secuencia '%s' %.2f s, %zu pistas\n", q.name.c_str(), q.anim.duration,
                                    q.anim.tracks.size());
            }
        }
        for (const Door& d : sc.doors) {
            std::string key = d.placement >= 0 ? sc.modelKeys[size_t(sc.placements[size_t(d.placement)].model)] : "";
            std::printf("%08X base %08X %s '%s' %s\n", d.refId, d.baseId, d.teleport ? "[destino]" : "[en el sitio]",
                        d.name.c_str(), key.c_str());
            if (d.placement >= 0) {
                const Placement& p = sc.placements[size_t(d.placement)];
                std::printf("      centro (%.0f, %.0f, %.0f), radio %.0f\n", p.center[0], p.center[1], p.center[2], p.radius);
            }
            if (key.empty() || seen[key]++) continue;
            std::vector<uint8_t> bytes;
            std::string dump;
            if (!gd.read(key, bytes) || !dumpNifBlocks(bytes.data(), bytes.size(), "", dump)) continue;
            std::map<std::string, int> types;
            for (size_t pos = 0; (pos = dump.find("bloque ", pos)) != std::string::npos; ++pos) {
                size_t a = dump.find(' ', pos + 7) + 1, b = dump.find(' ', a);
                std::string t = dump.substr(a, b - a);
                if (t.find("Controller") != std::string::npos || t.find("Sequence") != std::string::npos ||
                    t.find("Interpolator") != std::string::npos || t.find("Data") != std::string::npos ||
                    t.find("Palette") != std::string::npos)
                    ++types[t];
            }
            for (auto& [t, n] : types) std::printf("      %s x%d\n", t.c_str(), n);
            NifModel m;
            NifSequences seqs;
            if (loadNif(bytes.data(), bytes.size(), m) && loadNifSequences(bytes.data(), bytes.size(), seqs)) {
                for (const auto& s : seqs.sequences) {
                    std::printf("      secuencia '%s' %.2f s, %zu pistas:", s.name.c_str(), s.anim.duration, s.anim.tracks.size());
                    for (const auto& t : s.anim.tracks)
                        std::printf(" %s%s", t.node.c_str(), m.findNode(t.node) < 0 ? "(?)" : "");
                    std::printf("\n");
                }
            }
        }
        return 0;
    }

    if (cmd == "partidavista") {
        // f3info partidavista <Data> <segundos> <salida.png> [giro]: partida nueva sobre Vault101d con Enable,
        // Disable y MoveTo hechos de verdad en la escena (como en las gafas), y la vista del jugador al final
        if (argc < 5) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        QuestDb db;
        if (!db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        CellScene sc;
        if (!buildCell(esm, gd, "Vault101d", sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        struct World : WorldHost {
            const EsmFile& esm;
            CellScene& sc;
            std::map<uint32_t, bool> enabled;
            float player[3] = {0, 0, 0}, yaw = 0;
            World(const EsmFile& e, CellScene& s) : esm(e), sc(s) {}
            int placementOf(uint32_t ref) {
                for (size_t i = 0; i < sc.placements.size(); ++i)
                    if (sc.placements[i].refId == ref) return int(i);
                return -1;
            }
            bool refEnabled(uint32_t ref, int depth = 0) {
                auto it = enabled.find(ref);
                if (it != enabled.end()) return it->second;
                int pi = placementOf(ref);
                if (pi < 0 || depth > 16) return true;
                const Placement& p = sc.placements[size_t(pi)];
                if (p.flagDisabled) return false;
                if (!p.enableParent) return true;
                bool pe = refEnabled(p.enableParent, depth + 1);
                return p.enableOpposite ? !pe : pe;
            }
            bool markerPose(uint32_t id, float pos[3], float& rz) {
                const Record* r = esm.byFormId(id);
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (!r || !esm.subRecords(*r, subs, scratch)) return false;
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("DATA") && s.size >= 24) {
                        std::memcpy(pos, s.data, 12);
                        std::memcpy(&rz, s.data + 20, 4);
                        return true;
                    }
                return false;
            }
            double call(const ScriptCall& c) override {
                const char* n = opcodeName(c.op);
                std::string name = n ? n : "";
                if (name == "Enable" || name == "Disable") {
                    enabled[c.target] = name == "Enable";
                    for (Placement& p : sc.placements) p.hidden = p.disabled = !refEnabled(p.refId);
                    std::printf("    %s %08X\n", name.c_str(), c.target);
                } else if (name == "MoveTo" && !c.args.empty()) {
                    float pos[3], rz = 0;
                    if (!markerPose(c.args[0].form, pos, rz)) return 0;
                    if (c.target == QuestRuntime::kPlayerRef) {
                        std::memcpy(player, pos, 12);
                        yaw = rz;
                        std::printf("    jugador a (%.0f, %.0f, %.0f)\n", pos[0], pos[1], pos[2]);
                    } else if (int pi = placementOf(c.target); pi >= 0) {
                        for (int i = 0; i < 3; ++i) sc.placements[size_t(pi)].m[12 + i] = pos[i];
                    }
                }
                return name == "GetButtonPressed" ? -1 : 0;
            }
        } world(esm, sc);
        QuestRuntime rt(esm, db, &world);
        rt.log = [](const std::string& s) {
            if (s.rfind("StartQuest", 0) != 0) std::printf("%s\n", s.c_str());
        };
        rt.newGame();
        if (const Quest* q = db.questByEdid("CG00")) {
            rt.startQuest(q->formId);
            rt.runMenuMode();
        }
        float total = float(std::atof(argv[3]));
        for (float t = 0; t < total; t += 0.05f) rt.tick(0.05f);
        size_t hidden = 0;
        for (const Placement& p : sc.placements) hidden += p.hidden;
        std::printf("ocultas al final: %zu de %zu\n", hidden, sc.placements.size());
        std::vector<Image> imgs(sc.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < sc.textures.size(); ++i)
            if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
        PreviewCamera cam;
        std::memcpy(cam.pos, world.player, 12);
        cam.pos[2] += 40;  // en la cama: la vista cerca del colchón
        cam.heading = world.yaw + (argc > 5 ? float(std::atof(argv[5])) * 3.14159265f / 180 : 0.0f);
        cam.pitch = argc > 6 ? float(std::atof(argv[6])) * 3.14159265f / 180 : 0.0f;
        if (!renderPreview(sc, imgs, cam, 1280, 720, argv[4])) return 1;
        std::printf("%s\n", argv[4]);
        return 0;
    }

    if (cmd == "doorrender") {
        // f3info doorrender <Data> <celda> <ref hex> <fracción 0-1> <salida.png> [lado: 1 o -1] [cerrar]
        // Pinta la puerta con su animación de abrir (o de cerrar) en ese punto, vista de frente desde 3 m.
        if (argc < 7) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        CellScene sc;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        uint32_t ref = uint32_t(std::strtoul(argv[4], nullptr, 16));
        float frac = float(std::atof(argv[5]));
        float side = argc > 7 ? float(std::atof(argv[7])) : 1.0f;
        bool closing = argc > 8;
        const Door* door = nullptr;
        for (const Door& d : sc.doors)
            if (d.refId == ref) door = &d;
        if (!door || door->placement < 0) { std::fprintf(stderr, "no está esa puerta\n"); return 1; }
        bool reverse = false;
        const KfAnim* anim = DoorAnimator::animFor(sc, door->placement, !closing, &reverse);
        if (!anim) { std::fprintf(stderr, "su modelo no trae animación\n"); return 1; }
        float t = frac * anim->duration;
        if (reverse) t = anim->duration - t;
        std::map<std::string, KfKey> keys;
        anim->sample(anim->start + t, keys);
        Placement& p = sc.placements[size_t(door->placement)];
        NifModel moved = sc.models[size_t(p.model)];
        std::vector<NifXform> delta;
        poseRigidShapes(moved, keys, delta);
        float maxMove = 0;
        for (size_t si = 0; si < moved.shapes.size(); ++si) {
            NifShape& sh = moved.shapes[si];
            for (size_t v = 0; v + 2 < sh.positions.size(); v += 3) {
                float o[3];
                delta[si].apply(&sh.positions[v], o);
                for (int c = 0; c < 3; ++c) maxMove = std::max(maxMove, std::fabs(o[c] - sh.positions[v + c]));
                std::memcpy(&sh.positions[v], o, 12);
            }
            if (!sh.normals.empty())
                for (size_t v = 0; v + 2 < sh.normals.size(); v += 3) {
                    float o[3];
                    delta[si].applyDir(&sh.normals[v], o);
                    std::memcpy(&sh.normals[v], o, 12);
                }
        }
        std::printf("'%s' %.2f s, %s, t = %.2f: lo que más se mueve un vértice: %.0f unidades\n",
                    sc.modelKeys[size_t(p.model)].c_str(), anim->duration, reverse ? "al revés" : "tal cual", t, maxMove);
        sc.models.push_back(std::move(moved));
        sc.shapeTexture.push_back(sc.shapeTexture[size_t(p.model)]);
        sc.modelRig.push_back(-1);
        sc.modelKeys.push_back("puerta movida");
        p.model = int(sc.models.size() - 1);
        std::vector<Image> imgs(sc.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < sc.textures.size(); ++i)
            if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
        // Cámara a 3 m por delante (eje Y local de la puerta), a la altura de los ojos, mirándola
        float fy[3] = {p.m[4] * side, p.m[5] * side, 0};
        float n = std::sqrt(fy[0] * fy[0] + fy[1] * fy[1]);
        if (n < 1e-4f) { fy[0] = 0; fy[1] = side; n = 1; }
        fy[0] /= n; fy[1] /= n;
        PreviewCamera cam;
        cam.pos[0] = p.center[0] + fy[0] * 210;
        cam.pos[1] = p.center[1] + fy[1] * 210;
        cam.pos[2] = p.center[2] + 20;
        cam.heading = std::atan2(-fy[0], -fy[1]);
        cam.fovDeg = 80;
        if (!renderPreview(sc, imgs, cam, 960, 720, argv[6])) { std::fprintf(stderr, "no se pudo escribir\n"); return 1; }
        std::printf("%s\n", argv[6]);
        return 0;
    }

    if (cmd == "nifinfo") {
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        std::vector<uint8_t> bytes;
        for (int a = 3; a < argc; ++a) {
            std::string path = BsaArchive::normalize(argv[a]);
            if (path.rfind("meshes\\", 0) != 0) path = "meshes\\" + path;
            NifModel m;
            if (!gd.read(path, bytes) || !loadNif(bytes.data(), bytes.size(), m, &err)) {
                std::printf("%s: no se pudo leer (%s)\n", path.c_str(), err.c_str());
                continue;
            }
            std::printf("%s: %zu formas, %zu nodos\n", path.c_str(), m.shapes.size(), m.nodes.size());
            for (size_t i = 0; i < m.shapes.size(); ++i) {
                const NifShape& sh = m.shapes[i];
                // Triángulos cuyo sentido (antihorario) coincide con las normales de sus vértices; y los que miran abajo
                size_t agree = 0, down = 0, nt = sh.indices.size() / 3;
                for (size_t t = 0; t < nt; ++t) {
                    const float* A = &sh.positions[sh.indices[t * 3] * 3];
                    const float* B = &sh.positions[sh.indices[t * 3 + 1] * 3];
                    const float* C = &sh.positions[sh.indices[t * 3 + 2] * 3];
                    float u[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, v[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
                    float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                    if (n[2] < 0) ++down;
                    if (!sh.normals.empty()) {
                        const float* N = &sh.normals[sh.indices[t * 3] * 3];
                        if (n[0] * N[0] + n[1] * N[1] + n[2] * N[2] > 0) ++agree;
                    }
                }
                // Alfa de los colores de vértice (mínimo y media): si es bajo, el recorte puede tirar caras enteras
                unsigned aMin = 255, aSum = 0, nc = unsigned(sh.colors.size() / 4);
                for (unsigned k = 0; k < nc; ++k) {
                    aMin = std::min<unsigned>(aMin, sh.colors[k * 4 + 3]);
                    aSum += sh.colors[k * 4 + 3];
                }
                std::printf("  forma %zu: flags del shader %llx, alfa de vértice min %u media %u%s%s\n", i,
                            (long long)sh.shaderFlags, nc ? aMin : 255, nc ? aSum / nc : 255, nc ? "" : " (sin colores)", sh.mirrored ? ", ESPEJO" : "");
                std::printf("  forma %zu: %zu vértices, %zu triángulos (%zu%% de acuerdo con las normales, %zu%% mirando abajo), "
                            "%s%s%s%s textura '%s' [%s]\n",
                            i, sh.positions.size() / 3, nt, nt ? agree * 100 / nt : 0, nt ? down * 100 / nt : 0,
                            sh.doubleSided ? "dos caras, " : "", sh.alphaBlend ? "mezcla, " : "",
                            sh.alphaTest ? "recorte, " : "", sh.unlit ? "sin luz, " : "", sh.diffuse.c_str(),
                            sh.propertyTypes.c_str());
            }
        }
        return 0;
    }

    if (cmd == "extnear") {
        if (argc < 7) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        float p[3] = {float(std::atof(argv[4])), float(std::atof(argv[5])), float(std::atof(argv[6]))};
        float r = argc > 7 ? float(std::atof(argv[7])) : 1500.0f;
        LandTextures tex(esm, gd);
        ExteriorCell c;
        if (!buildExteriorCell(esm, gd, ws, tex, cellCoord(p[0]), cellCoord(p[1]), true, c, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return 1;
        }
        if (c.hasLand) std::printf("suelo bajo el punto: %.0f\n", c.terrain.heightAt(p[0], p[1]));
        for (size_t i = 0; i < c.scene.placements.size(); ++i) {
            const Placement& pl = c.scene.placements[i];
            float d[3] = {pl.center[0] - p[0], pl.center[1] - p[1], pl.center[2] - p[2]};
            float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dist > r + pl.radius || int(i) == c.terrainPlacement) continue;
            float sc = std::sqrt(pl.m[0] * pl.m[0] + pl.m[1] * pl.m[1] + pl.m[2] * pl.m[2]);
            float ground = c.hasLand ? c.terrain.heightAt(pl.m[12], pl.m[13]) : 0.0f;
            std::printf("  %-60s origen (%.0f, %.0f, %.0f) %+.0f sobre el suelo, escala %.2f, radio %.0f, a %.0f\n",
                        c.scene.modelKeys[size_t(pl.model)].c_str(), pl.m[12], pl.m[13], pl.m[14], pl.m[14] - ground, sc,
                        pl.radius, dist);
        }
        return 0;
    }

    // Comprueba el orden de los giros de las referencias: con cada convención, cuánto se separan del terreno los
    // vértices de las carreteras (que van pegadas al suelo). La buena debería dar el error más pequeño.
    if (cmd == "rotcheck") {
        if (argc < 6) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        int cx0 = std::atoi(argv[4]), cy0 = std::atoi(argv[5]);
        int rad = argc > 6 ? std::atoi(argv[6]) : 1;
        LandTextures tex(esm, gd);
        // 0: Rz·Ry·Rx, 1: Rx·Ry·Rz (la de refMatrix); con ángulos negados (a) o tal cual (b)
        const char* names[4] = {"Rz*Ry*Rx -a", "Rx*Ry*Rz -a", "Rz*Ry*Rx +a", "Rx*Ry*Rz +a"};
        double total[4] = {0, 0, 0, 0};
        size_t refsUsed = 0;
        auto mul = [](const float a[9], const float b[9], float o[9]) {
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) o[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
        };
        for (int cy = cy0 - rad; cy <= cy0 + rad; ++cy)
            for (int cx = cx0 - rad; cx <= cx0 + rad; ++cx) {
                ExteriorCell c;
                if (!buildExteriorCell(esm, gd, ws, tex, cx, cy, true, c, &err) || !c.hasLand) continue;
                for (size_t i = 0; i < c.scene.placements.size(); ++i) {
                    const Placement& pl = c.scene.placements[i];
                    if (int(i) == c.terrainPlacement || !pl.refId) continue;
                    const std::string& key = c.scene.modelKeys[size_t(pl.model)];
                    if (key.find("road") == std::string::npos) continue;
                    const Record* ref = esm.byFormId(pl.refId);
                    if (!ref) continue;
                    std::vector<SubRecord> subs;
                    std::vector<uint8_t> scratch;
                    if (!esm.subRecords(*ref, subs, scratch)) continue;
                    float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0}, scale = 1;
                    for (const SubRecord& sr : subs) {
                        if (sr.type == fourcc("DATA") && sr.size >= 24) {
                            std::memcpy(pos, sr.data, 12);
                            std::memcpy(rot, sr.data + 12, 12);
                        } else if (sr.type == fourcc("XSCL") && sr.size >= 4) {
                            std::memcpy(&scale, sr.data, 4);
                        }
                    }
                    if (std::fabs(rot[0]) < 0.03f && std::fabs(rot[1]) < 0.03f) continue;  // sin inclinación no distingue
                    const NifModel& nm = c.scene.models[size_t(pl.model)];
                    double err4[4];
                    size_t nv = 0;
                    for (int v = 0; v < 4; ++v) {
                        float sgn = v < 2 ? -1.0f : 1.0f;
                        float ax = sgn * rot[0], ay = sgn * rot[1], az = sgn * rot[2];
                        float X[9] = {1, 0, 0, 0, std::cos(ax), -std::sin(ax), 0, std::sin(ax), std::cos(ax)};
                        float Y[9] = {std::cos(ay), 0, std::sin(ay), 0, 1, 0, -std::sin(ay), 0, std::cos(ay)};
                        float Z[9] = {std::cos(az), -std::sin(az), 0, std::sin(az), std::cos(az), 0, 0, 0, 1};
                        float t[9], R[9];
                        if (v % 2 == 0) { mul(Z, Y, t); mul(t, X, R); }
                        else { mul(X, Y, t); mul(t, Z, R); }
                        double e = 0;
                        nv = 0;
                        for (const NifShape& sh : nm.shapes) {
                            std::string d = sh.diffuse;
                            for (char& ch : d) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                            if (d.find("road") == std::string::npos) continue;
                            for (size_t k = 0; k + 2 < sh.positions.size(); k += 3) {
                                const float* q = &sh.positions[k];
                                float w[3];
                                for (int r = 0; r < 3; ++r) w[r] = pos[r] + scale * (R[r * 3] * q[0] + R[r * 3 + 1] * q[1] + R[r * 3 + 2] * q[2]);
                                if (cellCoord(w[0]) != cx || cellCoord(w[1]) != cy) continue;
                                e += std::fabs(w[2] - c.terrain.heightAt(w[0], w[1]));
                                ++nv;
                            }
                        }
                        err4[v] = nv ? e / double(nv) : 0;
                    }
                    if (!nv) continue;
                    ++refsUsed;
                    for (int v = 0; v < 4; ++v) total[v] += err4[v];
                    std::printf("%08X %-50s giro (%.3f, %.3f, %.3f): %.0f / %.0f / %.0f / %.0f\n", pl.refId, key.c_str(),
                                rot[0], rot[1], rot[2], err4[0], err4[1], err4[2], err4[3]);
                }
            }
        std::printf("\n%zu carreteras inclinadas. Separación media del terreno con cada convención:\n", refsUsed);
        for (int v = 0; v < 4; ++v) std::printf("  %-14s %.1f\n", names[v], refsUsed ? total[v] / double(refsUsed) : 0.0);
        return 0;
    }

    // Suelo en un punto como lo ve el jugador en las gafas: colisión de la celda y de sus 8 vecinas (sin terreno),
    // y además, objeto a objeto, qué formas cruza una línea vertical en (x, y) y si cuentan para chocar.
    if (cmd == "extground") {
        if (argc < 7) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        float x = float(std::atof(argv[4])), y = float(std::atof(argv[5])), z = float(std::atof(argv[6]));
        LandTextures tex(esm, gd);
        int cx = cellCoord(x), cy = cellCoord(y);
        for (int oy = -1; oy <= 1; ++oy)
            for (int ox = -1; ox <= 1; ++ox) {
                ExteriorCell c;
                if (!buildExteriorCell(esm, gd, ws, tex, cx + ox, cy + oy, true, c, &err)) continue;
                if (ox == 0 && oy == 0 && c.hasLand) std::printf("terreno en el punto: %.0f\n", c.terrain.heightAt(x, y));
                CollisionWorld cw;
                cw.build(c.scene);
                if (c.terrainPlacement >= 0) cw.setEnabled(c.terrainPlacement, false);
                float g;
                bool has = cw.groundHeight(x, y, z + 56.0f, z - 4096.0f, g);
                std::printf("celda %d,%d: %zu triángulos de colisión; suelo de objetos bajo z+56: %s%.0f\n", cx + ox, cy + oy,
                            cw.triangleCount(), has ? "" : "NADA ", has ? g : 0.0f);
                for (size_t pi = 0; pi < c.scene.placements.size(); ++pi) {
                    const Placement& pl = c.scene.placements[pi];
                    if (int(pi) == c.terrainPlacement) continue;
                    const NifModel& nm = c.scene.models[size_t(pl.model)];
                    for (size_t si = 0; si < nm.shapes.size(); ++si) {
                        const NifShape& sh = nm.shapes[si];
                        for (size_t t = 0; t + 2 < sh.indices.size(); t += 3) {
                            float w[3][3];
                            for (int k = 0; k < 3; ++k) {
                                const float* q = &sh.positions[sh.indices[t + k] * 3];
                                for (int r = 0; r < 3; ++r)
                                    w[k][r] = pl.m[r] * q[0] + pl.m[4 + r] * q[1] + pl.m[8 + r] * q[2] + pl.m[12 + r];
                            }
                            float v0x = w[1][0] - w[0][0], v0y = w[1][1] - w[0][1], v1x = w[2][0] - w[0][0], v1y = w[2][1] - w[0][1];
                            float v2x = x - w[0][0], v2y = y - w[0][1];
                            float den = v0x * v1y - v1x * v0y;
                            if (std::fabs(den) < 1e-6f) continue;
                            float u = (v2x * v1y - v1x * v2y) / den, v = (v0x * v2y - v2x * v0y) / den;
                            if (u < 0 || v < 0 || u + v > 1) continue;
                            float h = w[0][2] + u * (w[1][2] - w[0][2]) + v * (w[2][2] - w[0][2]);
                            bool skipped = sh.unlit || (sh.alphaBlend && !sh.alphaTest);
                            std::printf("    %s forma %zu ('%s'%s%s%s): cruza a z=%.0f%s\n", c.scene.modelKeys[size_t(pl.model)].c_str(), si,
                                        sh.diffuse.c_str(), sh.alphaTest ? ", recorte" : "", sh.alphaBlend ? ", mezcla" : "",
                                        sh.unlit ? ", sin luz" : "", h, skipped ? " (NO choca)" : "");
                        }
                    }
                }
            }
        return 0;
    }

    if (cmd == "lodcheck" || cmd == "lodrender") {
        if (argc < 6 || (cmd == "lodrender" && argc < 7)) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        int cx = std::atoi(argv[4]), cy = std::atoi(argv[5]);
        // Los mismos radios que las gafas (android/exterior_gl.h)
        std::vector<LodBlockId> ids = selectLod(gd, ws.editorId(), cx, cy, 40, 12, 4, 2);
        std::map<int, size_t> perLevel;
        size_t tris = 0, objBlocks = 0, failed = 0;
        std::map<std::string, size_t> missing;
        CellScene all;
        bool first = true;
        float zSum = 0;
        size_t zN = 0;
        for (const LodBlockId& id : ids) {
            ExteriorCell c;
            std::string e;
            if (!buildLodBlock(gd, ws.editorId(), id, c, &e)) {
                std::printf("  fallo %s nivel %d x%d y%d: %s\n", id.kind == ExteriorKind::LodTerrain ? "terreno" : "edificios",
                            id.level, id.x, id.y, e.c_str());
                ++failed;
                continue;
            }
            if (id.kind == ExteriorKind::LodTerrain) perLevel[id.level]++;
            else ++objBlocks;
            for (const auto& m : c.scene.models)
                for (const auto& sh : m.shapes) {
                    tris += sh.indices.size() / 3;
                    if (id.kind == ExteriorKind::LodTerrain)
                        for (size_t k = 2; k < sh.positions.size(); k += 3) { zSum += sh.positions[k]; ++zN; }
                }
            for (const auto& t : c.scene.textures)
                if (!gd.exists(t)) missing[t]++;
            if (cmd == "lodrender") {
                if (first) { all = std::move(c.scene); first = false; }
                else mergeScene(all, std::move(c.scene));
            }
        }
        std::printf("%zu bloques desde %d,%d: terreno", ids.size(), cx, cy);
        for (auto& [l, n] : perLevel) std::printf(" nivel %d: %zu,", l, n);
        std::printf(" edificios: %zu; %zu fallidos; %zu triángulos; altura media del terreno %.0f; %.1f s\n", objBlocks,
                    failed, tris, zN ? zSum / float(zN) : 0.0f, secs());
        for (auto& [t, n] : missing) std::printf("  textura que falta: %s\n", t.c_str());
        if (cmd == "lodcheck") return 0;
        exteriorDaylight(all);
        std::vector<Image> imgs(all.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < all.textures.size(); ++i)
            if (gd.read(all.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
        PreviewCamera cam;
        cam.pos[0] = (float(cx) + 0.5f) * kExteriorCellSize;
        cam.pos[1] = (float(cy) + 0.5f) * kExteriorCellSize;
        // Sin terreno de detalle: la altura se saca del LAND de la celda si lo hay
        LandTextures tex(esm, gd);
        TerrainChunk t;
        cam.pos[2] = buildTerrain(esm, ws, cx, cy, tex, t) ? t.heightAt(cam.pos[0], cam.pos[1]) : (zN ? zSum / float(zN) : 0.0f);
        cam.pos[2] += 112 + (argc > 8 ? float(std::atof(argv[8])) : 0.0f);
        cam.heading = argc > 7 ? float(std::atof(argv[7])) * 3.14159265f / 180 : 0.0f;
        if (argc > 9) cam.pitch = float(std::atof(argv[9])) * 3.14159265f / 180;
        if (!renderPreview(all, imgs, cam, 1280, 720, argv[6])) { std::fprintf(stderr, "no se pudo escribir\n"); return 1; }
        std::printf("%s (%.1f s)\n", argv[6], secs());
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
