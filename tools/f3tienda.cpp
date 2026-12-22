// f3info tienda <esm> [--guardar archivo | --cargar archivo]
// Las puertas con llave de los sitios con horario, con la tienda de Moira (Craterside Supply) en Megatón:
//   - entrar en horas de tienda, guardar, cargar, acercarse al guardia y salir; y lo mismo quedándose hasta la noche
//   - de noche está cerrada por fuera, y dentro es allanamiento si se ha forzado
//   - las dos hojas de una puerta con destino comparten cerradura (todas las del juego)
// --guardar deja una partida dentro de la tienda de noche; --cargar comprueba que en una así se puede salir sin que
// nadie ataque (sirve para las hechas con versiones anteriores).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/esm.h"
#include "world/character.h"
#include "world/game_world.h"
#include "world/hooks.h"

using namespace f3;

namespace {
constexpr uint32_t P = QuestRuntime::kPlayerRef, kInside = 0x00003A43, kOutside = 0x00003A1D, kGuard = 0x0001FF18;

struct Game : GameView {
    const EsmFile& esm;
    const QuestDb& db;
    std::unique_ptr<GameWorld> w;
    std::unique_ptr<CharacterSystem> cs;
    bool verbose = false;
    bool attacked = false;  // el guardia ha llegado a atacar (el combate de estas pruebas se resuelve solo)
    Game(const EsmFile& e, const QuestDb& d) : esm(e), db(d) {}
    void log(const std::string& s) override {
        if (verbose || s.find("llave") != std::string::npos || s.find("cerradura") != std::string::npos ||
            s.find("encerrado") != std::string::npos)
            std::printf("   %s\n", s.c_str());
    }
    bool make() {
        std::string err;
        w.reset();
        attacked = false;
        cs = std::make_unique<CharacterSystem>(esm);
        if (!cs->load(&err)) return false;
        w = std::make_unique<GameWorld>(esm, db, *this);
        cs->attachQuests(&db, &w->objectivesShown(), &w->objectivesDone());
        GameHooks h;
        h.actors = cs.get();
        h.character = cs.get();
        w->setHooks(h);
        return w->newGame("MegatonCratersideSupply", "DialogueMegaton");
    }
    void run(float secs) {
        for (float t = 0; t < secs; t += 0.1f) {
            w->tick(0.1f);
            cs->tick(0.1f);
            attacked |= w->combatHooks().isInCombat(kGuard);
        }
    }
    // En la calle a esa hora (y un rato después, para que el pueblo se ponga en su sitio)
    bool street(double hour) {
        if (!make()) return false;
        w->cellReady(true);
        run(1);
        w->crossDoor(kInside);
        run(1);
        w->passTime(std::fmod(hour - w->hour() + 48, 24), false);
        run(1);
        return true;
    }
    bool inShop() { return w->refCell(P) == w->refCell(kInside); }
    void notices() {
        for (const std::string& n : cs->takeNotices()) std::printf("   aviso: %s\n", n.c_str());
    }
};
}  // namespace

int tiendaCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string err, save, load;
    for (int i = 3; i + 1 < argc; i += 2) {
        if (!std::strcmp(argv[i], "--guardar")) save = argv[i + 1];
        else if (!std::strcmp(argv[i], "--cargar")) load = argv[i + 1];
    }
    EsmFile esm;
    QuestDb db;
    if (!esm.load(argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    int bad = 0;
    auto check = [&](const char* what, bool ok) {
        std::printf("%-4s %s\n", ok ? "OK" : "MAL", what);
        bad += !ok;
    };
    Game g(esm, db);
    // Guardar y volver a cargar en un mundo recién hecho; luego 30 s dentro, con el guardia delante, y salir
    auto reloadAndLeave = [&](const std::vector<uint8_t>& bytes) {
        if (!g.make()) return;
        if (!g.w->loadGame(bytes, &err)) { std::printf("MAL  no carga: %s\n", err.c_str()); ++bad; return; }
        g.w->cellReady(true);
        g.run(30);
        g.notices();
        std::printf("   son las %.1f\n", g.w->hour());
        check("el guardia no ataca", !g.attacked && g.cs->minorCrimes() == 0);
        check("se puede salir", g.w->useTeleportDoor(kInside) && !g.inShop());
    };
    if (!load.empty()) {
        std::ifstream f(load, std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::printf("== partida %s (%zu bytes)\n", load.c_str(), bytes.size());
        // Cargada, guardada otra vez dentro y vuelta a cargar: sigue pudiendo salir
        if (!g.make() || !g.w->loadGame(bytes, &err)) { std::printf("MAL  no carga: %s\n", err.c_str()); return 1; }
        g.w->cellReady(true);
        g.run(10);
        reloadAndLeave(g.w->saveGame());
        reloadAndLeave(bytes);
        g.run(6);
        check("al salir de noche, la tienda queda cerrada", !g.w->useTeleportDoor(kOutside));
        return bad ? 1 : 0;
    }
    if (!save.empty()) {
        if (!g.street(23)) return 1;
        if (!g.w->useTeleportDoor(kOutside)) { std::printf("no se puede entrar a las 23\n"); return 1; }
        g.run(2);
        const std::vector<uint8_t> bytes = g.w->saveGame();
        std::ofstream(save, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        std::printf("guardada dentro de la tienda a las %.1f\n", g.w->hour());
        return 0;
    }
    std::printf("== a las 14\n");
    if (!g.street(14)) return 1;
    check("abierta por fuera", g.w->useTeleportDoor(kOutside) && g.inShop());
    g.run(3);
    reloadAndLeave(g.w->saveGame());

    std::printf("== entra a las 19 y se queda hasta las 23\n");
    if (!g.street(19)) return 1;
    check("abierta por fuera", g.w->useTeleportDoor(kOutside) && g.inShop());
    g.run(3);
    g.w->passTime(4, false);
    g.run(30);
    check("el guardia no ataca", !g.attacked && g.cs->minorCrimes() == 0);
    reloadAndLeave(g.w->saveGame());
    g.run(6);
    check("al salir, la cierran", !g.w->useTeleportDoor(kOutside));
    g.cs->closeMenu();
    g.w->passTime(std::fmod(9 - g.w->hour() + 24, 24), false);
    g.run(1);
    check("a las 9 vuelve a estar abierta", !g.w->doorLocked(kOutside) && !g.w->doorLocked(kInside));

    std::printf("== a las 23, de noche\n");
    if (!g.street(23)) return 1;
    check("cerrada por fuera", !g.w->useTeleportDoor(kOutside) && !g.inShop());
    g.cs->closeMenu();
    g.w->lockPicked(kOutside);
    check("forzada, se entra", g.w->useTeleportDoor(kOutside) && g.inShop());
    g.run(25);
    g.notices();
    check("y es allanamiento: avisan y atacan", g.cs->minorCrimes() == 1 && g.attacked);

    // Todas las puertas del juego con cerradura en una de las hojas
    int pairs = 0, differ = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !(r.flags & 0x400) || !esm.subRecords(r, subs, scratch)) continue;
        uint32_t other = 0;
        bool lock = false;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("XTEL") && s.size >= 4) std::memcpy(&other, s.data, 4);
            if (s.type == fourcc("XLOC")) lock = true;
        }
        if (!other || !lock) continue;
        ++pairs;
        differ += g.w->doorLocked(r.formId) != g.w->doorLocked(other);
    }
    std::printf("   %d puertas con cerradura, %d con una hoja cerrada y la otra abierta\n", pairs, differ);
    check("las dos hojas coinciden", differ == 0);
    std::printf("%d fallos\n", bad);
    return bad ? 1 : 0;
}
