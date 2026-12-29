// f3info papeles <Data> [opciones]: los papeles y la basura del suelo, ¿a qué altura quedan sobre lo que se pinta debajo?
//   --medir MUNDO x y radio [--cada]  las alturas, en esas celdas
//   --celda CELDA...     lo mismo en interiores, con los papeles donde dicen los datos y posados, y lo que se tarda
//   --columna MUNDO x,y z  todo lo que se pinta en esa vertical
//   --diagonal MUNDO       por dónde parte el original los cuadros del terreno, según las mallas de navegación
//   --decals               modelos con banderas de decal; --modelo RUTA: sus vértices
//   al final, --antes: con los papeles donde dicen los datos
//   (nada)              qué modelos de papeles y basura hay y cuántas veces salen en cada mundo
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/exterior.h"
#include "world/navmesh.h"
#include "world/settle.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
bool litter(const std::string& k) {
    for (const char* w : {"paper", "trash", "litter", "scatter", "garbage", "newspaper", "leaves", "debris", "rubbish", "decal", "book", "magazine", "junk"})
        if (k.find(w) != std::string::npos) return true;
    return false;
}
// Lo que va plano, pegado al suelo
bool flatLitter(const std::string& k) {
    for (const char* w : {"streetlitter", "paperdebris", "assortedpapers", "officepapers", "office\\paper0"})
        if (k.find(w) != std::string::npos) return true;
    return false;
}
// Lo que se pinta en una celda y sirve de suelo, en una rejilla por (x, y)
struct Painted {
    struct Tri { float v[3][3]; int model; };
    static constexpr int kSide = 64;
    static constexpr float kStep = kExteriorCellSize / kSide;
    float ox = 0, oy = 0;
    std::vector<Tri> tris;
    std::vector<std::vector<int>> grid = std::vector<std::vector<int>>(kSide * kSide);
    void build(const ExteriorCell& c) {
        ox = float(c.x) * kExteriorCellSize, oy = float(c.y) * kExteriorCellSize;
        const CellScene& sc = c.scene;
        for (size_t i = 0; i < sc.placements.size(); ++i) {
            const Placement& p = sc.placements[i];
            if (p.hidden || p.actor || p.model < 0 || int(i) == c.terrainPlacement || flatLitter(sc.modelKeys[size_t(p.model)])) continue;
            for (const NifShape& s : sc.models[size_t(p.model)].shapes) {
                if (s.alphaBlend && !s.alphaTest) continue;
                for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                    Tri tr;
                    tr.model = p.model;
                    for (int k = 0; k < 3; ++k) {
                        const float* v = &s.positions[size_t(s.indices[t + size_t(k)]) * 3];
                        for (int a = 0; a < 3; ++a) tr.v[k][a] = p.m[a] * v[0] + p.m[4 + a] * v[1] + p.m[8 + a] * v[2] + p.m[12 + a];
                    }
                    int lo[2], hi[2];
                    for (int a = 0; a < 2; ++a) {
                        const float o = a ? oy : ox;
                        lo[a] = int(std::floor((std::min({tr.v[0][a], tr.v[1][a], tr.v[2][a]}) - o) / kStep));
                        hi[a] = int(std::floor((std::max({tr.v[0][a], tr.v[1][a], tr.v[2][a]}) - o) / kStep));
                    }
                    if (hi[0] < 0 || hi[1] < 0 || lo[0] >= kSide || lo[1] >= kSide) continue;
                    tris.push_back(tr);
                    for (int y = std::max(lo[1], 0); y <= std::min(hi[1], kSide - 1); ++y)
                        for (int x = std::max(lo[0], 0); x <= std::min(hi[0], kSide - 1); ++x) grid[size_t(y * kSide + x)].push_back(int(tris.size()) - 1);
                }
            }
        }
    }
    // La superficie más cercana a z en vertical (los objetos; el terreno, aparte)
    bool nearest(float x, float y, float z, float& out, int& model) const {
        const int gx = int((x - ox) / kStep), gy = int((y - oy) / kStep);
        if (gx < 0 || gy < 0 || gx >= kSide || gy >= kSide) return false;
        bool any = false;
        for (int i : grid[size_t(gy * kSide + gx)]) {
            const Tri& t = tris[size_t(i)];
            const float x1 = t.v[1][0] - t.v[0][0], y1 = t.v[1][1] - t.v[0][1], x2 = t.v[2][0] - t.v[0][0], y2 = t.v[2][1] - t.v[0][1];
            const float det = x1 * y2 - x2 * y1;
            if (std::fabs(det) < 1e-3f) continue;
            const float px = x - t.v[0][0], py = y - t.v[0][1], u = (px * y2 - x2 * py) / det, w = (x1 * py - px * y1) / det;
            if (u < 0 || w < 0 || u + w > 1) continue;
            const float h = t.v[0][2] + u * (t.v[1][2] - t.v[0][2]) + w * (t.v[2][2] - t.v[0][2]);
            if (!any || std::fabs(h - z) < std::fabs(out - z)) out = h, model = t.model, any = true;
        }
        return any;
    }
};

float at(std::vector<float>& v, float q);

// Alturas de los papeles de un interior sobre lo que se pinta debajo
void indoorHeights(const CellScene& sc, std::vector<float>& out) {
    struct Box { const Placement* p; const NifShape* s; float lo[2], hi[2]; };
    std::vector<Box> floors;
    const auto world = [](const Placement& p, const float* v, int a) { return p.m[a] * v[0] + p.m[4 + a] * v[1] + p.m[8 + a] * v[2] + p.m[12 + a]; };
    for (const Placement& p : sc.placements) {
        if (p.hidden || p.actor || p.model < 0 || flatLitter(sc.modelKeys[size_t(p.model)])) continue;
        for (const NifShape& s : sc.models[size_t(p.model)].shapes) {
            if (s.alphaBlend && !s.alphaTest) continue;
            Box b{&p, &s, {1e30f, 1e30f}, {-1e30f, -1e30f}};
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3)
                for (int a = 0; a < 2; ++a) b.lo[a] = std::min(b.lo[a], world(p, &s.positions[v], a)), b.hi[a] = std::max(b.hi[a], world(p, &s.positions[v], a));
            floors.push_back(b);
        }
    }
    for (const Placement& p : sc.placements) {
        if (p.hidden || p.model < 0 || !flatLitter(sc.modelKeys[size_t(p.model)])) continue;
        for (const NifShape& s : sc.models[size_t(p.model)].shapes)
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
                const float w[3] = {world(p, &s.positions[v], 0), world(p, &s.positions[v], 1), world(p, &s.positions[v], 2)};
                float best = 1e9f;
                for (const Box& b : floors) {
                    if (w[0] < b.lo[0] || w[0] > b.hi[0] || w[1] < b.lo[1] || w[1] > b.hi[1]) continue;
                    for (size_t t = 0; t + 2 < b.s->indices.size(); t += 3) {
                        float q[3][3];
                        for (int k = 0; k < 3; ++k)
                            for (int a = 0; a < 3; ++a) q[k][a] = world(*b.p, &b.s->positions[size_t(b.s->indices[t + size_t(k)]) * 3], a);
                        const float x1 = q[1][0] - q[0][0], y1 = q[1][1] - q[0][1], x2 = q[2][0] - q[0][0], y2 = q[2][1] - q[0][1], det = x1 * y2 - x2 * y1;
                        if (std::fabs(det) < 1e-3f) continue;
                        const float px = w[0] - q[0][0], py = w[1] - q[0][1], u = (px * y2 - x2 * py) / det, k = (x1 * py - px * y1) / det;
                        if (u < 0 || k < 0 || u + k > 1) continue;
                        const float h = w[2] - (q[0][2] + u * (q[1][2] - q[0][2]) + k * (q[2][2] - q[0][2]));
                        if (std::fabs(h) < std::fabs(best)) best = h;
                    }
                }
                if (std::fabs(best) <= 12) out.push_back(best);
            }
    }
}

// El terreno con cada forma de partir los cuadros en triángulos: 0 la diagonal 00-11, 1 la 10-01, 2 y 3 alternadas
float landHeight(const TerrainChunk& t, float wx, float wy, int way) {
    float fx = std::clamp((wx - t.originX()) / kLandSpacing, 0.0f, float(kLandSide - 1) - 1e-3f);
    float fy = std::clamp((wy - t.originY()) / kLandSpacing, 0.0f, float(kLandSide - 1) - 1e-3f);
    const int c = int(fx), r = int(fy);
    const float x = fx - float(c), y = fy - float(r);
    const float a = t.heights[r * kLandSide + c], b = t.heights[r * kLandSide + c + 1], d = t.heights[(r + 1) * kLandSide + c], e = t.heights[(r + 1) * kLandSide + c + 1];
    const bool other = way == 1 || (way == 2 && ((r + c) & 1)) || (way == 3 && !((r + c) & 1));
    if (!other) return x >= y ? a + x * (b - a) + y * (e - b) : a + y * (d - a) + x * (e - d);
    return x + y <= 1 ? a + x * (b - a) + y * (d - a) : e + (1 - x) * (d - e) + (1 - y) * (b - e);
}

float at(std::vector<float>& v, float q) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, size_t(q * float(v.size())))];
}

// Celdas montadas, con lo que se pinta y (havok) la colisión del original; se sueltan al bajar de fila
struct Cells {
    const EsmFile& esm;
    const GameData& gd;
    const Worldspace& ws;
    LandTextures tex{esm, gd};
    struct One { ExteriorCell c; Painted paint, havok; bool ok = false; };
    std::map<std::pair<int, int>, std::unique_ptr<One>> have;  // (y, x)
    One* get(int x, int y) {
        auto& p = have[{y, x}];
        if (!p) {
            p = std::make_unique<One>();
            if (ws.cell(x, y) && buildExteriorCell(esm, gd, ws, tex, x, y, true, p->c)) {
                p->ok = true;
                p->paint.build(p->c);
                ExteriorCell h;
                h.x = x, h.y = y;
                h.scene.placements = p->c.scene.placements, h.scene.modelKeys = p->c.scene.modelKeys;
                h.terrainPlacement = p->c.terrainPlacement;
                h.scene.models.resize(p->c.scene.models.size());
                for (size_t i = 0; i < h.scene.models.size(); ++i) {
                    std::vector<uint8_t> bytes;
                    std::vector<float> t;
                    if (!gd.read(h.scene.modelKeys[i], bytes) || !loadNifCollision(bytes.data(), bytes.size(), p->c.scene.models[i], t)) continue;
                    for (size_t k = 0; k < t.size(); k += 9 * 20000) {
                        NifShape s;
                        s.positions.assign(t.begin() + long(k), t.begin() + long(std::min(t.size(), k + 9 * 20000)));
                        for (size_t v = 0; v < s.positions.size() / 3; ++v) s.indices.push_back(uint16_t(v));
                        h.scene.models[i].shapes.push_back(std::move(s));
                    }
                }
                p->havok.build(h);
            }
        }
        return p->ok ? p.get() : nullptr;
    }
    void below(int y) {
        while (!have.empty() && have.begin()->first.first < y) have.erase(have.begin());
    }
};

bool decalShape(const NifShape& s) { return s.shaderFlags >= 0 && (s.shaderFlags & 0x0C000000); }

// --medir MUNDO x y radio [--cada] [--solo]: altura de cada vértice de los papeles sobre lo que se pinta debajo
int measure(const EsmFile& esm, const GameData& gd, const std::string& world, int cx, int cy, int radius, bool each, const std::map<uint32_t, std::string>& flat) {
    Worldspace ws;
    std::string err;
    if (!ws.open(esm, world, &err)) return std::printf("%s\n", err.c_str()), 2;
    Cells cells{esm, gd, ws};
    struct Stat { std::vector<float> all, land, mesh, havok, mid; int refs = 0, bare = 0, lone = 0; };
    std::map<std::string, Stat> by;
    std::vector<float> ways[4];
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (int y = cy - radius; y <= cy + radius; ++y) {
        cells.below(y - 1);
        for (int x = cx - radius; x <= cx + radius; ++x) {
            const auto* info = ws.cell(x, y);
            if (!info) continue;
            bool any = false;
            for (const Record* r : info->refs) {
                if (any || !esm.subRecords(*r, subs, scratch)) continue;
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("NAME") && s.size >= 4) {
                        uint32_t b;
                        std::memcpy(&b, s.data, 4);
                        any = any || flat.count(b);
                    }
            }
            Cells::One* one = any ? cells.get(x, y) : nullptr;
            if (!one) continue;
            const CellScene& sc = one->c.scene;
            for (const Placement& p : sc.placements) {
                if (p.model < 0 || p.hidden || !flatLitter(sc.modelKeys[size_t(p.model)])) continue;
                std::string key = sc.modelKeys[size_t(p.model)];
                key = key.substr(key.rfind('\\') + 1);
                if (key.find('|') != std::string::npos) key.erase(key.find('|'));
                Stat& st = by[key];
                ++st.refs;
                std::vector<float> mine;
                std::map<std::string, int> on;
                bool other = false;
                size_t verts = 0;
                for (const NifShape& s : sc.models[size_t(p.model)].shapes)
                    for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
                        float w[3];
                        ++verts;
                        for (int a = 0; a < 3; ++a) w[a] = p.m[a] * s.positions[v] + p.m[4 + a] * s.positions[v + 1] + p.m[8 + a] * s.positions[v + 2] + p.m[12 + a];
                        const int hx = cellCoord(w[0]), hy = cellCoord(w[1]);
                        float best = -1e9f, hav = -1e9f, land = -1e9f;
                        std::string name = "nada";
                        const TerrainChunk* chunk = nullptr;
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dx = -1; dx <= 1; ++dx) {
                                Cells::One* n = cells.get(x + dx, y + dy);
                                if (!n) continue;
                                float h;
                                int m;
                                if (n->paint.nearest(w[0], w[1], w[2], h, m) && std::fabs(h - w[2]) < std::fabs(best - w[2])) best = h, name = n->c.scene.modelKeys[size_t(m)], other = other || dx || dy;
                                if (n->havok.nearest(w[0], w[1], w[2], h, m) && std::fabs(h - w[2]) < std::fabs(hav - w[2])) hav = h;
                                if (n->c.x == hx && n->c.y == hy && n->c.hasLand) land = n->c.terrain.heightAt(w[0], w[1]), chunk = &n->c.terrain;
                            }
                        const bool onLand = std::fabs(land - w[2]) < std::fabs(best - w[2]);
                        const float h = w[2] - (onLand ? land : best);
                        if (std::fabs(h) > 12) continue;  // asoma por un bordillo o cuelga: no es el suelo donde está
                        st.all.push_back(h), mine.push_back(h);
                        (onLand ? st.land : st.mesh).push_back(h);
                        if (!onLand && std::fabs(w[2] - hav) < 12) st.havok.push_back(w[2] - hav);
                        if (onLand) name = "terreno";
                        ++on[name.substr(name.rfind('\\') + 1)];
                        if (onLand && chunk)
                            for (int k = 0; k < 4; ++k) ways[k].push_back(w[2] - landHeight(*chunk, w[0], w[1], k));
                    }
                if (mine.size() * 2 < verts) ++st.bare;
                st.lone += other;
                const float med = at(mine, 0.5f);
                if (!mine.empty()) st.mid.push_back(med);
                if (each && !mine.empty()) {
                    std::string what;
                    for (auto& [n, k] : on) what += " " + n + ":" + std::to_string(k);
                    std::printf("  %08X %-28s (%.0f %.0f %.0f) mediana %+.1f, de %+.1f a %+.1f, %zu de %zu vértices sobre%s\n", p.refId, key.c_str(), p.m[12], p.m[13], p.m[14], med, mine.front(), mine.back(), mine.size(), verts, what.c_str());
                }
            }
        }
    }
    std::printf("%s: altura de los vértices sobre lo pintado (unidades; 70 = 1 m): p5, p25, mediana, p75, p95\n", world.c_str());
    for (auto& [k, s] : by) {
        std::printf("  %-28s %4d refs (%d con menos de la mitad cerca del suelo, %d sobre algo de otra celda)\n", k.c_str(), s.refs, s.bare, s.lone);
        const char* names[5] = {"todo", "terreno", "mallas", "colisión Havok", "mediana por ref"};
        std::vector<float>* vs[5] = {&s.all, &s.land, &s.mesh, &s.havok, &s.mid};
        for (int i = 0; i < 5; ++i)
            if (!vs[i]->empty()) std::printf("      %-16s %6zu: %+.1f %+.1f %+.1f %+.1f %+.1f\n", names[i], vs[i]->size(), at(*vs[i], .05f), at(*vs[i], .25f), at(*vs[i], .5f), at(*vs[i], .75f), at(*vs[i], .95f));
    }
    const char* names[4] = {"00-11 (la del port)", "10-01", "alternada, par 00-11", "alternada, par 10-01"};
    if (!ways[0].empty())
        for (int k = 0; k < 4; ++k) std::printf("  terreno partido %-22s p5 %+.2f, mediana %+.2f, p95 %+.2f (%zu)\n", names[k], at(ways[k], .05f), at(ways[k], .5f), at(ways[k], .95f), ways[k].size());
    return 0;
}

// --diagonal MUNDO: los vértices de las mallas de navegación, hechas sobre el terreno, dicen por dónde parte el original cada cuadro
int diagonal(const EsmFile& esm, const GameData& gd, const std::string& world) {
    Worldspace ws;
    std::string err;
    if (!ws.open(esm, world, &err)) return std::printf("%s\n", err.c_str()), 2;
    LandTextures tex(esm, gd);
    NavWorld nav(esm);
    std::vector<float> off[4];
    long wins[4] = {0, 0, 0, 0}, near[4] = {0, 0, 0, 0}, n = 0;
    int x0, y0, x1, y1;
    ws.bounds(x0, y0, x1, y1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const auto* c = ws.cell(x, y);
            TerrainChunk t;
            if (!c || !c->cell || !buildTerrain(esm, ws, x, y, tex, t)) continue;
            for (uint32_t id : nav.ofCell(c->cell->formId)) {
                const NavMesh* m = nav.mesh(id);
                if (!m) continue;
                for (size_t v = 0; v * 3 + 2 < m->verts.size(); ++v) {
                    const float* p = m->vert(int(v));
                    if (cellCoord(p[0]) != x || cellCoord(p[1]) != y) continue;
                    float h[4], d[4];
                    for (int k = 0; k < 4; ++k) h[k] = landHeight(t, p[0], p[1], k), d[k] = std::fabs(p[2] - h[k]);
                    if (std::fabs(h[0] - h[1]) < 6 || std::min(d[0], d[1]) > 40) continue;  // solo donde se distinguen
                    ++n;
                    for (int k = 0; k < 4; ++k) {
                        off[k].push_back(d[k]);
                        near[k] += d[k] < 1.5f;
                        wins[k] += d[k] <= std::min(d[0], d[1]);
                    }
                }
            }
        }
    const char* names[4] = {"00-11 (la del port)", "10-01", "alternada, par 00-11", "alternada, par 10-01"};
    std::printf("%s: %ld vértices donde las dos diagonales difieren en más de 6 unidades\n", world.c_str(), n);
    for (int k = 0; k < 4; ++k) std::printf("  %-22s la más cercana en %ld, a menos de 1,5 en %ld; |distancia| mediana %.2f\n", names[k], wins[k], near[k], at(off[k], .5f));
    return 0;
}

// --decals: qué modelos llevan las banderas de decal (0x04000000, 0x08000000), cuántas veces salen y si van en horizontal
void decals(const EsmFile& esm, const GameData& gd, const std::map<uint32_t, std::string>& model) {
    struct Use { int out = 0, in = 0, level = 0; };
    std::map<std::string, Use> uses;
    std::map<uint32_t, std::string> is;
    std::vector<uint8_t> raw;
    for (auto& [f, m] : model) {
        if (m.size() < 6 || m[4] != ' ' || m.rfind("TXST", 0) == 0) continue;
        NifModel n;
        if (!gd.read("meshes\\" + m.substr(5), raw) || !loadNif(raw.data(), raw.size(), n)) continue;
        size_t flat = 0, dec = 0;
        for (const NifShape& s : n.shapes)
            if (decalShape(s)) {
                ++dec;
                float z = 0;
                for (size_t v = 2; v < s.normals.size(); v += 3) z += s.normals[v];
                flat += z / float(std::max<size_t>(s.normals.size() / 3, 1)) > 0.7f;
            }
        char b[80];
        std::snprintf(b, sizeof b, " [%zu decal de %zu, %zu tumbadas]", dec, n.shapes.size(), flat);
        if (dec) is[f] = m + b;
    }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !esm.subRecords(r, subs, scratch)) continue;
        uint32_t b = 0;
        float rot[3] = {0, 0, 0};
        for (const SubRecord& s : subs)
            if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&b, s.data, 4);
            else if (s.type == fourcc("DATA") && s.size >= 24) std::memcpy(rot, s.data + 12, 12);
        auto it = is.find(b);
        if (it == is.end()) continue;
        Use& u = uses[it->second];
        ++(esm.worldOf(r) ? u.out : u.in);
        u.level += std::cos(rot[0]) * std::cos(rot[1]) > 0.7f;
    }
    std::vector<std::pair<int, std::string>> list;
    for (auto& [k, u] : uses) list.push_back({u.out, k + "  dentro " + std::to_string(u.in) + ", sin tumbar " + std::to_string(u.level)});
    std::sort(list.rbegin(), list.rend());
    for (auto& [n, k] : list) std::printf("%5d fuera %s\n", n, k.c_str());
}
}  // namespace

int papelesCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2];
    settleOn = std::string(argv[argc - 1]) != "--antes";  // --antes: los papeles donde dicen los datos
    argc -= !settleOn;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !openGameData(esm, dir, gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    if (argc > 4 && std::string(argv[3]) == "--modelo") {  // vértices y nodos de un modelo, y el fichero suelto
        std::vector<uint8_t> raw;
        NifModel m;
        if (!gd.read(BsaArchive::normalize(argv[4]), raw) || !loadNif(raw.data(), raw.size(), m, &err)) return std::puts("no se lee"), 1;
        for (const NifShape& s : m.shapes)
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) std::printf("  %8.2f %8.2f %7.3f  uv %.3f %.3f\n", s.positions[v], s.positions[v + 1], s.positions[v + 2], s.uvs.size() > v / 3 * 2 ? s.uvs[v / 3 * 2] : 0, s.uvs.size() > v / 3 * 2 ? s.uvs[v / 3 * 2 + 1] : 0);
        if (argc > 5)
            if (FILE* f = std::fopen(argv[5], "wb")) std::fwrite(raw.data(), 1, raw.size(), f), std::fclose(f);
        return 0;
    }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    std::map<uint32_t, std::string> model;  // base -> tipo y modelo
    for (const Record& r : esm.records()) {
        const std::string t = fourccStr(r.type);
        if (t != "STAT" && t != "SCOL" && t != "MSTT" && t != "MISC" && t != "ACTI" && t != "GRAS" && t != "BOOK" && t != "TXST") continue;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL")) {
                model[r.formId] = t + " " + BsaArchive::normalize(std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)));
                break;
            }
        if (t == "TXST" && !model.count(r.formId)) model[r.formId] = "TXST " + esm.editorId(r);
    }
    std::map<uint32_t, std::string> flat;
    for (auto& [f, m] : model)
        if (flatLitter(m)) flat[f] = m;
    if (argc > 7 && std::string(argv[3]) == "--medir") return measure(esm, gd, argv[4], std::atoi(argv[5]), std::atoi(argv[6]), std::atoi(argv[7]), argc > 8, flat);
    if (argc > 6 && std::string(argv[3]) == "--columna") {  // --columna MUNDO x,y z: todo lo que se pinta en esa vertical, a menos de 30
        Worldspace ws;
        float x = 0, y = 0;
        const float z = float(std::atof(argv[6]));
        if (std::sscanf(argv[5], "%f,%f", &x, &y) != 2 || !ws.open(esm, argv[4], &err)) return 2;
        LandTextures tex(esm, gd);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                ExteriorCell c;
                if (!buildExteriorCell(esm, gd, ws, tex, cellCoord(x) + dx, cellCoord(y) + dy, true, c)) continue;
                if (!dx && !dy && c.hasLand) std::printf("  %9.2f terreno\n", c.terrain.heightAt(x, y));
                for (const Placement& p : c.scene.placements)
                    for (const NifShape& s : c.scene.models[size_t(p.model)].shapes)
                        for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                            float q[3][3];
                            for (size_t k = 0; k < 3; ++k)
                                for (size_t a = 0; a < 3; ++a) { const float* v = &s.positions[size_t(s.indices[t + k]) * 3]; q[k][a] = p.m[a] * v[0] + p.m[4 + a] * v[1] + p.m[8 + a] * v[2] + p.m[12 + a]; }
                            const float x1 = q[1][0] - q[0][0], y1 = q[1][1] - q[0][1], x2 = q[2][0] - q[0][0], y2 = q[2][1] - q[0][1], det = x1 * y2 - x2 * y1;
                            if (std::fabs(det) < 1e-3f) continue;
                            const float u = ((x - q[0][0]) * y2 - x2 * (y - q[0][1])) / det, w = (x1 * (y - q[0][1]) - (x - q[0][0]) * y1) / det;
                            if (u < 0 || w < 0 || u + w > 1) continue;
                            const float h = q[0][2] + u * (q[1][2] - q[0][2]) + w * (q[2][2] - q[0][2]);
                            if (std::fabs(h - z) < 30) std::printf("  %9.2f %08X %s, cara %s, flags %llx, recorte %d mezcla %d, %s%s\n", h, p.refId, c.scene.modelKeys[size_t(p.model)].c_str(), det > 0 ? "arriba" : "abajo", (long long)s.shaderFlags, s.alphaTest, s.alphaBlend, s.diffuse.c_str(), p.hidden ? " (escondido)" : "");
                        }
            }
        return 0;
    }
    if (argc > 4 && std::string(argv[3]) == "--celda") {
        for (int i = 4; i < argc; ++i) {
            CellScene sc;
            settleOn = false;
            if (!buildCell(esm, gd, argv[i], sc, &err)) return std::printf("%s\n", err.c_str()), 1;
            std::vector<float> was, now;
            indoorHeights(sc, was);
            settleOn = true;
            const SettleStats st = settleDecals(sc);
            indoorHeights(sc, now);
            std::printf("%s: %d papeles y manchas, %d posados, %d con hojas sin suelo, %.1f ms; altura 10/50/90 %%: %.1f %.1f %.1f -> %.1f %.1f %.1f\n", argv[i], st.found, st.moved, st.bare, st.ms,
                        at(was, 0.1f), at(was, 0.5f), at(was, 0.9f), at(now, 0.1f), at(now, 0.5f), at(now, 0.9f));
        }
        return 0;
    }
    if (argc > 4 && std::string(argv[3]) == "--diagonal") return diagonal(esm, gd, argv[4]);
    if (argc > 3 && std::string(argv[3]) == "--decals") return decals(esm, gd, model), 0;
    std::map<std::string, std::map<std::string, int>> uses;
    for (const Record& w : esm.records()) {
        if (w.type != fourcc("WRLD")) continue;
        Worldspace ws;
        if (!ws.open(esm, w.formId)) continue;
        int x0, y0, x1, y1;
        ws.bounds(x0, y0, x1, y1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const auto* c = ws.cell(x, y);
                if (!c) continue;
                for (const Record* r : c->refs) {
                    if (!esm.subRecords(*r, subs, scratch)) continue;
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("NAME") && s.size >= 4) {
                            uint32_t b;
                            std::memcpy(&b, s.data, 4);
                            auto it = model.find(b);
                            if (it != model.end() && (litter(it->second) || it->second.rfind("TXST", 0) == 0)) ++uses[it->second][ws.editorId()];
                        }
                }
            }
    }
    std::vector<std::pair<int, std::string>> list;
    for (auto& [m, u] : uses) {
        int n = 0;
        std::string where;
        for (auto& [w, k] : u) n += k, where += " " + w + ":" + std::to_string(k);
        list.push_back({n, m + "  " + where.substr(0, 200)});
    }
    std::sort(list.rbegin(), list.rend());
    for (auto& [n, s] : list) std::printf("%5d %s\n", n, s.c_str());
    for (auto& [f, m] : model)
        if (m.rfind("GRAS", 0) == 0) std::printf("GRAS %08X %s %s\n", f, esm.editorId(*esm.byFormId(f)).c_str(), m.c_str());
    return 0;
}
