#include <array>
// Órdenes de f3info para los exteriores:
//   f3info worlds   <Data>                               espacios de mundo, nº de celdas y límites
//   f3info exterior <Data> <mundo> <x> <y> [radio]       monta las celdas de alrededor y da cifras
//   f3info extrender <Data> <mundo> <x> <y> <salida.png> [giro|@x,y,z,rumbo,incl] [altura extra] [inclinación]
//            con --pos x,y,z (ojos, unidades del juego), --radio N y --cielo (el del clima a mediodía) detrás de lo demás
//   f3info extsuelo <Data> [mundo]                       celdas con objetos y sin suelo, escalones entre celdas; con
//                                                        mundo, además, qué referencias no se pintan y por qué
//   f3info lod      <Data> <mundo>                       ficheros de LOD del mundo en los BSA
//   f3info extdoors <Data> <celda interior>              puertas de una celda que llevan al exterior
//   f3info exttrip  <Data> <celda interior>              ida y vuelta por esas puertas: suelo al llegar y puerta de vuelta
//   f3info extnear  <Data> <mundo> <x> <y> <z> [radio]   objetos cerca de un punto (unidades del juego)
//   f3info doorinfo <Data> <celda>                       puertas de la celda, su modelo y sus animaciones
//   f3info doorrender <Data> <celda> <ref> <0-1> <salida.png> [lado] [cerrar]   la puerta a medio abrir
//   f3info nifinfo  <Data> <ruta.nif>...                 formas de un modelo: textura, propiedades, sentido de los triángulos
//   f3info imagen <Data> <celda|IMGS>...                  imagen (IMGS) de celdas interiores, como la aplica el visor
//   f3info lodcheck <Data> <mundo> <x> <y> [apocalipsis] bloques de LOD que se eligen desde esa celda y qué traen
//                                                        (apocalipsis: Megatón vuela y vuelven los que cambian)
//   f3info lodrender <Data> <mundo> <x> <y> <salida.png> [giro] [altura extra] [inclinación]   solo el LOD
#include <algorithm>
#include <cctype>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "world/new_year.h"
#include "world/new_year_decor.h"
#include "world/sun_shadow.h"
#include "world/fx.h"
#include "world/halo.h"
#include "world/collision.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "preview.h"
#include "world/cell.h"
#include "world/actor.h"
#include "world/door_anim.h"
#include "world/exterior.h"
#include "world/spot.h"
#include "world/relief.h"
#include "world/weather.h"

using namespace f3;
void layPlacedDead(const EsmFile& esm, const GameData& gd, CellScene& sc);  // tools/f3muertos.cpp

namespace {

bool openData(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (!a->open(dir + "/" + n, &err)) {
                std::fprintf(stderr, "error: %s\n", err.c_str());
                if (n.rfind("Fallout - ", 0) == 0) return false;
                continue;  // un DLC sin sus archivos: se sigue sin él
            }
            gd.addArchive(std::move(a));
        }
    if (const char* own = std::getenv("F3_TEXTURAS"); own && *own && !openOwnTextures(gd.own, own)) std::fprintf(stderr, "sin texturas en %s\n", own);
    return true;
}

// Junta varias escenas en una (para la vista previa, que pinta una sola)
void mergeScene(CellScene& dst, CellScene&& src) {
    int modelBase = int(dst.models.size()), texBase = int(dst.textures.size()), lightBase = int(dst.lights.size());
    dst.modelKeys.resize(dst.models.size()), src.modelKeys.resize(src.models.size());
    for (auto& k : src.modelKeys) dst.modelKeys.push_back(std::move(k));
    for (auto& m : src.models) dst.models.push_back(std::move(m));
    for (auto& t : src.textures) dst.textures.push_back(std::move(t));
    for (auto st : src.shapeTexture) {
        for (int& t : st)
            if (t >= 0) t += texBase;
        dst.shapeTexture.push_back(std::move(st));
    }
    dst.fxTexture.resize(size_t(modelBase));
    for (auto ft : src.fxTexture) {
        for (int& t : ft)
            if (t >= 0) t += texBase;
        dst.fxTexture.push_back(std::move(ft));
    }
    dst.fxTexture.resize(dst.models.size());
    for (size_t i = 0; i < src.modelRig.size(); ++i) dst.modelRig.push_back(-1);  // la vista previa no anima
    for (auto& l : src.lights) dst.lights.push_back(l);
    for (SpotLight s : src.spots) {
        if (s.source >= 0) s.source += int(dst.placements.size());
        dst.spots.push_back(s);
    }
    for (Placement p : src.placements) {
        p.model += modelBase;
        for (int i = 0; i < p.lightCount; ++i) p.lights[i] += lightBase;
        dst.placements.push_back(p);
    }
}

}  // namespace

void addWhale(CellScene& scene, float t, int digit, const float eye[3], float yaw);  // tools/f3ballena.cpp
Image paintedWhale();

// Para f3cine.cpp
bool cineData(const std::string& dir, EsmFile& esm, GameData& gd) { return openData(dir, esm, gd); }
void cineMerge(CellScene& dst, CellScene&& src) {  // con los esqueletos, que mergeScene no lleva
    const size_t models = dst.models.size(), rigs = dst.rigs.size();
    dst.modelRig.resize(models, -1);
    const std::vector<int> rig = src.modelRig;
    for (auto& r : src.rigs) dst.rigs.push_back(std::move(r));
    mergeScene(dst, std::move(src));
    for (size_t i = 0; i < rig.size(); ++i)
        if (rig[i] >= 0) dst.modelRig[models + i] = rig[i] + int(rigs);
}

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

    if (cmd == "extsuelo") {
        if (argc < 3) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        LandTextures tex(esm, gd);
        const std::string only = argc > 3 ? argv[3] : "";
        int bad = 0;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("WRLD") || (!only.empty() && esm.editorId(r) != only)) continue;
            Worldspace ws;
            // Sin mundo: solo los que comparten terreno (los demás no cambian)
            const double t0open = secs();
            if (!ws.open(esm, r.formId, &err) || (only.empty() && !ws.landParent())) continue;
            const double tOpen = secs() - t0open;
            int x0, y0, x1, y1;
            ws.bounds(x0, y0, x1, y1);
            size_t land = 0, noLand = 0, cells = 0;
            float step = 0, minZ = 1e9f, maxZ = -1e9f;
            std::map<std::pair<int, int>, std::unique_ptr<TerrainChunk>> t;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const auto* c = ws.cell(x, y);
                    if (!c || (!c->cell && c->refs.empty())) continue;
                    ++cells;
                    auto tc = std::make_unique<TerrainChunk>();
                    if (!buildTerrain(esm, ws, x, y, tex, *tc, nullptr)) {
                        if (!c->refs.empty()) { ++noLand; std::printf("    %d,%d: %zu refs y sin suelo\n", x, y, c->refs.size()); }
                        continue;
                    }
                    ++land;
                    minZ = std::min(minZ, tc->minZ);
                    maxZ = std::max(maxZ, tc->maxZ);
                    if (c->hasWater && c->waterHeight > tc->minZ)
                        std::printf("    %d,%d: agua a %.0f sobre un suelo de %.0f..%.0f\n", x, y, c->waterHeight, tc->minZ, tc->maxZ);
                    t[{x, y}] = std::move(tc);
                }
            for (auto& [k, a] : t)
                for (int side = 0; side < 2; ++side) {
                    auto b = t.find({k.first + (side == 0), k.second + (side == 1)});
                    if (b == t.end()) continue;
                    for (int i = 0; i < kLandSide; ++i) {
                        float d = side == 0 ? a->heights[i * kLandSide + kLandSide - 1] - b->second->heights[i * kLandSide]
                                            : a->heights[(kLandSide - 1) * kLandSide + i] - b->second->heights[i];
                        step = std::max(step, std::fabs(d));
                    }
                }
            const Record* lp = ws.landParent() ? esm.byFormId(ws.landParent()) : nullptr;
            std::printf("%-22s terreno de %-10s %3zu celdas, %3zu con suelo, %2zu con objetos y sin suelo; z %.0f..%.0f, "
                        "escalón máximo %.0f\n", ws.editorId().c_str(), lp ? esm.editorId(*lp).c_str() : "él mismo", cells,
                        land, noLand, minZ, maxZ, step);
            // Lo que cuesta en las gafas estar en la celda con más objetos: 9x9 celdas de terreno (kTerrainRadius 4),
            // con 4 llamadas y 2048 triángulos más los del faldón por celda, y sus texturas (DXT, hasta 1024)
            if (!only.empty()) {
                int bx = 0, by = 0;
                size_t most = 0;
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x)
                        if (const auto* c = ws.cell(x, y); c && c->refs.size() > most) most = c->refs.size(), bx = x, by = y;
                size_t n = 0, bytes = 0;
                std::set<std::string> ts;
                for (int y = by - 4; y <= by + 4; ++y)
                    for (int x = bx - 4; x <= bx + 4; ++x) {
                        TerrainChunk tc;
                        if (!buildTerrain(esm, ws, x, y, tex, tc, nullptr)) continue;
                        ++n;
                        for (const std::string& p : tc.textures) ts.insert(p);
                    }
                std::vector<uint8_t> buf;
                for (const std::string& p : ts) {
                    Image im;
                    if (!gd.read(p, buf)) continue;
                    if (ddsBlocks(buf.data(), buf.size(), im, 1024)) bytes += im.blocks.size();
                    else std::printf("    %s no está en DXT\n", p.c_str());
                }
                std::printf("  desde %d,%d: %zu celdas de terreno, %zu triángulos y %zu llamadas de pintado como mucho por ojo, "
                            "%.1f MB de vértices, %zu texturas de suelo (%.1f MB), %.1f MB en la CPU; índice del mundo %.2f s\n", bx, by, n,
                            n * (2048 + 256), n * 4, double(n) * (4 * 289 + 256) * 28 / 1048576.0, ts.size(), double(bytes) / 1048576.0,
                            double(n) * double(sizeof(TerrainChunk)) / 1048576.0, tOpen);
            }
            bad += noLand > 0 || step > 32;  // el propio Yermo trae escalones de 16
            if (only.empty()) continue;
            size_t total = 0, off = 0, placed = 0;
            std::map<std::string, size_t> why;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const auto* c = ws.cell(x, y);
                    if (!c) continue;
                    total += c->refs.size();
                    ExteriorCell ec;
                    if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, ec, nullptr)) continue;
                    std::set<uint32_t> drawn;
                    for (const Placement& p : ec.scene.placements) drawn.insert(p.refId);
                    for (const auto& [k, n] : ec.scene.diagnostics)
                        if (k.rfind("brillo", 0) != 0 && k.rfind("marcador", 0) != 0 && k.rfind("sin MODL", 0) != 0) why[k] += n;
                    for (const Record* ref : c->refs) {
                        if (drawn.count(ref->formId)) { ++placed; continue; }
                        const bool on = initiallyEnabled(esm, *ref);
                        off += !on;
                        std::vector<SubRecord> ss;
                        std::vector<uint8_t> sc;
                        std::string base = "?", par;
                        if (esm.subRecords(*ref, ss, sc))
                            for (const SubRecord& s : ss) {
                                if (s.size < 4 || (s.type != fourcc("NAME") && s.type != fourcc("XESP"))) continue;
                                uint32_t id;
                                std::memcpy(&id, s.data, 4);
                                const Record* o = esm.byFormId(id);
                                char hex[16];
                                std::snprintf(hex, sizeof(hex), "%08X", id);
                                std::string n = o ? esm.editorId(*o) : "";
                                (s.type == fourcc("NAME") ? base : par) = n.empty() ? hex : n;
                            }
                        why[(on ? "no se pinta: " : "desactivada: ") + base + (par.empty() ? "" : " (depende de " + par + ")")]++;
                    }
                }
            std::printf("  %zu refs: %zu colocadas, %zu desactivadas al empezar\n", total, placed, off);
            for (const auto& [k, n] : why) std::printf("  %4zu  %s\n", n, k.c_str());
        }
        std::printf("%s (%.1f s)\n", bad ? "MAL: hay mundos con huecos o escalones" : "bien", secs());
        return bad ? 1 : 0;
    }

    if (cmd == "ddspng") {
        // f3info ddspng <Data> <textura> <salida.png> [color|alfa]: vuelca una textura de los BSA a PNG
        if (argc < 5) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        std::vector<uint8_t> bytes;
        Image img;
        if (!gd.read(BsaArchive::normalize(argv[3]), bytes) || !decodeDds(bytes.data(), bytes.size(), img, 4096, &err) ||
            img.rgba.empty()) {
            std::fprintf(stderr, "error: %s\n", err.empty() ? "no se puede leer" : err.c_str());
            return 1;
        }
        bool alpha = argc > 5 && std::string(argv[5]) == "alfa";
        std::vector<uint8_t> rgb(size_t(img.width) * img.height * 3);
        for (size_t i = 0; i < size_t(img.width) * img.height; ++i)
            for (int k = 0; k < 3; ++k) rgb[i * 3 + k] = alpha ? img.rgba[i * 4 + 3] : img.rgba[i * 4 + k];
        std::printf("%dx%d\n", img.width, img.height);
        return writePng(argv[4], img.width, img.height, rgb) ? 0 : 1;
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

    // Clima del mundo: CLMT, sus WTHR (colores por momento del día, niebla, nubes, tinte), los tiempos de las
    // regiones y cómo queda el cielo a cada hora. Con "regiones", también los sonidos de región con sus indicadores.
    if (cmd == "clima") {
        if (argc < 4) return 2;
        EsmFile esm;
        if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        const Record* wr = esm.byEditorId(argv[3]);
        if (!wr || wr->type != fourcc("WRLD")) { std::fprintf(stderr, "error: no hay un mundo %s\n", argv[3]); return 1; }
        SkySystem sky;
        if (!sky.open(esm, wr->formId, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        // f3info clima <Data> <mundo> vuelo: un vuelo que cruza regiones deprisa (el del registro del 1-1-2027). Ni la luz ni la
        // niebla pueden dar un salto entre dos fotogramas
        if (argc > 4 && std::string(argv[4]) == "vuelo") {
            auto only = [&](const char* name) {
                const Record* r = esm.byEditorId(name);
                return std::vector<ClimateDef::Entry>{{r ? r->formId : 0, 100, 0}};
            };
            const struct { float at; const char* to; } steps[] = {{0, "WastelandClear"}, {49, "SuburbanCloudy"}, {98, "UrbanDeepInner"}, {141, "SuburbanCloudy"}, {144.5f, "UrbanDeepInner"},
                                                                  {148.7f, "SuburbanCloudy"}, {174, "WastelandClear"}, {180, "UrbanDeepInner"}};
            sky.setHour(7), sky.timeScale = 0;
            size_t next = 0;
            float was[3] = {}, top[3] = {}, when[3] = {};
            const float up[3] = {0, 0, 1};
            const float dt = 1 / 36.0f;
            for (int f = 0; f < int(300 / dt); ++f) {
                const float now = float(f) * dt;
                if (next < std::size(steps) && now >= steps[next].at) sky.setRegionWeathers(only(steps[next++].to));
                sky.update(dt);
                float lit[3];
                skyVertexLight(sky.state(), up, lit);
                const float is[3] = {skyToGamma(lit[1]), std::log2(sky.state().fogFar), skyToGamma(sky.state().fogColor[1])};
                for (int k = 0; k < 3; ++k) {
                    if (const float d = std::fabs(is[k] - was[k]); f > 72 && d > top[k]) top[k] = d, when[k] = now;
                    was[k] = is[k];
                }
                if (f % 180 == 0) std::printf("%5.0f s  luz %.3f, niebla hasta %6.0f m, su color %.3f\n", now, is[0], sky.state().fogFar / 70, is[2]);
            }
            std::printf("mayor salto en un fotograma: luz %.4f (a los %.1f s), niebla por %.3f (%.1f s), su color %.4f (%.1f s)\n", top[0], when[0], std::exp2(top[1]), when[1], top[2], when[2]);
            const uint32_t last = only("UrbanDeepInner")[0].weather;
            const bool ok = top[0] < 0.004f && top[1] < 0.02f && top[2] < 0.004f && sky.state().weather == last && sky.state().transition >= 1;
            std::puts(ok ? "bien: sin saltos, y acaba en el que toca" : "MAL");
            return ok ? 0 : 1;
        }
        const ClimateDef& c = sky.climate();
        std::printf("clima %08X %s: sol %s, brillo %s, amanecer %.2f-%.2f h, atardecer %.2f-%.2f h, volatilidad %d\n",
                    c.id, c.editorId.c_str(), c.sunTex.c_str(), c.glareTex.c_str(), c.sunriseBegin, c.sunriseEnd,
                    c.sunsetBegin, c.sunsetEnd, c.volatility);
        std::printf("hora inicial %.2f, escala %.0f\n", sky.hour(), sky.timeScale);
        if (c.moon) {
            std::printf("luna: cambia de fase cada %d días\n", c.phaseDays);
            const double first = sky.days();
            for (int d = 0; d < 24; d += c.phaseDays) {
                sky.setDays(first + d), sky.setHour(0);
                std::printf("  día %.0f a medianoche: %s\n", first + d, moonTexture(sky.state().moonPhase));
            }
            sky.setDays(first);
            for (float h : {17.0f, 18.5f, 21.0f, 0.0f, 3.0f, 5.5f, 7.0f}) {
                sky.setHour(h);
                const SkyState& st = sky.state();
                std::printf("  a las %4.1f se ve %.2f, a %.0f grados de altura\n", h, st.moon, std::asin(st.moonDir[2]) * 57.2958f);
            }
        } else std::puts("sin luna");
        {
            // Luces puntuales del mundo (referencias a LIGH), por si alguna celda las tiene
            size_t n = 0, persistentSounds = 0;
            std::map<std::string, size_t> byBase;
            std::vector<SubRecord> ss;
            std::vector<uint8_t> sc2;
            for (const Record& r : esm.records()) {
                if (r.type != fourcc("REFR") || esm.worldOf(r) != wr->formId || !esm.subRecords(r, ss, sc2)) continue;
                for (const SubRecord& s : ss)
                    if (s.type == fourcc("NAME") && s.size >= 4) {
                        uint32_t b;
                        std::memcpy(&b, s.data, 4);
                        const Record* br = esm.byFormId(b);
                        if (br && br->type == fourcc("LIGH")) { ++n; byBase[esm.editorId(*br)]++; }
                        // Sonidos colocados en la celda persistente del mundo (sin XCLC): f3info sound los suma a
                        // la celda en la que caen
                        const Record* cell = esm.cellOf(r);
                        if (br && br->type == fourcc("SOUN") && cell && cell->parentGroup >= 0 &&
                            esm.groups()[size_t(cell->parentGroup)].type == kGroupWorldChildren) {
                            for (const SubRecord& d : ss)
                                if (d.type == fourcc("DATA") && d.size >= 12 && persistentSounds++ < 6) {
                                    float px, py;
                                    std::memcpy(&px, d.data, 4);
                                    std::memcpy(&py, d.data + 4, 4);
                                    std::printf("  sonido persistente %s en la celda %d,%d\n", esm.editorId(*br).c_str(),
                                                int(std::floor(px / kExteriorCellSize)), int(std::floor(py / kExteriorCellSize)));
                                }
                        }
                    }
            }
            std::printf("referencias a luces (LIGH) en el mundo: %zu; sonidos persistentes: %zu\n", n, persistentSounds);
            size_t shown = 0;
            for (auto& [k, v] : byBase)
                if (shown++ < 12) std::printf("  %5zu %s\n", v, k.c_str());
        }
        std::set<uint32_t> ids;
        for (const auto& e : c.weathers) ids.insert(e.weather);
        // Tiempos de las regiones
        std::map<uint32_t, std::vector<ClimateDef::Entry>> regs;
        for (const Record& r : esm.records())
            if (r.type == fourcc("REGN")) {
                auto l = regionWeathers(esm, r.formId);
                if (l.empty()) continue;
                regs[r.formId] = l;
                for (const auto& e : l) ids.insert(e.weather);
            }
        std::printf("%zu regiones con tiempos propios\n", regs.size());
        for (const auto& [id, l] : regs) {
            const Record* r = esm.byFormId(id);
            std::printf("  %s:", esm.editorId(*r).c_str());
            for (const auto& e : l) {
                const Record* w = esm.byFormId(e.weather);
                std::printf(" %s %d%%", w ? esm.editorId(*w).c_str() : "?", e.chance);
            }
            std::printf("\n");
        }
        static const char* times[] = {"amanecer", "día", "atardecer", "noche"};
        static const char* names[] = {"cielo arriba", "niebla", "(nubes abajo)", "ambiente", "luz del sol", "sol",
                                      "estrellas", "cielo abajo", "horizonte", "(nubes arriba)"};
        for (uint32_t id : ids) {
            const WeatherDef* w = sky.weather(id);
            if (!w) { std::printf("WTHR %08X: no se lee\n", id); continue; }
            std::printf("\nWTHR %08X %s: clase %02X, viento %d, niebla día %.0f-%.0f^%.2f, noche %.0f-%.0f^%.2f\n", id,
                        w->editorId.c_str(), w->classification, w->windSpeed, w->fogNear[0], w->fogFar[0],
                        w->fogPower[0], w->fogNear[1], w->fogFar[1], w->fogPower[1]);
            for (int i = 0; i < kWeatherColors; ++i) {
                std::printf("  %-15s", names[i]);
                for (int k = 0; k < kSkyTimes; ++k)
                    std::printf(" %s %.2f %.2f %.2f |", times[k], w->color[i][k][0], w->color[i][k][1], w->color[i][k][2]);
                std::printf("\n");
            }
            for (int l = 0; l < 4; ++l)
                if (!w->cloudTex[l].empty())
                    std::printf("  nubes %d: %s, velocidad %.4f, color día %.2f %.2f %.2f\n", l, w->cloudTex[l].c_str(),
                                w->cloudSpeed[l], w->cloudColor[l][kDay][0], w->cloudColor[l][kDay][1], w->cloudColor[l][kDay][2]);
            for (int k = 0; k < kSkyTimes; ++k)
                std::printf("  tinte %s: %.2f %.2f %.2f x %.2f\n", times[k], w->tint[k][0], w->tint[k][1], w->tint[k][2], w->tint[k][3]);
            for (const auto& s : w->sounds) {
                const Record* r = esm.byFormId(s.sound);
                std::printf("  sonido %s (tipo %u)\n", r ? esm.editorId(*r).c_str() : "?", s.type);
            }
        }
        std::printf("\nhora  ambiente          sol (dir z)              niebla            cielo arriba     estrellas\n");
        for (int h = 0; h < 24; ++h) {
            sky.setHour(float(h));
            const SkyState& s = sky.state();
            std::printf("%5.1f %.2f %.2f %.2f  %.2f %.2f %.2f (%+.2f)  %.2f %.2f %.2f  %.2f %.2f %.2f  %.2f\n", s.hour,
                        s.ambient[0], s.ambient[1], s.ambient[2], s.sunlight[0], s.sunlight[1], s.sunlight[2], s.sunDir[2],
                        s.fogColor[0], s.fogColor[1], s.fogColor[2], s.skyUpper[0], s.skyUpper[1], s.skyUpper[2], s.stars);
        }
        if (argc > 4 && std::string(argv[4]) == "cielo") {
            // Modelos del cielo: formas, tamaño, coordenadas de textura y alfa de los vértices
            GameData gd;
            for (const char* n : {"Fallout - Meshes.bsa"}) {
                auto a = std::make_unique<BsaArchive>();
                if (a->open(std::string(argv[2]) + "/" + n, &err)) gd.addArchive(std::move(a));
            }
            for (const char* path : {"meshes\\sky\\clouds.nif", "meshes\\sky\\atmosphere.nif", "meshes\\sky\\stars.nif"}) {
                std::vector<uint8_t> buf;
                NifModel m;
                if (!gd.read(path, buf) || !loadNif(buf.data(), buf.size(), m, &err)) { std::printf("%s: no\n", path); continue; }
                std::printf("%s\n", path);
                for (size_t i = 0; i < m.shapes.size(); ++i) {
                    const NifShape& s = m.shapes[i];
                    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, ulo[2] = {1e9f, 1e9f}, uhi[2] = {-1e9f, -1e9f};
                    for (size_t v = 0; v * 3 < s.positions.size(); ++v)
                        for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], s.positions[v * 3 + k]); hi[k] = std::max(hi[k], s.positions[v * 3 + k]); }
                    for (size_t v = 0; v * 2 < s.uvs.size(); ++v)
                        for (int k = 0; k < 2; ++k) { ulo[k] = std::min(ulo[k], s.uvs[v * 2 + k]); uhi[k] = std::max(uhi[k], s.uvs[v * 2 + k]); }
                    std::printf("  %zu '%s': x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f, uv %.2f..%.2f %.2f..%.2f, colores %zu\n", i,
                                s.name.c_str(), lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], ulo[0], uhi[0], ulo[1], uhi[1],
                                s.colors.size() / 4);
                    if (std::getenv("F3_SKYROWS") && s.colors.size() / 4 == s.positions.size() / 3) {
                        std::map<int, std::array<float, 6>> rows;  // z -> color medio, radio, cuántos
                        for (size_t v = 0; v * 3 < s.positions.size(); ++v) {
                            auto& r = rows[int(s.positions[v * 3 + 2])];
                            for (int k = 0; k < 4; ++k) r[k] += s.colors[v * 4 + k];
                            r[4] += std::hypot(s.positions[v * 3], s.positions[v * 3 + 1]);
                            r[5] += 1;
                        }
                        for (auto& [z, r] : rows)
                            std::printf("    z %5d  sen %.3f  rgba %.2f %.2f %.2f %.2f\n", z, z / std::hypot(double(z), r[4] / r[5]),
                                        r[0] / r[5], r[1] / r[5], r[2] / r[5], r[3] / r[5]);
                    }
                }
            }
        }
        if (argc > 4 && std::string(argv[4]) == "regiones") {
            // Sonidos de región (RDSD: SOUN, indicadores, probabilidad) y horas de los SOUN (SNDD)
            std::vector<SubRecord> subs, ss;
            std::vector<uint8_t> scratch, ssc;
            std::printf("\nsonidos de región (indicadores: 1 agradable, 2 nublado, 4 lluvioso, 8 nieve)\n");
            for (const Record& r : esm.records()) {
                if (r.type != fourcc("REGN") || !esm.subRecords(r, subs, scratch)) continue;
                uint32_t kind = 0;
                for (const SubRecord& s : subs) {
                    if (s.type == fourcc("RDAT") && s.size >= 4) std::memcpy(&kind, s.data, 4);
                    if (kind != 7 || s.type != fourcc("RDSD")) continue;
                    for (uint32_t i = 0; i + 12 <= s.size; i += 12) {
                        uint32_t snd, fl, ch;
                        std::memcpy(&snd, s.data + i, 4);
                        std::memcpy(&fl, s.data + i + 4, 4);
                        std::memcpy(&ch, s.data + i + 8, 4);
                        const Record* so = esm.byFormId(snd);
                        int start = -1, stop = -1;
                        if (so && esm.subRecords(*so, ss, ssc))
                            for (const SubRecord& d : ss)
                                if (d.type == fourcc("SNDD") && d.size >= 12) { stop = d.data[10]; start = d.data[11]; }
                        std::printf("  %-28s %-32s ind %02X prob %7u  SNDD inicio %3d fin %3d\n", esm.editorId(r).c_str(),
                                    so ? esm.editorId(*so).c_str() : "?", fl, ch, start, stop);
                    }
                }
            }
        }
        return 0;
    }

    // Entrar por cada puerta de carga del juego que da a un interior, quedarse quieto y andar en 8 direcciones como en las
    // gafas: dónde se cae al vacío. "k/n" hace una parte de n (para repartirlo), o un EditorID, solo ese interior
    if (cmd == "llegadas") {
        if (argc < 3) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        const std::string which = argc > 3 ? argv[3] : "0/1";
        int part = 0, parts = 0;
        if (std::sscanf(which.c_str(), "%d/%d", &part, &parts) != 2) parts = 0;
        struct In { uint32_t door; float pos[3], yaw; };
        std::map<std::string, std::vector<In>> cells;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("REFR") || !esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs) {
                if (s.type != fourcc("XTEL") || s.size < 28) continue;
                uint32_t to;
                std::memcpy(&to, s.data, 4);
                const Record* dr = esm.byFormId(to);
                const Record* dc = dr && !esm.inWorldspace(*dr) ? esm.cellOf(*dr) : nullptr;
                if (!dc || esm.editorId(*dc).empty()) break;
                In in{r.formId, {}, 0};
                std::memcpy(in.pos, s.data + 4, 12), std::memcpy(&in.yaw, s.data + 24, 4);
                cells[esm.editorId(*dc)].push_back(in);
                break;
            }
        }
        int at = 0, tried = 0, doors = 0, bad = 0, moved = 0;
        for (const auto& [name, ins] : cells) {
            if (parts ? at++ % parts != part : BsaArchive::normalize(name) != BsaArchive::normalize(which)) continue;
            CellScene sc;
            std::string e;
            if (!buildCell(esm, gd, name, sc, &e)) {
                std::printf("NO SE MONTA %s: %s\n", name.c_str(), e.c_str()), ++bad;
                continue;
            }
            CollisionWorld cw;
            cw.build(sc);
            ++tried;
            for (const In& in : ins) {
                ++doors;
                float p[3] = {in.pos[0], in.pos[1], in.pos[2]}, g;
                bool floor = cw.groundHeight(p[0], p[1], p[2] + 64, p[2] - 512, g);
                if (floor) p[2] = g;
                else {
                    const float fwd[2] = {std::sin(in.yaw), std::cos(in.yaw)};
                    floor = findLanding(cw, p, fwd), moved += floor;
                }
                int falls = 0;
                float where[3] = {};
                std::string how;
                for (float fps : {72.0f, 20.0f})
                    for (int k = -1; k < 8; ++k) {
                        float b[3] = {p[0], p[1], p[2]}, v = 0;
                        const float a = float(k) * 0.7853982f, step = k < 0 ? 0 : 140.0f / fps;
                        // Al acabar de andar, si va por el aire se le deja caer: pasar sobre una rendija no es caerse del mundo
                        float last[3] = {b[0], b[1], b[2]};
                        bool on = true;
                        for (int i = 0; i < int(fps * 8) && (i < int(fps * 2.5f) || !on); ++i) {
                            const float go = i < int(fps * 2.5f) ? step : 0;
                            on = cw.move(b, std::sin(a) * go, std::cos(a) * go, v, 1 / fps);
                            if (on) std::memcpy(last, b, sizeof(last));
                            if (b[2] < last[2] - 4096) break;
                        }
                        if (float under; !on && !cw.groundHeight(b[0], b[1], b[2] + 40, b[2] - 4096, under)) {
                            ++falls;
                            if (how.empty()) std::memcpy(where, last, sizeof(last)), how = k < 0 ? "quieto" : "andando " + std::to_string(k * 45);
                        }
                    }
                if (!floor || falls) {
                    ++bad;
                    std::printf("CAE %s por %08X (%.0f %.0f %.0f): %s%d de 18, %s en (%.0f %.0f %.0f)\n", name.c_str(), in.door, in.pos[0],
                                in.pos[1], in.pos[2], floor ? "" : "SIN SUELO al llegar, ", falls, how.c_str(), where[0], where[1], where[2]);
                }
            }
        }
        std::printf("%d interiores, %d llegadas, %d movidas al suelo más cercano, %d mal\n", tried, doors, moved, bad);
        return bad ? 1 : 0;
    }

    // Todas las puertas del mundo que llevan a un interior: que el interior tenga EditorID (las gafas lo cargan por
    // él), que se monte y que haya suelo donde se aparece. "rapido" no monta los interiores; con un EditorID, solo
    // ese interior.
    if (cmd == "extinteriors") {
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        bool quick = argc > 4 && std::string(argv[4]) == "rapido";
        const Record* wr = esm.byEditorId(argv[3]);
        if (!wr || wr->type != fourcc("WRLD")) { std::fprintf(stderr, "error: no hay un mundo %s\n", argv[3]); return 1; }
        struct Dest { std::vector<uint32_t> doors; float pos[3], yaw; };
        std::map<std::string, Dest> dests;
        size_t doors = 0, noEdid = 0;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("REFR") || esm.worldOf(r) != wr->formId) continue;
            if (!esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs) {
                if (s.type != fourcc("XTEL") || s.size < 28) continue;
                uint32_t to;
                std::memcpy(&to, s.data, 4);
                const Record* dr = esm.byFormId(to);
                if (!dr || esm.inWorldspace(*dr)) break;
                ++doors;
                const Record* dc = esm.cellOf(*dr);
                std::string name = dc ? esm.editorId(*dc) : "";
                if (name.empty()) { ++noEdid; std::printf("  %08X -> interior SIN EditorID\n", r.formId); break; }
                Dest& d = dests[name];
                if (d.doors.empty()) std::memcpy(d.pos, s.data + 4, 12), std::memcpy(&d.yaw, s.data + 24, 4);
                d.doors.push_back(r.formId);
                break;
            }
        }
        std::printf("%zu puertas a %zu interiores (%zu sin EditorID)\n", doors, dests.size(), noEdid);
        if (quick) return noEdid ? 1 : 0;
        int fails = 0, n = 0;
        for (auto& [name, d] : dests) {
            if (argc > 4 && BsaArchive::normalize(name) != BsaArchive::normalize(argv[4])) continue;  // solo uno
            ++n;
            CellScene sc;
            std::string e;
            if (!buildCell(esm, gd, name, sc, &e)) {
                ++fails;
                std::printf("  FALLA %s (puerta %08X): %s\n", name.c_str(), d.doors[0], e.c_str());
                continue;
            }
            CollisionWorld cw;
            cw.build(sc);
            float g;
            bool ground = cw.groundHeight(d.pos[0], d.pos[1], d.pos[2] + 64, d.pos[2] - 512, g);
            size_t back = 0;
            for (const Door& dd : sc.doors) back += dd.teleport && !dd.destInterior && dd.destWorld;
            if (!ground) {
                // Lo que hace la app: el suelo más cercano, mejor hacia adelante
                float land[3] = {d.pos[0], d.pos[1], d.pos[2]};
                const float fwd[2] = {std::sin(d.yaw), std::cos(d.yaw)};
                if (findLanding(cw, land, fwd)) {
                    std::printf("  arreglado %s: sin suelo en la llegada; se aparece a %.0f unidades, (%+.0f, %+.0f, %+.0f)\n",
                                name.c_str(), std::hypot(land[0] - d.pos[0], land[1] - d.pos[1]), land[0] - d.pos[0],
                                land[1] - d.pos[1], land[2] - d.pos[2]);
                    ground = true;
                }
            }
            if (!ground) {
                ++fails;
                // ¿Dónde está el suelo más cercano? (más arriba o mucho más abajo)
                float up, down;
                bool hu = cw.groundHeight(d.pos[0], d.pos[1], d.pos[2] + 2048, d.pos[2] - 512, up);
                bool hd = cw.groundHeight(d.pos[0], d.pos[1], d.pos[2] - 512, d.pos[2] - 8192, down);
                std::printf("    llegada (%.0f, %.0f, %.0f); suelo%s%+.0f%s%+.0f\n", d.pos[0], d.pos[1], d.pos[2],
                            hu ? " arriba " : " arriba no", hu ? up - d.pos[2] : 0.f, hd ? ", abajo " : ", abajo no",
                            hd ? down - d.pos[2] : 0.f);
                if (argc > 4) {
                    // Un interior solo: qué hay cerca de la llegada y qué no se ha montado
                    std::vector<std::pair<float, size_t>> near;
                    for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
                        const Placement& p = sc.placements[pi];
                        float dx = p.center[0] - d.pos[0], dy = p.center[1] - d.pos[1];
                        float dist = std::sqrt(dx * dx + dy * dy) - p.radius;
                        if (dist < 600) near.push_back({dist, pi});
                    }
                    std::sort(near.begin(), near.end());
                    for (size_t k = 0; k < near.size() && k < 15; ++k) {
                        const Placement& p = sc.placements[near[k].second];
                        std::printf("      cerca %5.0f  centro (%.0f, %.0f, %.0f) radio %.0f  %s\n", near[k].first,
                                    p.center[0], p.center[1], p.center[2], p.radius,
                                    size_t(p.model) < sc.modelKeys.size() ? sc.modelKeys[size_t(p.model)].c_str() : "?");
                        std::printf("            ejes x(%.2f %.2f %.2f) y(%.2f %.2f %.2f) z(%.2f %.2f %.2f) pos (%.0f %.0f %.0f)\n",
                                    p.m[0], p.m[1], p.m[2], p.m[4], p.m[5], p.m[6], p.m[8], p.m[9], p.m[10], p.m[12],
                                    p.m[13], p.m[14]);
                        if (near[k].first > 0) continue;
                        const NifModel& m = sc.models[size_t(p.model)];
                        for (size_t si = 0; si < m.shapes.size(); ++si) {
                            const NifShape& s = m.shapes[si];
                            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                            for (size_t i = 0; i + 2 < s.positions.size(); i += 3)
                                for (int r = 0; r < 3; ++r) {
                                    float w = p.m[r] * s.positions[i] + p.m[4 + r] * s.positions[i + 1] +
                                              p.m[8 + r] * s.positions[i + 2] + p.m[12 + r];
                                    lo[r] = std::min(lo[r], w);
                                    hi[r] = std::max(hi[r], w);
                                }
                            std::printf("            forma %zu: x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f  %zu tri  %s\n", si,
                                        lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], s.indices.size() / 3, s.diffuse.c_str());
                        }
                    }
                    // Referencias del ESM cerca de la llegada, también las desactivadas (que no se montan)
                    {
                        const Record* cellRec = esm.byFormId(0);
                        for (const Record& r : esm.records())
                            if (r.type == fourcc("CELL") && BsaArchive::normalize(esm.editorId(r)) == BsaArchive::normalize(name)) {
                                cellRec = &r;
                                break;
                            }
                        for (const Record& r : esm.records()) {
                            if (r.type != fourcc("REFR") || !cellRec || esm.cellOf(r) != cellRec) continue;
                            if (!esm.subRecords(r, subs, scratch)) continue;
                            uint32_t base = 0, parent = 0, pflags = 0;
                            float pos[3] = {0, 0, 0};
                            for (const SubRecord& s : subs) {
                                if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
                                if (s.type == fourcc("DATA") && s.size >= 12) std::memcpy(pos, s.data, 12);
                                if (s.type == fourcc("XESP") && s.size >= 8) {
                                    std::memcpy(&parent, s.data, 4);
                                    std::memcpy(&pflags, s.data + 4, 4);
                                }
                            }
                            float dx = pos[0] - d.pos[0], dy = pos[1] - d.pos[1];
                            if (dx * dx + dy * dy > 700.f * 700.f) continue;
                            const Record* b = esm.byFormId(base);
                            std::printf("      ref %08X %s%s pos (%.0f %.0f %.0f) base %s padre %08X%s\n", r.formId,
                                        (r.flags & 0x800) ? "DESACTIVADA " : "", b ? esm.editorId(*b).c_str() : "?",
                                        pos[0], pos[1], pos[2], b ? "" : "", parent, (pflags & 1) ? " (al revés)" : "");
                        }
                    }
                    // Formas con algún triángulo bajo la llegada (en XY), también las que la colisión se salta
                    for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
                        const Placement& p = sc.placements[pi];
                        const NifModel& m = sc.models[size_t(p.model)];
                        for (size_t si = 0; si < m.shapes.size(); ++si) {
                            const NifShape& s = m.shapes[si];
                            auto W = [&](uint16_t i, float o[3]) {
                                for (int r = 0; r < 3; ++r)
                                    o[r] = p.m[r] * s.positions[i * 3] + p.m[4 + r] * s.positions[i * 3 + 1] +
                                           p.m[8 + r] * s.positions[i * 3 + 2] + p.m[12 + r];
                            };
                            for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                                float a[3], b[3], c[3];
                                W(s.indices[t], a), W(s.indices[t + 1], b), W(s.indices[t + 2], c);
                                float den = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
                                if (std::fabs(den) < 1e-6f) continue;
                                float u = ((d.pos[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (d.pos[1] - a[1])) / den;
                                float v = ((b[0] - a[0]) * (d.pos[1] - a[1]) - (d.pos[0] - a[0]) * (b[1] - a[1])) / den;
                                if (u < 0 || v < 0 || u + v > 1) continue;
                                float h = a[2] + u * (b[2] - a[2]) + v * (c[2] - a[2]);
                                std::printf("      bajo la llegada: z %.0f  %s forma %zu%s%s%s%s\n", h,
                                            sc.modelKeys[size_t(p.model)].c_str(), si, s.unlit ? " sin luz" : "",
                                            s.alphaBlend ? " mezcla" : "", s.alphaTest ? " recorte" : "",
                                            p.hidden ? " OCULTA" : "");
                                break;
                            }
                        }
                    }
                    // Mapa del suelo alrededor (cada 32 unidades, ±256): '.' nada, '#' suelo a ±64 de la llegada,
                    // '^' más arriba, 'v' más abajo; 'X' la llegada
                    for (int gy = 8; gy >= -8; --gy) {
                        std::string row = "      ";
                        for (int gx = -8; gx <= 8; ++gx) {
                            float x = d.pos[0] + gx * 32.f, y = d.pos[1] + gy * 32.f, gz;
                            char ch = '.';
                            if (cw.groundHeight(x, y, d.pos[2] + 2048, d.pos[2] - 4096, gz))
                                ch = gz > d.pos[2] + 64 ? '^' : gz < d.pos[2] - 64 ? 'v' : '#';
                            row += gx == 0 && gy == 0 ? 'X' : ch;
                        }
                        std::puts(row.c_str());
                    }
                    for (auto& [k, v] : sc.diagnostics)
                        if (k.find("fallido") != std::string::npos || k.find("sin MODL") != std::string::npos)
                            std::printf("      %zu  %s\n", v, k.c_str());
                }
            }
            if (!ground || back == 0)
                std::printf("  %s %s (puerta %08X): %zu colocadas, %s, %zu puertas de vuelta al mundo\n",
                            ground ? "ojo" : "FALLA", name.c_str(), d.doors[0], sc.placements.size(),
                            ground ? "suelo bien" : "SIN SUELO", back);
            if (n % 50 == 0) std::fprintf(stderr, "%d/%zu\n", n, dests.size());
        }
        std::printf("%d fallos de %zu interiores\n", fails, dests.size());
        return fails ? 1 : 0;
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

    if (cmd == "sueltas") {
        // f3info sueltas <Data> <ref o base en hex>...: monta referencias fuera de su celda, como hace la partida en
        // las gafas con PlaceAtMe y con quien llega de otra celda
        EsmFile esm;
        GameData gd;
        if (argc < 4 || !openData(argv[2], esm, gd)) return 2;
        std::vector<RefPlace> places;
        for (int i = 3; i < argc; ++i) {
            RefPlace p;
            const uint32_t id = uint32_t(std::strtoul(argv[i], nullptr, 16));
            const Record* r = esm.byFormId(id);
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            p.ref = 0xFF000000u + uint32_t(i), p.base = id;
            if (r && (r->type == fourcc("REFR") || r->type == fourcc("ACHR") || r->type == fourcc("ACRE")) &&
                esm.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("NAME")) p.ref = id, std::memcpy(&p.base, s.data, 4);
            p.pos[0] = 1000.0f * float(i), p.rot[2] = 1;
            places.push_back(p);
        }
        CellScene sc;
        addPlaced(esm, gd, places, sc);
        for (const RefPlace& p : places) {
            const Placement* f = nullptr;
            for (const Placement& q : sc.placements)
                if (q.refId == p.ref) f = &q;
            const Record* b = esm.byFormId(p.base);
            std::printf("%08X %s %s: ", p.ref, b ? fourccStr(b->type).c_str() : "?", b ? esm.editorId(*b).c_str() : "?");
            if (!f) { std::printf("nada que pintar\n"); continue; }
            Placement m = *f;
            const float to[3] = {5, 6, 7}, rot[3] = {0.3f, 0.2f, 2};
            movePlacement(m, to, rot);
            movePlacement(m, p.pos, p.rot);
            float off = 0;
            for (int k = 0; k < 3; ++k) off = std::max(off, std::fabs(m.center[k] - f->center[k]));
            const size_t mi = size_t(f->model);
            std::printf("modelo %s, %zu formas, radio %.0f, a (%.0f, %.0f, %.0f), esqueleto %s, ida y vuelta %.3f", sc.modelKeys[mi].c_str(),
                        sc.models[mi].shapes.size(), f->radius, f->m[12], f->m[13], f->m[14], sc.modelRig[mi] >= 0 ? "si" : "no", off);
            if (mi < sc.modelAnims.size() && sc.modelAnims[mi])
                for (const auto& q : sc.modelAnims[mi]->sequences) std::printf(" [%s %.1f s]", q.name.c_str(), q.anim.duration);
            std::printf("\n");
        }
        for (const auto& [k, n] : sc.diagnostics) std::printf("  %s: %zu\n", k.c_str(), n);
        return 0;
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
            NifSequences seqs;
            loadNifSequences(bytes.data(), bytes.size(), seqs);
            for (const auto* list : {&seqs.sequences, &seqs.still})
                for (const NifSequence& q : *list)
                    std::printf("  secuencia '%s' %.2f s, %zu pistas, %s\n", q.name.c_str(), q.anim.duration, q.anim.tracks.size(),
                                q.anim.cycle == 0 ? "en bucle" : q.anim.cycle == 1 ? "va y viene" : "una vez");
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

    if (cmd == "imagen") {
        // Imagen (IMGS) de celdas interiores: la de su XCIM, como la aplica el visor
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        for (int a = 3; a < argc; ++a) {
            CellScene sc;
            std::string e;
            uint32_t imgs = 0;
            const Record* r = esm.byEditorId(argv[a]);
            if (r && r->type == fourcc("IMGS")) imgs = r->formId;
            else if (buildCell(esm, gd, argv[a], sc, &e)) imgs = sc.imageSpace;
            else { std::printf("%s: %s\n", argv[a], e.c_str()); continue; }
            ImageSpace is;
            if (!loadImageSpace(esm, imgs, is)) { std::printf("%s: sin imagen (%08X)\n", argv[a], imgs); continue; }
            std::printf("%s: %08X saturación %.2f contraste %.2f (centro %.2f) brillo %.2f tinte %.2f %.2f %.2f x%.2f\n",
                        argv[a], imgs, is.saturation, is.contrast, is.contrastLum, is.brightness, is.tint[0], is.tint[1],
                        is.tint[2], is.tint[3]);
        }
        return 0;
    }
    if (cmd == "horizonte") {
        // Lo que tarda en llegar cada parte al salir a un exterior, en el orden en que la pide el juego (sin subirla a la GPU)
        if (argc < 6) { std::fprintf(stderr, "uso: horizonte <Data> <mundo> <x> <y> [carga]\n"); return 1; }
        auto esmP = std::make_shared<EsmFile>();
        auto gdP = std::make_shared<GameData>();
        if (!openData(argv[2], *esmP, *gdP)) return 1;
        auto wsP = std::make_shared<Worldspace>();
        std::string e;
        if (!wsP->open(*esmP, argv[3], &e)) return 1;
        const int cx = std::atoi(argv[4]), cy = std::atoi(argv[5]);
        std::set<std::string> claimed;
        const auto t0 = std::chrono::steady_clock::now();
        ExteriorStreamer st(esmP, gdP, wsP, 2, 4, [&](ExteriorCell& c) {
            std::vector<uint8_t> buf;
            for (const auto* list : {&c.scene.textures, &c.terrain.textures})
                for (const std::string& t : *list)
                    if (claimed.insert(t).second && gdP->read(t, buf)) { Image im; if (!ddsBlocks(buf.data(), buf.size(), im, 1024)) decodeDds(buf.data(), buf.size(), im, 1024); }
        }, 40, 12);
        const bool loading = argc > 6 && std::string(argv[6]) == "carga";
        if (loading) st.sceneryFirst();
        st.center(cx, cy);
        double first = 0, scenery = 0, last[4] = {};
        int count[4] = {};
        for (bool more = true; more;) {
            more = st.pending() > 0;
            auto got = st.takeReady();
            if (!got.empty()) st.center(cx, cy);  // como en el juego: se vuelve a decidir cuando llega algo
            for (auto& c : got) {
                const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                const int k = c->kind == ExteriorKind::Objects ? 0 : c->kind == ExteriorKind::Terrain ? 1 : c->kind == ExteriorKind::LodTerrain ? 2 : 3;
                if (c->x == cx && c->y == cy && !k) first = s;
                last[k] = s, ++count[k];
            }
            if (!scenery && first && !st.pendingScenery()) scenery = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        std::printf("el paisaje a los %.2f s; ", scenery);
        std::printf("la celda del jugador a los %.2f s; %d celdas enteras %.2f, %d de terreno %.2f, %d bloques de horizonte %.2f, %d de edificios %.2f\n", first,
                    count[0], last[0], count[1], last[1], count[2], last[2], count[3], last[3]);
        return first > 0 && !st.pendingLod() ? 0 : 1;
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
        std::map<std::string, size_t> materials;
        size_t tris = 0, objBlocks = 0, failed = 0, trees = 0, wetBlocks = 0, wetWrong = 0;
        float wetLow = 1e30f, wetHigh = -1e30f;
        std::map<std::string, size_t> missing;
        CellScene all;
        bool first = true;
        float zSum = 0;
        size_t zN = 0;
        for (const LodBlockId& id : ids) {
            ExteriorCell c;
            std::string e;
            if (!buildLodBlock(gd, ws.editorId(), id, c, &e, &waterLook(esm, ws.farWaterType()))) {
                std::printf("  fallo %s nivel %d x%d y%d: %s\n", id.kind == ExteriorKind::LodTerrain ? "terreno" : "edificios",
                            id.level, id.x, id.y, e.c_str());
                ++failed;
                continue;
            }
            if (id.kind == ExteriorKind::LodTerrain) perLevel[id.level]++;
            else ++objBlocks;
            for (const WaterSurface& s : c.water) {
                ++wetBlocks;
                std::set<int> levels, real;  // cada altura del agua del bloque tiene que ser la de alguna de sus celdas
                for (size_t v = 2; v < s.vertices.size(); v += 4) levels.insert(int(std::lround(s.vertices[v])));
                for (int y = id.y; y < id.y + id.level; ++y)
                    for (int x = id.x; x < id.x + id.level; ++x)
                        if (const Worldspace::CellInfo* ci = ws.cell(x, y)) real.insert(int(std::lround(ci->waterHeight)));
                float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
                for (size_t v = 0; v < s.vertices.size(); v += 4)
                    for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], s.vertices[v + size_t(k)]), hi[k] = std::max(hi[k], s.vertices[v + size_t(k)]);
                const float side = kExteriorCellSize;
                if (lo[0] < float(id.x) * side - 200 || lo[1] < float(id.y) * side - 200 || hi[0] > float(id.x + id.level) * side + 200 || hi[1] > float(id.y + id.level) * side + 200)
                    ++wetWrong, std::printf("  nivel %d x%d y%d (%.0f..%.0f, %.0f..%.0f): agua en %.0f..%.0f, %.0f..%.0f\n", id.level, id.x, id.y, float(id.x) * side, float(id.x + id.level) * side,
                                            float(id.y) * side, float(id.y + id.level) * side, lo[0], hi[0], lo[1], hi[1]);
                for (int z : levels)
                    if (!real.count(z)) std::printf("  nivel %d x%d y%d: agua a %d, y ninguna de sus celdas la tiene\n", id.level, id.x, id.y, z), ++wetWrong;
                for (size_t v = 2; v < s.vertices.size(); v += 4) wetLow = std::min(wetLow, s.vertices[v]), wetHigh = std::max(wetHigh, s.vertices[v]);
            }
            for (size_t mi = 0; mi < c.scene.models.size(); ++mi)
                for (const auto& sh : c.scene.models[mi].shapes) {
                    tris += sh.indices.size() / 3;
                    if (id.kind == ExteriorKind::LodObjects && argc > 6 && std::string(argv[6]) == "alfa")
                        ++materials[sh.diffuse + " recorte=" + std::to_string(sh.alphaTest ? int(sh.alphaRef) : -1)];
                    if (c.scene.modelKeys[mi] == "arboles lejanos") trees += sh.indices.size() / 12;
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
        std::printf(" edificios: %zu; %zu árboles lejanos; %zu fallidos; %zu triángulos; altura media del terreno %.0f; "
                    "%.1f s\n", objBlocks, trees, failed, tris, zN ? zSum / float(zN) : 0.0f, secs());
        if (wetBlocks) std::printf("agua lejana en %zu bloques, a una altura de %.0f a %.0f (la del mundo, %.0f), %zu mal\n", wetBlocks, wetLow, wetHigh, ws.defaultWaterHeight(), wetWrong);
        for (auto& [t, n] : missing) std::printf("  textura que falta: %s\n", t.c_str());
        if (cmd == "lodcheck" && argc > 6 && std::string(argv[6]) == "apocalipsis") {
            // Como en las gafas: el cargador con todo entregado, Megatón vuela y vuelven los bloques que cambian
            auto esmP = std::make_shared<EsmFile>();
            auto gdP = std::make_shared<GameData>();
            if (!openData(argv[2], *esmP, *gdP)) return 1;
            auto wsP = std::make_shared<Worldspace>();
            if (!wsP->open(*esmP, argv[3], &err)) return 1;
            ExteriorStreamer st(esmP, gdP, wsP, 0, 0, nullptr, 40, 12);
            st.center(cx, cy);
            size_t first = 0;
            while (st.pending()) first += st.takeReady().size(), std::this_thread::sleep_for(std::chrono::milliseconds(20));
            first += st.takeReady().size();
            setLodPostApocalypse(true);
            const size_t n = st.reloadLodObjects();
            size_t again = 0;
            while (st.pending()) again += st.takeReady().size(), std::this_thread::sleep_for(std::chrono::milliseconds(20));
            again += st.takeReady().size();
            std::printf("apocalipsis: %zu entregados; %zu bloques con versión destruida, %zu vuelven a llegar\n", first, n,
                        again);
            return n > 0 && again == n ? 0 : 1;
        }
        for (const auto& m : materials) std::printf("%zu formas %s\n", m.second, m.first.c_str());
        if (cmd == "lodcheck") return failed || wetWrong ? 1 : 0;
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

    if (cmd == "nadar") {
        // f3info nadar <Data> <mundo> <x> <y>: busca cerca de (x, y) una celda con agua honda y anda desde la orilla
        // hacia lo más hondo, con swimStep como en las gafas: altura, si nada, si tiene la cabeza bajo el agua.
        // Después bucea (mirando 45° abajo) y vuelve a la orilla.
        if (argc < 6) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        LandTextures tex(esm, gd);
        int x0 = std::atoi(argv[4]), y0 = std::atoi(argv[5]);
        ExteriorCell c;
        bool found = false;
        for (int r = 0; r <= 8 && !found; ++r)
            for (int dy = -r; dy <= r && !found; ++dy)
                for (int dx = -r; dx <= r && !found; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    const Worldspace::CellInfo* ci = ws.cell(x0 + dx, y0 + dy);
                    if (!ci || !ci->hasWater || !ci->land) continue;
                    if (!buildExteriorCell(esm, gd, ws, tex, x0 + dx, y0 + dy, true, c, &err) || !c.hasLand) continue;
                    found = c.terrain.minZ < c.waterHeight - 300 && c.terrain.maxZ > c.waterHeight + 20;
                }
        if (!found) { std::puts("no hay agua honda con orilla cerca"); return 1; }
        CollisionWorld& cw = c.collision;
        cw.build(c.scene);  // en las gafas lo hace el hilo de carga (ExteriorStreamer)
        const WaterKind& wk = waterKind(esm, c.scene.waterType);
        std::printf("celda %d,%d: agua a %.0f (WATR %08X, %s; beber: %.0f rads, %.0f salud), fondo hasta %.0f\n", c.x,
                    c.y, c.waterHeight, c.scene.waterType, wk.dangerous() ? "peligrosa" : "limpia", wk.drinkRads,
                    wk.drinkHealth, c.terrain.minZ);
        // Orilla: un punto con el terreno un poco por encima del agua; lo más hondo: el vértice más bajo
        const float step = kExteriorCellSize / float(kLandSide - 1);
        float shore[2] = {0, 0}, deep[2] = {0, 0}, bestShore = 1e30f, low = 1e30f;
        for (int vy = 0; vy < kLandSide; ++vy)
            for (int vx = 0; vx < kLandSide; ++vx) {
                float h = c.terrain.heights[vy * kLandSide + vx], px = c.terrain.originX() + vx * step,
                      py = c.terrain.originY() + vy * step;
                if (h < low) low = h, deep[0] = px, deep[1] = py;
            }
        for (int vy = 0; vy < kLandSide; ++vy)
            for (int vx = 0; vx < kLandSide; ++vx) {
                float h = c.terrain.heights[vy * kLandSide + vx], px = c.terrain.originX() + vx * step,
                      py = c.terrain.originY() + vy * step;
                float d = std::hypot(px - deep[0], py - deep[1]);
                if (h > c.waterHeight + 10 && h < c.waterHeight + 120 && d < bestShore) bestShore = d, shore[0] = px, shore[1] = py;
            }
        if (bestShore >= 1e30f) { std::puts("sin orilla"); return 1; }
        // Suelo como en las gafas (ExteriorView): objetos y terreno (campo de alturas), el más alto
        GroundFn ground = [&](float x, float y, float top, float bottom, float& z) {
            float best = bottom, h;
            bool any = false;
            if (cw.groundHeight(x, y, top, bottom, h)) best = h, any = true;
            h = c.terrain.heightAt(x, y);
            if (h <= top && h >= best) best = h, any = true;
            if (any) z = best;
            return any;
        };
        // Andar: los choques de la celda y, con el terreno como suelo, la gravedad
        WalkFn walk = [&](float* p, float dx, float dy, float& vz, float t) {
            float tmp = 0;
            cw.move(p, dx, dy, tmp, t);
            float g;
            bool has = ground(p[0], p[1], p[2] + CollisionWorld::kStepHeight, p[2] - 4096, g);
            if (vz <= 0 && has && g >= p[2] - 2) { p[2] = g; vz = 0; return true; }
            vz -= CollisionWorld::kGravity * t;
            float nz = p[2] + vz * t;
            if (has && nz <= g) { p[2] = g; vz = 0; return true; }
            p[2] = nz;
            return false;
        };
        float pos[3] = {shore[0], shore[1], c.terrain.heightAt(shore[0], shore[1])}, velZ = 0;
        if (c.terrainPlacement >= 0) cw.setEnabled(c.terrainPlacement, false);
        SwimState st;
        const float speed = 2.0f * 70.0f * 0.75f;
        auto run = [&](const char* what, float seconds, const float* to, float pitch) {
            std::printf("%s\n", what);
            const float dt = 1.0f / 72;
            for (int f = 0; f < int(seconds / dt); ++f) {
                float dx = to[0] - pos[0], dy = to[1] - pos[1], d = std::hypot(dx, dy);
                float vel[3] = {d > 5 ? dx / d * speed : 0, d > 5 ? dy / d * speed : 0, 0};
                if (st.swimming && std::fabs(pitch) > 0.25f) {
                    float sp = std::hypot(vel[0], vel[1]);
                    vel[0] *= std::cos(pitch), vel[1] *= std::cos(pitch), vel[2] = sp * std::sin(pitch);
                }
                float wz = -1e30f;
                bool water = cw.waterAt(pos[0], pos[1], pos[2] + 400, wz);
                if (!water || !swimStep(st, pos, vel, wz, velZ, dt, walk, ground)) {
                    st.swimming = false;
                    walk(pos, vel[0] * dt, vel[1] * dt, velZ, dt);
                }
                if (f % 72 == 0) {
                    float g = 0;
                    ground(pos[0], pos[1], pos[2] + 28, pos[2] - 4096, g);
                    std::printf("  %4.1f s  pies %6.0f (agua %+5.0f, fondo %+5.0f)  %s%s\n", f * dt, pos[2],
                                pos[2] - c.waterHeight, g - pos[2], st.swimming ? "nada" : st.wading ? "vadea" : "anda",
                                st.underwater ? ", bajo el agua" : "");
                }
            }
        };
        run("hacia lo hondo:", 12, deep, 0);
        run("buceando (45° abajo):", 4, deep, -0.785f);
        run("quieto bajo el agua:", 4, pos, 0);
        run("vuelta a la orilla:", 14, shore, 0);
        return 0;
    }

    if (cmd == "extperf") {
        // f3info extperf <Data> <mundo> <x> <y> [radio]: lo que en las gafas se hace en el hilo de pintar, medido en
        // el PC (las gafas son unas 3-5 veces más lentas): preparar los vértices de cada modelo, la pose de los
        // personajes en un fotograma y el cielo. Y lo que hace el hilo de carga (montar la celda), aparte.
        if (argc < 6) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        int cx = std::atoi(argv[4]), cy = std::atoi(argv[5]), radius = argc > 6 ? std::atoi(argv[6]) : 2;
        LandTextures tex(esm, gd);
        using clk = std::chrono::steady_clock;
        auto ms = [](clk::time_point a) { return std::chrono::duration<double, std::milli>(clk::now() - a).count(); };
        double rigTotal = 0, worstModel = 0, packTotal = 0;
        size_t actorsTotal = 0;
        std::string worstKey;
        std::vector<NifXform> world, pal;
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                ExteriorCell c;
                auto t = clk::now();
                if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, c, &err)) continue;
                double build = ms(t);
                t = clk::now();
                c.collision.build(c.scene);
                double coll = ms(t);
                // Vértices intercalados como en ExteriorView::uploadCell (36 bytes; 44 con piel)
                double pack = 0;
                size_t verts = 0;
                for (size_t mi = 0; mi < c.scene.models.size(); ++mi) {
                    auto tm = clk::now();
                    size_t sum = 0;
                    for (const NifShape& s : c.scene.models[mi].shapes) {
                        size_t nv = s.positions.size() / 3, stride = s.skinned ? 44 : 36;
                        std::vector<uint8_t> v(nv * stride, 0);
                        for (size_t i = 0; i < nv; ++i) {
                            std::memcpy(&v[i * stride], &s.positions[i * 3], 12);
                            if (s.normals.size() >= (i + 1) * 3) std::memcpy(&v[i * stride + 12], &s.normals[i * 3], 12);
                            if (s.uvs.size() >= (i + 1) * 2) std::memcpy(&v[i * stride + 24], &s.uvs[i * 2], 8);
                        }
                        sum += (v.empty() ? 0 : v[v.size() / 2]) + nv;
                        verts += nv;
                    }
                    double one = ms(tm);
                    pack += one;
                    if (one > worstModel) { worstModel = one; worstKey = c.scene.modelKeys[mi]; }
                    if (sum == 0xFFFFFFFF) std::puts("");  // que el compilador no se salte el bucle
                }
                packTotal += pack;
                // Pose de todos los personajes animados en un fotograma
                t = clk::now();
                size_t actors = 0;
                for (const Placement& p : c.scene.placements) {
                    int ri = p.actor && size_t(p.model) < c.scene.modelRig.size() ? c.scene.modelRig[size_t(p.model)] : -1;
                    if (ri < 0) continue;
                    ++actors;
                    rigWorld(c.scene.rigs[size_t(ri)], 1.5f + p.animPhase, world);
                    for (const NifShape& s : c.scene.models[size_t(p.model)].shapes)
                        if (s.skinned) skinPalette(s.skin, world, pal);
                }
                double rig = ms(t);
                rigTotal += rig;
                actorsTotal += actors;
                std::printf("  %3d,%3d  montar %6.1f ms  colisión %6.1f ms | hilo de pintar: vértices %5.2f ms (%zu modelos, "
                            "%zu vértices, %zu texturas), poses %5.2f ms (%zu personajes)\n", cx + dx, cy + dy, build, coll,
                            pack, c.scene.models.size(), verts, c.scene.textures.size(), rig, actors);
            }
        SkySystem sky;
        double skyMs = 0;
        if (sky.open(esm, ws.formId())) {
            auto t = clk::now();
            for (int i = 0; i < 100; ++i) sky.update(1.0f / 72);
            skyMs = ms(t) / 100;
        }
        std::printf("total: vértices %.1f ms (el modelo más lento %.2f ms: %s); poses de %zu personajes %.2f ms por "
                    "fotograma; cielo %.3f ms por fotograma\n", packTotal, worstModel, worstKey.c_str(), actorsTotal,
                    rigTotal, skyMs);
        return 0;
    }

    if (cmd == "exterior" || cmd == "extrender") {
        if (argc < 6 || (cmd == "extrender" && argc < 7)) return 2;
        // Opciones con nombre: se quitan de argv para no mover los argumentos por posición
        bool freeCam = false, withSky = false;
        float eye[3] = {0, 0, 0};
        int optRadius = -1;
        {
            int n = 0;
            for (int i = 0; i < argc; ++i) {
                std::string a = argv[i];
                if (a == "--pos" && i + 1 < argc) freeCam = std::sscanf(argv[++i], "%f,%f,%f", eye, eye + 1, eye + 2) == 3;
                else if (a == "--radio" && i + 1 < argc) optRadius = std::atoi(argv[++i]);
                else if (a == "--cielo") withSky = true;
                else argv[n++] = argv[i];
            }
            argc = n;
        }
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        Worldspace ws;
        if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        double tIndex = secs();
        int cx = std::atoi(argv[4]), cy = std::atoi(argv[5]);
        int radius = optRadius >= 0 ? optRadius : cmd == "exterior" && argc > 6 ? std::atoi(argv[6]) : 1;
        LandTextures tex(esm, gd);
        std::printf("%s: %zu celdas, índice en %.2f s; textura por defecto del suelo: %s\n", ws.editorId().c_str(),
                    ws.cellCount(), tIndex, tex.defaultPath().empty() ? "(ninguna)" : tex.defaultPath().c_str());
        CellScene all;
        bool firstScene = true;
        PreviewWater water;
        Skyline bank;  // F3_AGUA_VIEJA=1: sin ella, el agua como hasta la 2.2.4
        bank.begin(cx, cy);
        size_t placements = 0, models = 0, refs = 0, doors = 0, collTris = 0;
        // Personajes (con y sin animación), formas con piel que caben en la GPU (64 huesos) y luces
        size_t actors = 0, animated = 0, gpuShapes = 0, bigShapes = 0, lights = 0, lit = 0;
        std::map<std::string, size_t> missing, diag;
        float spawn[3] = {0, 0, 0};
        std::map<std::pair<int, int>, TerrainChunk> lands;
        auto land = [&](float wx, float wy, float& z) {
            const auto i = lands.find({cellCoord(wx), cellCoord(wy)});
            if (i == lands.end()) return false;
            z = i->second.heightAt(wx, wy);
            return true;
        };
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                int x = cx + dx, y = cy + dy;
                double ts = secs();
                ExteriorCell c;
                if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, c, &err)) {
                    std::printf("  %d,%d: %s\n", x, y, err.c_str());
                    continue;
                }
                // F3_SUELTA=<base en hex>,x,y,z,giro: alguien que no es de la celda, como lo pone la partida
                if (const char* extra = std::getenv("F3_SUELTA"); extra && !dx && !dy) {
                    RefPlace p;
                    if (std::sscanf(extra, "%x,%f,%f,%f,%f", &p.base, &p.pos[0], &p.pos[1], &p.pos[2], &p.rot[2]) == 5)
                        p.ref = 0xFF000001u, p.rot[2] *= 3.14159265f / 180, addPlaced(esm, gd, {p}, c.scene);
                }
                if (std::getenv("F3_NIEVE") && !dx && !dy) addPlaced(esm, gd, festivePlaces(ws.formId()), c.scene);
                c.collision.build(c.scene);
                placeActorsOnGround(c.scene, c.collision);
                if (cmd == "extrender") layPlacedDead(esm, gd, c.scene);
                const TerrainChunk& t = c.terrain;
                if (c.hasLand) lands[{cx + dx, cy + dy}] = t;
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
                lights += c.scene.lights.size();
                if (radius == 0) {
                    // Referencias a LIGH de la celda: cuántas hay y cuántas están activadas al empezar
                    size_t lr = 0, le = 0;
                    std::vector<SubRecord> ss;
                    std::vector<uint8_t> sc2;
                    for (const Record* r : ws.cell(x, y)->refs) {
                        if (r->type != fourcc("REFR") || !esm.subRecords(*r, ss, sc2)) continue;
                        for (const SubRecord& s : ss)
                            if (s.type == fourcc("NAME") && s.size >= 4) {
                                uint32_t b;
                                std::memcpy(&b, s.data, 4);
                                const Record* br = esm.byFormId(b);
                                if (br && br->type == fourcc("LIGH")) { ++lr; le += initiallyEnabled(esm, *r); }
                            }
                    }
                    std::printf("  referencias a luces: %zu (%zu activadas); luces montadas %zu; celda @%08X (para "
                                "f3info sound)\n", lr, le, c.scene.lights.size(),
                                ws.cell(x, y)->cell ? ws.cell(x, y)->cell->formId : 0u);
                }
                if (const char* what = std::getenv("F3_LISTA"))  // dónde está lo que lleva eso en su ruta
                    for (const Placement& p : c.scene.placements)
                        if (size_t(p.model) < c.scene.modelKeys.size() && c.scene.modelKeys[size_t(p.model)].find(what) != std::string::npos)
                            std::printf("  %08X %s en (%.0f, %.0f, %.0f) radio %.0f%s\n", p.refId, c.scene.modelKeys[size_t(p.model)].c_str(), p.center[0], p.center[1], p.center[2], p.radius, p.hidden ? " (oculto)" : "");
                for (const Placement& p : c.scene.placements) {
                    lit += p.lightCount > 0;
                    if (!p.actor) continue;
                    ++actors;
                    int ri = size_t(p.model) < c.scene.modelRig.size() ? c.scene.modelRig[size_t(p.model)] : -1;
                    if (ri < 0) continue;
                    ++animated;
                    for (const NifShape& s : c.scene.models[size_t(p.model)].shapes) {
                        if (!s.skinned) continue;
                        size_t nv = s.positions.size() / 3;
                        bool ok = !s.skin.bones.empty() && s.skin.bones.size() <= 64 &&
                                  s.rawPositions.size() == s.positions.size() && s.skin.vBone.size() == nv * 4 &&
                                  s.skin.vWeight.size() == nv * 4;
                        (ok ? gpuShapes : bigShapes)++;
                    }
                }
                for (const auto& p : t.textures)
                    if (!gd.exists(p)) missing[p]++;
                for (const auto& p : c.scene.textures)
                    if (!gd.exists(p)) missing[p]++;
                for (auto& [k, n] : c.scene.diagnostics) diag[k.substr(0, k.find(':'))] += n;
                if (cmd == "extrender") {
                    if (std::getenv("F3_FOCOS")) {
                        exteriorSpots(esm, c.scene, c.collision, [&](float px, float py) { return c.hasLand ? c.terrain.heightAt(px, py) : -1e9f; });
                        for (const SpotLight& s : c.scene.spots)
                            std::printf("foco %s (%.0f %.0f %.0f) hacia %.2f %.2f %.2f, radio %.0f, llega a %.0f, abierto %.0f, color %.2f %.2f %.2f%s\n", c.scene.modelKeys[size_t(c.scene.placements[size_t(s.source)].model)].c_str(), s.pos[0], s.pos[1], s.pos[2],
                                        s.dir[0], s.dir[1], s.dir[2], s.radius, s.end, std::acos(std::clamp(s.cosOut, -1.0f, 1.0f)) * 57.3f, s.tint[0], s.tint[1], s.tint[2], s.ground ? ", terreno" : "");
                    }
                    bank.add(c);
                    for (WaterSurface& s : c.water)
                        if (s.placement < 0 || !c.scene.placements[size_t(s.placement)].hidden) water.surfaces.push_back(std::move(s));
                    if (firstScene) { all = std::move(c.scene); firstScene = false; }
                    else mergeScene(all, std::move(c.scene));
                }
            }
        std::vector<std::pair<size_t, size_t>> sunOnly;  // los edificios lejanos enteros, para el mapa ancho del sol: sin pintarlos
        // F3_LEJOS=1: con los bloques lejanos, como en las gafas, menos lo que cae en las celdas de verdad
        if (std::getenv("F3_LEJOS") && cmd == "extrender" && !firstScene) {
            const float in[4] = {float(cx - radius) * kExteriorCellSize, float(cy - radius) * kExteriorCellSize, float(cx + radius + 1) * kExteriorCellSize, float(cy + radius + 1) * kExteriorCellSize};
            float eyeAt[2] = {0, 0};
            if (argc > 7 && argv[7][0] == '@') std::sscanf(argv[7] + 1, "%f,%f", &eyeAt[0], &eyeAt[1]);
            const float cutAt = std::getenv("F3_CORTE") ? float(std::atof(std::getenv("F3_CORTE"))) * 70 : 1e9f;
            auto near = [&](const float* a, const float* b, const float* d) {
                const float x = (a[0] + b[0] + d[0]) / 3, y = (a[1] + b[1] + d[1]) / 3;
                if (std::hypot(x - eyeAt[0], y - eyeAt[1]) > cutAt) return true;
                return x > in[0] && x < in[2] && y > in[1] && y < in[3];
            };
            // F3_LEJOS=2: como volando (ExteriorStreamer::fly). Y F3_CORTE=<m>: nada más allá, como el plano lejano de las gafas
            const bool flying = std::atoi(std::getenv("F3_LEJOS")) == 2;
            for (const LodBlockId& id : selectLod(gd, ws.editorId(), cx, cy, flying ? ExteriorStreamer::kFlyLodCells : 40, flying ? ExteriorStreamer::kFlyLodObjectCells : 12, radius, radius)) {
                ExteriorCell c;
                if (!buildLodBlock(gd, ws.editorId(), id, c, &err, &waterLook(esm, ws.farWaterType()))) continue;
                if (id.kind == ExteriorKind::LodObjects && std::getenv("F3_RELIEVE")) {
                    ExteriorCell whole;
                    if (buildLodBlock(gd, ws.editorId(), id, whole, &err, nullptr)) {
                        const size_t from = all.placements.size();
                        for (Placement& p : whole.scene.placements) p.hidden = true;
                        mergeScene(all, std::move(whole.scene));
                        sunOnly.push_back({from, all.placements.size()});
                    }
                }
                for (NifModel& m : c.scene.models)
                    for (NifShape& s : m.shapes) {
                        std::vector<uint16_t> keep;
                        for (size_t i = 0; i + 2 < s.indices.size(); i += 3)
                            if (!near(&s.positions[s.indices[i] * 3u], &s.positions[s.indices[i + 1] * 3u], &s.positions[s.indices[i + 2] * 3u])) keep.insert(keep.end(), {s.indices[i], s.indices[i + 1], s.indices[i + 2]});
                        s.indices = std::move(keep);
                    }
                if (!std::getenv("F3_SIN_AGUA_LEJOS"))
                    for (WaterSurface& s : c.water) water.surfaces.push_back(std::move(s));
                mergeScene(all, std::move(c.scene));
            }
            std::memcpy(water.hole, in, sizeof in);
        }
        std::printf("total: %zu refs, %zu colocadas, %zu modelos (con repetidos entre celdas), %zu puertas, %zu "
                    "triángulos de colisión\n", refs, placements, models, doors, collTris);
        std::printf("personajes y criaturas: %zu (%zu animados; %zu formas con piel en la GPU, %zu que no caben); %zu "
                    "luces, %zu colocadas con luz\n", actors, animated, gpuShapes, bigShapes, lights, lit);
        for (auto& [p, n] : missing) std::printf("  textura que falta: %s\n", p.c_str());
        std::puts("resumen de lo que no se pinta:");
        for (auto& [k, n] : diag) std::printf("  %5zu  %s\n", n, k.c_str());
        std::printf("centro: (%.0f, %.0f, %.0f), %.1f s\n", spawn[0], spawn[1], spawn[2], secs());
        if (cmd == "exterior") return 0;

        exteriorDaylight(all);
        // F3_BALLENA=<s desde que asoma>,<cifra>[,x,y,z,rumbo]: la ballena de origami, vista por un anfitrión que está ahí
        if (const char* wh = std::getenv("F3_BALLENA")) {
            float v[6] = {90, 7, spawn[0], spawn[1], spawn[2] + 112, 0};
            std::sscanf(wh, "%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
            addWhale(all, v[0], int(v[1]), &v[2], v[5] * 3.14159265f / 180);
        }
        std::vector<Image> imgs(all.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < all.textures.size(); ++i)
            if (all.textures[i] == "ballena") imgs[i] = paintedWhale();
            else if (gd.read(all.textures[i], buf)) decodeSceneTexture(all.textures[i], buf, imgs[i], std::getenv("F3_LADO") ? std::atoi(std::getenv("F3_LADO")) : 256);
        PreviewMirrors mirrors;
        if (nifRelief && !std::getenv("F3_SIN_REFLEJOS")) mirrors.load(gd, all.models), setPreviewMirrors(&mirrors);
        PreviewCamera cam;
        std::memcpy(cam.pos, spawn, sizeof(spawn));
        cam.pos[2] += 112 + (argc > 8 ? float(std::atof(argv[8])) : 0.0f);
        cam.heading = argc > 7 ? float(std::atof(argv[7])) * 3.14159265f / 180 : 0.0f;
        if (argc > 9) cam.pitch = float(std::atof(argv[9])) * 3.14159265f / 180;
        // Giro "@x,y,z,rumbo,inclinación": cámara en un punto del mundo
        if (argc > 7 && argv[7][0] == '@') {
            float v[5] = {0, 0, 0, 0, 0};
            std::sscanf(argv[7] + 1, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
            std::memcpy(cam.pos, v, sizeof(cam.pos));
            cam.heading = v[3] * 3.14159265f / 180;
            cam.pitch = v[4] * 3.14159265f / 180;
        }
        if (freeCam) std::memcpy(cam.pos, eye, sizeof(eye));
        // Personajes y agua que hay, con su sitio (para buscar el encuadre)
        for (const Placement& p : all.placements) {
            bool water = false;
            for (const NifShape& sh : all.models[size_t(p.model)].shapes)
                water = water || sh.propertyTypes.find("WaterShaderProperty") != std::string::npos;
            if (!p.actor && !water) continue;
            const Record* b = esm.byFormId(p.baseId);
            std::printf("  %s %08X %s en (%.0f, %.0f, %.0f)%s\n", water ? "agua" : "personaje", p.refId,
                        b ? esm.editorId(*b).c_str() : "?", p.m[12], p.m[13], p.m[14], p.hidden ? " (oculto)" : "");
        }
        if (argc <= 10 && !withSky) {
            if (!renderPreview(all, imgs, cam, 1280, 720, argv[6])) { std::fprintf(stderr, "no se pudo escribir\n"); return 1; }
            std::printf("%s (%.1f s)\n", argv[6], secs());
            return 0;
        }
        // Con horas ("6,12,21"): el cielo del clima a cada hora, con el tiempo de la región de la celda (o el que
        // se dé como 11º argumento, por EditorID). Una imagen por hora: <salida>_<hora>.png
        SkySystem sky;
        if (!sky.open(esm, ws.formId(), &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        if (const Worldspace::CellInfo* ci = ws.cell(cx, cy); ci && ci->cell) sky.setRegionWeathers(cellWeathers(esm, *ci->cell));
        // Reparto de los colores del cielo como en el modelo del juego (--cielo-viejo: el degradado de antes)
        bool oldSky = false;
        for (int i = 10; i < argc; ++i) oldSky = oldSky || std::string(argv[i]) == "--cielo-viejo";
        for (int i = 10; i < argc; ++i)
            if (std::string(argv[i]) == "--pelo-viejo") setPreviewOldHair(true);  // el pelo como antes, para comparar
        if (std::vector<uint8_t> nb; !oldSky && gd.read("meshes\\sky\\atmosphere.nif", nb)) {
            NifModel dm;
            SkyDome dome;
            if (loadNif(nb.data(), nb.size(), dm, &err) && !dm.shapes.empty() && buildSkyDome(dm.shapes[0], dome)) {
                sky.setDome(dome);
                std::printf("cielo con el reparto de atmosphere.nif (%d filas)\n", dome.n);
            }
        }
        if (argc > 11 && argv[11][0] != '-') {
            const Record* w = esm.byEditorId(argv[11]);
            if (w) sky.forceWeather(w->formId, true);
        } else {
            sky.forceWeather(0, true);
        }
        setPreviewSky(&sky.state());
        water.time = 20;
        for (const WaterSurface& s : water.surfaces) {
            Image img;
            water.waves.emplace_back();
            if (!std::getenv("F3_AGUA_VIEJA")) water.waves.back() = waterPattern();
            else if (!gd.read(s.look->noise, buf) || !decodeDds(buf.data(), buf.size(), img, 256) ||
                !waterWaves(img, *s.look, water.waves.back()))
                std::printf("agua sin olas: %s\n", s.look->noise.c_str());
            float deepest = 0;
            for (size_t i = 3; i < s.vertices.size(); i += 4) deepest = std::max(deepest, s.vertices[i]);
            std::printf("agua en (%.0f, %.0f, %.0f): %zu triángulos, profundidad máxima %.1f\n", s.center[0], s.center[1],
                        s.center[2], s.indices.size() / 3, deepest);
        }
        if (!std::getenv("F3_AGUA_VIEJA")) water.bank = &bank;
        setPreviewWater(&water);
        std::string base = argv[6];
        if (base.size() > 4 && base.compare(base.size() - 4, 4, ".png") == 0) base.resize(base.size() - 4);
        for (const char* p = argc > 10 ? argv[10] : "12"; *p;) {
            float h = float(std::atof(p));
            sky.winterLight = std::getenv("F3_NIEVE") != nullptr;  // la nevada de Año Nuevo
            sky.setHour(h);
            // El reflejo del agua no salta al mover la cabeza unos centímetros (parpadeaba en la 2.3.0)
            if (!water.surfaces.empty()) {
                std::vector<Skyline::Dir> was;
                int jumps = 0;
                float worst = 0;
                for (int f = 0; f < 720; ++f) {
                    const float t = float(f) / 72, e[3] = {cam.pos[0] + 3 * std::sin(t * 1.7f), cam.pos[1] + 2 * std::sin(t * 2.3f), cam.pos[2] + 1.5f * std::sin(t * 3.1f)};
                    bank.march(e, sky.state(), Skyline::kDirs / 8, f ? 1.0f / 72 : 0.0f);
                    for (size_t i = 0; i < was.size(); ++i) {
                        const float d = std::fabs(bank.dirs()[i].tan - was[i].tan);
                        jumps += d > 0.03f, worst = std::max(worst, d);
                    }
                    was.assign(bank.dirs(), bank.dirs() + Skyline::kDirs);
                }
                std::printf("reflejo del agua con la cabeza moviéndose 10 s: %d saltos, el mayor cambio de un fotograma a otro %.3f\n", jumps, worst);
            }
            bank.march(cam.pos, sky.state(), Skyline::kDirs, 0);
            const WeatherDef* w = sky.weather(sky.state().weather);
            std::string out = base + "_" + std::to_string(int(h)) + ".png";
            SceneFx fx;
            FxFrame fxFrame;
            double fxMax = 0;
            RegionLight glow;
            exteriorSpotsAt(all, h, [&](uint32_t r, float c[3]) { glow.color(esm, r, h, c); });
            const double fxMs = simulateFx(all, cam, 12, &esm, h, fx, fxFrame, &fxMax);
            std::printf("efectos: %d partículas a la vista en %d sistemas y %zu lotes (%zu triángulos), %d vivas; CPU %.3f ms, máx. %.3f\n",
                        fxFrame.particles, fxFrame.systems, fxFrame.batches.size(), fxFrame.vertices.size() / 2, fx.alive(), fxMs, fxMax);
            PreviewFx pfx{&fx, &fxFrame};
            FxFrame marks;
            const size_t own = imgs.size();
            SunDepth sunMap, sunWide;
            if (nifRelief && !std::getenv("F3_SIN_SOL")) {
                SunShadow at;
                at.aim(cam.pos, sky.state().sunDir);
                const double t = secs();
                sunMap.build(at, all, imgs);
                if (!std::getenv("F3_SIN_LEJANAS")) {  // como ExteriorView::wideShadows
                    SunShadow wide;
                    wide.aim(cam.pos, sky.state().sunDir, SunShadow::kWide);
                    std::vector<uint8_t> far(all.placements.size(), 0);
                    for (const auto& [a, b] : sunOnly) std::fill(far.begin() + long(a), far.begin() + long(b), uint8_t(1));
                    long split[2] = {};
                    std::map<std::string, long> most;
                    sunWide.build(wide, all, imgs, [&](size_t i) {
                        Placement p = all.placements[i];
                        if (!far[i] && !sunOnly.empty() && (showsFar(esm, p) || SunShadow::fussy(all.modelKeys[size_t(std::max(0, p.model))]) || (size_t(p.model) < all.modelKeys.size() && all.modelKeys[size_t(p.model)].find("\\lod\\") != std::string::npos))) return false;
                        if (far[i]) p.hidden = false;
                        if (!wide.takes(p) || !SunShadow::casts(all.modelKeys[size_t(p.model)])) return false;
                        for (const NifShape& s : all.models[size_t(p.model)].shapes)
                            if (SunShadow::casts(s)) split[far[i]] += long(s.indices.size() / 3), most[all.modelKeys[size_t(p.model)]] += long(s.indices.size() / 3);
                        return true;
                    });
                    sunMap.beyond = &sunWide;
                    std::printf("sol, mapa ancho: %d objetos, %ld triángulos (el de cerca, %ld): de lo lejano %ld y de verdad %ld\n", sunWide.drawn, sunWide.triangles, sunMap.triangles, split[1], split[0]);
                    std::vector<std::pair<long, std::string>> top;
                    for (const auto& [k, n] : most) top.push_back({n, k});
                    std::sort(top.rbegin(), top.rend());
                    for (size_t i = 0; i < std::min<size_t>(top.size(), 8); ++i) std::printf("  %ld %s\n", top[i].first, top[i].second.c_str());
                }
                setPreviewSun(std::getenv("F3_SOLO_ANCHO") ? &sunWide : &sunMap);
                std::printf("sol: hacia %.2f %.2f %.2f, %d objetos dan sombra (%.1f s)\n", sky.state().sunDir[0], sky.state().sunDir[1], sky.state().sunDir[2], sunMap.drawn, secs() - t);
            }
            // F3_REPARTO=1: triángulos de los objetos y del suelo a cada lado de los 64 m, mirando en ocho rumbos (90 grados de ancho)
            if (std::getenv("F3_REPARTO"))
                for (int way = 0; way < 8; ++way) {
                    const float h = float(way) * 0.7853982f, fwd[2] = {std::sin(h), std::cos(h)};
                    long tris[2][2] = {};
                    for (const Placement& p : all.placements) {
                        const float d[3] = {p.center[0] - cam.pos[0], p.center[1] - cam.pos[1], p.center[2] - cam.pos[2]}, len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                        if (p.hidden || p.model < 0 || (p.radius < 60 && len > 6000)) continue;
                        const float ahead = d[0] * fwd[0] + d[1] * fwd[1], side = std::fabs(d[0] * fwd[1] - d[1] * fwd[0]);
                        if (side - ahead > p.radius * 1.4142f) continue;
                        const bool land = size_t(p.model) < all.modelKeys.size() && all.modelKeys[size_t(p.model)].rfind("terreno ", 0) == 0;
                        for (const NifShape& s : all.models[size_t(p.model)].shapes) tris[land][len - p.radius > SunShadow::kReach] += long(s.indices.size() / 3);
                    }
                    std::printf("reparto %3d: objetos %ld cerca y %ld lejos; suelo %ld y %ld\n", way * 45, tris[0][0], tris[0][1], tris[1][0], tris[1][1]);
                }
            // F3_AL_SOL=<media anchura>: en una rejilla alrededor de la cámara, si el rayo hasta el sol (la mano y el arma del jugador,
            // ExteriorView::sunAt) dice lo mismo que el mapa
            if (const char* wide = std::getenv("F3_AL_SOL")) {
                CollisionWorld cw;
                cw.build(all);
                std::map<std::string, int> blame;
                int both[2][2] = {};
                const float* sd = sky.state().sunDir;
                for (int gy = -12; gy <= 12; ++gy)
                    for (int gx = -12; gx <= 12; ++gx) {
                        float at[3] = {cam.pos[0] + float(gx) / 12 * float(std::atof(wide)), cam.pos[1] + float(gy) / 12 * float(std::atof(wide)), 0}, up[3] = {0, 0, 0};
                        if (!cw.groundHeight(at[0], at[1], cam.pos[2] + 200, cam.pos[2] - 1500, at[2])) continue;
                        at[2] += 90;
                        const bool map = sunMap.seen(at, up) > 0.5f;
                        const float from[3] = {at[0] + sd[0] * 20, at[1] + sd[1] * 20, at[2] + sd[2] * 20};
                        CollisionWorld::RayHit hit;
                        const bool ray = !cw.raycast(from, sd, 6000, hit);
                        ++both[map][ray];
                        if (map && !ray) ++blame[hit.placement >= 0 ? all.modelKeys[size_t(all.placements[size_t(hit.placement)].model)] : "?"];
                    }
                std::printf("al sol en los dos %d, a la sombra en los dos %d, solo el mapa al sol %d, solo el rayo %d\n", both[1][1], both[0][0], both[1][0], both[0][1]);
                for (const auto& [k, n] : blame) std::printf("  %4d  lo tapa %s\n", n, k.c_str());
            }
            if (nifRelief && !std::getenv("F3_SIN_SOMBRAS")) simulateShadows(all, cam, &sky.state(), imgs, marks, land), pfx.marks = &marks;
            if (nifRelief && !std::getenv("F3_SIN_HALOS")) sceneHalos(gd, all), festiveHalos(all), simulateHalos(all, cam, &sky.state(), fx, imgs, fxFrame);
            if (std::getenv("F3_NIEVE")) {
                CollisionWorld cw;
                cw.build(all);
                NewYear snow;
                snow.mode = NewYear::On;
                snow.check(true, 0);
                FxView v;
                std::memcpy(v.eye, cam.pos, sizeof(v.eye));
                v.fwd[0] = std::sin(cam.heading) * std::cos(cam.pitch), v.fwd[1] = std::cos(cam.heading) * std::cos(cam.pitch), v.fwd[2] = std::sin(cam.pitch);
                v.dt = 1.0f / 72;
                double asked = 0;
                const NewYear::Top top = [&](float x, float y, float z1, float z0, float& z) {
                    const auto t0 = std::chrono::steady_clock::now();
                    const bool is = cw.groundHeight(x, y, z1, z0, z);
                    asked += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    return is;
                };
                const float day = std::clamp(sky.state().sunPos[2] * 2, 0.0f, 1.0f);
                for (int f = 0; f < 144; ++f) {
                    FxFrame waste;
                    waste.budget = 3000;
                    snow.draw(v, f == 143 ? fxFrame : waste, uint32_t(imgs.size() + 1), 0.5f, 1, top, day);
                }
                std::printf("nieve: %u copos a la vista; mirar el techo, %.3f ms en 144 fotogramas\n", fxFrame.batches.empty() ? 0 : fxFrame.batches.back().quads, asked);
                imgs.push_back(NewYear::texture());
            }
            setPreviewFx(&pfx);
            renderPreview(all, imgs, cam, 1280, 720, out);
            setPreviewFx(nullptr), setPreviewSun(nullptr);
            imgs.resize(own);
            std::printf("%s: %s a las %.1f (%.1f s)\n", out.c_str(), w ? w->editorId.c_str() : "?", h, secs());
            while (*p && *p != ',') ++p;
            if (*p == ',') ++p;
        }
        setPreviewWater(nullptr);
        setPreviewSky(nullptr);
        return 0;
    }
    return -1;  // no es una orden de exteriores
}
