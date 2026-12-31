// f3info anchorage <Data> [--detalle]
//     Los soldados de la simulación de Anchorage. Todos los del mapa, con su bando, aunque lo saquen de una plantilla que sale de
//     otra: ninguno se enfrenta a los suyos. Y en el depósito, muertos de verdad: se deshacen con su efecto, no se dejan registrar
//     y a los tres segundos no están. Los dispensadores, usados dos veces, siguen en su sitio.
#include "coop_player.h"

#include <set>

#include "world/actor.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/door_anim.h"
#include "world/leveled.h"
#include "world/magic_shader.h"

namespace {
struct Watcher : Player {
    using Player::Player;
    MagicShaders magic;
    std::set<uint32_t> shaded;
    void magicShader(uint32_t ref, uint32_t efsh, bool on, float seconds) override {
        if (on) magic.play(esm, ref, efsh, seconds), shaded.insert(ref);
        else magic.stop(ref, efsh);
    }
};
}  // namespace

int anchorageCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const bool verbose = argc > 3 && !std::strcmp(argv[3], "--detalle");
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    const Record* army = esm.byEditorId("DLC02CombatChineseFaction");
    const Record* ended = esm.byEditorId("DLC02ChineseEndBattleFaction");  // los del final, que ya se han rendido
    const Record* depot = esm.byEditorId("DLC02ChimeraDepot");
    const Record* dump = esm.byEditorId("DLC02CorpseDump");
    if (!army || !depot || !dump) return std::printf("no está Operation Anchorage\n"), 1;

    // En el depósito, uno a uno, con un jugador que empieza y con otro que ya lleva mucho
    for (int level : {1, 20}) {
    restoreSpawns({});
    setLeveledPlayerLevel(level);
    Watcher p(esm, db, "Alice");
    CollisionWorld cw;
    CellScene sc;
    CombatWorld combat(esm, gd);
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &combat;
    p.w->setHooks(h);
    for (int i = 0; i < 400 && p.cs.level(P) < level; ++i) p.cs.rewardXP(100);
    while (p.cs.levelUpPending()) p.cs.levelUp({}, 0);
    if (!p.start()) return std::printf("no empieza\n"), 1;
    if (!buildCell(esm, gd, "DLC02ChimeraDepot", sc, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    if (!p.go(depot->formId)) return std::printf("no se llega\n"), 1;
    combat.setScene(&sc, &cw);
    if (verbose) combat.log = [](const std::string& s) { std::printf("      %s\n", s.c_str()); };
    const auto run = [&](float s) {
        for (float t = 0; t < s; t += 0.05f) {
            p.cs.restoreAV(P, 16, 10000);
            for (const Combatant& c : combat.combatants()) if (combat.isInCombat(c.ref)) combat.stopCombat(c.ref);
            p.tick(0.05f), p.magic.update(0.05f);
        }
    };
    run(3);
    int dead = 0;
    std::vector<uint32_t> here;
    for (const Combatant& c : combat.combatants())
        if (!c.creature && p.w->enabled(c.ref) && p.w->factionRank(c.ref, army->formId) >= 0 && !combat.isDead(c.ref)) here.push_back(c.ref);
    for (uint32_t id : here) {
        combat.kill(id, P);
        run(0.2f);
        if (!combat.isDead(id)) { check(false, "muere"); continue; }
        ++dead;
        MagicLook at[4];
        bool on[4];
        on[0] = p.magic.look(id, at[0]);
        const bool menus = p.cs.menus().open();
        p.w->activate(id);
        const bool looted = p.cs.menus().open() != menus || p.w->menuOpen();
        run(0.8f), on[1] = p.magic.look(id, at[1]);
        run(0.8f), on[2] = p.magic.look(id, at[2]);
        run(0.6f), on[3] = p.magic.look(id, at[3]);
        const bool there = p.w->refCell(id) == depot->formId;
        run(0.8f);
        const std::string who = esm.editorId(*esm.byFormId(p.w->refBase(id)));
        check(!looted, who + ": no se deja registrar");
        check(on[0] && on[1] && at[1].fill > 0.6f && at[1].edge > 0.6f && at[1].hole < 0.8f && at[1].hole > at[2].hole, who + ": se enciende y se deshace");
        check(!on[3] || at[3].hole < 0.25f, who + ": no reaparece antes de irse");
        check(there && p.w->refCell(id) == dump->formId, who + ": y se va");
        if (verbose) std::printf("      agujeros %.2f %.2f %.2f %.2f, relleno %.2f %.2f\n", double(at[0].hole), double(at[1].hole), double(at[2].hole), double(at[3].hole), double(at[1].fill), double(at[3].fill));
    }
    check(dead >= 3, "nivel " + std::to_string(level) + ": han caído " + std::to_string(dead));
    }

    StatsDb stats;
    stats.load(esm);
    // De las listas sale uno u otro según el nivel del jugador, y con cada uno la cadena de plantillas es más o menos larga
    for (int level : {1, 4, 8, 12, 16, 20, 30}) {
        restoreSpawns({});
        setLeveledPlayerLevel(level);
        Watcher q(esm, db, "Alice");
        std::map<uint32_t, std::vector<uint32_t>> places;
        std::map<uint32_t, bool> fierce;  // también ataca a los neutrales
        std::map<std::string, int> odd;
        int soldiers = 0, enemies = 0, mute = 0, neutral = 0;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("ACHR")) continue;
            const Record* cell = esm.cellOf(r);
            const uint32_t world = cell ? esm.worldOf(*cell) : 0;
            const Record* place = world ? esm.byFormId(world) : cell;
            if (!place || esm.editorId(*place).rfind("DLC02", 0)) continue;
            const std::string kind = esm.editorId(*esm.byFormId(q.w->refBase(r.formId)));
            if (kind.find("Chinese") == std::string::npos && kind.find("chinese") == std::string::npos && kind.find("Dragoon") == std::string::npos) continue;
            if (kind.find("American") != std::string::npos) continue;
            ++soldiers;
            if (!q.w->hasActivate(r.formId)) ++mute, ++odd["sin guion: " + kind];
            if (q.w->factionRank(r.formId, army->formId) < 0) {  // los que esperan escondidos, de otro bando hasta que salen
                if (kind.find("Ambush") != std::string::npos || (ended && q.w->factionRank(r.formId, ended->formId) >= 0)) ++neutral;
                else ++enemies, ++odd["sin bando: " + kind];
                continue;
            }
            places[place->formId].push_back(r.formId);
            LeveledScope scope(r.formId);
            ActorBase base;
            fierce[r.formId] = stats.actorBase(q.w->refBase(r.formId), base) && base.aggression >= 2;
        }
        for (const auto& [place, who] : places)
            for (uint32_t x : who)
                for (uint32_t y : who)
                    if (const int r = x != y ? q.w->reaction(x, y) : 2; r == 1 || (r == 0 && fierce[x])) ++enemies, ++odd["enemigo de los suyos: " + esm.editorId(*esm.byFormId(q.w->refBase(x)))];
        if (verbose || enemies || mute) for (const auto& [k, n] : odd) std::printf("    %3d %s\n", n, k.c_str());
        check(soldiers >= 150 && !enemies, "nivel " + std::to_string(level) + ": " + std::to_string(soldiers) + " soldados, todos de los suyos (" + std::to_string(enemies) + "; escondidos, " + std::to_string(neutral) + ")");
        check(mute <= 4, "nivel " + std::to_string(level) + ": llevan su guion (sin él, " + std::to_string(mute) + ")");
    }

    Player p(esm, db, "Alice");
    // Los dispensadores: ninguna referencia se esconde por usarla
    int used = 0, gone = 0;
    std::set<std::string> rooms;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR")) continue;
        const Record* base = esm.byFormId(p.w->refBase(r.formId));
        if (!base || base->type != fourcc("ACTI")) continue;
        const std::string kind = esm.editorId(*base);
        if (kind.rfind("DLCAnchAmmoDispenser", 0) && kind.rfind("DLC02HealthDispenser", 0) && kind != "DLC02AmmoBox" && kind != "DLC02HealthKit") continue;
        const Record* cell = esm.cellOf(r);
        if (!cell || esm.worldOf(*cell) || !rooms.insert(esm.editorId(*cell) + kind).second) continue;
        CellScene s;
        if (!buildCell(esm, gd, esm.editorId(*cell), s, &err)) continue;
        CollisionWorld c;
        c.build(s);
        DoorAnimator doors;
        for (size_t i = 0; i < s.placements.size(); ++i)
            if (s.placements[i].refId == r.formId)
                for (bool open : {true, false, true}) doors.setOpen(s, c, int(i), open), gone += s.placements[i].hidden, ++used;
    }
    std::printf("%d usos de dispensadores en %zu sitios\n", used, rooms.size());
    check(used > 0 && !gone, "los dispensadores no desaparecen al usarlos");
    std::printf("%d fallos\n", failures);
    return failures ? 1 : 0;
}
