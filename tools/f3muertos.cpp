// f3info muertos <Data>
// Los cadáveres colocados en los datos (salud 0 o postura guardada, XRGD): que todos salgan muertos, en su sitio y tendidos como los
// dejaron. Con el mundo, el iniciado Jennings (donde se conoce a Sarah Lyons): muerto, con su pistola, y también al cargar. Y la
// servoarmadura: sin entrenamiento no se pone, la que ya se lleva se queda, y con él, sí.
#include "coop_player.h"

#include "world/actor.h"
#include "world/combat.h"
#include "world/exterior.h"
#include "world/ragdoll.h"

namespace {
constexpr uint32_t kJennings = 0x20AEF;

void placedBodies(const EsmFile& esm, const GameData& gd) {
    std::vector<const Record*> refs;
    size_t people = 0;
    for (const Record& r : esm.records())
        if ((r.type == fourcc("ACHR") || r.type == fourcc("ACRE")) && placedDead(esm, r)) refs.push_back(&r), people += r.type == fourcc("ACHR");
    std::printf("== %zu cadáveres colocados (%zu personas)\n", refs.size(), people);
    int alive = 0, unposed = 0, far = 0, tall = 0, posed = 0, built = 0;
    std::vector<float> high, under;
    for (size_t from = 0; from < refs.size(); from += 80) {
        CellScene sc;
        addReferences(esm, gd, {refs.begin() + from, refs.begin() + std::min(refs.size(), from + 80)}, sc);
        CombatWorld w(esm, gd);
        w.setScene(&sc, nullptr);
        for (const Combatant& c : w.combatants()) {
            ++built;
            const Record* r = esm.byFormId(c.ref);
            const Record* cell = r ? esm.cellOf(*r) : nullptr;
            const auto where = [&] { return c.edid + (cell ? " en " + esm.editorId(*cell) : std::string()); };
            alive += c.state != Combatant::kDead || !w.isDead(c.ref);
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            bool saved = false;
            float at[3] = {0, 0, 0}, off = 0;  // off: lo que la postura misma aparta el cuerpo de la referencia
            if (r && esm.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs) {
                    if (s.type == fourcc("XRGD") && s.size >= 28) {
                        float t[3];
                        std::memcpy(t, s.data + 4, sizeof(t));
                        const float* m = sc.placements[size_t(c.placement)].m;
                        saved = true, off = std::hypot(t[0], t[1], t[2]) * std::hypot(m[0], m[1], m[2]);
                    }
                    if (s.type == fourcc("DATA") && s.size >= 24) std::memcpy(at, s.data, sizeof(at));
                }
            if (!saved) continue;
            if (!c.ragdoll) {
                const NifModel* sk = nullptr;
                if (const Placement& pl = sc.placements[size_t(c.placement)]; size_t(pl.model) < sc.modelRig.size() && sc.modelRig[size_t(pl.model)] >= 0)
                    sk = sc.rigs[size_t(sc.modelRig[size_t(pl.model)])].skeleton.get();
                ++unposed, std::printf("    %08X %s: sin su postura (esqueleto de %zu cuerpos)\n", c.ref, where().c_str(), sk && sk->ragdoll ? sk->ragdoll->bodies.size() : size_t(0));
                continue;
            }
            ++posed;
            std::vector<Ragdoll::Capsule> caps;
            c.ragdoll->capsules(caps);
            float lo = 1e30f, hi = -1e30f;
            for (const auto& k : caps) lo = std::min({lo, k.a[2] - k.r, k.b[2] - k.r}), hi = std::max({hi, k.a[2] + k.r, k.b[2] + k.r});
            high.push_back(hi - lo), under.push_back(at[2] - lo);
            if (std::hypot(c.pos[0] - at[0], c.pos[1] - at[1]) > 60 + off || !(lo < at[2] + 10) || !(hi > at[2] - 10))
                ++far, std::printf("    %08X %s: a (%.0f, %.0f) de su referencia, z %+.0f..%+.0f\n", c.ref, where().c_str(), c.pos[0] - at[0], c.pos[1] - at[1], lo - at[2], hi - at[2]);
            if (!c.creature && hi - lo > 95) ++tall, std::printf("    %08X %s: alto %.0f\n", c.ref, where().c_str(), hi - lo);
            if (c.ref == kJennings)
                for (const auto& k : caps) std::printf("    Jennings %d: (%.0f, %.0f, %.0f) - (%.0f, %.0f, %.0f) r %.0f\n", k.body, k.a[0], k.a[1], k.a[2], k.b[0], k.b[1], k.b[2], k.r);
        }
    }
    std::sort(high.begin(), high.end()), std::sort(under.begin(), under.end());
    const auto at = [](const std::vector<float>& v, float k) { return v.empty() ? 0.0f : v[size_t(k * float(v.size() - 1))]; };
    std::printf("    montados %d, con su postura %d; alto 10/50/90 %%: %.0f %.0f %.0f; lo que queda por debajo de la referencia: %.0f %.0f %.0f\n", built, posed,
                at(high, 0.1f), at(high, 0.5f), at(high, 0.9f), at(under, 0.1f), at(under, 0.5f), at(under, 0.9f));
    check(built > 0 && !alive, "todos salen muertos (" + std::to_string(alive) + " vivos)");
    check(!unposed, "y con la postura que traen guardada (" + std::to_string(unposed) + " sin ella)");
    check(!far, "en su sitio (" + std::to_string(far) + " fuera)");
    std::printf("    %d personas con más de 95 de alto (sentadas, colgadas...)\n", tall);
}
}  // namespace

// Los muertos de una escena, como los deja el combate, para las capturas (render, extrender). F3_MATAR=texto mata antes a más,
// y F3_A_MEDIAS=1 deja la celda y vuelve cuando apenas han empezado a caer
void layPlacedDead(const EsmFile& esm, const GameData& gd, CellScene& sc) {
    if (std::getenv("F3_SIN_MUERTOS")) return;  // como hasta la 2.4.1: de pie
    CombatWorld w(esm, gd);
    CollisionWorld cw;
    const char* kill = std::getenv("F3_MATAR");  // los de ese nombre (texto dentro del EditorID) mueren con el jugador lejos
    if (kill) cw.build(sc);
    w.setScene(&sc, kill ? &cw : nullptr);
    if (kill) {
        PlayerCombatInput far;
        for (float& v : far.feet) v = 1e5f;
        std::memcpy(far.eye, far.feet, sizeof(far.eye));
        w.playerInput(far);
        const bool half = std::getenv("F3_A_MEDIAS") != nullptr;
        if (half) std::memset(far.feet, 0, sizeof far.feet), w.ragdollLimits.maxActive = 20, w.ragdollLimits.maxDistance = 1e9f;
        std::vector<uint32_t> refs;
        for (const Combatant& c : w.combatants())
            if (c.state != Combatant::kDead && c.edid.find(kill) != std::string::npos) refs.push_back(c.ref);
        for (uint32_t ref : refs) {
            w.kill(ref, 0);
            for (int i = 0; i < 72 * 5 && !half; ++i) w.tick(1.0f / 72);
        }
        if (half) {
            for (int i = 0; i < 18; ++i) w.tick(1.0f / 72);
            w.setScene(nullptr, nullptr), w.setScene(&sc, &cw), w.playerInput(far);
            for (int i = 0; i < 72 * 13; ++i) w.tick(1.0f / 72);
        }
    }
    for (const Combatant& c : w.combatants()) {
        if (c.state != Combatant::kDead) continue;
        Placement& p = sc.placements[size_t(c.placement)];
        std::vector<NifXform> pose;
        if (!w.actorPose(&sc, c.placement, pose)) continue;
        const size_t was = size_t(p.model);
        NifModel m = sc.models[was];
        const std::pair<const std::vector<NifXform>*, const NifModel*> ctx{&pose, sc.rigs[size_t(sc.modelRig[was])].skeleton.get()};
        poseSkinnedShapes(m, [](const void* x, const std::string& bone, NifXform& out) {
            const auto& q = *static_cast<const std::pair<const std::vector<NifXform>*, const NifModel*>*>(x);
            const int n = q.second->findNode(bone);
            if (n < 0 || size_t(n) >= q.first->size()) return false;
            return out = (*q.first)[size_t(n)], true;
        }, &ctx);
        p.model = int(sc.models.size());
        sc.models.push_back(std::move(m));
        sc.modelKeys.push_back(std::string(sc.modelKeys[was]));
        sc.shapeTexture.push_back(std::vector<int>(sc.shapeTexture[was]));
        sc.modelRig.resize(sc.models.size(), -1);
        std::printf("  muerto %08X %s en (%.0f, %.0f, %.0f)%s\n", c.ref, c.edid.c_str(), p.center[0], p.center[1], c.pos[2], c.ragdoll ? ", con su postura" : "");
    }
}

int muertosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    placedBodies(esm, gd);

    const auto F = [&](const char* e) { const Record* r = esm.byEditorId(e); return r ? r->formId : 0u; };
    std::puts("== el iniciado Jennings, en el mundo");
    Player p(esm, db, "Alice");
    CombatWorld w(esm, gd);
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    if (!check(p.start(), "empieza la partida")) return 1;
    check(p.w->enabled(kJennings) && p.w->isDead(kJennings), "está, y está muerto");
    const auto armed = [&](Player& q) {
        for (const InvEntry& e : q.cs.inventory(kJennings).items())
            if (const Record* r = esm.byFormId(e.form); r && r->type == fourcc("WEAP")) return q.cs.formName(e.form);
        return std::string();
    };
    std::string bag;
    for (const InvEntry& e : p.cs.inventory(kJennings).items()) bag += " " + p.cs.formName(e.form) + " x" + std::to_string(e.count);
    std::printf("    lleva:%s\n", bag.c_str());
    check(!armed(p).empty(), "con su pistola láser encima");

    // Los de RobCo (MS03) nacen muertos y el ordenador central los resucita: siguen en pie al volver a la celda y al cargar
    std::puts("== un protectrón resucitado");
    constexpr uint32_t kRisen = 0x4B36D, kStill = 0x4B36C;
    const auto stands = [&](CombatWorld& cw, uint32_t id) {
        CellScene sc;
        addReferences(esm, gd, {esm.byFormId(id)}, sc);
        cw.setScene(&sc, nullptr);
        const Combatant* c = cw.combatant(id);
        const bool up = c && c->state != Combatant::kDead;
        cw.setScene(nullptr, nullptr);
        return up;
    };
    for (uint32_t id : {kRisen, kStill}) p.w->enabled(id);  // las mira por primera vez, como un guion
    check(p.w->isDead(kRisen) && p.w->isDead(kStill) && !stands(w, kRisen), "nacen muertos");
    ScriptCall c;
    c.op = 0x108C;  // Resurrect
    c.target = kRisen;
    p.w->call(c);
    check(!p.w->isDead(kRisen) && stands(w, kRisen), "resucitado, y en pie al volver a su celda");
    check(p.w->isDead(kStill) && !stands(w, kStill), "el otro sigue muerto");

    std::puts("== la servoarmadura");
    const uint32_t armor = F("ArmorPower"), helmet = F("ArmorPowerHelmet"), leather = F("ArmorLeather"), perk = F("PowerArmorTraining");
    for (uint32_t f : {armor, helmet, leather}) p.cs.addItem(P, f, 1, true);
    check(!p.w->powerArmorTrained(), "al empezar no se sabe llevar");
    check(!p.cs.useItem(armor) && !p.cs.isEquipped(P, armor), "no deja ponérsela");
    check(!p.cs.useItem(helmet) && !p.cs.isEquipped(P, helmet), "ni el casco");
    check(p.cs.useItem(leather) && p.cs.isEquipped(P, leather), "la de cuero, sí");
    p.cs.equipItem(P, armor, false, true);  // como quien ya la llevaba en su partida
    const std::vector<uint8_t> save = p.w->saveGame();
    {
        Player q(esm, db, "Alice");
        CombatWorld w2(esm, gd);
        GameHooks h2;
        h2.actors = &q.cs, h2.character = &q.cs, h2.combat = &w2;
        q.w->setHooks(h2);
        check(q.w->loadGame(save, &err), "se carga " + err);
        check(q.w->isDead(kJennings) && armed(q) == armed(p), "Jennings sigue muerto y con lo mismo");
        check(!q.w->isDead(kRisen) && stands(w2, kRisen) && q.w->isDead(kStill), "el protectrón resucitado sigue en pie, y el otro muerto");
        check(q.cs.isEquipped(P, armor), "la que se llevaba puesta sigue puesta");
        check(q.cs.useItem(armor) && !q.cs.isEquipped(P, armor) && q.cs.itemCount(P, armor) == 1, "se puede quitar, y no se pierde");
        check(!q.cs.useItem(armor), "y no volver a ponérsela");
        q.cs.addPerk(perk);
        for (int i = 0; i < 20; ++i) q.tick(0.1f);
        check(q.w->powerArmorTrained(), "con la ventaja (Gunny, o Operation: Anchorage) ya se sabe");
        check(q.cs.useItem(armor) && q.cs.isEquipped(P, armor), "se la pone");
        check(q.cs.useItem(helmet) && q.cs.isEquipped(P, helmet), "y el casco");
        const std::vector<uint8_t> again = q.w->saveGame();
        Player z(esm, db, "Alice");
        check(z.w->loadGame(again, &err) && z.w->powerArmorTrained(), "y al cargar lo sigue sabiendo " + err);
    }
    std::printf("%s (%d fallos)\n", failures ? "MAL" : "bien", failures);
    return failures ? 1 : 0;
}
