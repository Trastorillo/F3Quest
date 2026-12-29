// f3info muertos <Data>
// Los cadáveres colocados en los datos (salud 0 o postura guardada, XRGD): que todos salgan muertos, en su sitio y tendidos como los
// dejaron. Con el mundo, el iniciado Jennings (donde se conoce a Sarah Lyons): muerto, con su pistola, y también al cargar. Y la
// servoarmadura: sin entrenamiento no se pone, la que ya se lleva se queda, y con él, sí.
#include "coop_player.h"

#include "world/actor.h"
#include "world/combat.h"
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
            float at[3] = {0, 0, 0};
            if (r && esm.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs) {
                    saved |= s.type == fourcc("XRGD");
                    if (s.type == fourcc("DATA") && s.size >= 24) std::memcpy(at, s.data, sizeof(at));
                }
            if (!saved) continue;
            if (!c.ragdoll) {
                ++unposed, std::printf("    %08X %s: sin su postura\n", c.ref, where().c_str());
                continue;
            }
            ++posed;
            std::vector<Ragdoll::Capsule> caps;
            c.ragdoll->capsules(caps);
            float lo = 1e30f, hi = -1e30f;
            for (const auto& k : caps) lo = std::min({lo, k.a[2] - k.r, k.b[2] - k.r}), hi = std::max({hi, k.a[2] + k.r, k.b[2] + k.r});
            high.push_back(hi - lo), under.push_back(at[2] - lo);
            far += std::hypot(c.pos[0] - at[0], c.pos[1] - at[1]) > 60 || !(lo < at[2] + 10) || !(hi > at[2] - 10);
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
