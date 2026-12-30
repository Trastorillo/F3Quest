// f3info refugio <Data> [log]
// La huida del Refugio (CG04), con el mundo, los guiones y el combate de verdad: las cucarachas y los guardias atacan al
// jugador que tienen delante, le quitan salud y acaban con él si no hace nada.
#include "coop_player.h"

#include "world/collision.h"
#include "world/combat.h"

#define CHECK(cond, what) do { const bool ok_ = (cond); check(ok_, what); } while (0)

int refugioCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    const bool log = argc > 3;
    auto F = [&](const std::string& e) { const Record* r = esm.byEditorId(e); return r ? r->formId : 0u; };
    const uint32_t quest = F("CG04"), only = argc > 4 ? uint32_t(std::strtoul(argv[4], nullptr, 16)) : 0;  // solo ese
    int tried = 0, asleep = 0, harmless = 0, sent = 0;
    for (const char* cell : {"Vault101a", "Vault101b", "Vault101d", "Vault101Reactor"}) {
        CellScene sc;
        if (!buildCell(esm, gd, cell, sc, &err)) return std::fprintf(stderr, "sin celda %s: %s\n", cell, err.c_str()), 1;
        CollisionWorld cw;
        cw.build(sc);
        placeActorsOnGround(sc, cw);
        std::vector<uint32_t> who;
        for (const Placement& p : sc.placements)
            if (p.actor && p.refId) who.push_back(p.refId);
        for (uint32_t ref : who) {
            if (only && ref != only) continue;
            CellScene now = sc;
            CollisionWorld ground;
            ground.build(now);
            CombatWorld w(esm, gd);
            Player p(esm, db, "Alice");
            GameHooks h;
            h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
            p.w->setHooks(h);
            bool dead = false;
            w.onPlayerDeath = [&] { dead = true; };
            std::string last;
            w.log = [&](const std::string& m) { if (log) std::printf("      %s\n", m.c_str()); };
            if (!p.w->newGame(cell, "CG04")) return std::fprintf(stderr, "no empieza\n"), 1;
            auto show = [&] { for (Placement& x : now.placements) if (x.actor) x.hidden = x.disabled = !p.w->enabled(x.refId); };
            show();
            w.setScene(&now, &ground);
            p.w->cellReady(true);
            p.w->quests().setStage(quest, 10);
            const std::string name = p.w->editorId(p.w->refBase(ref));
            const bool roach = name.find("oach") != std::string::npos, guard = name.find("Security") != std::string::npos;
            if ((!roach && !guard) || name.compare(0, 4, "CG04")) continue;  // los de la fiesta (CG02) no son de pelear
            // Lo que hacen las etapas de CG04 según se llega a cada uno: aparece (él o quien lo lleva, XESP), el jugador es
            // enemigo de la seguridad y los guardias atacan
            for (uint32_t r = ref; r && !p.w->enabled(ref);) {
                ScriptCall on;
                on.op = 0x1021, on.target = r, on.explicitTarget = true;
                p.w->call(on);
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                const Record* rec = esm.byFormId(r);
                r = 0;
                if (rec && esm.subRecords(*rec, subs, scratch))
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("XESP") && s.size >= 4) r = s.data[0] | s.data[1] << 8 | s.data[2] << 16 | uint32_t(s.data[3]) << 24;
            }
            if (guard) {
                ScriptCall f;
                f.op = 0x117F, f.target = P, f.explicitTarget = true;
                ScriptArg a, rank;
                a.kind = ScriptArg::kForm, a.form = F("Vault101SecurityEnemyFaction");
                f.args = {a, rank};
                p.w->call(f);
                p.cs.setAV(ref, 0, 1);
            }
            auto step = [&](float dt) {
                p.tick(dt);
                if (p.w->menuOpen()) p.w->pressButton(0);
                show();
                for (Placement& x : now.placements) {  // el que anda por su cuenta: su sitio lo lleva el mundo, como en las gafas
                    float to[3], rot[3];
                    if (!x.actor || x.hidden || w.isInCombat(x.refId) || w.isDead(x.refId) || !p.w->refPos(x.refId, to) || !p.w->refRot(x.refId, rot)) continue;
                    const float s = std::hypot(x.m[0], x.m[1]), c = std::cos(rot[2]) * s, n = std::sin(rot[2]) * s;
                    x.m[0] = c, x.m[1] = -n, x.m[4] = n, x.m[5] = c;
                    for (int k = 0; k < 3; ++k) x.center[k] += to[k] - x.m[12 + k], x.m[12 + k] = to[k];
                }
            };
            for (int i = 0; i < 10; ++i) step(0.05f);
            Combatant* c = w.combatant(ref);
            if (!c || c->off || c->state == Combatant::kDead) { if (log) std::printf("    %s no está\n", name.c_str()); continue; }
            // Delante de él, a dos metros, quieto
            PlayerCombatInput in;
            float a = c->yaw;
            for (int i = 0; i < 12; ++i) {  // hacia donde no haya una pared en medio
                const float dir[3] = {std::sin(a), std::cos(a), 0}, from[3] = {c->pos[0], c->pos[1], c->pos[2] + 30};
                CollisionWorld::RayHit hit;
                const float eye[3] = {c->pos[0] + dir[0] * 110, c->pos[1] + dir[1] * 110, c->pos[2] + 115};
                if (!ground.raycast(from, dir, 130, hit) && ground.lineOfSight(from, eye)) break;
                a += 0.5236f;
            }
            float at[3] = {c->pos[0] + std::sin(a) * 110, c->pos[1] + std::cos(a) * 110, c->pos[2]};
            for (float d = 110; d > 40 && !ground.roomToWalk(at); d -= 10) at[0] = c->pos[0] + std::sin(a) * d, at[1] = c->pos[1] + std::cos(a) * d;
            std::memcpy(in.feet, at, sizeof at), std::memcpy(in.eye, at, sizeof at), in.eye[2] += 115;
            in.look[0] = in.aim[0] = -std::sin(a), in.look[1] = in.aim[1] = -std::cos(a);
            in.fight = true;
            p.w->setPlayerPos(at, a + 3.14159f);
            const float was = float(p.cs.getAV(P, av::Health));
            float seen = -1, hurt = -1, t = 0;
            bool busy = false;  // la tiene tomada con otro, o lo ha matado otro
            for (; t < 60 && !dead; t += 0.05f) {
                // Los primeros segundos se mueve un poco: a su espalda y quieto, no se enteraría
                const float sway = t < 5 ? 15 * std::sin(t * 6) : 0;
                in.feet[0] = in.eye[0] = at[0] + std::cos(a) * sway, in.feet[1] = in.eye[1] = at[1] - std::sin(a) * sway;
                w.playerInput(in);
                step(0.05f);
                if (seen < 0 && w.isInCombat(ref) && w.combatTarget(ref) == kHookPlayerRef) seen = t;
                busy |= !w.combatant(ref) || w.combatant(ref)->state == Combatant::kDead || (w.isInCombat(ref) && w.combatTarget(ref) != kHookPlayerRef);
                if (hurt < 0 && p.cs.getAV(P, av::Health) < was) hurt = t;
            }
            if (hurt < 0 && busy) { std::printf("  %-16s %08X %-22s pelea con otro\n", cell, ref, name.c_str()); continue; }
            // Las que el juego manda a por los guardias o a por Andy: su paquete les quita el radio de agresión
            if (seen < 0 && !static_cast<WorldQuery&>(*p.w).radiusApplies(ref, P)) { std::printf("  %-16s %08X %-22s va a por otro (su paquete)\n", cell, ref, name.c_str()), ++sent; continue; }
            ++tried, asleep += seen < 0, harmless += hurt < 0;
            const float left = float(p.cs.getAV(P, av::Health));
            std::printf("  %-16s %08X %-22s %s, %s; salud %.0f -> %.0f en %.0f s%s\n", cell, ref, name.c_str(),
                        seen < 0 ? "NO ATACA" : ("ataca a los " + std::to_string(int(seen)) + " s").c_str(),
                        hurt < 0 ? "NO HACE DAÑO" : ("hiere a los " + std::to_string(int(hurt)) + " s").c_str(), was, left, t, dead ? ", muerto" : "");
        }
    }
    std::printf("%d enemigos: %d no atacan, %d no hacen daño\n", tried, asleep, harmless);
    if (!only) CHECK(sent <= 8, "y solo las suyas van a por otro: " + std::to_string(sent));
    CHECK(tried > 0 && !asleep && !harmless, "todos atacan y hacen daño");
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
