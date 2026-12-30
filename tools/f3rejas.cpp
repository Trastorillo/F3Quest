// f3info rejas <Data> [--antes]: todas las puertas y rejas del juego, dentro y fuera, se pueden señalar desde donde uno se pone delante.
//   Las que llevan a otro sitio, desde donde deja la del otro lado o andando de ahí hacia la puerta hasta chocar; las demás, a un metro y medio por delante y por detrás.
//   --antes: con la regla de la 2.7.1 (al centro del modelo, salvo una reja)
// f3info rejas <Data> <celda>... [--ver]  y  f3info rejas <Data> --todas i/n: abre cada puerta que no lleva a otro sitio y la cruza andando.
//   Mal si abierta no deja pasar y sin ella sí.
// f3info rejas <Data> --andando [celda... | --todas i/n]: con todas abiertas, va andando por el camino del juego (navmesh) de cada puerta de
//   la celda a la siguiente, y al revés. Dice dónde se queda parado el jugador y contra qué
#include <algorithm>
#include <array>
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
#include "world/door_anim.h"
#include "world/navmesh.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
int aimedBefore(const CellScene& scene, const float player[3], float yaw, bool inside) {
    const float fx = -std::sin(yaw), fy = std::cos(yaw);
    int best = -1;
    float bestCos = std::cos(0.6f);
    for (size_t i = 0; i < scene.doors.size(); ++i) {
        const Door& d = scene.doors[i];
        const float* c = d.placement < 0 || (inside && d.teleport && d.baseId == 0x7f8fe) ? d.pos : scene.placements[size_t(d.placement)].center;
        const float radius = inside && d.placement >= 0 ? scene.placements[size_t(d.placement)].radius : 0.0f;
        const float vx = c[0] - player[0], vy = c[1] - player[1], vz = c[2] - player[2], dist = std::sqrt(vx * vx + vy * vy);
        if (dist > std::max(160.0f, std::min(radius * 0.7f, 450.0f)) || vz < -100.0f || vz > std::max(250.0f, std::min(radius, 450.0f))) continue;
        const float cosA = dist < 1.0f ? 1.0f : (vx * fx + vy * fy) / dist;
        if (cosA > bestCos) bestCos = cosA, best = int(i);
    }
    return best;
}

int aiming(const EsmFile& esm, const GameData& gd, bool before, bool show) {
    std::map<std::pair<uint32_t, std::pair<int, int>>, std::vector<const Record*>> groups;  // por celda, y fuera por trozos del mundo
    std::map<uint32_t, std::array<float, 6>> arrive;                                        // puerta -> dónde deja la del otro lado
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !esm.subRecords(r, subs, scratch)) continue;
        uint32_t base = 0, to = 0;
        float at[3] = {0, 0, 0};
        std::array<float, 6> x{};
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
            if (s.type == fourcc("DATA") && s.size >= 12) std::memcpy(at, s.data, 12);
            if (s.type == fourcc("XTEL") && s.size >= 28) std::memcpy(&to, s.data, 4), std::memcpy(x.data(), s.data + 4, 24);
        }
        const Record* b = esm.byFormId(base);
        if (!b || b->type != fourcc("DOOR")) continue;
        if (to) arrive[to] = x;
        const bool out = esm.inWorldspace(r);
        groups[{out ? esm.worldOf(r) : esm.cellOf(r) ? esm.cellOf(r)->formId : 0u, out ? std::pair<int, int>{int(std::floor(at[0] / 4096)), int(std::floor(at[1] / 4096))} : std::pair<int, int>{1 << 20, 0}}].push_back(&r);
    }
    size_t doors = 0, bad = 0;
    std::map<std::string, std::vector<uint32_t>> worst;
    for (const auto& [where, refs] : groups) {
        CellScene sc;
        addReferences(esm, gd, refs, sc);
        const bool inside = where.second.first == 1 << 20;
        std::unique_ptr<CollisionWorld> cw;
        for (const Door& d : sc.doors) {
            if (d.placement < 0 || d.inaccessible) continue;
            struct Spot { float at[3]; };
            std::vector<Spot> spots;
            const Placement& p = sc.placements[size_t(d.placement)];
            if (const auto it = arrive.find(d.refId); d.teleport) {
                if (it == arrive.end()) continue;
                // De ahí, hasta quedarse a metro y medio de la puerta
                const std::array<float, 6>& a = it->second;
                spots.push_back({{a[0], a[1], a[2]}});
                float near[3];
                doorAimPoint(sc, d, a.data(), near);
                // Andando con colisiones, que la reja cerrada para: puesto a pulso, el sitio caía dentro del tubo. A la altura de
                // llegada, porque fuera no está montado el terreno
                if (!cw) cw = std::make_unique<CollisionWorld>(), cw->build(sc);
                float q[3] = {a[0], a[1], a[2]}, vz = 0;
                for (int k = 0; k < 400; ++k) {
                    const float dx = near[0] - q[0], dy = near[1] - q[1], far = std::hypot(dx, dy), was[2] = {q[0], q[1]};
                    if (far < 105) break;
                    cw->move(q, dx / far * 3, dy / far * 3, vz, 1 / 72.0f);
                    q[2] = a[2], vz = 0;
                    if (std::hypot(q[0] - was[0], q[1] - was[1]) < 0.3f) break;
                }
                spots.push_back({{q[0], q[1], q[2]}});
            } else {
                float l = std::hypot(p.m[4], p.m[5]);
                if (l < 0.5f * std::hypot(p.m[4], p.m[5], p.m[6])) continue;  // trampillas: tumbadas en el suelo
                for (int side : {-1, 1}) spots.push_back({{d.pos[0] + p.m[4] / l * 105 * float(side), d.pos[1] + p.m[5] / l * 105 * float(side), d.pos[2]}});
            }
            ++doors;
            bool ok = false;
            for (const Spot& s : spots) {
                // Mirando a la boca o al centro
                float near[3];
                doorAimPoint(sc, d, s.at, near);
                for (const float* c : {static_cast<const float*>(near), static_cast<const float*>(d.pos), static_cast<const float*>(p.center)}) {
                    const float yaw = std::atan2(s.at[0] - c[0], c[1] - s.at[1]);
                    float cosine = std::cos(0.6f);
                    const int i = before ? aimedBefore(sc, s.at, yaw, inside) : inside ? aimedInteriorDoor(sc, s.at, yaw) : aimedExteriorDoor(sc, s.at, yaw, cosine);
                    // Dos hojas de la misma puerta: vale cualquiera
                    ok = ok || (i >= 0 && (sc.doors[size_t(i)].refId == d.refId || (d.teleport && sc.doors[size_t(i)].destCell == d.destCell && sc.doors[size_t(i)].teleport)));
                }
            }
            if (ok) continue;
            ++bad;
            if (show)
                for (const Spot& s : spots) {
                    float near[3], cosine = std::cos(0.6f);
                    doorAimPoint(sc, d, s.at, near);
                    const float yaw = std::atan2(s.at[0] - near[0], near[1] - s.at[1]);
                    const int i = inside ? aimedInteriorDoor(sc, s.at, yaw) : aimedExteriorDoor(sc, s.at, yaw, cosine);
                    std::printf("%08X   desde (%.0f, %.0f, %.0f): lo más cercano a %.0f y %+.0f; señala %08X\n", d.refId, s.at[0], s.at[1], s.at[2], std::hypot(near[0] - s.at[0], near[1] - s.at[1]),
                                near[2] - s.at[2], i >= 0 ? sc.doors[size_t(i)].refId : 0u);
                }
            const Record* b = esm.byFormId(d.baseId);
            if (show) {
                const float* s = spots[0].at;
                float near[3];
                doorAimPoint(sc, d, s, near);
                std::printf("%08X %s%s: boca a %.0f y %+.0f, centro a %.0f y %+.0f, radio %.0f%s\n", d.refId, b ? esm.editorId(*b).c_str() : "", inside ? "" : " (fuera)", std::hypot(d.pos[0] - s[0], d.pos[1] - s[1]),
                            d.pos[2] - s[2], std::hypot(p.center[0] - s[0], p.center[1] - s[1]), p.center[2] - s[2], p.radius, d.teleport ? ", lleva a otro sitio" : "");
            }
            worst[(b ? esm.editorId(*b) : "") + (inside ? " dentro" : " fuera")].push_back(d.refId);
        }
    }
    std::printf("%zu puertas y rejas, %zu que no se pueden señalar\n", doors, bad);
    for (const auto& [name, ids] : worst) {
        std::printf("  %s:", name.c_str());
        for (size_t i = 0; i < ids.size() && i < 8; ++i) std::printf(" %08X", ids[i]);
        std::printf(ids.size() > 8 ? " y %zu más\n" : "\n", ids.size() - 8);
    }
    return bad ? 1 : 0;
}

// Anda de un lado a otro y dice cuánto se queda sin llegar
float left(CollisionWorld& cw, const float from[3], const float to[3]) {
    float p[3] = {from[0], from[1], from[2]}, z, vz = 0;
    if (!cw.groundHeight(p[0], p[1], p[2] + 70, p[2] - 120, z)) return -1;
    p[2] = z;
    for (int i = 0; i < 260; ++i) {
        const float dx = to[0] - p[0], dy = to[1] - p[1], l = std::hypot(dx, dy);
        if (l < 6) return l;
        cw.move(p, dx / l * 3, dy / l * 3, vz, 1 / 72.0f);
    }
    return std::hypot(to[0] - p[0], to[1] - p[1]);
}
// Sigue el camino y dice dónde se atasca. false: atascado (at)
bool walk(CollisionWorld& cw, const std::vector<NavPoint>& path, const float from[3], float at[3]) {
    float z, vz = 0;
    std::memcpy(at, from, 12);
    if (cw.groundHeight(at[0], at[1], at[2] + 70, at[2] - 200, z)) at[2] = z;
    for (size_t i = 0; i < path.size(); ++i) {
        const NavPoint& q = path[i];
        float best = 1e30f;
        for (int still = 0;;) {
            const float dx = q[0] - at[0], dy = q[1] - at[1], l = std::hypot(dx, dy);
            if (l < 24 || (l < 70 && still > 60 && i + 1 < path.size() && std::fabs(at[2] - q[2]) < 100)) break;  // casi: al siguiente
            if (l < best - 0.5f) best = l, still = 0;
            else if (++still > 1100) return false;
            // Parado: prueba a los lados, cada vez más, como haría cualquiera
            float turn = 0;
            if (still > 40) {
                const int go = (still - 40) / 90;
                const float kTurns[] = {0.8f, -0.8f, 1.5f, -1.5f, 2.2f, -2.2f};
                if ((still - 40) % 90 < 45) turn = kTurns[go % 6];
                if (go >= 6 && (still - 40) % 90 == 5 && cw.groundHeight(at[0], at[1], at[2] + 20, at[2] - 6, z)) vz = CollisionWorld::jumpVelocity();
            }
            const float step = std::min(3.0f, l), c = std::cos(turn), s = std::sin(turn);
            cw.move(at, (dx * c - dy * s) / l * step, (dx * s + dy * c) / l * step, vz, 1 / 72.0f);
        }
    }
    return true;
}

// Lo que tapa el paso: de lo que choca delante, quitado lo cual se sigue
std::string blocker(const EsmFile& esm, CellScene& sc, CollisionWorld& cw, const float at[3], const NavPoint& to) {
    for (size_t i = 0; i < sc.placements.size(); ++i) {
        const Placement& p = sc.placements[i];
        const float d = std::hypot(p.center[0] - at[0], p.center[1] - at[1], p.center[2] - at[2]);
        if (p.hidden || d > p.radius + 90) continue;
        cw.setEnabled(int(i), false);
        float q[3] = {at[0], at[1], at[2] + 2}, vz = 0;
        for (int k = 0; k < 30; ++k) {
            const float dx = to[0] - q[0], dy = to[1] - q[1], l = std::max(1.0f, std::hypot(dx, dy));
            cw.move(q, dx / l * 3, dy / l * 3, vz, 1 / 72.0f);
        }
        cw.setEnabled(int(i), true);
        if (std::hypot(to[0] - at[0], to[1] - at[1]) - std::hypot(to[0] - q[0], to[1] - q[1]) > 40 && q[2] > at[2] - 60) {
            const Record* r = esm.byFormId(p.refId);
            char b[16];
            std::snprintf(b, sizeof b, "%08X ", p.refId);
            return b + (r ? esm.editorId(*r) : "") + " " + sc.modelKeys[size_t(p.model)];
        }
    }
    return "nada en concreto";
}

int walking(const EsmFile& esm, const GameData& gd, const std::vector<std::string>& cells) {
    NavWorld nav(esm);
    size_t trips = 0, stuck = 0, none = 0, onlyDown = 0;
    for (const std::string& name : cells) {
        const Record* cell = esm.byEditorId(name);
        CellScene sc;
        std::string err;
        if (!cell || nav.ofCell(cell->formId).empty() || !buildCell(esm, gd, name, sc, &err)) continue;
        std::vector<std::array<float, 3>> doors;
        for (const Door& d : sc.doors)
            if (d.teleport) {  // delante de la puerta: donde deja la del otro lado
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (const Record* o = esm.byFormId(d.destRef); o && esm.subRecords(*o, subs, scratch))
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("XTEL") && s.size >= 28) {
                            std::array<float, 3> a;
                            std::memcpy(a.data(), s.data + 4, 12);
                            doors.push_back(a);
                        }
            }
        if (doors.size() < 2) continue;
        CollisionWorld cw;
        cw.build(sc);
        DoorAnimator anim;
        for (const Door& d : sc.doors)
            if (!d.teleport && d.placement >= 0 && !d.inaccessible) anim.setOpen(sc, cw, d.placement, true, true);
        std::set<std::string> told;
        for (size_t i = 0; i < doors.size(); ++i)
            for (int back : {0, 1}) {
                const auto &a = doors[back ? (i + 1) % doors.size() : i], &b = doors[back ? i : (i + 1) % doors.size()];
                const NavWorld::Spot from = nav.locate({cell->formId}, a.data(), 300), to = nav.locate({cell->formId}, b.data(), 300);
                std::vector<NavPoint> path;
                bool done = false;
                if (!from || !to || !nav.path(from, to, path, done, 100000) || !done) { ++none; continue; }
                ++trips;
                float at[3];
                if (walk(cw, path, a.data(), at)) continue;
                ++stuck;
                NavPoint next = path.back();
                float close = 1e30f;
                for (size_t k = 0; k < path.size(); ++k)
                    if (const float d = std::hypot(path[k][0] - at[0], path[k][1] - at[1], path[k][2] - at[2]); d < close && d > 24) close = d, next = path[k];
                const std::string why = blocker(esm, sc, cw, at, next);
                char line[400];
                std::snprintf(line, sizeof line, "%s (%.0f, %.0f, %.0f) hacia (%.0f, %.0f, %.0f): %s", name.c_str(), at[0], at[1], at[2], next[0], next[1], next[2], why.c_str());
                // Lo que en el juego solo se baja (navmesh con saltos de más de lo que se salta) no es un fallo
                if (next[2] - at[2] > 90 && a[2] < b[2]) { ++onlyDown; --stuck; continue; }
                if (told.insert(why).second) std::puts(line);
            }
    }
    std::printf("%zu celdas, %zu caminos: %zu sin acabar, %zu cuesta arriba por donde solo se baja, %zu sin camino en el juego\n", cells.size(), trips, stuck, onlyDown, none);
    return stuck ? 1 : 0;
}
}  // namespace

int rejasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 1;
    std::vector<std::string> cells;
    int part = 0, parts = 0;
    bool before = false, show = false, walks = false;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--antes") before = true;
        else if (a == "--ver") show = true;
        else if (a == "--andando") walks = true;
        else if (a == "--todas" && i + 1 < argc) std::sscanf(argv[++i], "%d/%d", &part, &parts);
        else cells.push_back(a);
    }
    if (cells.empty() && !parts) return aiming(esm, gd, before, show);
    if (parts) {
        int n = 0;
        for (const Record& r : esm.records())
            if (r.type == fourcc("CELL") && !esm.inWorldspace(r))
                if (const std::string e = esm.editorId(r); !e.empty() && n++ % parts == part) cells.push_back(e);
    }
    if (walks) return walking(esm, gd, cells);
    size_t tested = 0, stuck = 0, unsure = 0;
    for (const std::string& name : cells) {
        CellScene sc;
        if (!buildCell(esm, gd, name, sc, &err)) continue;
        if (std::none_of(sc.doors.begin(), sc.doors.end(), [](const Door& d) { return !d.teleport && d.placement >= 0 && !d.inaccessible; })) continue;
        CollisionWorld cw;
        cw.build(sc);
        DoorAnimator anim;
        for (const Door& d : sc.doors)
            if (!d.teleport && d.placement >= 0 && !d.inaccessible) anim.setOpen(sc, cw, d.placement, true, true);
        for (const Door& d : sc.doors) {
            if (d.teleport || d.placement < 0 || d.inaccessible) continue;
            const Placement& p = sc.placements[size_t(d.placement)];
            if (p.hidden && show) std::printf("%s %08X oculta\n", name.c_str(), d.refId);
            const float l = std::hypot(p.m[4], p.m[5]);
            if (l < 0.5f * std::hypot(p.m[4], p.m[5], p.m[6])) continue;
            for (int turn = 0; turn < 2; ++turn) {  // hay hojas a lo largo de cada eje
            const float ux = (turn ? p.m[5] : p.m[4]) / l, uy = (turn ? -p.m[4] : p.m[5]) / l;
            // Por el centro del hueco: la hoja cerrada, en el eje de lado a lado
            const float side = (p.center[0] - d.pos[0]) * uy - (p.center[1] - d.pos[1]) * ux;
            const float c[3] = {d.pos[0] + uy * side, d.pos[1] - ux * side, d.pos[2]};
            const float a[3] = {c[0] - ux * 110, c[1] - uy * 110, c[2]}, b[3] = {c[0] + ux * 110, c[1] + uy * 110, c[2]};
            const float with = std::max(left(cw, a, b), left(cw, b, a));
            cw.setEnabled(d.placement, false);
            const float without = std::max(left(cw, a, b), left(cw, b, a));
            cw.setEnabled(d.placement, true);
            anim.setOpen(sc, cw, d.placement, false, true), anim.setOpen(sc, cw, d.placement, true, true);
            if ((without < 0 || without > 25) && !turn) continue;
            ++tested;
            if (without < 0 || without > 25) { ++unsure; if (show) std::printf("%s %08X: sin ella tampoco se pasa (%.0f)\n", name.c_str(), d.refId, without); continue; }
            if (with >= 0 && with <= 25) { if (show) std::printf("%s %08X: bien\n", name.c_str(), d.refId); break; }
            ++stuck;
            const Record* base = esm.byFormId(d.baseId);
            std::printf("%s %08X %s: abierta no deja pasar, faltan %.0f\n", name.c_str(), d.refId, base ? esm.editorId(*base).c_str() : "", with);
            break;
            }
        }
    }
    std::printf("%zu celdas, %zu puertas abiertas: %zu no dejan pasar, %zu sin poder probarse\n", cells.size(), tested, stuck, unsure);
    return stuck ? 1 : 0;
}
