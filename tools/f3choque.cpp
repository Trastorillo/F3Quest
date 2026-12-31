// f3info choque <Data> <prefijo de los sitios, o *> [texto del modelo] [--formas]
//     Lo que choca en el port (lo que se pinta) contra lo que chocaba en el original (Havok), modelo a modelo, de todos los que hay
//     puestos en esos sitios: suelo que falta (se cae a través) y pared de más (se tropieza uno). En unidades cuadradas por modelo, y
//     cuántos hay puestos. --formas: además, las formas de cada uno
// f3info choque <Data> <prefijo> --andando [--detalle] [--antes]   --antes: como en la 3.0.2
//     Por dónde andan los personajes en esas celdas (navmesh), de cada triángulo a los de al lado: dónde el jugador se queda parado o se
//     cae y en el original no, y por culpa de qué modelo
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/exterior_walk.h"
#include <functional>
#include "world/inventory.h"
#include "world/navmesh.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
float d3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
// Distancia al cuadrado de un punto a un triángulo
float triGap2(const float* p, const float* a, const float* b, const float* c) {
    float ab[3], ac[3], ap[3];
    for (int k = 0; k < 3; ++k) ab[k] = b[k] - a[k], ac[k] = c[k] - a[k], ap[k] = p[k] - a[k];
    const float aa = d3(ab, ab), bb = d3(ab, ac), cc = d3(ac, ac), d = d3(ap, ab), e = d3(ap, ac), den = aa * cc - bb * bb;
    float best = 1e30f;
    const auto at = [&](float u, float v) {
        float g = 0;
        for (int k = 0; k < 3; ++k) { const float q = ap[k] - ab[k] * u - ac[k] * v; g += q * q; }
        best = std::min(best, g);
    };
    if (den > 1e-6f) {
        const float u = (cc * d - bb * e) / den, v = (aa * e - bb * d) / den;
        if (u >= 0 && v >= 0 && u + v <= 1) return at(u, v), best;
    }
    at(aa > 0 ? std::clamp(d / aa, 0.0f, 1.0f) : 0, 0);
    at(0, cc > 0 ? std::clamp(e / cc, 0.0f, 1.0f) : 0);
    float bc[3], bp[3];
    for (int k = 0; k < 3; ++k) bc[k] = c[k] - b[k], bp[k] = p[k] - b[k];
    const float l = d3(bc, bc), w = l > 0 ? std::clamp(d3(bp, bc) / l, 0.0f, 1.0f) : 0;
    at(1 - w, w);
    return best;
}
CellScene alone(NifModel&& m) {
    CellScene s;
    Placement p{};
    p.model = 0;
    for (int i = 0; i < 4; ++i) p.m[i * 5] = 1;
    s.placements.push_back(p), s.models.push_back(std::move(m)), s.modelKeys.push_back("x");
    return s;
}
NifModel havokOf(const std::vector<float>& hk) {
    NifModel h;
    for (size_t k = 0; k < hk.size(); k += 9 * 20000) {
        NifShape s;
        s.positions.assign(hk.begin() + long(k), hk.begin() + long(std::min(hk.size(), k + 9 * 20000)));
        for (size_t v = 0; v < s.positions.size() / 3; ++v) s.indices.push_back(uint16_t(v));
        h.shapes.push_back(std::move(s));
    }
    return h;
}
// Anda de a hacia b. 0: llega; 1: parado; 2: se ha caído
int stroll(const CollisionWorld& cw, const float* a, const float* b, float* at, const ExteriorCell* land = nullptr) {
    ExteriorWalk walk;
    if (land) {
        walk.near.push_back({&cw, true}), walk.own = &cw;
        walk.terrain = [land](float x, float y, float& h) { return land->hasLand && (h = land->terrain.heightAt(x, y), true); };
    }
    float z, vz = 0;
    std::memcpy(at, a, 12);
    if (!(land ? walk.ground(at[0], at[1], at[2] + 50, at[2] - 60, z) : cw.groundHeight(at[0], at[1], at[2] + 50, at[2] - 60, z)) && !cw.hiddenFloor(at[0], at[1], at[2] + 50, at[2] - 60, z)) return 2;
    at[2] = z;
    const float low = std::min(a[2], b[2]) - 90;
    float best = 1e30f;
    for (int still = 0;;) {
        const float dx = b[0] - at[0], dy = b[1] - at[1], l = std::hypot(dx, dy);
        if (at[2] < low) return 2;
        if (l < 14) return 0;
        if (l < best - 0.5f) best = l, still = 0;
        else if (++still > 150) return 1;
        const float turn = still > 20 ? (still / 25 % 2 ? 1.0f : -1.0f) * (still > 90 ? 1.5f : 0.8f) : 0, c = std::cos(turn), s = std::sin(turn), step = std::min(3.0f, l);
        const float mx = (dx * c - dy * s) / l * step, my = (dx * s + dy * c) / l * step;
        if (land) walk.move(at, mx, my, vz, 1 / 72.0f);
        else cw.move(at, mx, my, vz, 1 / 72.0f);
    }
}

int walking(const EsmFile& esm, const GameData& gd, const std::string& place, bool verbose, bool before) {
    struct Job { const Record* cell; const Record* world; };
    std::vector<Job> jobs;
    NavWorld nav(esm);
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("CELL") || nav.ofCell(r.formId).empty()) continue;
        const uint32_t w = esm.worldOf(r);
        const Record* at = w ? esm.byFormId(w) : &r;
        if (at && esm.editorId(*at).rfind(place, 0) == 0) jobs.push_back({&r, w ? at : nullptr});
    }
    struct Bad { int stuck = 0, fall = 0; std::string where; };
    std::map<std::string, Bad> bad;
    std::map<std::string, int> shut;
    int trips = 0, both = 0, next = 0;
    std::mutex lock;
    const auto work = [&] {
        NavWorld mine(esm);
        LandTextures tex(esm, gd);
        std::map<uint32_t, std::shared_ptr<Worldspace>> worlds;
        for (;;) {
            Job j;
            { std::lock_guard<std::mutex> g(lock); if (size_t(next) >= jobs.size()) return; j = jobs[size_t(next++)]; }
            CellScene inside;
            ExteriorCell out;
            std::string err;
            if (j.world) {
                auto& ws = worlds[j.world->formId];
                if (!ws) { ws = std::make_shared<Worldspace>(); if (!ws->open(esm, j.world->formId, &err)) continue; }
                std::vector<SubRecord> subs; std::vector<uint8_t> scratch;
                int32_t xy[2] = {0, 0};
                if (!esm.subRecords(*j.cell, subs, scratch)) continue;
                for (const SubRecord& s : subs) if (s.type == fourcc("XCLC") && s.size >= 8) std::memcpy(xy, s.data, 8);
                if (!buildExteriorCell(esm, gd, *ws, tex, xy[0], xy[1], true, out, &err)) continue;
            } else if (!buildCell(esm, gd, esm.editorId(*j.cell), inside, &err)) continue;
            CellScene& sc = j.world ? out.scene : inside;
            if (before) for (NifModel& m : sc.models) m.soft = false, m.floor.clear(), m.walls.clear();
            CellScene hs;
            hs.placements = sc.placements, hs.modelKeys = sc.modelKeys, hs.models.resize(sc.models.size());
            for (size_t i = 0; i < sc.models.size(); ++i) {
                std::vector<uint8_t> bytes;
                std::vector<float> t;
                if (sc.modelKeys[i].rfind("meshes", 0) || !gd.read(sc.modelKeys[i], bytes)) { hs.models[i] = sc.models[i]; continue; }  // el terreno
                loadNifCollision(bytes.data(), bytes.size(), sc.models[i], t);
                hs.models[i] = havokOf(t);
            }
            CollisionWorld pw, hw;
            pw.build(sc), hw.build(hs);
            const ExteriorCell* land = j.world ? &out : nullptr;
            if (land && out.terrainPlacement >= 0) pw.setEnabled(out.terrainPlacement, false), hw.setEnabled(out.terrainPlacement, false);
            for (const Door& d : sc.doors) if (!d.teleport && d.placement >= 0) pw.setEnabled(d.placement, false), hw.setEnabled(d.placement, false);
            int n = 0, same = 0;
            std::map<std::string, Bad> found;
            for (const uint32_t id : mine.ofCell(j.cell->formId)) {
                const NavMesh* m = mine.mesh(id);
                if (!m) continue;
                for (int t = 0; t < int(m->tris.size()); ++t)
                    for (int k = 0; k < 3; ++k) {
                        const NavMesh::Tri& T = m->tris[size_t(t)];
                        if (T.external(k) || T.n[k] < 0 || size_t(T.n[k]) >= m->tris.size() || m->wet(t)) continue;
                        float a[3], b[3], p[3], h[3];
                        m->centroid(t, a), m->centroid(T.n[k], b);
                        if (b[2] - a[2] > 200) continue;
                        ++n;
                        const int r = stroll(pw, a, b, p, land);
                        if (!r) continue;
                        if (stroll(hw, a, b, h, land)) {
                            ++same;
                            // ¿Lo cierra una de nuestras barreras (barrierModel)?
                            for (size_t i = 0; i < sc.placements.size(); ++i) {
                                const Placement& q = sc.placements[i];
                                if (q.hidden || q.actor || q.model < 0 || sc.models[size_t(q.model)].walls.empty() || std::hypot(q.center[0] - p[0], q.center[1] - p[1], q.center[2] - p[2]) > q.radius + 60) continue;
                                pw.setEnabled(int(i), false);
                                float e[3];
                                if (!stroll(pw, a, b, e, land)) {
                                    std::lock_guard<std::mutex> g(lock);
                                    char ref[12];
                                    std::snprintf(ref, sizeof ref, "%08X", q.refId);
                                    ++shut[sc.modelKeys[size_t(q.model)] + " " + ref + " en " + (j.world ? esm.editorId(*j.world) : esm.editorId(*j.cell))];
                                }
                                pw.setEnabled(int(i), true);
                            }
                            continue;
                        }
                        // La culpa: lo que, quitado, deja pasar; o lo que en el original sostiene ahí
                        std::string why = "nada en concreto";
                        CollisionWorld& w = r == 1 ? pw : hw;
                        float best = 1e30f;
                        for (size_t i = 0; i < sc.placements.size(); ++i) {
                            const Placement& q = sc.placements[i];
                            const float d = std::hypot(q.center[0] - p[0], q.center[1] - p[1], q.center[2] - p[2]);
                            if (q.hidden || q.actor || d > q.radius + 60 || q.radius > best) continue;
                            w.setEnabled(int(i), false);
                            float e[3];
                            const int now = stroll(w, a, b, e, land);
                            w.setEnabled(int(i), true);
                            if ((r == 1) == (now == 0)) best = q.radius, why = sc.modelKeys[size_t(q.model)];
                        }
                        Bad& f = found[why];
                        ++(r == 1 ? f.stuck : f.fall);
                        char line[200];
                        std::snprintf(line, sizeof line, "%s%s %08X (%.0f %.0f %.0f) a (%.0f %.0f %.0f), en (%.0f %.0f %.0f)", r == 1 ? "" : "cae ", j.world ? esm.editorId(*j.world).c_str() : esm.editorId(*j.cell).c_str(), j.cell->formId,
                                      double(a[0]), double(a[1]), double(a[2]), double(b[0]), double(b[1]), double(b[2]), double(p[0]), double(p[1]), double(p[2]));
                        if (f.where.empty() || verbose) f.where += (f.where.empty() ? "" : "\n        ") + std::string(line);
                    }
            }
            std::lock_guard<std::mutex> g(lock);
            trips += n, both += same;
            for (auto& [k, f] : found) { Bad& x = bad[k]; x.stuck += f.stuck, x.fall += f.fall; if (x.where.empty() || verbose) x.where += (x.where.empty() ? "" : "\n        ") + f.where; }
        }
    };
    std::vector<std::thread> pool;
    for (int i = 0; i < 6; ++i) pool.emplace_back(work);
    for (std::thread& t : pool) t.join();
    for (const auto& [k, n] : shut) std::printf("  cierra %d pasos: %s\n", n, k.c_str());
    int stuck = 0, fall = 0;
    std::vector<std::pair<std::string, Bad>> list(bad.begin(), bad.end());
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.second.stuck + a.second.fall > b.second.stuck + b.second.fall; });
    for (const auto& [k, f] : list) {
        stuck += f.stuck, fall += f.fall;
        std::printf("  %4d parado %4d cae  %s\n        %s\n", f.stuck, f.fall, k.c_str(), f.where.c_str());
    }
    std::printf("%zu celdas, %d pasos: %d parado y %d se cae donde en el original se pasa; %d tampoco se pasa en el original\n", jobs.size(), trips, stuck, fall, both);
    return fall ? 1 : 0;  // parado: al aire libre se rodea; solo se cuenta
}
}  // namespace

int choqueCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::string place = argv[3], want;
    bool shapes = false, walks = false, verbose = false, before = false;
    for (int i = 4; i < argc; ++i) if (!std::strcmp(argv[i], "--formas")) shapes = true; else if (!std::strcmp(argv[i], "--antes")) before = true; else if (!std::strcmp(argv[i], "--andando")) walks = true; else if (!std::strcmp(argv[i], "--detalle")) verbose = true; else want = argv[i];
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    if (walks) return walking(esm, gd, place, verbose, before);
    std::map<uint32_t, std::string> modelOf;
    std::map<std::string, int> used;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR")) continue;
        const Record* cell = esm.cellOf(r);
        const uint32_t w = cell ? esm.worldOf(*cell) : 0;
        const Record* at = w ? esm.byFormId(w) : cell;
        if (!at || (place != "*" && esm.editorId(*at).rfind(place, 0))) continue;
        if (!esm.subRecords(r, subs, scratch)) continue;
        uint32_t base = 0;
        for (const SubRecord& s : subs) if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
        auto [it, fresh] = modelOf.try_emplace(base);
        if (fresh)
            if (const Record* b = esm.byFormId(base); b && (b->type == fourcc("STAT") || b->type == fourcc("MSTT") || b->type == fourcc("ACTI") || b->type == fourcc("SCOL") || b->type == fourcc("FURN")) &&
                                                      esm.subRecords(*b, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("MODL")) { it->second.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)); break; }
        if (!it->second.empty()) {
            std::string key = "meshes\\" + it->second;
            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (want.empty() || key.find(want) != std::string::npos) ++used[key];
        }
    }
    struct Row { std::string key; int n; float floor, hole, wall, extra, face, open; int tries, through; };
    std::vector<Row> rows, bare;
    int unread = 0;
    const bool footing = !before;
    const bool map = shapes && !want.empty();
    const std::vector<std::pair<std::string, int>> todo(used.begin(), used.end());
    size_t next = 0;
    std::mutex lock;
    double spent = 0, worst = 0;
    std::string slowest;
    const auto work = [&] { for (;;) {
        std::pair<std::string, int> job;
        { std::lock_guard<std::mutex> g(lock); if (next >= todo.size()) return; job = todo[next++]; }
        const auto& [key, n] = job;
        std::string err;
        std::vector<uint8_t> bytes;
        NifModel m;
        std::vector<float> hk;
        if (!gd.read(key, bytes) || !loadNif(bytes.data(), bytes.size(), m, &err, true)) { std::lock_guard<std::mutex> g(lock); ++unread; continue; }
        const auto t0 = std::chrono::steady_clock::now();
        loadNifCollision(bytes.data(), bytes.size(), m, hk);
        if (footing) nifFooting(bytes.data(), bytes.size(), m, barrierModel(key));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        { std::lock_guard<std::mutex> g(lock); spent += ms; if (ms > worst) worst = ms, slowest = key; }
        if (shapes) {
            std::printf("%s: %zu triángulos de Havok\n", key.c_str(), hk.size() / 9);
            for (const NifShape& s : m.shapes) {
                float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
                std::printf("    %5zu (%.0f %.0f %.0f)-(%.0f %.0f %.0f) %s%s%s%s alfa %.2f\n", s.indices.size() / 3, double(lo[0]), double(lo[1]), double(lo[2]), double(hi[0]), double(hi[1]), double(hi[2]), s.diffuse.c_str(), s.alphaBlend ? " mezcla" : "", s.alphaTest ? " recorte" : "", s.unlit ? " sin luz" : "", double(s.materialAlpha));
            }
        }
        CellScene hs = alone(havokOf(hk)), ps = alone(std::move(m));
        CollisionWorld hw, pw;
        hw.build(hs), pw.build(ps);
        Row row{key, n, 0, 0, 0, 0, 0, 0, 0, 0};
        // Suelo: donde se pisa en el original, ¿hay algo a esa altura?
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t i = 0; i < hk.size(); ++i) lo[i % 3] = std::min(lo[i % 3], hk[i]), hi[i % 3] = std::max(hi[i % 3], hk[i]);
        const float step = std::max({12.0f, (hi[0] - lo[0]) / 80, (hi[1] - lo[1]) / 80});
        if (!hk.empty())
            for (float x = lo[0] + step * 0.37f; x < hi[0]; x += step)
                for (float y = lo[1] + step * 0.37f; y < hi[1]; y += step) {
                    float z, top = hi[2] + 1;
                    for (int floors = 0; floors < 6 && hw.groundHeight(x, y, top, lo[2] - 1, z); ++floors, top = z - 40) {
                        row.floor += step * step;
                        float g;
                        if (!pw.groundHeight(x, y, z + 14, z - 20, g) && !pw.hiddenFloor(x, y, z + 14, z - 20, g) && !pw.supportHeight(x, y, z + 14, z - 20, g)) row.hole += step * step;
                    }
                }
        // Al revés: las paredes del original, ¿tienen algo del port por delante o por detrás?
        const size_t some = std::max<size_t>(1, hk.size() / 9 / 300);
        for (size_t i = 0; i + 9 <= hk.size(); i += 9 * some) {
            const float *a = &hk[i], *b = a + 3, *c = a + 6;
            const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            float q[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const float l = std::sqrt(d3(q, q));
            if (!(l > 0) || std::fabs(q[2]) > 0.7f * l) continue;
            for (float& x : q) x /= l;
            for (const auto& w : {std::pair{0.33f, 0.33f}, {0.6f, 0.2f}, {0.2f, 0.6f}, {0.15f, 0.15f}}) {
                float o[3];
                for (int k = 0; k < 3; ++k) o[k] = a[k] + u[k] * w.first + v[k] * w.second - q[k] * 30;
                CollisionWorld::RayHit hit;
                const float area = l * 0.125f * float(some);
                row.face += area;
                if (!pw.raycast(o, q, 60, hit, false, true)) row.open += area;
            }
        }
        // Andando sobre el suelo del original hacia cada lado: dónde frena él y el port deja pasar
        if (!hk.empty() && n > 0) {
            const float gx = std::max(48.0f, (hi[0] - lo[0]) / 12), gy = std::max(48.0f, (hi[1] - lo[1]) / 12);
            for (float x = lo[0] - 60 + gx / 2; x < hi[0] + 60; x += gx)
                for (float y = lo[1] - 60 + gy / 2; y < hi[1] + 60; y += gy) {
                    float z;
                    if (!hw.groundHeight(x, y, hi[2] + 1, lo[2] - 1, z)) z = std::max(lo[2], std::min(0.0f, hi[2] - 60));  // al lado, a la altura de su base
                    for (int k = 0; k < 8; ++k) {
                        const float dx = std::sin(float(k) * 0.78539816f) * 6, dy = std::cos(float(k) * 0.78539816f) * 6;
                        const auto go = [&](const CollisionWorld& w, float* p) {
                            p[0] = x, p[1] = y, p[2] = z;
                            w.pushOut(p);
                            const float s[2] = {p[0], p[1]};
                            for (int i = 0; i < 12; ++i) p[0] += dx, p[1] += dy, w.pushOut(p);
                            return ((p[0] - s[0]) * dx + (p[1] - s[1]) * dy) / 6;
                        };
                        float a[3], b[3];
                        const float far = go(hw, a);
                        if (far > 40) continue;  // el original deja andar por ahí
                        ++row.tries;
                        if (go(pw, b) > 66) ++row.through;
                    }
                }
        }
        // Paredes: lo que choca en el port, ¿lo tenía cerca el original?
        std::vector<CollisionTri> tris;
        float all[2][3] = {{0, 0, 0}, {0, 0, 0}};
        for (const NifShape& s : ps.models[0].shapes)
            for (size_t i = 0; i < s.positions.size(); ++i) all[0][i % 3] = std::min(all[0][i % 3], s.positions[i]), all[1][i % 3] = std::max(all[1][i % 3], s.positions[i]);
        pw.trianglesIn(all[0], all[1], tris);
        const size_t every = std::max<size_t>(1, tris.size() / 400);
        for (size_t i = 0; i < tris.size(); i += every) {
            const CollisionTri& t = tris[i];
            float e1[3], e2[3], mid[3];
            for (int k = 0; k < 3; ++k) e1[k] = t.b[k] - t.a[k], e2[k] = t.c[k] - t.a[k], mid[k] = (t.a[k] + t.b[k] + t.c[k]) / 3;
            const float c[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const float area = 0.5f * std::sqrt(d3(c, c)) * float(every);
            if (!(area > 0) || std::fabs(c[2]) > 0.7f * std::sqrt(d3(c, c))) continue;
            row.wall += area;
            float gap = 1e30f;
            for (size_t k = 0; k + 9 <= hk.size() && gap > 225; k += 9 * std::max<size_t>(1, hk.size() / 9 / 3000)) gap = std::min(gap, triGap2(mid, &hk[k], &hk[k + 3], &hk[k + 6]));
            if (gap > 225) row.extra += area;  // a más de 15 unidades
        }
        std::lock_guard<std::mutex> g(lock);
        if (hk.empty() && row.wall > 0) bare.push_back(row);
        if (map) {  // desde arriba: # suelo en los dos, - solo en el original, + solo en el port
            for (float y = hi[1]; y > lo[1]; y -= (hi[1] - lo[1]) / 24) {
                for (float x = lo[0] + 1; x < hi[0]; x += (hi[0] - lo[0]) / 64) {
                    float z, g;
                    const bool a = hw.groundHeight(x, y, hi[2] + 1, lo[2] - 1, z), b = pw.groundHeight(x, y, (a ? z : hi[2]) + 14, a ? z - 20 : lo[2] - 1, g);
                    std::putchar(a && b ? '#' : a ? '-' : b ? '+' : ' ');
                }
                std::putchar('\n');
            }
            std::printf("  de (%.0f %.0f %.0f) a (%.0f %.0f %.0f)\n", double(lo[0]), double(lo[1]), double(lo[2]), double(hi[0]), double(hi[1]), double(hi[2]));
        }
        rows.push_back(row);
    } };
    std::vector<std::thread> pool;
    for (int i = 0; i < (map ? 1 : 6); ++i) pool.emplace_back(work);
    for (std::thread& t : pool) t.join();
    std::printf("%zu modelos distintos, %d sin leer; la colisión original tarda %.0f ms en leerse, la que más %.1f (%s)\n", rows.size(), unread, spent, worst, slowest.c_str());
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.hole * float(a.n) > b.hole * float(b.n); });
    std::printf("suelo que falta:\n");
    for (size_t i = 0; i < rows.size() && i < 60 && rows[i].hole > 0; ++i)
        std::printf("  %4d puestos, %3.0f %% de %8.0f  %s\n", rows[i].n, 100 * double(rows[i].hole / rows[i].floor), double(rows[i].floor), rows[i].key.c_str());
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.extra * float(a.n) > b.extra * float(b.n); });
    std::vector<Row> gone = rows;
    std::sort(gone.begin(), gone.end(), [](const Row& a, const Row& b) { return a.open * float(a.n) > b.open * float(b.n); });
    std::printf("pared que falta:\n");
    for (size_t i = 0; i < gone.size() && i < 60 && gone[i].open > 0; ++i)
        std::printf("  %4d puestos, %3.0f %% de %8.0f  %s\n", gone[i].n, 100 * double(gone[i].open / gone[i].face), double(gone[i].face), gone[i].key.c_str());
    std::sort(gone.begin(), gone.end(), [](const Row& a, const Row& b) { return a.through * a.n > b.through * b.n; });
    std::printf("se atraviesa andando:\n");
    for (size_t i = 0; i < gone.size() && (shapes || i < 90) && gone[i].through > 0; ++i)
        std::printf("  %4d puestos, %4d de %4d  %s\n", gone[i].n, gone[i].through, gone[i].tries, gone[i].key.c_str());
    std::printf("pared de más:\n");
    for (size_t i = 0; i < rows.size() && i < 25 && rows[i].extra > 0; ++i)
        std::printf("  %4d puestos, %3.0f %% de %8.0f  %s\n", rows[i].n, 100 * double(rows[i].extra / rows[i].wall), double(rows[i].wall), rows[i].key.c_str());
    std::sort(bare.begin(), bare.end(), [](const Row& a, const Row& b) { return a.wall * float(a.n) > b.wall * float(b.n); });
    std::printf("sin colisión en el original y con pared en el port: %zu\n", bare.size());
    for (size_t i = 0; i < bare.size() && (shapes || i < 25); ++i) std::printf("  %4d puestos, %8.0f  %s\n", bare[i].n, double(bare[i].wall), bare[i].key.c_str());
    return 0;
}
