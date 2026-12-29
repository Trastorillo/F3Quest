// f3info caida <Data> --de-pie <celda>... [--max n] [--vueltas n] [--solo caso] [--fps n] [--detalle]
//   Una celda del exterior se escribe mundo:x:y, y va con las ocho de alrededor
//   Ningún muerto queda de pie: mata a los personajes de cada celda de muchas maneras (de uno en uno, varios a la vez, lejos,
//   peleando, por explosión, contra la pared, al dejar la celda a media caída, guardando) y mira cómo están al acabar
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/esm.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/combat_anim.h"
#include "world/exterior.h"
#include "world/ragdoll.h"
#include "world/savegame.h"

using namespace f3;

namespace {

float kDt = 1.0f / 72;

struct Look { float hip = 0, head = 0, trunk = 0, clear = 0; };  // alturas sobre lo más bajo del cuerpo, cuánto apunta hacia arriba el tronco, y la cadera sobre lo que tiene debajo

struct Bench {
    struct Area { CellScene* sc; CollisionWorld* cw; std::vector<Placement> home; };
    std::vector<Area> areas;
    CellScene inside;
    CollisionWorld walls;
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> land;

    bool open(const EsmFile& esm, const GameData& gd, const std::string& cell, std::string& err) {
        const size_t a = cell.find(':'), b = cell.find(':', a + 1);
        if (b == std::string::npos) {
            if (!buildCell(esm, gd, cell, inside, &err)) return false;
            add(inside, walls);
            return true;
        }
        const int cx = std::atoi(cell.c_str() + a + 1), cy = std::atoi(cell.c_str() + b + 1);
        Worldspace ws;
        if (!ws.open(esm, cell.substr(0, a), &err)) return false;
        LandTextures tex(esm, gd);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                auto c = std::make_unique<ExteriorCell>();
                if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
                add(c->scene, c->collision);
                if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);  // como ExteriorStreamer
                land[{cx + dx, cy + dy}] = std::move(c);
            }
        return !areas.empty();
    }
    void add(CellScene& sc, CollisionWorld& cw) {
        for (Placement& p : sc.placements)
            if (p.actor && p.hidden) p.hidden = p.disabled = false;
        cw.build(sc);
        placeActorsOnGround(sc, cw);
        areas.push_back({&sc, &cw, sc.placements});
    }
    void mount(CombatWorld& w) const {
        if (land.empty()) return w.setScene(areas[0].sc, areas[0].cw);
        w.terrain = [this](float x, float y, float& z) {
            const auto i = land.find({cellCoord(x), cellCoord(y)});
            if (i == land.end() || !i->second->hasLand) return false;
            z = i->second->terrain.heightAt(x, y);
            return true;
        };
        for (const Area& a : areas) w.addArea(a.sc, a.cw);
    }
    void unmount(CombatWorld& w) const {
        if (land.empty()) return w.setScene(nullptr, nullptr);
        for (const Area& a : areas) w.removeArea(a.sc);
    }

    Look look(CombatWorld& w, uint32_t ref) const {
        const Combatant& c = *w.combatant(ref);
        const CellScene& sc = *c.scene;
        const Placement& p = sc.placements[size_t(c.placement)];
        const NifModel& sk = *sc.rigs[size_t(sc.modelRig[size_t(p.model)])].skeleton;
        std::vector<NifXform> world;
        if (!w.actorPose(&sc, c.placement, world)) rigWorld(sc.rigs[size_t(sc.modelRig[size_t(p.model)])], 0, world);
        float low = 1e9f, hip[3] = {}, head[3] = {};
        bool any = false;
        for (size_t i = 0; i < world.size() && i < sk.nodes.size(); ++i) {
            std::string n = sk.nodes[i].name;
            for (char& ch : n) ch = char(std::tolower(uint8_t(ch)));
            if (n.rfind("bip01", 0) != 0) continue;
            const float* x = world[i].t;
            float q[3];
            for (int k = 0; k < 3; ++k) q[k] = p.m[k] * x[0] + p.m[4 + k] * x[1] + p.m[8 + k] * x[2] + p.m[12 + k];
            low = std::min(low, q[2]);
            if (n == "bip01 pelvis" || (n == "bip01" && !any)) std::memcpy(hip, q, sizeof q), any = true;
            if (n == "bip01 head") std::memcpy(head, q, sizeof q);
        }
        Look l;
        float floor = -1e9f, h;
        for (const Area& a : areas)
            if (a.cw->groundHeight(hip[0], hip[1], hip[2], hip[2] - 400, h)) floor = std::max(floor, h);
        if (w.terrain && w.terrain(hip[0], hip[1], h) && h < hip[2] + 5) floor = std::max(floor, h);
        l.clear = hip[2] - floor;
        l.hip = hip[2] - low, l.head = head[2] - low;
        const float d[3] = {head[0] - hip[0], head[1] - hip[1], head[2] - hip[2]};
        l.trunk = d[2] / std::max(1.0f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        return l;
    }
};

struct Tally { int dead = 0, lost = 0, standing = 0, leaning = 0, loose = 0; };

}  // namespace

int dePieCommand(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    std::vector<std::string> cells;
    int most = 12, turns = 1;
    std::string only;
    bool detail = false;
    for (int i = 0; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--max" && i + 1 < argc) most = std::atoi(argv[++i]);
        else if (a == "--vueltas" && i + 1 < argc) turns = std::atoi(argv[++i]);
        else if (a == "--solo" && i + 1 < argc) only = argv[++i];
        else if (a == "--detalle") detail = true;
        else if (a == "--fps" && i + 1 < argc) kDt = 1 / std::max(5.0f, float(std::atof(argv[++i])));
        else cells.push_back(a);
    }
    static const char* const kCases[] = {"uno",   "varios",  "lejos",      "varios lejos", "peleando", "tiros",
                                         "explosión", "a medias", "a medias, guardada", "sin sitio",  "empujado", "seguidos"};
    std::map<std::string, Tally> all;
    for (const std::string& cell : cells) {
        Bench b;
        std::string err;
        if (!b.open(esm, gd, cell, err)) { std::printf("%s: %s\n", cell.c_str(), err.c_str()); continue; }
        for (int turn = 0; turn < turns; ++turn)
            for (const char* kind : kCases) {
                if (!only.empty() && only != kind) continue;
                const std::string how = kind;
                for (Bench::Area& a : b.areas) a.sc->placements = a.home;
                CombatWorld w(esm, gd);
                b.mount(w);
                std::vector<uint32_t> refs;
                std::map<uint32_t, Look> before;
                for (const Combatant& c : w.combatants()) {
                    if (c.off || c.immobile || c.state == Combatant::kDead || int(refs.size()) >= most) continue;
                    const CellScene& sc = *c.scene;
                    const Placement& p = sc.placements[size_t(c.placement)];
                    if (p.model < 0 || sc.modelRig[size_t(p.model)] < 0 || !sc.rigs[size_t(sc.modelRig[size_t(p.model)])].skeleton->ragdoll) continue;
                    if (b.look(w, c.ref).clear > 200) continue;  // guardado debajo del mapa, sin suelo
                    refs.push_back(c.ref);
                }
                PlayerCombatInput in;
                auto stand = [&](uint32_t ref, float dist, int k) {
                    const Combatant& c = *w.combatant(ref);
                    const float a = 0.9f + float(k) * 1.7f + float(turn) * 0.8f;
                    in.feet[0] = c.pos[0] + std::sin(a) * dist, in.feet[1] = c.pos[1] + std::cos(a) * dist, in.feet[2] = c.pos[2];
                    std::memcpy(in.eye, in.feet, sizeof in.eye);
                    in.eye[2] += 110;
                    w.playerInput(in);
                };
                auto run = [&](float secs) { for (float t = 0; t < secs; t += kDt) w.tick(kDt); };
                auto settle = [&] { for (float t = 0; t < 14 && (t < 2 || w.ragdollStats().active); t += kDt) w.tick(kDt); run(3); };
                for (uint32_t r : refs) before[r] = b.look(w, r);
                const bool many = how == "varios" || how == "varios lejos" || how == "explosión" || how.rfind("a medias", 0) == 0;
                const size_t step = how == "seguidos" ? 8 : many ? 5 : 1;
                Tally t;
                std::vector<std::string> notes;
                auto count = [&](CombatWorld& in2, size_t i) {
                    const Combatant* c = in2.combatant(refs[i]);
                    if (!c || c->state != Combatant::kDead || c->ashed) return;
                    const Look l = b.look(in2, refs[i]), &u = before[refs[i]];
                    if (l.clear > 1e8f) return void(++t.lost);  // se ha salido de lo que hay montado
                    ++t.dead;
                    const bool frozen = !c->ragdoll || c->ragdoll->frozen() || c->ragdoll->age() < 13;  // o lo acaba de mover un tiro
                    if (u.hip < 25 || u.trunk < 0.7f) return;  // solo quien anda erguido
                    const bool up = std::min(l.hip, l.clear) > 0.6f * u.hip && l.trunk > 0.5f, half = !up && l.trunk > 0.75f;
                    t.standing += up, t.leaning += half, t.loose += !frozen;
                    if ((up || half || !frozen) && detail) {
                        char line[240];
                        std::snprintf(line, sizeof line, "    %-28s %s: cadera %.0f (%.0f) de %.0f, cabeza %.0f de %.0f, tronco %.2f, %s%s, %.1f s", c->edid.c_str(), up ? "DE PIE" : "erguido",
                                      l.hip, l.clear, u.hip, l.head, u.head, l.trunk, c->ragdoll ? "física" : c->anim.flip >= 0 ? "vuelta" : "animación", frozen ? "" : " sin parar",
                                      c->ragdoll ? c->ragdoll->age() : c->anim.t);
                        notes.push_back(line);
                    }
                };
                for (size_t first = 0; first < refs.size(); first += step) {
                    const size_t last = std::min(refs.size(), first + step);
                    w.ragdollLimits.maxActive = how == "sin sitio" ? 0 : 3;
                    stand(refs[first], how == "lejos" || how == "varios lejos" ? 4000.0f : 140.0f, int(first));
                    if (how == "peleando" || how == "tiros") {
                        w.startCombat(refs[first], kHookPlayerRef);
                        run(1.0f + 0.37f * float((first + size_t(turn)) % 5));
                    }
                    if (how == "explosión") {
                        for (size_t i = first; i < last; ++i) w.pushActorAway(refs[i], kHookPlayerRef, 100), w.kill(refs[i], kHookPlayerRef);
                    } else if (how == "empujado") {
                        w.pushActorAway(refs[first], kHookPlayerRef, 60);
                        run(0.3f + 0.3f * float(first % 4));
                        w.kill(refs[first], 0);
                    } else if (how == "tiros") {
                        const Record* gun = esm.byEditorId("Weap10mmPistol");
                        for (int k = 0; k < 200 && w.combatant(refs[first])->state != Combatant::kDead; ++k) {
                            const Combatant& c = *w.combatant(refs[first]);
                            const float d0[3] = {c.pos[0] - in.eye[0], c.pos[1] - in.eye[1], c.pos[2] + c.height * 0.7f - in.eye[2]};
                            const float l = std::sqrt(d0[0] * d0[0] + d0[1] * d0[1] + d0[2] * d0[2]), d[3] = {d0[0] / l, d0[1] / l, d0[2] / l};
                            w.playerFired(gun ? gun->formId : 0, in.eye, d);
                            run(0.05f);
                        }
                        if (w.combatant(refs[first])->state != Combatant::kDead) w.kill(refs[first], 0);
                    } else if (how == "seguidos") {  // cada uno empieza a caer cuando el primero de los tres lleva poco más de un segundo
                        for (size_t i = first; i < last; ++i) w.kill(refs[i], i % 2 ? 0 : kHookPlayerRef), run(0.36f + 0.03f * float(turn));
                    } else {
                        for (size_t i = first; i < last; ++i) w.kill(refs[i], how == "varios" && i % 2 ? 0 : kHookPlayerRef);
                    }
                    if (how == "a medias") {
                        run(0.25f);
                        b.unmount(w), b.mount(w), w.playerInput(in);
                    } else if (how == "a medias, guardada") {
                        run(0.25f);
                        SaveWriter sw;
                        w.save(sw);
                        CombatWorld other(esm, gd);
                        SaveReader sr(sw.out.data(), sw.out.size());
                        if (!other.load(sr)) std::puts("  no carga");
                        b.mount(other), other.playerInput(in);
                        for (int f = 0; f < int(16 / kDt); ++f) other.tick(kDt);
                        for (size_t i = first; i < last; ++i) count(other, i);
                        settle();
                        continue;
                    }
                    settle();
                    for (size_t i = first; i < last; ++i) count(w, i);
                }
                std::printf("%-22s %-20s %3d muertos, %3d de pie, %3d con el tronco erguido, %d sin parar, %d al vacío\n", cell.c_str(), kind, t.dead, t.standing, t.leaning, t.loose, t.lost);
                for (const std::string& n : notes) std::puts(n.c_str());
                Tally& s = all[kind];
                s.dead += t.dead, s.lost += t.lost, s.standing += t.standing, s.leaning += t.leaning, s.loose += t.loose;
            }
    }
    int bad = 0;
    std::puts("== en total");
    for (const char* kind : kCases)
        if (auto it = all.find(kind); it != all.end())
            std::printf("%-20s %4d muertos, %3d de pie, %3d con el tronco erguido, %d sin parar, %d al vacío\n", kind, it->second.dead, it->second.standing, it->second.leaning, it->second.loose, it->second.lost),
                bad += it->second.standing + it->second.loose;
    std::puts(bad ? "MAL" : "OK");
    return bad ? 1 : 0;
}
