// f3info rocas <Data> [opciones]: ¿se puede acabar metido dentro de una roca del Yermo, y salir?
//   Un jugador de mentira corre y salta contra cada roca grande de varias celdas, desde todos los lados, con el mismo andar que
//   en las gafas (world/exterior_walk). Al acabar cada carrera se mira si ha quedado dentro. Después se le mete dentro a
//   propósito, y tiene que poder salir andando.
//   --celdas x,y x,y ...  celdas del Yermo (si no, unas cuantas con muchas rocas)
//   --antes               el andar de antes
//   --mundo NOMBRE        otro mundo (Wasteland)
//   --todo                no solo rocas: contra cualquier cosa grande (¿se anda lo mismo que antes?)
//   --sitio x,y,z         en la primera celda: hasta dónde se llega desde ahí y qué lo frena
//   --ver                 dónde se mete
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/exterior_walk.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

struct Zone {
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    ExteriorWalk walk;
    void ready(int x, int y, bool guard) {
        walk.near.clear();
        for (auto& [k, c] : cells) walk.near.push_back({&c->collision, true});
        walk.own = &cells[{x, y}]->collision;
        walk.guard = guard;
        walk.terrain = [this](float px, float py, float& h) {
            auto it = cells.find({cellCoord(px), cellCoord(py)});
            if (it == cells.end() || !it->second->hasLand) return false;
            h = it->second->terrain.heightAt(px, py);
            return true;
        };
    }
    // La colocación que lo encierra, a la altura del pecho y de la cabeza (-1: ninguna)
    const Placement* inside(const float pos[3], std::string* what = nullptr) const {
        std::vector<int> a, b;
        for (const auto& [k, c] : cells) {
            const float chest[3] = {pos[0], pos[1], pos[2] + 60}, head[3] = {pos[0], pos[1], pos[2] + 105};
            c->collision.enclosing(chest, a);
            if (a.empty()) continue;
            c->collision.enclosing(head, b);
            for (int i : a)
                if (std::find(b.begin(), b.end(), i) != b.end()) {
                    const Placement& p = c->scene.placements[size_t(i)];
                    if (what && size_t(p.model) < c->scene.modelKeys.size()) *what = c->scene.modelKeys[size_t(p.model)];
                    return &p;
                }
        }
        return nullptr;
    }
};

bool rocky(const std::string& k) {
    return k.find("rock") != std::string::npos || k.find("boulder") != std::string::npos || k.find("cliff") != std::string::npos;
}

struct Total {
    std::atomic<long> rocks{0}, runs{0}, in{0}, trapped{0}, put{0}, noExit{0}, still{0};
    std::atomic<long> path{0};
};

}  // namespace

int rocasCommand(int argc, char** argv) {
    if (argc < 3) return std::puts("f3info rocas <Data> [--celdas x,y ...] [--antes] [--mundo W] [--ver]"), 2;
    const std::string dir = argv[2];
    bool guard = true, show = false, any = false;
    float at[3] = {0, 0, 0};
    std::string world = "Wasteland";
    std::vector<std::pair<int, int>> list;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        int x, y;
        if (a == "--sitio" && i + 1 < argc) std::sscanf(argv[++i], "%f,%f,%f", &at[0], &at[1], &at[2]);
        else if (a == "--antes") guard = false;
        else if (a == "--ver") show = true;
        else if (a == "--todo") any = true;
        else if (a == "--mundo" && i + 1 < argc) world = argv[++i];
        else if (std::sscanf(argv[i], "%d,%d", &x, &y) == 2) list.push_back({x, y});
    }
    if (list.empty()) list = {{-2, -4}, {-3, -2}, {-7, 3}, {-12, 8}, {-15, -10}, {2, 6}, {-20, 15}, {-9, 14}};
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !openGameData(esm, dir, gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    Worldspace ws;
    if (!ws.open(esm, world, &err)) return std::printf("%s\n", err.c_str()), 2;
    LandTextures tex(esm, gd);
    Total all;
    std::vector<std::string> text(list.size());
    std::vector<std::unique_ptr<Zone>> zones;
    for (const auto& [cx, cy] : list) {
        auto z = std::make_unique<Zone>();
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                auto c = std::make_unique<ExteriorCell>();
                if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
                c->collision.build(c->scene);
                if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
                z->cells[{cx + dx, cy + dy}] = std::move(c);
            }
        if (z->cells.count({cx, cy})) z->ready(cx, cy, guard);
        zones.push_back(std::move(z));
    }
    const auto work = [&](size_t zi) {
        Zone& z = *zones[zi];
        const auto [cx, cy] = list[zi];
        if (!z.cells.count({cx, cy})) return;
        const CellScene& sc = z.cells[{cx, cy}]->scene;
        long rocks = 0, runs = 0, in = 0, trapped = 0, put = 0, noExit = 0, still = 0;
        double path = 0;
        char b[300];
        const auto leaves = [&](const float at[3]) {  // ¿hay alguna dirección por la que sale en 4 s?
            for (int d = 0; d < 12; ++d) {
                float p[3] = {at[0], at[1], at[2]}, vz = 0;
                const float a = float(d) * 0.5235988f;
                for (int i = 0; i < 36 * 4; ++i) vz = i % 36 == 30 && vz == 0 ? CollisionWorld::jumpVelocity() : vz, z.walk.move(p, std::sin(a) * 300 / 36, std::cos(a) * 300 / 36, vz, 1.0f / 36);
                if (!z.inside(p) && std::hypot(p[0] - at[0], p[1] - at[1]) > 60) return true;
            }
            return false;
        };
        for (const Placement& pl : sc.placements) {
            if (pl.hidden || pl.actor || pl.radius < 90 || pl.model < 0 || pl.model < 0 || int(&pl - sc.placements.data()) == z.cells[{cx, cy}]->terrainPlacement || !(any || rocky(sc.modelKeys[size_t(pl.model)]))) continue;
            ++rocks;
            for (int d = 0; d < 12; d += any ? 5 : 1)
                for (int way = 0; way < 3; way += any ? 2 : 1) {  // de frente, y rozándola por un lado y por el otro
                    const float a = float(d) * 0.5235988f, r = pl.radius + 60, off = (float(way) - 1) * pl.radius * 0.5f;
                    float p[3] = {pl.center[0] - std::sin(a) * r + std::cos(a) * off, pl.center[1] - std::cos(a) * r - std::sin(a) * off, 0}, vz = 0;
                    if (!z.walk.ground(p[0], p[1], 1e6f, -1e6f, p[2]) || z.inside(p)) continue;
                    ++runs;
                    float was[3] = {p[0], p[1], p[2]};
                    bool entered = false;
                    const int frames = int(36 * std::min(8.0f, 2 * r / 300 + 1.5f));
                    for (int i = 0; i < frames; ++i) {
                        // Salta de vez en cuando y tuerce un poco: así se mete uno donde no debe
                        if ((d + way) % 2 && i % 45 == 20 && vz == 0) vz = CollisionWorld::jumpVelocity();
                        const float w = a + 0.5f * std::sin(float(i) * 0.11f + float(d));
                        const float q[2] = {p[0], p[1]};
                        z.walk.move(p, std::sin(w) * 300 / 36, std::cos(w) * 300 / 36, vz, 1.0f / 36);
                        path += std::hypot(p[0] - q[0], p[1] - q[1]);
                        if (show && !entered && z.inside(p)) {  // por dónde entra
                            entered = true;
                            std::snprintf(b, sizeof b, "    entra de (%.1f %.1f %.1f) a (%.1f %.1f %.1f), vz %.0f, fotograma %d\n", was[0], was[1], was[2], p[0], p[1], p[2], vz, i), text[zi] += b;
                        }
                        std::memcpy(was, p, sizeof was);
                    }
                    for (int i = 0; i < 40; ++i) z.walk.move(p, 0, 0, vz, 1.0f / 36);
                    std::string what;
                    if (!z.inside(p, &what)) {
                        // Fuera, pero sin poder moverse de ahí: tampoco
                        if (leaves(p)) continue;
                        ++still;
                        if (show && still <= 4) std::snprintf(b, sizeof b, "    quieto en (%.0f %.0f %.0f), junto a %s\n", p[0], p[1], p[2], sc.modelKeys[size_t(pl.model)].c_str()), text[zi] += b;
                        continue;
                    }
                    ++in;
                    const bool out = leaves(p);
                    trapped += !out;
                    if (show && in <= 6) std::snprintf(b, sizeof b, "    dentro de %s en (%.0f %.0f %.0f), %s\n", what.c_str(), p[0], p[1], p[2], out ? "sale" : "NO SALE"), text[zi] += b;
                }
            // Metido a propósito
            float p[3] = {pl.center[0], pl.center[1], 0};
            if (z.walk.ground(p[0], p[1], pl.center[2] - 40, -1e6f, p[2]) && z.inside(p)) {
                ++put;
                if (!leaves(p)) {
                    ++noExit;
                    if (show && noExit <= 4) std::snprintf(b, sizeof b, "    metido en %s (%.0f %.0f %.0f) no sale\n", sc.modelKeys[size_t(pl.model)].c_str(), p[0], p[1], p[2]), text[zi] += b;
                }
            }
        }
        std::snprintf(b, sizeof b, "  celda %d,%d: %ld rocas, %ld carreras, %ld acaban dentro (%ld sin salida), %ld quietos fuera, %.0f u por carrera; metido a propósito en %ld, de %ld no sale\n", cx, cy, rocks, runs, in, trapped, still, path / double(std::max(runs, 1L)), put, noExit);
        text[zi] = b + text[zi];
        all.rocks += rocks, all.runs += runs, all.in += in, all.trapped += trapped, all.put += put, all.noExit += noExit, all.still += still, all.path += long(path);
    };
    std::atomic<size_t> next{0};
    std::vector<std::thread> th;
    for (int i = 0; i < 4; ++i)
        if (at[2] == 0) th.emplace_back([&] { for (size_t k; (k = next++) < zones.size();) work(k); });
    for (std::thread& t : th) t.join();
    for (const std::string& t : text) std::printf("%s", t.c_str());
    if (at[2] != 0) {  // --sitio: qué lo frena hacia cada lado
        Zone& z = *zones[0];
        for (int d = 0; d < 12; ++d) {
            float p[3] = {at[0], at[1], at[2]}, vz = 0;
            const float a = float(d) * 0.5235988f;
            std::memset(z.walk.held, 0, sizeof z.walk.held);
            for (int i = 0; i < 72; ++i) z.walk.move(p, std::sin(a) * 300 / 36, std::cos(a) * 300 / 36, vz, 1.0f / 36);
            std::printf("%3d grados: (%.0f %.0f %.0f), %.0f; pasos sin dar %d, caídas paradas %d, subidas sin dar %d, desatascado %d\n", d * 30, p[0], p[1], p[2],
                        std::hypot(p[0] - at[0], p[1] - at[1]), z.walk.held[0], z.walk.held[1], z.walk.held[2], z.walk.held[3]);
        }
        return 0;
    }
    // Lo que cuesta un paso, junto a la primera roca
    if (Zone& z = *zones[0]; z.cells.count(list[0]))
        for (const Placement& pl : z.cells[list[0]]->scene.placements) {
            if (pl.hidden || pl.actor || pl.radius < 90 || pl.model < 0 || !rocky(z.cells[list[0]]->scene.modelKeys[size_t(pl.model)])) continue;
            float p[3] = {pl.center[0] - pl.radius, pl.center[1], 0}, vz = 0;
            z.walk.ground(p[0], p[1], 1e6f, -1e6f, p[2]);
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 4000; ++i) z.walk.move(p, std::sin(float(i) * 0.01f) * 8, std::cos(float(i) * 0.01f) * 8, vz, 1.0f / 36);
            std::printf("un paso: %.4f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 4000);
            break;
        }
    // Alguna roca está abierta por detrás y se entra sin cruzar nada: una de cada mil carreras como mucho, y siempre con salida
    const bool ok = all.runs > 0 && all.in * 1000 <= all.runs && all.still * 1000 <= all.runs && !all.trapped && !all.noExit;
    std::printf("%s: %ld rocas, %ld carreras, %ld acaban dentro (%ld sin salida), %ld quietos fuera, %.0f u por carrera; metido a propósito en %ld, de %ld no sale%s\n", guard ? "ahora" : "antes", all.rocks.load(),
                all.runs.load(), all.in.load(), all.trapped.load(), all.still.load(), double(all.path.load()) / double(std::max(all.runs.load(), 1L)), all.put.load(), all.noExit.load(), ok ? "" : "  MAL");
    return ok ? 0 : 1;
}
