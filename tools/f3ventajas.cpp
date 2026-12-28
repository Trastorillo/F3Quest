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
        entry::Experience, entry::SkillPoints, entry::BookSkill, entry::HealthRecovered, entry::BuyPrice, entry::RetryTerminal, entry::DeathItems,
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

    std::puts("== al subir de nivel");
    levelUpMenus(p, F("IntenseTraining"), F("Tag"));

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
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
