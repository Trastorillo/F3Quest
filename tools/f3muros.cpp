// f3info muros <Data> PPurity05 PPurity06 Wasteland --salidas: rejas y hormigueros
// f3info muros <Data> <mundo o celda>...: las paredes invisibles del juego (Placement::wall) paran al jugador.
//   En cada una, un jugador de mentira va contra su centro desde los dos lados, andando y a saltos, con el mismo andar que en las
//   gafas. Solo cuenta si sin la pared habría pasado: si lo para otra cosa, no dice nada de ella. Y que ninguna puerta deje al
//   jugador dentro de una.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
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
// Un punto en el espacio de la pared
void local(const Placement& p, const float at[3], float l[3]) {
    for (int k = 0; k < 3; ++k) {
        l[k] = 0;
        for (int r = 0; r < 3; ++r) l[k] += (at[r] - p.m[12 + r]) * p.m[k * 4 + r];
    }
}
bool holds(const Placement& p, const float at[3], float grow) {
    float l[3];
    local(p, at, l);
    if (p.wall == Placement::kWallSphere) return std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]) < p.wallHalf[0] + grow;
    return std::fabs(l[0]) < p.wallHalf[0] + grow && std::fabs(l[1]) < p.wallHalf[1] + grow && std::fabs(l[2]) < p.wallHalf[2] + grow;
}
// ¿Ese paso, a media altura del cuerpo, la atraviesa? Rodearla o saltar por encima de una baja no es atravesarla
bool pierces(const Placement& p, const float from[3], const float to[3]) {
    const float a[3] = {from[0], from[1], from[2] + 75}, b[3] = {to[0], to[1], to[2] + 75};
    if (p.wall == Placement::kWallSphere || std::min(p.wallHalf[0], p.wallHalf[1]) > 6) return holds(p, b, p.wall == Placement::kWallSphere ? -10 - p.wallHalf[0] * 0.05f : -5);
    const int thin = p.wallHalf[0] < p.wallHalf[1] ? 0 : 1;
    float u[3], v[3];
    local(p, a, u), local(p, b, v);
    if ((u[thin] > 0) == (v[thin] > 0)) return false;
    return std::fabs(v[1 - thin]) < p.wallHalf[1 - thin] && std::fabs(v[2]) < p.wallHalf[2];
}

struct Place {
    std::string name;
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    std::unique_ptr<CellScene> room;
    CollisionWorld cw;
    ExteriorWalk walk;
    std::pair<int, int> here{1 << 20, 0};

    void at(const float p[3]) {
        const std::pair<int, int> k{cellCoord(p[0]), cellCoord(p[1])};
        if (room || k == here) return;
        here = k;
        walk.near.clear(), walk.own = nullptr;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if (auto it = cells.find({k.first + dx, k.second + dy}); it != cells.end()) {
                    walk.near.push_back({&it->second->collision, true});
                    if (!dx && !dy) walk.own = &it->second->collision;
                }
    }
    bool ground(const float p[3], float top, float bottom, float& z) {
        at(p);
        return room ? cw.groundHeight(p[0], p[1], top, bottom, z) : walk.ground(p[0], p[1], top, bottom, z);
    }
    void step(float p[3], float dx, float dy, float& vz) {
        at(p);
        if (room) cw.move(p, dx, dy, vz, 1 / 72.0f);
        else walk.move(p, dx, dy, vz, 1 / 72.0f);
    }
    template <class F> void walls(F&& f) {
        if (room) {
            for (size_t i = 0; i < room->placements.size(); ++i) if (room->placements[i].wall) f(cw, int(i), room->placements[i]);
        } else
            for (auto& [k, c] : cells)
                for (size_t i = 0; i < c->scene.placements.size(); ++i) if (c->scene.placements[i].wall) f(c->collision, int(i), c->scene.placements[i]);
    }
};
}  // namespace

int murosCommand(int argc, char** argv) {
    if (argc < 4) return std::puts("f3info muros <Data> <mundo o celda>... [--ver]"), 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    const bool exits = std::find(argv + 3, argv + argc, std::string("--salidas")) != argv + argc;
    bool show = false;
    for (int i = 3; i < argc; ++i) show = show || std::string(argv[i]) == "--ver";
    int bad = 0;
    for (int a = 3; a < argc; ++a) {
        if (argv[a][0] == '-') continue;
        Place pl;
        pl.name = argv[a];
        Worldspace ws;
        if (const Record* r = esm.byEditorId(pl.name); r && r->type == fourcc("CELL")) {
            pl.room = std::make_unique<CellScene>();
            if (!buildCell(esm, gd, pl.name, *pl.room, &err)) return std::printf("%s\n", err.c_str()), 2;
            pl.cw.build(*pl.room);
        } else {
            if (!ws.open(esm, pl.name, &err)) return std::printf("%s\n", err.c_str()), 2;
            LandTextures tex(esm, gd);
            // Solo las celdas con paredes y sus vecinas: el Yermo entero no cabe
            std::set<std::pair<int, int>> want;
            for (const Record& r : esm.records()) {
                if (r.type != fourcc("REFR") || !esm.inWorldspace(r)) continue;
                const Record* world = esm.byFormId(esm.worldOf(r));
                if (!world || esm.editorId(*world) != pl.name) continue;
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (!esm.subRecords(r, subs, scratch)) continue;
                bool mark = false;
                float p[3];
                for (const SubRecord& s : subs) {
                    uint32_t b;
                    if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&b, s.data, 4), mark = b == (exits ? 0x79f0d : 0x21);
                    if (s.type == fourcc("DATA") && s.size >= 12) std::memcpy(p, s.data, 12);
                }
                if (!mark) continue;
                for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) want.insert({cellCoord(p[0]) + dx, cellCoord(p[1]) + dy});
                if (want.size() > 120) break;
            }
            for (const auto& [x, y] : want) {
                auto c = std::make_unique<ExteriorCell>();
                if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, *c, &err)) continue;
                c->collision.build(c->scene);
                if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
                pl.cells[{x, y}] = std::move(c);
            }
            pl.walk.terrain = [&pl](float x, float y, float& h) {
                auto it = pl.cells.find({cellCoord(x), cellCoord(y)});
                if (it == pl.cells.end() || !it->second->hasLand) return false;
                h = it->second->terrain.heightAt(x, y);
                return true;
            };
        }
        if (exits) {
            int tested = 0;
            auto check = [&](const CellScene& sc) {
                for (const Door& d : sc.doors) {
                    if (!d.teleport || d.placement < 0 || (d.baseId != 0x79f0d && d.baseId != 0x7f8fe)) continue;
                    const Record* other = esm.byFormId(d.destRef);
                    std::vector<SubRecord> subs;
                    std::vector<uint8_t> scratch;
                    if (!other || !esm.subRecords(*other, subs, scratch)) { ++bad; continue; }
                    for (const auto& s : subs) if (s.type == fourcc("XTEL") && s.size >= 28) {
                        ++tested;
                        float a[6];
                        std::memcpy(a, s.data + 4, sizeof a);
                        if (pl.room) {
                            const int aim = aimedInteriorDoor(sc, a, std::atan2(a[0] - d.pos[0], d.pos[1] - a[1]));
                            const bool ok = aim >= 0 && sc.doors[size_t(aim)].refId == d.refId && !d.inaccessible;
                            std::printf("%08X reja a %.0f: %s\n", d.refId, std::hypot(a[0]-d.pos[0], a[1]-d.pos[1]), ok ? "OK" : "MAL");
                            bad += !ok;
                            continue;
                        }
                        adjustDoorExit(esm, d.baseId, d.refId, a, a[5]);
                        const float x = std::sin(a[5]), y = std::cos(a[5]);
                        float q[] = {a[0], a[1], a[2]}, vz = 0;
                        bool ok = pl.ground(q, a[2]+64, a[2]-96, q[2]);
                        for (int j = 0; j < 72; ++j) pl.step(q, 0, 0, vz);
                        ok = ok && q[2] >= a[2]-96;
                        for (int j = 0; j < 36; ++j) pl.step(q, 2*x, 2*y, vz);
                        const float progress = (q[0]-a[0])*x + (q[1]-a[1])*y;
                        ok = ok && progress > 48 && q[2] > a[2]-140;
                        std::printf("%08X hormiguero, avance %.0f: %s\n", d.refId, progress, ok ? "OK" : "MAL");
                        bad += !ok;
                    }
                }
            };
            if (pl.room) check(*pl.room);
            else for (const auto& kv : pl.cells) check(kv.second->scene);
            if (!tested) ++bad;
            continue;
        }
        int count = 0, through = 0, open = 0;
        pl.walls([&](CollisionWorld& cw, int index, const Placement& p) {
            ++count;
            const int face = p.wall == Placement::kWallSphere || p.wallHalf[1] <= p.wallHalf[0] ? 1 : 0;  // la cara grande
            float dir[2] = {p.m[face * 4], p.m[face * 4 + 1]};
            const float l = std::hypot(dir[0], dir[1]);
            if (l < 0.5f) return;  // una rampa o un suelo
            for (float& v : dir) v /= l;
            const float reach = p.wallHalf[face] + 60, tall = p.wall == Placement::kWallSphere ? p.wallHalf[0] : p.wallHalf[2];
            for (float side : {-1.0f, 1.0f})
                for (bool jump : {false, true}) {
                    float from[3] = {p.m[12] + dir[0] * reach * side, p.m[13] + dir[1] * reach * side, p.m[14]};
                    if (!pl.ground(from, p.m[14] + tall, p.m[14] - tall - 60, from[2])) continue;
                    // Con ella y, para comparar, sin ella: dónde acaba, medido a lo largo del camino
                    bool cut[2] = {false, false};
                    for (int with = 0; with < 2; ++with) {
                        cw.setEnabled(index, with == 1);
                        float at[3] = {from[0], from[1], from[2]}, vz = 0;
                        for (int i = 0; i < int(reach * 2 / 4.2f); ++i) {
                            if (jump && vz == 0 && i % 60 == 5) vz = CollisionWorld::jumpVelocity();
                            const float was[3] = {at[0], at[1], at[2]};
                            pl.step(at, -dir[0] * side * 4.2f, -dir[1] * side * 4.2f, vz);
                            cut[with] = cut[with] || pierces(p, was, at);
                        }
                    }
                    cw.setEnabled(index, true);
                    if (!cut[0]) continue;  // sin ella tampoco se pasa
                    ++open;
                    if (!cut[1]) continue;
                    ++through;
                    if (show) std::printf("  %08X tipo %d (%.0f %.0f %.0f) en %.0f %.0f %.0f, lado %.0f%s: se pasa\n", p.refId, p.wall, p.wallHalf[0], p.wallHalf[1], p.wallHalf[2], p.m[12], p.m[13], p.m[14], side, jump ? " a saltos" : "");
                }
        });
        // Dónde aparece el jugador al entrar por cada puerta que lleva aquí
        int doors = 0, shut = 0;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("REFR")) continue;
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (!esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs) {
                if (s.type != fourcc("XTEL") || s.size < 28) continue;
                uint32_t to;
                float at[3];
                std::memcpy(&to, s.data, 4), std::memcpy(at, s.data + 4, 12);
                const Record* d = esm.byFormId(to);
                if (!d) continue;
                const Record* c = esm.cellOf(*d);
                const Record* space = esm.inWorldspace(*d) ? esm.byFormId(esm.worldOf(*d)) : c;
                const std::string where = space ? esm.editorId(*space) : "";
                if (where != pl.name) continue;
                ++doors;
                at[2] += 60;
                pl.walls([&](CollisionWorld&, int, const Placement& p) {
                    if (holds(p, at, 0)) ++shut, std::printf("  puerta %08X: se aparece dentro de la pared %08X\n", r.formId, p.refId);
                });
            }
        }
        std::printf("%s: %d paredes; %d carreras que sin ellas pasarían, %d pasan aun con ellas; %d puertas, %d dentro de una\n", pl.name.c_str(), count, open, through, doors, shut);
        bad += through + shut;
    }
    return bad ? 1 : 0;
}
