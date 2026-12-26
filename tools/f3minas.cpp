// f3info minas <Data> [celda] [log]
// Las minas, con el mundo, el personaje y el combate de verdad: las que son un arma en una mesa (la de la tienda de Moira) no
// saltan; las armadas (PGRE; por omisión, las de los Archivos Nacionales) saltan al acercarse y se desactivan con A; y la que
// pone el jugador se recoge y va en la partida guardada.
#include "coop_player.h"

#include "world/collision.h"
#include "world/combat.h"
#include "world/exterior.h"

#define CHECK(cond, what) do { const bool ok_ = (cond); check(ok_, what); } while (0)

namespace {

struct Place {
    CellScene sc;
    CollisionWorld cw;
    CombatWorld w;
    Player p;
    PlayerCombatInput in;
    std::string err;
    Place(const EsmFile& esm, const GameData& gd, const QuestDb& db) : w(esm, gd), p(esm, db, "Alice") {}
    bool open(const EsmFile& esm, const GameData& gd, const std::string& cell, bool log) {
        const Record* c = esm.byEditorId(cell);
        if (!c || !buildCell(esm, gd, cell, sc, &err)) return false;
        cw.build(sc);
        placeActorsOnGround(sc, cw);
        GameHooks h;
        h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
        p.w->setHooks(h);
        if (!p.start() || !p.go(c->formId)) return false;
        w.setScene(&sc, &cw);
        if (log) w.log = [](const std::string& m) { std::printf("      %s\n", m.c_str()); };
        p.cs.setAV(P, av::Health, 100000), p.cs.restoreAV(P, av::Health, 1e6);
        return true;
    }
    void stand(const float at[3], float away = 0) {
        std::memcpy(in.feet, at, sizeof in.feet), in.feet[0] += away;
        std::memcpy(in.eye, in.feet, sizeof in.eye), in.eye[2] += 120;
        in.aim[1] = 1, in.look[1] = 1;
    }
    void step(float time) {
        for (float t = 0; t < time; t += 0.014f) w.playerInput(in), p.tick(0.014f);
        // Lo que hace la vista con lo que apaga el mundo
        for (Placement& x : sc.placements)
            if (x.refId && !x.actor && !p.w->enabled(x.refId)) x.hidden = true;
    }
    int has(uint32_t form) { return p.cs.itemCount(P, form); }
};

}  // namespace

int minasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2], cell = argc > 3 ? argv[3] : "NtnlArchives01";
    const bool log = argc > 4;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err) || !openGameData(esm, dir, gd, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    auto F = [&](const char* edid) { const Record* r = esm.byEditorId(edid); return r ? r->formId : 0u; };

    std::puts("== la de la tienda de Moira");
    {
        Place s(esm, gd, db);
        if (!s.open(esm, gd, "MegatonCratersideSupply", log)) return std::fprintf(stderr, "error: %s\n", s.err.c_str()), 1;
        constexpr uint32_t kMine = 0x785BB;
        float at[3] = {0, 0, 0};
        CHECK(s.p.w->refPos(kMine, at) && s.p.w->refBase(kMine) == F("WeapMineBottlecap"), "es una Bottlecap Mine");
        CHECK(s.w.mines().empty(), "no está armada");
        s.stand(at);
        s.step(4);
        CHECK(s.w.explosions() == 0, "pegado a ella cuatro segundos, y no explota");
        CHECK(s.p.w->useText(kMine).rfind("Take ", 0) == 0, "se coge, como lo demás");
        const int before = s.has(F("WeapMineBottlecap"));
        s.p.w->activate(kMine);
        s.step(1);
        CHECK(s.has(F("WeapMineBottlecap")) == before + 1 && !s.p.w->enabled(kMine), "y al cogerla, a la mochila");
    }

    std::printf("== las armadas (%s)\n", cell.c_str());
    Place s(esm, gd, db);
    if (!s.open(esm, gd, cell, log)) return std::fprintf(stderr, "error: %s\n", s.err.c_str()), 1;
    for (const Combatant& c : s.w.combatants()) s.w.setRestrained(c.ref, true);
    std::vector<CombatWorld::Mine> all;
    for (const auto& m : s.w.mines()) if (s.p.w->enabled(m.ref)) all.push_back(m);
    std::printf("    %zu minas\n", all.size());
    CHECK(all.size() >= 2, "hay minas armadas");
    if (all.size() < 2) return 1;
    // Una que no tenga otra al lado
    auto gap = [&](const CombatWorld::Mine& m) {
        float d = 1e9f;
        for (const auto& o : all) if (o.ref != m.ref) d = std::min(d, std::hypot(o.pos[0] - m.pos[0], o.pos[1] - m.pos[1]));
        return d;
    };
    std::sort(all.begin(), all.end(), [&](const auto& a, const auto& b) { return gap(a) > gap(b); });
    auto live = [&](uint32_t ref) { return std::any_of(s.w.mines().begin(), s.w.mines().end(), [&](const auto& m) { return m.ref == ref && !m.off; }); };
    const uint32_t one = all[0].ref, item = all[0].weapon.formId;
    CHECK(s.p.w->useText(one) .rfind("Disarm ", 0) == 0, "al mirarla: " + s.p.w->useText(one));
    s.stand(all[0].pos, 60);
    s.step(0.1f);
    CHECK(live(one) && s.w.explosions() == 0, "al acercarse, pita y aún no explota");
    const auto usable = s.p.w->usables();
    CHECK(std::count(usable.begin(), usable.end(), one) == 1, "se puede usar");
    const int had = s.has(item);
    const int booms = s.w.explosions();
    s.p.w->activate(one);
    s.step(5);
    CHECK(!live(one) && s.w.explosions() == booms && s.has(item) == had + 1, "con A se desactiva, no explota, y a la mochila");

    const uint32_t two = all[1].ref;
    auto wait = [&](double skill, const CombatWorld::Mine& m) {
        s.p.cs.setAV(P, av::Explosives, skill);
        s.stand(m.pos, 60);
        const int was = s.w.explosions();
        float t = 0;
        for (; t < 6 && s.w.explosions() == was; t += 0.05f) s.step(0.05f);
        return t;
    };
    const float quick = wait(5, all[1]);
    std::printf("    con Explosives 5 tarda %.1f s\n", quick);
    CHECK(quick < 2 && !s.p.w->enabled(two), "si no, explota, y no vuelve a estar");
    if (all.size() > 2 && live(all[2].ref)) {
        const float slow = wait(100, all[2]);
        std::printf("    con Explosives 100, %.1f s\n", slow);
        CHECK(slow > quick + 1, "con más Explosives da más tiempo");
    }

    std::puts("== al aire libre");
    {
        Worldspace ws;
        LandTextures tex(esm, gd);
        ExteriorCell field;
        int armed = 0;
        const Record* r = esm.byFormId(0x52474);
        float at[3];
        if (r && ws.open(esm, "Wasteland", &err) && s.p.w->refPos(r->formId, at) &&
            buildExteriorCell(esm, gd, ws, tex, int(std::floor(at[0] / 4096)), int(std::floor(at[1] / 4096)), true, field, &err))
            for (const Placement& p : field.scene.placements)
                if (const Record* m = p.refId ? esm.byFormId(p.refId) : nullptr) armed += m->type == fourcc("PGRE");
        std::printf("    %d en una celda de Minefield\n", armed);
        CHECK(armed > 0, "también se montan");
    }

    std::puts("== la del jugador");
    s.p.cs.addItem(P, item, 1, true);
    s.w.equipPlayerWeapon(item);
    const int with = s.has(item);
    s.in.trigger = 0;
    s.step(1);
    s.in.trigger = 1;
    s.step(0.1f);
    s.in.trigger = 0;
    uint32_t own = 0;
    for (const auto& m : s.w.mines()) if (m.owner == P && !m.off) own = m.ref;
    CHECK(own && s.has(item) == with - 1, "la pone");
    const int was = s.w.explosions();
    s.step(4);
    CHECK(s.w.explosions() == was && live(own), "y no salta con quien la ha puesto");
    std::string why;
    const std::vector<uint8_t> save = s.p.w->saveGame();
    CHECK(s.p.w->loadGame(save, &why), "se guarda y se carga");
    CHECK(s.p.w->enabled(own) && !s.p.w->enabled(one) && !s.p.w->enabled(two), "la suya sigue, y las otras dos no vuelven");
    s.p.w->cellReady(true);
    s.p.w->activate(own);
    s.step(0.5f);
    CHECK(s.has(item) == with && !live(own), "con A la recoge");
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
