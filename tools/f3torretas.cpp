// f3info torretas <Data> [filtro de celda] [--enciende] [--segundos N] [--lejos N] [--fuerza]
//     Cada torreta puesta en un interior, con sus guiones de verdad y sin obligarla a pelear: el jugador, quieto, donde ella lo
//     tenga a tiro (a unas --lejos unidades, 500, dentro de su radio de agresión). Dice si está inconsciente, su agresividad, su radio,
//     qué es el jugador para ella (0 neutral, 1 enemigo, 2-3 de los suyos), si lo detecta, cuánto dispara y cuánto le quita.
//     --enciende  si no dispara, la enciende como el jugador: con el terminal que lleva hasta ella ("Activate Turret System"),
//                 o en RobCo con el ordenador central de la misión de Moira, y vuelve a mirar
//     --amigas    si es de las del jugador (o pasándola a su facción, como los terminales de The Forge), a qué compañeros atacaría
//     --fuerza    además, como las pruebas de combate: StartCombat (una inconsciente no pelea ni así)
#include "coop_player.h"

#include "world/actor.h"
#include "world/collision.h"
#include "world/combat.h"

namespace {
struct TurretRoom {
    const EsmFile& esm;
    CellScene& sc;
    CollisionWorld& cw;
    CombatWorld& w;
    Player& p;
    float t = 0, wanted = 500;

    // Los que un guion desactiva no están (en el juego lo hace la escena)
    void sync() {
        for (const Combatant& c : w.combatants())
            if (c.placement >= 0) sc.placements[size_t(c.placement)].hidden = !p.w->refEnabled(c.ref);
    }
    void pose() {
        for (const Combatant& c : w.combatants()) {
            if (c.off || c.placement < 0) continue;
            const Placement& pl = sc.placements[size_t(c.placement)];
            const int ri = pl.model >= 0 ? sc.modelRig[size_t(pl.model)] : -1;
            if (ri < 0) continue;
            std::vector<NifXform> world;
            if (!w.actorPose(&sc, c.placement, world)) rigWorld(sc.rigs[size_t(ri)], t, world);
            w.notePose(&sc, c.placement, world);
        }
    }
    // Un sitio donde pisar delante de ella y que vea, lo más cerca posible de `want`
    bool stand(const Combatant& c, float reach, PlayerCombatInput& in, float& far) {
        float best = 1e9f, from[3] = {c.pos[0], c.pos[1], c.pos[2] + (c.eyeUp < Combatant::kNoEye ? c.eyeUp : c.height * 0.85f)};
        for (float d = 200; d < std::min(reach, 1400.0f); d += 75)
            for (int k = 0; k < 24; ++k) {
                const float a = float(k) * 0.2618f, x = c.pos[0] + std::sin(a) * d, y = c.pos[1] + std::cos(a) * d;
                float g;
                if (!cw.groundHeight(x, y, from[2] - 60, from[2] - 700, g)) continue;
                if (std::fabs(std::remainder(a - c.yaw, 6.2831853f)) > 1.6f) continue;  // delante: a quien no se mueve detrás no lo notan
                float to[3] = {x - from[0], y - from[1], g + 112 - from[2]};
                const float l = std::hypot(to[0], to[1], to[2]);
                if (l > reach || std::fabs(l - wanted) >= best) continue;
                for (float& v : to) v /= l;
                if (CollisionWorld::RayHit hit; cw.raycast(from, to, l, hit)) continue;
                best = std::fabs(l - wanted), far = l;
                in.feet[0] = in.eye[0] = x, in.feet[1] = in.eye[1] = y, in.feet[2] = g, in.eye[2] = g + 112;
            }
        return best < 1e8f;
    }
    void look(uint32_t id, const PlayerCombatInput& in, float seconds, const char* what) {
        int shots = 0, hits = 0, seen = 0;
        std::map<uint32_t, int> at;  // a quién apuntaba en cada tiro
        double hurt = 0;
        float first = -1;
        for (float k = 0; k < seconds; k += 0.05f, t += 0.05f) {
            p.cs.restoreAV(P, 16, 10000);
            const double hp = p.cs.getAV(P, 16);
            const Combatant* c = w.combatant(id);
            const int had = c ? c->rounds : 0;
            for (const Combatant& o : w.combatants())  // solo ella: las demás de la sala no cuentan
                if (o.ref != id && w.isInCombat(o.ref)) w.stopCombat(o.ref);
            p.tick(0.05f), sync(), w.setAnimTime(t), w.playerInput(in), w.tick(0.05f), pose();
            c = w.combatant(id);
            if (!c) break;
            if (c->rounds < had) { shots += had - c->rounds, at[w.combatTarget(id)] += had - c->rounds; if (first < 0) first = k; }
            if (const double now = p.cs.getAV(P, 16); now < hp - 1e-3) hurt += hp - now, ++hits;
            seen += w.detectionLevel(id, P) == CombatWorld::kSeen;
        }
        const Combatant* c = w.combatant(id);
        std::printf("    %-10s %s, agr %d, radio %.0f, jugador %d, lo ve %3.0f%%, en combate %s, tiros %d (el primero a los %.1f s), daño %.0f en %d\n", what,
                    p.w->isUnconscious(id) ? "INCONSCIENTE" : "despierta", c ? c->aggression : -1, c ? c->aggroRadius : 0, c ? w.reaction(*c, P) : -1,
                    100.0 * seen / std::max(1.0f, seconds / 0.05f), w.isInCombat(id) ? "sí" : "no", shots, first, hurt, hits);
        for (const auto& [ref, n] : at)
            if (const Combatant* o = w.combatant(ref); o && ref != P) std::printf("               %d a %s (%08X), trato %d%s\n", n, o->edid.c_str(), ref, c ? w.reaction(*c, ref) : -1, p.w->isUnconscious(ref) ? ", inconsciente" : "");
        total += shots;
    }
    int total = 0;
};

uint32_t linkOf(const EsmFile& esm, const Record& r) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    uint32_t to = 0;
    if (esm.subRecords(r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("XLKR") && s.size >= 4) std::memcpy(&to, s.data, 4);
    return to;
}

// Elige una opción del terminal por su texto, abriéndolo como si ya estuviera pirateado
bool choose(Player& p, uint32_t terminal, const char* option) {
    p.w->terminalDone(terminal, true);
    if (!p.w->activate(terminal)) return false;
    p.tick(0.1f);
    for (int guard = 0; guard < 4 && p.w->menuOpen(); ++guard) {
        const auto b = p.w->menu().buttons;
        for (size_t i = 0; i < b.size(); ++i)
            if (b[i].find(option) != std::string::npos) {
                p.w->pressButton(int(i));
                p.tick(0.1f);
                for (int k = 0; k < 6 && p.w->menuOpen(); ++k) p.w->pressButton(int(p.w->menu().buttons.size()) - 1), p.tick(0.1f);
                return true;
            }
        std::printf("    el terminal %08X ofrece:", terminal);
        for (const std::string& s : b) std::printf(" «%s»", s.c_str());
        std::printf("\n");
        p.w->pressButton(int(b.size()) - 1);
    }
    return false;
}

// El número de una variable del guion de esa misión
uint32_t varOf(const EsmFile& esm, const Record& quest, const std::string& name) {
    std::vector<SubRecord> subs, in;
    std::vector<uint8_t> scratch, scratch2;
    uint32_t script = 0, at = 0;
    if (esm.subRecords(quest, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("SCRI") && s.size >= 4) std::memcpy(&script, s.data, 4);
    if (const Record* r = esm.byFormId(script); r && esm.subRecords(*r, in, scratch2))
        for (const SubRecord& s : in) {
            if (s.type == fourcc("SLSD") && s.size >= 4) std::memcpy(&at, s.data, 4);
            if (s.type != fourcc("SCVR")) continue;
            std::string n(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
            for (char& c : n) c = char(std::tolower(c));
            if (n == name) return at;
        }
    return 0;
}

bool powerOn(Player& p, const EsmFile& esm, const Record& room, uint32_t id) {
    std::map<uint32_t, uint32_t> from;  // a quién apunta cada una
    for (const Record* r : esm.cellChildren(room))
        if (const uint32_t to = linkOf(esm, *r)) from[to] = r->formId;
    uint32_t at = id;
    for (int guard = 0; guard < 8 && from.count(at); ++guard) {
        at = from[at];
        const Record* b = esm.byFormId(p.w->baseOf(at));
        if (b && b->type == fourcc("TERM")) {
            std::printf("    terminal %08X (%s)\n", at, esm.editorId(*b).c_str());
            return choose(p, at, "Activate Turret System");
        }
    }
    // El ordenador central de RobCo: con la unidad de telemetría de Moira y la misión en ese paso
    const Record* master = esm.byEditorId("MS03RobCoMasterTerminalREF");
    const Record* unit = esm.byEditorId("MS03TelemetryUnit");
    if (esm.editorId(room).find("RobcoFactory") != 0 || !master || !unit) return false;
    const Record* quest = esm.byEditorId("MS03");
    if (!quest) return false;
    p.w->setScriptVar(quest->formId, varOf(esm, *quest, "ms03c2"), 1);
    p.cs.addItem(P, unit->formId, 1, true);
    // Está en la segunda planta: se va hasta allí y se vuelve
    const Record* there = esm.cellOf(*master);
    const bool away = there && there->formId != room.formId;
    if (away && !p.go(there->formId)) return false;
    for (int i = 0; i < 5; ++i) p.tick(0.1f);
    p.w->activate(master->formId);
    for (int i = 0; i < 40; ++i) {
        p.tick(0.1f);
        if (p.w->menuOpen()) p.w->pressButton(int(p.w->menu().buttons.size()) - 1);
    }
    std::printf("    ordenador central %08X (%s): unidad puesta, quedan %d; la torreta, %s\n", master->formId, there ? esm.editorId(*there).c_str() : "?", p.cs.itemCount(P, unit->formId),
                p.w->isUnconscious(id) ? "inconsciente" : "despierta");
    if (!away) return true;
    if (!p.go(room.formId)) return false;
    for (int i = 0; i < 5; ++i) p.tick(0.1f);
    if (p.w->isUnconscious(id)) {
        // Su guion las duerme al cargarse (onLoad): la misma orden del ordenador central, ya en su planta
        std::printf("    al volver a %s, dormida otra vez (onLoad); se le repite la orden: Activate <ordenador> 1\n", esm.editorId(room).c_str());
        ScriptCall c;
        c.op = 0x100D, c.target = id, c.explicitTarget = true;
        ScriptArg who, run;
        who.kind = ScriptArg::kForm, who.form = master->formId;
        run.kind = ScriptArg::kNumber, run.num = 1;
        c.args = {who, run};
        p.w->call(c);
    }
    return true;
}
}  // namespace

int torretasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string filter;
    bool on = false, force = false, friends = false;
    int betrayed = 0, checked = 0;
    float seconds = 12, wanted = 500;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--enciende") on = true;
        else if (a == "--fuerza") force = true;
        else if (a == "--amigas") friends = true;
        else if (a == "--segundos" && i + 1 < argc) seconds = float(std::atof(argv[++i]));
        else if (a == "--lejos" && i + 1 < argc) wanted = float(std::atof(argv[++i]));
        else if (a[0] == '-') return 2;
        else filter = a;
    }
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    for (const Record& room : esm.records()) {
        if (room.type != fourcc("CELL") || esm.worldOf(room)) continue;
        const std::string cell = esm.editorId(room);
        if (cell.empty() || cell.find(filter) == std::string::npos) continue;
        if (filter.empty() && cell[0] == 'z') continue;
        std::vector<uint32_t> ids;
        {
            for (const Record* r : esm.cellChildren(room)) {
                if (r->type != fourcc("ACRE")) continue;
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (!esm.subRecords(*r, subs, scratch)) continue;
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("NAME") && s.size >= 4) {
                        uint32_t b;
                        std::memcpy(&b, s.data, 4);
                        if (const Record* base = esm.byFormId(b); base && esm.editorId(*base).find("urret") != std::string::npos) ids.push_back(r->formId);
                    }
            }
        }
        if (ids.empty()) continue;
        std::printf("== %s\n", cell.c_str());
        for (uint32_t id : ids) {
            CellScene sc;
            if (!buildCell(esm, gd, cell, sc, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
            CollisionWorld cw;
            cw.build(sc);
            placeActorsOnGround(sc, cw);
            CombatWorld w(esm, gd);
            Player p(esm, db, "Alice");
            GameHooks h;
            h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
            p.w->setHooks(h);
            if (!p.start() || !p.go(room.formId)) return std::printf("no se llega\n"), 1;
            w.setScene(&sc, &cw);
            if (std::getenv("F3TOR_LOG")) w.log = [](const std::string& s) { std::printf("      %s\n", s.c_str()); };
            TurretRoom r{esm, sc, cw, w, p};
            r.wanted = wanted;
            for (int i = 0; i < 6; ++i) p.tick(0.05f), r.sync(), w.tick(0.05f), r.pose();
            const Combatant* c = w.combatant(id);
            if (!c || c->off) { std::printf("  %08X no está puesta (desactivada)\n", id); continue; }
            if (friends) {
                const Record* ours = esm.byEditorId("PlayerFaction");
                for (int turn = 0; turn < 2 && ours; ++turn) {
                    if (turn) {
                        ScriptCall k;
                        k.op = 0x117F, k.target = id, k.explicitTarget = true, k.args.resize(2);
                        k.args[0].kind = ScriptArg::kForm, k.args[0].form = ours->formId, k.args[1].num = 1;
                        if (w.reaction(*c, P) >= 2) break;
                        p.w->call(k);
                    }
                    const int r = w.reaction(*c, P);
                    if (r < 2) { if (turn) std::printf("  %08X %s: con PlayerFaction, trato %d\n", id, c->edid.c_str(), r); continue; }
                    std::printf("  %08X %s%s: trato %d con el jugador, %s\n", id, c->edid.c_str(), turn ? " (pasada a su bando)" : "", r, w.hostileTo(*c, P) ? "LO ATACA" : "no lo ataca");
                    betrayed += w.hostileTo(*c, P);
                    for (const char* e : {"DogmeatREF", "CloverREF", "StarPaladinCrossREF", "RL3REF", "JerichoREF", "CharonREF", "ButchREF", "MQ08FawkesRef"}) {
                        const Record* m = esm.byEditorId(e);
                        if (!m) continue;
                        ScriptCall k;
                        k.op = 0x11C5, k.target = m->formId, k.explicitTarget = true, k.args.resize(1);
                        k.args[0].num = 1;
                        p.w->call(k);
                        ++checked;
                        if (!w.wouldAttack(*c, m->formId)) continue;
                        ++betrayed;
                        std::printf("      ATACARÍA a %s, trato %d%s\n", e, w.reaction(*c, m->formId), p.w->isTeammate(m->formId) ? "" : " (no es compañero)");
                    }
                }
                continue;
            }
            WeaponStats gun = c->weapon;
            PlayerCombatInput in;
            float far = 0;
            const bool ok = r.stand(*c, std::min(c->aggroRadius > 0 ? c->aggroRadius : 1000.0f, gun.maxRange), in, far);
            std::printf("  %08X %s, %s (alcance %.0f, cargador %d), %s%.0f\n", id, c->edid.c_str(), c->hasWeapon ? gun.edid.c_str() : "SIN ARMA", gun.maxRange, c->rounds,
                        ok ? "jugador a " : "NINGÚN SITIO A LA VISTA ", far);
            if (!ok) continue;
            r.look(id, in, seconds, "tal cual");
            if (force) {
                w.startCombat(id, P);
                r.look(id, in, seconds, "forzada");
                w.stopCombat(id);
            }
            if (on && p.w->isUnconscious(id)) {
                const bool done = powerOn(p, esm, room, id);
                for (int i = 0; i < 10; ++i) p.tick(0.05f), r.sync(), w.playerInput(in), w.tick(0.05f), r.pose();
                r.look(id, in, seconds, done ? "encendida" : "SIN FORMA");
            }
        }
    }
    if (friends) std::printf("%d tratos mirados, %d mal\n", checked, betrayed);
    return betrayed ? 1 : 0;
}
