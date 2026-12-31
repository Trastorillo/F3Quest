// f3info gira <Data> <celda> <x,y,z de los pies> [segundos]
//     El jugador quieto en un interior, con la partida, los personajes y el combate de verdad, mirando a doce lados: lo que le cuesta
//     a la CPU cada cosa según hacia dónde mira. En las gafas todo va unas cinco veces más despacio.
#include "coop_player.h"

#include <chrono>
#include <functional>
#include <random>

#include "world/actor.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/compass.h"
#include "world/exposure.h"

namespace {
float rayAt(const float* o, const float* d, const CollisionTri& t, float far) {
    float e1[3], e2[3], s[3];
    for (int k = 0; k < 3; ++k) e1[k] = t.b[k] - t.a[k], e2[k] = t.c[k] - t.a[k], s[k] = o[k] - t.a[k];
    const float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
    const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (std::fabs(det) < 1e-8f) return far;
    const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
    const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
    const float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det, at = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
    return u < 0 || u > 1 || v < 0 || u + v > 1 || at < 0 ? far : std::min(far, at);
}
}  // namespace

int giraCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    float at[3];
    if (std::sscanf(argv[4], "%f,%f,%f", &at[0], &at[1], &at[2]) != 3) return 2;
    const float seconds = argc > 5 ? float(std::atof(argv[5])) : 3;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    const Record* cell = esm.byEditorId(argv[3]);
    CellScene sc;
    if (!cell || !buildCell(esm, gd, argv[3], sc, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    CollisionWorld cw;
    for (NifModel& m : sc.models) m.soft = false;  // la cuenta larga (trianglesIn) no lleva lo que no frena; los rayos, sí
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    // Los rayos, contra la cuenta larga: triángulo a triángulo
    {
        const float lo[3] = {-1e6f, -1e6f, -1e6f}, hi[3] = {1e6f, 1e6f, 1e6f};
        std::vector<CollisionTri> all;
        cw.trianglesIn(lo, hi, all);
        std::mt19937 rng(5);
        std::uniform_real_distribution<float> u(-1, 1);
        int wrong = 0, sight = 0, hits = 0;
        const int rays = 1500;
        for (int i = 0; i < rays; ++i) {
            const float o[3] = {at[0] + 600 * u(rng), at[1] + 600 * u(rng), at[2] + 100 + 150 * u(rng)};
            float d[3] = {u(rng), u(rng), i % 7 ? u(rng) : 0};
            if (i % 50 == 0) d[0] = d[1] = 0, d[2] = -1;
            const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), far = 1500;
            for (float& v : d) v /= l;
            float best = far;
            for (const CollisionTri& t : all) best = std::min(best, rayAt(o, d, t, far));
            CollisionWorld::RayHit h;
            const bool hit = cw.raycast(o, d, far, h);
            hits += hit;
            wrong += std::fabs((hit ? h.t : far) - best) > 0.01f;
            const float to[3] = {o[0] + d[0] * (far + 1), o[1] + d[1] * (far + 1), o[2] + d[2] * (far + 1)};
            sight += cw.lineOfSight(o, to) != (best >= far - 0.05f);
        }
        std::printf("%zu triángulos, %d rayos, %d tocan algo\n", all.size(), rays, hits);
        check(!wrong, "los rayos dan donde dice la cuenta larga (" + std::to_string(wrong) + ")");
        check(sight <= 1, "y las líneas de vista (" + std::to_string(sight) + ")");
    }
    Player p(esm, db, "Alice");
    CombatWorld combat(esm, gd);
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &combat;
    p.w->setHooks(h);
    if (!p.start() || !p.go(cell->formId)) return std::printf("no se llega\n"), 1;
    combat.setScene(&sc, &cw);
    Compass compass;
    float t = 0;
    const auto time = [](const std::function<void()>& f) {
        const auto s = std::chrono::steady_clock::now();
        f();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s).count();
    };
    const float dt = 1 / 36.0f;
    std::printf("mirando a   mundo  combate   bruj.  person.  exposic.  rayo   (ms por fotograma; el peor)\n");
    for (int k = -1; k < 12; ++k) {  // el primero, para que se asienten
        const float yaw = float(std::max(k, 0)) * 0.5236f, look[3] = {std::sin(yaw), std::cos(yaw), 0}, eye[3] = {at[0], at[1], at[2] + 112};
        double sum[6] = {}, worst = 0;
        int n = 0;
        for (float s = 0; s < seconds; s += dt, t += dt, ++n) {
            PlayerCombatInput in;
            for (int a = 0; a < 3; ++a) in.feet[a] = at[a], in.eye[a] = eye[a];
            in.look[0] = look[0], in.look[1] = look[1];
            combat.setAnimTime(t);
            double one[6];
            p.w->setPlayerPos(at, yaw), p.w->setPlayerLook(yaw);
            one[0] = time([&] { p.w->tick(dt); });
            one[1] = time([&] { combat.playerInput(in); });
            one[2] = time([&] { compass.update(dt, *p.w, &p.cs, &combat, eye, look); });
            one[3] = time([&] { p.cs.tick(dt); });
            one[4] = n % 8 ? 0 : time([&] { sceneLuminance(sc, cw, eye, yaw); });
            one[5] = time([&] { CollisionWorld::RayHit hit; cw.raycast(eye, look, 3000, hit); });
            if (p.w->menuOpen()) p.w->pressButton(0);
            double all = 0;
            for (int i = 0; i < 6; ++i) sum[i] += one[i], all += one[i];
            worst = std::max(worst, all);
        }
        if (k < 0) continue;
        std::printf("  %3d°   ", k * 30);
        for (double v : sum) std::printf("%7.3f ", v / n);
        std::printf("  %7.2f\n", worst);
    }
    return failures ? 1 : 0;
}
