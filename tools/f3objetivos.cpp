// f3info objetivos <Data> [celda o mundo]: dónde se señalan los objetivos de todas las misiones en el mapa grande y en la
// brújula, visto desde ahí (de fábrica, el Yermo junto a Megatón), con el sitio del mapa que les cae más cerca. También comprueba
// algunos que se sabe dónde van.
#include "coop_player.h"

int objetivosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) { std::puts(err.c_str()); return 1; }
    auto form = [&](const char* edid) { const Record* r = esm.byEditorId(edid); return r ? r->formId : 0u; };
    auto edid = [&](uint32_t id) { const Record* r = esm.byFormId(id); return r ? esm.editorId(*r) : std::string("?"); };
    Player p(esm, db, "Alice");
    if (!p.start() || !p.go(form(argc > 3 ? argv[3] : "Wasteland"))) { std::puts("no se puede empezar ahí"); return 1; }
    GameWorld& w = *p.w;
    if (argc < 4) {
        const float gate[3] = {-3008, -21976, 8000};
        w.setPlayerPos(gate, 0);
    }
    p.tick(0.1f);
    float at[3];
    const uint32_t here = w.playerSpace(at);
    const auto places = w.mapMarkers(true);
    auto near = [&](const float q[3]) {
        float best = 1e18f;
        const GameWorld::MapMarker* m = nullptr;
        for (const auto& x : places)
            if (const float d = std::hypot(x.pos[0] - q[0], x.pos[1] - q[1]); d < best) best = d, m = &x;
        return std::make_pair(m ? m->name : std::string(), best);
    };
    auto text = [&](bool ok, const float q[3]) {
        if (!ok) return std::string("no sale");
        const auto n = near(q);
        char b[200];
        std::snprintf(b, sizeof b, "%.0f, %.0f (a %.0f de %s)", q[0], q[1], n.second, n.first.c_str());
        return std::string(b);
    };
    int all = 0, big = 0, small = 0;
    for (const auto& [id, q] : db.quests)
        for (const QuestObjective& o : q.objectives)
            for (const QuestTarget& t : o.targets) {
                float m[3] = {}, c[3] = {};
                const bool onMap = w.targetAt(t.ref, true, m), onCompass = w.targetAt(t.ref, false, c);
                ++all, big += onMap, small += onCompass;
                std::printf("%s %d %s: mapa %s; brújula %s\n", q.edid.c_str(), o.index, edid(t.ref).c_str(), text(onMap, m).c_str(), text(onCompass, c).c_str());
            }
    std::printf("Desde %s: %d destinos, %d en el mapa y %d en la brújula\n", edid(here).c_str(), all, big, small);
    if (argc > 3) return 0;

    // Farragut West, Tenleytown y Chevy Chase: el camino a Galaxy News Radio que señala el original
    float q[3];
    const uint32_t radio = form("ChevyChasetoGNR01Ref");
    check(w.targetAt(radio, false, q) && near(q).first == "Farragut West Metro Station", "a Galaxy News Radio se va por Farragut West");
    check(w.targetAt(radio, true, q) && near(q).first == "GNR Building Plaza" && near(q).second < 500, "y en el mapa sale en su plaza");
    const uint32_t dog = form("ThreeDogRef");
    float a[3], b[3];
    check(w.targetAt(dog, true, a) && near(a).first == "GNR Building Plaza", "Three Dog, en la puerta de su edificio");
    check(!w.targetAt(form("DLC04CathedralIntercomREF"), true, q), "lo de Point Lookout no sale en el mapa del Yermo");
    // Uno está en el mundo del Mall y el otro en el Yermo
    check(w.targetAt(form("LincolnMemorialMapMarker"), true, a) && w.targetAt(form("MQ05ScientistExteriorWaitMarker"), true, b) &&
              std::hypot(a[0] - b[0], a[1] - b[1]) < 40000 && a[1] > b[1],
          "el Memorial de Lincoln, al norte del de Jefferson");
    if (p.go(form("GNR02"))) {
        p.tick(0.1f);
        float me[3];
        w.playerSpace(me);
        check(w.targetAt(dog, false, q) && std::hypot(q[0] - me[0], q[1] - me[1]) < 5000, "en la emisora, la brújula señala a Three Dog");
    }
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
