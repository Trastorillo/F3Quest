// f3info carga <Data> <salida> [fichas | pantalla | partida]: las pantallas de carga. Qué fichas salen en cada sitio, y la pantalla de las gafas
// (android/load_screen_vr.cpp) con un reloj de mentira: textos, pases, fundido, cierre y carga que falla. Capturas en
// <salida>_*.png
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>
#include <string>
#include <thread>

#include "data/esm.h"
#include "data/game_files.h"
#include "load_screen_vr.h"
#include "preview.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/game_world.h"
#include "world/savegame.h"

bool openGameData(const f3::EsmFile& esm, const std::string& dir, f3::GameData& gd, std::string* err);

namespace {

using Kind = LoadScreenVr::Kind;

struct Quiet : f3::GameView {};

struct Test {
    std::shared_ptr<f3::EsmFile> esm = std::make_shared<f3::EsmFile>();
    std::shared_ptr<f3::GameData> data = std::make_shared<f3::GameData>();
    f3::LoadCards cards;
    LoadScreenVr screen;
    double clock = 100;
    std::vector<std::string> sounds;
    std::string out;
    int bad = 0;

    void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what.c_str()), bad += !ok; }
    uint32_t id(const char* edid) const { const f3::Record* r = esm->byEditorId(edid); return r ? r->formId : 0; }
    void frame(double dt) {
        clock += dt;
        XrPosef head{};
        head.orientation.w = 1;
        screen.update(head);
    }
    void settle() { for (int i = 0; i < 8; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(25)), frame(0); }  // los otros hilos
    // Pasa el tiempo; de vez en cuando se espera a los otros hilos, que van con el reloj de verdad
    void run(double seconds) { for (double t = 0; t < seconds - 0.001; t += 0.3) frame(std::min(0.3, seconds - t)); }
    // Hasta que se vea algo; devuelve los segundos de verdad que ha tardado
    double wait() {
        const auto from = std::chrono::steady_clock::now();
        auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); };
        while (!screen.shown() && secs() < 20) std::this_thread::sleep_for(std::chrono::milliseconds(2)), frame(0);
        return secs();
    }
    const std::vector<uint8_t>& px() const { return screen.gl().pixels(); }
    void shot(const std::string& name) {
        std::vector<uint8_t> rgb;
        for (size_t i = 0; i < px().size(); ++i) if (i % 4 != 3) rgb.push_back(px()[i]);
        if (!rgb.empty()) f3::writePng(out + "_" + name + ".png", f3::MenuDoc::kW, f3::MenuDoc::kH, rgb);
    }
    // Luz media de un trozo de la pantalla
    double light(int x0, int y0, int x1, int y1) const {
        double s = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) s += px()[(size_t(y) * size_t(f3::MenuDoc::kW) + size_t(x)) * 4 + 1];
        return px().empty() ? 0 : s / double(x1 - x0) / double(y1 - y0);
    }
};

// Las reglas de elección, muchas veces para que el azar no tape nada
void choice(Test& t) {
    struct Place { const char* edid; bool own; };
    static const Place kPlaces[] = {{"Vault101d", true}, {"MegatonCraterSideSupply", true}, {"SpringvaleSchool01", false}, {"Wasteland", false},
                                    {"MegatonWorld", false}, {"TranquilityLane", true}, {"DLC02AnchorageBattle", true}, {"DLC4Pointlookout", true}};
    std::mt19937 rng(7);
    for (const Place& p : kPlaces) {
        const uint32_t id = t.id(p.edid);
        if (!id) { t.check(false, std::string(p.edid) + ": no está"); continue; }
        size_t own = 0;
        for (const f3::LoadCard& c : t.cards.all()) own += std::count(c.places.begin(), c.places.end(), id) > 0;
        bool sizes = true, first = true, rest = true, unique = true, only = true;
        std::set<uint32_t> seen;
        for (int k = 0; k < 300; ++k) {
            const auto all = t.cards.pick(id, false, false, rng);
            sizes = sizes && all.size() == 4;
            std::set<std::string> icons;
            for (size_t i = 0; i < all.size(); ++i) {
                const bool here = std::count(all[i].places.begin(), all[i].places.end(), id) > 0;
                if (i == 0 && own) first = first && here;
                else rest = rest && all[i].places.empty();
                unique = unique && icons.insert(all[i].icon).second;
                if (here) seen.insert(all[i].id);
            }
            const auto mine = t.cards.pick(id, false, true, rng);
            for (const auto& c : mine) only = only && (own ? std::count(c.places.begin(), c.places.end(), id) > 0 : c.id == 0);
            only = only && !mine.empty() && mine.size() <= 4;
        }
        t.check((own > 0) == p.own && seen.size() == own, std::string(p.edid) + ": " + std::to_string(own) + " fichas propias, y salen todas");
        t.check(sizes && first && rest && unique, std::string(p.edid) + ": cuatro, la propia delante, las demás generales y sin repetir");
        t.check(only, std::string(p.edid) + ": con SetLocationSpecificLoadScreensOnly, solo las suyas" + (own ? "" : " (ninguna: la de bienvenida)"));
    }
    const auto menu = t.cards.pick(0, true, false, rng);
    t.check(menu.size() > 4 && menu.size() <= 20 && std::all_of(menu.begin(), menu.end(), [](const f3::LoadCard& c) { return c.mainMenu; }),
            "partida nueva: " + std::to_string(menu.size()) + " fichas, las del menú principal");
    bool range = true;
    std::set<int> plates;
    for (const auto& c : t.cards.all()) {
        const int n = f3::LoadCards::plate(c.icon);
        range = range && n >= 0 && n < 100000;
        plates.insert(n);
    }
    t.check(range && plates.size() > 50, "número de placa: " + std::to_string(plates.size()) + " distintos en " + std::to_string(t.cards.all().size()) + " fichas");
}

f3::LoadPlayer someone() {
    f3::LoadPlayer p;
    p.objective = "Follow Dad's escape plan and leave the Vault.";
    p.level = 7;
    p.progress = 0.4f;
    for (int i = 0; i < 26; ++i) p.counters.push_back({"Counter " + std::to_string(i), i * 3});
    return p;
}

void screens(Test& t) {
    LoadScreenVr& s = t.screen;
    s.setClock([&t] { return t.clock; });
    s.setSound([&t](const std::string& e) { t.sounds.push_back(e); });
    s.initGl();
    // Interior por una puerta: la rueda y nada más, desde la primera carga (con lo de siempre aún sin leer)
    s.open(Kind::kInterior, t.id("Vault101d"), false);
    s.setData(t.esm, t.data);
    std::printf("     la primera vez, a la vista en %.2f s\n", t.wait());
    t.frame(0.5), t.shot("interior");
    const auto wheel = t.px();
    t.check(s.cards().empty() && t.light(560, 640, 720, 900) > 0.5 && t.light(0, 0, 1280, 600) < 0.01, "a un interior: solo la rueda, sobre negro");
    t.frame(1.3), t.shot("interior2");
    t.check(t.px() != wheel, "la rueda se mueve");
    s.close();
    t.check(!s.active(), "se cierra al momento");
    for (int i = 0; i < 12; ++i) t.frame(0.01);

    // A un exterior: fichas y datos del personaje
    s.open(Kind::kFull, t.id("Wasteland"), false);
    t.check(s.wantsPlayer(), "pide los datos del personaje");
    s.setPlayer(someone());
    std::printf("     las siguientes, a la vista en %.2f s\n", t.wait());
    t.check(t.light(0, 0, 1280, 960) < 0.5, "empieza en negro");
    double last = 0;
    bool rising = true;
    for (int i = 0; i < 6; ++i) {
        t.frame(0.12);
        const double l = t.light(0, 0, 1280, 960);
        rising = rising && l > last;
        last = l;
        if (i == 2) t.shot("fundido");
    }
    t.check(rising, "fundido de entrada de 0,75 s");
    t.frame(0.06);
    t.run(0.5), t.shot("entra");
    t.check(s.show().text() < 0, "mientras entra la ilustración no hay texto");
    t.run(0.6), t.settle(), t.frame(0.05), t.shot("yermo1");
    t.check(s.show().text() == 0 && t.sounds.empty(), "al llegar sale su texto; la primera entra sin sonido");
    const std::vector<uint8_t> one = t.px();
    t.run(9.2), t.settle(), t.run(1.0);
    t.check(s.show().move() == f3::MenuSlides::kNext && s.show().text() < 0 && !t.sounds.empty() && t.sounds[0] == "UILoadScreenMicroFiche01",
            "a los 10 s pasa a la siguiente, con su sonido y sin texto");
    t.run(0.5), t.settle(), t.frame(0.02), t.shot("cambio");
    t.run(1.8), t.settle(), t.frame(0.05), t.shot("yermo2");
    t.check(s.show().text() == 1 && t.px() != one, "segunda ficha con su texto");
    t.sounds.clear();
    t.run(10.4), t.settle(), t.run(0.3), t.shot("vuelta");
    t.check(s.show().move() == f3::MenuSlides::kBack && !t.sounds.empty(), "la tercera entra hacia atrás");
    t.run(2.6), t.settle(), t.frame(0.05), t.shot("yermo3");
    t.check(s.show().text() == 2 && s.show().stats() > 0, "tercera ficha, y los contadores han rotado");
    s.close();
    t.frame(0.05);
    t.check(!s.active(), "se cierra");

    // Cargar una partida de un interior con fichas propias
    for (const char* place : {"Vault101d", "MegatonCraterSideSupply", "DLC4Pointlookout", "DLC02AnchorageBattle"}) {
        s.open(Kind::kFull, t.id(place), false);
        t.wait();
        t.run(2.4), t.settle();
        t.check(s.active() && !s.cards().empty() && std::count(s.cards()[0].places.begin(), s.cards()[0].places.end(), t.id(place)) > 0,
                std::string("partida en ") + place + ": empieza por una suya");
        if (std::string(place) == "Vault101d") {
            t.shot("partida_sin_datos");  // hasta que la partida está leída, sin lo del personaje
            s.setPlayer(someone());
            t.settle(), t.frame(0.05);
        }
        t.shot(std::string("partida_") + place);
        s.close();
        t.frame(0.05), t.settle();
    }
    // Partida nueva
    s.open(Kind::kNewGame, 0, false);
    t.check(!s.wantsPlayer(), "partida nueva: sin datos del personaje");
    t.wait(), t.run(2.4), t.settle(), t.frame(0.05), t.shot("nueva");
    t.check(s.cards().size() > 4, "partida nueva: fichas del menú principal");
    // Otra petición con ella puesta no la reinicia; y cerrarla a medias no deja nada de una carga en la siguiente
    const auto keep = s.cards();
    s.open(Kind::kInterior, t.id("Vault101a"), false);
    t.check(s.kind() == Kind::kNewGame && s.cards().size() == keep.size() && s.cards()[0].id == keep[0].id, "abierta otra vez: sigue la que hay");
    s.close();
    s.open(Kind::kFull, t.id("Wasteland"), false);
    t.frame(0.01);
    s.close();
    s.open(Kind::kFull, t.id("Vault101d"), true);
    t.wait(), t.run(2.4), t.settle();
    t.check(s.cards().size() == 4 || !s.cards().empty(), "abrir y cerrar deprisa");
    bool mine = true;
    for (const auto& c : s.cards()) mine = mine && std::count(c.places.begin(), c.places.end(), t.id("Vault101d")) > 0;
    t.check(mine, "solo fichas del sitio");
    // Una sola ficha: pasa una vez a ella misma y se queda
    f3::LoadShow one1;
    f3::MenuSlides slides;
    slides.load(*t.data);
    one1.start(1, 0);
    int moves = 0;
    auto was = one1.move();
    for (double c = 0; c < 60; c += 0.05) {
        one1.update(c, slides, true);
        moves += one1.move() != was;
        was = one1.move();
    }
    t.check(moves == 1 && one1.text() == 0, "con una sola ficha pasa una vez y se queda");
    s.close();
}

// Una carga que no acaba nunca: pasado el límite, quien la usa la quita (updateLoading en main.cpp)
void limit(Test& t) {
    t.screen.open(Kind::kFull, t.id("Wasteland"), false);
    t.wait();
    for (int i = 0; i < 26; ++i) t.frame(5);
    t.check(t.screen.seconds() > LoadScreenVr::kLimitSeconds, "una carga sin fin pasa del límite");
    t.screen.close();
    t.frame(0.05);
    t.check(!t.screen.active(), "y se quita");
    // Datos sin nada de la carga: no se cae y no pinta nada
    LoadScreenVr empty;
    empty.initGl();
    empty.setData(t.esm, std::make_shared<f3::GameData>());
    XrPosef head{};
    head.orientation.w = 1;
    for (const Kind k : {Kind::kFull, Kind::kInterior}) {
        empty.open(k, 0, false);
        for (int i = 0; i < 40; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5)), empty.update(head);
        empty.close();
    }
    t.check(!empty.active(), "sin los ficheros de la carga no se cae");
}

// El personaje de verdad, el guion y la partida guardada
void game(Test& t) {
    f3::QuestDb db;
    std::string err;
    if (!db.load(*t.esm, &err)) { t.check(false, "misiones: " + err); return; }
    Quiet view;
    f3::CharacterSystem cs(*t.esm);
    cs.load(&err);
    f3::GameWorld w(*t.esm, db, view);
    cs.attachQuests(&db, &w.objectivesShown(), &w.objectivesDone());
    f3::GameHooks h;
    h.actors = &cs, h.character = &cs;
    w.setHooks(h);
    w.newGame("Vault101d", "CG00");
    t.check(cs.menus().loadPlayer().objective.empty(), "recién empezada no hay objetivo");
    cs.player().addXP(300);
    const f3::LoadPlayer p = cs.menus().loadPlayer();
    t.check(p.level == 2 && p.progress > 0.28f && p.progress < 0.29f && p.counters.size() == 26, "300 de experiencia: nivel 2 y 100 de 350 hasta el 3");
    for (const char* place : {"0", "1"}) {
        // Se pone a 1 en CG00-CG04 y MQ04, y a 0 al salir
        f3::ScriptCall c;
        c.op = 0x1200;  // SetLocationSpecificLoadScreensOnly
        c.args.push_back({});
        c.args.back().num = place[0] - '0';
        static_cast<f3::WorldHost&>(w).call(c);
        const auto bytes = w.saveGame();
        const bool on = place[0] == '1';
        t.check(w.placeScreensOnly() == on && f3::savedPlaceScreensOnly(bytes) == on, std::string("SetLocationSpecificLoadScreensOnly ") + place + ": vale y se guarda");
        c.args.back().num = !on;
        static_cast<f3::WorldHost&>(w).call(c);
        const auto from = std::chrono::steady_clock::now();
        const bool back = w.loadGame(bytes, &err);
        std::printf("     leer la partida (en el hilo de pintar): %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        t.check(back && w.placeScreensOnly() == on, "  y vuelve al cargar");
    }
}

}  // namespace

int cargaCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    Test t;
    t.out = argv[3];
    const std::string dir = argv[2];
    std::string err;
    for (const std::string& name : f3::gamePlugins()) {
        const bool first = t.esm->plugins().empty();
        if (!(first ? t.esm->load(dir + "/" + name, &err) : t.esm->addPlugin(dir + "/" + name, &err))) {
            std::printf("%s: %s\n", name.c_str(), err.c_str());
            if (first) return 1;
        }
    }
    if (!openGameData(*t.esm, dir, *t.data, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    t.cards.load(*t.esm, *t.data);
    const std::string part = argc > 4 ? argv[4] : "";
    if (part.empty() || part == "fichas") choice(t);
    if (part.empty() || part == "pantalla") screens(t), limit(t);
    if (part.empty() || part == "partida") game(t);
    std::printf("%d fallos\n", t.bad);
    return t.bad ? 1 : 0;
}
