// Órdenes de f3info del personaje del jugador: valores de actor, inventario y menús (S.P.E.C.I.A.L., habilidades
// destacadas, Pip-Boy). Todo se lee de los datos del usuario; aquí solo se imprimen recuentos y nombres.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "data/esm.h"
#include "world/character.h"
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

int personajeCommand(const std::string& cmd, int argc, char** argv) {
    static const std::set<std::string> mine = {"registro", "registros", "stats", "inventario", "menu", "personaje"};
    if (!mine.count(cmd)) return -1;
    if (argc < (cmd == "personaje" ? 3 : 4)) return 2;
    EsmFile esm;
    std::string err;
    if (!esm.load(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }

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
                             : ch == 'r' ? MenuInput::Right : ch == 'a' ? MenuInput::Accept : ch == 'b' ? MenuInput::Back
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
                cs.saves.list = [which] {
                    std::vector<std::pair<std::string, std::string>> l;
                    if (which != "muerte0") l = {{"auto1", "(AUTO) Refugio 101 N2"}, {"p1", "Megaton N4"}};
                    return l;
                };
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
