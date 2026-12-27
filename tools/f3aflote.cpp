// f3info aflote <Data> [opciones]: ¿quien cae al agua del Yermo sale a flote, y no se queda en el fondo?
//   Un jugador de mentira cae desde lo alto en el agua que rodea Rivet City (la pasarela del portaaviones está a más de 15 m),
//   con el mismo andar y nadar que en las gafas. Espera quieto a salir a flote y, si no sale, nada hacia arriba a cada lado.
//   --antes            como hasta la 2.1.4: el agua solo se buscaba hasta 400 unidades por encima de los pies
//   --zona x0,y0,x1,y1 otro sitio, en unidades
//   --desde N          altura de la caída sobre el agua (1400)
//   --fondo            en vez de caer, empieza buceando en el fondo, también debajo del barco
//   --ver              dónde no sale
#include <algorithm>
#include <atomic>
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

using Cells = std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>>;

// La colisión de cada celda. Buscar en ella deja marcas: cada hilo lleva la suya
using Solids = std::map<std::pair<int, int>, CollisionWorld>;

struct Diver {
    const Cells& cells;
    const Solids& solids;
    bool before;
    ExteriorWalk walk;
    SwimState swim;
    float velZ = 0, surface = -1e30f;

    Diver(const Cells& c, const Solids& s, bool b) : cells(c), solids(s), before(b) {
        walk.terrain = [this](float x, float y, float& h) {
            const ExteriorCell* c = at(x, y);
            if (!c || !c->hasLand) return false;
            h = c->terrain.heightAt(x, y);
            return true;
        };
    }
    const ExteriorCell* at(float x, float y) const {
        const auto it = cells.find({cellCoord(x), cellCoord(y)});
        return it == cells.end() ? nullptr : it->second.get();
    }
    void around(const float p[3]) {
        walk.near.clear();
        const int cx = cellCoord(p[0]), cy = cellCoord(p[1]);
        for (int oy = -1; oy <= 1; ++oy)
            for (int ox = -1; ox <= 1; ++ox)
                if (const auto it = solids.find({cx + ox, cy + oy}); it != solids.end()) walk.near.push_back({&it->second, true});
        const auto own = solids.find({cx, cy});
        walk.own = own == solids.end() ? nullptr : &own->second;
    }
    bool water(const float p[3], float& z) const {
        bool found = false;
        float best = -1e30f, h;
        for (const auto& n : walk.near)
            if (n.cw->waterAt(p[0], p[1], p[2] + 400, h, !before) && h > best) best = h, found = true;
        if (found) z = best;
        return found;
    }
    // Un fotograma, como swimMove y ExteriorView::move
    void step(float p[3], float dir, float speed, float pitch, float dt) {
        around(p);
        float vel[3] = {std::sin(dir) * speed, std::cos(dir) * speed, 0};
        surface = -1e30f;
        if (!water(p, surface)) {
            swim.swimming = swim.wading = swim.underwater = false;
        } else {
            if (swim.swimming) {
                vel[0] *= std::cos(pitch), vel[1] *= std::cos(pitch), vel[2] = speed * std::sin(pitch);
                for (float& v : vel) v *= 0.75f;
            }
            const WalkFn go = [this](float* q, float x, float y, float& vz, float t) { return walk.move(q, x, y, vz, t); };
            const GroundFn ground = [this](float x, float y, float top, float bottom, float& z) { return walk.ground(x, y, top, bottom, z); };
            if (swimStep(swim, p, vel, surface, velZ, dt, go, ground)) return;
        }
        walk.move(p, vel[0] * dt, vel[1] * dt, velZ, dt);
    }
};

}  // namespace

int afloteCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2];
    bool before = false, show = false, bottom = false;
    float box[4] = {71000, -78500, 81500, -68000}, from = 1400;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--antes") before = true;
        else if (a == "--ver") show = true;
        else if (a == "--fondo") bottom = true;
        else if (a == "--desde" && i + 1 < argc) from = float(std::atof(argv[++i]));
        else if (a == "--zona" && i + 1 < argc) std::sscanf(argv[++i], "%f,%f,%f,%f", &box[0], &box[1], &box[2], &box[3]);
    }
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !openGameData(esm, dir, gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    Worldspace ws;
    if (!ws.open(esm, "Wasteland", &err)) return std::printf("%s\n", err.c_str()), 2;
    LandTextures tex(esm, gd);
    Cells cells;
    for (int y = cellCoord(box[1]) - 1; y <= cellCoord(box[3]) + 1; ++y)
        for (int x = cellCoord(box[0]) - 1; x <= cellCoord(box[2]) + 1; ++x) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, *c, &err)) continue;
            c->collision.build(c->scene);
            if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
            cells[{x, y}] = std::move(c);
        }
    struct Spot { float x, y, water, floor; };
    std::vector<Spot> spots;
    float deepest = 0;
    constexpr float kEvery = 500;
    for (float y = box[1]; y <= box[3]; y += kEvery)
        for (float x = box[0]; x <= box[2]; x += kEvery) {
            const auto it = cells.find({cellCoord(x), cellCoord(y)});
            if (it == cells.end() || !it->second->hasWater || !it->second->hasLand) continue;
            const float w = it->second->waterHeight, h = it->second->terrain.heightAt(x, y);
            deepest = std::max(deepest, w - h);
            if (h < w - 130) spots.push_back({x, y, w, h});
        }
    if (spots.empty()) return std::puts("no hay agua honda ahí"), 2;
    std::printf("%zu sitios; el agua, a %.0f; lo más hondo, %.0f\n", spots.size(), spots[0].water, deepest);
    std::atomic<size_t> next{0};
    std::atomic<int> fell{0}, floats{0}, swamOut{0}, lost{0}, shut{0}, closed{0}, slowest{0}, sunk{0};
    std::vector<std::string> text(spots.size());
    std::vector<std::thread> th;
    for (int t = 0; t < 4; ++t)
        th.emplace_back([&] {
            constexpr float dt = 1 / 36.0f;
            Solids solids;
            for (const auto& [k, c] : cells) solids.emplace(k, c->collision);
            for (size_t i; (i = next++) < spots.size();) {
                const Spot& s = spots[i];
                Diver d(cells, solids, before);
                float p[3] = {s.x, s.y, s.water + from}, low = 1e30f;
                bool wet = bottom;
                // ¿Puede irse de ahí? Hacia algún lado, buceando primero hasta dive segundos
                const auto leaves = [&](const float from[3], float dive) {
                    const SwimState swim = d.swim;
                    const float vel = d.velZ;
                    bool goes = false;
                    for (int k = 0; k < 16 && !goes; ++k) {
                        float q[3] = {from[0], from[1], from[2]};
                        d.swim = swim, d.velZ = vel;
                        for (int n = 0; n < 36 * int(12 + dive) && !goes; ++n)
                            d.step(q, float(k) * 0.3926991f, 300, float(n) < 36 * dive ? -0.7f : 0.0f, dt), goes = std::hypot(q[0] - from[0], q[1] - from[1]) > 400;
                    }
                    d.swim = swim, d.velZ = vel;
                    return goes;
                };
                if (bottom) {
                    p[2] = s.floor + 4, d.swim.swimming = d.swim.underwater = true;
                    if (!leaves(p, 0)) {  // dentro de un pilar o de una roca: ahí no llega nadie
                        ++closed;
                        continue;
                    }
                }
                const auto breathes = [&] { return p[2] + SwimState::kEyes > s.water; };
                int f = 0;
                for (; f < 36 * 4 && !wet; ++f) d.step(p, 0, 0, 0, dt), wet = p[2] < s.water - 60;
                if (!wet) continue;  // ha caído encima de algo
                ++fell;
                int out = -1;
                for (f = 0; f < 36 * 45; ++f) {
                    d.step(p, 0, 0, 0, dt), low = std::min(low, p[2]);
                    if (out < 0 && f > 18 && breathes()) out = f;
                }
                int was = sunk;
                while (int(s.water - low) > was && !sunk.compare_exchange_weak(was, int(s.water - low))) {}
                if (breathes()) {
                    ++floats;
                    was = slowest;
                    while (out > was && !slowest.compare_exchange_weak(was, out)) {}
                    if (leaves(p, 0) || leaves(p, 4) || leaves(p, 10)) continue;
                    ++shut;
                    char b[200];
                    std::snprintf(b, sizeof b, "  ENCERRADO (%.0f %.0f): arriba en (%.0f %.0f %.0f)\n", s.x, s.y, p[0], p[1], p[2]);
                    text[i] = b;
                    continue;
                }
                // No sale solo: nadando hacia arriba, hacia algún lado
                const float stay[3] = {p[0], p[1], p[2]};
                const SwimState leftSwim = d.swim;
                const float leftVel = d.velZ;
                bool up = false;
                for (int k = 0; k < 8 && !up; ++k) {
                    std::memcpy(p, stay, sizeof p);
                    d.swim = leftSwim, d.velZ = leftVel;
                    for (f = 0; f < 36 * 15 && !up; ++f) d.step(p, float(k) * 0.7853982f, 140, 0.5f, dt), up = breathes();
                }
                up ? ++swamOut : ++lost;
                char b[200];
                std::snprintf(b, sizeof b, "  %s (%.0f %.0f): a %.0f bajo el agua, fondo a %.0f, %s\n", up ? "sale nadando" : "NO SALE", s.x, s.y, s.water - stay[2], s.water - s.floor, leftSwim.swimming ? "nadando" : "andando por el fondo");
                text[i] = b;
            }
        });
    for (std::thread& t : th) t.join();
    if (show) for (const std::string& t : text) std::printf("%s", t.c_str());
    const bool ok = fell > 0 && !lost && !shut;
    std::printf("%s: %d %s, hasta %d de hondo; %d salen a flote solos (en %.0f s como mucho), %d nadando, %d se quedan abajo, %d sin poder irse (y %d sitios cerrados)%s\n", before ? "antes" : "ahora", fell.load(), bottom ? "desde el fondo" : "caídas al agua",
                sunk.load(), floats.load(), slowest / 36.0, swamOut.load(), lost.load(), shut.load(), closed.load(), ok ? "" : "  MAL");
    return ok ? 0 : 1;
}
