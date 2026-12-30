// f3info nieve <Data>: la nevada de Año Nuevo (world/new_year.h). Qué día sale, en qué mundos, que no nieve bajo techo y que
// no se pase de partículas. Sale con 1 si algo no cumple.
// f3info nieve <Data> rayos <ciudad|bar> <x,y,z>:<x,y,z>...: qué hay de un punto a otro, para colocar los adornos
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "data/game_files.h"
#include "world/exterior.h"
#include "world/new_year.h"
#include "world/new_year_decor.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // tools/f3info.cpp

static int raysCommand(const EsmFile& esm, int argc, char** argv) {
    GameData gd;
    std::string err;
    if (!openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    std::vector<CellScene> scenes;
    if (!std::strcmp(argv[4], "bar")) {
        scenes.resize(1);
        if (!buildCell(esm, gd, "MegatonMoriartysSaloon", scenes[0], &err)) return 1;
    } else {
        Worldspace ws;
        if (!ws.open(esm, "MegatonWorld", &err)) return 1;
        LandTextures tex(esm, gd);
        for (int y = -8; y <= -5; ++y)
            for (int x = -3; x <= 1; ++x)
                if (ExteriorCell c; buildExteriorCell(esm, gd, ws, tex, x, y, true, c, &err)) scenes.push_back(std::move(c.scene));
    }
    std::vector<CollisionWorld> walls(scenes.size());
    for (size_t i = 0; i < scenes.size(); ++i) walls[i].build(scenes[i]);
    for (int a = 5; a < argc; ++a) {
        float p[6];
        if (std::sscanf(argv[a], "%f,%f,%f:%f,%f,%f", p, p + 1, p + 2, p + 3, p + 4, p + 5) != 6) return 2;
        float d[3] = {p[3] - p[0], p[4] - p[1], p[5] - p[2]};
        const float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (float& k : d) k /= n;
        CollisionWorld::RayHit best;
        const CellScene* in = nullptr;
        for (size_t i = 0; i < walls.size(); ++i)
            if (CollisionWorld::RayHit h; walls[i].raycast(p, d, n, h) && (!in || h.t < best.t)) best = h, in = &scenes[i];
        std::printf("%s: ", argv[a]);
        if (!in) { std::printf("libre (%.0f)\n", n); continue; }
        std::printf("a %.0f de %.0f, (%.0f, %.0f, %.0f) normal %.2f %.2f %.2f %s\n", best.t, n, p[0] + d[0] * best.t, p[1] + d[1] * best.t, p[2] + d[2] * best.t, best.n[0], best.n[1],
                    best.n[2], best.placement >= 0 ? in->modelKeys[size_t(in->placements[size_t(best.placement)].model)].c_str() : "");
    }
    return 0;
}

int nieveCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    if (argc > 5 && !std::strcmp(argv[3], "rayos")) return raysCommand(esm, argc, argv);
    int bad = 0, done = 0;
    auto want = [&](bool ok, const char* what) {
        ++done;
        if (!ok) ++bad, std::printf("MAL: %s\n", what);
    };
    NewYear s;
    std::tm t{};
    t.tm_year = 127, t.tm_mday = 1, t.tm_isdst = -1;
    const std::time_t jan = std::mktime(&t);
    s.check(true, jan - 1);
    want(!s.enabled && !s.season(), "el 31 de diciembre no nieva");
    s.check(true, jan);
    want(s.enabled && s.season(), "a las 0:00 del 1 de enero, sí");
    s.check(false, jan);
    want(!s.enabled && s.season(), "bajo techo no nieva, pero es Año Nuevo");
    s.check(true, jan + 86399);
    want(s.enabled, "a las 23:59:59, sí");
    s.check(true, jan + 86400);
    want(!s.enabled && !s.season(), "el 2 de enero, no");
    s.cycle();
    s.check(true, jan - 1);
    want(s.enabled, "encendida a mano, cualquier día");
    s.cycle();
    s.check(true, jan);
    want(!s.enabled && !s.season(), "apagada a mano, ni el 1 de enero");
    s.cycle();
    s.check(true, jan);

    struct { const char* world; bool snows; } worlds[] = {{"Wasteland", true}, {"MegatonWorld", true}, {"DCworld09", true}, {"MonumentWorld", true}, {"GNRroofWorld", true}, {"ParadiseFalls", true},
                                                          {"TranquilityLane", false}, {"DLC02AnchorageBattle", false}, {"DLC01PittWorld", false}, {"DLC4Pointlookout", false}};
    for (const auto& w : worlds) {
        const Record* r = esm.byEditorId(w.world);
        if (!r) { std::printf("  %s no está en este fichero\n", w.world); continue; }
        const bool is = s.snowsIn(esm, r->formId);
        std::printf("  %-22s %s\n", w.world, is ? "nieva" : "no nieva");
        want(is == w.snows, w.world);
    }

    want(!s.wantsToTell(1, true) && !s.wantsToTell(1.5f, true), "el mensaje espera");
    want(!s.wantsToTell(9, false) && !s.wantsToTell(2, true), "con un menú delante vuelve a contar");
    want(s.wantsToTell(2, true), "el mensaje sale");
    s.announced = true;
    want(!s.wantsToTell(9, true), "una sola vez");

    const Image im = NewYear::texture();
    want(im.rgba[3] == 0 && im.rgba[4 * 528 + 3] == 255, "el copo es redondo");
    // Diez segundos andando, con un salto lejos a la mitad. Hay techo donde x cae en la mitad de cada tramo de 400
    auto roofed = [](float x) { return x - 480 * std::floor(x / 480) < 240; };
    const NewYear::Top top = [&](float x, float, float z1, float, float& z) { z = z1; return roofed(x); };
    FxView v;
    v.dt = 1.0f / 72, v.eye[1] = 93000;
    int under = 0, open = 0, most = 0;
    double ms = 0;
    for (int i = 0; i < 1440; ++i) {
        FxFrame f;
        v.eye[0] += i == 300 ? 30000.0f : 2.0f;
        f.budget = i == 50 ? 0 : i == 51 ? 1 : 3000;
        const int room = f.budget;
        const auto t0 = std::chrono::steady_clock::now();
        s.draw(v, f, 7, i > 900 ? 0.99f : 0.5f, 1, top, 1);
        ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        bool ok = f.batches.size() <= 1 && f.particles <= room && f.particles + f.budget == room && f.vertices.size() == 4 * size_t(f.particles);
        if (i > 1300) ok = ok && f.particles <= 300;
        for (const auto& p : f.vertices)
            for (float x : p.pos) ok = ok && std::isfinite(x) && std::abs(x) < 484;
        if (!ok) { want(false, "un fotograma se sale de lo previsto"); break; }
        most = std::max(most, f.particles);
        for (size_t q = 0; q + 3 < f.vertices.size(); q += 4) {
            const float x = v.eye[0] + (f.vertices[q].pos[0] + f.vertices[q + 2].pos[0]) / 2;
            if (f.vertices[q].color[3] > 60) ++(roofed(x) ? under : open);
        }
    }
    std::printf("copos bien visibles: %d al aire libre y %d bajo techo; %d a la vez como mucho; %.4f ms por fotograma\n", open, under, most, ms / 1440);
    want(open > 50000 && under * 200 < open, "bajo techo no hay copos");
    // Los adornos: que cada uno salga con su modelo, que no choquen y que no haya fuera de su sitio
    GameData gd;
    if (!openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    want(festivePlaces(0x3C).empty() && festivePlaces(0).empty(), "fuera de Megaton no hay adornos");
    for (uint32_t place : {0xA74u, 0x3A35u}) {
        const std::vector<RefPlace>& all = festivePlaces(place);
        CellScene sc;
        addPlaced(esm, gd, all, sc);
        size_t tris = 0, right = 0;
        for (const Placement& p : sc.placements) {
            for (const NifShape& s : sc.models[size_t(p.model)].shapes) tris += s.indices.size() / 3;
            const RefPlace* at = festiveRef(place, p.refId);
            right += at && isFestive(p.refId) && p.ghost && std::fabs(p.m[12] - at->pos[0]) < 1 && std::fabs(std::hypot(p.m[0], p.m[1], p.m[2]) - at->scale) < 0.01f;
        }
        CollisionWorld cw;
        cw.build(sc);
        std::printf("adornos en %08X: %zu puestos de %zu, %zu triángulos, %zu que chocan\n", place, sc.placements.size(), all.size(), tris, cw.triangleCount());
        want(!all.empty() && sc.placements.size() == all.size() && right == all.size(), "están todos, en su sitio y a su tamaño");
        want(cw.triangleCount() == 0, "no chocan");
        for (const std::string& t : sc.textures) {
            std::vector<uint8_t> b;
            want(gd.read(t, b), ("falta la textura " + t).c_str());
        }
    }
    std::printf("%d comprobaciones, %d mal\n", done, bad);
    return bad ? 1 : 0;
}
