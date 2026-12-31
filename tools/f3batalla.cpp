// f3info batalla <Data> <mundo> <x,y del jugador> [segundos] [--bando FACCION] [--enemigos] [--nivel N] [--detalle]
//     Un trozo de mundo exterior con todos los suyos, los guiones y el combate de verdad, y el jugador quieto en ese punto: quién
//     ataca a quién. --bando: que nadie de esa facción ataque a otro de ella. --enemigos: enciende también a los que esperan apagados.
#include "coop_player.h"

#include <set>

#include "world/actor.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/exterior.h"
#include "world/leveled.h"
#include "world/water.h"

namespace {
struct Field : Player {
    using Player::Player;
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    std::map<uint32_t, std::pair<ExteriorCell*, int>> where;
    std::shared_ptr<const Worldspace> ws;
    std::shared_ptr<const Worldspace> worldspace(uint32_t) override { return ws; }
    void enableRef(uint32_t ref, bool on) override {
        if (auto i = where.find(ref); i != where.end()) showObject(i->second.first->scene, i->second.first->collision, i->second.second, on);
    }
    void moveRef(uint32_t ref, const float pos[3], const float rot[3]) override {
        auto i = where.find(ref);
        if (i == where.end()) return;
        Placement& p = i->second.first->scene.placements[size_t(i->second.second)];
        float to[3] = {pos[0], pos[1], pos[2]};
        if (p.actor) to[2] = actorFloor(pos, false, 60, 400, [this](float x, float y, float top, float bottom, float& z) { return ground(x, y, top, bottom, z); });
        movePlacement(p, to, rot);
        i->second.first->collision.setActors(i->second.first->scene);
    }
    bool terrain(float x, float y, float& h) const {
        auto it = cells.find({cellCoord(x), cellCoord(y)});
        if (it == cells.end() || !it->second->hasLand) return false;
        h = it->second->terrain.heightAt(x, y);
        return true;
    }
    bool ground(float x, float y, float top, float bottom, float& z) const {
        bool any = false;
        float best = bottom, h;
        for (const auto& [k, c] : cells)
            if (c->collision.groundHeight(x, y, top, best, h) && h >= best) best = h, any = true;
        if (terrain(x, y, h) && h <= top && h >= best) best = h, any = true;
        if (any) z = best;
        return any;
    }
};
}  // namespace

int batallaCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    float at[3] = {0, 0, 1e6f}, seconds = 30;
    if (std::sscanf(argv[4], "%f,%f,%f", &at[0], &at[1], &at[2]) < 2) return 2;
    bool wake = false, verbose = false;
    int level = 1;
    std::string side;
    for (int i = 5; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--enemigos") wake = true;
        else if (a == "--detalle") verbose = true;
        else if (a == "--nivel" && i + 1 < argc) level = std::atoi(argv[++i]);
        else if (a == "--bando" && i + 1 < argc) side = argv[++i];
        else seconds = float(std::atof(argv[i]));
    }
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    const Record* world = esm.byEditorId(argv[3]);
    const Record* faction = side.empty() ? nullptr : esm.byEditorId(side);
    auto ws = std::make_shared<Worldspace>();
    if (!world || (!side.empty() && !faction) || !ws->open(esm, world->formId, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    LandTextures tex(esm, gd);
    Field p(esm, db, "Alice");
    p.ws = ws;
    CombatWorld combat(esm, gd);
    combat.seed(7);
    std::vector<std::string> events;
    float t = 0;
    const int cx = cellCoord(at[0]), cy = cellCoord(at[1]);
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, *ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
            c->collision.build(c->scene);
            if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
            for (size_t i = 0; i < c->scene.placements.size(); ++i)
                if (c->scene.placements[i].refId) p.where[c->scene.placements[i].refId] = {c.get(), int(i)};
            p.cells[{cx + dx, cy + dy}] = std::move(c);
        }
    p.ground(at[0], at[1], at[2] > 9e5f ? 1e6f : at[2] + 60, -1e6f, at[2]);
    combat.terrain = [&](float x, float y, float& z) { return p.terrain(x, y, z); };
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &combat;
    p.w->setHooks(h);
    for (int i = 0; i < 400 && p.cs.level(P) < level; ++i) p.cs.rewardXP(100);
    while (p.cs.levelUpPending()) p.cs.levelUp({}, 0);
    setLeveledPlayerLevel(level);
    if (!p.start() || !p.go(world->formId)) return std::printf("no se llega\n"), 1;
    combat.log = [&](const std::string& s) {
        if (verbose) std::printf("  %5.1f %s\n", t, s.c_str());
        if (s.find("combate: ") != std::string::npos) events.push_back(s);
    };
    p.w->setPlayerPos(at, 0);
    p.w->tick(0.1f);
    for (const auto& [k, c] : p.cells) combat.addArea(&c->scene, &c->collision);
    for (const auto& [k, c] : p.cells) p.w->exteriorCellShown(k.first, k.second);
    if (wake)
        for (const Combatant& c : combat.combatants())
            if (!p.w->enabled(c.ref)) {  // él, o la marca que lo enciende (o que lo enciende al apagarse)
                uint32_t parent = c.ref;
                bool opposite = false;
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (const Record* r = esm.byFormId(c.ref); r && esm.subRecords(*r, subs, scratch))
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("XESP") && s.size >= 5) std::memcpy(&parent, s.data, 4), opposite = s.data[4] & 1;
                ScriptCall k;
                k.op = opposite ? 0x1022 : 0x1021, k.target = parent, k.explicitTarget = true;  // Disable, Enable
                p.w->call(k);
            }
    std::set<std::pair<uint32_t, uint32_t>> own;
    int alive = 0, deadOnes = 0;
    for (; t < seconds; t += 0.05f) {
        PlayerCombatInput in;
        for (int k = 0; k < 3; ++k) in.feet[k] = in.eye[k] = at[k];
        in.eye[2] += 112;
        p.cs.restoreAV(P, 16, 1e6);
        combat.playerInput(in);
        combat.setAnimTime(t);
        p.w->setPlayerPos(at, 0);
        p.tick(0.05f);
        if (p.w->menuOpen()) p.w->pressButton(0);
        if (!faction) continue;
        for (const Combatant& c : combat.combatants()) {
            const uint32_t foe = combat.isInCombat(c.ref) ? combat.combatTarget(c.ref) : 0;
            if (foe && foe != P && p.w->factionRank(c.ref, faction->formId) >= 0 && p.w->factionRank(foe, faction->formId) >= 0 && own.insert({c.ref, foe}).second)
                std::printf("  %5.1f s %s %08X ataca a %s %08X (relación %d)\n", t, c.edid.c_str(), c.ref, p.w->editorId(p.w->refBase(foe)).c_str(), foe, p.w->reaction(c.ref, foe));
        }
    }
    std::map<std::string, int> count;
    for (const std::string& e : events) ++count[e];
    for (const auto& [e, n] : count) std::printf("  %3d %s\n", n, e.c_str());
    for (const Combatant& c : combat.combatants()) if (!c.off) (combat.isDead(c.ref) ? deadOnes : alive)++;
    if (verbose)
        for (const Combatant& c : combat.combatants())
            std::printf("    %s %08X en %.0f %.0f %.0f%s%s%s\n", c.edid.c_str(), c.ref, c.pos[0], c.pos[1], c.pos[2], c.off ? ", apagado" : "", p.w->enabled(c.ref) ? "" : " (desactivado)",
                        combat.isInCombat(c.ref) ? (", contra " + p.w->editorId(p.w->refBase(combat.combatTarget(c.ref)))).c_str() : "");
    std::printf("%s %.0f,%.0f: %d vivos, %d muertos, %zu celdas\n", argv[3], at[0], at[1], alive, deadOnes, p.cells.size());
    if (faction) check(own.empty(), "ninguno de " + side + " ataca a los suyos (" + std::to_string(own.size()) + ")");
    return failures ? 1 : 0;
}
