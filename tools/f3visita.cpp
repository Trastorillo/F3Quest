// Viajar a la partida de un amigo (world/friend_visit), sin gafas:
//   red visita prueba <Data>            partidas de verdad en este PC, sin avisar a la red: viajar desde el mapa, verse, ir detrás
//                                       del amigo, volver desde la pausa, y todo lo que puede ir mal
//   red visita quietos <Data> <celda>   con el combate de verdad: de visita nadie anda, pelea ni le hace daño al jugador
#include "coop_player.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/facegen.h"

// Primero la condición y luego el texto, que suele ser lo último que se ha dicho
#define CHECK(cond, what) do { const bool ok_ = (cond); check(ok_, what); } while (0)

namespace {

// Las caras son de todo el programa (FaceState): cada uno, con las suyas mientras le toca
struct Friend : Player {
    std::string faces;
    f3net::Pose pose;
    bool on = true, ready = true;
    int besides = 0;
    std::vector<uint8_t> home;   // la partida propia al irse
    Friend(const EsmFile& e, const QuestDb& db, const std::string& who) : Player(e, db, who) {
        cs.saves.save = [](const std::string&) {};  // que la línea exista
        help.visit().leaving = [this](const std::vector<uint8_t>& mine) { home = mine; };
        help.visit().beside = [this](const f3net::Pose& h) {
            const float at[3] = {h.eye[0] + 90, h.eye[1], h.feetZ};
            w->setPlayerPos(at, 0), ++besides;
        };
    }
    template <class F>
    auto as(F f) {
        FaceState::get().load(faces);
        struct Back { Friend& me; ~Back() { me.faces = FaceState::get().save(); } } back{*this};
        return f();
    }
    void step(double now, float dt) {
        if (!on) return;
        as([&] {
            tick(dt);
            float at[3];
            pose = {};
            pose.place = w->playerSpace(at);
            pose.eye[0] = at[0], pose.eye[1] = at[1], pose.eye[2] = at[2] + 120, pose.feetZ = at[2];
            pose.onGround = true;
            help.update(now, w.get(), ready, &pose);
        });
    }
    std::vector<uint8_t> save() { return as([&] { return w->saveGame(); }); }
    bool sees(const Friend& o) const {
        f3net::Pose p;
        return help.visit().friendPose(p) && std::hypot(p.eye[0] - o.pose.eye[0], p.eye[1] - o.pose.eye[1]) < 5;
    }
    uint32_t space() { float at[3]; return w->playerSpace(at); }
    bool line(const std::string& text) {
        cs.openPauseMenu();
        bool any = false;
        for (const MenuLine& l : cs.menus().screen().lines) any = any || l.text == text;
        cs.closeMenu();
        return any;
    }
    // Abrir el mapa del mundo y elegir esa línea
    bool map(const std::string& row) {
        CharacterMenus& m = cs.menus();
        w->openPipBoy();
        for (int i = 0; i < 4 && m.pipState().tab != PipState::kData; ++i) m.input(MenuInput::NextTab);
        for (int i = 0; i < 6 && m.pipState().sub != PipState::kWorldMap; ++i) m.input(MenuInput::Right);
        for (int i = 0; i < 90; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == row) return true;
            m.input(MenuInput::Down);
        }
        cs.closeMenu();
        return false;
    }
    std::string last() const { return told.empty() ? "" : told.back(); }
};

int test(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    auto F = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r) std::printf("  no está %s\n", edid);
        return r ? r->formId : 0u;
    };
    const uint32_t megaton = F("MegatonWorld"), wasteland = F("Wasteland"), supply = F("MegatonCratersideSupply"), lookout = F("DLC4Pointlookout");
    const uint32_t caps = F("Caps001"), quest = F("MS11");
    Friend a(esm, db, "Alice"), b(esm, db, "Bob"), c(esm, db, "Carol");
    for (Friend* p : {&a, &b, &c}) {
        if (!p->as([&] { return p->start(); })) { std::puts("no empieza la partida"); return 1; }
        p->baptize();
        p->cs.equipItem(P, F("PipBoy"), true, true);
    }
    const uint16_t pa = freePort();
    auto config = [&](uint16_t port) {
        Beacons::Config k;
        k.port = port, k.address = "127.0.0.1:" + std::to_string(pa), k.broadcast = false, k.data = 77;
        return k;
    };
    a.help.setup(config(pa), "0.9"), b.help.setup(config(0), "0.9"), c.help.setup(config(0), "0.9");
    double now = 100;
    auto run = [&](double time) {
        for (double end = now + time; now < end; now += 0.05) {
            a.step(now, 0.05f), b.step(now, 0.05f), c.step(now, 0.05f);
            nap(1);
        }
    };
    auto until = [&](double time, const std::function<bool()>& f) {
        const double from = now;
        while (now < from + time && !f()) run(0.05);
        return f();
    };
    auto away = [&] { return b.help.visit().away(); };
    auto offer = [&] {  // Alice pide ayuda y Bob la encuentra
        if (!a.help.net().raised()) a.pause(help_text::kSend);
        if (b.all().empty()) b.pause(help_text::kDetect);
        return until(5, [&] { return !b.all().empty() && b.help.net().found()[0].beacon.door; });
    };
    auto travel = [&] {
        const auto m = b.all();
        if (m.empty() || !b.map(m[0].onMap ? help_text::mark(m[0].name) : help_text::elsewhere(m[0].name))) return false;
        b.cs.menus().input(MenuInput::Accept), b.cs.menus().input(MenuInput::Accept);
        return true;
    };

    // Que se note de quién es cada mundo y cada personaje
    a.go(megaton);
    a.w->setQuestStage(quest, 10);
    a.cs.addItem(P, caps, 55, true), b.cs.addItem(P, caps, 777, true);
    run(0.5);
    uint32_t dead = 0;
    for (uint32_t id : a.w->actorsInPlayerCell())
        if (!dead && a.w->enabled(id) && !a.w->isEssential(id)) dead = id;
    a.w->combatHooks().kill(dead, P);
    run(0.5);
    const int bobCaps = b.cs.itemCount(P, caps), aliceCaps = a.cs.itemCount(P, caps), stageB = b.w->quests().getStage(quest);
    CHECK(dead && bobCaps != aliceCaps && a.w->quests().getStage(quest) != stageB, "dos partidas distintas: chapas, una misión y un muerto");

    std::puts("Viajar desde el mapa");
    CHECK(offer(), "Alice pide ayuda y Bob la encuentra");
    CharacterMenus& m = b.cs.menus();
    CHECK(b.map(help_text::mark("Alice")) && m.pipState().buttonA == "Travel", "en el mapa, sobre su baliza, el botón es Travel");
    m.input(MenuInput::Accept);
    CHECK(m.open() && m.pipState().buttonA == "Sure? Travel" && !b.help.visit().calling(), "pide confirmarlo, como el viaje rápido");
    m.input(MenuInput::Back);
    CHECK(m.open() && m.pipState().buttonA == "Travel", "B: no");
    m.input(MenuInput::Accept);
    const std::vector<uint8_t> before = b.save();
    b.told.clear(), a.told.clear();
    b.fullLoads = 0;
    m.input(MenuInput::Accept);
    CHECK(!m.open() && b.said(help_text::traveling("Alice")), "la segunda vez se va: " + b.last());
    const double t0 = now;
    CHECK(until(10, away), "llega");
    std::printf("     en %.2f s; su mundo ocupa %zu bytes\n", now - t0, a.save().size());
    CHECK(b.fullLoads == 1 && !b.home.empty(), "con una sola carga, y su partida guardada antes");
    CHECK(b.space() == megaton && b.said(help_text::arrived("Alice")), b.last());
    CHECK(until(3, [&] { return b.sees(a) && a.sees(b); }), "se ven el uno al otro, en su sitio");
    CHECK(a.said(help_text::here("Bob")) && b.besides == 1, "Alice se entera: " + a.last() + " Y Bob se pone a su lado");
    CHECK(b.w->quests().getStage(quest) == a.w->quests().getStage(quest) && b.w->isDead(dead), "el mundo es el de Alice: su misión y su muerto");
    CHECK(b.cs.itemCount(P, caps) == bobCaps && b.w->playerName() == "Bob", "y el personaje es el de Bob: sus chapas y su nombre");

    std::puts("De visita");
    CHECK(!b.w->canSave() && !b.w->fightingEnabled() && !b.w->activationEnabled(), "ni guarda, ni pelea, ni activa nada");
    CHECK(b.line(help_text::kBack) && !b.line("SAVE GAME") && !b.line(help_text::kSend) && !b.line(help_text::kDetect), "en la pausa, BACK TO MY OWN BUSINESS, y nada de guardar ni de balizas");
    CHECK(a.line(help_text::kBack) && a.line("SAVE GAME") && !a.line(help_text::kRemove), "Alice también la tiene, y sigue pudiendo guardar");
    {
        std::vector<uint32_t> stuck;
        std::vector<std::array<float, 3>> at;
        for (uint32_t id : b.w->actorsInPlayerCell())
            if (std::array<float, 3> p; b.w->refPos(id, p.data())) stuck.push_back(id), at.push_back(p);
        const int stage = b.w->quests().getStage(quest);
        b.w->setQuestStage(quest, 100), b.w->combatHooks().startCombat(stuck.empty() ? 0 : stuck[0], P);
        run(5);
        float moved = 0;
        for (size_t i = 0; i < stuck.size(); ++i) {
            float p[3];
            b.w->refPos(stuck[i], p);
            moved = std::max(moved, std::hypot(p[0] - at[i][0], p[1] - at[i][1]));
        }
        CHECK(!stuck.empty() && moved < 1 && b.w->quests().getStage(quest) == stage && !b.w->combatHooks().isInCombat(stuck[0]),
              "el mundo se queda como estaba al llegar (" + std::to_string(stuck.size()) + " personajes quietos)");
    }
    CHECK(!contains(a.save(), "Bob"), "en la partida de Alice no queda nada de Bob");
    a.go(supply);
    CHECK(until(3, [&] { return b.space() == supply && b.sees(a); }) && b.movedTo == supply && b.fullLoads == 1, "Alice entra en una tienda y Bob va detrás");
    a.go(lookout);
    CHECK(until(3, [&] { return b.space() == lookout && b.sees(a); }), "se va a Point Lookout, y Bob con ella");
    a.go(wasteland);
    CHECK(until(3, [&] { return b.space() == wasteland && b.sees(a); }), "y al Yermo");
    {
        float at[3];
        a.w->playerSpace(at);
        at[0] += 30000;
        a.w->setPlayerPos(at, 0);
        CHECK(until(4, [&] { return b.sees(a) && std::hypot(a.pose.eye[0] - b.pose.eye[0], a.pose.eye[1] - b.pose.eye[1]) < 200; }), "un viaje rápido de Alice en el mismo mundo: Bob, con ella");
    }
    c.pause(help_text::kDetect);
    run(2);
    c.told.clear();
    if (!c.all().empty()) c.help.travelTo(c.all()[0].id);
    CHECK(c.said(help_text::closed("Alice")) && !c.help.visit().busy(), "a Carol, mientras, no la deja: " + c.last());

    std::puts("Volver");
    b.told.clear(), a.told.clear();
    b.fullLoads = 0;
    CHECK(b.pause(help_text::kBack), "BACK TO MY OWN BUSINESS");
    CHECK(until(2, [&] { return !away(); }) && b.said(help_text::kHome) && b.fullLoads == 1 && b.space() == supply, b.last());
    {
        Friend d(esm, db, "Dan");
        d.as([&] { return d.w->loadGame(b.home, &err); });
        const std::vector<uint8_t> clean = d.save();
        // Bob ha seguido 1 fotograma: se compara recién cargada
        b.as([&] { return b.w->loadGame(b.home, &err); });
        CHECK(!body(b.home).empty() && body(b.save()) == body(clean) && body(clean) == body(b.home) && body(before).size() == body(b.home).size(), "su partida es la misma, byte a byte");
    }
    CHECK(b.cs.itemCount(P, caps) == bobCaps && b.w->quests().getStage(quest) == stageB && !b.w->isDead(dead) && b.w->canSave() && b.w->fightingEnabled(), "con lo suyo, y todo otra vez en marcha");
    run(1);
    CHECK(a.said(help_text::left("Bob")) && !a.help.net().raised() && !a.help.visit().busy(), "Alice se entera, y su baliza se quita: " + a.last());

    std::puts("Entrar cuando Alice está ocupada");
    a.go(supply);
    run(1.2);
    CHECK(offer(), "Alice vuelve a pedir ayuda");
    a.w->openPipBoy();
    b.told.clear();
    b.home.clear();
    CHECK(offer() && travel(), "Bob viaja con el Pip-Boy de Alice abierto");
    run(3);
    CHECK(!away() && b.said(help_text::waiting("Alice")) && b.home.empty() && b.w->canSave(), "espera en su partida: " + b.last());
    a.cs.closeMenu();
    CHECK(until(3, away) && b.space() == supply, "lo cierra y entra, directo al interior");
    run(1);
    b.told.clear();
    CHECK(a.pause(help_text::kBack) && !a.help.net().raised() && !a.help.visit().busy(), "Alice elige BACK TO MY OWN BUSINESS: fin de la baliza");
    CHECK(until(2, [&] { return !away(); }) && b.said(help_text::ended("Alice")) && b.cs.itemCount(P, caps) == bobCaps && !b.w->visiting(), "y Bob vuelve a su partida: " + b.told.front());

    std::puts("Cortes");
    run(1);
    CHECK(offer() && travel() && until(5, away), "otra vez dentro");
    run(1);
    b.told.clear();
    a.on = false;
    run(8);
    CHECK(away(), "8 s sin wifi no lo echan");
    a.on = true;
    run(2);
    const bool again = b.sees(a);
    a.on = false;
    CHECK(again && until(12, [&] { return !away(); }) && b.said(help_text::cut("Alice")), "a los 10 s, sí: " + b.last());
    a.on = true;
    a.told.clear();
    run(2);
    CHECK(!a.help.visit().together() && a.help.net().raised(), "Alice sigue sola, con su baliza");
    CHECK(offer() && travel() && until(5, away), "y se puede volver a entrar");
    run(1);
    a.told.clear();
    b.on = false;
    CHECK(until(12, [&] { return !a.help.visit().together(); }) && a.said(help_text::dropped("Bob")), "si es Bob el que se pierde: " + a.last());
    b.on = true;
    CHECK(until(12, [&] { return !away(); }) && !b.w->visiting(), "y a la vuelta está en su partida");
    run(1);
    CHECK(offer() && travel() && until(5, away), "dentro otra vez");
    run(1);
    b.told.clear();
    {
        const std::vector<uint8_t> save = a.save();
        a.as([&] { return a.w->loadGame(save, &err); });
        CHECK(until(3, [&] { return !away(); }) && b.said(help_text::ended("Alice")), "Alice carga otra partida: Bob vuelve a la suya");
    }

    std::puts("Lo que no se puede");
    run(1);
    CHECK(offer(), "Alice pide ayuda otra vez");
    uint32_t foe = 0;
    for (uint32_t id : b.w->actorsInPlayerCell())
        if (!foe && b.w->enabled(id)) foe = id;
    b.w->combatHooks().startCombat(foe, P);
    b.told.clear();
    b.map(help_text::mark("Alice"));
    b.cs.takeNotices();
    m.input(MenuInput::Accept);
    for (const std::string& s : b.cs.takeNotices()) b.told.push_back(s);
    CHECK(foe && m.pipState().buttonA == "Travel" && b.last().find("enemies") != std::string::npos, "con enemigos cerca: " + b.last());
    b.cs.closeMenu();
    b.w->combatHooks().stopCombat(foe);
    a.go(lookout);
    run(1.5);
    CHECK(b.all().size() == 1 && !b.all()[0].onMap, "Alice, en Point Lookout: no sale en el mapa de Bob");
    CHECK(b.map(help_text::elsewhere("Alice")) && m.pipState().highlight == help_text::elsewhere("Alice") && m.pipState().buttonA == "Travel", "pero sí en la lista: " + m.pipState().highlight);
    m.input(MenuInput::Accept), m.input(MenuInput::Accept);
    CHECK(until(5, away) && b.space() == lookout, "y se viaja igual");
    b.pause(help_text::kBack);
    until(2, [&] { return !away(); });
    run(1);
    b.told.clear();
    CHECK(offer() && travel(), "la última: Alice cierra el juego mientras Bob llama");
    a.on = false;
    CHECK(until(15, [&] { return !b.help.visit().calling(); }) && !away() && b.said(help_text::noAnswer("Alice")) && b.w->canSave(), "y se queda en su partida: " + b.last());
    {
        // Un mundo estropeado o de otros datos: se queda en su partida
        const std::vector<uint8_t> own = b.save();
        std::vector<uint8_t> theirs = a.save(), bad = theirs;
        bad[bad.size() / 2] ^= 0x40;
        const bool no = b.as([&] { return b.w->visitGame(own, bad, &err); });
        std::vector<uint8_t> cut(theirs.begin(), theirs.begin() + long(theirs.size() / 2));
        const bool no2 = b.as([&] { return b.w->visitGame(own, cut, &err); });
        CHECK(!no && !no2 && !b.w->visiting() && body(b.save()) == body(own), "un mundo que llega mal no toca nada: " + err);
    }
    for (Friend* p : {&a, &b, &c}) p->help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int still(const std::string& dir, const std::string& cell) {
    EsmFile esm;
    GameData gd;
    std::string err;
    CellScene sc;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, cell, sc, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CharacterSystem cs(esm);
    cs.load(&err);
    auto fight = [&](bool frozen) {
        CombatWorld w(esm, gd);
        w.attach(nullptr, nullptr, &cs);
        cs.restoreAV(P, 16, 1e6);
        int dead = 0;
        w.onPlayerDeath = [&] { ++dead; };
        w.setFrozen(frozen);
        if (const Record* pf = esm.byEditorId("PlayerFaction")) w.addToFaction(P, pf->formId, 0);
        w.setScene(&sc, &cw);
        PlayerCombatInput in;
        for (const Combatant& x : w.combatants())
            if (!x.off) { std::memcpy(in.feet, x.pos, sizeof in.feet); in.feet[0] += 100; break; }
        std::memcpy(in.eye, in.feet, sizeof in.eye);
        in.eye[2] += 120;
        std::vector<std::array<float, 3>> at;
        for (const Combatant& x : w.combatants()) at.push_back({x.pos[0], x.pos[1], x.pos[2]});
        int moved = 0, fighting = 0;
        for (int i = 0; i < 72 * 10; ++i) {
            w.playerInput(in), w.tick(1 / 72.0f);
            int n = 0;
            for (const Combatant& x : w.combatants()) n += w.isInCombat(x.ref);
            fighting = std::max(fighting, n);
        }
        w.damagePlayer(5000, 0, 0);
        w.tick(1 / 72.0f);
        size_t i = 0;
        for (const Combatant& x : w.combatants()) moved += std::hypot(x.pos[0] - at[i][0], x.pos[1] - at[i][1]) > 1, ++i;
        std::printf("  %s: %zu personajes, %d se han movido, %d pelean; el jugador%s\n", frozen ? "de visita" : "en la suya", at.size(), moved, fighting, dead ? ", muerto" : " sigue vivo");
        return std::array<int, 3>{moved, fighting, dead};
    };
    const auto live = fight(false), frozen = fight(true);
    CHECK(live[1] > 0 && live[2] > 0, "en la partida propia pelean y se muere");
    CHECK(!frozen[0] && !frozen[1] && !frozen[2], "de visita, no");
    // Un muerto de la partida del amigo, tendido donde cayó
    CombatWorld mine(esm, gd), visit(esm, gd);
    mine.attach(nullptr, nullptr, &cs), visit.attach(nullptr, nullptr, &cs);
    mine.setScene(&sc, &cw);
    uint32_t ref = 0;
    for (const Combatant& x : mine.combatants())
        if (!ref && !x.off && !x.creature) ref = x.ref;
    mine.kill(ref, P);
    for (int i = 0; i < 72 * 12; ++i) mine.tick(1 / 72.0f);
    SaveWriter out;
    mine.save(out);
    mine.setScene(nullptr, nullptr);
    SaveReader in(out.out.data(), out.out.size());
    const bool ok = visit.load(in);
    visit.setFrozen(true);
    visit.setScene(&sc, &cw);
    for (int i = 0; i < 72; ++i) visit.tick(1 / 72.0f);
    float was[3] = {0, 0, 0}, is[3] = {0, 0, 0};
    if (const Combatant* y = visit.combatant(ref); y && y->ragdoll) y->ragdoll->rootPos(is);
    CombatWorld again(esm, gd);  // la misma, cargada sin estar de visita
    again.attach(nullptr, nullptr, &cs);
    SaveReader in2(out.out.data(), out.out.size());
    again.load(in2), again.setScene(&sc, &cw);
    for (int i = 0; i < 72; ++i) again.tick(1 / 72.0f);
    if (const Combatant* z = again.combatant(ref); z && z->ragdoll) z->ragdoll->rootPos(was);
    CHECK(ok && visit.isDead(ref) && is[2] != 0 && std::hypot(is[0] - was[0], is[1] - was[1], is[2] - was[2]) < 0.5f, "y un muerto está tendido donde cayó");
    return failures ? 1 : 0;
}

}  // namespace

int visitaCommand(int argc, char** argv) {
    const std::string mode = argc > 3 ? argv[3] : "";
    if (mode == "prueba" && argc > 4) return test(argv[4]);
    if (mode == "quietos" && argc > 5) return still(argv[4], argv[5]);
    return 2;
}
