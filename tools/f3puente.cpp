// f3info puente <Data> [opciones]: ¿lo que un guion ha movido (el puente giratorio de Rivet City) sostiene donde se pinta?
//   Monta las celdas de alrededor de Rivet City y a cada activador con animaciones de PlayGroup le pone cada una como al
//   volver a la celda o cargar una partida: ya acabada. Mira si se pisa lo que se pinta y anda su tablero (la altura con más
//   suelo pintado, sin la torre ni los cables) de punta a punta y de vuelta por tres carriles, y por el centro las juntas de
//   sus dos extremos, desde lo que hay fijo delante y hasta allí, con el mismo andar que en las gafas.
//   --antes            como hasta la 2.1.5: la colisión se quedaba en la pose guardada
//   --reciente         en vez de acabada, la animación se ve entera (como al pulsar el interruptor)
//   --zona x0,y0,x1,y1 otro sitio, en unidades
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/door_anim.h"
#include "world/exterior.h"
#include "world/exterior_walk.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

int puenteCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2];
    bool before = false, recent = false;
    float box[4] = {71000, -78500, 81500, -68000};
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--antes") before = true;
        else if (a == "--reciente") recent = true;
        else if (a == "--zona" && i + 1 < argc) std::sscanf(argv[++i], "%f,%f,%f,%f", &box[0], &box[1], &box[2], &box[3]);
    }
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !openGameData(esm, dir, gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    Worldspace ws;
    if (!ws.open(esm, "Wasteland", &err)) return std::printf("%s\n", err.c_str()), 2;
    LandTextures tex(esm, gd);
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    for (int y = cellCoord(box[1]) - 1; y <= cellCoord(box[3]) + 1; ++y)
        for (int x = cellCoord(box[0]) - 1; x <= cellCoord(box[2]) + 1; ++x) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, *c, &err)) continue;
            c->collision.build(c->scene);
            if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
            cells[{x, y}] = std::move(c);
        }
    ExteriorWalk walk;
    walk.terrain = [&](float x, float y, float& h) {
        const auto it = cells.find({cellCoord(x), cellCoord(y)});
        if (it == cells.end() || !it->second->hasLand) return false;
        h = it->second->terrain.heightAt(x, y);
        return true;
    };
    const auto around = [&](const float p[3]) {
        walk.near.clear();
        const int cx = cellCoord(p[0]), cy = cellCoord(p[1]);
        for (int oy = -1; oy <= 1; ++oy)
            for (int ox = -1; ox <= 1; ++ox)
                if (const auto it = cells.find({cx + ox, cy + oy}); it != cells.end()) walk.near.push_back({&it->second->collision, true});
        const auto own = cells.find({cx, cy});
        walk.own = own == cells.end() ? nullptr : &own->second->collision;
    };
    using P = std::array<float, 3>;
    int tried = 0, bad = 0;
    for (auto& [key, c] : cells) {
        const CellScene& sc = c->scene;
        for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
            const Placement& p = sc.placements[pi];
            if (p.actor || p.hidden || p.model < 0 || size_t(p.model) >= sc.modelAnims.size() || !sc.modelAnims[size_t(p.model)]) continue;
            for (int group : {3, 4, 5, 6}) {
                const NifSequence* q = sc.modelAnims[size_t(p.model)]->findAny(DoorAnimator::groupName(group));
                if (!q || q->anim.tracks.empty() || q->anim.cycle != 2) continue;
                // Cada una, desde la pose guardada
                const NifModel& m = sc.models[size_t(p.model)];
                c->collision.poseShapes(sc, int(pi), std::vector<NifXform>(m.shapes.size()));
                DoorAnimator doors;
                const float len = doors.playGroup(sc, int(pi), group, recent ? 0.0f : 1e6f, before ? nullptr : &c->collision);
                for (float t = 0; t < (recent ? len + 1 : 0.2f); t += 1 / 36.0f) doors.update(sc, 1 / 36.0f, &c->collision);
                const std::vector<NifXform>* d = doors.shapeDeltas(int(pi));
                if (!d) continue;
                // El suelo que se pinta: el centro de cada triángulo que mira arriba, y cuánto se ha movido
                std::vector<P> deck;
                std::vector<float> areas;
                float moved = 0;
                for (size_t si = 0; si < m.shapes.size() && si < d->size(); ++si) {
                    const NifShape& s = m.shapes[si];
                    if (s.unlit || (s.alphaBlend && !s.alphaTest)) continue;
                    const auto put = [&](const float* v) {
                        P o;
                        for (int r = 0; r < 3; ++r) o[size_t(r)] = p.m[r] * v[0] + p.m[4 + r] * v[1] + p.m[8 + r] * v[2] + p.m[12 + r];
                        return o;
                    };
                    for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                        P v[3];
                        for (size_t k = 0; k < 3; ++k) {
                            const float* rest = &s.positions[size_t(s.indices[t + k]) * 3];
                            float now[3];
                            (*d)[si].apply(rest, now);
                            v[k] = put(now);
                            const P r = put(rest);
                            moved = std::max(moved, std::hypot(v[k][0] - r[0], v[k][1] - r[1], v[k][2] - r[2]));
                        }
                        const float ax = v[1][0] - v[0][0], ay = v[1][1] - v[0][1], az = v[1][2] - v[0][2];
                        const float bx = v[2][0] - v[0][0], by = v[2][1] - v[0][1], bz = v[2][2] - v[0][2];
                        const float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
                        if (nz < 400 || nz < 0.9f * std::hypot(nx, ny, nz)) continue;
                        deck.push_back({(v[0][0] + v[1][0] + v[2][0]) / 3, (v[0][1] + v[1][1] + v[2][1]) / 3, (v[0][2] + v[1][2] + v[2][2]) / 3});
                        areas.push_back(nz / 2);
                    }
                }
                if (moved < 32 || deck.empty()) continue;
                ++tried;
                size_t held = 0;
                for (const P& s : deck) {
                    float z;
                    held += c->collision.groundHeight(s[0], s[1], s[2] + 2, s[2] - 2, z);
                }
                // El tablero: la franja de altura con más superficie pintada y, de sus dos vecinas, la que más tenga
                constexpr float kBand = 64;
                std::map<int, float> bands;
                for (size_t i = 0; i < deck.size(); ++i) bands[int(std::floor(deck[i][2] / kBand))] += areas[i];
                const auto areaOf = [&](int k) { const auto it = bands.find(k); return it == bands.end() ? 0.0f : it->second; };
                const int most = std::max_element(bands.begin(), bands.end(), [](const auto& u, const auto& w) { return u.second < w.second; })->first;
                const int beside = areaOf(most + 1) > areaOf(most - 1) ? most + 1 : most - 1;
                std::vector<P> board;
                for (const P& v : deck)
                    if (const int k = int(std::floor(v[2] / kBand)); k == most || k == beside) board.push_back(v);
                // De punta a punta: los dos puntos más separados, y por tres carriles
                P a = board[0], b = board[0];
                const auto far = [&](const P& o) {
                    return *std::max_element(board.begin(), board.end(), [&](const P& u, const P& w) { return std::hypot(u[0] - o[0], u[1] - o[1]) < std::hypot(w[0] - o[0], w[1] - o[1]); });
                };
                a = far(board[0]), b = far(a);
                const float span = std::hypot(b[0] - a[0], b[1] - a[1]);
                std::printf("%08X %s, %s: se mueve %.0f; se pisa %zu de %zu puntos; tablero, %zu a %d..%d de alto; de (%.0f %.0f %.0f) a (%.0f %.0f %.0f), %.0f de largo", p.refId,
                            sc.modelKeys[size_t(p.model)].c_str(), DoorAnimator::groupName(group), moved, held, deck.size(), board.size(),
                            int(std::min(most, beside) * kBand), int((std::max(most, beside) + 1) * kBand), a[0], a[1], a[2], b[0], b[1], b[2], span);
                bool fell = false;
                if (span > 600) {
                    const float ux = (b[0] - a[0]) / span, uy = (b[1] - a[1]) / span;
                    // Un punto del extremo e, a esa parte de su ancho
                    const auto across = [&](const P& e, float part) {
                        float lo = 1e30f, hi = -1e30f;
                        for (const P& v : board) {
                            if (std::fabs((v[0] - e[0]) * ux + (v[1] - e[1]) * uy) > 250) continue;
                            const float side = -(v[0] - e[0]) * uy + (v[1] - e[1]) * ux;
                            lo = std::min(lo, side), hi = std::max(hi, side);
                        }
                        const float side = lo + (hi - lo) * part;
                        return P{e[0] - uy * side, e[1] + ux * side, 0};
                    };
                    for (float part : {0.25f, 0.5f, 0.75f}) {
                        const P end[2] = {across(a, part), across(b, part)};
                        for (int way = 0; way < 2; ++way) {
                            const P &s = end[way], &e = end[1 - way];
                            const float l = std::hypot(e[0] - s[0], e[1] - s[1]), x = (e[0] - s[0]) / l, y = (e[1] - s[1]) / l;
                            // 100 unidades dentro; la altura, la del tablero más cercano
                            float at[3] = {s[0] + x * 100, s[1] + y * 100, 0}, velZ = 0;
                            const auto drawn = [&](const float* q2) {
                                return (*std::min_element(board.begin(), board.end(), [&](const P& u, const P& w) { return std::hypot(u[0] - q2[0], u[1] - q2[1]) < std::hypot(w[0] - q2[0], w[1] - q2[1]); }))[2];
                            };
                            at[2] = drawn(at) + 20;
                            float done = 0;
                            bool down = false;
                            for (int n = 0; n < 36 * 120 && !down; ++n) {
                                around(at);
                                walk.move(at, x * 140 / 36, y * 140 / 36, velZ, 1 / 36.0f);
                                done = (at[0] - s[0]) * x + (at[1] - s[1]) * y;
                                if (done > l - 100) break;
                                down = at[2] < drawn(at) - 90;
                            }
                            const bool whole = !down && done > l - 100;
                            fell = fell || !whole;
                            std::printf("; %s a %.2f del ancho: %s a los %.0f", way ? "vuelta" : "ida", part, whole ? "llega" : down ? "SE CAE" : "SE PARA", done);
                        }
                    }
                    // Las juntas: por el centro, de 400 antes de cada extremo a 400 después y al revés
                    const P mid[2] = {across(a, 0.5f), across(b, 0.5f)};
                    const float ml = std::hypot(mid[1][0] - mid[0][0], mid[1][1] - mid[0][1]), mx = (mid[1][0] - mid[0][0]) / ml, my = (mid[1][1] - mid[0][1]) / ml;
                    int joints = 0, crossed = 0;
                    std::string failed;
                    for (int j = 0; j < 2; ++j) {
                        const float deckZ = (j ? b : a)[2];
                        for (int way = 0; way < 2; ++way)
                            for (float speed : {140.0f, 300.0f})
                                for (float fps : {36.0f, 72.0f, 90.0f}) {
                                    const float x = way ? -mx : mx, y = way ? -my : my;
                                    float at[3] = {mid[j][0] - x * 400, mid[j][1] - y * 400, 0}, velZ = 0, done = 0;
                                    ++joints;
                                    around(at);
                                    const char* what = "SIN SUELO";
                                    if (walk.ground(at[0], at[1], deckZ + 90, deckZ - 90, at[2])) {
                                        what = "SE PARA";
                                        for (int n = 0; n < int(fps * 800 / speed * 2) && done < 800; ++n) {
                                            around(at);
                                            walk.move(at, x * speed / fps, y * speed / fps, velZ, 1 / fps);
                                            done = (at[0] - mid[j][0]) * x + (at[1] - mid[j][1]) * y + 400;
                                            if (at[2] < deckZ - 90) {
                                                what = "SE CAE";
                                                break;
                                            }
                                        }
                                        if (done >= 800 && at[2] >= deckZ - 90) {
                                            ++crossed;
                                            continue;
                                        }
                                    }
                                    char line[160];
                                    std::snprintf(line, sizeof line, "\n    junta de (%.0f %.0f), %s a %.0f u/s y %.0f fps: %s a los %.0f de 800", mid[j][0], mid[j][1], way ? "vuelta" : "ida", speed, fps, what, done);
                                    failed += line;
                                }
                    }
                    fell = fell || crossed != joints;
                    std::printf("; juntas: pasa %d de %d%s", crossed, joints, failed.c_str());
                }
                const bool wrong = held != deck.size() || fell;
                bad += wrong;
                std::printf("%s\n", wrong ? "  MAL" : "");
            }
            c->collision.poseShapes(sc, int(pi), std::vector<NifXform>(sc.models[size_t(p.model)].shapes.size()));
        }
    }
    std::printf("RESULTADO (%s%s): %d animaciones, %d mal%s\n", before ? "antes" : "ahora", recent ? ", recién movido" : ", al volver", tried, bad, tried && !bad ? "" : "  MAL");
    return tried && !bad ? 0 : 1;
}
