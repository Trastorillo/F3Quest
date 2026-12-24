// f3info dlc <Fallout3.esm> <partida.f3q>: lo que hacen las funciones de guion propias de los DLC (listas que crecen,
// agua que cambia, la IA parada y el estado de un arma), y que siga así al guardar y cargar.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "data/game_files.h"
#include "script/opcodes.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/game_world.h"

using namespace f3;

namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef;
struct View : GameView {};

int bad = 0;
void check(const std::string& what, bool ok, const std::string& extra = "") {
    std::printf("%-4s %s%s%s\n", ok ? "OK" : "MAL", what.c_str(), extra.empty() ? "" : ": ", extra.c_str());
    bad += !ok;
}

}  // namespace

int dlcCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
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

    const auto id = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        const uint32_t v = r ? r->formId : 0;
        if (!v) std::printf("  no está %s (¿falta su DLC?)\n", edid);
        return v;
    };
    const auto call = [&](uint16_t op, uint32_t self, std::vector<ScriptArg> args) {
        ScriptCall c;
        c.op = op;
        c.target = self;
        c.explicitTarget = self != 0;
        c.args = std::move(args);
        return static_cast<WorldHost&>(world).call(c);
    };
    const auto form = [](uint32_t v) { ScriptArg a; a.kind = ScriptArg::kForm, a.form = v; return a; };
    const auto num = [](double v) { ScriptArg a; a.num = v; return a; };
    const auto op = [](const char* n) { return opcodeByName(n); };
    const auto reload = [&] {
        const std::vector<uint8_t> now = world.saveGame();
        cs.addItem(P, 0xF, 1, true);  // para que cargar tenga algo que deshacer
        check("  se guarda y se carga", world.loadGame(now, &err), err);
    };

    // The Pitt: su armadura de saqueador vale para arreglar la del Yermo
    const uint32_t raider = id("RepairRaiderArmor"), pitt = id("DLC01ArmorRaider1"), armor = id("ArmorRaider01");
    if (raider && pitt && armor) {
        call(op("AddFormToFormList"), 0, {form(raider), form(pitt)});
        cs.addItem(P, armor, 1, true);
        cs.setItemCondition(P, armor, 0.3f);
        cs.addItem(P, pitt, 1, true);
        const auto spare = [&] {
            for (uint32_t r : cs.repairParts(armor)) if (r == pitt) return true;
            return false;
        };
        check("lo añadido a una lista de reparar sirve para reparar", spare());
        reload();
        check("y sigue sirviendo al cargar", spare());
    }
    // Point Lookout: los tenderos venden punga
    const uint32_t shop = id("VendorChestFoodOnly"), punga = id("DLC04PungaWild");
    if (shop && punga) {
        const auto sold = [&] {
            for (int k = 0; k < 200; ++k) {
                std::vector<std::pair<uint32_t, int>> out;
                cs.items().resolve(shop, 1, 5, out);
                for (const auto& [i, n] : out)
                    if (i == punga) return n;
            }
            return 0;
        };
        const int before = sold();
        call(op("AddItemToLeveledList"), 0, {form(shop), form(punga), num(1), num(4), num(0.25)});
        const int after = sold();
        check("lo añadido a una lista por nivel sale de ella", before == 0 && after == 4, std::to_string(before) + " y " + std::to_string(after));
        reload();
        check("y sigue saliendo al cargar", sold() == 4);
    }
    // Broken Steel: el Potomac purificado
    const uint32_t dirty = id("DLC03TBPotomacWater"), clean = id("DLC03TBCleanWater");
    if (dirty && clean) {
        const uint32_t was = waterKind(esm, dirty).drinkSpell, want = waterKind(esm, clean).drinkSpell;
        call(op("RemapWaterType"), 0, {form(dirty), form(clean)});
        check("el agua purificada es la limpia", was != want && waterKind(esm, dirty).drinkSpell == want);
        reload();
        check("y sigue limpia al cargar", waterKind(esm, dirty).drinkSpell == want);
    }
    // La IA parada
    uint32_t who = 0;
    for (uint32_t a : world.actorsInPlayerCell()) if (a != P) { who = a; break; }
    if (!who) who = id("LucasSimmsREF");
    if (who) {
        call(op("SetActorsAI"), who, {num(0)});
        check("SetActorsAI 0 lo para, sin dejarlo inconsciente", world.isFrozen(who) && world.isUnconscious(who) && call(op("GetUnconscious"), who, {}) == 0);
        reload();
        check("y sigue parado al cargar", world.isFrozen(who));
        call(op("SetActorsAI"), who, {num(1)});
        check("SetActorsAI 1 lo suelta", !world.isFrozen(who) && !world.isUnconscious(who));
    }
    // El arma en la mano
    const uint32_t gun = id("Weap10mmPistol");
    if (gun) {
        cs.addItem(P, gun, 1, true);
        cs.equipItem(P, gun, false, true);
        cs.setItemCondition(P, gun, 0.4f);
        const double a = call(op("GetWeaponHealthPerc"), P, {});
        call(op("SetWeaponHealthPerc"), P, {num(a + 25)});
        const double b = call(op("GetWeaponHealthPerc"), P, {});
        check("el estado del arma se lee y se cambia", std::fabs(a - 40) < 1 && std::fabs(b - 65) < 1, std::to_string(a) + " y " + std::to_string(b));
    }
    std::printf("%s: %d mal\n", bad ? "HAY FALLOS" : "todo bien", bad);
    return bad ? 1 : 0;
}
