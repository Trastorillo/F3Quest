// f3info techos: edificios que son un cascarón sin techo. A pie no se nota; desde un Vertibird se ve el desierto por dentro.
//   techos <Data> <mundo> buscar <x0> <y0> <x1> <y1>   los huecos cerrados por todos lados, abiertos por arriba y sin por dónde
//                                                      andar dentro, con su contorno a la altura a la que se pueden tapar
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/nif.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/navmesh.h"
#include "world/roofs.h"
#include "world/vertibird.h"

using namespace f3;

bool cineData(const std::string& dir, EsmFile& esm, GameData& gd);  // f3info_exterior.cpp: con los DLC

namespace {

using P2 = std::array<float, 2>;

bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
// Paredes de edificio: lo que puede cerrar un hueco
bool wall(const CellScene& s, const Placement& p) {
    if (p.model < 0 || p.actor || p.hidden || p.radius < 350) return false;
    const std::string& k = s.modelKeys[size_t(p.model)];
    if (!has(k, "architecture\\") && !has(k, "dungeons\\")) return false;
    for (const char* no : {"sidewalk", "rubble", "retaining", "overpass", "\\road", "decal", "streetdressing", "fence", "bridge", "billboard", "scaffold"})
        if (has(k, no)) return false;
    return true;
}

struct Land {
    const EsmFile& esm;
    const GameData& gd;
    const Worldspace& ws;
    LandTextures tex;
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    std::map<std::pair<int, int>, bool> walls;
    std::map<std::pair<int, int>, std::array<float, 6>> box;  // lo que ocupan sus paredes
    Land(const EsmFile& e, const GameData& g, const Worldspace& w) : esm(e), gd(g), ws(w), tex(e, g) {}

    ExteriorCell* at(int x, int y) {
        auto& c = cells[{x, y}];
        if (!c) {
            c = std::make_unique<ExteriorCell>();
            std::string err;
            if (buildExteriorCell(esm, gd, ws, tex, x, y, true, *c, &err)) {
                c->collision.build(c->scene);
                bool any = false;
                for (size_t i = 0; i < c->scene.placements.size(); ++i) {
                    const bool w = wall(c->scene, c->scene.placements[i]);
                    any |= w;
                    if (w) {
                        const Placement& p = c->scene.placements[i];
                        auto& b = box.try_emplace({x, y}, std::array<float, 6>{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f}).first->second;
                        for (size_t k = 0; k < 3; ++k) b[k] = std::min(b[k], p.center[k] - p.radius), b[k + 3] = std::max(b[k + 3], p.center[k] + p.radius);
                    }
                    if (!w) c->collision.setEnabled(int(i), false);
                }
                walls[{x, y}] = any;
            }
        }
        return c.get();
    }
    void drop(int row) {  // lo que queda por debajo
        for (auto it = cells.begin(); it != cells.end();) it = it->first.second < row ? cells.erase(it) : std::next(it);
    }
    bool ray(const float o[3], const float d[3], float far, CollisionWorld::RayHit& hit, const std::string** key = nullptr) {
        const int x0 = cellCoord(std::min(o[0], o[0] + d[0] * far)) - 1, x1 = cellCoord(std::max(o[0], o[0] + d[0] * far)) + 1;
        const int y0 = cellCoord(std::min(o[1], o[1] + d[1] * far)) - 1, y1 = cellCoord(std::max(o[1], o[1] + d[1] * far)) + 1;
        bool any = false;
        CollisionWorld::RayHit h;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                ExteriorCell* c = at(x, y);
                if (!walls[{x, y}]) continue;
                const auto& b = box[{x, y}];
                bool out = false;
                for (size_t k = 0; k < 3; ++k) out |= std::max(o[k], o[k] + d[k] * far) < b[k] || std::min(o[k], o[k] + d[k] * far) > b[k + 3];
                if (out || !c->collision.raycast(o, d, far, h)) continue;
                far = h.t, hit = h, any = true;
                if (key) *key = &c->scene.modelKeys[size_t(c->scene.placements[size_t(h.placement)].model)];
            }
        return any;
    }
    float ground(float x, float y) {
        ExteriorCell* c = at(cellCoord(x), cellCoord(y));
        return c->hasLand ? c->terrain.heightAt(x, y) : -1e9f;
    }
    // Lo que se ve mirando desde arriba: las caras de espaldas no se pintan
    float seen(float x, float y, float top) {
        const float low = ground(x, y), down[3] = {0, 0, -1};
        float o[3] = {x, y, top};
        for (int i = 0; i < 40 && o[2] > low; ++i) {
            CollisionWorld::RayHit h;
            if (!ray(o, down, o[2] - low, h)) break;
            o[2] -= h.t;
            if (!h.behind) return o[2];
            o[2] -= 1;
        }
        return low;
    }
};

struct Region {
    float z = 0;
    std::set<std::pair<int, int>> in;  // puntos de la rejilla
    std::vector<P2> edge;
    float area = 0, mid[2] = {};
    int hits = 0, back = 0;  // paredes tocadas, y las que se ven por detrás: dentro de un edificio; en una plaza se ven por delante
};
constexpr float kStep = 64, kReach = 3400;

// Lo que queda cerrado a esa altura alrededor de (x, y). false: se sale
bool flood(Land& land, float x, float y, float z, Region& r, std::map<std::string, int>* models) {
    r.in.clear(), r.edge.clear(), r.z = z, r.hits = r.back = 0;
    std::vector<std::pair<int, int>> todo{{0, 0}};
    r.in.insert({0, 0});
    std::map<std::array<int, 3>, P2> cut;  // punto y lado -> dónde está la pared
    const int dx[4] = {1, 0, -1, 0}, dy[4] = {0, 1, 0, -1};
    while (!todo.empty()) {
        const auto [i, j] = todo.back();
        todo.pop_back();
        for (int k = 0; k < 4; ++k) {
            const float o[3] = {x + float(i) * kStep, y + float(j) * kStep, z}, d[3] = {float(dx[k]), float(dy[k]), 0};
            CollisionWorld::RayHit h;
            const std::string* key = nullptr;
            bool shut = land.ray(o, d, kStep, h, &key);
            r.hits += shut, r.back += shut && h.behind;
            if (!shut) {  // y mirando desde el otro lado
                const float o2[3] = {o[0] + d[0] * kStep, o[1] + d[1] * kStep, z}, d2[3] = {-d[0], -d[1], 0};
                shut = land.ray(o2, d2, kStep, h, &key);
                h.t = kStep - h.t;
            }
            if (shut) {
                cut[{i, j, k}] = {o[0] + d[0] * h.t, o[1] + d[1] * h.t};
                if (models && key) ++(*models)[*key];
                continue;
            }
            const std::pair<int, int> n{i + dx[k], j + dy[k]};
            if (std::hypot(float(n.first), float(n.second)) * kStep > kReach) return false;
            if (r.in.insert(n).second) todo.push_back(n);
        }
    }
    // El borde de fuera, en orden: desde el punto más a la derecha, con la pared siempre a la derecha
    std::pair<int, int> p = *r.in.rbegin();
    int k = 0;
    const auto from = p;
    std::vector<P2> line;
    for (int guard = 0; guard < 20000; ++guard) {
        const auto it = cut.find({p.first, p.second, k});
        if (it != cut.end()) {
            line.push_back(it->second);
            k = (k + 1) % 4;
        } else {
            const std::pair<int, int> n{p.first + dx[k], p.second + dy[k]};
            p = n, k = (k + 3) % 4;
        }
        if (p == from && k == 0 && guard) break;
    }
    // Las rectas: se quitan los puntos que sobran y las esquinas salen de alargar los lados
    std::vector<char> keep(line.size(), 0);
    if (line.size() < 3) return true;
    size_t far = 0;
    for (size_t i = 0; i < line.size(); ++i) if (std::hypot(line[i][0] - line[0][0], line[i][1] - line[0][1]) > std::hypot(line[far][0] - line[0][0], line[far][1] - line[0][1])) far = i;
    keep[0] = keep[far] = 1;
    std::vector<std::pair<size_t, size_t>> spans{{0, far}, {far, line.size()}};
    while (!spans.empty()) {
        const auto [a, b] = spans.back();
        spans.pop_back();
        const P2 &pa = line[a], &pb = line[b % line.size()];
        const float ux = pb[0] - pa[0], uy = pb[1] - pa[1], l = std::max(std::hypot(ux, uy), 1e-3f);
        float most = 22;
        size_t at = 0;
        for (size_t i = a + 1; i < b; ++i) {
            const float off = std::fabs((line[i][0] - pa[0]) * uy - (line[i][1] - pa[1]) * ux) / l;
            if (off > most) most = off, at = i;
        }
        if (at) keep[at] = 1, spans.push_back({a, at}), spans.push_back({at, b});
    }
    std::vector<P2> poly;
    for (size_t i = 0; i < line.size(); ++i) if (keep[i]) poly.push_back(line[i]);
    // Un lado corto entre dos largos que no van igual: la esquina que la rejilla se ha comido
    for (bool again = true; again && poly.size() > 4;) {
        again = false;
        for (size_t i = 0; i < poly.size() && !again; ++i) {
            const size_t n = poly.size();
            const P2 a = poly[i], b = poly[(i + 1) % n], c = poly[(i + 2) % n], d = poly[(i + 3) % n];
            const float l = std::hypot(c[0] - b[0], c[1] - b[1]);
            if (l > 100 || std::hypot(b[0] - a[0], b[1] - a[1]) < l * 1.5f || std::hypot(d[0] - c[0], d[1] - c[1]) < l * 1.5f) continue;
            const float ux = b[0] - a[0], uy = b[1] - a[1], vx = d[0] - c[0], vy = d[1] - c[1], cr = ux * vy - uy * vx;
            if (std::fabs(cr) < 0.3f * std::hypot(ux, uy) * std::hypot(vx, vy)) continue;
            const float t = ((c[0] - a[0]) * vy - (c[1] - a[1]) * vx) / cr;
            const P2 x2{a[0] + ux * t, a[1] + uy * t};
            if (std::hypot(x2[0] - b[0], x2[1] - b[1]) > 110 || std::hypot(x2[0] - c[0], x2[1] - c[1]) > 110) continue;
            poly[(i + 1) % n] = x2;
            poly.erase(poly.begin() + ptrdiff_t((i + 2) % n));
            again = true;
        }
    }
    r.edge = poly;
    r.area = r.mid[0] = r.mid[1] = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const P2 &a = poly[i], &b = poly[(i + 1) % poly.size()];
        r.area += (a[0] - x) * (b[1] - y) - (b[0] - x) * (a[1] - y);
        r.mid[0] += a[0] / float(poly.size()), r.mid[1] += a[1] / float(poly.size());
    }
    r.area = std::fabs(r.area) / 2;
    return true;
}

bool inside(const std::vector<P2>& poly, float x, float y) {
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i][1] > y) != (poly[j][1] > y) && x < (poly[j][0] - poly[i][0]) * (y - poly[i][1]) / (poly[j][1] - poly[i][1]) + poly[i][0]) in = !in;
    return in;
}

int search(const EsmFile& esm, const GameData& gd, const Worldspace& ws, int x0, int y0, int x1, int y1) {
    Land land(esm, gd, ws);
    NavWorld nav(esm);
    std::vector<Region> found;
    int count = 0;
    for (int cy = y0; cy <= y1; ++cy) {
        land.drop(cy - 2);
        for (int cx = x0; cx <= x1; ++cx) {
            ExteriorCell* c = land.at(cx, cy);
            bool any = false;
            float top = -1e9f;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    ExteriorCell* n = land.at(cx + dx, cy + dy);
                    any |= land.walls[{cx + dx, cy + dy}];
                    for (const Placement& p : n->scene.placements) if (wall(n->scene, p)) top = std::max(top, p.center[2] + p.radius);
                }
            if (!any || !c->hasLand) continue;
            for (int gy = 0; gy < 32; ++gy)
                for (int gx = 0; gx < 32; ++gx) {
                    const float x = (float(cx) + (float(gx) + 0.5f) / 32) * 4096, y = (float(cy) + (float(gy) + 0.5f) / 32) * 4096;
                    bool known = false;
                    float over = -1e9f;
                    for (const Region& r : found) if (inside(r.edge, x, y)) known = true, over = std::max(over, r.z);
                    const float floor = land.seen(x, y, top + 10);
                    auto closed = [&](float z) {
                        int open = 0;
                        for (int i = 0; i < 16; ++i) {
                            const float a = (float(i) + 0.3f) * 6.2831853f / 16, o[3] = {x, y, z}, d[3] = {std::cos(a), std::sin(a), 0};
                            CollisionWorld::RayHit h;
                            if (!land.ray(o, d, kReach, h) && ++open) return false;
                        }
                        return true;
                    };
                    if (!closed(floor + 200)) continue;
                    Region up;
                    if (known && (over + 120 >= top || !closed(over + 120) || !flood(land, x, y, over + 120, up, nullptr))) continue;  // ya está, y a su altura
                    Region best, r;
                    for (float z = floor + 200, step = 64; step >= 8;) {
                        if (z < top && flood(land, x, y, z, r, nullptr)) best = r, z += step;
                        else if (best.edge.empty()) break;
                        else z -= step, step /= 2, z += step;
                    }
                    if (best.edge.size() < 3) continue;
                    found.push_back(best);
                    if (best.area < 90000) continue;  // un hueco de menos de 4 x 4 m
                    std::map<std::string, int> models;
                    flood(land, x, y, best.z, r, &models);
                    // ¿Se puede estar dentro?
                    int walk = 0, high = 0, doors = 0, things = 0;
                    std::map<std::string, int> what;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = cellCoord(best.mid[0]) + dx, ny = cellCoord(best.mid[1]) + dy;
                            ExteriorCell* n = land.at(nx, ny);
                            const Worldspace::CellInfo* info = ws.cell(nx, ny);
                            for (uint32_t id : nav.ofCell(info && info->cell ? info->cell->formId : 0))
                                if (const NavMesh* m = nav.mesh(id))
                                    for (size_t t = 0; t < m->tris.size(); ++t) {
                                        float p[3];
                                        m->centroid(int(t), p);
                                        high += p[2] > best.z - 200 && inside(best.edge, p[0], p[1]);
                                        walk += p[2] < best.z - 60 && inside(best.edge, p[0], p[1]) && land.seen(p[0], p[1], top + 10) < p[2] + 60;
                                    }
                            for (const auto& d : n->scene.doors) doors += inside(best.edge, d.pos[0], d.pos[1]);
                            for (const Placement& p : n->scene.placements)
                                if (p.refId && p.model >= 0 && !wall(n->scene, p) && p.center[2] < best.z + 100 && inside(best.edge, p.m[12], p.m[13])) ++things, ++what[n->scene.modelKeys[size_t(p.model)]];
                        }
                    std::printf("HUECO %d (%.0f %.0f) alto %.0f suelo %.0f terreno %.0f area %.0f m2 andar %d altos %d puertas %d cosas %d lados %zu\n", ++count, best.mid[0], best.mid[1], best.z, floor,
                                land.ground(x, y), best.area * 0.0143f * 0.0143f, walk, high, doors, things, best.edge.size());
                    std::vector<std::pair<int, std::string>> order;
                    for (const auto& [k, n] : models) order.push_back({-n, k});
                    std::sort(order.begin(), order.end());
                    std::printf("  paredes:");
                    for (size_t i = 0; i < order.size() && i < 4; ++i) std::printf(" %s", order[i].second.substr(order[i].second.find_last_of('\\') + 1).c_str());
                    std::printf("\n  dentro:");
                    int shown = 0;
                    for (const auto& [k, n] : what) if (++shown <= 6) std::printf(" %s x%d", k.substr(k.find_last_of('\\') + 1).c_str(), n);
                    std::printf("\n  ruta: %s", order.empty() ? "-" : order[0].second.c_str());
                    std::printf("\n  borde:");
                    for (const P2& p : best.edge) std::printf(" %.0f,%.0f", p[0], p[1]);
                    std::printf("\n");
                    std::fflush(stdout);
                }
        }
    }
    std::printf("fin: %d huecos\n", count);
    return 0;
}

// Dentro, y no pegado a la pared
bool wellInside(const std::vector<P2>& e, float x, float y) {
    if (!inside(e, x, y)) return false;
    for (size_t i = 0; i < e.size(); ++i) {
        const P2 &a = e[i], &b = e[(i + 1) % e.size()];
        const float dx = b[0] - a[0], dy = b[1] - a[1], t = std::clamp(((x - a[0]) * dx + (y - a[1]) * dy) / std::max(dx * dx + dy * dy, 1.0f), 0.0f, 1.0f);
        if (std::hypot(a[0] + dx * t - x, a[1] + dy * t - y) < 40) return false;
    }
    return true;
}

// Triángulos por los que se anda dentro del contorno, a la altura que sea: si hay alguno, ese edificio se deja como está
int walkable(Land& land, NavWorld& nav, const Region& r) {
    int n = 0;
    std::set<std::pair<int, int>> cells;
    for (const P2& p : r.edge)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) cells.insert({cellCoord(p[0]) + dx, cellCoord(p[1]) + dy});
    for (const auto& [x, y] : cells) {
        const Worldspace::CellInfo* info = land.ws.cell(x, y);
        for (uint32_t id : nav.ofCell(info && info->cell ? info->cell->formId : 0))
            if (const NavMesh* m = nav.mesh(id))
                for (size_t t = 0; t < m->tris.size(); ++t) {
                    float p[3];
                    m->centroid(int(t), p);
                    n += wellInside(r.edge, p[0], p[1]);
                }
    }
    return n;
}

// Por la entrada estándar, "x y z" de un punto de cada hueco: lo que se ve por detrás de sus paredes
int measure(const EsmFile& esm, const GameData& gd, const Worldspace& ws) {
    Land land(esm, gd, ws);
    NavWorld nav(esm);
    float x, y, z;
    int row = -1000;
    while (std::scanf("%f %f %f", &x, &y, &z) == 3) {
        if (cellCoord(y) != row) land.drop((row = cellCoord(y)) - 2);
        Region r;
        bool shut = flood(land, x, y, z, r, nullptr);
        for (int i = 0; i < 4 && !shut; ++i) shut = flood(land, x, y, z -= 12, r, nullptr);  // justo en el filo de la pared
        int bare = 0;  // por dónde se ve el desierto desde arriba: si hay un tejado de verdad, no hace falta otro
        for (const auto& [i, j] : r.in) {
            const float px = x + float(i) * kStep, py = y + float(j) * kStep;
            bare += land.seen(px, py, z) < land.ground(px, py) + 40;
        }
        std::printf("%.0f %.0f %.0f %d %d %.0f %d %d\n", x, y, z, int(shut), r.hits ? r.back * 100 / r.hits : 0, shut ? r.area * 0.0143f * 0.0143f : 0, shut ? walkable(land, nav, r) : 0, r.in.empty() ? 0 : bare * 100 / int(r.in.size()));
    }
    return 0;
}

// Los techos del juego: bien cubiertos, ninguno sobre un sitio por el que se anda, y se pintan y aguantan de cerca y de lejos
int check(const EsmFile& esm, const GameData& gd, const Worldspace& ws) {
    int bad = 0;
    auto say = [&](bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL", what.c_str()), bad += !ok; };
    Land land(esm, gd, ws);
    NavWorld nav(esm);
    int thin = 0, walked = 0, parked = 0;
    double all = 0;
    for (const Roof& r : roofs()) {
        Region g;
        double area = 0, covered = 0;
        for (size_t i = 0; i + 1 < r.xy.size(); i += 2) g.edge.push_back({r.xy[i], r.xy[i + 1]});
        const P2 from = g.edge[0];
        for (size_t i = 0; i < g.edge.size(); ++i) {
            const P2 &a = g.edge[i], &b = g.edge[(i + 1) % g.edge.size()];
            area += (double(a[0]) - from[0]) * (double(b[1]) - from[1]) - (double(b[0]) - from[0]) * (double(a[1]) - from[1]);
        }
        const std::vector<uint16_t> t = coverRoof(r.xy);
        for (size_t i = 0; i + 2 < t.size(); i += 3) {
            const P2 &a = g.edge[t[i]], &b = g.edge[t[i + 1]], &c = g.edge[t[i + 2]];
            covered += std::fabs((double(b[0]) - a[0]) * (double(c[1]) - a[1]) - (double(b[1]) - a[1]) * (double(c[0]) - a[0]));
        }
        all += area / 2;
        if (std::fabs(covered - area) > area * 0.02) ++thin, std::printf("  contorno raro en %.0f %.0f: %.0f de %.0f\n", from[0], from[1], covered, area);
        if (walkable(land, nav, g)) ++walked, std::printf("  se anda en %.0f %.0f\n", from[0], from[1]);
        for (const VertibirdSpot& s : kVertibirdSpots) parked += inside(g.edge, s.pos[0], s.pos[1]);
    }
    char b[200];
    std::snprintf(b, sizeof b, "%zu techos, %.0f m2; mal cubiertos %d", roofs().size(), all * 0.0143 * 0.0143, thin), say(!thin && roofs().size() > 1500, b);
    std::snprintf(b, sizeof b, "sobre sitios por los que se anda %d, sobre Vertibirds aparcados %d", walked, parked), say(!walked && !parked, b);
    // RobCo de cerca: se pinta, aguanta y a la torre de al lado no se le pone
    ExteriorCell c, tower;
    std::string err;
    const float x = -25640, y = -45224;
    float z = 0;
    bool stands = false;
    for (int i = 0; i < 9 && !(stands && z > 13000); ++i) {
        buildExteriorCell(esm, gd, ws, land.tex, cellCoord(x) + i % 3 - 1, cellCoord(y) + i / 3 - 1, true, c, &err);
        c.collision.build(c.scene);
        stands = c.collision.groundHeight(x, y, 14500, 12000, z);
    }
    std::snprintf(b, sizeof b, "RobCo de cerca: se pisa a %.0f", z), say(stands && std::fabs(z - 13376) < 30, b);
    size_t inner = 0, outer = 0;
    for (size_t i = 0; i < c.scene.models.size(); ++i)
        if (has(c.scene.modelKeys[i], "\\buildingkits\\"))
            for (const NifShape& s : c.scene.models[i].shapes) ++(s.doubleSided ? inner : outer);
    std::snprintf(b, sizeof b, "paredes: %zu piezas por las dos caras, %zu no", inner, outer), say(inner > 0, b);
    buildExteriorCell(esm, gd, ws, land.tex, cellCoord(-20317.0f), cellCoord(-50984.0f), true, tower, &err);
    tower.collision.build(tower.scene);
    CollisionWorld::RayHit hit;
    const float up[3] = {-20317, -50984, 13100}, dir[3] = {0, 0, 1};
    say(!tower.collision.raycast(up, dir, 3000, hit), "la torre en la que se entra sigue abierta");
    // De lejos, en todos los niveles: los mismos
    const LodBlockId id{ExteriorKind::LodObjects, 4, -8, -12};
    ExteriorCell block;
    buildLodBlock(gd, "Wasteland", id, block, &err);
    bool far = false;
    for (const std::string& k : block.scene.modelKeys) far |= k.rfind("techos ", 0) == 0;
    say(far, "RobCo de lejos lleva su techo");
    ExteriorCell other;
    addRoofs(other.scene, "DCWorld01", -8, -12, 8);
    say(other.scene.models.empty(), "en otros mundos no se pone ninguno");
    std::printf("%d mal\n", bad);
    return bad ? 1 : 0;
}

}  // namespace

int techosCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!cineData(argv[2], esm, gd)) return 1;
    Worldspace ws;
    if (!ws.open(esm, argv[3], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    if (std::string(argv[4]) == "tamano") {
        int x0, y0, x1, y1;
        ws.bounds(x0, y0, x1, y1);
        std::printf("%d %d %d %d\n", x0, y0, x1, y1);
        return 0;
    }
    if (std::string(argv[4]) == "buscar" && argc >= 9) return search(esm, gd, ws, std::atoi(argv[5]), std::atoi(argv[6]), std::atoi(argv[7]), std::atoi(argv[8]));
    if (std::string(argv[4]) == "comprobar") return check(esm, gd, ws);
    if (std::string(argv[4]) == "medir") return measure(esm, gd, ws);
    return 2;
}
