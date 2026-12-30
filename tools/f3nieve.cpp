// f3info nieve <Data>: la nevada de Año Nuevo (world/new_year.h). Qué día sale, en qué mundos, que no nieve bajo techo y que
// no se pase de partículas. Sale con 1 si algo no cumple.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>

#include "data/game_files.h"
#include "world/new_year.h"

using namespace f3;

int nieveCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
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
    std::printf("%d comprobaciones, %d mal\n", done, bad);
    return bad ? 1 : 0;
}
