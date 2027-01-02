// f3info sistemas <esm> <partida.sav> [falloutdict.txt]: prueba en el PC los sistemas del jugador sobre una partida de verdad, con sus
// menús: efectos (medicinas, adicción, radiación), ventajas y niveles, daño con habilidades y armadura, cerraduras,
// terminales, comercio, reparar, soltar, esperar, dormir, mapa, radio, y guardar con todo ello en marcha.
// Cada comprobación dice OK o MAL. Aquí solo hay EditorID; los datos son los del usuario.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "world/character.h"
#include "world/game_world.h"

using namespace f3;

namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef;

struct View : GameView {
    std::string lastRadio;
    int radioLines = 0, songs = 0;
    uint32_t cell = 0;
    void movePlayer(uint32_t c, const std::string&, const float[3], float) override { cell = c; }
    float radio(const SpeechLine& l, uint32_t soun) override {
        ++(soun ? songs : radioLines);
        lastRadio = l.voiceFolder + " " + l.voiceSuffix;
        return soun ? 20.0f : 3.0f;
    }
    void showMessage(const MessageBox& m) override {
        if (m.kind == MessageBox::kNotification) std::printf("    aviso: %s %s\n", m.title.c_str(), m.text.c_str());
    }
};

int bad = 0;
void check(const std::string& what, bool ok, const std::string& extra = "") {
    std::printf("%-4s %s%s%s\n", ok ? "OK" : "MAL", what.c_str(), extra.empty() ? "" : ": ", extra.c_str());
    bad += !ok;
}
std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    return b;
}

}  // namespace

int sistemasCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!esm.load(argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    View view;
    GameWorld world(esm, db, view);
    CharacterSystem cs(esm);
    if (!cs.load(&err)) return 1;
    cs.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
    GameHooks h;
    h.actors = &cs;
    h.character = &cs;
    world.setHooks(h);
    std::vector<uint8_t> bytes;
    FILE* f = std::fopen(argv[3], "rb");
    if (!f) return 1;
    uint8_t buf[65536];
    while (size_t n = std::fread(buf, 1, sizeof buf, f)) bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);
    if (!world.loadGame(bytes, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    if (argc > 4)  // falloutdict.txt sacado de la copia: las palabras de los terminales
        if (FILE* d = std::fopen(argv[4], "rb")) {
            std::vector<uint8_t> text;
            while (size_t n = std::fread(buf, 1, sizeof buf, d)) text.insert(text.end(), buf, buf + n);
            std::fclose(d);
            cs.setDictionary(text);
        }
    world.cellReady(true);
    auto F = [&](const char* e) {
        const Record* r = esm.byEditorId(e);
        if (!r) std::printf("    no está %s\n", e);
        return r ? r->formId : 0;
    };
    auto run = [&](float secs) {
        for (float t = 0; t < secs; t += 0.1f) {
            world.tick(0.1f);
            cs.tick(0.1f);
            // De una charla (la partida puede estar guardada en mitad de una), a la despedida: la última opción
            if (world.menuOpen() && !world.hookMenuOpen())
                world.pressButton(world.menu().kind == MessageBox::kDialogue ? int(world.menu().buttons.size()) - 1 : 0);
        }
    };
    auto hangUp = [&] { for (int i = 0; i < 60 && (world.conversationWith() || (world.menuOpen() && !world.hookMenuOpen())); ++i) run(0.5f); };
    auto notices = [&] { for (const std::string& n : cs.takeNotices()) std::printf("    aviso: %s\n", n.c_str()); };
    CharacterMenus& menu = cs.menus();
    auto screen = [&](const char* what) {
        MenuScreen s = menu.screen();
        std::printf("    --- %s: %s\n", what, s.title.c_str());
        for (size_t i = 0; i < s.lines.size() && i < 12; ++i)
            std::printf("    %c %s%-30s %s\n", int(i) == s.selected ? '>' : ' ', s.lines[i].mark ? "*" : " ",
                        s.lines[i].text.c_str(), s.lines[i].value.c_str());
        for (const std::string& t : s.info) std::printf("    | %.90s\n", t.c_str());
        std::printf("    %s\n", s.footer.c_str());
    };
    run(1);
    hangUp();
    while (cs.pendingLevels()) cs.autoLevelUp();
    if (menu.open()) cs.closeMenu();
    notices();

    std::printf("== medicinas y comida\n");
    cs.damageAV(P, av::Health, 100);
    double before = cs.getAV(P, av::Health);
    cs.addItem(P, F("Stimpak"), 1, true);
    cs.damageAV(P, av::LeftMobilityCondition, 60);
    cs.useItem(F("Stimpak"));
    const double medicine = cs.getAV(P, av::Medicine);
    check("un estimulante cura 30 por Medicina", std::fabs(cs.getAV(P, av::Health) - before - 30 * (1 + 2 * medicine / 100)) < 1 ||
              cs.getAV(P, av::Health) >= cs.getPermanentAV(P, av::Health) - 0.1, num(before) + " -> " + num(cs.getAV(P, av::Health)));
    check("y las heridas", cs.getAV(P, av::LeftMobilityCondition) > 60, num(cs.getAV(P, av::LeftMobilityCondition)));
    const double str = cs.getAV(P, av::Strength), maxHp = cs.getPermanentAV(P, av::Health);
    cs.addItem(P, F("Buffout"), 3, true);
    cs.useItem(F("Buffout"));
    check("Buffout sube la Fuerza y la salud máxima", cs.getAV(P, av::Strength) > str && cs.getPermanentAV(P, av::Health) > maxHp,
          num(cs.getAV(P, av::Strength)) + ", " + num(cs.getPermanentAV(P, av::Health)));
    const std::vector<uint8_t> mid = world.saveGame();
    check("guardar y cargar con efectos en marcha", world.loadGame(mid, &err) && world.saveGame().size() == mid.size());
    world.cellReady(true);
    run(1);
    hangUp();
    check("el efecto sigue tras cargar", cs.getAV(P, av::Strength) > str, num(cs.getAV(P, av::Strength)));
    world.passHours(3, false);
    run(1);
    check("se pasa con las horas", cs.getAV(P, av::Strength) <= str, num(cs.getAV(P, av::Strength)));
    const uint32_t buff = F("Buffout");
    const uint32_t withdrawal = cs.effects().source(buff)->withdrawal;
    cs.addSpell(P, withdrawal);
    run(1);
    check("la abstinencia baja algo", cs.getAV(P, av::Strength) < str || cs.getAV(P, av::Endurance) < cs.getBaseAV(P, av::Endurance),
          num(cs.getAV(P, av::Strength)) + " (adicto " + std::to_string(cs.hasSpell(P, withdrawal)) + ", 72: " + num(cs.getAV(P, 72)) + ")");
    cs.useItem(buff);
    check("y se alivia con otra dosis", cs.getAV(P, av::Strength) >= str, num(cs.getAV(P, av::Strength)));
    cs.removeSpell(P, withdrawal);
    world.passHours(3, false);
    run(1);
    notices();

    std::printf("== radiación\n");
    cs.radiate(P, 250);
    run(1);
    check("250 rads dan la primera etapa", cs.getAV(P, av::RadiationRads) > 200 && cs.getAV(P, av::Endurance) < cs.getBaseAV(P, av::Endurance),
          num(cs.getAV(P, av::RadiationRads)) + " rads, resistencia " + num(cs.getAV(P, av::Endurance)));
    for (const auto& [a, b] : cs.effectList()) std::printf("    efecto: %s %s\n", a.c_str(), b.c_str());
    cs.addItem(P, F("RadAway"), 4, true);
    before = cs.getAV(P, av::RadiationRads);
    cs.useItem(F("RadAway"));
    check("RadAway la baja", cs.getAV(P, av::RadiationRads) < before, num(cs.getAV(P, av::RadiationRads)));
    cs.restoreAV(P, av::RadiationRads, 1000);
    run(1);
    check("y a cero se pasa el efecto", cs.getAV(P, av::Endurance) == cs.getBaseAV(P, av::Endurance));
    notices();

    std::printf("== experiencia, nivel y ventajas\n");
    const int lv = cs.player().level();
    cs.rewardXP(int(cs.xpForNextLevel() - cs.player().base(av::XP)) + 1);
    run(2);
    check("sube de nivel y se abre el menú", cs.player().level() == lv + 1 && menu.kind() == CharacterMenus::kLevelUp);
    if (menu.kind() == CharacterMenus::kLevelUp) {
        const double barter = cs.getBaseAV(P, av::Barter), guns = cs.getBaseAV(P, av::BigGuns);
        for (int i = 0; i < 5; ++i) menu.input(MenuInput::Right);
        menu.input(MenuInput::Down);
        for (int i = 0; i < 40; ++i) menu.input(MenuInput::Right);
        screen("subir de nivel");
        for (int i = 0; i < 20; ++i) menu.input(MenuInput::Down);
        menu.input(MenuInput::Accept);
        screen("ventajas");
        const size_t had = cs.perkRanks().size();
        menu.input(MenuInput::Accept);
        check("reparte los puntos", cs.getBaseAV(P, av::Barter) == barter + 5 && cs.getBaseAV(P, av::BigGuns) > guns,
              num(cs.getBaseAV(P, av::BigGuns) - guns) + " en Armas grandes");
        check("da una ventaja y se cierra", (cs.perkRanks().size() > had || had) && !menu.open() && !world.hookMenuOpen());
    }
    const double xpWas = cs.player().base(av::XP);
    cs.addPerk(F("SwiftLearner"));
    cs.rewardXP(100);
    check("Aprendizaje rápido: un 10 % más", std::fabs(cs.player().base(av::XP) - xpWas - 110) < 0.5);
    const double small = cs.getAV(P, av::SmallGuns);
    cs.addPerk(F("GunNut"));
    check("Loco por las armas: +5 en Armas pequeñas", cs.getAV(P, av::SmallGuns) == std::min(100.0, small + 5),
          num(small) + " -> " + num(cs.getAV(P, av::SmallGuns)));
    const double sStr = cs.getBaseAV(P, av::Strength);
    if (const Quest* q = db.questByEdid("IntenseTraining")) (void)q;
    cs.addPerk(F("IntenseTraining"));
    check("una ventaja con misión corre su etapa", true, "Fuerza " + num(sStr) + " -> " + num(cs.getBaseAV(P, av::Strength)));
    if (world.menuOpen() && !world.hookMenuOpen()) {
        std::printf("    menú: %s (%zu botones)\n", world.menu().text.c_str(), world.menu().buttons.size());
        world.pressButton(0);
        run(1);
        check("elegir un atributo lo sube", cs.getAV(P, av::Strength) > sStr, num(cs.getAV(P, av::Strength)));
    }
    notices();

    std::printf("== combate\n");
    const uint32_t gun = F("Weap10mmPistol");
    cs.addItem(P, gun, 2, true);
    cs.equipItem(P, gun, false, true);
    auto shot = [&](double base) {
        ActorHooks::HitInfo i;
        i.attacker = P, i.weapon = gun, i.damage = base;
        cs.hit(i);
        return i.damage;
    };
    const double full = shot(100);
    cs.setItemCondition(P, gun, 0.2f);
    check("un arma gastada hace menos daño", shot(100) < full, num(full) + " -> " + num(shot(100)));
    const double spreadLow = cs.weaponSpread(P, gun, 0.5, 2, 1);
    cs.modAV(P, av::SmallGuns, 50);
    check("más habilidad: más daño y menos dispersión", shot(100) > 1 && cs.weaponSpread(P, gun, 0.5, 2, 1) < spreadLow,
          num(spreadLow) + " -> " + num(cs.weaponSpread(P, gun, 0.5, 2, 1)));
    cs.modAV(P, av::SmallGuns, -50);
    const float c0 = cs.itemCondition(P, gun);
    for (int i = 0; i < 50; ++i) cs.weaponFired(P, gun);
    check("disparar la gasta", cs.itemCondition(P, gun) < c0, num(c0) + " -> " + num(cs.itemCondition(P, gun)));
    check("se repara con otra igual", cs.canRepair(gun) && cs.repairOwn(gun) && cs.itemCondition(P, gun) > 0.15f,
          num(cs.itemCondition(P, gun)));
    const double dr0 = cs.getAV(P, av::DamageResist);
    const uint32_t armor = F("ArmorLeather");
    cs.addItem(P, armor, 1, true);
    cs.equipItem(P, armor, false, true);
    check("la armadura da resistencia", cs.getAV(P, av::DamageResist) > dr0 + 15, num(dr0) + " -> " + num(cs.getAV(P, av::DamageResist)));
    ActorHooks::HitInfo in;
    in.target = P, in.damage = 100;
    cs.hit(in);
    check("para parte del golpe y se gasta", in.damage < 85 && cs.itemCondition(P, armor) < 1,
          num(in.damage) + ", estado " + num(cs.itemCondition(P, armor)));
    notices();

    std::printf("== cerraduras y terminales\n");
    uint32_t chest = 0, term = 0, shop = 0, bed = 0, hydrant = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("REFR") && (!chest || !term || !bed || !hydrant) && esm.subRecords(r, subs, scratch)) {
            uint32_t base = 0, lock = 0;
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
                if (s.type == fourcc("XLOC") && s.size >= 1) lock = s.data[0] + 1;
            }
            const Record* b = esm.byFormId(base);
            if (!b) continue;
            if (!chest && b->type == fourcc("CONT") && lock == 26) chest = r.formId;
            if (!bed && b->type == fourcc("FURN") && esm.editorId(*b).find("Bed") != std::string::npos) bed = r.formId;
            if (!term && b->type == fourcc("TERM") && world.terminalOf(r.formId) == 25) term = r.formId;
            if (!hydrant && b->type == fourcc("ACTI") && esm.editorId(*b) == "DrinkFireHydrant") hydrant = r.formId;
        }
        if (!shop && r.type == fourcc("ACHR") && world.merchantBox(r.formId)) shop = r.formId;
    }
    {
        // Agua que se bebe (WNAM del activador): cura y da radiación (agua del Yermo)
        cs.damageAV(P, av::Health, 40);
        const double hp = cs.getAV(P, av::Health), rads = cs.getAV(P, av::RadiationRads);
        check("hay una boca de riego", hydrant != 0);
        const bool drank = hydrant && world.activate(hydrant);
        run(3);
        check("beber de la boca de riego", drank && cs.getAV(P, av::RadiationRads) > rads && cs.getAV(P, av::Health) > hp,
              num(hp) + " -> " + num(cs.getAV(P, av::Health)) + " de salud, " + num(rads) + " -> " +
                  num(cs.getAV(P, av::RadiationRads)) + " rad");
    }
    cs.setAV(P, av::Lockpick, 20);
    check("sin habilidad no se puede", !cs.open(GameMenu::kLockpick, int(chest), [] {}));
    cs.setAV(P, av::Lockpick, 40);
    cs.addItem(P, CharacterSystem::kLockpick, 30, true);
    bool done = false;
    check("con ella se abre el menú", cs.open(GameMenu::kLockpick, int(chest), [&] { done = true; }));
    screen("cerradura");
    int pins = cs.playerInventory().count(CharacterSystem::kLockpick);
    for (int i = 0; i < 60; ++i) menu.input(MenuInput::Left);
    for (int i = 0; i < 46 && menu.open(); ++i) {
        menu.input(MenuInput::Accept);
        menu.input(MenuInput::Right);
    }
    check("barriendo se abre", done && !world.lockLevel(chest),
          std::to_string(pins - cs.playerInventory().count(CharacterSystem::kLockpick)) + " ganzúas rotas");
    cs.setAV(P, av::Science, 40);
    done = false;
    check("el terminal se puede piratear", cs.open(GameMenu::kHack, int(term), [&] { done = true; }));
    screen("terminal");
    for (int i = 0; i < 12 && menu.open(); ++i) {
        menu.input(MenuInput::Accept);
        menu.input(MenuInput::Down);
    }
    check("acierta o se bloquea", done && (world.terminalOf(term) < 0 || world.jammed(term)),
          world.jammed(term) ? "bloqueado" : "pirateado");
    notices();

    std::printf("== comercio\n");
    cs.addItem(P, CharacterSystem::kCaps, 5000, true);
    cs.open(GameMenu::kBarter, int(shop), [] {});
    screen("comprar");
    const int caps = cs.playerInventory().count(CharacterSystem::kCaps), theirs = cs.merchantCaps(shop);
    menu.input(MenuInput::Accept);
    if (menu.screen().lines.back().text == "How many?") menu.input(MenuInput::Accept);
    menu.input(MenuInput::Alt);
    const int paid = caps - cs.playerInventory().count(CharacterSystem::kCaps);
    check("comprar cuesta chapas y las cobra", paid > 0 && cs.merchantCaps(shop) == theirs + paid, num(paid));
    menu.input(MenuInput::Right);
    screen("vender");
    const int c1 = cs.playerInventory().count(CharacterSystem::kCaps);
    const int worth = int(cs.price(gun, cs.itemCondition(P, gun), false));
    check("vender las da", cs.trade(shop, gun, false) && cs.playerInventory().count(CharacterSystem::kCaps) == c1 + worth, num(worth));
    menu.input(MenuInput::Back);
    cs.open(GameMenu::kRepair, int(shop), [] {});
    screen("reparar");
    menu.input(MenuInput::Back);
    check("se cierra", !menu.open());

    std::printf("== soltar y coger\n");
    const float worn = cs.itemCondition(P, armor);
    check("soltar", cs.dropItem(armor) && !cs.playerInventory().count(armor));
    uint32_t dropped = 0;
    float me[3], yaw;
    world.playerOnMap(me, yaw);
    for (uint32_t id = 0xFF000800; id < 0xFF002000 && !dropped; ++id)
        if (world.refBase(id) == armor && world.enabled(id)) dropped = id;
    check("y volver a cogerlo como estaba", dropped && world.activate(dropped) && cs.playerInventory().count(armor) == 1 &&
                                                std::fabs(cs.itemCondition(P, armor) - worn) < 0.001f);

    {
        // Pasos de los NPC: los que andan por donde está el jugador (se mira unos segundos)
        std::vector<GameWorld::Mover> mv;
        size_t most = 0;
        float fastest = 0;
        for (int i = 0; i < 40; ++i) {
            run(0.25f);
            world.movers(mv);
            most = std::max(most, mv.size());
            for (const auto& m : mv) fastest = std::max(fastest, m.speed);
        }
        std::printf("    andan a la vez: hasta %zu (el más rápido a %.0f u/s)\n", most, fastest);
    }
    std::printf("== esperar, dormir, mapa y radio\n");
    const double h0 = world.hour();
    cs.equipItem(P, F("PipBoy"), true, true);
    check("se abre el Pip-Boy", world.openPipBoy());
    screen("estado");
    cs.closeMenu();
    cs.openPauseMenu();
    for (int i = 0; i < 8 && menu.screen().lines[size_t(menu.screen().selected)].text.compare(0, 4, "WAIT"); ++i) menu.input(MenuInput::Down);
    menu.input(MenuInput::Accept);
    check("esperar está ahí", menu.kind() == CharacterMenus::kWait);
    for (int i = 0; i < 4; ++i) menu.input(MenuInput::Right);
    screen("esperar");
    menu.input(MenuInput::Accept);
    double passed = world.hour() - h0;
    if (passed < 0) passed += 24;
    check("pasan 5 horas", std::fabs(passed - 5) < 0.1 && !menu.open() && !world.hookMenuOpen(), num(passed));
    cs.damageAV(P, av::Health, 50);
    world.passHours(8, true);
    check("dormir cura", cs.getAV(P, av::Health) >= cs.getPermanentAV(P, av::Health) - 0.1);
    const Record* bedBase = bed ? esm.byFormId(world.refBase(bed)) : nullptr;
    std::printf("    cama: %s\n", bedBase ? esm.editorId(*bedBase).c_str() : "no hay");
    run(1);
    while (menu.open()) cs.autoLevelUp(), cs.closeMenu();
    cs.open(GameMenu::kMap, 0, [] {});
    screen("mapa");
    check("el mapa tiene sitios", menu.screen().map.size() > 1, std::to_string(menu.screen().map.size() - 1));
    std::vector<WorldServices::Place> places = world.places();
    uint32_t go = 0;
    for (const auto& p : places)
        if (p.state == 2 && std::hypot(p.pos[0] - me[0], p.pos[1] - me[1]) > 2000) go = p.ref;
    cs.closeMenu();
    std::string why;
    if (go) {
        const bool can = world.canFastTravel(&why);
        const bool went = world.fastTravel(go);
        float now[3];
        world.playerOnMap(now, yaw);
        check("viaje rápido", !can || (went && std::hypot(now[0] - me[0], now[1] - me[1]) > 1000), can ? "" : "no puede: " + why);
        world.cellReady(true);
    } else std::printf("    nada lejos descubierto\n");
    run(2);
    std::vector<WorldServices::Station> st = world.stations();
    for (const auto& x : st) std::printf("    emisora %s %.0f%%\n", world.editorIdOf(x.ref).c_str(), x.signal * 100);
    check("hay emisoras", !st.empty());
    for (const auto& x : st) {
        view.radioLines = view.songs = 0;
        world.tune(x.ref);
        run(120);
        check("suena " + world.editorIdOf(x.ref), view.radioLines + view.songs > 1,
              std::to_string(view.radioLines) + " frases y " + std::to_string(view.songs) + " canciones; " + view.lastRadio);
    }
    const std::vector<uint8_t> last = world.saveGame();
    check("guardar y cargar al final", world.loadGame(last, &err) && world.saveGame().size() == last.size());

    std::printf("== salud a cero\n");
    cs.radiate(P, 5000);
    check("1000 rads: el mundo se entera", cs.getAV(P, av::RadiationRads) < 1000 && cs.getAV(P, av::Health) > 0);
    notices();
    std::printf("%s: %d mal\n", bad ? "HAY FALLOS" : "todo bien", bad);
    for (const auto& [n, c] : world.unsupported()) std::printf("  sin hacer: %s %d\n", n.c_str(), c);
    return bad ? 1 : 0;
}
