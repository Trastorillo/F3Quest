// f3info avisos <Data> <celda> <parte del EditorID> [cuántos]
//     El radio de agresión (AIDT) de los que no buscan pelea, con el mundo y sus guiones de verdad. Con cada uno: el jugador
//     se queda a tres cuartos del radio (avisa y ataca a los 15 s), se acerca a la mitad (ataca en el acto) o se va a tiempo.
// f3info avisos <Data> <celda> --vecinos [segundos con cada uno] [--mision CG04 10]
//     El jugador se planta junto a cada uno de la celda por turno, sin hacer nada: quién pelea con quién y quién muere.
#include "coop_player.h"

#include "world/actor.h"
#include "world/collision.h"
#include "world/combat.h"

namespace {
struct WarnRoom {
    CellScene sc;
    CollisionWorld cw;
    CombatWorld w;
    Player p;
    float t = 0;
    int warnings = 0;
    std::vector<std::string> events;

    WarnRoom(const EsmFile& esm, const GameData& gd, const QuestDb& db) : w(esm, gd), p(esm, db, "Alice") {}
    bool open(const EsmFile& esm, const GameData& gd, const std::string& cell, const std::string& quest, int stage) {
        std::string err;
        if (!buildCell(esm, gd, cell, sc, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), false;
        cw.build(sc);
        placeActorsOnGround(sc, cw);
        GameHooks h;
        h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
        p.w->setHooks(h);
        w.log = [this](const std::string& s) {
            if (s.find(" avisa a ") != std::string::npos) ++warnings;
            if (s.find("combate:") != std::string::npos || s.find("muere") != std::string::npos || s.find(" avisa a ") != std::string::npos) {
                char at[32];
                std::snprintf(at, sizeof at, "%6.1f s", t);
                events.push_back(at + s);
            }
        };
        const Record* room = esm.byEditorId(cell);
        if (!room || (quest.empty() ? !p.start() || !p.go(room->formId) : !p.w->newGame(cell, quest))) return std::printf("no se llega\n"), false;
        sync();
        w.setScene(&sc, &cw);
        if (!quest.empty()) p.w->cellReady(true), p.w->quests().setStage(esm.byEditorId(quest)->formId, stage);
        return true;
    }
    // Los que un guion desactiva no están, y el que anda por su cuenta va donde diga el mundo, como en las gafas
    void sync() {
        for (Placement& x : sc.placements) {
            if (!x.actor) continue;
            x.hidden = x.disabled = !p.w->enabled(x.refId);
            float to[3], rot[3];
            if (x.hidden || w.isInCombat(x.refId) || w.isDead(x.refId) || !p.w->refPos(x.refId, to) || !p.w->refRot(x.refId, rot)) continue;
            const float s = std::hypot(x.m[0], x.m[1]), c = std::cos(rot[2]) * s, n = std::sin(rot[2]) * s;
            x.m[0] = c, x.m[1] = -n, x.m[4] = n, x.m[5] = c;
            for (int k = 0; k < 3; ++k) x.center[k] += to[k] - x.m[12 + k], x.m[12 + k] = to[k];
        }
    }
    void step(const PlayerCombatInput& in) {
        p.cs.restoreAV(P, 16, 10000);
        p.w->setPlayerPos(in.feet, 0);
        w.playerInput(in);
        p.tick(0.05f);  // el mundo lleva también el combate
        if (p.w->menuOpen()) p.w->pressButton(0);
        sync();
        t += 0.05f;
    }
    // Un sitio donde pisar a unas `want` unidades de él, que vea y más bien delante
    bool stand(const Combatant& c, float want, PlayerCombatInput& in) {
        float best = 1e9f;
        const float from[3] = {c.pos[0], c.pos[1], c.pos[2] + std::max(8.0f, c.height * 0.85f)};
        for (float d = want * 0.8f; d <= want * 1.15f; d += want * 0.05f)
            for (int k = 0; k < 24; ++k) {
                const float turn = float(k) * 0.2618f, a = c.yaw + turn, x = c.pos[0] + std::sin(a) * d, y = c.pos[1] + std::cos(a) * d;
                float g;
                if (!cw.groundHeight(x, y, c.pos[2] + 60, c.pos[2] - 100, g)) continue;
                const float eye[3] = {x, y, g + 112};
                if (!cw.lineOfSight(from, eye)) continue;
                const float score = std::fabs(std::hypot(d, g - c.pos[2]) - want) + 0.2f * want * std::fabs(std::remainder(turn, 6.2831853f));
                if (score >= best) continue;
                best = score;
                in.feet[0] = in.eye[0] = x, in.feet[1] = in.eye[1] = y, in.feet[2] = g, in.eye[2] = g + 112;
            }
        return best < 1e8f;
    }
};
float apart(const Combatant& c, const PlayerCombatInput& in) { return std::hypot(c.pos[0] - in.feet[0], c.pos[1] - in.feet[1], c.pos[2] - in.feet[2]); }
}  // namespace

int avisosCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    const std::string cell = argv[3], who = argv[4];
    const bool folk = who == "--vecinos";
    float each = 4;
    int most = 1, stage = 0;
    std::string quest;
    for (int i = 5; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--mision") && i + 2 < argc) quest = argv[i + 1], stage = std::atoi(argv[i + 2]), i += 2;
        else most = std::atoi(argv[i]), each = float(most);
    }
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    std::printf("== %s\n", cell.c_str());
    if (folk) {
        auto r = std::make_unique<WarnRoom>(esm, gd, db);
        if (!r->open(esm, gd, cell, quest, stage)) return 1;
        PlayerCombatInput in;
        std::vector<uint32_t> refs;
        for (const Combatant& c : r->w.combatants()) refs.push_back(c.ref);
        int seen = 0;
        for (uint32_t id : refs) {
            const Combatant* c = r->w.combatant(id);
            if (!c || c->off || c->state == Combatant::kDead || !r->stand(*c, 200, in)) continue;
            ++seen;
            for (float k = 0; k < each; k += 0.05f) r->step(in);
        }
        for (const std::string& e : r->events) std::printf("  %s\n", e.c_str());
        int dead = 0;
        for (uint32_t id : refs) dead += r->w.isDead(id);
        std::printf("  %d de %d visitados, %d avisos, %d muertos\n", seen, int(refs.size()), r->warnings, dead);
        return 0;
    }
    std::vector<uint32_t> ids;
    {
        auto r = std::make_unique<WarnRoom>(esm, gd, db);
        if (!r->open(esm, gd, cell, quest, stage)) return 1;
        for (const Combatant& c : r->w.combatants())
            if (c.edid.find(who) != std::string::npos && !c.off && c.state != Combatant::kDead && c.aggroRadius > 0 && int(ids.size()) < most) ids.push_back(c.ref);
    }
    static const char* const kCases[] = {"se queda", "se acerca", "se va"};
    for (uint32_t id : ids)
        for (int mode = 0; mode < 3; ++mode) {
            auto r = std::make_unique<WarnRoom>(esm, gd, db);
            if (!r->open(esm, gd, cell, quest, stage)) return 1;
            PlayerCombatInput in;
            const Combatant* c = r->w.combatant(id);
            const float radius = c->aggroRadius;
            float first = -1, moved = -1, attack = -1, was = 0, at = 0;
            bool stood = false;
            for (; r->t < 60 && attack < 0 && (first < 0 || r->t < first + 30); ) {
                c = r->w.combatant(id);
                if (first < 0) stood |= r->stand(*c, radius * 0.75f, in);  // hasta que avisa no para quieto
                if (first >= 0 && moved < 0 && mode && r->t > first + (mode == 1 ? 3 : 8)) {
                    const float k = (mode == 1 ? 0.45f : 1.3f) * radius / std::max(1.0f, apart(*c, in));
                    for (int a = 0; a < 3; ++a) { const float d = (in.feet[a] - c->pos[a]) * (k - 1); in.feet[a] += d, in.eye[a] += d; }
                    moved = r->t;
                }
                for (const Combatant& o : r->w.combatants())  // solo él
                    if (o.ref != id && r->w.isInCombat(o.ref)) r->w.stopCombat(o.ref);
                const int before = r->warnings;
                r->step(in);
                c = r->w.combatant(id);
                if (first < 0 && r->warnings > before && r->w.warningAt(id) == P) first = r->t, was = apart(*c, in);
                if (r->w.isInCombat(id) && r->w.combatTarget(id) == P) attack = r->t, at = apart(*c, in);
            }
            std::printf("  %08X %s radio %.0f, %-9s: %s; avisa a %.0f", id, c->edid.c_str(), radius, kCases[mode], stood ? "a la vista" : "SIN SITIO", was);
            if (attack >= 0) std::printf(", ATACA a los %.1f s del aviso%s, a %.0f\n", first >= 0 ? attack - first : -1.0f, moved >= 0 ? (" (" + std::to_string(attack - moved).substr(0, 4) + " tras moverse)").c_str() : "", at);
            else std::printf(first < 0 ? ", NO avisa ni ataca\n" : ", no ataca en 30 s\n");
        }
    return 0;
}
