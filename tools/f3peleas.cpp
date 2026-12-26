// f3info peleas <Data> [log]
// La pelea a puñetazos con los Tunnel Snakes en el pasillo del examen (CG03), con sus guiones: al primer golpe se enfadan los
// tres, devuelven los golpes, y al que baja a la mitad (o si baja el jugador) se acaba y dejan en paz a Amata.
#include "coop_player.h"

#include "world/collision.h"
#include "world/combat.h"

#define CHECK(cond, what) do { const bool ok_ = (cond); check(ok_, what); } while (0)

int peleasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    CellScene sc;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    auto F = [&](const char* e) { const Record* r = esm.byEditorId(e); return r ? r->formId : 0u; };
    const uint32_t butch = F("CG03ButchREF"), quest = F("CG03");
    const Record* cell = butch ? esm.cellOf(*esm.byFormId(butch)) : nullptr;
    if (!cell || !buildCell(esm, gd, esm.editorId(*cell), sc, &err)) return std::fprintf(stderr, "sin celda: %s\n", err.c_str()), 1;
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    if (argc > 3) w.log = [](const std::string& m) { std::printf("      %s\n", m.c_str()); };
    if (!p.w->newGame(esm.editorId(*cell), "CG03")) return std::fprintf(stderr, "no empieza\n"), 1;
    // Lo que hace la vista con los que encienden y apagan los guiones
    auto show = [&] { for (Placement& x : sc.placements) if (x.actor) x.hidden = x.disabled = !p.w->enabled(x.refId); };
    show();
    w.setScene(&sc, &cw);
    p.w->cellReady(true);
    auto idle = [&](float s) {
        for (float t = 0; t < s; t += 0.05f) {
            p.tick(0.05f);
            if (p.w->menuOpen()) p.w->pressButton(0);
            show();
        }
    };
    idle(2);
    auto snake = [&] { return p.w->quests().getRemoteVar(quest, 21); };  // CG03.HitSnake
    p.w->quests().setStage(quest, 5);  // aparecen todos
    idle(1);
    p.w->quests().setStage(quest, 10);
    idle(1);
    CHECK(p.w->fightingEnabled(), "en el pasillo se puede pelear");
    Combatant* c = w.combatant(butch);
    CHECK(c && !c->off && c->state != Combatant::kDead, "Butch está y se le puede pegar");
    if (!c) return 1;
    if (argc > 3) {
        std::printf("    off %d estado %d, activado %d, celda %08X (jugador %08X)\n", c->off, int(c->state), p.w->enabled(butch), p.w->refCell(butch), p.w->playerCell());
        const Record* r = esm.byFormId(butch);
        std::vector<SubRecord> subs; std::vector<uint8_t> scratch;
        esm.subRecords(*r, subs, scratch);
        for (const SubRecord& s : subs) if (s.type == fourcc("XESP")) std::printf("    padre %s\n", esm.editorId(*esm.byFormId(s.data[0] | s.data[1] << 8 | s.data[2] << 16 | uint32_t(s.data[3]) << 24)).c_str());
    }
    std::printf("    Butch: %.0f de salud; el jugador, %.0f\n", c->health, p.cs.getAV(P, av::Health));

    PlayerCombatInput in;
    float to[2] = {0, 1};
    auto stand = [&] {  // delante de él
        c = w.combatant(butch);
        const float a = c->yaw;
        to[0] = -std::sin(a), to[1] = -std::cos(a);
        in.feet[0] = c->pos[0] - to[0] * 55, in.feet[1] = c->pos[1] - to[1] * 55, in.feet[2] = c->pos[2];
        std::memcpy(in.eye, in.feet, sizeof in.eye), in.eye[2] += 115;
        in.look[0] = in.aim[0] = to[0], in.look[1] = in.aim[1] = to[1];
        in.fight = true;
    };
    auto punch = [&](int hand) {
        stand();
        in.fistPose[0] = in.fistPose[1] = true;
        const float was = w.combatant(butch)->health;
        for (float t = 0; t < 0.5f; t += 0.014f) {
            for (int k = 0; k < 2; ++k) {
                const float r = k == hand ? 20 + 40 * std::clamp((t - 0.2f) / 0.14f, 0.0f, 1.0f) : 20.0f, off = k == hand ? 0.0f : k ? 12.0f : -12.0f;
                in.fist[k][0] = in.feet[0] + to[0] * r + to[1] * off, in.fist[k][1] = in.feet[1] + to[1] * r - to[0] * off;
                in.fist[k][2] = c->pos[2] + 80;
            }
            const bool pull = t > 0.1f && t < 0.45f;
            in.trigger = hand == 1 && pull ? 1.0f : 0.0f, in.vats = hand == 0 && pull;
            w.playerInput(in), p.tick(0.014f);
        }
        in.trigger = 0, in.vats = false;
        return was - w.combatant(butch)->health;
    };
    const float first = punch(1);
    idle(0.3f);
    std::printf("    el primero quita %.2f; HitSnake %.0f\n", first, snake());
    CHECK(first > 0, "el puñetazo le da");
    CHECK(snake() >= 1, "y los Tunnel Snakes se dan cuenta");
    int angry = 0;
    for (const char* n : {"CG03ButchREF", "CG03WallyMackREF", "CG03PaulHannonREF"}) angry += w.isInCombat(F(n));
    CHECK(angry == 3, "se ponen a pelear los tres (" + std::to_string(angry) + ")");
    int n = 1;
    for (; n < 200 && !p.w->quests().stageDone(quest, 30); ++n) punch(n & 1);
    std::printf("    %d golpes; el jugador acaba con %.0f\n", n, p.cs.getAV(P, av::Health));
    CHECK(p.w->quests().stageDone(quest, 30), "la pelea se acaba y dejan en paz a Amata");
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
