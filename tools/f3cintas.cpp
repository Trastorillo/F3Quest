// f3info cintas <Data> [partida.f3q]: la misión Scientific Pursuits (MQ03) en el Memorial de Jefferson. Qué objetivo señala la brújula desde cada sala
// y en cada paso (con una partida .f3q detrás, qué cintas del Memorial tiene y dónde están las que faltan): como en el original, de las cintas de papá solo lleva marca la entrada 10, la que hace avanzar la misión
#include "coop_player.h"
#include "world/collision.h"
#include "world/compass.h"

int cintasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) { std::puts(err.c_str()); return 1; }
    auto form = [&](const char* edid) { const Record* r = esm.byEditorId(edid); return r ? r->formId : 0u; };
    Player p(esm, db, "Alice");
    if (!p.start()) return 1;
    GameWorld& w = *p.w;
    const uint32_t quest = form("MQ03"), tape = form("MQ03Holo21Ref");
    if (argc > 3) {
        std::vector<uint8_t> bytes;
        if (FILE* f = std::fopen(argv[3], "rb")) {
            for (int c; (c = std::fgetc(f)) != EOF;) bytes.push_back(uint8_t(c));
            std::fclose(f);
        }
        if (!w.loadGame(bytes, &err)) { std::printf("no se carga: %s\n", err.c_str()); return 1; }
        w.cellReady(true);
        for (int i = 0; i < 10; ++i) p.tick(0.1f);
        float me[3];
        const uint32_t here = w.playerSpace(me);
        const Record* c = esm.byFormId(here);
        std::printf("jugador en %s (%.0f, %.0f, %.0f)\n", c ? esm.editorId(*c).c_str() : "?", me[0], me[1], me[2]);
        const uint32_t now = p.cs.menus().activeQuest();
        std::printf("MQ03 etapa %d; activa %s\n", int(w.quests().getStage(quest)), now ? db.quests.at(now).edid.c_str() : "-");
        for (const QuestObjective& o : db.quests.at(quest).objectives)
            if (w.objectivesShown().count({quest, uint32_t(o.index)}))
                std::printf("  [%c] %d %s\n", w.objectivesDone().count({quest, uint32_t(o.index)}) ? 'X' : ' ', o.index, o.text.c_str());
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("REFR")) continue;
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            uint32_t base = 0;
            float was[3] = {};
            if (!esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
                if (s.type == fourcc("DATA") && s.size >= 12) std::memcpy(was, s.data, 12);
            }
            const Record* note = esm.byFormId(base);
            if (!note || note->type != fourcc("NOTE")) continue;
            const std::string id = esm.editorId(*note);
            if (id.find("MQ03Holo") != 0 && id != "MomHolo01") continue;
            float at[3] = {};
            const bool there = w.refPos(r.formId, at);
            const Record* cell = esm.byFormId(w.refCell(r.formId));
            const ItemInfo* in = p.cs.items().item(base);
            std::printf("%s %-11s %-46s %s en %s (%.0f, %.0f, %.0f), movida %.0f\n", p.cs.hasNote(base) ? "TIENE" : "FALTA", id.c_str(), in ? in->name.c_str() : "?",
                        there && w.refEnabled(r.formId) ? "a la vista" : "quitada   ", cell ? esm.editorId(*cell).c_str() : "?", at[0], at[1], at[2],
                        std::sqrt((at[0] - was[0]) * (at[0] - was[0]) + (at[1] - was[1]) * (at[1] - was[1]) + (at[2] - was[2]) * (at[2] - was[2])));
        }
        return 0;
    }
    auto show = [&](const char* room, const char* when) {
        for (int i = 0; i < 10; ++i) p.tick(0.1f);
        Compass c;
        const CompassInfo& info = c.update(1, w, &p.cs, nullptr);
        float me[3];
        w.playerSpace(me);
        const Quest* q = db.quests.count(p.cs.menus().activeQuest()) ? &db.quests.at(p.cs.menus().activeQuest()) : nullptr;
        std::printf("%-10s %-22s etapa %3d, activa %s, brújula %s:", room, when, int(w.quests().getStage(quest)), q ? q->edid.c_str() : "-", info.shown ? "sí" : "no");
        int n = 0;
        for (const CompassMark& m : info.marks)
            if (m.kind == CompassMark::kQuest) ++n, std::printf(" [%.0f, %.0f a %.0f m]", m.pos[0], m.pos[1], std::hypot(m.pos[0] - me[0], m.pos[1] - me[1]) / 70);
        std::printf("%s\n", n ? "" : " sin marca");
        return n;
    };
    w.setQuestStage(quest, 10), w.setQuestStage(quest, 20), w.setQuestStage(quest, 30);
    for (const char* room : {"PPurity05", "PPurity02", "PPurity03", "PPurity01"}) {
        if (!p.go(form(room))) { check(false, std::string("no se llega a ") + room); continue; }
        check(show(room, "buscando") == 1, "una marca");
    }
    float at[3];
    check(w.targetAt(tape, false, at), "la cinta está");
    {   // Desde donde la consola deja llegar, andando hacia ella, se la alcanza (110 unidades: GameVr::aimedUsable)
        GameData gd;
        CellScene sc;
        if (!openGameData(esm, argv[2], gd, &err) || !buildCell(esm, gd, "PPurity01", sc, &err)) { std::puts(err.c_str()); return 1; }
        CollisionWorld walls;
        walls.build(sc);
        float best = 1e9f;
        for (float side : {-40.0f, -20.0f, 0.0f, 20.0f, 40.0f}) {
            float me[3] = {at[0] + 140, at[1] + side, at[2] - 73}, vz = 0;
            for (int i = 0; i < 200; ++i) walls.move(me, -1.0f, side > 0 ? -0.2f : side < 0 ? 0.2f : 0.0f, vz, 1 / 72.0f);
            const float d = std::hypot(me[0] - at[0], me[1] - at[1]);
            std::printf("  andando hasta (%.0f, %.0f, %.0f): a %.0f de la cinta\n", me[0], me[1], me[2], d);
            best = std::min(best, d);
        }
        check(best < 110, "se llega a la cinta");
    }
    w.setPlayerPos(at, 0);
    show("PPurity01", "junto a la cinta");
    w.activate(tape);
    show("PPurity01", "con la cinta");
    p.go(form("PPurity03"));
    show("PPurity03", "con la cinta");
    p.cs.playNote(form("MQ03Holo21"));
    for (int i = 0; i < 20; ++i) p.tick(0.1f);
    check(w.quests().getStage(quest) == 50, "a medias no cuenta como escuchada");
    for (int i = 0; i < 900 && w.quests().getStage(quest) == 50; ++i) p.tick(0.1f);
    check(w.quests().getStage(quest) == 60, "escuchada entera, la misión sigue");
    show("PPurity03", "escuchada");
    // La misión elegida vuelve con la partida, aunque haya otra más nueva a medias
    const uint32_t other = form("MQ05");
    w.setQuestStage(other, 10);
    show("PPurity03", "con otra misión");
    check(p.cs.menus().activeQuest() == other, "una misión nueva pasa a ser la activa");
    p.cs.menus().setActiveQuest(quest);
    const std::vector<uint8_t> saved = w.saveGame();
    Player again(esm, db, "Alice");
    check(again.start() && again.w->loadGame(saved, &err), "se carga la partida " + err);
    again.w->cellReady(true);
    for (int i = 0; i < 10; ++i) again.tick(0.1f);
    check(again.cs.menus().activeQuest() == quest, "y al cargarla sigue la misión elegida");
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
