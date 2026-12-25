// Órdenes de f3info del personaje del jugador: valores de actor, inventario y menús (S.P.E.C.I.A.L., habilidades
// destacadas, Pip-Boy). Todo se lee de los datos del usuario; aquí solo se imprimen recuentos y nombres.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/esm.h"
#include "script/opcodes.h"
#include "world/character.h"
#include "world/game_world.h"
#include "world/quest.h"

using namespace f3;

namespace {

void hexdump(const uint8_t* p, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) std::printf("%02X%s", p[i], (i % 4 == 3) ? " " : "");
}

const Record* findRecord(const EsmFile& esm, const char* s) {
    const Record* r = esm.byEditorId(s);
    if (!r) r = esm.byFormId(uint32_t(std::strtoul(s, nullptr, 16)));
    return r;
}

// Subregistros de un registro: tipo, tamaño, texto si lo parece y bytes
int dumpRecord(const EsmFile& esm, const Record& r) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return 1;
    std::printf("== %s %08X %s flags=%08X\n", fourccStr(r.type).c_str(), r.formId, esm.editorId(r).c_str(), r.flags);
    for (const SubRecord& s : subs) {
        std::printf("  %s %4u  ", fourccStr(s.type).c_str(), s.size);
        bool text = s.size > 1 && s.data[s.size - 1] == 0;
        for (uint32_t i = 0; text && i + 1 < s.size; ++i)
            if (s.data[i] < 0x20 || s.data[i] >= 0x7F) text = false;
        if (text) std::printf("\"%.*s\"", int(s.size - 1), reinterpret_cast<const char*>(s.data));
        else hexdump(s.data, s.size < 96 ? s.size : 96);
        std::printf("\n");
    }
    return 0;
}

// Pinta una pantalla de menú como texto
void printScreen(const MenuScreen& s) {
    std::printf("+---- %s\n", s.title.c_str());
    if (!s.tabs.empty()) {
        std::printf("|");
        for (size_t i = 0; i < s.tabs.size(); ++i) std::printf(int(i) == s.tab ? " [%s]" : "  %s ", s.tabs[i].c_str());
        std::printf("\n");
    }
    if (!s.subtabs.empty()) {
        std::printf("|");
        for (size_t i = 0; i < s.subtabs.size(); ++i)
            std::printf(int(i) == s.subtab ? " <%s>" : "  %s ", s.subtabs[i].c_str());
        std::printf("\n");
    }
    for (size_t i = 0; i < s.lines.size(); ++i) {
        const MenuLine& l = s.lines[i];
        std::printf("| %s %s%-28s %s%s\n", int(i) == s.selected ? ">" : " ", l.mark ? "* " : "  ", l.text.c_str(),
                    l.value.c_str(), l.dim ? "  (apagado)" : "");
    }
    for (const std::string& t : s.info) std::printf("|   %.100s\n", t.c_str());
    std::printf("+---- %s\n", s.footer.c_str());
}

void printStats(CharacterSystem& cs, uint32_t ref) {
    ActorStats& st = cs.stats(ref);
    StatsDb& db = cs.statsDb();
    std::printf("%s (base %08X) nivel %d\n", cs.formName(cs.baseOf(ref)).c_str(), cs.baseOf(ref), st.level());
    for (int a = av::Strength; a <= av::Luck; ++a) std::printf("  %-16s %3.0f\n", db.name(a).c_str(), st.get(a));
    for (int a : {int(av::Health), int(av::ActionPoints), int(av::CarryWeight), int(av::CritChance), int(av::MeleeDamage),
                  int(av::UnarmedDamage), int(av::Karma)})
        std::printf("  %-16s %6.1f\n", db.name(a).c_str(), st.get(a));
    for (int a = av::Barter; a <= av::Unarmed; ++a)
        if (av::usedSkill(a))
            std::printf("  %-16s %3.0f%s\n", db.name(a).c_str(), st.get(a), st.tagged(a) ? "  (destacada)" : "");
}

void printInventory(CharacterSystem& cs, uint32_t ref) {
    Inventory& inv = cs.inventory(ref);
    std::printf("inventario de %s: %zu objetos, %.1f de peso\n", cs.formName(cs.baseOf(ref)).c_str(), inv.items().size(),
                inv.weight(cs.items()));
    for (const InvEntry& e : inv.items()) {
        const ItemInfo* in = cs.items().item(e.form);
        std::printf("  %s %4d  %-28s %s %08X%s\n", e.equipped ? "*" : " ", e.count, in ? in->name.c_str() : "?",
                    in ? fourccStr(in->type).c_str() : "?", e.form, in && !in->playable ? " (no jugable)" : "");
    }
}

uint32_t parseForm(const EsmFile& esm, const char* s) {
    if (std::string(s) == "jugador" || std::string(s) == "player") return CharacterSystem::kPlayerRef;
    if (const Record* r = esm.byEditorId(s)) return r->formId;
    return uint32_t(std::strtoul(s, nullptr, 16));
}

}  // namespace

// delitos <esm>: robar, robar del bolsillo, allanar y la ventaja Caníbal en Craterside Supply (Megaton), con el mundo
int delitosTest(const EsmFile& esm) {
    std::string err;
    QuestDb db;
    if (!db.load(esm, &err)) return 1;
    struct View : GameView {
        void showMessage(const MessageBox& m) override {
            if (m.kind == MessageBox::kNotification) std::printf("    aviso del mundo: %s %s\n", m.title.c_str(), m.text.c_str());
        }
    } view;
    // Cada escena con un mundo y un personaje nuevos
    std::unique_ptr<GameWorld> wp;
    std::unique_ptr<CharacterSystem> cp;
#define world (*wp)
#define cs (*cp)
    int bad = 0;
    auto check = [&](const std::string& what, bool ok, const std::string& extra = "") {
        std::printf("%-4s %s%s%s\n", ok ? "OK" : "MAL", what.c_str(), extra.empty() ? "" : ": ", extra.c_str());
        bad += !ok;
    };
    auto run = [&](float secs) {
        for (float t = 0; t < secs; t += 0.1f) {
            world.tick(0.1f);
            cs.tick(0.1f);
        }
    };
    auto notices = [&] { for (const std::string& n : cs.takeNotices()) std::printf("    aviso: %s\n", n.c_str()); };
    const uint32_t P = CharacterSystem::kPlayerRef;
    auto start = [&](double hour) {
        wp.reset();
        cp = std::make_unique<CharacterSystem>(esm);
        if (!cp->load(&err)) return false;
        wp = std::make_unique<GameWorld>(esm, db, view);
        cp->attachQuests(&db, &wp->objectivesShown(), &wp->objectivesDone());
        cp->log = [](const std::string& l) { std::printf("    personaje: %s\n", l.c_str()); };
        GameHooks h;
        h.actors = cp.get();
        h.character = cp.get();
        wp->setHooks(h);
        if (!world.newGame("MegatonCratersideSupply", "DialogueMegaton")) return false;
        world.cellReady(true);
        world.advanceHours(std::fmod(hour - world.hour() + 48, 24));
        run(1);
        cs.takeNotices();
        return true;
    };
    // Sale (el tendero no cierra con el jugador dentro) y vuelve a entrar con la ganzúa
    auto breakIn = [&] {
        world.crossDoor(0x00003A43);
        run(1);
        world.lockPicked(0x00003A1D);
        const bool in = world.useTeleportDoor(0x00003A1D);
        run(1);
        return in;
    };
    if (!start(12)) { std::printf("no se empieza en Craterside Supply\n"); return 1; }
    std::printf("== Craterside Supply a las %.1f\n", world.hour());
    for (uint32_t a : world.actorsHere()) std::printf("    hay %s%s\n", world.editorIdOf(a).c_str(), world.isDead(a) ? " (muerto)" : "");
    std::vector<uint32_t> look = world.onlookers();
    check("hay quien mira", !look.empty(), std::to_string(look.size()));
    // Robar: el primer objeto suelto con dueño
    uint32_t item = 0;
    for (uint32_t u : world.usables())
        if (world.isItem(u) && !world.hasActivate(u) && cs.crimeOwnerOf(u)) { item = u; break; }
    check("hay algo con dueño", item != 0, item ? world.editorIdOf(item) : "");
    if (item) {
        const double karma = cs.getAV(P, av::Karma);
        world.activate(item);
        notices();
        check("robarlo baja el karma", cs.getAV(P, av::Karma) < karma, std::to_string(cs.getAV(P, av::Karma)));
        check("y es un delito menor", cs.minorCrimes() == 1, std::to_string(cs.minorCrimes()));
        int fighting = 0;
        for (uint32_t a : world.actorsHere()) fighting += world.combatHooks().isInCombat(a);
        check("los suyos atacan", fighting > 0, std::to_string(fighting));
        check("GetMinorCrimeCount", world.crimeFunction("GetMinorCrimeCount", P, 0, 0, 0, 0) == 1);
    }
    // Comprar y vender no es robar, aunque la caja de la tienda tenga dueño y miren
    if (!start(12)) return 1;
    uint32_t shop = 0;
    for (uint32_t a : world.actorsHere())
        if (!world.isDead(a) && world.merchantBox(a) && cs.crimeOwnerOf(cs.stockOf(a))) { shop = a; break; }
    check("hay tienda con caja con dueño", shop != 0, shop ? world.editorIdOf(shop) : "");
    if (shop) {
        cs.addItem(P, CharacterSystem::kCaps, 5000, true);
        const double karma = cs.getAV(P, av::Karma);
        uint32_t what = 0;
        for (const InvEntry& e : cs.inventory(cs.stockOf(shop)).items())
            if (e.form != CharacterSystem::kCaps && cs.trade(shop, e.form, true)) { what = e.form; break; }
        const bool sold = what && cs.trade(shop, what, false);
        run(1);
        notices();
        int fighting = 0;
        for (uint32_t a : world.actorsHere()) fighting += world.combatHooks().isInCombat(a);
        check("se compra y se vende", sold);
        check("sin karma, sin delito y sin enfados", cs.getAV(P, av::Karma) == karma && cs.minorCrimes() == 0 && !fighting,
              std::to_string(cs.minorCrimes()) + " delitos, " + std::to_string(fighting) + " atacan");
        // Con un compañero, también agachado: se habla, no se le roba del bolsillo
        ScriptCall hire;
        for (uint32_t op = 0; op < 0x1400 && !hire.op; ++op)
            if (const char* s = opcodeName(uint16_t(op)); s && std::string(s) == "SetPlayerTeammate") hire.op = uint16_t(op);
        hire.target = shop, hire.explicitTarget = true;
        hire.args.push_back({ScriptArg::kNumber, 1});
        world.call(hire);
        world.setPlayerSneaking(true);
        world.activate(shop);
        check("a un compañero, agachado, no se le roba", world.isTeammate(shop) && !cs.pickpocketing(shop));
        world.setPlayerSneaking(false);
    }
    // Robar del bolsillo, agachado
    if (!start(12)) return 1;
    world.setPlayerSneaking(true);
    uint32_t mark = 0;
    for (uint32_t a : world.actorsHere())
        if (!world.isDead(a) && world.isActor(a) && !world.isCreature(a)) { mark = a; break; }
    if (mark) {
        world.activate(mark);
        check("agachado, activar a alguien abre su bolsillo", cs.menus().kind() == CharacterMenus::kContainer && cs.pickpocketing(mark),
              world.editorIdOf(mark));
        int got = 0, tries = 0;
        while (cs.menus().open() && tries++ < 40) {
            std::vector<InvEntry> all = cs.inventory(mark).items();
            uint32_t pick = 0;
            for (const InvEntry& e : all)
                if (!cs.inventory(mark).equipped(e.form)) { pick = e.form; break; }
            if (!pick) break;
            std::printf("    probabilidad con %s: %d%%\n", cs.formName(pick).c_str(), cs.pickpocketChance(mark, pick, 1));
            got += cs.transfer(mark, pick, 1, true);
        }
        notices();
        std::printf("    se lleva %d; delitos menores %d\n", got, cs.minorCrimes());
        check("o se lo lleva o le pillan", got > 0 || cs.minorCrimes() == 1);
        if (!cs.menus().open()) {
            world.activate(mark);
            check("pillado: no se puede otra vez", !cs.pickpocketing(mark));
            if (world.menuOpen()) world.pressButton(0);
        }
    }
    // Allanamiento: la tienda de noche
    if (!start(23.5) || !breakIn()) return 1;
    world.setPlayerSneaking(false);
    int maxLevel = 0;
    for (int s = 0; s < 20; ++s) {
        run(1);
        maxLevel = std::max(maxLevel, int(world.crimeFunction("GetTrespassWarningLevel", P, 0, 0, 0, 0)));
    }
    notices();
    check("de noche es allanamiento", world.crimeFunction("IsTrespassing", P, 0, 0, 0, 0) == 1, "aviso " + std::to_string(maxLevel));
    check("tres avisos y delito", maxLevel == 3 && cs.minorCrimes() == 1, std::to_string(cs.minorCrimes()));
    if (!start(23.5) || !breakIn()) return 1;
    world.crimeFunction("SetCellPublicFlag", 0, world.playerCellId(), 0, 0, 1);
    run(6);
    check("SetCellPublicFlag: ya no", world.crimeFunction("IsTrespassing", P, 0, 0, 0, 0) == 0);
    // Caníbal
    if (!start(12)) return 1;
    const Record* cannibal = esm.byEditorId("Cannibal");
    uint32_t victim = 0;
    for (uint32_t a : world.actorsHere())
        if (world.isActor(a) && !world.isEssential(a) && !world.isCreature(a)) victim = a;
    if (cannibal && victim) {
        cs.addPerk(cannibal->formId);
        if (!world.isDead(victim)) world.killActor(victim, 0);
        run(1);
        world.setPlayerSneaking(true);
        cs.damageAV(P, av::Health, 50);
        const double hp = cs.getAV(P, av::Health);
        world.activate(victim);
        check("Caníbal: activar el cadáver da a elegir", cs.menus().kind() == CharacterMenus::kChoice,
              cs.menus().open() ? cs.menus().screen().lines.front().text : "");
        if (cs.menus().kind() == CharacterMenus::kChoice) {
            cs.menus().input(MenuInput::Accept);
            run(1);
            notices();
            check("se lo come", world.crimeFunction("HasBeenEaten", victim, 0, 0, 0, 0) == 1 && cs.getAV(P, av::Health) > hp,
                  std::to_string(hp) + " -> " + std::to_string(cs.getAV(P, av::Health)));
            world.activate(victim);
            check("dos veces no", cs.menus().kind() != CharacterMenus::kChoice);
        }
    } else check("hay a quién comerse", false);
    // Mister Sandman: StartMisterSandman sobre alguien vivo lo mata el jugador (el guion de la ventaja da la experiencia)
    if (!start(12)) return 1;
    uint32_t sleeper = 0;
    for (uint32_t a : world.actorsHere())
        if (!world.isDead(a) && world.isActor(a) && !world.isEssential(a) && !world.isCreature(a)) sleeper = a;
    if (sleeper) {
        const double karma = cs.getAV(P, av::Karma);
        world.crimeFunction("StartMisterSandman", sleeper, P, 0, 0, 0);
        run(0.5f);
        check("Mister Sandman: lo mata el jugador", world.isDead(sleeper) && world.crimeFunction("GetSandman", P, 0, 0, 0, 0) == 1,
              world.editorIdOf(sleeper) + ", karma " + std::to_string(karma) + " -> " + std::to_string(cs.getAV(P, av::Karma)));
        run(3);
        check("GetSandman vuelve a 0", world.crimeFunction("GetSandman", P, 0, 0, 0, 0) == 0);
    }
    const Record* sandman = esm.byEditorId("MisterSandman");
    if (sandman) {
        cs.addPerk(sandman->formId);
        uint32_t awake = 0;
        for (uint32_t a : world.actorsHere())
            if (!world.isDead(a) && world.isActor(a) && !world.isCreature(a)) awake = a;
        world.setPlayerSneaking(true);
        if (awake) world.activate(awake);
        check("despierto no da la opción de Sandman", cs.menus().kind() != CharacterMenus::kChoice);
        if (cs.menus().open()) cs.closeMenu();
        if (world.menuOpen()) world.pressButton(0);
    }
    cs.commitCrime(CharacterSystem::Crime::Murder, 0, 0, 0, world.actorsHere().front());  // con testigo seguro
    const std::vector<uint8_t> bytes = world.saveGame();
    const int minor = cs.minorCrimes(), major = cs.majorCrimes();
    check("guardar y cargar con delitos", major > 0 && world.loadGame(bytes, &err) && cs.minorCrimes() == minor && cs.majorCrimes() == major,
          std::to_string(minor) + " menores, " + std::to_string(major) + " mayores");
    std::printf("%s: %d mal\n", bad ? "HAY FALLOS" : "todo bien", bad);
#undef world
#undef cs
    return bad ? 1 : 0;
}

int personajeCommand(const std::string& cmd, int argc, char** argv) {
    static const std::set<std::string> mine = {"registro", "registros", "stats", "inventario", "menu", "personaje", "delitos"};
    if (!mine.count(cmd)) return -1;
    if (argc < (cmd == "personaje" || cmd == "delitos" ? 3 : 4)) return 2;
    EsmFile esm;
    std::string err;
    if (!esm.load(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }

    if (cmd == "delitos") return delitosTest(esm);
    if (cmd == "registro") {
        for (int a = 3; a < argc; ++a) {
            const Record* r = findRecord(esm, argv[a]);
            if (!r) { std::printf("%s: no está\n", argv[a]); continue; }
            dumpRecord(esm, *r);
        }
        return 0;
    }
    if (cmd == "registros") {
        // registros <esm> <TIPO> [máximo]: todos los de un tipo
        uint32_t t = fourcc("XXXX");
        if (std::strlen(argv[3]) == 4) std::memcpy(&t, argv[3], 4);
        int maxN = argc > 4 ? std::atoi(argv[4]) : 1000000, n = 0;
        for (const Record& r : esm.records())
            if (r.type == t && n++ < maxN) dumpRecord(esm, r);
        std::printf("%d registros %s\n", n, argv[3]);
        return 0;
    }
    CharacterSystem cs(esm);
    if (!cs.load(&err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    cs.log = [](const std::string& l) { std::printf("%s\n", l.c_str()); };

    if (cmd == "stats") {
        // stats <esm> <jugador|NPC_|referencia>
        printStats(cs, parseForm(esm, argv[3]));
        return 0;
    }
    if (cmd == "inventario") {
        // inventario <esm> <jugador|NPC_|CONT|referencia>
        printInventory(cs, parseForm(esm, argv[3]));
        return 0;
    }
    if (cmd == "menu" || cmd == "personaje") {
        // menu <esm> special|tags|pipboy|contenedor <ref> [teclas]: teclas u d l r a b x (arriba, abajo, izquierda,
        // derecha, aceptar, atrás, pestaña); imprime la pantalla tras cada una.
        // personaje <esm>: lo que hacen CG02-CG04 con el personaje, paso a paso, con los menús contestados solos.
        QuestDb db;
        db.load(esm, &err);
        std::set<std::pair<uint32_t, uint32_t>> shown, done;
        cs.attachQuests(&db, &shown, &done);
        bool closed = false;
        auto onDone = [&] { closed = true; std::printf("  (menú cerrado)\n"); };
        auto keys = [&](const std::string& k) {
            for (char ch : k) {
                MenuInput in = ch == 'u' ? MenuInput::Up : ch == 'd' ? MenuInput::Down : ch == 'l' ? MenuInput::Left
                             : ch == 'r' ? MenuInput::Right : ch == 'a' ? MenuInput::Accept : ch == 'b' ? MenuInput::Back : ch == 'y' ? MenuInput::Alt
                             : MenuInput::NextTab;
                cs.menus().input(in);
            }
        };
        if (cmd == "menu") {
            std::string which = argv[3];
            if (which == "special") cs.open(GameMenu::kSpecialBook, 40, onDone);
            else if (which == "tags") cs.open(GameMenu::kTagSkills, 3, onDone);
            else if (which == "pipboy") {
                cs.equipItem(CharacterSystem::kPlayerRef, parseForm(esm, "PipBoy"), true, true);
                if (!cs.open(GameMenu::kPipboy, 0, onDone)) { std::printf("no hay Pip-Boy\n"); return 1; }
            } else if (which == "contenedor" && argc > 4) {
                cs.activate(parseForm(esm, argv[4]));
            } else if (which == "muerte" || which == "muerte0" || which == "pausa") {
                // Partidas de mentira: muerte0 es sin ninguna
                auto all = std::make_shared<std::vector<std::pair<std::string, std::string>>>();
                if (which != "muerte0") *all = {{"auto1", "(AUTO) Refugio 101 N2"}, {"p1", "Megaton N4"}, {"p2", "Springvale N3"}};
                cs.saves.list = [all] { return *all; };
                cs.saves.remove = [all](const std::string& n) {
                    std::printf("  borrar %s\n", n.c_str());
                    for (size_t i = 0; i < all->size(); ++i)
                        if ((*all)[i].first == n) return all->erase(all->begin() + long(i)), true;
                    return false;
                };
                cs.saves.card = [](const std::string& n) { return SaveCard{"Albert", "Level 4", n, "06:12:55", nullptr}; };
                cs.saves.load = [](const std::string& n) { std::printf("  cargar %s\n", n.c_str()); };
                cs.saves.save = [](const std::string& n) { std::printf("  guardar '%s'\n", n.c_str()); };
                cs.holdWorld = [&](const std::function<bool(std::function<void()>)>& open) { return open(onDone); };
                if (which == "pausa") cs.openPauseMenu();
                else {
                    cs.damageAV(CharacterSystem::kPlayerRef, av::Health, 1e6);
                    cs.playerDied();
                    for (int i = 0; i < 10; ++i) cs.tick(0.1f);
                    std::printf("fundido al segundo %.2f, menú %s\n", cs.deathFade(), cs.menus().open() ? "abierto" : "aún no");
                    for (int i = 0; i < 20; ++i) cs.tick(0.1f);
                    std::printf("fundido a los 3 s %.2f\n", cs.deathFade());
                }
            } else return 2;
            printScreen(cs.menus().screen());
            for (int a = which == "contenedor" ? 5 : 4; a < argc; ++a) {
                std::printf("== teclas %s\n", argv[a]);
                keys(argv[a]);
                if (!cs.menus().open()) break;
                printScreen(cs.menus().screen());
            }
            if (which.rfind("muerte", 0) == 0) {
                std::printf("muerto %d; 4 s después: menú %s\n", cs.playerDead(), (cs.tick(4), cs.menus().open()) ? "abierto" : "cerrado");
            }
            printStats(cs, CharacterSystem::kPlayerRef);
            printInventory(cs, CharacterSystem::kPlayerRef);
            return 0;
        }
        // personaje: los pasos de las misiones que tocan al personaje (etapas de CG02-CG04 y el guion de la salida)
        const uint32_t P = CharacterSystem::kPlayerRef;
        auto F = [&](const char* e) { return parseForm(esm, e); };
        std::printf("== partida nueva\n");
        printStats(cs, P);
        printInventory(cs, P);
        std::printf("== CG01: libro (Ssbmp 40): +2 Fuerza, +2 Agilidad, +1 Suerte\n");
        cs.open(GameMenu::kSpecialBook, 40, onDone);
        keys("rrdddddrrdra");  // F 7, A 7, S 6, LISTO
        keys("ddddddddddda");   // por si el cursor no estaba en LISTO
        std::printf("== CG02 etapa 0: RemoveAllItems, traje de niño, Pip-Boy\n");
        cs.removeAllItems(P, 0);
        cs.addItem(P, F("KIDVaultSuitChild101"), 1, true);
        cs.equipItem(P, F("KIDVaultSuitChild101"), false, true);
        cs.equipItem(P, F("PipBoy"), false, true);
        std::printf("== CG02 etapas 10-44: regalos\n");
        cs.addItem(P, F("PipBoy"), 1, false);
        cs.addItem(P, F("CG02Sweetroll"), 1, false);
        cs.addItem(P, F("BookSkillMelee"), 1, false);
        cs.addItem(P, F("KIDHatPrewarCapKid"), 1, false);
        cs.addNote(F("CG02Note"));
        cs.addItem(P, F("CG02WeapBBGun"), 1, false);
        cs.addItem(P, F("AmmoBB"), 50, false);
        cs.equipItem(P, F("CG02WeapBBGun"), false, false);
        std::printf("  GetItemCount CG02Sweetroll = %d\n", cs.itemCount(P, F("CG02Sweetroll")));
        cs.useItem(F("KIDHatPrewarCapKid"));
        cs.useItem(F("BookSkillMelee"));
        cs.removeItem(P, F("CG02Sweetroll"), 1, false);
        for (const std::string& n : cs.takeNotices()) std::printf("  aviso: %s\n", n.c_str());
        std::printf("  Pip-Boy disponible: %s; ropa:", cs.pipBoyAvailable() ? "sí" : "no");
        for (uint32_t a : cs.playerOutfit()) std::printf(" %s", cs.formName(a).c_str());
        std::printf("\n");
        cs.open(GameMenu::kPipboy, 0, onDone);
        printScreen(cs.menus().screen());
        keys("x");
        printScreen(cs.menus().screen());
        keys("x");
        keys("r");
        printScreen(cs.menus().screen());
        keys("b");
        std::printf("== CG03: G.O.A.T. (SetPlayerTagSkill Lockpick, Sneak, Melee) y SetTagSkills 3\n");
        cs.removeAllItems(P, 0);
        cs.addItem(P, F("VaultSuit101"), 1, true);
        cs.equipItem(P, F("VaultSuit101"), false, true);
        cs.equipItem(P, F("PipBoy"), false, true);
        cs.setPlayerTagSkill(av::Lockpick);
        cs.setPlayerTagSkill(av::Sneak);
        cs.setPlayerTagSkill(av::MeleeWeapons);
        cs.setTagSkills(3);
        cs.open(GameMenu::kTagSkills, 0, onDone);
        printScreen(cs.menus().screen());
        keys("ddddda");          // quita Lockpick (el 5.º)
        keys("a");               // y la vuelve a poner
        keys("dddddddddddddda"); // LISTO
        std::printf("== CG04: Vault101ExitScript (SetSPECIALPoints 40, SetTagSkills 3)\n");
        cs.setSPECIALPoints(40);
        cs.open(GameMenu::kSpecialBook, 40, onDone);
        printScreen(cs.menus().screen());
        keys("dddddddda");
        printStats(cs, P);
        printInventory(cs, P);
        return 0;
    }
    return -1;
}
