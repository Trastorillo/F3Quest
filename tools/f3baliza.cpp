// Balizas de ayuda del cooperativo (world/help_signal, net/beacons), sin gafas:
//   red baliza prueba <Data> [carpeta]   dos partidas de verdad en este PC, sin avisar a la red: lanzarla desde la pausa,
//                                        detectarla, moverse, interiores, otros mapas, quitarla, perderla y guardar. Con
//                                        carpeta, cómo se ven el mapa y la radio
//   red baliza lanzar <ip|-> <segundos> <Data> <nombre> <sitio> [sitio...]
//                                        hace de amigo que pide ayuda. sitio: celda interior o mundo (EditorID), o
//                                        Mundo,x,y; con varios, cambia cada 40 s. En la calle anda en línea recta
//   red baliza buscar <ip|-> <segundos> <Data>
//                                        hace de quien la busca, con una partida en Megatón
//   (ip: solo a esa dirección; -: a toda la red)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "data/game_files.h"
#include "preview.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/game_world.h"
#include "world/help_signal.h"
#include "world/pipboy_view.h"
#include "world/savegame.h"

using namespace f3;
using f3net::Beacons;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef;
int failures = 0;
bool check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "bien" : "MAL ", what.c_str());
    failures += !ok;
    return ok;
}
void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint16_t freePort() {
    f3net::Udp u;
    return u.open(0, nullptr) ? u.port() : 0;
}

// Una partida con su baliza: como las gafas, sin pintar nada
struct Player : GameView {
    const EsmFile& esm;
    std::string name;
    CharacterSystem cs;
    std::unique_ptr<GameWorld> w;
    HelpSignal help;
    std::vector<std::string> told;
    std::vector<uint32_t> sounds;
    std::vector<SpeechLine> lines;   // lo que ha sonado por la radio
    uint32_t lastSound = 0;
    int stops = 0, repaints = 0;

    Player(const EsmFile& e, const QuestDb& db, const std::string& who) : esm(e), name(who), cs(e) {
        std::string err;
        cs.load(&err);
        fresh(db);
        help.attach(cs);
        help.tell = [this](const std::string& s) { told.push_back(s); };
        help.changed = [this] { ++repaints, cs.menus().friendsChanged(); };
        cs.holdWorld = [this](const std::function<bool(std::function<void()>)>& open) { return w->holdMenu(open); };
    }
    ~Player() override { help.close(); }
    void fresh(const QuestDb& db) {
        w = std::make_unique<GameWorld>(esm, db, *this);
        cs.attachQuests(&db, &w->objectivesShown(), &w->objectivesDone());
        GameHooks h;
        h.actors = &cs, h.character = &cs;
        w->setHooks(h);
    }
    bool start() {
        if (!w->newGame("MegatonCratersideSupply", "DialogueMegaton")) return false;
        w->cellReady(true);
        for (int i = 0; i < 20; ++i) tick(0.1f);
        for (int i = 0; i < 8 && w->menuOpen(); ++i) w->pressButton(0), tick(0.1f);
        return true;
    }
    void tick(float dt) { w->tick(dt), cs.tick(dt); }
    void call(uint16_t op, uint32_t form) {
        ScriptCall c;
        c.op = op, c.target = P, c.explicitTarget = true;
        if (form) {
            ScriptArg a;
            a.kind = ScriptArg::kForm, a.form = form;
            c.args.push_back(a);
        }
        w->call(c);
    }
    void baptize() { call(0x11E1, 0); }          // GetPlayerName
    bool go(uint32_t space) {                    // MoveTo a algo de esa celda o mundo
        const Record* s = esm.byFormId(space);
        if (!s) return false;
        uint32_t to = 0;
        if (s->type == fourcc("CELL")) {
            for (const Record* r : esm.cellChildren(*s))
                if (r->type == fourcc("REFR")) { to = r->formId; break; }
        } else {
            for (const Record& r : esm.records())
                if (r.type == fourcc("REFR") && (r.flags & 0x400) && esm.worldOf(r) == space) { to = r.formId; break; }
        }
        if (!to) return false;
        call(0x109E, to);
        w->cellReady(true);
        float at[3];
        return w->playerSpace(at) == space;
    }
    // Una línea de la pausa, con los botones
    bool pause(const std::string& line) {
        if (!cs.openPauseMenu()) return false;
        CharacterMenus& m = cs.menus();
        for (int i = 0; i < 20; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == line) {
                m.input(MenuInput::Accept);
                return true;
            }
            m.input(MenuInput::Down);
        }
        cs.closeMenu();
        return false;
    }
    bool said(const std::string& s) const { return std::find(told.begin(), told.end(), s) != told.end(); }
    bool heard(const char* edid) const {
        const Record* r = esm.byEditorId(edid);
        return r && std::find(sounds.begin(), sounds.end(), r->formId) != sounds.end();
    }
    std::vector<WorldServices::FriendMark> marks(bool big = true) { return w->friendMarks(big); }

    void log(const std::string&) override {}
    bool askName(const std::string&, std::function<void(const std::string&)> done) override { return done(name), true; }
    void playSound(uint32_t s, const float*) override { sounds.push_back(s); }
    float radio(const SpeechLine& l, uint32_t soun) override {
        lines.push_back(l), lastSound = soun;
        return 1;
    }
    void radioStop() override { ++stops; }
};

// Las secciones de la partida, menos la cabecera (lleva la fecha)
std::vector<uint8_t> body(const std::vector<uint8_t>& save) {
    std::vector<SaveSection> s;
    std::vector<uint8_t> out;
    if (!unpackSave(save, s)) return out;
    for (const SaveSection& x : s)
        if (fourccStr(x.tag) != "HEAD") out.insert(out.end(), x.data, x.data + x.size);
    return out;
}
bool contains(const std::vector<uint8_t>& in, const std::string& what) {
    return std::search(in.begin(), in.end(), what.begin(), what.end()) != in.end();
}

int test(const std::string& dir, const std::string& out) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    auto F = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r) std::printf("  no está %s\n", edid);
        return r ? r->formId : 0u;
    };
    const uint32_t megaton = F("MegatonWorld"), wasteland = F("Wasteland"), supply = F("MegatonCratersideSupply");
    Player a(esm, db, "Alice"), b(esm, db, "Bob"), c(esm, db, "Carol");
    if (!a.start() || !b.start() || !c.start()) { std::puts("no empieza la partida"); return 1; }

    // Direcciones de este PC y nada más: sin avisos a la red de casa. Todos escriben a la de Alice menos ella, a la de Bob
    const uint16_t pa = freePort(), pb = freePort();
    auto config = [&](uint16_t port, uint16_t to, uint32_t data) {
        Beacons::Config k;
        k.port = port, k.address = "127.0.0.1:" + std::to_string(to), k.broadcast = false, k.data = data;
        return k;
    };
    a.help.setup(config(pa, pb, 77)), b.help.setup(config(pb, pa, 77)), c.help.setup(config(0, pb, 77));
    double now = 100;
    bool aOn = true;
    auto run = [&](double time) {  // el reloj es nuestro: la red de este PC contesta en el acto
        for (double end = now + time; now < end; now += 0.05) {
            if (aOn) a.help.update(now, a.w.get());
            b.help.update(now, b.w.get()), c.help.update(now, c.w.get());
            b.tick(0.05f);
            nap(1);
        }
    };
    run(0.1);

    std::puts("Lanzar y detectar, desde la pausa");
    check(!a.pause("NADA") && a.pause(help_text::kSend) && a.said(help_text::kNotYet) && !a.help.busy(), "sin nombre de jugador todavía no se puede");
    a.baptize(), b.baptize(), c.baptize();
    b.told.clear();
    check(b.pause(help_text::kDetect) && !b.cs.menus().open(), "DETECT FRIEND BEACONS está en la pausa y la cierra");
    run(1);
    b.cs.openPauseMenu();
    bool searching = false;
    for (const MenuLine& l : b.cs.menus().screen().lines) searching = searching || l.value == help_text::kSearching;
    b.cs.closeMenu();
    run(4);
    check(searching && b.said(help_text::kLooking) && b.said(help_text::kNone) && !b.help.busy(), "sin ninguna baliza lo dice, y deja la red");
    a.go(megaton);
    a.told.clear();
    check(a.pause(help_text::kSend) && a.said(help_text::kSent) && a.help.net().raised(), "SEND HELP BEACON la lanza");
    run(3);
    check(b.marks().empty() && !b.help.busy(), "sin buscar, el otro no se entera");
    a.cs.openPauseMenu();
    bool remove = false, send = false;
    for (const MenuLine& l : a.cs.menus().screen().lines) remove = remove || l.text == help_text::kRemove, send = send || l.text == help_text::kSend;
    a.cs.closeMenu();
    check(remove && !send, "con ella puesta, la misma línea es REMOVE HELP BEACON");

    // Lo que guarda Bob con las señales que tenga y, en el mismo instante, sin ninguna
    auto sameSave = [&] {
        const std::vector<uint8_t> with = b.w->saveGame();
        b.w->setFriends({});
        const std::vector<uint8_t> without = b.w->saveGame();
        return !body(with).empty() && body(with) == body(without) && !contains(with, "Alice");
    };
    const std::vector<WorldServices::Station> before = b.w->stations();
    b.help.detect();
    double t0 = now;
    while (now < t0 + 3 && b.marks().empty()) run(0.05);
    std::printf("     encontrada en %.2f s\n", now - t0);
    run(0.1);
    check(b.marks().size() == 1 && b.marks()[0].name == "Alice" && b.said(help_text::found("Alice")) && b.heard("UIRadioSignalFound"), "la encuentra: " + (b.told.empty() ? "" : b.told.back()));
    std::vector<WorldServices::Station> st = b.w->stations();
    check(st.size() == before.size() + 1 && st[0].name == "Alice Emergency Frequency", "una emisora más, con su nombre: " + (st.empty() ? "" : st[0].name));
    check(sameSave(), "la partida guardada con la señal es igual byte a byte que sin ella");
    run(0.1);

    std::puts("Mapa y radio");
    auto same = [&](const Player& who, const WorldServices::FriendMark& m) {
        float me[3], yaw;
        who.w->playerOnMap(me, yaw);
        return std::hypot(m.pos[0] - me[0], m.pos[1] - me[1]);
    };
    check(same(a, b.marks()[0]) < 1, "la marca está donde Alice se ve a sí misma en su mapa (Megatón, un mundo aparte)");
    check(b.marks(false).size() == 1, "en el mapa local, la puerta que lleva a ella");
    {
        float me[3];
        b.w->playerSpace(me);
        const float d = std::hypot(b.marks(false)[0].pos[0] - me[0], b.marks(false)[0].pos[1] - me[1]);
        check(d < 3000, "a " + std::to_string(int(d / 70)) + " m, dentro de la tienda");
    }
    CharacterMenus& m = b.cs.menus();
    std::unique_ptr<PipboyView> view;
    GameData gd;
    if (!out.empty() && openGameData(esm, dir, gd, &err)) {
        view = std::make_unique<PipboyView>(gd);
        if (!view->load(&err)) std::printf("  %s\n", err.c_str()), view.reset();
    }
    auto shot = [&](const char* name) {
        if (!view) return;
        std::vector<uint8_t> px, rgb;
        view->render(m.pipState(), px);
        for (size_t i = 0; i < px.size(); ++i)
            if (i % 4 != 3) rgb.push_back(px[i]);
        writePng(out + "/" + name + ".png", PipboyView::kW, PipboyView::kH, rgb);
    };
    auto pip = [&](int sub, const std::string& row) {  // DATA, esa página y esa línea
        b.w->openPipBoy();
        for (int i = 0; i < 4 && m.pipState().tab != PipState::kData; ++i) m.input(MenuInput::NextTab);
        for (int i = 0; i < 6 && m.pipState().sub != sub; ++i) m.input(MenuInput::Right);
        for (int i = 0; i < 90; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == row) return true;
            m.input(MenuInput::Down);
        }
        return false;
    };
    b.cs.equipItem(P, F("PipBoy"), true, true);
    check(pip(PipState::kWorldMap, help_text::mark("Alice")), "sale en la lista del mapa: " + help_text::mark("Alice"));
    {
        const PipState s = m.pipState();
        check(std::count_if(s.dots.begin(), s.dots.end(), [](const PipDot& d) { return d.kind == PipDot::kFriend; }) == 1 && s.highlight == help_text::mark("Alice"), "y dibujada, con su nombre");
        shot("mapa");
    }
    b.repaints = 0;
    run(3);
    check(b.repaints >= 2 && b.repaints <= 4 && m.open(), "con el mapa abierto se repinta cada segundo");
    b.cs.closeMenu();
    check(pip(PipState::kLocalMap, help_text::mark("Alice")), "y en la del local");
    shot("local");
    b.cs.closeMenu();
    // Con otra emisora puesta de antes
    uint32_t gnr = 0;
    std::string gnrName;
    {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records())
            if (!gnr && r.type == fourcc("REFR") && (r.flags & 0x400) && esm.subRecords(r, subs, scratch))
                for (const SubRecord& x : subs)
                    if (x.type == fourcc("XRDO") && (gnrName = b.w->refName(r.formId)) == "Galaxy News Radio") gnr = r.formId;
    }
    b.w->tune(gnr);
    run(0.5);
    check(gnr && b.w->station() == gnr, "antes tenía puesta " + gnrName);
    check(pip(PipState::kRadio, "Alice Emergency Frequency"), "sale en la página de la radio");
    b.lines.clear();
    m.input(MenuInput::Accept);
    run(3);
    shot("radio");
    b.cs.closeMenu();
    check(b.w->station() == st[0].ref && b.lines.size() == 1 && b.lastSound == F("UIRadioBeacon01"), "al sintonizarla suena la baliza en morse del juego");
    run(1.5);
    check(b.lines.size() == 2, "y se repite");
    check(!b.lines.empty() && b.lines[0].caption && b.lines[0].text == help_text::sos("Alice") && b.lines[0].speakerName == "Alice Emergency Frequency",
          "con el nombre en los subtítulos: " + (b.lines.empty() ? "" : b.lines[0].speakerName + ": " + b.lines[0].text));
    {
        const std::vector<uint8_t> save = b.w->saveGame();
        check(!contains(save, "Alice"), "guardar oyéndola no apunta su nombre");
        Player d(esm, db, "Dan");
        check(d.w->loadGame(save, &err) && d.w->station() == gnr && d.marks().empty() && d.w->stations().size() == before.size(), "y al cargarla no hay marca ni emisora: la de antes");
        check(sameSave() && b.w->station() == gnr, "es la misma partida byte a byte que sin la señal");
        run(0.1);  // sameSave las quita: vuelven con el siguiente update
    }

    std::puts("Moverse");
    {
        const WorldServices::FriendMark was = b.marks()[0];
        float at[3];
        a.w->playerSpace(at);
        at[0] += 900, at[1] -= 400;
        a.w->setPlayerPos(at, 0);
        run(1.2);
        const WorldServices::FriendMark is = b.marks()[0];
        check(std::hypot(is.pos[0] - was.pos[0], is.pos[1] - was.pos[1]) > 100 && same(a, is) < 1, "la marca la sigue en 1 s");
        b.told.clear();
        a.go(wasteland);
        run(1.2);
        check(b.marks().size() == 1 && same(a, b.marks()[0]) < 1 && b.told.empty(), "sale al Yermo: la marca va con ella, sin avisos");
        a.go(supply);
        {
            GameWorld::Friend f;
            f.id = 1, f.space = a.w->playerSpace(f.pos);
            float at2[3];
            Player d(esm, db, "Dan");  // sin nada calculado aún
            d.start();
            const double t = seconds();
            d.w->friendAt(f, true, at2);
            const double t2 = seconds();
            for (int i = 0; i < 100; ++i) d.w->friendAt(f, true, at2);
            std::printf("     buscar su puerta: %.0f ms la primera vez, %.2f ms las demás\n", (t2 - t) * 1000, (seconds() - t2) * 10);
        }
        run(1.2);
        const bool near = b.marks().size() == 1;
        // La puerta de la tienda da a Megatón: cerca de su marcador del mapa
        float best = 1e9f;
        if (near)
            for (const auto& mk : b.w->mapMarkers(true))
                if (mk.name == "Megaton") best = std::min(best, std::hypot(mk.pos[0] - b.marks()[0].pos[0], mk.pos[1] - b.marks()[0].pos[1]));
        check(near && best < 8000, "entra en una tienda de Megatón: la marca, en la puerta de la calle (a " + std::to_string(int(best / 70)) + " m del marcador de Megatón)");
        check(b.marks(false).size() == 1, "y si están en la misma celda, en el local sale donde está");
        b.told.clear();
        const uint32_t far = F("DLC4Pointlookout");
        check(a.go(far), "Alice se va a Point Lookout");
        run(1.2);
        check(b.marks().empty() && b.told.size() == 1 && b.told[0] == help_text::moved("Alice", false), "que tiene otro mapa: " + (b.told.empty() ? "" : b.told[0]));
        check(b.w->stations().size() == before.size() + 1, "la emisora sigue");
        b.told.clear();
        b.help.detect();
        run(1);
        check(b.said(help_text::away("Alice")), "si se busca ahí: " + (b.told.empty() ? "" : b.told.back()));
        b.go(far);
        run(4);
        check(b.marks().size() == 1 && same(a, b.marks()[0]) < 1, "si Bob también va, sale en ese mapa");
        b.go(supply), a.go(F("Vault101d") ? F("Vault101d") : supply);
        run(1.2);
        std::printf("     en el Refugio 101: %zu marca\n", b.marks().size());
        b.told.clear();
        a.go(F("TranquilityLane"));
        run(1.2);
        check(b.marks().empty(), "Tranquility Lane no está en el mapa de nadie: no se marca");
        a.go(megaton);
        run(1.2);
        check(b.marks().size() == 1 && b.said(help_text::moved("Alice", true)), "vuelve a Megatón: " + (b.told.empty() ? "" : b.told.back()));
    }

    std::puts("Quitarla y perderla");
    b.w->tune(b.w->stations()[0].ref);  // oyéndola
    run(0.3);
    const bool hearing = b.w->station() != gnr;
    b.told.clear(), b.sounds.clear();
    b.stops = 0;
    a.told.clear();
    check(a.pause(help_text::kRemove) && a.said(help_text::kTakenBack) && !a.help.busy(), "REMOVE HELP BEACON la quita");
    run(0.3);
    check(b.marks().empty() && b.marks(false).empty() && b.w->stations().size() == before.size() && b.said(help_text::removed("Alice")) && b.heard("UIRadioSignalLost"),
          "marca y emisora desaparecen: " + (b.told.empty() ? "" : b.told.back()));
    check(hearing && b.stops > 0 && b.w->station() == gnr && !b.help.busy(), "se calla, vuelve la emisora de antes y se deja la red");
    a.help.toggle();
    b.help.detect();
    run(1);
    check(b.marks().size() == 1, "otra vez puesta y encontrada");
    b.told.clear();
    aOn = false;
    run(6);
    check(b.marks().size() == 1 && b.told.empty(), "un corte de 6 s no la quita");
    aOn = true;
    run(2);
    aOn = false;
    run(9);
    const bool still = b.marks().size() == 1;
    run(2);
    check(still && b.marks().empty() && b.w->stations().size() == before.size() && b.said(help_text::lost("Alice")), "a los 10 s sin oírla se da por perdida: " + (b.told.empty() ? "" : b.told.back()));
    aOn = true;
    run(3);
    check(b.marks().empty() && !b.help.busy(), "y no vuelve sola: hay que buscarla");

    std::puts("Dos balizas, y las dos a la vez en unas gafas");
    c.go(wasteland);
    c.help.toggle();  // Carol avisa a la dirección de Bob
    b.told.clear();
    b.help.detect();
    run(2);
    check(b.marks().size() == 2 && b.said(help_text::found("Alice")) && b.said(help_text::found("Carol")) && b.w->stations().size() == before.size() + 2, "salen las dos, cada una con su nombre");
    b.help.toggle();
    a.told.clear();
    a.help.detect();
    run(2);
    check(a.marks().size() == 1 && a.marks()[0].name == "Bob" && b.help.net().raised() && b.marks().size() == 2, "se puede tener la propia puesta y seguir otras");
    // Se carga otra partida: mientras no hay ninguna la señal aguanta, y pasa a la nueva
    b.told.clear();
    for (int i = 0; i < 20; ++i) a.help.update(now, a.w.get()), b.help.update(now, nullptr), c.help.update(now, c.w.get()), now += 0.05, nap(1);
    b.fresh(db);
    b.start();
    run(0.2);
    check(b.marks().size() == 2 && b.told.empty(), "al cargar otra partida, siguen");
    c.help.close();
    run(0.3);
    check(b.marks().size() == 1 && b.said(help_text::removed("Carol")), "cerrar la app se despide: queda la otra");
    b.help.close(), a.help.close();

    std::puts("Lo que no casa");
    a.help.setup(config(pa, pb, 78)), a.help.toggle();
    b.told.clear();
    b.help.detect();
    run(4.5);
    check(b.marks().empty() && b.said(help_text::kData), "con otros DLC no se marca nada: " + (b.told.empty() ? "" : b.told.back()));
    a.help.close();
    {
        b.told.clear();
        b.help.detect();
        run(0.2);
        f3net::Udp u;
        u.open(0, nullptr);
        std::vector<uint8_t> old = f3net::packBye(9);
        old[3] = f3net::kProtocol + 1;
        f3net::Address to;
        f3net::Address::parse("127.0.0.1:" + std::to_string(pb), to);
        u.send(to, old);
        run(4.5);
        check(b.said(help_text::kVersion), "con otra versión lo dice");
    }
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int sender(const std::string& ip, double howLong, const std::string& dir, const std::string& name, int n, char** places) {
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, dir, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    std::vector<f3net::Beacon> spots;
    for (int i = 0; i < n; ++i) {
        std::string s = places[i];
        f3net::Beacon b;
        b.name = name;
        const size_t comma = s.find(',');
        if (comma != std::string::npos) {
            std::sscanf(s.c_str() + comma, ",%f,%f", &b.pos[0], &b.pos[1]);
            s.resize(comma);
        }
        const Record* r = esm.byEditorId(s);
        if (!r || (r->type != fourcc("CELL") && r->type != fourcc("WRLD"))) { std::printf("%s: no hay una celda ni un mundo con ese nombre\n", s.c_str()); return 1; }
        b.place = r->formId;
        spots.push_back(b);
    }
    Beacons net;
    net.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    Beacons::Config c;
    c.address = ip == "-" ? "" : ip, c.broadcast = ip == "-";
    net.setup(c);
    if (!net.raise(spots[0])) { std::puts("no hay red"); return 1; }
    std::printf("%s pide ayuda. En las gafas: pausa > %s\n", name.c_str(), help_text::kDetect);
    std::fflush(stdout);
    size_t was = size_t(-1);
    const double from = seconds();
    for (double now = from; now < from + howLong; now = seconds(), nap(10)) {
        const size_t i = size_t((now - from) / 40) % spots.size();
        if (i != was) was = i, std::printf("está en %s\n", places[i]), std::fflush(stdout);
        f3net::Beacon b = spots[i];
        b.pos[0] += float(std::fmod(now - from, 40.0)) * 200;  // andando hacia el este
        net.move(b);
        net.update(now);
    }
    net.close();
    std::puts("baliza quitada");
    return 0;
}

int seeker(const std::string& ip, double howLong, const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    Player me(esm, db, "f3info");
    if (!me.start()) return 1;
    me.baptize();
    Beacons::Config c;
    c.address = ip == "-" ? "" : ip, c.broadcast = ip == "-";
    me.help.setup(c);
    me.help.tell = [](const std::string& s) { std::printf("%s\n", s.c_str()), std::fflush(stdout); };
    me.help.log = me.help.tell;
    const double from = seconds();
    double note = 0;
    for (double now = from; now < from + howLong; now = seconds(), nap(10)) {
        me.help.update(now, me.w.get());
        if (!me.help.busy()) me.help.detect();  // sigue buscando
        if (now - note < 5) continue;
        note = now;
        for (const Beacons::Found& f : me.help.net().found()) {
            const Record* r = esm.byFormId(f.beacon.place);
            std::printf("  %s, en %s (%.0f, %.0f, %.0f)", f.beacon.name.c_str(), r ? esm.editorId(*r).c_str() : "?", f.beacon.pos[0], f.beacon.pos[1], f.beacon.pos[2]);
            bool any = false;
            for (const auto& m : me.marks())
                if (m.name == f.beacon.name) any = true, std::printf("; en el mapa, %.0f, %.0f", m.pos[0], m.pos[1]);
            std::puts(any ? "" : "; fuera del mapa");
        }
        std::fflush(stdout);
    }
    return 0;
}

}  // namespace

int balizaCommand(int argc, char** argv) {
    const std::string mode = argc > 3 ? argv[3] : "";
    if (mode == "prueba" && argc > 4) return test(argv[4], argc > 5 ? argv[5] : "");
    if (mode == "lanzar" && argc > 8) return sender(argv[4], std::atof(argv[5]), argv[6], argv[7], argc - 8, argv + 8);
    if (mode == "buscar" && argc > 6) return seeker(argv[4], std::atof(argv[5]), argv[6]);
    return 2;
}
