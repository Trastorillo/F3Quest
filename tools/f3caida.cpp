// Órdenes de f3info para la caída con física de los muertos (src/world/ragdoll.*):
//   f3info caida <Data> --esqueletos        cuerpos y articulaciones que trae cada esqueleto, y qué no se sabe leer
//   f3info caida <Data> --topes             la postura de cada animación frente a los topes de las articulaciones
//   f3info caida <Data> <celda> [salida.png] [--activar filtro]... [--max n] [--a-la-vez n] [--limite n] [--revivir]
//       Mata uno a uno (o de n en n) a los personajes de la celda con el jugador a 2 m y sigue la caída hasta que se
//       congela: lo que tarda, si queda metido en el escenario o en el aire, si se abren las articulaciones o se
//       doblan de más, y lo que cuesta. El PNG: figuras de cápsulas, de lado, en cinco momentos de cada caída.
//   f3info caida <Data> --coste <celda> [--activar filtro]...   microsegundos por fotograma según cuántos caen, y
//       lo que cuesta la postura de un muerto congelado frente a la de la animación
//   f3info caida <Data> --fuera <mundo> <x> <y> [--max n]   en campo abierto: los personajes de alrededor mueren en n sitios
//       de esa celda, con física y con la animación, y se mira cuánto queda cada uno por debajo del suelo
//   f3info caida <Data> --lejos <celda> [--activar filtro]... [--max n]   mueren con el jugador lejos, y sin física, y al volver
//       a la celda: que acaben tendidos y no de pie ni cabeza abajo
//   f3info caida <Data> --pruebas <celda>   congelarse, volver a la celda, guardar, tiro, agarrar y los límites
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/nif.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/combat_anim.h"
#include "world/exterior.h"
#include "world/ground_shadow.h"
#include "world/ragdoll.h"
#include "world/savegame.h"

using namespace f3;

namespace {

int listSkeletons(const std::string& dir) {
    BsaArchive bsa;
    std::string err;
    if (!bsa.open(dir + "/Fallout - Meshes.bsa", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (const auto& e : bsa.entries()) {
        const std::string& path = e.path;
        if (path.size() < 13 || path.compare(path.size() - 13, 13, "\\skeleton.nif") != 0) continue;
        std::vector<uint8_t> buf;
        NifModel m;
        if (!bsa.read(e, buf, &err) || !loadNif(buf.data(), buf.size(), m, &err)) { std::printf("%s: no se lee\n", path.c_str()); continue; }
        NifRagdoll r;
        std::map<std::string, int> skipped;
        const bool ok = loadNifRagdoll(buf.data(), buf.size(), m, r, &skipped);
        float mass = 0;
        int hinges = 0;
        for (const auto& b : r.bodies) mass += b.mass;
        std::vector<int> joined(r.bodies.size(), 0);
        for (const auto& j : r.joints) joined[size_t(j.child)] = 1;
        std::string loose;  // sin articulación: el primero es la cadera; los demás irán fijos al de encima
        for (size_t b = 0; b < r.bodies.size(); ++b) if (!joined[b]) loose += " " + m.nodes[size_t(r.bodies[b].node)].name + "<" + (m.nodes[size_t(r.bodies[b].node)].parent < 0 ? "" : m.nodes[size_t(m.nodes[size_t(r.bodies[b].node)].parent)].name);
        for (const auto& j : r.joints) hinges += j.hinge;
        std::printf("%-46s %s %2zu cuerpos (masa %.0f), %2zu articulaciones (%d bisagras)", path.c_str(), ok ? "sí" : "NO",
                    r.bodies.size(), mass, r.joints.size(), hinges);
        std::printf(", sueltos:%s", loose.c_str());
        for (const auto& [t, k] : skipped) std::printf(", sin leer %s x%d", t.c_str(), k);
        std::puts("");
        if (path.find("_male\\") == std::string::npos) continue;
        for (const auto& j : r.joints) {
            const auto& c = r.bodies[size_t(j.child)];
            std::printf("    %-20s -> %-18s %s ángulo %.2f..%.2f cono %.2f plano %.2f..%.2f masa %.0f radio %.1f\n",
                        m.nodes[size_t(c.node)].name.c_str(), m.nodes[size_t(r.bodies[size_t(j.parent)].node)].name.c_str(),
                        j.hinge ? "bisagra" : "rótula ", j.minAngle, j.maxAngle, j.cone, j.planeMin, j.planeMax, c.mass, c.shapes[0].r);
        }
    }
    return 0;
}

bool openAll(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
        gd.addArchive(std::move(a));
    }
    return true;
}

const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// Las animaciones del juego respetan (casi) los topes: si el signo de un ángulo estuviera al revés, saltaría aquí
int checkLimits(const std::string& dir) {
    GameData gd;
    auto a = std::make_unique<BsaArchive>();
    std::string err;
    if (!a->open(dir + "/Fallout - Meshes.bsa", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    gd.addArchive(std::move(a));
    std::vector<uint8_t> buf;
    NifModel skel;
    const char* path = "meshes\\characters\\_male\\skeleton.nif";
    if (!gd.read(path, buf) || !loadNif(buf.data(), buf.size(), skel)) return 1;
    auto rd = std::make_shared<NifRagdoll>();
    if (!loadNifRagdoll(buf.data(), buf.size(), skel, *rd)) return 1;
    skel.ragdoll = rd;
    CombatAnimLibrary lib(gd);
    for (const char* f : {"locomotion\\mtidle.kf", "locomotion\\male\\mtfastforward.kf", "locomotion\\male\\mtforward.kf",
                          "idleanims\\mt_knockdownfaceup.kf", "idleanims\\mt_knockdownfacedown.kf"}) {
        auto kf = lib.load(std::string("meshes\\characters\\_male\\") + f);
        if (!kf) { std::printf("%s: no está\n", f); continue; }
        float worst = 0, gap = 0;
        for (int i = 0; i <= 20; ++i) {
            std::map<std::string, KfKey> k;
            kf->sample(kf->duration * float(i) / 20, k);
            std::vector<NifXform> w;
            poseSkeleton(skel, k, w);
            auto r = Ragdoll::create(skel, w, kIdentity);
            if (!r) return 1;
            worst = std::max(worst, r->limitError()), gap = std::max(gap, r->jointGap());
            if (i == 0) std::printf("%-42s %zu cuerpos, %zu articulaciones;", f, r->bodyCount(), r->jointCount());
        }
        std::printf(" lo que más se pasa de un tope: %.0f grados; separación %.3f\n", worst * 57.3f, gap);
    }
    return 0;
}

struct Canvas {
    int w, h;
    std::vector<uint8_t> rgb;
    Canvas(int a, int b) : w(a), h(b), rgb(size_t(a) * b * 3, 250) {}
    void dot(float x, float y, float r, const uint8_t c[3]) {
        for (int py = std::max(0, int(y - r)); py <= std::min(h - 1, int(y + r) + 1); ++py)
            for (int px = std::max(0, int(x - r)); px <= std::min(w - 1, int(x + r) + 1); ++px)
                if ((px - x) * (px - x) + (py - y) * (py - y) <= r * r) std::memcpy(&rgb[(size_t(py) * w + px) * 3], c, 3);
    }
    void line(float x0, float y0, float x1, float y1, float r, const uint8_t c[3]) {
        const int n = int(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) + 1;
        for (int i = 0; i <= n; ++i) dot(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, r, c);
    }
};

struct Options {
    std::string cell, png;
    std::vector<std::string> enable;
    int maxActors = 8, together = 1, limit = 3;
    bool revive = false;  // los que ya están muertos en el sitio, en pie antes de caer
    bool cost = false, tests = false, away = false;
};

int runCell(const std::string& dir, const Options& o) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, o.cell, sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    auto low = [](std::string s) { for (char& c : s) c = char(std::tolower(uint8_t(c))); return s; };
    for (Placement& p : sc.placements) {
        const Record* b = p.actor && p.hidden ? esm.byFormId(p.baseId) : nullptr;
        for (const std::string& f : o.enable)
            if (b && low(esm.editorId(*b)).find(low(f)) != std::string::npos) p.hidden = p.disabled = false;
    }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    w.ragdollLimits.maxActive = o.limit;
    w.setScene(&sc, &cw);
    std::vector<uint32_t> refs;
    for (const Combatant& c : w.combatants())
        if (!c.off && int(refs.size()) < o.maxActors) refs.push_back(c.ref);
    if (o.revive)
        for (uint32_t r : refs) w.resurrect(r);
    if (refs.empty()) { std::printf("no hay personajes activos en %s\n", o.cell.c_str()); return 1; }
    auto gather = [&](const float lo[3], const float hi[3], std::vector<CollisionTri>& out) { cw.trianglesIn(lo, hi, out); };
    const float dt = 1.0f / 72;
    PlayerCombatInput in;
    auto stand = [&](const Combatant& c, int k) {
        const float a = 0.9f + float(k) * 1.7f;  // cada uno recibe el golpe por un lado
        in.feet[0] = c.pos[0] + std::sin(a) * 140, in.feet[1] = c.pos[1] + std::cos(a) * 140, in.feet[2] = c.pos[2];
        std::memcpy(in.eye, in.feet, sizeof(in.eye));
        in.eye[2] += 110;
        w.playerInput(in);
    };

    if (o.away) {
        // Lo más alto de su esqueleto y su cabeza, sobre sus pies
        struct Tall { float top = -1e9f, head = 0; };
        auto tall = [&](CombatWorld& in, uint32_t ref) {
            Tall t;
            const Combatant& c = *in.combatant(ref);
            const Placement& p = c.scene->placements[size_t(c.placement)];
            const NifModel& sk = *c.scene->rigs[size_t(c.scene->modelRig[size_t(p.model)])].skeleton;
            std::vector<NifXform> world;
            if (!in.actorPose(c.scene, c.placement, world)) poseSkeleton(sk, {}, world);
            float floor = c.pos[2];
            cw.groundHeight(c.pos[0], c.pos[1], c.pos[2] + 40, c.pos[2] - 300, floor);
            for (size_t i = 0; i < world.size() && i < sk.nodes.size(); ++i) {
                if (sk.nodes[i].name.rfind("Bip01", 0) != 0) continue;
                const float* x = world[i].t;
                const float z = p.m[2] * x[0] + p.m[6] * x[1] + p.m[10] * x[2] + p.m[14] - floor;
                t.top = std::max(t.top, z);
                if (low(sk.nodes[i].name) == "bip01 head") t.head = z;
            }
            return t;
        };
        int bad = 0;
        std::printf("%-28s %8s | %-24s | %-24s | %-24s\n", "personaje", "de pie", "lejos: alto, cabeza", "sin física", "al volver a la celda");
        for (uint32_t ref : refs) {
            const Combatant& c = *w.combatant(ref);
            if (c.state == Combatant::kDead) continue;  // ya estaba muerto en los datos
            const Tall up = tall(w, ref);
            std::string line;
            char b[120];
            bool ok = true;
            for (int how = 0; how < 3; ++how) {
                CombatWorld other(esm, gd);
                other.ragdollLimits.on = how == 0;
                other.setScene(&sc, &cw);
                in.feet[0] = c.pos[0] + 5000, in.feet[1] = c.pos[1], in.feet[2] = c.pos[2];
                std::memcpy(in.eye, in.feet, sizeof(in.eye));
                other.playerInput(in);
                other.kill(ref, 0);
                for (int f = 0; f < (how == 2 ? 2 : 72 * 8); ++f) other.tick(dt);
                if (how == 2) other.setScene(nullptr, nullptr), other.setScene(&sc, &cw), other.playerInput(in), other.tick(dt);
                const Tall t = tall(other, ref);
                // Con física manda ella: basta con que no haya quedado tan alto como de pie (un centauro se queda sentado)
                // Sin ella, los de cuatro patas se quedan patas arriba; lo que no puede ser es la cabeza en el suelo y los pies en alto
                const bool lies = t.top > -20 && (other.combatant(ref)->ragdoll ? t.top < std::max(up.top, 60.0f) : t.top < 60 || t.head > 0.2f * t.top);
                ok = ok && lies;
                std::snprintf(b, sizeof b, " | %5.0f %5.0f %-8s %s", t.top, t.head, other.combatant(ref)->ragdoll ? "física" : "", lies ? "    " : "MAL ");
                line += b;
            }
            bad += !ok;
            std::printf("%-28s %8.0f%s\n", c.edid.c_str(), up.top, line.c_str());
        }
        std::printf("%d mal de %zu\n", bad, refs.size());
        return bad ? 1 : 0;
    }

    if (o.cost) {
        // La postura de cada fotograma: animación de muerte, cayendo y congelado
        auto poseUs = [&](const Combatant& c) {
            std::vector<NifXform> world;
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 2000; ++i) w.actorPose(c.scene, c.placement, world);
            return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 2000;
        };
        stand(*w.combatant(refs[0]), 0);
        w.ragdollLimits.on = false;
        w.kill(refs[0], kHookPlayerRef);
        for (int i = 0; i < 72 * 3; ++i) w.tick(dt);
        std::printf("postura de un muerto con la animación: %.1f us por fotograma\n", poseUs(*w.combatant(refs[0])));
        w.resurrect(refs[0]);
        w.ragdollLimits.on = true;
        for (int n = 1; n <= std::min(int(refs.size()), 5); ++n) {
            w.ragdollLimits.maxActive = n;
            std::vector<double> us;
            for (int rep = 0; rep < 6; ++rep) {
                for (int i = 0; i < n; ++i) stand(*w.combatant(refs[size_t(i)]), i + rep), w.kill(refs[size_t(i)], kHookPlayerRef);
                for (int f = 0; f < 72 * 13; ++f) {
                    w.tick(dt);
                    if (w.ragdollStats().active == 0) break;
                    if (w.ragdollStats().active == n) us.push_back(w.ragdollStats().lastUs);
                }
                if (rep == 0 && n == 1) std::printf("postura de un muerto congelado: %.1f us por fotograma\n", poseUs(*w.combatant(refs[0])));
                for (int i = 0; i < n; ++i) w.resurrect(refs[size_t(i)]);
            }
            std::sort(us.begin(), us.end());
            double sum = 0;
            for (double u : us) sum += u;
            if (!us.empty())
                std::printf("%d cayendo a la vez: media %.0f us, 99%% %.0f us, peor %.0f us (%zu fotogramas)\n", n, sum / double(us.size()),
                            us[us.size() * 99 / 100], us.back(), us.size());
        }
        return 0;
    }

    if (o.tests) {
        int failed = 0;
        auto check = [&](const char* what, bool ok, float v) { std::printf("%-62s %s (%.2f)\n", what, ok ? "bien" : "MAL", v); failed += !ok; };
        auto settle = [&](float secs) { for (float t = 0; t < secs; t += dt) { w.tick(dt); if (!w.ragdollStats().active) break; } };
        auto caps = [&](uint32_t ref) { std::vector<Ragdoll::Capsule> c; if (const auto& r = w.combatant(ref)->ragdoll) r->capsules(c); return c; };
        auto apart = [](const std::vector<Ragdoll::Capsule>& a, const std::vector<Ragdoll::Capsule>& b) {
            if (a.empty() || a.size() != b.size()) return 1e9f;
            float m = 0;
            for (size_t i = 0; i < a.size(); ++i)
                for (int k = 0; k < 3; ++k) m = std::max({m, std::fabs(a[i].a[k] - b[i].a[k]), std::fabs(a[i].b[k] - b[i].b[k])});
            return m;
        };
        const uint32_t ref = refs[0];
        stand(*w.combatant(ref), 0);
        w.kill(ref, kHookPlayerRef);
        settle(13);
        const auto lying = caps(ref);
        check("se congela", !lying.empty() && w.combatant(ref)->ragdoll->frozen(), w.combatant(ref)->ragdoll ? w.combatant(ref)->ragdoll->age() : -1);
        for (int i = 0; i < 144; ++i) w.tick(dt);
        check("congelado no se mueve en 2 s", apart(lying, caps(ref)) == 0, apart(lying, caps(ref)));
        w.setScene(nullptr, nullptr), w.setScene(&sc, &cw), w.playerInput(in);
        check("al volver a la celda, igual", apart(lying, caps(ref)) < 0.1f, apart(lying, caps(ref)));
        {
            SaveWriter sw;
            w.save(sw);
            CombatWorld other(esm, gd);
            SaveReader sr(sw.out.data(), sw.out.size());
            const bool ok = other.load(sr);
            other.setScene(&sc, &cw);
            std::vector<Ragdoll::Capsule> c;
            if (const auto& r = other.combatant(ref)->ragdoll) r->capsules(c);
            check("guardar y cargar la partida, igual", ok && apart(lying, c) < 0.1f, apart(lying, c));
        }
        {   // un tiro al tronco del muerto, desde el jugador
            float c[3];
            w.combatant(ref)->ragdoll->rootPos(c);
            const float from[3] = {c[0], c[1] + 5, c[2] + 60};
            float d[3] = {c[0] - from[0], c[1] - from[1], c[2] - from[2]}, l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (float& v : d) v /= l;
            const Record* gun = esm.byEditorId("Weap10mmPistol");
            w.playerFired(gun ? gun->formId : 0, from, d);
            check("un tiro lo despierta", !w.combatant(ref)->ragdoll->frozen(), w.combatant(ref)->ragdoll->maxSpeed());
            settle(13);
            check("y se vuelve a congelar", w.combatant(ref)->ragdoll->frozen(), w.combatant(ref)->ragdoll->age());
        }
        {   // agarrarlo por donde está la cadera y tirar 80 unidades hacia arriba y a un lado
            float c[3], e[3];
            w.combatant(ref)->ragdoll->rootPos(c);
            in.grab = in.handPose = true;
            std::memcpy(in.hand, c, sizeof(c));
            w.playerInput(in), w.tick(dt);
            check("la mano lo agarra", w.grabbingBody(), 0);
            for (int i = 0; i < 144; ++i) in.hand[2] = c[2] + 60.0f * std::min(1.0f, i / 72.0f), w.playerInput(in), w.tick(dt);
            w.combatant(ref)->ragdoll->rootPos(e);
            check("sube con la mano", e[2] - c[2] > 30, e[2] - c[2]);
            in.grab = false, w.playerInput(in);
            settle(13);
            w.combatant(ref)->ragdoll->rootPos(e);
            check("al soltarlo cae y se congela", w.combatant(ref)->ragdoll->frozen() && e[2] - c[2] < 25, e[2] - c[2]);
        }
        if (refs.size() >= 5) {  // más de los permitidos a la vez
            const int before = w.ragdollStats().started;
            for (int i = 1; i < 5; ++i) stand(*w.combatant(refs[size_t(i)]), i), w.kill(refs[size_t(i)], kHookPlayerRef);
            check("cuatro muertes a la vez: solo tres con física", w.ragdollStats().started - before == 3, float(w.ragdollStats().started - before));
            settle(13);
        }
        w.resurrect(ref);
        for (float& v : in.feet) v += 5000;
        w.playerInput(in);
        w.kill(ref, 0);
        const Combatant& far = *w.combatant(ref);
        const bool acts = far.anims && (!far.anims->deaths.empty() || far.anims->getUp);
        check(acts ? "lejos del jugador, con la animación" : "lejos del jugador y sin animación de muerte, con física", acts == !far.ragdoll, 0);
        std::printf("%d fallos\n", failed);
        return failed != 0;
    }

    w.log = [](const std::string& s) { if (s.find("caída de") != std::string::npos) std::printf("%s\n", s.c_str()); };
    const int kW = 230, kH = 210;
    Canvas cv(kW * 5, kH * int(refs.size()));
    static const uint8_t kFloor[3] = {190, 190, 190};
    static const uint8_t kColors[12][3] = {{70, 90, 140}, {200, 90, 60}, {60, 150, 110}, {210, 160, 50}, {120, 90, 170}, {80, 160, 200},
                                           {160, 70, 100}, {110, 140, 60}, {60, 120, 160}, {190, 120, 160}, {130, 110, 80}, {90, 90, 90}};
    auto draw = [&](const Combatant& c, const float home[3], int col, int row) {
        const float sc2 = 1.25f, ox = float(col * kW) + kW * 0.5f, oy = float(row * kH) + kH - 45.0f;
        // El suelo bajo el corte, de verdad
        for (int x = -88; x <= 88; ++x) {
            float g;
            if (cw.groundHeight(home[0] + float(x), home[1], home[2] + 70, home[2] - 60, g)) cv.dot(ox + float(x) * sc2, oy - (g - home[2]) * sc2, 1.2f, kFloor);
        }
        std::vector<Ragdoll::Capsule> caps;
        if (c.ragdoll) c.ragdoll->capsules(caps);
        std::sort(caps.begin(), caps.end(), [](const auto& a, const auto& b) { return a.a[1] > b.a[1]; });
        for (const auto& k : caps)
            cv.line(ox + (k.a[0] - home[0]) * sc2, oy - (k.a[2] - home[2]) * sc2, ox + (k.b[0] - home[0]) * sc2,
                    oy - (k.b[2] - home[2]) * sc2, std::max(2.0f, k.r * sc2 * 0.8f), kColors[k.body % 12]);
    };
    int bad = 0;
    std::printf("%-26s %5s %9s %9s %9s %9s %8s\n", "personaje", "s", "separa", "tope", "metido", "en aire", "peor sep");
    for (size_t first = 0; first < refs.size(); first += size_t(o.together)) {
        const size_t last = std::min(refs.size(), first + size_t(o.together));
        std::vector<std::vector<float>> home;
        for (size_t i = first; i < last; ++i) {
            const Combatant& c = *w.combatant(refs[i]);
            home.push_back({c.pos[0], c.pos[1], c.pos[2]});
            if (c.state == Combatant::kDead) { std::printf("%-26s ya lo había matado otro\n", c.edid.c_str()); continue; }
            stand(c, int(i));
            w.kill(refs[i], kHookPlayerRef);
            if (!w.combatant(refs[i])->ragdoll) std::printf("%-26s cae con la animación\n", c.edid.c_str());
        }
        // Lo que se separa un hueso de su padre respecto a cuando estaba en pie: la malla se estira eso
        const auto bones = [&](uint32_t ref) {
            const Combatant& c = *w.combatant(ref);
            std::vector<NifXform> world;
            std::vector<float> far;
            const int model = c.scene->placements[size_t(c.placement)].model;
            const int ri = model >= 0 && size_t(model) < c.scene->modelRig.size() ? c.scene->modelRig[size_t(model)] : -1;
            if (ri < 0 || !w.actorPose(c.scene, c.placement, world)) return far;
            const auto& nodes = c.scene->rigs[size_t(ri)].skeleton->nodes;
            for (size_t n = 0; n < nodes.size() && n < world.size(); ++n) {
                const NifXform& up = world[size_t(std::max(0, nodes[n].parent))];
                far.push_back(std::hypot(world[n].t[0] - up.t[0], world[n].t[1] - up.t[1], world[n].t[2] - up.t[2]));
            }
            return far;
        };
        std::vector<std::vector<float>> whole;
        for (size_t i = first; i < last; ++i) whole.push_back(bones(refs[i]));
        std::vector<float> gap(last - first, 0);
        std::vector<float> rise(last - first, 0), hip(last - first, -1e9f);  // lo que sube la cadera
        std::vector<int> open(last - first, 0);  // fotogramas con una articulación abierta más de 3 unidades (4 cm)
        const float shots[4] = {0, 0.25f, 0.5f, 1.0f};
        int next = 0;
        for (float t = 0; t < 13; t += dt) {
            if (next < 4 && t >= shots[next]) {
                for (size_t i = first; i < last; ++i) draw(*w.combatant(refs[i]), home[i - first].data(), next, int(i));
                ++next;
            }
            w.tick(dt);
            for (size_t i = first; i < last; ++i)
                if (const auto& r = w.combatant(refs[i])->ragdoll) gap[i - first] = std::max(gap[i - first], r->jointGap()), open[i - first] += r->jointGap() > 3, [&] {
                    float p[3];
                    r->rootPos(p);
                    if (hip[i - first] < -1e8f) hip[i - first] = p[2];
                    rise[i - first] = std::max(rise[i - first], p[2] - hip[i - first]);
                }();
            if (t > 1.1f && w.ragdollStats().active == 0) break;
        }
        for (size_t i = first; i < last; ++i) {
            const Combatant& c = *w.combatant(refs[i]);
            draw(c, home[i - first].data(), 4, int(i));
            if (!c.ragdoll) continue;
            const Ragdoll& r = *c.ragdoll;
            float g = -1e9f, root[3];
            r.rootPos(root);
            cw.groundHeight(root[0], root[1], root[2] + 10, root[2] - 2000, g);
            const float in2 = r.penetration(gather), air = root[2] - g;
            float stretch = 0;
            const std::vector<float> now = bones(refs[i]);
            for (size_t n = 2; n < now.size() && now.size() == whole[i - first].size(); ++n) stretch = std::max(stretch, std::fabs(now[n] - whole[i - first][n]));
            const bool wrong = !r.frozen() || r.jointGap() > 2 || r.limitError() > 0.35f || in2 > 2.5f || stretch > 12 || air > 45 || rise[i - first] > 30;
            bad += wrong;
            std::printf("%-26s %5.1f %9.2f %8.0f° %9.2f %9.1f %8.2f (%d fot.) sube %.0f, estira %.1f%s\n", c.edid.c_str(), r.age(), r.jointGap(), r.limitError() * 57.3f, in2,
                        air, gap[i - first], open[i - first], rise[i - first], stretch, wrong ? "  <-- MAL" : "");
        }
    }
    std::printf("%d mal de %zu; %d con física\n", bad, refs.size(), w.ragdollStats().started);
    if (!o.png.empty() && writePng(o.png, cv.w, cv.h, cv.rgb)) std::printf("%s\n", o.png.c_str());
    return 0;
}

// Las manchas de debajo de las cosas, celda a celda: cuánto trozo queda en el aire, sobre lo que tiene debajo. La de una piedra se
// buscaba el suelo en la propia piedra
int checkStains(const std::string& dir, const std::string& world, int cx, int cy, int reach) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!openAll(dir, esm, gd)) return 1;
    Worldspace ws;
    if (!ws.open(esm, world, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    LandTextures tex(esm, gd);
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    for (int dy = -reach; dy <= reach; ++dy)
        for (int dx = -reach; dx <= reach; ++dx) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
            c->collision.build(c->scene);
            if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);  // como ExteriorStreamer
            cells[{cx + dx, cy + dy}] = std::move(c);
        }
    auto land = [&](float x, float y, float& z) {
        auto i = cells.find({cellCoord(x), cellCoord(y)});
        if (i == cells.end() || !i->second->hasLand) return false;
        z = i->second->terrain.heightAt(x, y);
        return true;
    };
    auto ground = [&](float x, float y, float top, float bottom, float& z) {  // como ExteriorView::groundHeight
        float best = bottom, h;
        bool any = false;
        for (auto& [k, c] : cells)
            if (std::abs(k.first - cellCoord(x)) <= 1 && std::abs(k.second - cellCoord(y)) <= 1 && c->collision.groundHeight(x, y, top, best, h) && h >= best) best = h, any = true;
        if (land(x, y, h) && h <= top && h >= best) best = h, any = true;
        if (any) z = best;
        return any;
    };
    float share[2] = {};
    size_t squares[2] = {};
    int stains[2] = {};
    for (int now = 0; now < 2; ++now) {  // como antes, y como ahora
        size_t points = 0, air = 0;
        float worst = 0;
        double ms = 0, top = 0;
        int frames = 0;
        for (auto& [k, c] : cells)
            for (int spot = 0; spot < 9; ++spot) {
                FxView eye;
                eye.eye[0] = (float(k.first) + (float(spot % 3) + 0.5f) / 3) * 4096, eye.eye[1] = (float(k.second) + (float(spot / 3) + 0.5f) / 3) * 4096;
                float z;
                if (!land(eye.eye[0], eye.eye[1], z)) continue;
                eye.eye[2] = z + 110;
                GroundShadows shadows;
                shadows.sunAt = [](const float*) { return 1.0f; };
                if (now) shadows.land = land;
                FxFrame frame;
                const float sun[3] = {0.15f, -0.33f, 0.93f};
                for (int i = 0; i < 40; ++i) {
                    const auto t0 = std::chrono::steady_clock::now();
                    shadows.begin(eye, sun, 1), shadows.add(c->scene), shadows.build(frame, 1, ground);
                    const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    if (i) ms += took, top = std::max(top, took), ++frames;
                }
                stains[now] += shadows.objects, squares[now] += frame.vertices.size() / 4;
                for (size_t q = 0; q + 3 < frame.vertices.size(); q += 4) {
                    const FxVertex* v = &frame.vertices[q];
                    for (int n = 0; n < 9; ++n) {
                        const float s = (float(n % 3) + 0.5f) / 3, t = (float(n / 3) + 0.5f) / 3, w[4] = {(1 - s) * (1 - t), s * (1 - t), s * t, (1 - s) * t};
                        float p[3] = {frame.origin[0], frame.origin[1], frame.origin[2]}, dark = 0, h;
                        for (int i = 0; i < 4; ++i) {
                            for (int j = 0; j < 3; ++j) p[j] += w[i] * v[i].pos[j];
                            dark += w[i] * float(v[i].color[3]);
                        }
                        if (dark < 12) continue;
                        ++points;
                        if (land(p[0], p[1], h) && h > p[2] + 1) continue;  // enterrado: no se ve
                        if (!ground(p[0], p[1], p[2] + 1, p[2] - 500, h)) continue;
                        const float gap = p[2] - h;
                        if (gap > 6 && std::getenv("F3_MANCHAS")) {
                            float l = 0, own[4] = {};
                            land(p[0], p[1], l);
                            for (int i = 0; i < 4; ++i) land(v[i].pos[0] + frame.origin[0], v[i].pos[1] + frame.origin[1], own[i]), own[i] = v[i].pos[2] + frame.origin[2] - own[i];
                            std::printf("  %d: a %.0f del suelo y %.0f del terreno, cuadro %zu de %.0f, %.0f oscuro, alturas %.0f %.0f %.0f %.0f\n", now, gap, p[2] - l, q / 4, std::hypot(v[2].pos[0] - v[0].pos[0], v[2].pos[1] - v[0].pos[1]), dark,
                                        own[0], own[1], own[2], own[3]);
                        }
                        worst = std::max(worst, gap), air += gap > 6;
                    }
                }
            }
        share[now] = points ? float(air) / float(points) : 0;
        std::printf("%s: %d manchas (%zu cuadros), %.1f %% en el aire, la que más a %.0f; %.3f ms de media y %.2f como mucho\n", now ? "ahora" : "antes", stains[now], squares[now], share[now] * 100, worst,
                    frames ? ms / frames : 0, top);
    }
    const bool bad = share[1] > 0.03f || share[1] > share[0] / 2 || squares[1] < squares[0] * 0.8f || !stains[1];
    std::puts(bad ? "MAL" : "OK");
    return bad;
}

// Matar en sitios al azar del exterior, donde el terreno no está en la colisión de las celdas
int runLand(const std::string& dir, const std::string& world, int cx, int cy, int count) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!openAll(dir, esm, gd)) return 1;
    Worldspace ws;
    if (!ws.open(esm, world, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    LandTextures tex(esm, gd);
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
            c->collision.build(c->scene);
            placeActorsOnGround(c->scene, c->collision);
            if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);  // como ExteriorStreamer
            cells[{cx + dx, cy + dy}] = std::move(c);
        }
    CombatWorld w(esm, gd);
    w.terrain = [&](float x, float y, float& z) {
        auto i = cells.find({cellCoord(x), cellCoord(y)});
        if (i == cells.end() || !i->second->hasLand) return false;
        z = i->second->terrain.heightAt(x, y);
        return true;
    };
    for (auto& [k, c] : cells) w.addArea(&c->scene, &c->collision);
    auto ground = [&](float x, float y, float top, float& z) {
        float h;
        bool any = w.terrain(x, y, z);
        for (auto& [k, c] : cells)
            if (c->collision.groundHeight(x, y, top, any ? z : top - 3000, h) && (!any || h > z)) z = h, any = true;
        return any;
    };
    std::vector<uint32_t> refs;
    for (const Combatant& c : w.combatants()) {
        const Placement& p = c.scene->placements[size_t(c.placement)];
        if (p.model >= 0 && size_t(p.model) < c.scene->modelRig.size() && c.scene->modelRig[size_t(p.model)] >= 0) refs.push_back(c.ref);
    }
    if (refs.empty()) { std::printf("no hay personajes en %s %d,%d\n", world.c_str(), cx, cy); return 1; }
    for (uint32_t r : refs) {
        Combatant& c = *w.combatant(r);
        c.scene->placements[size_t(c.placement)].hidden = c.off = true;
    }
    int bad = 0, stains = 0;
    std::map<std::string, std::array<float, 2>> spread;  // por personaje: lo que mide su sombra y a dónde llega el hueso más apartado
    unsigned dice = 7;
    auto rnd = [&] { dice = dice * 1664525u + 1013904223u; return float(dice >> 8) / 16777216.0f; };
    const float dt = 1.0f / 72;
    for (bool physics : {true, false}) {
        w.ragdollLimits.on = physics;
        int n = 0, sunk = 0, falling = 0, floating = 0, through = 0;
        float worst = 0, sum = 0, high = 0;
        for (int tries = 0; n < count && tries < count * 20; ++tries) {
            const float x = (float(cx) + 0.05f + 0.9f * rnd()) * 4096, y = (float(cy) + 0.05f + 0.9f * rnd()) * 4096;
            float g, gx, gy;
            if (!ground(x, y, 1e5f, g) || !ground(x + 20, y, g + 60, gx) || !ground(x, y + 20, g + 60, gy)) continue;
            const float slope = std::hypot(gx - g, gy - g) / 20;
            if (slope > 1) continue;
            Combatant& c = *w.combatant(refs[size_t(n) % refs.size()]);
            c.scene->placements[size_t(c.placement)].hidden = c.off = false;
            w.resurrect(c.ref);
            c.pos[0] = x, c.pos[1] = y, c.pos[2] = g;
            float* m = c.scene->placements[size_t(c.placement)].m;
            m[12] = x, m[13] = y, m[14] = g;
            PlayerCombatInput in;
            const float a = rnd() * 6.2832f;
            in.feet[0] = x + std::sin(a) * 140, in.feet[1] = y + std::cos(a) * 140, in.feet[2] = g;
            std::memcpy(in.eye, in.feet, sizeof(in.eye)), in.eye[2] += 110;
            w.playerInput(in);
            w.kill(c.ref, kHookPlayerRef);
            for (float t = 0; t < 13; t += dt) {
                w.tick(dt);
                if (c.ragdoll ? c.ragdoll->frozen() : t > 4) break;
            }
            // Lo más hundido: el centro de cada cápsula, o de cada hueso, por debajo del suelo que tiene ahí
            float deep = 0, air = 1e9f;  // y lo que le falta para tocar algo
            auto look = [&](const float* q) {
                float h;
                // Con la animación, solo el terreno: no sabe nada de las piedras que tenga al lado
                if (physics ? ground(q[0], q[1], q[2] + 40, h) : w.terrain(q[0], q[1], h)) deep = std::max(deep, h - q[2]);
                if (ground(q[0], q[1], q[2] + 40, h)) air = std::min(air, q[2] - h);
            };
            std::vector<NifXform> pose;
            if (c.ragdoll) {
                std::vector<Ragdoll::Capsule> caps;
                c.ragdoll->capsules(caps);
                // La cadera, contra todo; las demás piezas, contra el terreno (una pata que atraviesa una piedra se cuenta aparte)
                float root[3], h;
                c.ragdoll->rootPos(root);
                look(root);
                float inside = 0;
                for (const auto& k : caps)
                    for (const float* q : {k.a, k.b}) {
                        if (w.terrain(q[0], q[1], h)) deep = std::max(deep, h - q[2]);
                        if (ground(q[0], q[1], q[2] + 40, h)) air = std::min(air, q[2] - h), inside = std::max(inside, h - q[2]);
                    }
                through += inside > 5 && deep <= 5;
            } else if (w.actorPose(c.scene, c.placement, pose)) {
                const ActorRig& rig = c.scene->rigs[size_t(c.scene->modelRig[size_t(c.scene->placements[size_t(c.placement)].model)])];
                for (size_t i = 0; i < pose.size() && i < rig.skeleton->nodes.size(); ++i) {
                    if (rig.skeleton->nodes[i].name.rfind("Bip01", 0) != 0) continue;
                    const float* t = pose[i].t;
                    float q[3];
                    for (int k = 0; k < 3; ++k) q[k] = m[k] * t[0] + m[4 + k] * t[1] + m[8 + k] * t[2] + m[12 + k];
                    look(q);
                }
            }
            // Su sombra: la mancha y la alargada, con el sol bajo. Ninguna puede ser mucho mayor que él
            if (std::vector<NifXform> dead; w.actorPose(c.scene, c.placement, dead)) {
                const Placement& p = c.scene->placements[size_t(c.placement)];
                const ActorRig& rig = c.scene->rigs[size_t(c.scene->modelRig[size_t(p.model)])];
                CellScene one;
                one.placements.push_back(p), one.placements[0].model = 0, one.models.resize(1);
                GroundShadows shadows;
                FxView eye;
                FxFrame frame;
                float root[3] = {m[12], m[13], m[14]}, bone = 0, wide = 0;
                if (c.ragdoll) c.ragdoll->rootPos(root);
                for (int k = 0; k < 3; ++k) one.placements[0].center[k] = root[k], eye.eye[k] = root[k];
                eye.eye[1] -= 200, eye.eye[2] += 110;
                const float sun[3] = {0.8f, 0, 0.6f};
                shadows.begin(eye, sun, 1);
                shadows.pose(one, 0, *rig.skeleton, dead);
                shadows.add(one);
                shadows.build(frame, 1, [&](float x, float y, float top, float low, float& z) { return ground(x, y, top, z) && z > low; });
                for (const FxVertex& v : frame.vertices) wide = std::max(wide, std::hypot(v.pos[0] + frame.origin[0] - root[0], v.pos[1] + frame.origin[1] - root[1]));
                for (size_t i = 0; i < dead.size(); ++i) {
                    const float* t = dead[i].t;
                    float q[3];
                    for (int k = 0; k < 3; ++k) q[k] = m[k] * t[0] + m[4 + k] * t[1] + m[8 + k] * t[2] + m[12 + k] - root[k];
                    const float d = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
                    if (d > 400 && std::getenv("F3_HUESOS")) std::printf("    %s: %s a %.0f\n", c.edid.c_str(), rig.skeleton->nodes[i].name.c_str(), d);
                    bone = std::max(bone, d);
                }
                auto& most = spread[c.edid + (physics ? " (física)" : " (animación)")];
                most[0] = std::max(most[0], wide), most[1] = std::max(most[1], bone);
                stains += !(wide < 700);
            }
            const bool wrong = deep > (physics ? 5.0f : 12.0f);
            const bool loose = c.ragdoll && !c.ragdoll->frozen();
            falling += loose;
            if (loose && falling <= 4)
                std::printf("  %-26s no se para: %.1f s, a %.0f u/s, %d cayendo, off %d, estado %d\n", c.edid.c_str(), c.ragdoll->age(), c.ragdoll->maxSpeed(),
                            w.ragdollStats().active, int(c.off), int(c.state));
            if (air > 30 && ++floating <= 4) std::printf("  %-26s en %.0f %.0f: a %.0f del suelo\n", c.edid.c_str(), x, y, air);
            ++n, sunk += wrong, sum += deep, worst = std::max(worst, deep), high = std::max(high, air);
            if (wrong && sunk <= 4)
                std::printf("  %-26s en %.0f %.0f, cuesta de %.0f grados: %.0f por debajo (%s; inclinado %.2f %.2f, sube %.0f, alto %.0f)\n", c.edid.c_str(), x, y, std::atan(slope) * 57.3f, deep,
                            c.ragdoll ? "física" : c.anim.flip >= 0 ? "se da la vuelta" : c.anim.reverse ? "al revés" : "animación", c.anim.slope[0], c.anim.slope[1], c.anim.lift, c.anim.flipHeight);
            c.scene->placements[size_t(c.placement)].hidden = c.off = true;
        }
        bad += sunk + falling + floating;
        std::printf("%s %d,%d %s: %d muertes, %d hundidos, %d sin parar, %d en el aire, %d con una pata en una piedra; por debajo, media %.1f y peor %.1f; el que menos toca, a %.0f\n", world.c_str(), cx, cy,
                    physics ? "con física" : "con animación", n, sunk, falling, floating, through, n ? sum / float(n) : 0.0f, worst, high);
    }
    for (const auto& [who, far] : spread) std::printf("  sombra hasta %5.0f, hueso hasta %5.0f  %s\n", far[0], far[1], who.c_str());
    std::printf("%d sombras demasiado grandes\n", stains);
    bad += stains;
    std::puts(bad ? "MAL" : "OK");
    return bad ? 1 : 0;
}

}  // namespace

int dePieCommand(const EsmFile& esm, const GameData& gd, int argc, char** argv);  // f3depie.cpp

int caidaCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string dir = argv[2];
    if (std::string(argv[3]) == "--esqueletos") return listSkeletons(dir);
    if (std::string(argv[3]) == "--topes") return checkLimits(dir);
    if (std::string(argv[3]) == "--de-pie") {
        EsmFile esm;
        GameData gd;
        return !openAll(dir, esm, gd) || dePieCommand(esm, gd, argc - 4, argv + 4);
    }
    if (std::string(argv[3]) == "--manchas" && argc >= 7) return checkStains(dir, argv[4], std::atoi(argv[5]), std::atoi(argv[6]), argc >= 8 ? std::atoi(argv[7]) : 1);
    if (std::string(argv[3]) == "--fuera" && argc >= 7)
        return runLand(dir, argv[4], std::atoi(argv[5]), std::atoi(argv[6]), argc >= 9 && std::string(argv[7]) == "--max" ? std::atoi(argv[8]) : 40);
    Options o;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--activar" && i + 1 < argc) o.enable.push_back(argv[++i]);
        else if (a == "--revivir") o.revive = true;
        else if (a == "--max" && i + 1 < argc) o.maxActors = std::atoi(argv[++i]);
        else if (a == "--a-la-vez" && i + 1 < argc) o.together = std::max(1, std::atoi(argv[++i]));
        else if (a == "--limite" && i + 1 < argc) o.limit = std::atoi(argv[++i]);
        else if (a == "--coste") o.cost = true;
        else if (a == "--pruebas") o.tests = true;
        else if (a == "--lejos") o.away = true;
        else if (o.cell.empty()) o.cell = a;
        else o.png = a;
    }
    return o.cell.empty() ? 2 : runCell(dir, o);
}
