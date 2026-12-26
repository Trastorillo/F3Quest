// Figuras de origami (src/world/origami.h):
//   f3info origami <Data> sitios <celda...>     dónde cabe una sobre las mesas: base, sitio, hueco libre a los lados
//   f3info origami <Data> comprueba [celda]    las colocadas: que apoyan, que no tocan nada y que están en su celda
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/origami.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

struct Tri { float a[3], b[3], c[3]; int placement; };

// asleep: solo lo que empieza desactivado, que un guion puede poner
std::vector<Tri> triangles(const CellScene& sc, bool asleep = false) {
    std::vector<Tri> out;
    for (size_t i = 0; i < sc.placements.size(); ++i) {
        const Placement& p = sc.placements[i];
        if ((p.hidden || p.disabled) != asleep || p.actor || p.look != 0) continue;
        for (const NifShape& s : sc.models[size_t(p.model)].shapes) {
            if (s.unlit) continue;  // resplandores
            for (size_t k = 0; k + 2 < s.indices.size(); k += 3) {
                Tri t;
                t.placement = int(i);
                float* v[3] = {t.a, t.b, t.c};
                for (int j = 0; j < 3; ++j)
                    for (int r = 0; r < 3; ++r) {
                        const float* q = &s.positions[size_t(s.indices[k + size_t(j)]) * 3];
                        v[j][r] = p.m[r] * q[0] + p.m[4 + r] * q[1] + p.m[8 + r] * q[2] + p.m[12 + r];
                    }
                out.push_back(t);
            }
        }
    }
    return out;
}

// Lo más alto que hay en la vertical de (x, y) entre bottom y top; -1e9 si nada
float topAt(const std::vector<const Tri*>& tris, float x, float y, float bottom, float top, int skip, int* who) {
    float best = -1e9f;
    for (const Tri* t : tris) {
        if (t->placement == skip) continue;
        const float d = (t->b[1] - t->c[1]) * (t->a[0] - t->c[0]) + (t->c[0] - t->b[0]) * (t->a[1] - t->c[1]);
        if (std::fabs(d) < 1e-6f) continue;
        const float u = ((t->b[1] - t->c[1]) * (x - t->c[0]) + (t->c[0] - t->b[0]) * (y - t->c[1])) / d;
        const float v = ((t->c[1] - t->a[1]) * (x - t->c[0]) + (t->a[0] - t->c[0]) * (y - t->c[1])) / d;
        if (u < 0 || v < 0 || u + v > 1) continue;
        const float z = u * t->a[2] + v * t->b[2] + (1 - u - v) * t->c[2];
        if (z > best && z < top && z > bottom) best = z, *who = t->placement;
    }
    return best;
}

std::vector<const Tri*> nearby(const std::vector<Tri>& all, float x0, float y0, float x1, float y1) {
    std::vector<const Tri*> out;
    for (const Tri& t : all)
        if (std::max({t.a[0], t.b[0], t.c[0]}) >= x0 && std::min({t.a[0], t.b[0], t.c[0]}) <= x1 &&
            std::max({t.a[1], t.b[1], t.c[1]}) >= y0 && std::min({t.a[1], t.b[1], t.c[1]}) <= y1)
            out.push_back(&t);
    return out;
}

// Radio libre alrededor de un punto de una mesa: llano, de la mesa y sin nada encima hasta height
float freeRadius(const std::vector<const Tri*>& tris, float x, float y, float z, float height, int table) {
    float r = 0;
    for (float R = 2; R <= 24; R += 2) {
        for (int k = 0; k < 16; ++k) {
            const float a = float(k) * 0.3927f, px = x + R * std::cos(a), py = y + R * std::sin(a);
            int who = -1;
            const float h = topAt(tris, px, py, z - 60, z + height, -1, &who);
            if (who != table || std::fabs(h - z) > 0.7f) return r;
        }
        r = R;
    }
    return r;
}

bool isTable(const std::string& k) {
    for (const char* w : {"table", "desk", "counter", "dresser", "bench", "shelf", "cabinet", "nightstand", "workbench", "podium", "altar"})
        if (k.find(w) != std::string::npos) return true;
    return k.find("bar0") != std::string::npos || k.find("bartop") != std::string::npos;
}

// El lado más despejado, en grados (0: +Y, en el sentido del reloj): por ahí la mira quien pasa. Y a cuánto llega
int openSide(const CollisionWorld& cw, float x, float y, float z, float* far) {
    float d[24];
    for (int k = 0; k < 24; ++k) {
        const float a = float(k) * 0.2618f, dir[3] = {std::sin(a) * 0.98f, std::cos(a) * 0.98f, 0.2f}, o[3] = {x, y, z + 14};
        CollisionWorld::RayHit h;
        d[k] = cw.raycast(o, dir, 400, h) ? h.t : 400;
    }
    int best = 0;
    float most = -1;
    for (int k = 0; k < 24; ++k) {
        float sum = 0;
        for (int j = -2; j <= 2; ++j) sum += d[(k + j + 24) % 24];
        if (sum > most) most = sum, best = k;
    }
    *far = most / 5;
    return best * 15;
}

int spotsIn(const EsmFile& esm, const GameData& gd, const char* cell) {
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, cell, sc, &err)) return std::printf("%s: %s\n", cell, err.c_str()), 1;
    const std::vector<Tri> all = triangles(sc);
    std::printf("== %s: %zu colocadas\n", cell, sc.placements.size());
    for (size_t i = 0; i < sc.placements.size(); ++i) {
        const Placement& p = sc.placements[i];
        const std::string& key = sc.modelKeys[size_t(p.model)];
        if (p.hidden || p.disabled || p.actor || !isTable(key)) continue;
        const float R = p.radius;
        const auto near = nearby(all, p.center[0] - R - 26, p.center[1] - R - 26, p.center[0] + R + 26, p.center[1] + R + 26);
        float best = 0, at[3] = {};
        for (float x = p.center[0] - R; x <= p.center[0] + R; x += 4)
            for (float y = p.center[1] - R; y <= p.center[1] + R; y += 4) {
                int who = -1;
                const float z = topAt(near, x, y, p.m[14] + 20, p.m[14] + 75, -1, &who);
                if (who != int(i)) continue;
                const float r = freeRadius(near, x, y, z, 24, int(i));
                if (r > best) best = r, at[0] = x, at[1] = y, at[2] = z;
            }
        if (best >= 8)
            std::printf("  %-52s %08X  %.0f, %.0f, %.1f  alto %.0f cm, libre %.0f cm\n", key.c_str(), p.refId, double(at[0]), double(at[1]), double(at[2]),
                        double((at[2] - p.m[14]) / 0.7f), double(best / 0.7f));
    }
    return 0;
}

}  // namespace

int origamiCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string dir = argv[2], what = argv[3];
    std::printf("figuras cargadas: %zu\n", origamiCount());
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) return std::printf("%s\n", err.c_str()), 1;
    int bad = 0;
    if (what == "sitios") {
        for (int i = 4; i < argc; ++i) bad += spotsIn(esm, gd, argv[i]);
        return bad ? 1 : 0;
    }
    if (what != "comprueba") return 2;
    const std::string only = argc > 4 ? argv[4] : "";  // una celda
    std::map<std::string, int> cells;
    for (const OrigamiSpot& s : origamiSpots())
        if (only.empty() || only == s.cell) ++cells[s.cell];
    for (const auto& [cell, want] : cells) {
        CellScene sc;
        if (!buildCell(esm, gd, cell, sc, &err)) { std::printf("%s: %s\n", cell.c_str(), err.c_str()), ++bad; continue; }
        const std::vector<Tri> all = triangles(sc), off_ = triangles(sc, true);
        CollisionWorld cw;
        cw.build(sc);
        int seen = 0;
        for (size_t i = 0; i < sc.placements.size(); ++i) {
            const Placement& p = sc.placements[i];
            const std::string& key = sc.modelKeys[size_t(p.model)];
            if (key.rfind("origami\\", 0)) continue;
            ++seen;
            // Sus vértices: el de más abajo apoya, y donde hay figura no hay otra cosa
            const NifShape& s = sc.models[size_t(p.model)].shapes[0];
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            std::vector<std::array<float, 3>> pts;
            for (size_t k = 0; k + 2 < s.positions.size(); k += 3) {
                std::array<float, 3> q;
                for (int r = 0; r < 3; ++r) {
                    q[size_t(r)] = p.m[r] * s.positions[k] + p.m[4 + r] * s.positions[k + 1] + p.m[8 + r] * s.positions[k + 2] + p.m[12 + r];
                    lo[r] = std::min(lo[r], q[size_t(r)]), hi[r] = std::max(hi[r], q[size_t(r)]);
                }
                if (k % 21 == 0) pts.push_back(q);
            }
            const auto near = nearby(all, lo[0], lo[1], hi[0], hi[1]);
            int hits = 0, off = 0, low = 0, who = -1;
            float gap = 1e9f;
            std::string with;
            for (const auto& q : pts) {
                const float z = topAt(near, q[0], q[1], lo[2] - 30, hi[2] + 2, int(i), &who);
                if (z > lo[2] + 1) ++hits, with = sc.modelKeys[size_t(sc.placements[size_t(who)].model)];
                if (q[2] < lo[2] + 1.5f) {
                    ++low;
                    if (z < lo[2] - 1) ++off;
                    gap = std::min(gap, std::fabs(z - lo[2]));
                }
            }
            int later = 0;
            std::string laterWith;
            const auto nearOff = nearby(off_, lo[0], lo[1], hi[0], hi[1]);
            for (const auto& q : pts)
                if (topAt(nearOff, q[0], q[1], lo[2] + 1, hi[2] + 2, int(i), &who) > -1e8f) ++later, laterWith = sc.modelKeys[size_t(sc.placements[size_t(who)].model)];
            float far = 0;
            const int side = openSide(cw, p.m[12], p.m[13], p.m[14], &far);
            std::vector<uint8_t> dds;
            Image im;
            const bool tex = gd.read(sc.textures[size_t(sc.shapeTexture[size_t(p.model)][0])], dds) && decodeDds(dds.data(), dds.size(), im, 1024, &err);
            const float cm = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}) / 0.7f;
            const bool ok = !hits && off * 4 <= low && gap < 1 && tex && cm >= 14 && cm <= 43;  // girada, su caja crece hasta 1,41
            bad += !ok;
            std::printf("%s %-24s %-14s %.0f cm, luces %d, separada %.2f, en el aire %d/%d, tocan %d %s, textura %dx%d; despejado hacia %d (%.0f)%s%s\n", ok ? "BIEN" : "MAL ", cell.c_str(), key.c_str() + 8, double(cm),
                        p.lightCount, double(gap), off, low, hits, with.c_str(), im.width, im.height, side, double(far),
                        later ? "; OJO, desactivado: " : "", laterWith.c_str());
            // Con ella delante y mirándola, sale su nota
            const OrigamiSpot* spot = nullptr;
            for (const OrigamiSpot& o : origamiSpots())
                if (cell == o.cell && key.substr(8) == o.figure) spot = &o;
            const OrigamiNote* note = origamiNote(key.substr(8));
            int sides = 0, wrong = 0, behind = 0;
            for (int k = 0; k < 24; ++k) {
                const float a = float(k) * 0.2618f, mid = (lo[2] + hi[2]) * 0.5f;
                const float eye[3] = {p.m[12] + std::sin(a) * 70, p.m[13] + std::cos(a) * 70, p.m[14] + 50};
                float d[3] = {p.m[12] - eye[0], p.m[13] - eye[1], mid - eye[2]};
                const float n = std::hypot(d[0], d[1], d[2]);
                for (float& x : d) x /= n;
                bool direct = false;
                const OrigamiSpot* got = aimedOrigami(cell, eye, p.m[14] - 60, d, &direct, &cw);
                if (got == spot && direct) ++sides;
                else if (got) ++wrong;
                for (float& x : d) x = -x;
                if (aimedOrigami(cell, eye, p.m[14] - 60, d, &direct, &cw) == spot) ++behind;
            }
            const bool reads = spot && note && sides >= 3 && !wrong && !behind;
            bad += !reads;
            std::string text = note ? origamiNoteText(*note) : "";
            for (size_t at; (at = text.find('\n')) != std::string::npos;) text.replace(at, 1, " / ");
            std::printf("%s   nota desde %d de 24 lados, otra %d, de espaldas %d: %s: %s\n", reads ? "BIEN" : "MAL ", sides, wrong, behind, note ? note->title : "?", text.c_str());
        }
        if (seen != want) std::printf("MAL  %s: hay %d de %d\n", cell.c_str(), seen, want), ++bad;
    }
    std::printf("%d fallos\n", bad);
    return bad ? 1 : 0;
}
