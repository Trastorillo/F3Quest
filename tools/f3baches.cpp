// f3info baches <Data> <mundo> x,y [x,y ...]   o   f3info baches <Data> <celda interior> ...
//   Un jugador de mentira anda y corre en línea recta por todas partes (escaleras, tablones, escombros), con los choques de las
//   gafas, y se mide lo que se mueve la vista: cuántos golpes da hacia arriba o hacia abajo, cuántas veces sube y baja
//   seguido, cuánto tiembla de lado, y lo mismo con la vista alisada (world/step_ease.h).
//   --ver   dónde están los peores
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/exterior_walk.h"
#include "world/step_ease.h"

using namespace f3;

namespace {

struct Ride {  // lo que nota la cabeza
    double hits = 0, flips = 0, worst = 0, shake = 0;
    float was = 0, speed = 0, lastSign = 0, since = 1;
    bool begun = false;
    bool step(float z, float dt) {
        if (!begun) return was = z, begun = true, false;
        const float d = z - was, v = d / dt;
        const bool hit = std::fabs(v - speed) > 250;  // de golpe: más de 3,5 m/s de un fotograma a otro
        hits += hit, worst = std::max(worst, double(std::fabs(d)));
        since += dt;
        if (std::fabs(d) > 0.8f) {
            const float s = d > 0 ? 1.0f : -1.0f;
            if (lastSign != 0 && s != lastSign && since < 0.2f) ++flips;
            lastSign = s, since = 0;
        }
        shake += std::fabs(v - speed);
        was = z, speed = v;
        return hit;
    }
};

}  // namespace

int bachesCommand(int argc, char** argv) {
    if (argc < 4) return std::puts("f3info baches <Data> <mundo> x,y ... | <celda> [--ver]"), 2;
    const std::string dir = argv[2];
    bool show = false;
    std::vector<std::string> cells;
    std::vector<std::pair<int, int>> spots;
    for (int i = 3; i < argc; ++i) {
        int x, y;
        if (std::string(argv[i]) == "--ver") show = true;
        else if (std::sscanf(argv[i], "%d,%d", &x, &y) == 2) spots.push_back({x, y});
        else cells.push_back(argv[i]);
    }
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) ) return std::printf("%s\n", err.c_str()), 2;
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {  // sin texturas vale igual
            auto a = std::make_unique<BsaArchive>();
            if (a->open(dir + "/" + n, &err)) gd.addArchive(std::move(a));
        }
    const float dt = 1 / 72.0f;
    const auto report = [&](const std::string& name, const std::function<bool(float*, float, float, float&)>& move,
                            const std::function<bool(float, float, float, float&)>& ground, const float lo[3], const float hi[3]) {
        std::mt19937 rnd(7);
        std::uniform_real_distribution<float> u(0, 1);
        for (float pace : {130.0f, 300.0f}) {
            Ride raw, soft;
            double secs = 0, side = 0, sideTurns = 0, most = 0;
            std::map<std::pair<int, int>, int> where;
            for (int n = 0; n < 600; ++n) {
                float p[3] = {lo[0] + u(rnd) * (hi[0] - lo[0]), lo[1] + u(rnd) * (hi[1] - lo[1]), lo[2] + u(rnd) * (hi[2] - lo[2])};
                if (!ground(p[0], p[1], p[2], p[2])) continue;
                const float a = u(rnd) * 6.2831853f, fx = std::sin(a), fy = std::cos(a);
                float vz = 0, lastSide = 0;
                for (int i = 0; i < 30; ++i) move(p, fx * pace * dt, fy * pace * dt, vz);  // que se asiente
                raw.begun = soft.begun = false, raw.speed = soft.speed = 0;
                StepEase ease;
                bool on = vz == 0;
                for (int i = 0; i < 72 * 3; ++i) {
                    const float from[3] = {p[0], p[1], p[2]};
                    const bool now = move(p, fx * pace * dt, fy * pace * dt, vz);
                    const float moved = std::hypot(p[0] - from[0], p[1] - from[1]);
                    const float ahead = (p[0] - from[0]) * fx + (p[1] - from[1]) * fy, across = (p[0] - from[0]) * fy - (p[1] - from[1]) * fx;
                    float slope = 0, back;
                    if (moved > 0.01f && ground(p[0] - (p[0] - from[0]) / moved, p[1] - (p[1] - from[1]) / moved, p[2] + 2, back) && std::fabs(p[2] - back) < 1)
                        slope = p[2] - back;
                    const float seen = ease.update(from[2], p[2], on && now, slope, moved, dt);
                    most = std::max(most, double(std::fabs(ease.lag())));
                    if (on && now) {
                        if (raw.step(p[2], dt)) ++where[{int(p[0] / 128), int(p[1] / 128)}];
                        soft.step(seen, dt), secs += dt;
                    } else raw.begun = soft.begun = false, raw.speed = soft.speed = 0;
                    on = now;
                    if (std::fabs(across) > 1.0f) {  // empujones de lado, y cuántos van y vienen
                        side += std::fabs(across);
                        sideTurns += lastSide * across < 0;
                        lastSide = across;
                    } else if (ahead > 0.5f) lastSide = 0;
                }
            }
            if (secs < 1) continue;
            std::printf("%-26s %3.0f u/s, %5.0f s: golpes/min %6.1f -> %5.1f, sube y baja/min %5.1f -> %5.1f, peor salto %4.1f -> %4.1f, temblor %5.1f -> %4.1f, de lado va y viene/min %5.1f, separación %.0f\n",
                        name.c_str(), pace, secs, raw.hits / secs * 60, soft.hits / secs * 60, raw.flips / secs * 60, soft.flips / secs * 60,
                        raw.worst, soft.worst, raw.shake / secs / 72, soft.shake / secs / 72, sideTurns / secs * 60, most);
            if (show) {
                std::vector<std::pair<int, std::pair<int, int>>> v;
                for (const auto& [k, n] : where) v.push_back({n, k});
                std::sort(v.rbegin(), v.rend());
                for (size_t i = 0; i < v.size() && i < 8; ++i) std::printf("    %d en %d, %d\n", v[i].first, v[i].second.first * 128, v[i].second.second * 128);
            }
        }
    };
    if (spots.empty()) {
        for (const std::string& name : cells) {
            CellScene sc;
            if (!buildCell(esm, gd, name, sc, &err)) { std::printf("%s: %s\n", name.c_str(), err.c_str()); continue; }
            CollisionWorld cw;
            cw.build(sc);
            placeActorsOnGround(sc, cw);
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (const Placement& p : sc.placements)
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p.m[12 + k]), hi[k] = std::max(hi[k], p.m[12 + k] + (k == 2 ? 60 : 0));
            report(name, [&](float* p, float x, float y, float& vz) { return cw.move(p, x, y, vz, dt); },
                   [&](float x, float y, float top, float& z) { return cw.groundHeight(x, y, top, top - 400, z); }, lo, hi);
        }
        return 0;
    }
    Worldspace ws;
    if (cells.empty() || !ws.open(esm, cells[0], &err)) return std::printf("%s\n", err.c_str()), 2;
    LandTextures tex(esm, gd);
    for (const auto& [cx, cy] : spots) {
        std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> near;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                auto c = std::make_unique<ExteriorCell>();
                if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
                c->collision.build(c->scene);
                if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
                near[{cx + dx, cy + dy}] = std::move(c);
            }
        if (!near.count({cx, cy})) continue;
        ExteriorWalk walk;
        for (auto& [k, c] : near) walk.near.push_back({&c->collision, true});
        walk.own = &near[{cx, cy}]->collision;
        walk.terrain = [&](float x, float y, float& h) {
            auto it = near.find({cellCoord(x), cellCoord(y)});
            if (it == near.end() || !it->second->hasLand) return false;
            h = it->second->terrain.heightAt(x, y);
            return true;
        };
        const float lo[3] = {cx * 4096.0f, cy * 4096.0f, 0}, hi[3] = {lo[0] + 4096, lo[1] + 4096, 0};
        report(cells[0] + " " + std::to_string(cx) + "," + std::to_string(cy), [&](float* p, float x, float y, float& vz) { return walk.move(p, x, y, vz, dt); },
               [&](float x, float y, float top, float& z) { return walk.ground(x, y, top == 0 ? 1e6f : top, -1e6f, z); }, lo, hi);
    }
    return 0;
}
