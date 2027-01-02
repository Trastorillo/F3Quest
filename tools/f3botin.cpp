// f3info botin <Data> [celda]
// f3info botin <Data> --armados <celda>...
//     Las criaturas de esas celdas pelean (gastan munición, cambian de arma), mueren y se saquean: que suelten lo que llevaban y
//     lo de morir, sin repetir ni perder nada, que el arma que se les ve la lleven encima, que lo que forma parte de su cuerpo
//     no se pueda coger, y que tras guardar y cargar siga igual.
// f3info botin <Data> --ropa <carpeta de fotos o -> <celda>...
//     Al quitarle la ropa a un muerto se le deja de ver; lo demás que se le coja o se le deje no cambia nada, y al guardar, cargar y
//     volver a montar la celda sigue igual. Al reaparecer, vestido.
// f3info botin <Data> --guion <mundo o celda>...
//     Los que tienen OnActivate en su guion (los pantanosos y la tribu de Point Lookout): muertos, se ofrecen y se registran.
// Lo que sueltan los muertos (INAM): sin el mundo, cuántas veces sale vacío cada uno frente a lo que dicen los datos, y la
// global de Scrounger; y en una celda, con el mundo, el personaje y el combate de verdad, matando a todos, guardando y cargando,
// y volviendo cuando ya se ha restablecido.
#include "coop_player.h"

#include "world/collision.h"
#include "world/combat.h"
#include "world/actor.h"
#include "world/leveled.h"
#include "world/weapon.h"
#include "preview.h"

namespace {
int total(const std::vector<std::pair<uint32_t, int>>& v) {
    int n = 0;
    for (const auto& [f, c] : v) n += c;
    return n;
}

using Bag = std::map<uint32_t, int>;
Bag bagOf(CharacterSystem& cs, uint32_t id) {
    Bag b;
    for (const InvEntry& e : cs.inventory(id).items()) b[e.form] += e.count;
    return b;
}
std::string written(CharacterSystem& cs, const Bag& b) {
    std::string s;
    for (const auto& [f, n] : b) s += (s.empty() ? "" : ", ") + cs.formName(f) + (n > 1 ? " x" + std::to_string(n) : "");
    return s.empty() ? "nada" : s;
}

// Lo que se ve de cada uno, como en las gafas
void pose(CombatWorld& w, const CellScene& sc, float t) {
    for (const Combatant& c : w.combatants()) {
        if (c.off || c.placement < 0) continue;
        const Placement& p = sc.placements[size_t(c.placement)];
        const int ri = p.model >= 0 ? sc.modelRig[size_t(p.model)] : -1;
        if (ri < 0) continue;
        std::vector<NifXform> world;
        if (!w.actorPose(&sc, c.placement, world)) rigWorld(sc.rigs[size_t(ri)], t, world);
        w.notePose(&sc, c.placement, world);
    }
}

// De pie y de cuerpo entero, para verlo
void portrait(ActorModel& a, const std::string& path) {
    CellScene sc;
    addActorModel(sc, a);
    sc.modelRig[0] = -1, sc.rigs.clear();
    std::vector<Image> images;
    for (const std::string& t : sc.textures) images.push_back(a.images[t]);
    Placement p{};
    p.model = 0, p.radius = 1e6f;
    for (int k = 0; k < 16; ++k) p.m[k] = k % 5 == 0 ? 1.0f : 0.0f;
    sc.placements.push_back(p);
    for (float& v : sc.ambient) v = 0.9f;
    for (float& v : sc.directional) v = 1.4f;
    sc.directionalDir[0] = 0.3f, sc.directionalDir[1] = 1, sc.directionalDir[2] = 0.5f, sc.hasCellLighting = true;
    renderPreview(sc, images, PreviewCamera{{0, 170, 64}, 3.14159265f, 0, 50}, 300, 480, path);
}

void undressedBodies(const EsmFile& esm, const QuestDb& db, const GameData& gd, const std::string& cell, const std::string& photos) {
    std::string err;
    const Record* room = esm.byEditorId(cell);
    CellScene sc;
    if (!room || !buildCell(esm, gd, cell, sc, &err)) return void(check(false, cell + ": " + err));
    std::printf("== %s\n", cell.c_str());
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    if (!p.start() || !p.go(room->formId)) return void(check(false, "se llega"));
    p.tick(0.02f);
    w.setScene(&sc, &cw);
    ItemDb items(esm);
    const auto keyIn = [](const CellScene& s, uint32_t id) {
        for (const Placement& q : s.placements)
            if (q.refId == id) return s.modelKeys[size_t(q.model)];
        return std::string("no está");
    };
    std::map<uint32_t, std::string> want;
    int n = 0, moved = 0, kept = 0, still = 0, unasked = 0, noBody = 0, bones = 0, posed = 0, shots = 0;
    for (const uint32_t id : p.w->actorsInPlayerCell()) {
        const Record* b = esm.byFormId(p.w->baseOf(id));
        if (id == P || !b || b->type != fourcc("NPC_")) continue;
        // Vivo, lo que le quite un guion no se ve
        const std::string dressed = keyIn(sc, id);
        p.w->killActor(id, P);
        if (!p.w->isDead(id) || dressed == "no está") continue;
        p.cs.takeUndressed();
        Inventory& inv = p.cs.inventory(id);
        const std::vector<uint32_t> worn = inv.equippedArmor(items);
        ActorModel same;
        if (!buildClothed(esm, gd, id, b->formId, {}, same) || same.key != dressed) ++moved;
        if (photos != "-" && shots < 4) portrait(same, photos + "/" + cell + "_" + std::to_string(shots) + "_antes.png");
        // Una cosa que no es ropa, y dejarle ropa que no es suya
        std::vector<uint32_t> others;
        for (const InvEntry& e : inv.items())
            if (const ItemInfo* in = items.item(e.form); in && in->kind != ItemKind::Apparel) others.push_back(e.form);
        for (uint32_t f : others) p.cs.transfer(id, f, -1, true);
        const Record* spare = esm.byEditorId("VaultSuit101");
        if (spare && !inv.count(spare->formId)) p.cs.addItem(P, spare->formId, 1, true), p.cs.transfer(id, spare->formId, 1, false);
        unasked += !p.cs.takeUndressed().empty();
        ++n;
        if (n % 3 == 0) {  // a uno de cada tres no se le quita nada
            want[id] = dressed;
            continue;
        }
        uint32_t slots = 0;
        std::vector<uint32_t> off;
        for (uint32_t f : worn)
            if (p.cs.transfer(id, f, -1, true) > 0) off.push_back(f), slots |= items.item(f)->slots;
        if (off.empty()) { want[id] = dressed, ++kept; continue; }
        ActorModel bare;
        if (!p.cs.takeUndressed().count(id) || !buildClothed(esm, gd, id, b->formId, {}, bare)) { ++still; continue; }
        for (uint32_t f : off) still += bare.key.find("|armor" + std::to_string(f) + ":") != std::string::npos;
        if (slots & 4) {
            bool underwear = false;
            for (const NifShape& s : bare.model.shapes) underwear = underwear || s.diffuse.find("nderwear") != std::string::npos;
            noBody += bare.key.find("upperbody") == std::string::npos || !underwear;
        }
        if (spare) still += bare.key.find("|armor" + std::to_string(spare->formId) + ":") != std::string::npos;
        std::printf("    %08X %-26s sin", id, p.cs.formName(b->formId).c_str());
        for (uint32_t f : off) std::printf(" [%s]", p.cs.formName(f).c_str());
        std::puts("");
        want[id] = bare.key;
        if (photos != "-" && shots < 4) {
            ActorModel shot = bare;
            portrait(shot, photos + "/" + cell + "_" + std::to_string(shots++) + "_despues.png");
        }
        // En la escena, con el cuerpo caído como estaba
        for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
            Placement& q = sc.placements[pi];
            if (q.refId != id) continue;
            const size_t was = sc.rigs[size_t(sc.modelRig[size_t(q.model)])].skeleton->nodes.size();
            q.model = addActorModel(sc, bare);
            bones += sc.rigs[size_t(sc.modelRig[size_t(q.model)])].skeleton->nodes.size() != was;
        }
    }
    for (int i = 0; i < 20; ++i) p.tick(0.05f), w.setAnimTime(i * 0.05f), w.tick(0.05f), pose(w, sc, i * 0.05f);
    for (size_t pi = 0; pi < sc.placements.size(); ++pi)
        if (std::vector<NifXform> world; want.count(sc.placements[pi].refId)) posed += w.actorPose(&sc, int(pi), world) && world.size() > 20;
    std::printf("    %d muertos, %d con ropa que no se puede coger\n", n, kept);
    check(n > 0, "hay a quien quitarle la ropa");
    check(!moved, "muerto y sin tocar, se monta igual que en vida (" + std::to_string(moved) + " mal)");
    check(!unasked, "cogerle otras cosas, o dejarle ropa, no lo cambia");
    check(!still, "lo que se le quita deja de verse (" + std::to_string(still) + " mal)");
    check(!noBody, "y debajo está su cuerpo, en ropa interior");
    check(!bones && posed == int(want.size()), "sigue tirado donde estaba (" + std::to_string(posed) + " de " + std::to_string(want.size()) + ")");
    const std::vector<uint8_t> save = p.w->saveGame();
    Player q(esm, db, "Alice");
    CombatWorld w2(esm, gd);
    GameHooks h2;
    h2.actors = &q.cs, h2.character = &q.cs, h2.combat = &w2;
    q.w->setHooks(h2);
    restoreSpawns({}), dropWorn(0);  // como al abrir la aplicación
    const bool ok = q.w->loadGame(save, &err);
    CellScene sc2;
    if (!buildCell(esm, gd, cell, sc2, &err)) return void(check(false, err));
    int differ = 0;
    for (const auto& [id, key] : want) differ += keyIn(sc2, id) != key;
    check(ok && !differ, "guardada y cargada, cada uno como se quedó (" + std::to_string(differ) + " mal)");
    std::vector<uint32_t> left;
    for (const auto& [id, key] : want) q.cs.forget(id), differ += wornBy(id, left);
    check(!differ, "y al reaparecer, vestidos");
    dropWorn(0);
}

int armedBodies(const EsmFile& esm, const QuestDb& db, const GameData& gd, const std::string& cell) {
    std::string err;
    const Record* room = esm.byEditorId(cell);
    CellScene sc;
    if (!room || !buildCell(esm, gd, cell, sc, &err)) return check(false, cell + ": " + err), 0;
    std::printf("== %s\n", cell.c_str());
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    if (!p.start() || !p.go(room->formId)) return check(false, "se llega"), 0;
    p.tick(0.02f);
    w.setScene(&sc, &cw);
    ItemDb items(esm);
    const auto innate = [&](uint32_t f) {
        WeaponStats s;
        const Record* r = esm.byFormId(f);
        return r && r->type == fourcc("WEAP") && readWeapon(esm, f, s) && !s.playable();
    };
    // El arma que se le ve: 0, ninguna
    const auto shown = [&](CombatWorld& cw2, uint32_t id) {
        const Combatant* c = cw2.combatant(id);
        return c && c->weaponShown && !c->weapon.embedded() ? c->weapon.formId : 0u;
    };
    const auto scripted = [&](uint32_t id) {
        LeveledScope scope(id);
        const Record* r = esm.byFormId(pickLeveled(esm, p.w->baseOf(id), fourcc("CREA")));
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (!r || !esm.subRecords(*r, subs, scratch)) return false;
        return std::any_of(subs.begin(), subs.end(), [](const SubRecord& s) { return s.type == fourcc("SCRI"); });
    };
    // Por nombre: el cañón de los drones, al cogerlo, se cambia por el del jugador (su guion)
    const auto named = [&](const Bag& b, const std::string& n) {
        int k = 0;
        for (const auto& [f, c] : b) k += p.cs.formName(f) == n ? c : 0;
        return k;
    };
    std::map<uint32_t, Bag> bodies;
    float t = 0;
    int wrong = 0, twice = 0, ghost = 0, unequipped = 0, spent = 0, taken = 0, badTake = 0, still = 0, offered = 0, negative = 0, guns = 0;
    std::map<std::string, int> kinds;
    std::vector<uint32_t> ids;
    for (const Combatant& c : w.combatants())
        if (c.creature && !c.off && c.state != Combatant::kDead && !p.w->isDead(c.ref) && !c.essential) ids.push_back(c.ref);
    for (uint32_t id : ids) {
        Combatant* c = w.combatant(id);
        if (!c) continue;
        const Bag whole = bagOf(p.cs, id);
        // Delante de él, a ocho pasos, y que pelee
        PlayerCombatInput in;
        for (float d : {500.0f, 250.0f, 120.0f})
            if (float g, x = c->pos[0] + std::sin(c->yaw) * d, y = c->pos[1] + std::cos(c->yaw) * d; cw.groundHeight(x, y, c->pos[2] + 60, c->pos[2] - 200, g)) {
                in.feet[0] = in.eye[0] = x, in.feet[1] = in.eye[1] = y, in.feet[2] = g, in.eye[2] = g + 112;
                float to[3] = {in.eye[0] - c->pos[0], in.eye[1] - c->pos[1], in.eye[2] - c->pos[2] - 80};
                const float l = std::hypot(to[0], to[1], to[2]), from[3] = {c->pos[0], c->pos[1], c->pos[2] + 80};
                for (float& v : to) v /= l;
                if (CollisionWorld::RayHit hit; !cw.raycast(from, to, l, hit)) break;
            }
        w.startCombat(id, P);
        for (float k = 0; k < 6; k += 0.05f, t += 0.05f) {
            p.cs.restoreAV(P, 16, 10000);
            w.setAnimTime(t), w.playerInput(in), w.tick(0.05f), pose(w, sc, t);
        }
        c = w.combatant(id);
        if (!c || p.w->isDead(id)) continue;
        ++kinds[c->edid];
        const Bag alive = bagOf(p.cs, id);
        spent += alive != whole;
        if (const uint32_t s = shown(w, id)) {
            ++guns;
            if (!alive.count(s)) ++ghost, std::printf("    %08X %s lleva a la vista %s, y no la tiene\n", id, c->edid.c_str(), p.cs.formName(s).c_str());
            if (!p.cs.inventory(id).equipped(s)) ++unequipped, std::printf("    %08X %s empuña %s sin tenerla puesta\n", id, c->edid.c_str(), p.cs.formName(s).c_str());
        }
        for (const auto& [f, n] : alive) negative += n <= 0;
        Bag want = alive;
        {
            LeveledScope scope(id);
            for (const auto& [f, n] : items.deathItems(p.w->baseOf(id), currentSpawn().level)) want[f] += n;
        }
        p.w->killActor(id, P);
        if (!p.w->isDead(id)) continue;
        Bag dead = bagOf(p.cs, id);
        p.w->killActor(id, P);
        twice += bagOf(p.cs, id) != dead;
        // Lo que añade su guion al morir (los drones del laboratorio de Zeta, el cañón Ex-B) no sale en los datos de la ficha
        Bag extra;
        for (const auto& [f, n] : dead)
            if (n > want[f] && scripted(id)) extra[f] = n - want[f], want[f] = n;
        for (auto x = want.begin(); x != want.end();) x = x->second ? std::next(x) : want.erase(x);
        if (!extra.empty()) std::printf("    %08X %s: su guion le pone %s\n", id, c->edid.c_str(), written(p.cs, extra).c_str());
        if (dead != want) ++wrong, std::printf("    %08X %s: suelta %s; tocaba %s\n", id, c->edid.c_str(), written(p.cs, dead).c_str(), written(p.cs, want).c_str());
        w.tick(0.05f), pose(w, sc, t);
        const uint32_t hand = shown(w, id);
        if (hand && !dead.count(hand)) ++ghost, std::printf("    %08X %s, muerto con %s a la vista y sin tenerla\n", id, c->edid.c_str(), p.cs.formName(hand).c_str());
        // Lo que ofrece la ventana, y cogerlo
        p.cs.menus().openContainer(id);
        const MenuScreen s = p.cs.menus().screen();
        size_t lines = 0;
        for (const MenuLine& l : s.lines) lines += l.text != "(EMPTY)" && l.text != "TAKE ALL";
        size_t loot = 0;
        for (const auto& [f, n] : dead) loot += !innate(f);
        if (lines != loot) ++offered, std::printf("    %08X %s ofrece %zu cosas y son %zu: %s\n", id, c->edid.c_str(), lines, loot, written(p.cs, dead).c_str());
        if (ids.size() < 40 || bodies.size() < 12) std::printf("    %08X %-34s %s%s%s\n", id, c->edid.c_str(), hand ? ("[" + p.cs.formName(hand) + "] ").c_str() : "", written(p.cs, dead).c_str(), alive != whole ? " (gastó)" : "");
        if (hand ? guns % 2 == 1 : bodies.size() % 2 == 0) {  // a uno de cada dos, TODO
            const Bag mine = bagOf(p.cs, P);
            for (int k = 0; k < 40 && p.cs.menus().open() && p.cs.menus().screen().selected > 0; ++k) p.cs.menus().input(MenuInput::Up);
            p.cs.menus().input(MenuInput::Accept);
            Bag now = bagOf(p.cs, P), left = bagOf(p.cs, id);
            for (const auto& [f, n] : dead) {
                const std::string name = p.cs.formName(f);
                const int got = innate(f) ? now[f] - (mine.count(f) ? mine.at(f) : 0) : named(now, name) - named(mine, name) - named(dead, name) + n;
                const ItemInfo* in2 = items.item(f);
                const bool note = in2 && in2->kind == ItemKind::Note;
                const bool bad = note ? false : innate(f) ? got != 0 : got != n || left.count(f);
                badTake += bad;
                if (bad) std::printf("    %08X %s: de %s x%d se cogen %d y quedan %d\n", id, c->edid.c_str(), p.cs.formName(f).c_str(), n, got, left.count(f) ? left[f] : 0);
            }
            ++taken;
            w.tick(0.05f), pose(w, sc, t);
            if (const uint32_t g = shown(w, id); g && !left.count(g)) ++still;
            dead = left;
        }
        p.cs.closeMenu();
        bodies[id] = dead;
    }
    std::printf("    %zu criaturas muertas de %zu:", bodies.size(), ids.size());
    for (const auto& [k, n] : kinds) std::printf(" %s x%d", k.c_str(), n);
    std::printf("\n    %d con el arma a la vista, %d han gastado algo peleando, %d saqueadas\n", guns, spent, taken);
    check(!bodies.empty(), "hay a quien saquear");
    check(!wrong && !negative, "sueltan lo que llevaban al morir y lo de los datos, ni más ni menos");
    check(!twice, "y una sola vez");
    check(!ghost, "el arma que se les ve la llevan encima");
    check(!unequipped, "y es la que tienen puesta");
    check(!offered, "la ventana ofrece todo menos lo que es parte de su cuerpo");
    check(!badTake, "con TODO se coge cada cosa una vez, y no queda");
    check(!still, "sin su arma, no se le ve en la mano (" + std::to_string(still) + ")");
    // Guardar, y cargar como al abrir la aplicación
    const std::vector<uint8_t> save = p.w->saveGame();
    CombatWorld w2(esm, gd);
    Player q(esm, db, "Alice");
    GameHooks h2;
    h2.actors = &q.cs, h2.character = &q.cs, h2.combat = &w2;
    q.w->setHooks(h2);
    restoreSpawns({});
    const bool ok = q.w->loadGame(save, &err);
    CellScene sc2;
    CollisionWorld cw2;
    if (!buildCell(esm, gd, cell, sc2, &err)) return 0;
    cw2.build(sc2);
    q.w->cellReady(true);
    w2.setScene(&sc2, &cw2);
    for (int i = 0; i < 10; ++i) q.tick(0.05f), pose(w2, sc2, i * 0.05f);
    int differ = 0, risen = 0, wrongGun = 0;
    for (const auto& [id, b] : bodies) {
        risen += !q.w->isDead(id);
        if (bagOf(q.cs, id) != b) ++differ, std::printf("    %08X al cargar: %s; era %s\n", id, written(q.cs, bagOf(q.cs, id)).c_str(), written(q.cs, b).c_str());
        const uint32_t g = shown(w2, id);
        if (g && !b.count(g)) ++wrongGun;
        else if (g && !q.cs.inventory(id).equipped(g)) ++wrongGun;
    }
    check(ok && !risen && !differ, "al cargar, muertos y con lo mismo " + err);
    check(bagOf(q.cs, P) == bagOf(p.cs, P), "y el jugador, con lo que cogió");
    check(!wrongGun, "y se les ve la misma arma, o ninguna (" + std::to_string(wrongGun) + " mal)");
    return int(bodies.size());
}

void scriptedBodies(const EsmFile& esm, const QuestDb& db, const std::string& where) {
    std::printf("== %s\n", where.c_str());
    const Record* space = esm.byEditorId(where);
    Player p(esm, db, "Alice");
    if (!space || !p.start() || !p.go(space->formId)) return void(check(false, "se llega"));
    std::vector<uint32_t> ids;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("ACHR") && r.type != fourcc("ACRE")) continue;
        const Record* in = esm.cellOf(r);
        if ((in && in->formId == space->formId) || esm.worldOf(r) == space->formId) ids.push_back(r.formId);
    }
    std::map<std::string, int> kinds;
    int n = 0, hidden = 0, closed = 0, empty = 0, talks = 0;
    for (const uint32_t id : ids) {
        p.call(0x109E, id);
        float at[3];
        p.w->playerSpace(at);
        if (space->type == fourcc("WRLD")) p.w->exteriorCellShown(cellCoord(at[0]), cellCoord(at[1]));
        p.w->cellReady(true), p.tick(0.05f);
        if (!p.w->hasActivate(id) || p.w->isDead(id)) continue;
        // El cerebro de la mansión es una máquina: su guion no deja abrirlo
        if (const Record* b = esm.byFormId(p.w->baseOf(id)); b && esm.editorId(*b).rfind("DLC04TheBrain", 0) == 0) continue;
        const auto here = p.w->actorsInPlayerCell();
        if (std::find(here.begin(), here.end(), id) == here.end()) continue;
        p.w->killActor(id, P);
        if (!p.w->isDead(id)) continue;
        p.tick(0.05f);
        ++n;
        const auto all = p.w->usables();
        const std::string who = p.cs.formName(p.w->baseOf(id));
        ++kinds[who];
        hidden += std::find(all.begin(), all.end(), id) == all.end();
        p.w->activate(id), p.tick(0.05f);
        talks += p.w->conversationWith() != 0;
        const bool open = p.cs.menus().open();
        if (!open) ++closed, std::printf("    %08X %s no se abre\n", id, who.c_str());
        else {
            int lines = 0;
            std::string what;
            for (const MenuLine& l : p.cs.menus().screen().lines)
                if (l.text != "(EMPTY)" && l.text != "TAKE ALL") ++lines, what += " [" + l.text + "]";
            empty += !lines;
            if (kinds[who] <= 2) std::printf("    %08X %-22s%s\n", id, who.c_str(), what.c_str());
        }
        p.cs.closeMenu();
    }
    std::printf("    %d muertos con guion:", n);
    for (const auto& [k, c] : kinds) std::printf(" %s x%d", k.c_str(), c);
    std::printf("; %d sin nada encima\n", empty);
    check(n > 0, "hay a quien registrar");
    check(!hidden, "se ofrecen (" + std::to_string(hidden) + " no)");
    check(!closed, "se abre lo que llevan (" + std::to_string(closed) + " no)");
    check(!talks, "y ninguno se pone a hablar");
}
}  // namespace

int botinCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    if (argc > 4 && std::string(argv[3]) == "--guion") {
        EsmFile esm;
        QuestDb db;
        std::string err;
        if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
        for (int i = 4; i < argc; ++i) scriptedBodies(esm, db, argv[i]);
        std::printf("%s (%d fallos)\n", failures ? "MAL" : "bien", failures);
        return failures ? 1 : 0;
    }
    if (argc > 4 && std::string(argv[3]) == "--armados") {
        EsmFile esm;
        GameData gd;
        QuestDb db;
        std::string err;
        if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
        for (int i = 4; i < argc; ++i) armedBodies(esm, db, gd, argv[i]);
        std::printf("%s (%d fallos)\n", failures ? "MAL" : "bien", failures);
        return failures ? 1 : 0;
    }
    if (argc > 5 && std::string(argv[3]) == "--ropa") {
        EsmFile esm;
        GameData gd;
        QuestDb db;
        std::string err;
        if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
        for (int i = 5; i < argc; ++i) undressedBodies(esm, db, gd, argv[i], argv[4]);
        std::printf("%s (%d fallos)\n", failures ? "MAL" : "bien", failures);
        return failures ? 1 : 0;
    }
    const std::string dir = argv[2], cell = argc > 3 ? argv[3] : "RedRacer01";
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, dir, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    auto F = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r) std::printf("  no está %s\n", edid);
        return r ? r->formId : 0u;
    };
    ItemDb items(esm);
    constexpr int kTimes = 1000;
    std::puts("== lo que suelta cada uno al morir (1000 de cada, nivel 5)");
    for (const char* edid : {"LvlFeralGhoul", "CrFeralGhoul1A", "CrFeralGhoulGlowingOne", "CrSuperMutant1MeleeA", "CrDogVicious", "CrRadroach",
                             "CrMoleRat", "CrProtectron", "CrTurret01", "CrDeathClaw", "CrYaoGuai", "CrMirelurk1", "CrBrahmin", "Gob"}) {
        const Record* r = esm.byEditorId(edid);
        if (!r) continue;
        int empty = 0, alive = 0;
        std::map<std::string, int> what;
        for (uint32_t k = 1; k <= kTimes; ++k) {
            LeveledScope scope(0x0F000000 + k);
            alive += !items.contents(r->formId, 5).empty();
            const auto got = items.deathItems(r->formId, 5);
            empty += got.empty();
            for (const auto& [f, n] : got) ++what[items.item(f) ? items.item(f)->name : "?"];
        }
        std::vector<std::pair<int, std::string>> top;
        for (const auto& [n, c] : what) top.push_back({c, n});
        std::sort(top.rbegin(), top.rend());
        std::printf("  %-24s no suelta nada %5.1f %%; en vida lleva algo %5.1f %%;", edid, empty * 100.0 / kTimes, alive * 100.0 / kTimes);
        for (size_t i = 0; i < top.size() && i < 5; ++i) std::printf(" %s %.0f%%", top[i].second.c_str(), top[i].first * 100.0 / kTimes);
        std::puts("");
        if (std::string(edid).find("Ghoul") != std::string::npos) check(!empty && !alive, "un necrófago siempre suelta algo, y solo al morir");
    }

    std::puts("== la munición de más de Scrounger");
    const uint32_t odds = F("ScroungerOdds"), extra = F("Ammo10mmScrounger");
    auto rounds = [&](double none) {
        setListGlobal(odds, none);
        int n = 0;
        for (int k = 0; k < kTimes; ++k) {
            std::vector<std::pair<uint32_t, int>> out;
            items.resolve(extra, 12, 5, out);
            n += total(out);
        }
        return n / double(kTimes);
    };
    const double without = rounds(100), with = rounds(25);
    std::printf("    de 12 balas: sin ella %.1f, con ella %.1f\n", without, with);
    check(without == 0 && with > 8.5 && with < 9.5, "sin la ventaja ninguna; con ella, tres de cada cuatro");
    // La global no cambia nada de lo demás
    {
        const uint32_t list = F("LootGhoul"), ammo10 = F("Ammo10mm");
        bool same = true;
        for (uint32_t k = 1; k <= kTimes; ++k) {
            LeveledScope scope(0x0F000000 + k);
            std::vector<std::pair<uint32_t, int>> a[2];
            uint32_t next[2];
            for (int i = 0; i < 2; ++i) {
                setListGlobal(odds, i ? 25 : 100);
                items.rng().seed(k);
                items.resolve(list, 1, 5, a[i]);
                next[i] = items.rng()();
            }
            same = same && next[0] == next[1] && total(a[1]) >= total(a[0]);
        }
        check(same && ammo10, "y no mueve las tiradas de lo demás");
    }
    setListGlobal(odds, 100);

    GameData gd;
    QuestDb db;
    CellScene sc;
    if (!db.load(esm, &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, cell, sc, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    std::printf("== matando a todos en %s\n", cell.c_str());
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    if (!p.start() || !p.go(F(cell.c_str()))) return 1;
    p.tick(0.02f);  // hasta el primer paso no se sabe quién hay en la celda
    w.setScene(&sc, &cw);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    // Cuánto lleva cada uno de cada cosa (sin el orden ni el desgaste)
    using Bag = std::map<uint32_t, int>;
    auto bagOf = [](CharacterSystem& cs, uint32_t id) {
        Bag b;
        for (const InvEntry& e : cs.inventory(id).items()) b[e.form] += e.count;
        return b;
    };
    // Lo que dicen los datos que le toca a este al morir
    auto due = [&](uint32_t id, Bag b) {
        LeveledScope scope(id);
        for (const auto& [f, n] : items.deathItems(p.w->baseOf(id), currentSpawn().level)) b[f] += n;
        return b;
    };
    auto feral = [&](uint32_t id) {
        LeveledScope scope(id);
        const Record* r = esm.byFormId(pickLeveled(esm, p.w->baseOf(id), fourcc("CREA")));
        return r && esm.editorId(*r).find("Ghoul") != std::string::npos;
    };
    std::map<uint32_t, Bag> bodies;
    auto killAll = [&](bool print) {
        int killed = 0, dropped = 0, twice = 0, wrong = 0, ferals = 0, bare = 0, early = 0;
        bodies.clear();
        for (uint32_t id : p.w->actorsInPlayerCell()) {
            if (id == P || p.w->isDead(id)) continue;
            const Bag before = bagOf(p.cs, id), want = due(id, before);
            p.w->killActor(id, killed % 2 ? P : 0);
            if (!p.w->isDead(id)) continue;
            const Bag after = bagOf(p.cs, id);
            p.w->killActor(id, P);
            twice += bagOf(p.cs, id) != after;
            ++killed, dropped += after != before, wrong += after != want;
            if (feral(id)) ++ferals, bare += after.empty(), early += !before.empty();
            if (print) {
                std::printf("    %08X %-24s en vida %zu, muerto:", id, p.cs.formName(p.w->baseOf(id)).c_str(), before.size());
                for (const auto& [f, n] : after) std::printf(" %s x%d%s,", p.cs.formName(f).c_str(), n, before.count(f) ? "" : " (al morir)");
                std::puts("");
            }
            bodies[id] = after;
        }
        std::printf("    %d muertos, %d sueltan algo; %d necrófagos, %d vacíos, %d con algo en vida\n", killed, dropped, ferals, bare, early);
        check(killed > 0 && !twice && !wrong, "sueltan lo que dicen los datos, una sola vez, los mate quien los mate");
        check(!bare && !early, "ningún necrófago vacío, ni con el botín en vida");
    };
    killAll(true);

    std::puts("== guardar y cargar");
    if (!bodies.empty()) {  // a uno ya lo han vaciado
        const uint32_t id = bodies.begin()->first;
        for (const auto& [f, n] : bodies[id]) p.cs.removeItem(id, f, n, true);
        check(bagOf(p.cs, id).empty(), "se vacía uno");
        bodies[id].clear();
    }
    const std::map<uint32_t, Bag> first = bodies;
    auto same = [&](Player& q) {
        int n = 0;
        for (const auto& [id, b] : first) n += q.w->isDead(id) && bagOf(q.cs, id) == b;
        return n == int(first.size());
    };
    const std::vector<uint8_t> save = p.w->saveGame();
    {
        CombatWorld w2(esm, gd);
        Player q(esm, db, "Alice");
        GameHooks h2;
        h2.actors = &q.cs, h2.character = &q.cs, h2.combat = &w2;
        q.w->setHooks(h2);
        restoreSpawns({});  // como al abrir la aplicación
        const bool ok = q.w->loadGame(save, &err);
        q.w->cellReady(true);
        w2.setScene(&sc, &cw);
        for (int i = 0; i < 20; ++i) q.tick(0.05f);
        check(ok && same(q), "en una partida recién abierta, los muertos siguen muertos y con lo mismo");
        for (const auto& [id, b] : first) q.w->killActor(id, P);
        check(same(q), "y volver a matarlos no añade nada");
        const std::vector<uint8_t> again = q.w->saveGame();
        const bool ok2 = q.w->loadGame(again, &err);
        q.w->cellReady(true);
        for (int i = 0; i < 20; ++i) q.tick(0.05f);
        check(ok2 && same(q), "guardada y cargada otra vez, igual");
    }

    std::puts("== la celda se restablece");
    int respawns = 0;  // los que los datos dejan reaparecer
    for (const auto& [id, b] : first)
        if (const Record* r = esm.byFormId(p.w->baseOf(id)); r && esm.subRecords(*r, subs, scratch))
            for (const SubRecord& x : subs)
                if (x.type == fourcc("ACBS") && x.size >= 1 && (x.data[0] & 8)) ++respawns;
    check(p.w->loadGame(save, &err), "se carga la de los muertos " + err);
    p.w->cellReady(true), p.tick(0.02f);
    w.setScene(nullptr, nullptr);
    auto comeBack = [&](double days) {
        const bool out = p.go(F("MegatonCratersideSupply"));
        p.tick(0.02f);
        const uint32_t day = F("GameDaysPassed");
        p.w->quests().setGlobal(day, p.w->quests().getGlobal(day) + days);
        const bool in = p.go(F(cell.c_str()));
        p.tick(0.02f);
        w.setScene(&sc, &cw);
        return out && in;
    };
    // Casi todas las zonas dicen que no se restablecen nunca: con el permiso de un guion (SetZoneRespawns)
    if (const Record* r = esm.byEditorId(cell); r && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& x : subs)
            if (x.type == fourcc("XEZN") && x.size >= 4) {
                ScriptCall c;
                c.op = 0x11EA, c.args.resize(2);
                c.args[0].kind = ScriptArg::kForm;
                std::memcpy(&c.args[0].form, x.data, 4);
                c.args[1].num = 1;
                p.w->call(c);
            }
    check(comeBack(0.5) && same(p), "al volver a las doce horas, los mismos muertos con lo mismo");
    for (int round = 1; round <= 2; ++round) {
        w.setScene(nullptr, nullptr);
        if (!check(comeBack(4), "vuelta " + std::to_string(round) + ", cuatro días después")) break;
        int back = 0, extra = 0;
        for (const auto& [id, b] : first) {
            if (p.w->isDead(id)) continue;
            ++back;
            Bag fresh;
            LeveledScope scope(id);
            for (const auto& [f, n] : items.contents(p.w->baseOf(id), currentSpawn().level)) fresh[f] += n;
            extra += bagOf(p.cs, id) != fresh;
        }
        std::printf("    reaparecen %d de %d que pueden (%zu muertos)\n", back, respawns, first.size());
        check(back == respawns && !extra, "los que reaparecen llevan lo suyo de nuevas, nada del muerto de antes");
        if (!back) break;
        killAll(false);
    }
    std::printf("%s (%d fallos)\n", failures ? "MAL" : "bien", failures);
    return failures ? 1 : 0;
}
