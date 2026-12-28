// f3info ventajas <Data> --lista      todas las ventajas con lo que hacen, y lo que el port no aplica
// f3info ventajas <Data> [celda] [captura.png]
// Las ventajas que actúan fuera de los números del personaje, con el mundo, el personaje y el combate de verdad en una celda
// con saqueadores y minas (SuperDuperMart), y la luz del Pip-Boy: cuánto alumbra y cuánto se le ve con ella.
#include "coop_player.h"

#include <set>

#include "world/spot.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/effects.h"
#include "world/exposure.h"

#define CHECK(cond, what) do { const bool ok_ = (cond); check(ok_, what); } while (0)

namespace {

// Lo que pide el combate al mundo, con el Stranger a la vista (aquí nadie pinta a los que aparecen: hace de él otro de la celda)
struct Visits : WorldEvents {
    CombatWorld* w = nullptr;
    WorldEvents* to = nullptr;
    void actorDied(uint32_t ref, uint32_t killer) override { to->actorDied(ref, killer); }
    void actorHit(uint32_t ref, uint32_t attacker, uint32_t weapon) override { to->actorHit(ref, attacker, weapon); }
    void combatStarted(uint32_t ref, uint32_t target) override { to->combatStarted(ref, target); }
    void combatEnded(uint32_t ref) override { to->combatEnded(ref); }
    void grabbed(uint32_t ref, bool grab) override { to->grabbed(ref, grab); }
    uint32_t standIn = 0, came = 0, left = 0;
    uint32_t strangerComes(const float pos[3], float yaw) override {
        w->placeActor(standIn, pos, yaw);
        return came = standIn;
    }
    void strangerLeaves(uint32_t ref) override { left = ref; }
};

// Qué hace cada ventaja según los datos. "SIN HACER": un punto del juego o una función que nadie mira en el port
int listPerks(const EsmFile& esm) {
    EffectDb db(esm);
    const std::set<int> done = {entry::WeaponDamage, entry::CritChance, entry::CritDamage, entry::MineExplodes, entry::LimbDamage, entry::HitChance,
        entry::Experience, entry::SkillPoints, entry::BookSkill, entry::BuyPrice, entry::RetryTerminal, entry::DeathItems,
        entry::MaxCarry, entry::AddictionChance, entry::ChemDuration, entry::DrinkRadiation, 27 /* activar */, entry::Stranger, entry::ParalyzingPalm,
        entry::SilentRunning, entry::RetryLock, entry::ConcentratedFire, entry::GunSpread, entry::ActionPoints, entry::EnemyCritChance};
    int missing = 0;
    for (uint32_t id : db.playablePerks()) {
        const Perk* p = db.perk(id);
        std::printf("%s (%s) nivel %d, %d rangos\n", p->name.c_str(), p->edid.c_str(), p->minLevel, p->ranks);
        for (const PerkEffect& e : p->effects) {
            std::printf("  rango %d, prioridad %d: ", e.rank + 1, e.priority);
            if (e.kind == 0) {
                const Record* q = esm.byFormId(e.form);
                std::printf("etapa %d de %s\n", e.stage, q ? esm.editorId(*q).c_str() : "?");
            } else if (e.kind == 1) {
                const EffectSource* s = db.source(e.form);
                std::printf("habilidad %s\n", s ? s->name.c_str() : "?");
                for (size_t i = 0; s && i < s->effects.size(); ++i) {
                    const Effect& f = s->effects[i];
                    std::printf("      tipo %d, valor %s %s%g%s, %zu condiciones\n", int(f.kind), f.av >= 0 ? av::codeName(f.av) : "-", f.detrimental ? "-" : "+",
                                f.magnitude, f.recover ? "" : " (por segundo si se gasta)", f.conditions.size());
                }
            } else {
                const bool ok = done.count(e.point) && (e.function <= 3 || e.list || e.point == 27);
                missing += !ok;
                std::printf("punto %d, función %d, %g%s\n", e.point, e.function, e.value, ok ? "" : "   SIN HACER");
            }
        }
    }
    std::printf("%d efectos sin hacer\n", missing);
    return 0;
}

// Las que abren un menú, cogidas con el de subir de nivel delante
void levelUpMenus(Player& p, uint32_t training, uint32_t tag) {
    CharacterSystem& cs = p.cs;
    CharacterMenus& menu = cs.menus();
    auto steps = [&](int n) { for (int i = 0; i < n; ++i) p.tick(0.05f); };
    auto down = [&](int n) { for (int i = 0; i < n; ++i) menu.input(MenuInput::Down); };
    auto pick = [&](uint32_t perk) {  // sube de nivel y coge esa
        cs.rewardXP(int(cs.xpForNextLevel() - cs.player().base(av::XP)) + 1);
        for (int i = 0; i < 40 && menu.kind() != CharacterMenus::kLevelUp; ++i) steps(1);
        for (int i = 0; i < 13; ++i) { for (int k = 0; k < 30; ++k) menu.input(MenuInput::Right); down(1); }
        menu.input(MenuInput::Accept);
        const std::vector<uint32_t> all = cs.perkChoices();
        const auto at = std::find(all.begin(), all.end(), perk);
        if (menu.kind() != CharacterMenus::kLevelUp || at == all.end()) return false;
        down(int(at - all.begin()));
        menu.input(MenuInput::Accept);
        steps(2);
        return cs.perkRank(perk) > 0;
    };
    const double was = cs.getBaseAV(P, av::Strength), other = cs.getBaseAV(P, av::Luck);
    CHECK(pick(training) && menu.kind() == CharacterMenus::kSpecial, "Intense Training: al cerrar el nivel sale el libro");
    menu.input(MenuInput::Accept), menu.input(MenuInput::Left);
    CHECK(menu.kind() == CharacterMenus::kSpecial, "no se cierra sin gastar el punto");
    menu.input(MenuInput::Right), menu.input(MenuInput::Right);
    down(7);
    menu.input(MenuInput::Accept);
    steps(2);
    CHECK(!menu.open() && !p.w->hookMenuOpen() && !p.w->menuOpen(), "y se cierra al gastarlo");
    CHECK(cs.getBaseAV(P, av::Strength) == was + 1 && cs.getBaseAV(P, av::Luck) == other, "un punto más de Fuerza, y nada más");
    if (!tag) return;
    while (cs.player().level() < 16) cs.rewardXP(int(cs.xpForNextLevel() - cs.player().base(av::XP)) + 1);
    cs.autoLevelUp();
    if (cs.perkRank(tag)) cs.removePerk(tag);
    steps(2);
    for (int i = 0; i < 40 && menu.open(); ++i) {  // lo que hayan dejado abierto las de en medio
        for (int k = 0; k < 14; ++k) menu.input(MenuInput::Right), menu.input(MenuInput::Accept), down(1);
        menu.input(MenuInput::Accept);
        steps(1);
    }
    const std::set<int> tags = cs.player().tags();
    CHECK(pick(tag) && menu.kind() == CharacterMenus::kTags, "Tag!: sale la lista de habilidades");
    for (int k = 0; k < 13; ++k) menu.input(MenuInput::Accept), down(1);
    menu.input(MenuInput::Accept);
    steps(2);
    const std::set<int> now = cs.player().tags();
    CHECK(!menu.open() && now.size() == tags.size() + 1 && std::includes(now.begin(), now.end(), tags.begin(), tags.end()), "una destacada más, y las de antes se quedan");
}

// Las que no hacen nada por sí mismas (lo pregunta otro: una condición o un guion), las de guion y las que ponen una etapa.
// Con otro jugador, al aire libre y sin combate: cambian al personaje para siempre
void scriptPerks(const EsmFile& esm, const QuestDb& db) {
    std::puts("== las que van por guiones y condiciones");
    CombatHooks fight;
    Player q(esm, db, "Bob");
    GameHooks h;
    h.actors = &q.cs, h.character = &q.cs, h.combat = &fight;
    q.w->setHooks(h);
    CharacterSystem& cs = q.cs;
    auto F = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r) check(false, std::string("no está ") + edid);
        return r ? r->formId : 0u;
    };
    if (!q.start() || !q.go(0x3C)) return void(check(false, "al yermo"));
    const std::map<std::string, int> before = q.w->unsupported();
    auto ask = [&](uint16_t fn, uint32_t param, uint32_t who, float value) {
        Condition c;
        c.function = fn, c.param1 = param, c.value = value;
        return q.w->conditions({c}, who, P);
    };
    auto run = [&](float secs) {
        for (float t = 0; t < secs; t += 0.1f) {
            q.tick(0.1f);
            for (int i = 0; i < 8 && q.w->menuOpen(); ++i) q.w->pressButton(0), q.tick(0.01f);  // los avisos paran el mundo
        }
    };
    auto hourIs = [&](double to) { q.w->advanceHours(std::fmod(to - q.w->hour() + 24, 24)); };
    auto value = [&](int a) { return cs.getAV(P, a); };
    char text[200];
    cs.setAV(P, av::Health, 5000), cs.restoreAV(P, av::Health, 1e6);
    run(1);

    // Child at Heart: cada respuesta que pregunta por ella
    {
        const uint32_t perk = F("ChildAtHeart");
        std::vector<Condition> asks;
        for (const auto& [id, info] : db.infos)
            for (const Condition& c : info.conditions)
                if (c.function == 449 && c.param1 == perk) asks.push_back(c);
        auto results = [&] { std::vector<bool> r; for (const Condition& c : asks) r.push_back(q.w->conditions({c}, F("LucasSimmsRef"), P)); return r; };
        const std::vector<bool> without = results();
        cs.addPerk(perk);
        const std::vector<bool> with = results();
        cs.removePerk(perk);
        int turned = 0, fighting = 0;
        for (size_t i = 0; i < asks.size(); ++i) {
            turned += without[i] != with[i], fighting += asks[i].runOn == 3;  // esas, al objetivo del combate, que aquí no hay
        }
        std::snprintf(text, sizeof text, "Child at Heart: cambia %d condiciones de diálogo de %zu (%d son para peleas)", turned, asks.size(), fighting);
        CHECK(turned > 0 && turned + fighting == int(asks.size()), text);
    }
    // Fast Metabolism
    {
        auto cure = [&] {
            cs.damageAV(P, av::Health, 1000);
            const double was = value(av::Health);
            cs.castOnSelf(P, F("Stimpak"));
            return value(av::Health) - was;
        };
        const double plain = cure();
        cs.addPerk(F("FastMetabolism"));
        const double more = cure();
        cs.removePerk(F("FastMetabolism"));
        std::snprintf(text, sizeof text, "Fast Metabolism: el estimulante cura un 20 %% más (%.1f -> %.1f)", plain, more);
        CHECK(plain > 0 && std::fabs(more / plain - 1.2) < 0.01, text);
    }
    // Party Boy/Girl: sin abstinencia del alcohol; Rad Tolerance: sin lo malo de la primera radiación
    auto spared = [&](const char* perk, int a, const char* what) {
        run(1);
        const double bad = value(a);
        cs.addPerk(F(perk));
        run(1);
        const double good = value(a);
        cs.removePerk(F(perk));
        std::snprintf(text, sizeof text, "%s: %s (%s %.0f -> %.0f)", perk, what, av::codeName(a), bad, good);
        CHECK(good == bad + 1, text);
    };
    const uint32_t hangover = F("WithdrawalAlcohol");
    cs.addSpell(P, hangover);
    spared("DLC03PartyBoy", av::Agility, "sin la abstinencia del alcohol");
    spared("DLC03PartyGirl", av::Agility, "sin la abstinencia del alcohol");
    cs.removeSpell(P, hangover);
    cs.damageAV(P, av::RadiationRads, 250);
    spared("DLC03RadTolerance", av::Endurance, "sin efectos de la primera radiación");

    // Las que tienen guion propio. Primero sin ellas, el mismo rato
    auto gains = [&](const char* perk, int a, float secs) {
        run(1);
        const double was = value(a);
        run(secs);
        const double alone = value(a) - was;
        cs.addPerk(F(perk));
        run(1);
        const double from = value(a);
        run(secs);
        const double with = value(a) - from;
        cs.removePerk(F(perk));
        return with - alone;
    };
    const double rads = gains("DLC03RadAbsorption", av::RadiationRads, 40);
    std::snprintf(text, sizeof text, "Rad Absorption: en 40 s la radiación baja 2 (%.2f)", rads);
    CHECK(rads < -1.8 && rads > -2.2, text);
    cs.restoreAV(P, av::RadiationRads, 1e4);
    cs.damageAV(P, av::Health, 1000);
    hourIs(12);
    const double sun = gains("SolarPowered", av::Health, 20);
    cs.addPerk(F("SolarPowered")), run(1);
    const double strong = value(av::Strength);
    hourIs(22), run(1);
    const double weak = value(av::Strength);
    cs.removePerk(F("SolarPowered"));
    const double night = gains("SolarPowered", av::Health, 20);
    std::snprintf(text, sizeof text, "Solar Powered: en 20 s cura %.2f de día y %.2f de noche; Fuerza %.0f y %.0f", sun, night, strong, weak);
    CHECK(sun > 1.8 && sun < 2.2 && night == 0 && strong == weak + 2, text);
    cs.damageAV(P, av::ActionPoints, 1e4);
    cs.setAV(P, av::ActionPoints, 1000);
    cs.damageAV(P, av::ActionPoints, 900);
    const double points = gains("DLC03NervesOfSteel", av::ActionPoints, 20);
    std::snprintf(text, sizeof text, "Nerves of Steel: en 20 s, %.2f puntos de acción más", points);
    CHECK(points > 1.8 && points < 2.2, text);

    // Las dos que mira el guion de DLC03CreatorQuest, y dormir en cualquier cama
    const uint32_t cola = F("NukaCola"), quantum = F("MS05NukaColaQtm");
    cs.addItem(P, cola, 25 - cs.itemCount(P, cola), true);
    run(12);
    const int idle = cs.itemCount(P, cola), had = cs.itemCount(P, quantum);
    cs.addPerk(F("DLC03QuantumChemist"));
    run(12);
    CHECK(idle == 25 && cs.itemCount(P, cola) == 5 && cs.itemCount(P, quantum) == had + 2, "Quantum Chemist: 25 Nuka-Colas son 2 Quantum y 5 de las otras");
    cs.removePerk(F("DLC03QuantumChemist"));
    const uint32_t rested = F("WellRestedPerk");
    auto sleep = [&] {
        q.w->passHours(8, true);
        run(12);
        return cs.perkRank(rested) > 0;
    };
    const bool slept = sleep();
    cs.addPerk(F("DLC03DeepSleep"));
    CHECK(!slept && sleep(), "Deep Sleep: descansa bien en cualquier cama, y sin ella no");
    cs.removePerk(F("DLC03DeepSleep"));
    if (cs.perkRank(rested)) cs.removePerk(rested);
    // Puppies!: Dogmeat muerto y lejos; el guion mira con un menú delante
    {
        const uint32_t dog = F("DogmeatRef");
        auto pause = [&] {
            cs.openPauseMenu();
            for (int i = 0; i < 10; ++i) q.tick(0.1f);
            cs.closeMenu();
            q.tick(0.1f);
            return fight.isDead(dog);
        };
        fight.kill(dog, 0);
        const bool gone = pause();
        cs.addPerk(F("DLC03Puppies"));
        const bool still = pause();
        CHECK(gone && !still && q.w->isTeammate(dog), "Puppies!: vuelve Dogmeat, y de compañero");
        cs.removePerk(F("DLC03Puppies"));
    }

    // Las que ponen una etapa
    {
        // Animales de esa facción: 0 y 1 no son amigos, 3 amigo, 2 aliado
        const uint32_t pals = F("AnimalFriendFaction");
        std::vector<uint32_t> beasts;
        for (const Record& r : esm.records())
            if (r.type == fourcc("ACRE") && beasts.size() < 40 && ask(71, pals, r.formId, 1)) beasts.push_back(r.formId);
        auto all = [&](int want) { return std::all_of(beasts.begin(), beasts.end(), [&](uint32_t b) { return q.w->reaction(b, P) == want; }); };
        const bool foes = std::none_of(beasts.begin(), beasts.end(), [&](uint32_t b) { return q.w->reaction(b, P) >= 2; });
        cs.addPerk(F("AnimalFriend"));
        const bool calm = all(3);
        cs.addPerk(F("AnimalFriend"));
        std::snprintf(text, sizeof text, "Animal Friend: %zu animales, amigos con un rango y aliados con dos", beasts.size());
        CHECK(!beasts.empty() && foes && calm && all(2), text);
    }
    auto shown = [&] {
        int n = 0;
        for (const auto& m : q.w->mapMarkers(true)) n += m.state > 0;
        return n;
    };
    const int seen = shown(), places = int(q.w->mapMarkers(true).size());
    cs.addPerk(F("Explorer"));
    std::snprintf(text, sizeof text, "Explorer: del mapa se ven %d sitios de %d, y con ella %d", seen, places, shown());
    CHECK(seen < places && shown() == places, text);
    // Lo que sale de una lista de objetos, de muchas veces, con la global de antes y la de después
    auto loot = [&](const char* list) {
        int n = 0;
        for (int i = 0; i < 400; ++i) {
            std::vector<std::pair<uint32_t, int>> out;
            cs.items().resolve(F(list), 1, 10, out);
            n += !out.empty();
        }
        return n;
    };
    for (const auto& [perk, list] : {std::pair("FortuneFinder", "CapsFortuneFinder"), std::pair("Scrounger", "Ammo308CaliberScrounger")}) {
        const int few = loot(list);
        cs.addPerk(F(perk));
        const int many = loot(list);
        std::snprintf(text, sizeof text, "%s: de 400 veces sale algo %d, y con ella %d", perk, few, many);
        CHECK(many > few, text);
    }
    const int level = cs.player().level();
    cs.addPerk(F("HereandNow"));
    CHECK(cs.player().level() == level + 1, "Here and Now: un nivel más");
    cs.autoLevelUp();
    q.tick(0.1f);
    const int low[7] = {1, 3, 4, 5, 6, 9, 10};
    cs.setSpecial(low);
    std::array<double, 7> was{};
    for (int i = 0; i < 7; ++i) was[size_t(i)] = cs.getPermanentAV(P, av::Strength + i);
    auto raised = [&](double to) {
        bool ok = true;
        for (int i = 0; i < 7; ++i) ok &= cs.getPermanentAV(P, av::Strength + i) == std::max(to, was[size_t(i)]);
        return ok;
    };
    cs.addPerk(F("DLC03NoWeakness"));
    CHECK(raised(5), "No Weakness: todo lo que no llega a 5, a 5");
    cs.addPerk(F("DLC03AlmostPerfect"));
    CHECK(raised(9), "Almost Perfect: todo a 9, y el 10 se queda");
    auto karma = [&](double start, const char* perk) {
        cs.setAV(P, av::Karma, start);
        cs.addPerk(F(perk));
        cs.removePerk(F(perk));
        return value(av::Karma);
    };
    const double evil = karma(1000, "DLC03DevilsHighway"), good = karma(-1000, "DLC03EscalatorToHeaven"), even = karma(-700, "DLC03KarmicRebalance");
    std::snprintf(text, sizeof text, "Karma: Devil's Highway 1000 -> %.0f, Escalator to Heaven -1000 -> %.0f, Karmic Rebalance -700 -> %.0f", evil, good, even);
    CHECK(evil <= -750 && good >= 750 && even == 0, text);
    cs.addPerk(F("DLC03Warmonger"));
    int notes = 0;
    for (const char* n : {"BottlecapMine", "DartGun", "DeathclawGauntlet", "NukaCocktail", "RailwayRifle", "RockitLauncher", "Shishkebab"})
        notes += cs.hasNote(F((std::string("Schematics") + n + "Note20").c_str()));
    CHECK(notes == 7, "Warmonger: los siete esquemas, en su mejor versión");
    std::string undone;
    for (const auto& [f, n] : q.w->unsupported())
        if (auto it = before.find(f); it == before.end() || it->second < n) undone += " " + f;
    std::printf("    funciones de guion sin hacer en todo esto:%s\n", undone.empty() ? " ninguna" : undone.c_str());
}

// Con el combate: la explosión de Nuclear Anomaly y lo que revienta Bloody Mess, con un blanco vivo a mano
void bloodyPerks(Player& p, CombatWorld& w, uint32_t ref, uint32_t mess, uint32_t nuclear) {
    std::puts("== a lo bruto");
    CharacterSystem& cs = p.cs;
    auto run = [&](float secs) { for (float t = 0; t < secs; t += 0.05f) p.tick(0.05f); };
    auto burst = [&] {  // de 40 muertes de un tiro normal en el pecho o la cabeza, en cuántas pierde algo
        int n = 0;
        for (int i = 0; i < 40; ++i) {
            w.resurrect(ref);
            Combatant& c = *w.combatant(ref);
            c.lastAttacker = P, c.lastDamage = 10, c.lastCrit = c.lastExplosive = false, c.lastWeapon = 0;
            c.killLimb = i % 2 ? kLimbHead1 : kLimbTorso;
            w.kill(ref, P);
            n += w.combatant(ref)->limbsGone != 0;
            run(0.2f);
        }
        return n;
    };
    const int without = burst();
    cs.addPerk(mess);
    const int with = burst();
    cs.removePerk(mess);
    char text[160];
    std::snprintf(text, sizeof text, "Bloody Mess: de 40 muertes revientan %d, y con ella %d", without, with);
    CHECK(without == 0 && with >= 20, text);
    w.resurrect(ref);
    cs.addPerk(nuclear);
    run(1);
    const int blasts = w.explosions();
    cs.restoreAV(P, av::Health, 1e6);
    run(1);
    const int healthy = w.explosions();
    cs.damageAV(P, av::Health, cs.getAV(P, av::Health) - 15);
    run(1);
    const double left = cs.getAV(P, av::Health);
    const int hurt = w.explosions();
    run(5);
    std::snprintf(text, sizeof text, "Nuclear Anomaly: con 15 de salud estalla una vez, y sigue vivo (salud %.0f)", left);
    CHECK(healthy == blasts && hurt == blasts + 1 && w.explosions() == hurt && left > 0, text);
    cs.removePerk(nuclear);
}

// Dormir: en una cama del jugador (PlayerBedSCRIPT) se descansa bien; en las demás, solo con Deep Sleep
void ownBeds(const EsmFile& esm, const QuestDb& db) {
    std::puts("== camas");
    Player q(esm, db, "Dave");
    CombatHooks fight;
    GameHooks h;
    h.actors = &q.cs, h.character = &q.cs, h.combat = &fight;
    q.w->setHooks(h);
    CharacterSystem& cs = q.cs;
    auto F = [&](const char* edid) { const Record* r = esm.byEditorId(edid); return r ? r->formId : 0u; };
    const uint32_t rested = F("WellRestedPerk"), deep = F("DLC03DeepSleep"), script = F("PlayerBedSCRIPT");
    const uint32_t own = 0x7B281;  // la de la casa de Megaton
    if (!check(q.start() && q.go(F("MegatonPlayerHouse")), "a la casa de Megaton")) return;
    auto run = [&](float secs) {
        for (float t = 0; t < secs; t += 0.1f) {
            q.tick(0.1f);
            for (int i = 0; i < 8 && q.w->menuOpen(); ++i) q.w->pressButton(0), q.tick(0.01f);
        }
    };
    auto fresh = [&] {
        for (int i = 0; i < 2 && cs.perkRank(rested); ++i) q.w->passHours(13, false), run(1);
        return cs.perkRank(rested) == 0;
    };
    auto lie = [&](uint32_t bed) { return q.w->activate(bed) && cs.menus().kind() == CharacterMenus::kWait; };
    auto sleep = [&](uint32_t bed, int hours) {
        if (!fresh() || !lie(bed)) return -1;
        for (int i = hours; i < 8; ++i) cs.menus().input(MenuInput::Left);
        cs.menus().input(MenuInput::Accept);
        run(6);
        return cs.perkRank(rested);
    };
    ScriptCall on;
    on.op = 0x1021, on.target = own, on.explicitTarget = true;  // Enable: viene con la decoración
    q.w->call(on);
    run(2);
    CHECK(sleep(own, 8) == 1, "en la propia se descansa bien");
    const double was = cs.player().base(av::XP);
    cs.rewardXP(100);
    CHECK(cs.player().base(av::XP) == was + 110, "y se gana un 10 % más de experiencia");
    q.w->passHours(11, false), run(1);
    const bool still = cs.perkRank(rested) == 1;
    q.w->passHours(2, false), run(1);
    CHECK(still && !cs.perkRank(rested), "le dura las 12 horas de los datos");
    CHECK(sleep(own, 1) == 1, "también con una hora: el guion no pide más");
    const bool lay = fresh() && lie(own);
    cs.closeMenu();
    q.w->passHours(8, false), run(6);
    CHECK(lay && !cs.perkRank(rested), "acostarse, dejarlo y esperar, no");
    // La que no es suya: la primera que se deje de las que no llevan ese guion
    uint32_t other = 0;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || esm.worldOf(r)) continue;
        const Record* b = esm.byFormId(q.w->refBase(r.formId));
        if (!b || b->type != fourcc("FURN") || esm.editorId(*b).find("Bed") == std::string::npos) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        bool mine = false;
        if (esm.subRecords(*b, subs, scratch))
            for (const SubRecord& s : subs) mine |= s.type == fourcc("SCRI");
        if (mine || !lie(r.formId)) { cs.closeMenu(); continue; }
        cs.closeMenu(), other = r.formId;
        break;
    }
    CHECK(script && other && sleep(other, 8) == 0, "en otra cualquiera, no (" + (other ? esm.editorId(*esm.byFormId(q.w->refBase(other))) : std::string("ninguna")) + ")");
    cs.addPerk(deep);
    CHECK(sleep(other, 8) == 1, "con Deep Sleep, también en esa");
    CHECK(sleep(own, 8) == 1, "y en la propia, una sola vez");
    const double from = cs.player().base(av::XP);
    cs.rewardXP(100);
    CHECK(cs.player().base(av::XP) == from + 110, "sin sumar dos veces la experiencia");
}

}  // namespace

int ventajasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2], cell = argc > 3 ? argv[3] : "SuperDuperMart";
    EsmFile esm;
    GameData gd;
    QuestDb db;
    CellScene sc;
    std::string err;
    const bool list = argc > 3 && std::string(argv[3]) == "--lista";
    if (list && loadGame(esm, dir, &err)) return listPerks(esm);
    if (list || !loadGame(esm, dir, &err) || !db.load(esm, &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, cell, sc, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    auto F = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r) std::printf("  no está %s\n", edid);
        return r ? r->formId : 0u;
    };
    if (!p.start() || !p.go(F(cell.c_str()))) return 1;
    w.setScene(&sc, &cw);
    w.vatsClassic = true;
    if (argc > 5) w.log = [](const std::string& m) { std::printf("      %s\n", m.c_str()); };
    CharacterSystem& cs = p.cs;
    auto take = [&](const char* gun) {
        const uint32_t id = F(gun);
        cs.addItem(P, id, 1, true);
        w.equipPlayerWeapon(id);
        if (const WeaponStats* s = w.playerWeapon(); s && s->ammo) cs.addItem(P, s->ammo, 500, true);
    };
    cs.setAV(P, av::Health, 5000), cs.restoreAV(P, av::Health, 1e6);

    std::puts("== armas");
    auto damage = [&](const char* gun) { return cs.perkValue(entry::WeaponDamage, 100, 0, gun ? F(gun) : 0); };
    if (const Record* r = esm.byEditorId("DLC04SwingForTheFences")) {
        const double was = damage("WeapBaseballBat");
        cs.addPerk(r->formId);
        CHECK(damage("WeapBaseballBat") == was + 10 && damage("Weap10mmPistol") == 100 && damage(nullptr) == 100, "Swing for the Fences: solo cuerpo a cuerpo");
        cs.removePerk(r->formId);
    }
    if (const Record* r = esm.byEditorId("DLC05Xenotech")) {
        cs.addPerk(r->formId);
        CHECK(damage("DLC05WeapPistol") > 119 && damage("Weap10mmPistol") == 100, "Xenotech Expert: solo las de los alienígenas");
        cs.removePerk(r->formId);
    }

    // Uno vivo, quieto, con el jugador delante
    Combatant* foe = nullptr;
    PlayerCombatInput in;
    for (const Combatant& c : w.combatants()) {
        if (c.off || c.creature || c.essential || c.state == Combatant::kDead) continue;
        for (int k = 0; k < 16 && !foe; ++k) {
            const float a = float(k) * 0.3927f;
            const float at[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
            float q[3] = {c.pos[0] + std::sin(a) * 300, c.pos[1] + std::cos(a) * 300, c.pos[2]}, g;
            if (!cw.groundHeight(q[0], q[1], q[2] + 60, q[2] - 200, g)) continue;
            const float eye[3] = {q[0], q[1], g + 120};
            if (!cw.lineOfSight(eye, at)) continue;
            in.feet[0] = q[0], in.feet[1] = q[1], in.feet[2] = g;
            std::memcpy(in.eye, eye, sizeof eye);
            in.look[0] = at[0] - eye[0], in.look[1] = at[1] - eye[1];
            foe = w.combatant(c.ref);
        }
        if (foe) break;
    }
    CHECK(foe != nullptr, "hay a quién apuntar");
    if (!foe) return 1;
    for (const Combatant& c : w.combatants()) w.setRestrained(c.ref, true);
    uint32_t ref = foe->ref;
    auto step = [&](float time) {
        for (float t = 0; t < time; t += 0.014f) w.playerInput(in), p.tick(0.014f * w.timeScale());  // el mundo lleva también el combate
    };
    auto enter = [&] {
        w.vatsCancel();
        step(0.3f);
        in.vats = true, step(0.02f), in.vats = false, step(0.02f);
        for (size_t i = 0; w.vatsMode() == 1 && i < w.vatsTargets().size() && w.vatsTargets()[size_t(w.vatsTargetIndex())].ref != ref; ++i) w.vatsSelect(1, 0);
        return w.vatsMode() == 1;
    };
    auto part = [&](int limb) -> float {
        if (w.vatsMode() != 1) return -1;
        for (const auto& t : w.vatsTargets()) if (t.ref == ref) for (const auto& q : t.parts) if (q.limb == limb) return q.chance;
        return -1;
    };
    auto pick = [&](int limb) {
        for (int i = 0; i < 12; ++i) {
            const auto& t = w.vatsTargets()[size_t(w.vatsTargetIndex())];
            if (t.parts[size_t(w.vatsPartIndex())].limb == limb) return true;
            w.vatsSelect(0, 1);
        }
        return false;
    };
    auto shots = [&](int n) { for (int i = 0; i < n; ++i) in.trigger = 1, step(0.02f), in.trigger = 0, step(0.02f); };

    std::puts("== probabilidad en V.A.T.S.");
    struct Aim { const char* perk; const char* gun; const char* other; float head, torso; };
    for (const Aim& a : {Aim{"Commando", "WeapAssaultRifle", "Weap10mmPistol", 1.25f, 1.25f}, Aim{"Gunslinger", "Weap10mmPistol", "WeapAssaultRifle", 1.25f, 1.25f},
                         Aim{"Sniper", "Weap10mmPistol", nullptr, 1.25f, 1}, Aim{"MS08RewardPerk", "Weap10mmPistol", nullptr, 1.1f, 1.1f}}) {
        take(a.gun);
        enter();
        const float head = part(kLimbHead1), torso = part(kLimbTorso);
        cs.addPerk(F(a.perk));
        enter();
        const float head2 = part(kLimbHead1), torso2 = part(kLimbTorso);
        bool rest = true;
        if (a.other) {
            take(a.other);
            enter();
            const float with = part(kLimbTorso);
            cs.removePerk(F(a.perk));
            enter();
            rest = with == part(kLimbTorso);
        }
        cs.removePerk(F(a.perk));
        auto close = [](float x, float was, float by) { return std::fabs(x - std::min(0.95f, was * by)) < 0.005f; };
        char text[160];
        std::snprintf(text, sizeof text, "%s: cabeza %.0f -> %.0f %%, tronco %.0f -> %.0f %%%s", a.perk, head * 100, head2 * 100, torso * 100, torso2 * 100,
                      a.other ? ", y con la otra arma nada" : "");
        CHECK(head > 0 && close(head2, head, a.head) && close(torso2, torso, a.torso) && rest, text);
    }
    take("Weap10mmPistol");
    cs.addPerk(F("ConcentratedFire"));
    enter(), pick(kLimbHead1);
    const float c0 = part(kLimbHead1), arm = part(kLimbLeftArm1);
    shots(2);
    const float c2 = part(kLimbHead1);
    CHECK(w.vatsShots().size() == 2 && std::fabs(c2 - c0 - 0.10f) < 0.005f && part(kLimbLeftArm1) == arm, "Concentrated Fire: dos disparos a la cabeza, un 10 % más, y solo ahí");
    CHECK(std::fabs(w.vatsShots()[1].chance - c0 - 0.05f) < 0.005f, "el segundo sale ya con lo suyo");
    w.vatsUndo();
    CHECK(std::fabs(part(kLimbHead1) - c0 - 0.05f) < 0.005f, "y al quitar uno, baja");
    cs.removePerk(F("ConcentratedFire"));
    w.vatsCancel();

    std::puts("== sigilo y minas");
    p.w->setPlayerSneaking(true), in.running = true;
    w.overrideLight(0.6f);
    auto seen = [&] {
        step(1.0f);
        bool a, b;
        return w.detectScore(*w.combatant(ref), a, b);
    };
    const float loud = seen();
    cs.addPerk(F("SilentRunning"));
    const float quiet = seen();
    in.running = false;
    const float walk = seen();
    cs.removePerk(F("SilentRunning"));
    std::printf("    corriendo %.1f, con la ventaja %.1f, andando %.1f\n", loud, quiet, walk);
    CHECK(quiet < loud, "Silent Running: correr agachado no delata más");
    p.w->setPlayerSneaking(false);
    w.overrideLight(-1);
    const PlayerCombatInput front = in;

    std::puts("== luz del Pip-Boy");
    {
        PointLight lamp;
        CHECK(lightOf(esm, F("PipboyLight640"), lamp) && lamp.radius == 768, "la LIGH del juego: radio 768");
        std::memcpy(lamp.pos, in.eye, sizeof lamp.pos);
        const float yaw = std::atan2(in.look[0], in.look[1]);
        const float dir[3] = {std::sin(yaw), std::cos(yaw), 0}, back[3] = {-dir[0], -dir[1], 0};
        const SpotLight beam = pipBoySpot(lamp, in.eye, dir);
        const float ahead[3] = {in.eye[0] + dir[0] * 100, in.eye[1] + dir[1] * 100, in.eye[2]};
        float beamed[3] = {0, 0, 0};
        addSpot(beam, ahead, back, 1, beamed);
        const size_t before = w.bursts().lights().size();
        w.bursts().setLamp(&lamp);
        w.bursts().tick(0.02f);
        w.bursts().setLamp(&lamp);
        CHECK(w.bursts().lamp() && w.bursts().lamp()->radius == 768 && w.bursts().lights().size() <= before, "encendida cuenta para verle, y no alumbra además en redondo");
        const float with = seen();
        w.bursts().setLamp(nullptr);
        CHECK(!w.bursts().lamp(), "y apagada, no");
        const float without = seen();
        std::printf("    da %.2f a 1,4 m; a la vista %.1f -> %.1f\n", beamed[1], without, with);
        CHECK(beamed[1] > 0.2f && with >= without, "alumbra, y con ella no se esconde uno mejor");
        if (argc > 4) {
            std::vector<Image> imgs(sc.textures.size());
            std::vector<uint8_t> buf;
            for (size_t i = 0; i < sc.textures.size(); ++i)
                if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
            PreviewCamera cam;
            std::memcpy(cam.pos, in.eye, sizeof cam.pos);
            cam.heading = yaw;
            const std::string out = argv[4];
            renderPreview(sc, imgs, cam, 960, 540, out + "_sin.png");
            CellScene bright = sc;
            bright.spots.push_back(beam);
            renderPreview(bright, imgs, cam, 960, 540, out + "_con.png");
        }
    }

    std::puts("== al matar");
    auto dead = [&](uint32_t who, const char* perk, uint32_t item) {
        cs.addPerk(F(perk));
        const int had = cs.itemCount(who, item);
        cs.giveDeathItems(who);
        cs.removePerk(F(perk));
        return cs.itemCount(who, item) - had;
    };
    const uint32_t finger = 0x604DE, ear = 0x604DD;
    CHECK(dead(ref, "Lawbringer", finger) == 1 && dead(ref, "ContractKiller", ear) == 0, "Lawbringer: un dedo en un saqueador, y sin oreja");
    uint32_t good = 0;
    for (const Record& r : esm.records())
        if (r.type == fourcc("ACHR") && !good && esm.editorId(r) == "LucasSimmsRef") good = r.formId;
    if (good) CHECK(dead(good, "ContractKiller", ear) == 1 && dead(good, "Lawbringer", finger) == 0, "Contract Killer: una oreja en alguien bueno, y sin dedo");

    std::puts("== en V.A.T.S.");
    auto fists = [&] { w.unequipPlayerWeapon(); };
    auto heal = [&] {
        w.combatant(ref)->restrained = true;
        w.setHealth(ref, w.combatant(ref)->maxHealth);
    };
    auto finish = [&](float most) {  // lanza la cola y espera a que acabe; segundos que ha tardado
        w.vatsExecute();
        float t = 0;
        while (w.vatsMode() == 2 && t < most) step(0.014f), t += 0.014f;
        return t;
    };
    cs.setAV(ref, av::Health, 3000), cs.restoreAV(ref, av::Health, 1e6);
    fists();
    cs.addPerk(F("ParalyzingPalm"));
    // Pegado a él
    const float* at = w.combatant(ref)->pos;
    const float away[2] = {front.feet[0] - at[0], front.feet[1] - at[1]};
    const float l = std::hypot(away[0], away[1]);
    in.feet[0] = at[0] + away[0] / l * 70, in.feet[1] = at[1] + away[1] / l * 70, in.feet[2] = at[2];
    std::memcpy(in.eye, in.feet, sizeof in.eye), in.eye[2] += 120;
    int fallen = 0;
    float down = 0;
    w.setRestrained(ref, false);
    for (int i = 0; i < 25 && !fallen; ++i) {
        heal();
        cs.restoreAV(P, av::ActionPoints, 1e4);
        if (!enter()) continue;
        pick(kLimbTorso), shots(1);
        finish(6);
        if (w.combatant(ref)->state == Combatant::kDown) fallen = i + 1;
    }
    if (fallen) while (w.combatant(ref)->state == Combatant::kDown && down < 60) step(0.1f), down += 0.112f;
    std::printf("    al golpe %d cae, y se levanta a los %.0f s\n", fallen, down);
    CHECK(fallen > 0 && down > 25 && down < 35 && !w.isRestrained(ref), "Paralyzing Palm: con los puños lo tumba 30 segundos");
    cs.removePerk(F("ParalyzingPalm"));

    // Puñetazos con las manos, sin V.A.T.S.: cada una con su gatillo
    std::puts("== a puñetazos");
    {
        const PlayerCombatInput before = in;
        Combatant& c = *w.combatant(ref);
        while (c.state == Combatant::kDown && down < 90) step(0.1f), down += 0.1f;
        w.setRestrained(ref, true);
        float to[2] = {c.pos[0] - in.feet[0], c.pos[1] - in.feet[1]};
        const float far = std::hypot(to[0], to[1]);
        to[0] /= far, to[1] /= far;
        // La mano h va de 30 a 70 unidades por delante en time segundos; carry: además anda hacia atrás
        auto punch = [&](int h, bool held, float time, float carry) {
            in.fistPose[0] = in.fistPose[1] = true;
            const float feet[2] = {in.feet[0], in.feet[1]};
            const float was = w.combatant(ref)->health;
            for (float t = 0; t < 1.2f; t += 0.014f) {
                const float out = 30 + 40 * std::clamp((t - 0.2f) / time, 0.0f, 1.0f), back = carry * std::max(0.0f, t - 0.2f);
                in.feet[0] = in.eye[0] = feet[0] - to[0] * back, in.feet[1] = in.eye[1] = feet[1] - to[1] * back;
                for (int k = 0; k < 2; ++k) {
                    const float r = k == h ? out : 20.0f, side = k ? 1.0f : -1.0f, off = k == h ? 0.0f : 12 * side;
                    in.fist[k][0] = in.feet[0] + to[0] * r + to[1] * off, in.fist[k][1] = in.feet[1] + to[1] * r - to[0] * off;
                    in.fist[k][2] = c.pos[2] + 85;
                }
                const bool pull = held && t > 0.1f && t < 0.2f + time + 0.1f;
                in.trigger = h == 1 && pull ? 1.0f : 0.0f, in.vats = h == 0 && pull;
                step(0.013f);
            }
            in.feet[0] = in.eye[0] = feet[0], in.feet[1] = in.eye[1] = feet[1], in.trigger = 0, in.vats = false;
            return was - w.combatant(ref)->health;
        };
        cs.setAV(P, av::Unarmed, 15);
        cs.setAV(P, av::CritChance, 0);
        heal();
        const float right = punch(1, true, 0.14f, 0), left = punch(0, true, 0.14f, 0);
        const int mode = w.vatsMode();
        const float loose = punch(1, false, 0.14f, 0), slow = punch(1, true, 0.9f, 0), walking = punch(0, false, 0.9f, 250);
        cs.setAV(P, av::Unarmed, 100);
        heal();
        const float expert = punch(1, true, 0.14f, 0);
        cs.addPerk(F("IronFist"));
        const float iron = punch(1, true, 0.14f, 0);
        cs.removePerk(F("IronFist"));
        std::printf("    derecha %.2f, izquierda %.2f, sin gatillo %.2f, despacio %.2f; con 100, %.2f; con Iron Fist, %.2f\n", right, left, loose, slow, expert, iron);
        CHECK(right > 0 && left > 0 && mode == 0, "pegan las dos manos, y la izquierda no abre V.A.T.S.");
        CHECK(loose == 0 && slow == 0 && walking == 0, "sin gatillo o despacio, no");
        CHECK(expert > right * 1.5f && iron > expert, "hacen lo que manda la habilidad y Iron Fist");
        // Un toque del gatillo izquierdo, sin golpe, entra al soltarlo
        cs.restoreAV(P, av::ActionPoints, 1e4);
        in.vats = true, step(0.1f);
        const int during = w.vatsMode();
        in.vats = false, step(0.05f);
        const int after = w.vatsMode();
        w.vatsCancel();
        in.vats = true, step(0.8f), in.vats = false, step(0.05f);
        CHECK(during == 0 && after == 1 && w.vatsMode() == 0, "V.A.T.S.: con un toque, y no tras mantenerlo");
        in = before;
    }

    // Los que vienen al final: un blanco medio muerto y otro de la celda haciendo de Stranger
    in = front;
    w.setRestrained(ref, true);
    take("Weap10mmPistol");
    uint32_t other = 0;
    for (const Combatant& c : w.combatants()) if (c.ref != ref && !c.off && !c.creature && c.state != Combatant::kDead) other = c.ref;
    Visits visits;
    visits.w = &w, visits.to = w.events, visits.standIn = other;
    WorldEvents* world = w.events;
    w.events = &visits;
    cs.addPerk(F("MysteriousStranger"));
    int tries = 0;
    float took = 0;
    for (int i = 0; other && i < 150 && !visits.came; ++i) {
        w.combatant(ref)->restrained = true;
        w.setHealth(ref, 140);
        cs.restoreAV(P, av::ActionPoints, 1e4);
        if (!enter()) break;
        pick(kLimbLeftArm1), shots(1);
        took = finish(12), ++tries;
        if (w.combatant(ref)->state == Combatant::kDead) break;
    }
    std::printf("    %d V.A.T.S. hasta que aparece; ese dura %.1f s\n", tries, took);
    CHECK(visits.came && visits.left == visits.came && w.vatsMode() == 0 && w.combatant(ref)->state == Combatant::kDead, "Mysterious Stranger: aparece, lo remata y se va");
    w.events = world;
    cs.removePerk(F("MysteriousStranger"));
    // Otro, casi muerto: con la muerte vuelven los puntos; sin ella, no
    for (const bool kills : {false, true}) {
        if (!other) break;
        const float* q = w.combatant(other)->pos;
        in.feet[0] = q[0], in.feet[1] = q[1] - 80, in.feet[2] = q[2];
        std::memcpy(in.eye, in.feet, sizeof in.eye), in.eye[2] += 120, in.look[0] = 0, in.look[1] = 1;
        ref = other;
        cs.addPerk(F("GrimReaperSprint"));
        w.combatant(ref)->restrained = true;
        w.setHealth(ref, kills ? 1 : 2000);
        cs.restoreAV(P, av::ActionPoints, 1e4);
        if (!enter()) { CHECK(false, "V.A.T.S. con el otro"); break; }
        pick(kLimbTorso), shots(3);
        finish(12);
        const bool died = w.combatant(ref)->state == Combatant::kDead, full = w.actionPoints() >= w.maxActionPoints() - 0.5f;
        std::printf("    %s: %.0f de %.0f puntos\n", died ? "muere" : "sigue vivo", w.actionPoints(), w.maxActionPoints());
        CHECK(died == kills && full == kills, kills ? "Grim Reaper's Sprint: con una muerte vuelven todos los puntos" : "y sin muerte, no");
    }
    const uint32_t real = p.w->strangerComes(in.feet, 0);
    CHECK(real && p.w->refBase(real) == F("Stranger"), "y el de verdad sale en el mundo");
    p.w->strangerLeaves(real);

    bloodyPerks(p, w, other ? other : ref, F("BloodyMess"), F("DLC03NuclearAnomaly"));
    std::puts("== al subir de nivel");
    {
        Player fresh(esm, db, "Carol");  // otro: deja puestas ventajas que cambiarían lo que se mide en los demás
        if (check(fresh.start(), "otro jugador")) levelUpMenus(fresh, F("IntenseTraining"), F("Tag"));
    }
    scriptPerks(esm, db);
    ownBeds(esm, db);
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
