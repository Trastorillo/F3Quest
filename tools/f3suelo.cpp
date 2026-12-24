// f3info suelo <carpeta Data> <celda> [celda...]: el suelo de las puertas que se abren en el sitio. Compara "antes" (abierta,
// se le quitaba toda la colisión) con "ahora" (DoorAnimator::setOpen: deja pasar, pero sostiene donde se pinta):
//   - cruza cada puerta abierta por la malla de navegación, por los dos lados, agachado, andando y corriendo, a 72 y a 10 fps, y en
//     diagonal (recto de una esquina del hueco a la otra, solo se cuenta);
//   - se queda de pie alrededor mientras se abre y se cierra: ni caer, ni acabar al otro lado de una pared, ni encajado;
//   - aparece de pie en el hueco con la puerta ya abierta (cargar una partida guardada ahí);
//   - busca puntos de la malla de navegación sin suelo debajo.
// Devuelve 1 si con lo de ahora se cae, si una puerta no se cruza de ninguna manera o si se pierde algún cruce de antes.
// Con --antes juzga la manera de antes (tiene que salir MAL en Vault101a). --cruces: solo cruzarlas, más rápido.
// f3info suelo <carpeta Data> --modelos: todos los modelos con animación de abrir, sobre un suelo liso.
// f3info suelo <carpeta Data> --foto <celda> <x,y,z,rumbo,inclinación> <x,y,z,radio> <salida.png> [--antes] [--marcas]:
//   la celda con las puertas abiertas; con --marcas, en rojo donde no hay suelo alrededor de ese punto.
// f3info suelo <carpeta Data> --formas <celda> [x0 y0 x1 y1 z paso [y]]: formas de las puertas, mapa y perfil del suelo.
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
#include "world/cell.h"
#include "world/collision.h"
#include "world/door_anim.h"
#include "world/navmesh.h"
#include "world/player_move.h"
#include "world/player_stats.h"
#include "preview.h"

using namespace f3;

namespace {

// Cada modelo de puerta con animación, solo sobre un suelo liso: por cuántas rectas se cruza, cerrada, abierta
// quitando toda su colisión, y abierta como en el juego (setOpened)
int modelos(const EsmFile& esm, const GameData& gd) {
    std::map<std::string, uint32_t> bases;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if ((r.type != fourcc("DOOR") && r.type != fourcc("ACTI")) || !esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL") && s.size > 1) bases.emplace(BsaArchive::normalize(std::string(reinterpret_cast<const char*>(s.data), s.size - 1)), r.formId);
    }
    int n = 0, worse = 0, still = 0;
    for (const auto& [path, base] : bases) {
        CellScene sc;
        RefPlace rp;
        rp.ref = 0xFF000001, rp.base = base;
        addPlaced(esm, gd, {rp}, sc);
        if (sc.placements.empty()) continue;
        DoorAnimator an;
        if (!an.start(sc, 0, true)) continue;
        an.update(sc, 1000);
        const std::vector<NifXform> del = *an.shapeDeltas(0);
        const NifModel& m = sc.models[size_t(sc.placements[0].model)];
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, mv = 0, base0 = 1e9f;
        int solid = 0;
        for (size_t i = 0; i < m.shapes.size(); ++i) {
            const NifShape& s = m.shapes[i];
            if (s.unlit || (s.alphaBlend && !s.alphaTest)) continue;
            ++solid;
            float most = 0;
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
                float q[3];
                del[i].apply(&s.positions[v], q);
                most = std::max(most, std::hypot(q[0] - s.positions[v], q[1] - s.positions[v + 1], q[2] - s.positions[v + 2]));
                base0 = std::min(base0, s.positions[v + 2]);
            }
            mv = std::max(mv, most);
            if (most < 5) continue;
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3)
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], s.positions[v + size_t(k)]), hi[k] = std::max(hi[k], s.positions[v + size_t(k)]);
        }
        ++n;
        if (mv < 5) { ++still; std::printf("NO SE MUEVE (%d formas sólidas): %s\n", solid, path.c_str()); continue; }
        // El suelo
        NifModel floor;
        NifShape q;
        const float z = lo[2] > 40 ? base0 : lo[2] - 0.5f;
        q.positions = {-3000, -3000, z, 3000, -3000, z, 3000, 3000, z, -3000, 3000, z};
        q.indices = {0, 1, 2, 0, 2, 3};
        floor.shapes.push_back(q);
        sc.models.push_back(floor);
        Placement fp{};
        fp.model = int(sc.models.size()) - 1;
        fp.m[0] = fp.m[5] = fp.m[10] = fp.m[15] = 1;
        sc.placements.push_back(fp);
        const int thin = hi[0] - lo[0] < hi[1] - lo[1] ? 0 : 1, wide = 1 - thin;
        const float half = (hi[thin] - lo[thin]) / 2;
        int pass[3] = {0, 0, 0}, total = 0;
        for (int mode = 0; mode < 3; ++mode) {
            CollisionWorld cw;
            cw.build(sc);
            if (mode == 1) cw.setEnabled(0, false);
            if (mode == 2) cw.poseShapes(sc, 0, del), cw.setOpened(0);
            total = 0;
            for (int dir : {-1, 1})
                for (float off = -30; off <= 30; off += 6) {
                    float p[3], vz = 0;
                    p[thin] = (lo[thin] + hi[thin]) / 2 - float(dir) * (half + 130);
                    p[wide] = (lo[wide] + hi[wide]) / 2 + off;
                    p[2] = z;
                    const float d[2] = {thin ? 0.0f : float(dir), thin ? float(dir) : 0.0f}, a0 = p[thin];
                    for (int i = 0; i < 72 * 3; ++i) cw.move(p, d[0] * 154 / 72, d[1] * 154 / 72, vz, 1.0f / 72);
                    ++total;
                    pass[mode] += (p[thin] - a0) * float(dir) > half * 2 + 200;
                }
        }
        const bool bad = pass[2] < pass[1];
        worse += bad;
        std::printf("%s %-70s cerrada %2d, quitada %2d, puesta %2d de %d  (%.0f x %.0f x %.0f)\n", bad ? "PEOR " : "igual", path.c_str(), pass[0], pass[1], pass[2], total,
                    hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]);
    }
    std::printf("%d modelos con animación: %d peor, %d que no se mueven\n", n, worse, still);
    return 0;
}

struct Totals {
    int doors = 0, tries = 0, lost = 0, stands = 0, loads = 0, points = 0;
    bool quick = false;
    int shut[2] = {};  // puertas que no se cruzan de ninguna manera
    int ok[2] = {}, fell[2] = {}, standFell[2] = {}, through[2] = {}, stuck[2] = {}, loadFell[2] = {}, holes[2] = {};
    float pushed[2] = {};
};

// La celda con una de las dos maneras de abrir (0: antes; 1: ahora)
struct World {
    CellScene& sc;
    CollisionWorld cw;
    DoorAnimator an;
    int mode;
    World(CellScene& s, int m) : sc(s), mode(m) { cw.build(s); }
    void open(int pl, bool on, bool instant) {
        if (mode) { an.setOpen(sc, cw, pl, on, instant); return; }
        if (an.start(sc, pl, on)) {
            if (!on) cw.setEnabled(pl, true);
            else if (instant) an.update(sc, 1000), cw.setEnabled(pl, false);
        } else cw.setEnabled(pl, !on);
    }
    void step(int pl, float dt) {
        const bool was = an.moving(pl);
        an.update(sc, dt, mode ? &cw : nullptr);
        if (!mode && was && !an.moving(pl) && an.shapeDeltas(pl)) cw.setEnabled(pl, false);
    }
};

// Anda por el camino. 0: llega, 1: se cae, 2: no llega
int follow(const World& w, const std::vector<NavPoint>& path, float speed, float fps, float at[3]) {
    float p[3], g, vz = 0, last = 0;
    for (int k = 0; k < 3; ++k) p[k] = path[0][size_t(k)];
    if (w.cw.groundHeight(p[0], p[1], p[2] + 60, p[2] - 100, g)) p[2] = g;
    float length = 0;
    for (size_t i = 1; i < path.size(); ++i) length += std::hypot(path[i][0] - path[i - 1][0], path[i][1] - path[i - 1][1]);
    size_t to = 1;
    const int frames = int((length / speed * 2 + 2) * fps);
    for (int i = 0; i < frames && to < path.size(); ++i) {
        const float dx = path[to][0] - p[0], dy = path[to][1] - p[1], l = std::hypot(dx, dy);
        if (l < std::max(8.0f, speed / fps * 0.6f)) { ++to; continue; }
        const float s = std::min(l, speed / fps);
        if (w.cw.move(p, dx / l * s, dy / l * s, vz, 1 / fps)) last = p[2], std::memcpy(at, p, 12);
        else if (p[2] < last - 400 && i > 10) return 1;
    }
    return to < path.size() ? 2 : 0;
}

bool cell(const EsmFile& esm, const GameData& gd, NavWorld& nav, const char* id, float walk, float run, Totals& all) {
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, id, sc, &err)) { std::fprintf(stderr, "%s: %s\n", id, err.c_str()); return false; }
    const Record* rec = esm.byEditorId(id);
    const std::vector<uint32_t> cells{rec ? rec->formId : 0};
    World now[2] = {{sc, 0}, {sc, 1}};
    std::vector<const Door*> doors;
    for (const Door& d : sc.doors)
        if (!d.teleport && !d.inaccessible && d.placement >= 0) doors.push_back(&d);
    for (World& w : now)
        for (const Door* d : doors) w.open(d->placement, true, true);
    std::printf("%s: %zu puertas que se abren en el sitio\n", id, doors.size());
    // Malla de navegación sin suelo debajo
    for (uint32_t mid : nav.ofCell(cells[0])) {
        const NavMesh* m = nav.mesh(mid);
        if (!m) continue;
        for (size_t t = 0; t < m->tris.size(); ++t) {
            float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
            for (int v : m->tris[t].v)
                for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], m->vert(v)[k]), hi[k] = std::max(hi[k], m->vert(v)[k]);
            for (float x = std::ceil(lo[0] / 12) * 12; x <= hi[0]; x += 12)
                for (float y = std::ceil(lo[1] / 12) * 12; y <= hi[1]; y += 12) {
                    float z, g;
                    if (!m->heightAt(int(t), x, y, z)) continue;
                    ++all.points;
                    for (int k = 0; k < 2; ++k)
                        all.holes[k] += !now[k].cw.groundHeight(x, y, z + 60, z - 150, g);
                }
        }
    }
    for (const Door* d : doors) {
        const Placement& p = sc.placements[size_t(d->placement)];
        const NifModel& m = sc.models[size_t(p.model)];
        // Su caja cerrada, en su espacio: el eje fino es por donde se cruza
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (const NifShape& s : m.shapes) {
            if (s.unlit || (s.alphaBlend && !s.alphaTest)) continue;
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3)
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], s.positions[v + size_t(k)]), hi[k] = std::max(hi[k], s.positions[v + size_t(k)]);
        }
        if (!(hi[0] > lo[0]) || hi[2] - lo[2] < 60) continue;  // interruptores y tapas
        const int thin = hi[0] - lo[0] < hi[1] - lo[1] ? 0 : 1;
        auto world = [&](float along, float side, float out[3]) {
            float q[3] = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, 0};
            q[thin] += along, q[1 - thin] += side;
            for (int r = 0; r < 3; ++r) out[r] = p.m[r] * q[0] + p.m[4 + r] * q[1] + p.m[8 + r] * q[2] + p.m[12 + r];
        };
        const char* name = sc.modelKeys[size_t(p.model)].c_str();
        if (const char* n = std::strrchr(name, '\\')) name = n + 1;
        // Cruzarla
        int good[2] = {}, down[2] = {}, tries = 0;
        float where[3] = {};
        for (float side : {-20.0f, 0.0f, 20.0f}) {
            float a[3], b[3];
            world(-110 - (hi[thin] - lo[thin]) / 2, side, a), world(110 + (hi[thin] - lo[thin]) / 2, side, b);
            const auto sa = nav.locate(cells, a, 90), sb = nav.locate(cells, b, 90);
            if (!sa || !sb) continue;
            for (int back = 0; back < 2; ++back) {
                std::vector<NavPoint> path;
                bool complete = false;
                if (!nav.path(back ? sb : sa, back ? sa : sb, path, complete) || !complete) continue;
                path.insert(path.begin(), back ? sb.p : sa.p);
                float length = 0;
                for (size_t i = 1; i < path.size(); ++i) length += std::hypot(path[i][0] - path[i - 1][0], path[i][1] - path[i - 1][1]);
                if (length > 700) continue;  // da un rodeo: no pasa por ella
                for (float speed : {walk * 0.57f, walk, run})
                    for (float fps : {72.0f, 10.0f}) {
                        ++tries;
                        int r[2];
                        float at[2][3] = {};
                        for (int k = 0; k < 2; ++k) r[k] = follow(now[k], path, speed, fps, at[k]), good[k] += r[k] == 0, down[k] += r[k] == 1;
                        all.lost += r[0] == 0 && r[1] != 0;
                        if (r[1]) std::memcpy(where, at[1], 12);
                        else if (r[0]) std::memcpy(where, at[0], 12);
                    }
            }
        }
        int slant = 0, slantDown = 0, slants = 0;
        if (tries)
            for (float side : {-24.0f, 24.0f})
                for (int back = 0; back < 2; ++back) {
                    float a[3], b[3], at[3];
                    world(-60, side, a), world(60, -side, b);
                    const auto sa = nav.locate(cells, a, 90), sb = nav.locate(cells, b, 90);
                    if (!sa || !sb) continue;
                    std::vector<NavPoint> path{sa.p, sb.p};
                    if (back) std::swap(path[0], path[1]);
                    for (float speed : {walk * 0.57f, walk, run})
                        for (float fps : {72.0f, 10.0f}) {
                            const int r = follow(now[1], path, speed, fps, at);
                            ++slants, slant += r == 0, slantDown += r == 1;
                        }
                }
        // De pie en el hueco con ella ya abierta (al cargar): antes se abría entonces, desde cerrada
        int load[2] = {}, tried = 0;
        float in[3], g;
        world(0, 0, in);
        if (!all.quick && now[1].cw.groundHeight(in[0], in[1], in[2] + 60, in[2] - 60, g) && tries) {
            ++tried;
            for (int k = 0; k < 2; ++k) {
                if (!k) now[k].open(d->placement, false, false), now[k].step(d->placement, 1000), now[k].open(d->placement, true, false);
                float q[3] = {in[0], in[1], g}, vz = 0;
                for (int i = 0; i < 72 * 6; ++i) {
                    now[k].step(d->placement, 1 / 72.0f);
                    now[k].cw.move(q, 0, 0, vz, 1 / 72.0f);
                }
                load[k] = vz != 0;
            }
        }
        // De pie alrededor mientras se cierra y se abre
        int stands = 0, sf[2] = {}, th[2] = {}, st[2] = {};
        float far[2] = {};
        for (float along = all.quick ? 1000.0f : -120.0f; along <= 120; along += 24)
            for (float side = -72; side <= 72; side += 24) {
                float s[3];
                world(along, side, s);
                // Sitio de verdad con la puerta abierta en los dos casos
                if (!now[1].cw.groundHeight(s[0], s[1], s[2] + 60, s[2] - 60, g)) continue;
                s[2] = g;
                bool clear = true;
                for (World& w : now) {
                    float q[3] = {s[0], s[1], s[2]};
                    w.cw.pushOut(q);
                    clear = clear && std::hypot(q[0] - s[0], q[1] - s[1]) < 1 && w.cw.roomToWalk(s);
                }
                if (!clear) continue;
                ++stands;
                for (int k = 0; k < 2; ++k) {
                    World& w = now[k];
                    float q[3] = {s[0], s[1], s[2]}, vz = 0;
                    for (bool on : {false, true}) {
                        w.open(d->placement, on, false);
                        for (int i = 0; i < 72 * 12 && (w.an.moving(d->placement) || i < 40); ++i) {
                            w.step(d->placement, 1 / 72.0f);
                            w.cw.move(q, 0, 0, vz, 1 / 72.0f);
                        }
                    }
                    for (int i = 0; i < 72; ++i) w.cw.move(q, 0, 0, vz, 1 / 72.0f);
                    const float dx = q[0] - s[0], dy = q[1] - s[1], l = std::hypot(dx, dy);
                    if (vz != 0) { ++sf[k]; continue; }  // sigue cayendo: no hay fondo
                    far[k] = std::max(far[k], l);
                    if (l > 1) {
                        const float o[3] = {s[0], s[1], s[2] + 74}, dir[3] = {dx / l, dy / l, 0};
                        CollisionWorld::RayHit hit;
                        th[k] += now[0].cw.raycast(o, dir, l, hit);
                    }
                    st[k] += !w.cw.roomToWalk(q);
                }
            }
        std::printf("  %08X %-34s cruces %d: buenos %d -> %d, caídas %d -> %d | de pie %d: caen %d -> %d, atraviesan %d -> %d, encajados %d -> %d, movido %.0f -> %.0f | cargar %d -> %d",
                    d->refId, name, tries, good[0], good[1], down[0], down[1], stands, sf[0], sf[1], th[0], th[1], st[0], st[1], far[0], far[1], load[0], load[1]);
        if (slants) std::printf(" | diagonal %d/%d, caen %d", slant, slants, slantDown);
        if (where[0] || where[1]) std::printf("  en (%.0f %.0f %.0f)", where[0], where[1], where[2]);
        std::printf("\n");
        ++all.doors, all.tries += tries, all.stands += stands, all.loads += tried;
        for (int k = 0; k < 2; ++k)
            all.shut[k] += tries && !good[k], all.ok[k] += good[k], all.fell[k] += down[k], all.standFell[k] += sf[k], all.through[k] += th[k], all.stuck[k] += st[k],
                all.loadFell[k] += load[k], all.pushed[k] = std::max(all.pushed[k], far[k]);
    }
    return true;
}

}  // namespace

namespace {

// La celda con sus puertas abiertas donde quedan, y en rojo el suelo que falta a la altura z alrededor de un punto
int photo(const EsmFile& esm, const GameData& gd, const char* id, const char* camera, const char* spot, bool before, bool marks, const char* out) {
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, id, sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    World w(sc, before ? 0 : 1);
    std::vector<int> open;
    for (const Door& d : sc.doors)
        if (!d.teleport && !d.inaccessible && d.placement >= 0) w.open(d.placement, true, true), open.push_back(d.placement);
    float v[5] = {}, c[4] = {0, 0, 0, 60};
    std::sscanf(camera, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
    std::sscanf(spot, "%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3]);
    NifModel red;
    NifShape q;
    q.unlit = q.doubleSided = true;
    q.emissive[0] = 1;
    int holes = 0;
    constexpr float kStep = 4;
    for (float x = c[0] - c[3]; x < c[0] + c[3]; x += kStep)
        for (float y = c[1] - c[3]; y < c[1] + c[3]; y += kStep) {
            float g;
            if (w.cw.groundHeight(x + kStep / 2, y + kStep / 2, c[2] + 30, c[2] - 100, g)) continue;
            ++holes;
            const uint16_t n = uint16_t(q.positions.size() / 3);
            if (n > 65000) break;
            static constexpr float kCorner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            for (const float* o : kCorner) {
                q.positions.insert(q.positions.end(), {x + o[0] * kStep, y + o[1] * kStep, c[2] + 1});
                q.normals.insert(q.normals.end(), {0, 0, 1}), q.uvs.insert(q.uvs.end(), {0, 0}), q.colors.insert(q.colors.end(), {255, 20, 20, 255});
            }
            for (int k : {0, 1, 2, 0, 2, 3}) q.indices.push_back(uint16_t(n + k));
        }
    std::printf("%s: %d cuadros de %.0f unidades sin suelo\n", before ? "antes" : "ahora", holes, kStep);
    // Las puertas, en su pose abierta
    for (int pl : open) {
        const std::vector<NifXform>* del = w.an.shapeDeltas(pl);
        if (!del) continue;
        NifModel m = sc.models[size_t(sc.placements[size_t(pl)].model)];
        for (size_t i = 0; i < m.shapes.size(); ++i) {
            NifShape& s = m.shapes[i];
            float t[3];
            for (size_t k = 0; k + 2 < s.positions.size(); k += 3) (*del)[i].apply(&s.positions[k], t), std::memcpy(&s.positions[k], t, 12);
            for (size_t k = 0; k + 2 < s.normals.size(); k += 3) (*del)[i].applyDir(&s.normals[k], t), std::memcpy(&s.normals[k], t, 12);
        }
        const size_t was = size_t(sc.placements[size_t(pl)].model);
        sc.models.push_back(std::move(m));
        sc.shapeTexture.push_back(sc.shapeTexture[was]);
        sc.modelRig.push_back(-1);
        sc.modelKeys.push_back("puerta abierta");
        sc.placements[size_t(pl)].model = int(sc.models.size()) - 1;
    }
    if (marks && holes) {
        red.shapes.push_back(q);
        sc.models.push_back(red);
        sc.shapeTexture.push_back({-1});
        sc.modelRig.push_back(-1);
        sc.modelKeys.push_back("sin suelo");
        Placement p{};
        p.model = int(sc.models.size()) - 1;
        p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
        std::memcpy(p.center, c, 12);
        p.radius = c[3] * 2;
        sc.placements.push_back(p);
    }
    std::vector<Image> imgs(sc.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < sc.textures.size(); ++i)
        if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 512);
    PreviewCamera cam;
    std::memcpy(cam.pos, v, 12);
    cam.heading = v[3] * 0.01745329f, cam.pitch = v[4] * 0.01745329f, cam.exposure = 1.6f;
    return renderPreview(sc, imgs, cam, 1280, 720, out) ? 0 : 1;
}

}  // namespace

int sueloCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::string dir = argv[2], err;
    EsmFile esm;
    GameData gd;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        gd.addArchive(std::move(a));
    }
    if (std::string(argv[3]) == "--modelos") return modelos(esm, gd);
    if (std::string(argv[3]) == "--foto") {
        if (argc < 8) return 2;
        bool before = false, marks = false;
        for (int i = 8; i < argc; ++i) before |= std::string(argv[i]) == "--antes", marks |= std::string(argv[i]) == "--marcas";
        return photo(esm, gd, argv[4], argv[5], argv[6], before, marks, argv[7]);
    }
    const bool shapes = std::string(argv[3]) == "--formas";
    if (!shapes) {
        StatsDb db;
        db.load(esm);
        PlayerMoveSettings mv;
        mv.read([&](const std::string& n, double f) { return double(db.gmst(n, float(f))); });
        NavWorld nav(esm);
        Totals all;
        int judge = 1;
        for (int i = 3; i < argc; ++i)
            if (std::string(argv[i]) == "--antes") judge = 0;
            else if (std::string(argv[i]) == "--cruces") all.quick = true;
            else cell(esm, gd, nav, argv[i], mv.base, mv.base * mv.runMult, all);
        std::printf("TOTAL: %d puertas probadas; cruces buenos antes %d, ahora %d de %d; caídas antes %d, ahora %d; cruces perdidos %d\n",
                    all.doors, all.ok[0], all.ok[1], all.tries, all.fell[0], all.fell[1], all.lost);
        std::printf("       puertas que no se cruzan %d -> %d\n", all.shut[0], all.shut[1]);
        std::printf("       de pie junto a ellas: %d; caen %d -> %d, atraviesan pared %d -> %d, encajados %d -> %d, desplazamiento máx. %.0f -> %.0f\n",
                    all.stands, all.standFell[0], all.standFell[1], all.through[0], all.through[1], all.stuck[0], all.stuck[1], all.pushed[0], all.pushed[1]);
        std::printf("       al cargar en el hueco: caen %d -> %d de %d; puntos de la malla sin suelo %d -> %d de %d\n", all.loadFell[0],
                    all.loadFell[1], all.loads, all.holes[0], all.holes[1], all.points);
        const bool bad = all.fell[judge] || all.shut[judge] > all.shut[1 - judge] || (judge && all.lost) || all.standFell[judge] || all.loadFell[judge];
        std::printf("%s\n", bad ? "MAL" : "bien");
        return bad;
    }
    if (argc < 5) return 2;
    --argc, ++argv;
    CellScene sc;
    if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    for (const Door& d : sc.doors) {
        if (d.placement < 0) continue;
        const Placement& p = sc.placements[size_t(d.placement)];
        const NifModel& m = sc.models[size_t(p.model)];
        std::printf("%08X %s %s (%.0f %.0f %.0f)\n", d.refId, sc.modelKeys[size_t(p.model)].c_str(), d.teleport ? "[destino]" : "", d.pos[0], d.pos[1], d.pos[2]);
        DoorAnimator an;
        an.start(sc, d.placement, true);
        an.update(sc, 1000);
        const auto* del = an.shapeDeltas(d.placement);
        for (size_t i = 0; i < m.shapes.size(); ++i) {
            const NifShape& s = m.shapes[i];
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, mv = 0;
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
                float q[3] = {0, 0, 0};
                if (del) (*del)[i].apply(&s.positions[v], q);
                float dd = 0;
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], s.positions[v + size_t(k)]), hi[k] = std::max(hi[k], s.positions[v + size_t(k)]);
                    if (del) dd += (q[k] - s.positions[v + size_t(k)]) * (q[k] - s.positions[v + size_t(k)]);
                }
                mv = std::max(mv, std::sqrt(dd));
            }
            std::printf("   %-28s x %6.0f..%-6.0f y %6.0f..%-6.0f z %6.0f..%-6.0f se mueve %.0f %s%s %s\n", s.name.c_str(), lo[0], hi[0], lo[1], hi[1], lo[2],
                        hi[2], mv, s.unlit ? "sinluz " : "", s.alphaBlend && !s.alphaTest ? "mezcla" : "", s.diffuse.c_str());
        }
    }
    if (argc >= 11) {  // perfil: todas las superficies en la recta y = argv[10]
        const float y = float(atof(argv[10]));
        for (float x = float(atof(argv[4])); x <= float(atof(argv[6])); x += 4) {
            std::printf("x %.0f:", x);
            float top = float(atof(argv[8])) + 400, g;
            while (cw.groundHeight(x, y, top, top - 900, g)) std::printf(" %.1f", g), top = g - 0.05f;
            for (const Door& d : sc.doors) if (!d.teleport && d.placement >= 0) cw.setEnabled(d.placement, false);
            std::printf("   | abiertas:");
            top = float(atof(argv[8])) + 400;
            while (cw.groundHeight(x, y, top, top - 900, g)) std::printf(" %.1f", g), top = g - 0.05f;
            for (const Door& d : sc.doors) if (!d.teleport && d.placement >= 0) cw.setEnabled(d.placement, true);
            std::printf("\n");
        }
    }
    // Mapa en planta: argv 4..: x0 y0 x1 y1 z paso
    if (argc >= 10) {
        const float x0 = float(atof(argv[4])), y0 = float(atof(argv[5])), x1 = float(atof(argv[6])), y1 = float(atof(argv[7])), z = float(atof(argv[8])), st = float(atof(argv[9]));
        for (int pass = 0; pass < 2; ++pass) {
            if (pass) for (const Door& d : sc.doors) if (!d.teleport && d.placement >= 0) cw.setEnabled(d.placement, false);
            std::printf(pass ? "puertas quitadas\n" : "puertas cerradas\n");
            for (float y = y1; y >= y0; y -= st) {
                std::printf("%6.0f ", y);
                for (float x = x0; x <= x1; x += st) {
                    float g;
                    std::printf("%c", !cw.groundHeight(x, y, z + 40, z - 2000, g) ? '#' : g < z - 60 ? 'v' : g < z - 12 ? '-' : g > z + 12 ? '+' : '.');
                }
                std::printf("\n");
            }
        }
        for (size_t i = 0; i < sc.placements.size(); ++i) {
            const Placement& p = sc.placements[i];
            if (std::fabs(p.m[12] - (x0 + x1) / 2) < 700 && std::fabs(p.m[13] - (y0 + y1) / 2) < 500)
                std::printf("  %08X %s (%.0f %.0f %.0f)%s\n", p.refId, sc.modelKeys[size_t(p.model)].c_str(), p.m[12], p.m[13], p.m[14], p.hidden ? " oculta" : "");
        }
    }
    return 0;
}
