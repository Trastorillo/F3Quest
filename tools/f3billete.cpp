// f3info billete <Data> [celda] [--detalle]
//     Los Protectron del metro: apagados en su cabina, el terminal los enciende («Run Ticket Check Routine»), salen a patrullar
//     y al ver al jugador le piden el billete. Con él, se lo quedan y le dejan en paz; sin él, avisan dos veces y atacan.
#include "coop_player.h"

#include "world/actor.h"
#include "world/collision.h"
#include "world/combat.h"

namespace {
struct Metro {
    CellScene sc;
    CollisionWorld cw;
    CombatWorld w;
    Player p;
    float t = 0;
    size_t heard = 0;
    bool verbose = false;
    PlayerCombatInput in;
    std::vector<std::string> said;

    Metro(const EsmFile& esm, const GameData& gd, const QuestDb& db) : w(esm, gd), p(esm, db, "Alice") {}
    bool open(const EsmFile& esm, const GameData& gd, const Record& room) {
        std::string err;
        if (!buildCell(esm, gd, esm.editorId(room), sc, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), false;
        cw.build(sc);
        placeActorsOnGround(sc, cw);
        GameHooks h;
        h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
        p.w->setHooks(h);
        w.log = [this](const std::string& s) { if (verbose) std::printf("      %6.1f s %s\n", t, s.c_str()); };
        if (!p.start() || !p.go(room.formId)) return std::printf("no se llega\n"), false;
        sync();
        w.setScene(&sc, &cw);
        return true;
    }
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
    void step(uint32_t only) {
        p.cs.restoreAV(P, 16, 10000);
        for (const Combatant& c : w.combatants())  // los demás bichos de la estación, aparte
            if (c.ref != only && w.isInCombat(c.ref)) w.stopCombat(c.ref);
        p.w->setPlayerPos(in.feet, 0);
        w.playerInput(in);
        p.tick(0.05f);
        if (p.w->menuOpen()) p.w->pressButton(int(p.w->menu().buttons.size()) - 1);
        sync();
        t += 0.05f;
        for (; heard < p.spoken.size(); ++heard)
            if (p.spoken[heard].speaker == only) {
                said.push_back(p.spoken[heard].text);
                std::printf("    %5.1f s «%s»\n", t, said.back().c_str());
            }
    }
    bool stand(const Combatant& c, float want) {
        float best = 1e9f;
        const float from[3] = {c.pos[0], c.pos[1], c.pos[2] + std::max(8.0f, c.height * 0.85f)};
        for (float d = want * 0.5f; d <= want * 1.3f; d += want * 0.1f)
            for (int k = 0; k < 24; ++k) {
                const float turn = float(k) * 0.2618f, a = c.yaw + turn, x = c.pos[0] + std::sin(a) * d, y = c.pos[1] + std::cos(a) * d;
                float g;
                if (!cw.groundHeight(x, y, c.pos[2] + 60, c.pos[2] - 100, g)) continue;
                const float eye[3] = {x, y, g + 112};
                if (!cw.lineOfSight(from, eye)) continue;
                const float score = std::fabs(d - want) + 0.5f * want * std::fabs(std::remainder(turn, 6.2831853f));
                if (score >= best) continue;
                best = score;
                in.feet[0] = in.eye[0] = x, in.feet[1] = in.eye[1] = y, in.feet[2] = g, in.eye[2] = g + 112;
            }
        return best < 1e8f;
    }
    bool heardLine(const char* part) const {
        for (const std::string& s : said) if (s.find(part) != std::string::npos) return true;
        return false;
    }
};

uint32_t linked(const EsmFile& esm, const Record& r, const char (&type)[5]) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    uint32_t to = 0;
    if (esm.subRecords(r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc(type) && s.size >= 4) std::memcpy(&to, s.data, 4);
    return to;
}
}  // namespace

int billeteCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string filter;
    bool verbose = false;
    for (int i = 3; i < argc; ++i)
        if (!std::strcmp(argv[i], "--detalle")) verbose = true;
        else filter = argv[i];
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    const Record* kind = esm.byEditorId("GenericMetroProtectron");
    const Record* ticket = esm.byEditorId("MetroTicket");
    if (!kind || !ticket) return 1;
    std::vector<uint32_t> robots;
    for (const Record& r : esm.records())
        if (r.type == fourcc("ACRE") && linked(esm, r, "NAME") == kind->formId) robots.push_back(r.formId);
    for (uint32_t id : robots) {
        const Record* room = esm.cellOf(*esm.byFormId(id));
        if (!room || (!filter.empty() && esm.editorId(*room).find(filter) == std::string::npos)) continue;
        uint32_t terminal = 0;
        for (const Record* r : esm.cellChildren(*room))
            if (r->type == fourcc("REFR") && linked(esm, *r, "XLKR") == id)
                if (const Record* b = esm.byFormId(linked(esm, *r, "NAME")); b && b->type == fourcc("TERM")) terminal = r->formId;
        for (int tickets = 1; tickets >= 0; --tickets) {
            std::printf("== %s %08X, %s billete\n", esm.editorId(*room).c_str(), id, tickets ? "con" : "sin");
            auto m = std::make_unique<Metro>(esm, gd, db);
            m->verbose = verbose;
            if (!m->open(esm, gd, *room)) return 1;
            if (tickets) m->p.cs.addItem(P, ticket->formId, 1, true);
            const Combatant* c = m->w.combatant(id);
            if (!c) { check(false, "está en la celda"); continue; }
            m->in.feet[2] = c->pos[2] - 5000, m->in.eye[2] = m->in.feet[2] + 112;  // lejos, hasta que esté fuera de la cabina
            for (int i = 0; i < 20; ++i) m->step(id);
            check(m->p.w->isUnconscious(id), "empieza apagado");
            bool asked = false;
            if (terminal) {
                m->p.w->terminalDone(terminal, true);
                m->p.w->activate(terminal);
                m->p.tick(0.1f);
                const auto b = m->p.w->menu().buttons;
                for (size_t i = 0; i < b.size() && !asked; ++i)
                    if (b[i].find("Ticket Check") != std::string::npos) m->p.w->pressButton(int(i)), asked = true;
                check(asked, "el terminal ofrece encenderlo");
            }
            if (!asked) {  // sin terminal en su celda: la misma orden
                ScriptCall k;
                k.op = 0x100D, k.target = id, k.explicitTarget = true, k.args.resize(2);
                k.args[0].kind = ScriptArg::kForm, k.args[0].form = linked(esm, *esm.byFormId(id), "XLKR"), k.args[1].num = 1;
                m->p.w->call(k);
            }
            while (m->t < 60 && m->p.cs.getAV(id, 62) < 4) m->step(id);
            check(!m->p.w->isUnconscious(id) && m->p.cs.getAV(id, 62) >= 4, "se enciende y dice lo suyo");
            for (int i = 0; i < 160; ++i) m->step(id);
            float at[3];
            m->p.w->refPos(id, at);
            const Record* now = esm.byFormId(m->p.cs.getAV(id, 62) >= 3 ? m->p.w->currentPackage(id) : 0);
            std::printf("    patrulla en %.0f %.0f %.0f, paquete %s\n", at[0], at[1], at[2], now ? esm.editorId(*now).c_str() : "-");
            c = m->w.combatant(id);
            if (!check(m->stand(*c, 300), "hay sitio delante de él")) continue;
            float fought = -1;
            for (const float end = m->t + 60; m->t < end;) {
                m->step(id);
                if (fought < 0 && m->w.isInCombat(id) && m->w.combatTarget(id) == P) fought = m->t;
            }
            const int left = m->p.cs.itemCount(P, ticket->formId);
            check(m->heardLine("Tickets please"), "pide el billete");
            if (tickets) {
                check(m->heardLine("verified") && !left, "lo da por bueno y se lo queda");
                check(fought < 0, "y no ataca");
            } else {
                check(m->heardLine("No entry without tickets") && m->heardLine("Unauthorized"), "avisa de que sin billete no se pasa");
                check(fought > 0, "y ataca");
            }
        }
    }
    std::printf("%d fallos\n", failures);
    return failures ? 1 : 0;
}
