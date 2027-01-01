// f3info testigos <Data>
//     El cartel del jugador agachado (HIDDEN, DETECTED, CAUTION, DANGER) en la tienda de Moira, frente a los testigos que
//     tendría un robo: nunca HIDDEN con alguien mirando.
#include "coop_player.h"

#include "world/actor.h"
#include "world/collision.h"
#include "world/combat.h"

int testigosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    const Record* room = esm.byEditorId("MegatonCratersideSupply");
    const Record* moira = esm.byEditorId("MoiraBrownRef");
    CellScene sc;
    if (!room || !moira || !buildCell(esm, gd, "MegatonCratersideSupply", sc, &err)) return std::printf("no está la tienda\n"), 1;
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    if (!p.start() || !p.go(room->formId)) return std::printf("no se llega\n"), 1;
    w.setScene(&sc, &cw);
    w.overrideLight(1);
    int bad = 0;
    const auto check = [&](bool ok, const std::string& what) { std::printf("  %s %s\n", ok ? "bien" : "MAL ", what.c_str()), bad += !ok; };
    float t = 0;
    PlayerCombatInput in;
    struct Seen { int label[4] = {0, 0, 0, 0}, stolen = 0, lied = 0; };  // ratos con testigos, y los que ponía HIDDEN
    const auto run = [&](float seconds) {
        Seen s;
        float lie = 0;
        for (float k = 0; k < seconds; k += 0.05f, t += 0.05f) {
            p.w->setPlayerPos(in.feet, 0), p.w->setPlayerSneaking(true);
            p.tick(0.05f);
            for (const Combatant& c : w.combatants())
                if (c.placement >= 0) sc.placements[size_t(c.placement)].hidden = !p.w->refEnabled(c.ref);
            w.setAnimTime(t), w.playerInput(in), w.tick(0.05f);
            for (const Combatant& c : w.combatants()) {
                if (c.off || c.placement < 0) continue;
                const Placement& pl = sc.placements[size_t(c.placement)];
                const int ri = pl.model >= 0 ? sc.modelRig[size_t(pl.model)] : -1;
                if (ri < 0) continue;
                std::vector<NifXform> world;
                if (!w.actorPose(&sc, c.placement, world)) rigWorld(sc.rigs[size_t(ri)], t, world);
                w.notePose(&sc, c.placement, world);
            }
            const bool watched = !p.cs.witnesses().empty();
            ++s.label[std::clamp(w.playerDetection(), 0, 3)], s.stolen += watched;
            lie = watched && w.playerDetection() == CombatWorld::kHidden ? lie + 0.05f : 0;
            s.lied += lie > 0.45f;  // lo que tarda en enterarse: dos vueltas de mirar
        }
        std::printf("       oculto %d, detectado %d, cuidado %d, peligro %d; con testigos %d\n", s.label[0], s.label[1], s.label[2], s.label[3], s.stolen);
        return s;
    };
    // Delante de quien sea, en el suelo que ve
    const auto stand = [&](uint32_t who, float far) {
        const Combatant* c = w.combatant(who);
        if (!c) return false;
        for (float turn = 0; turn < 1.5f; turn += 0.1f)
            for (float side : {1.0f, -1.0f}) {
                const float a = c->yaw + turn * side, x = c->pos[0] + std::sin(a) * far, y = c->pos[1] + std::cos(a) * far;
                float g;
                if (!cw.groundHeight(x, y, c->pos[2] + 60, c->pos[2] - 60, g)) continue;
                in.feet[0] = in.eye[0] = x, in.feet[1] = in.eye[1] = y, in.feet[2] = g, in.eye[2] = g + 70;
                if (w.canSee(*c, in.eye)) return true;
            }
        return false;
    };
    run(0.5f);
    check(stand(moira->formId, 120), "hay sitio delante de Moira");
    Seen s = run(8);
    check(s.stolen > 20, "agachado delante de ella, un robo tendría testigos");
    check(s.label[CombatWorld::kDetected] > 20 && !s.lied, "y el cartel dice DETECTED, no HIDDEN");
    check(!s.label[CombatWorld::kDanger] && !s.label[CombatWorld::kCaution], "sin enemigos, ni CAUTION ni DANGER");
    // Moira huye en vez de pelear: el mercenario de la tienda, que es quien ataca al ladrón
    uint32_t guard = 0;
    for (const Combatant& c : w.combatants())
        if (!c.off && c.ref != moira->formId && c.hasWeapon) guard = c.ref;
    check(guard && stand(guard, 120), "y delante del mercenario");
    p.cs.restoreAV(P, 16, 10000);
    w.startCombat(guard, P), s = run(3);
    check(s.label[CombatWorld::kDanger] > 20 && !s.lied, "si va a por él y lo ve, DANGER");
    for (const Combatant& c : w.combatants()) w.stopCombat(c.ref);
    in.feet[2] = in.eye[2] = -9000, in.eye[2] += 70;  // donde no lo ve nadie
    run(25), s = run(3);
    check(s.label[CombatWorld::kHidden] > 50 && !s.stolen, "donde no lo ve nadie, HIDDEN y sin testigos");
    std::printf("%d mal\n", bad);
    return bad ? 1 : 0;
}
