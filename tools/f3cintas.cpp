// f3info cintas <Data>: la misión Scientific Pursuits (MQ03) en el Memorial de Jefferson. Qué objetivo señala la brújula desde cada sala
// y en cada paso: como en el original, de las cintas de papá solo lleva marca la entrada 10, la que hace avanzar la misión
#include "coop_player.h"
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
