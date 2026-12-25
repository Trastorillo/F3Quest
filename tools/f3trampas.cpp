// f3info trampas <Data>            un personaje pisa cada clase de trampa con el jugador lejos: salta con él encima y no antes
// f3info trampas <Data> celdas [segundos] [parte] [de]
//                                  todas las celdas interiores con trampas, solas ese rato: cuántas hacen saltar los que viven
//                                  en ellas (parte/de: para repartirlas entre varios procesos)
#include <map>
#include <set>

#include "coop_player.h"

namespace {

struct Watcher : Player {
    using Player::Player;
    std::map<uint32_t, int> played;  // cuántas animaciones ha pedido el guion de cada objeto
    float animGroup(uint32_t ref, int, float) override { return ++played[ref], 1.0f; }
    double order(uint16_t op, uint32_t target, uint32_t form) {
        ScriptCall c;
        c.op = op, c.target = target, c.explicitTarget = true;
        ScriptArg a;
        a.kind = ScriptArg::kForm, a.form = form;
        c.args.push_back(a);
        return w->call(c);
    }
    void away(const float from[3]) {  // el jugador, donde no pise nada
        const float far[3] = {from[0] + 20000, from[1], from[2]};
        w->setPlayerPos(far, 0);
    }
};

const char* const kTraps[] = {"TrapBearTrap", "TrapPressurePlate", "TrapTripwire01", "TrapLaserTripwire01256", "MotionDetector01"};

// Las colocadas en interiores, encendidas de fábrica
std::vector<const Record*> placedTraps(const EsmFile& esm, uint32_t base) {
    std::vector<const Record*> out;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || (r.flags & 0x800) || esm.worldOf(r)) continue;
        if (!esm.subRecords(r, subs, scratch)) continue;
        uint32_t name = 0;
        bool parent = false;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&name, s.data, 4);
            parent = parent || s.type == fourcc("XESP");
        }
        if (name == base && !parent) out.push_back(&r);
    }
    return out;
}

void each(const EsmFile& esm, const QuestDb& db) {
    const Record* npc = esm.byEditorId("MegCitizen1");
    if (!npc)
        for (const Record& r : esm.records())
            if (r.type == fourcc("NPC_") && r.formId != 7) { npc = &r; break; }
    for (const char* n : kTraps) {
        const Record* base = esm.byEditorId(n);
        if (!base) { check(false, std::string(n) + " no existe"); continue; }
        const auto all = placedTraps(esm, base->formId);
        if (all.empty()) { std::printf("  --    %s: ninguna suelta en interiores\n", n); continue; }
        const Record* cell = esm.cellOf(*all.front());
        const uint32_t trap = all.front()->formId;
        Watcher p(esm, db, "Alice");
        if (!cell || !p.start() || !p.go(cell->formId)) { check(false, std::string(n) + ": no se llega a su celda"); continue; }
        float at[3];
        p.w->refPos(trap, at);
        p.away(at);
        const uint32_t who = uint32_t(p.order(0x1025, P, npc->formId));
        p.order(0x109E, who, trap);  // para saber su altura; se aparta antes de que corra el tiempo
        p.order(0x109E, who, P);
        for (int i = 0; i < 5; ++i) p.away(at), p.tick(0.05f);
        const int before = p.played[trap];
        const double health = p.cs.getAV(who, av::Health);
        p.order(0x109E, who, trap);
        for (int i = 0; i < 4; ++i) p.away(at), p.tick(0.05f);
        const bool hurt = p.cs.getAV(who, av::Health) < health;
        const bool sprung = p.played[trap] > before || hurt || p.sounds.size() > 0;
        check(!before && sprung, std::string(n) + " en " + esm.editorId(*cell) + (hurt ? ": salta y lo hiere" : ": salta con un personaje encima"));
    }
}

void cells(const EsmFile& esm, const QuestDb& db, float seconds, int part, int of) {
    std::map<uint32_t, std::vector<uint32_t>> at;  // celda -> trampas
    for (const char* n : kTraps)
        if (const Record* base = esm.byEditorId(n))
            for (const Record* r : placedTraps(esm, base->formId))
                if (const Record* c = esm.cellOf(*r)) at[c->formId].push_back(r->formId);
    int i = 0, traps = 0, sprung = 0, visited = 0;
    for (const auto& [cell, list] : at) {
        if (i++ % of != part) continue;
        Watcher p(esm, db, "Alice");
        if (!p.start() || !p.go(cell)) continue;
        float o[3];
        p.w->refPos(list.front(), o);
        std::map<uint32_t, float> when;
        for (float t = 0; t < seconds; t += 0.1f) {
            p.away(o), p.tick(0.1f);
            for (uint32_t id : list) if (p.played[id] && !when.count(id)) when[id] = t;
        }
        ++visited, traps += int(list.size()), sprung += int(when.size());
        for (const auto& [id, t] : when) std::printf("  %s: salta %08X a los %.1f s\n", esm.editorId(*esm.byFormId(cell)).c_str(), id, t);
    }
    std::printf("%d celdas, %d trampas: saltan solas %d\n", visited, traps, sprung);
}

}  // namespace

int trampasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) { std::puts(err.c_str()); return 1; }
    if (argc > 3) cells(esm, db, argc > 4 ? float(std::atof(argv[4])) : 30, argc > 5 ? std::atoi(argv[5]) : 0, argc > 6 ? std::max(1, std::atoi(argv[6])) : 1);
    else each(esm, db);
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
