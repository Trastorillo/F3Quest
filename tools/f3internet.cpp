// La baliza y la visita por internet (net/relay.h), sin gafas:
//   red internet prueba <Data>                  con un servidor de mentira: el código, viajar, objetos, y todo lo que puede ir mal
//   red internet directo <Data>                 y de unas gafas a otras, sin pasar por el servidor, con routers de mentira
//   red internet publicas <Data>                balizas públicas: la lista, permiso para coger cosas, echar y bloquear
//   red internet acudir <Data>                  elegir una baliza lleva hasta ella; los avisos, y dónde está cada uno
//   red internet portdev <Data> [ws://... clave]  Live Report, la insignia y la visita de solo mirar (con el servidor de mentira, o con
//                                               servidor/local.mjs con su DEV_KEY y F3_FAST=15)
//   red internet servidor <Data> <ws://...> [directo]  lo principal con uno de verdad (node servidor/local.mjs, o el de Cloudflare)
//   red internet pausa <Data> <salida>          la pausa, sola y con un amigo, dibujada como en las gafas (<salida>_*.png)
//   red internet lista <Data> <wss://...>       las balizas públicas que hay ahora mismo para esos datos (solo mirar)
//   red internet grabar <Data> <wss://...> <nombre> <salida> <segundos>  entra en la baliza pública de esa persona con otro
//                                               personaje, que la sigue, y apunta cómo se mueve (f3info cine lo pinta). <salida>.fin: irse ya
//   red internet coste <Data>                   lo que le cuesta al anfitrión tener a alguien de visita
#include "coop_friends.h"
#include <filesystem>
#include <fstream>
#include <future>
#include <thread>

#include "fake_nat.h"
#include "relay_pc.h"
#include "world/cell.h"
#include "preview.h"
#include "hit_boxes.h"
#include "world/compass.h"
#include "world/friend_body.h"
#include "world/front_paint.h"
#include "world/pause_view.h"

namespace {

bool openGame(const std::string& dir, EsmFile& esm, QuestDb& db) {
    std::string err;
    if (loadGame(esm, dir, &err) && db.load(esm, &err)) return true;
    std::printf("%s\n", err.c_str());
    return false;
}

// Sin nada en común en la red local: solo internet
void online(Friend& p, std::unique_ptr<f3net::Pipe> pipe, const std::string& server, std::unique_ptr<f3net::Datagrams> net = nullptr, std::unique_ptr<f3net::Pipe> list = nullptr, std::unique_ptr<f3net::Pipe> desk = nullptr, std::unique_ptr<f3net::Pipe> second = nullptr) {
    Beacons::Config k;
    k.port = 0, k.broadcast = false, k.data = 77;
    p.help.setup(k, "0.9");
    p.help.online(std::move(pipe), server, std::move(net), std::move(list), f3net::kStunHost, std::move(desk), {std::move(second), nullptr});
    p.help.attach(p.cs);
}
std::string pauseValue(Friend& p, const char* line) {
    p.cs.openPauseMenu();
    std::string v = "(no está)";
    for (const MenuLine& l : p.cs.menus().screen().lines)
        if (l.text == line) v = l.value;
    p.cs.closeMenu();
    return v;
}
void type(Friend& p, const std::string& code) {
    p.help.askCode = [code](std::function<void(const std::string&)> done) { done(code); };
    p.pause(help_text::kEnter);
}

int test(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    FakeRooms rooms;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    if (!t.start()) return 1;
    CHECK(pauseValue(a, help_text::kEnter) == "(no está)", "sin servidor, en la pausa no sale nada de internet");
    FakeRooms::Client* line[3];
    Friend* all[3] = {&a, &b, &c};
    for (int i = 0; i < 3; ++i) {
        auto p = std::make_unique<FakeRooms::Client>(rooms);
        line[i] = p.get();
        online(*all[i], std::move(p), "wss://prueba");
    }
    t.before = [&](double now) { rooms.now = now; };
    if (std::getenv("F3_TRAZA")) for (Friend* p : all) p->help.log = [p, &t](const std::string& s) { std::printf("  [%.2f %s] %s\n", t.now, p->name.c_str(), s.c_str()); };
    const uint32_t megaton = t.form("MegatonWorld"), caps = t.form("Caps001"), cola = t.form("NukaCola");
    a.go(megaton);
    a.cs.addItem(P, caps, 55, true), b.cs.addItem(P, caps, 777, true);
    t.run(0.5);

    std::puts("El código");
    a.pause(help_text::kSend);
    CHECK(a.said(help_text::kSent) && pauseValue(a, help_text::kRemove) == help_text::kConnecting, "la baliza sale ya, y en la pausa pone CONNECTING");
    CHECK(t.until(3, [&] { return a.help.relay().in(); }), "entra en la sala");
    const std::string code = a.help.relay().code();
    CHECK(f3net::cleanCode(code) == code && a.last() == help_text::code(code) && pauseValue(a, help_text::kRemove) == code, a.last());
    CHECK(pauseValue(b, help_text::kEnter) == "" && pauseValue(b, help_text::kSend) == "", "Bob tiene ENTER FRIEND CODE");
    b.pause(help_text::kDetect);
    t.run(5);
    CHECK(b.said(help_text::kNone), "sin código, no la encuentra");
    type(b, "KATZE");
    CHECK(b.last() == help_text::nobody("KATZE") && !b.help.relay().active(), "un código imposible: " + b.last());
    type(b, code == "BCDFG" ? "BCDFH" : "BCDFG");
    CHECK(t.until(3, [&] { return !b.help.relay().active(); }) && b.last().find("No help beacon") == 0, "uno que no es de nadie: " + b.last());
    const size_t alone = rooms.messages;
    t.run(20);
    CHECK(rooms.messages == alone, "sola en su sala, Alice no gasta mensajes");
    std::string small = code;
    for (char& x : small) x = char(std::tolower(x));
    type(b, small);
    CHECK(b.last() == help_text::kCalling && t.until(5, [&] { return b.all().size() == 1; }), "Bob lo escribe y encuentra la baliza: " + b.last());
    CHECK(b.last() == help_text::found("Alice") && b.marks().size() == 1, "sale en su mapa y en la radio");
    type(c, code);
    CHECK(t.until(3, [&] { return !c.help.relay().active(); }) && c.last() == help_text::codeFull(), "Carol, con el mismo: " + c.last());

    std::puts("La visita");
    double t0 = t.now;
    CHECK(t.travel() && t.until(15, [&] { return t.away(); }), "viaja desde el mapa");
    std::printf("     en %.1f s, con %.0f ms de ida\n", t.now - t0, (rooms.delay + rooms.jitter / 2) * 1000);
    CHECK(t.until(3, [&] { return b.sees(a) && a.sees(b); }) && a.said(help_text::here("Bob")), "se ven");
    const size_t from = rooms.messages, bytes = rooms.bytes;
    t.run(20);
    const double perSecond = double(rooms.messages - from) / 20, kb = double(rooms.bytes - bytes) / 20 / 1000;
    std::printf("     %.0f mensajes y %.1f kB por segundo entre los dos; el mayor, %zu bytes\n", perSecond, kb, rooms.biggest);
    CHECK(perSecond < 45 && rooms.biggest <= f3net::Relay::kBiggest, "los mensajes van juntos");
    a.cs.addItem(P, cola, 3, true);
    a.cs.dropItem(cola, 2);
    uint32_t lying = 0;
    CHECK(t.until(3, [&] {
        for (uint32_t id : b.w->visitUsables())
            if (b.w->refBase(id) == cola) lying = id;
        return lying != 0;
    }), "Alice deja dos colas en el suelo y Bob las ve");
    const int had = b.cs.itemCount(P, cola);
    b.w->activate(lying);
    CHECK(t.until(3, [&] { return b.cs.itemCount(P, cola) > had; }), "las coge");
    const int got = b.cs.itemCount(P, cola);

    std::puts("Cortes");
    line[1]->cable = false;
    t.run(4);
    CHECK(t.away() && !b.help.relay().in(), "4 s sin internet no lo echan");
    line[1]->cable = true;
    auto well = [&] {  // hablándose ahora mismo: a quien se deja de oír se le sigue viendo un rato
        return a.help.relay().in() && b.help.relay().in() && a.help.visit().link().silence(t.now) < 0.5 && b.help.visit().link().silence(t.now) < 0.5 && b.sees(a) && a.sees(b);
    };
    CHECK(t.until(3, well), "vuelve solo a la misma sala");
    line[0]->cable = false;
    t.run(4);
    line[0]->cable = true;
    CHECK(t.until(3, well) && a.help.relay().code() == code, "si es Alice, también, con su mismo código");
    rooms.delay = 0.25, rooms.jitter = 0.2;
    t.run(10);
    CHECK(t.away() && t.until(2, well), "con una conexión muy lenta (medio segundo de ida y vuelta) aguanta");
    rooms.delay = 0.05, rooms.jitter = 0.03;
    t.run(1);
    b.told.clear();
    CHECK(b.pause(help_text::kBack) && t.until(3, [&] { return !t.away(); }) && b.cs.itemCount(P, cola) == got && b.hero.empty(), "vuelve a casa con las colas: " + b.last());
    t.run(1);
    CHECK(a.said(help_text::left("Bob")) && !a.help.relay().active(), "Alice se entera y la sala se cierra");
    CHECK(t.until(12, [&] { return !b.help.busy(); }), "y Bob deja de usar la red");

    std::puts("Lo que puede ir mal");
    a.told.clear();
    rooms.up = false;
    a.pause(help_text::kSend);
    CHECK(t.until(3, [&] { return a.said(help_text::kNoServer); }) && a.help.net().raised(), a.last());
    type(b, "BCDFG");
    CHECK(t.until(3, [&] { return !b.help.relay().active(); }) && b.last() == help_text::kNoInternet, "Bob: " + b.last());
    rooms.up = true;
    CHECK(t.until(35, [&] { return a.help.relay().in(); }) && a.last() == help_text::code(a.help.relay().code()) && a.help.relay().code() != code, "vuelve el servidor y sale un código nuevo, sin hacer nada");
    type(b, a.help.relay().code());
    CHECK(t.until(5, [&] { return b.all().size() == 1; }), "Bob lo usa");
    b.told.clear();
    a.pause(help_text::kRemove);
    CHECK(t.until(3, [&] { return b.all().empty(); }) && b.last() == help_text::removed("Alice") && !a.help.relay().active(), b.last());
    CHECK(t.until(12, [&] { return !b.help.busy(); }), "y Bob sale de la sala");
    a.pause(help_text::kSend);
    t.until(3, [&] { return a.help.relay().in(); });
    b.pause(help_text::kSend);
    CHECK(t.until(3, [&] { return b.help.relay().in(); }) && b.help.relay().code() != a.help.relay().code(), "los dos con baliza, cada uno con su código");
    b.told.clear();
    type(b, a.help.relay().code());
    CHECK(b.said(help_text::kTakenBack) && !b.help.net().raised() && t.until(5, [&] { return b.all().size() == 1; }), "al escribir el de Alice, Bob quita la suya");
    CHECK(t.travel() && t.until(15, [&] { return t.away(); }), "viaja");
    t.run(1);
    b.told.clear();
    line[0]->cable = false;
    CHECK(t.until(13, [&] { return !t.away(); }) && b.said(help_text::cut("Alice")), "Alice se queda sin internet: " + b.last());
    line[0]->cable = true;
    t.run(3);
    b.told.clear();
    CHECK(t.until(8, [&] { return a.help.relay().in(); }), "su baliza vuelve sola");
    type(b, a.help.relay().code());
    CHECK(t.until(5, [&] { return b.all().size() == 1; }) && t.travel() && t.until(15, [&] { return t.away(); }), "y se puede volver a entrar");
    t.run(1);
    {
        // Basura en la sala: el servidor pasa cualquier cosa
        std::vector<uint8_t> junk;
        uint32_t d = 7;
        for (int i = 0; i < 3000; ++i) {
            junk.resize(d % 400);
            for (uint8_t& x : junk) d = d * 1103515245u + 12345u, x = uint8_t(d >> 16);
            if (junk.size() > 3 && i % 2) junk[0] = uint8_t(i / 2 % 2), junk[1] = uint8_t(junk.size() - 3), junk[2] = uint8_t((junk.size() - 3) >> 8);
            line[i % 2]->give({i % 7 == 0, junk});
            d = d * 1103515245u + 12345u;
        }
        t.run(3);
        CHECK(t.away() && well(), "3.000 mensajes de basura no la estropean");
    }
    for (Friend* p : all) p->help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int straight(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    using Nat = FakeInternet;
    FakeRooms rooms;
    FakeInternet net;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start()) return 1;
    t.before = [&](double now) { rooms.now = net.now = now; };
    a.go(t.form("MegatonWorld"));
    t.run(0.5);
    FakeRooms::Client *la = nullptr, *lb = nullptr;
    FakeInternet::Box *ba = nullptr, *bb = nullptr;
    auto homes = [&](Nat::Nat na, Nat::Nat nb) {
        if (t.away()) b.pause(help_text::kBack), t.until(4, [&] { return !t.away(); });
        t.run(0.5);
        a.help.close(), b.help.close();
        t.run(0.2);
        auto pa = std::make_unique<FakeRooms::Client>(rooms), pb = std::make_unique<FakeRooms::Client>(rooms);
        auto da = std::make_unique<FakeInternet::Box>(net, na, "192.168.1.20:5000", "80.1.1.1:1");
        auto db2 = std::make_unique<FakeInternet::Box>(net, nb, "192.168.1.20:5000", "90.2.2.2:1");  // la misma en las dos casas, que pasa
        la = pa.get(), lb = pb.get(), ba = da.get(), bb = db2.get();
        online(a, std::move(pa), "wss://prueba", std::move(da)), online(b, std::move(pb), "wss://prueba", std::move(db2));
        a.told.clear(), b.told.clear();
    };
    auto direct = [&] { return a.help.relay().isDirect() && b.help.relay().isDirect(); };
    auto visit = [&] {
        a.pause(help_text::kSend);
        if (!t.until(5, [&] { return a.help.relay().in(); })) return false;
        type(b, a.help.relay().code());
        return t.until(6, [&] { return b.all().size() == 1; }) && t.travel() && t.until(15, [&] { return t.away(); });
    };
    auto well = [&] { return a.help.visit().link().silence(t.now) < 0.5 && b.help.visit().link().silence(t.now) < 0.5 && b.sees(a) && a.sees(b); };
    struct Case { Nat::Nat a, b; bool ok; const char* what; };
    for (const Case& c : {Case{Nat::kNormal, Nat::kNormal, true, "dos routers corrientes"}, Case{Nat::kNormal, Nat::kFull, true, "uno corriente y uno abierto"},
                          Case{Nat::kFull, Nat::kSymmetric, true, "uno abierto y uno difícil"}, Case{Nat::kSymmetric, Nat::kFull, true, "al revés"},
                          Case{Nat::kNormal, Nat::kSymmetric, false, "uno corriente y uno difícil"}, Case{Nat::kSymmetric, Nat::kSymmetric, false, "dos difíciles"},
                          Case{Nat::kNormal, Nat::kClosed, false, "uno que no deja salir"}}) {
        homes(c.a, c.b);
        const bool in = visit();
        t.until(5, direct);
        const size_t before = rooms.messages;
        t.run(10);
        const size_t used = rooms.messages - before;
        CHECK(in && t.away() && well() && direct() == c.ok && (c.ok ? used == 0 : used > 100), std::string(c.what) + (c.ok ? ": directo" : ": por el servidor") + ", " + std::to_string(used) + " mensajes en 10 s");
    }
    CHECK(net.plain == 0, "por fuera no se lee nada: ni los nombres");

    std::puts("Cambios en mitad de la visita");
    homes(Nat::kNormal, Nat::kNormal);
    CHECK(visit() && t.until(5, direct), "directo");
    la->cable = lb->cable = false;
    t.run(15);
    CHECK(t.away() && well() && direct(), "si se cae el servidor, no se nota");
    la->cable = lb->cable = true;
    t.run(20);
    CHECK(a.help.relay().in() && b.help.relay().in() && direct() && well(), "vuelve, y siguen directos");
    ba->cable = false;
    t.run(3);
    CHECK(t.away() && !direct() && t.until(2, well), "si se corta lo directo, por el servidor");
    ba->cable = true;
    CHECK(t.until(6, direct) && well(), "y cuando se puede, directo otra vez");
    bb->newRouter("91.3.3.3:1");
    CHECK(t.until(12, [&] { return direct() && well(); }) && t.away(), "a Bob le cambia la dirección: se encuentran de nuevo");
    net.loss = 20;
    t.run(15);
    CHECK(t.away() && t.until(2, well), "perdiendo uno de cada cinco paquetes, aguanta");
    net.loss = 0;
    // Alguien que copia paquetes y los repite, o manda basura al puerto
    t.run(3);
    {
        const std::vector<FakeInternet::Fly> copied = net.fly;
        t.run(1);
        for (int k = 0; k < 20; ++k)
            for (FakeInternet::Fly f : copied) {
                f.at = t.now;
                net.fly.push_back(f);
                f.data[f.data.size() / 2] ^= 4;
                net.fly.push_back(f);
                f.data.resize(size_t(k) * 2);
                net.fly.push_back(f);
            }
        t.run(2);
        CHECK(!copied.empty() && t.away() && direct() && well(), "paquetes repetidos, cambiados y cortados: como si nada");
    }
    CHECK(b.pause(help_text::kBack) && t.until(4, [&] { return !t.away(); }) && b.said(help_text::kHome), b.last());
    CHECK(t.until(3, [&] { return a.said(help_text::left("Bob")); }) && t.until(12, [&] { return !b.help.busy(); }) && !ba->isOpen && !bb->isOpen, "se despiden y se cierran los puertos");
    CHECK(visit() && t.until(5, direct), "otra visita, con otro código");

    std::puts("Sin saber la dirección de fuera");
    net.stunUp = false;
    homes(Nat::kNormal, Nat::kNormal);
    CHECK(visit() && (t.run(6), well()) && !direct(), "sin STUN: por el servidor");
    net.stunUp = true;
    for (Friend* p : {&a, &b, &t.c}) p->help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int pauseShots(const std::string& dir, const std::string& to) {
    EsmFile esm;
    QuestDb db;
    GameData data;
    std::string err;
    auto bsa = std::make_unique<BsaArchive>();
    if (!openGame(dir, esm, db) || !bsa->open(dir + "/Fallout - Textures.bsa", &err)) return 1;
    data.addArchive(std::move(bsa));
    FakeRooms rooms;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    if (!t.start()) return 1;
    for (Friend* p : {&a, &b, &c}) online(*p, std::make_unique<FakeRooms::Client>(rooms), "wss://prueba", nullptr, std::make_unique<FakeRooms::Client>(rooms), nullptr, std::make_unique<FakeRooms::Client>(rooms));
    t.before = [&](double now) { rooms.now = now; };
    a.go(t.form("MegatonWorld"));
    a.cs.saves.toggleSeated = [] {}, a.cs.saves.settings = [] {};
    auto photo = std::make_shared<Image>();
    photo->width = 4, photo->height = 3;
    for (int i = 0; i < 12; ++i) for (const int v : {i * 20, i * 20, i * 20, 255}) photo->rgba.push_back(uint8_t(v));
    a.cs.saves.list = [] {
        std::vector<std::pair<std::string, std::string>> all;
        for (int i = 9; i > 0; --i) all.push_back({"g" + std::to_string(i), "Save " + std::to_string(i) + "  Alice, Springvale Elementary School"});
        return all;
    };
    a.cs.saves.load = [](const std::string&) {}, a.cs.saves.remove = [](const std::string&) { return true; };
    a.cs.saves.card = [&](const std::string&) {
        SaveCard c;
        c.player = "Alice", c.level = "LEVEL 7", c.when = "25/12/2026 18:40", c.played = "12:34:56", c.picture = photo;
        return c;
    };
    t.run(1);
    PauseView view(data);
    CHECK(view.ready(), "están las letras del juego");
    const float green[3] = {26, 255, 128};
    double worst = 0;
    auto shot = [&](Friend& p, const char* name) {
        const MenuScreen s = p.cs.menus().screen();
        std::vector<uint8_t> px, rgb;
        const double from = seconds();
        const int rows = view.render(s, green, px);
        worst = std::max(worst, seconds() - from);
        for (size_t i = 0; i < px.size(); i += 4) rgb.insert(rgb.end(), {px[i], px[i + 1], px[i + 2]});
        CHECK(writePng(to + "_" + name + ".png", PauseView::kW, PauseView::kH, rgb), std::string(name) + ": " + std::to_string(s.lines.size()) + " líneas, " + std::to_string(rows) + " a la vista");
        drawHits(rgb, PauseView::kW, PauseView::kH, view.hits());
        CHECK(writePng(to + "_zonas_" + name + ".png", PauseView::kW, PauseView::kH, rgb), "zonas");
        return s;
    };
    auto select = [&](Friend& p, const std::string& text) {
        p.cs.openPauseMenu();
        for (int i = 0; i < 40 && p.cs.menus().screen().lines[size_t(p.cs.menus().screen().selected)].text.find(text) != 0; ++i) p.cs.menus().input(MenuInput::Down);
        return p.cs.menus().screen().lines[size_t(p.cs.menus().screen().selected)].text.find(text) == 0;
    };
    CHECK(select(a, "SAVE GAME"), "SAVE GAME");
    MenuScreen s = shot(a, "sola");
    auto online = [&](const char* text) { return std::any_of(s.lines.begin(), s.lines.end(), [&](const MenuLine& l) { return l.text == text && l.icon == MenuLine::kOnline; }); };
    CHECK(online(help_text::kSend) && online(help_text::kSendPublic) && online(help_text::kEnter) && online(help_text::kPublicList) && !online(help_text::kDetect) && !online("SAVE GAME"),
          "la señal, solo en lo que va por internet");
    CHECK(select(a, help_text::kDetect), help_text::kDetect);
    s = shot(a, "local");
    CHECK(s.info.size() == 1 && s.info[0] == help_text::kDetectHow, "explica dónde busca");
    CHECK(select(a, "Save 8"), "una partida"); shot(a, "partida");
    CHECK(select(a, "Save 1"), "la última"); shot(a, "ultima");
    a.cs.closeMenu();

    std::puts("Con algo que cambia al jugador en cada fotograma");
    // Los mismos pasos que updateFront (android/pipboy.cpp): en qué fotograma se ve el menú, o -1. old: la regla de antes
    auto visible = [&](bool old) {
        CharacterMenus& m = a.cs.menus();
        FrontPaint paint;
        paint.open();
        std::future<void> drawing;
        std::vector<uint8_t> px;
        uint32_t revision = m.revision() - 1;
        int at = -1, painted = 0;
        for (int i = 0; i < 140; ++i) {
            a.cs.damageAV(P, av::RadiationRads, 0.0001);
            if (drawing.valid() && drawing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                drawing.get(), ++painted;
                const bool show = paint.done();
                if ((old ? at >= 0 || revision == m.revision() : show) && at < 0) at = i;
            }
            if (!drawing.valid() && (old ? revision != m.revision() : paint.stale(m.revision()))) {
                revision = m.revision(), paint.start(revision);
                drawing = std::async(std::launch::async, [&view, &px, &green, s = m.screen()] { view.render(s, green, px); });
            }
            nap(14);
        }
        if (drawing.valid()) drawing.get();
        std::printf("    %s: %d pintados, %s\n", old ? "antes" : "ahora", painted, at < 0 ? "no se ve nunca" : ("se ve en el fotograma " + std::to_string(at)).c_str());
        return at;
    };
    auto both = [&](const std::string& what) {
        CHECK(visible(true) < 0, what + ": con la regla de antes no salía");
        const int at = visible(false);
        CHECK(at >= 0 && at < 40, what + ": ahora sale");
    };
    a.cs.openPauseMenu();
    CHECK(a.cs.menus().kind() == CharacterMenus::kPause, "la pausa, abierta");
    both("la pausa");
    a.cs.closeMenu();
    {
        FrontPaint paint;
        paint.open(), paint.start(1), paint.open();
        CHECK(!paint.done() && !paint.shown() && paint.stale(1), "lo que se estaba pintando al abrir otro menú no se enseña");
        paint.start(1);
        CHECK(paint.done() && paint.shown() && !paint.stale(1) && paint.stale(2), "y lo siguiente sí");
    }
    const int level = a.cs.player().level();
    a.cs.rewardXP(1500);
    t.run(1);
    CHECK(a.cs.menus().kind() == CharacterMenus::kLevelUp, "subir de nivel, abierto");
    shot(a, "nivel");
    both("subir de nivel");
    // A ciegas, como quien no lo ve
    const int ups = a.cs.player().level() - level;
    for (int k = 0; k < ups; ++k) {
        CharacterMenus& m = a.cs.menus();
        for (int i = 0; i < 40; ++i) m.input(MenuInput::Right);
        for (int i = 0; i < 20; ++i) m.input(MenuInput::Down);
        m.input(MenuInput::Accept), m.input(MenuInput::Accept);
        t.run(1);
    }
    CHECK(ups > 0 && !a.cs.menus().open() && !a.w->hookMenuOpen(), "a ciegas también se cierra (" + std::to_string(ups) + " niveles)");
    a.pause(help_text::kSend);
    t.until(3, [&] { return a.help.relay().in(); });
    type(b, a.help.relay().code());
    t.until(5, [&] { return b.all().size() == 1; });
    CHECK(t.travel() && t.until(15, [&] { return t.away(); }) && t.until(4, [&] { return a.said(help_text::here("Bob")); }), "Bob viaja");
    b.help.askMeta = [](const std::string&, std::function<void(const std::string&)> done) { done("bob_quest3"); };
    b.pause(help_text::kShareMeta);
    t.until(3, [&] { return !a.help.friendMeta().empty(); });
    CHECK(select(a, help_text::kShareMeta), help_text::kShareMeta); shot(a, "juntos");
    a.cs.closeMenu();
    a.pause(help_text::kBack);
    t.until(8, [&] { return !b.help.busy() && !a.help.busy(); });
    // Y para dos, a la vista de todos: la lista con uno dentro, y los tres
    a.help.remember((std::filesystem::temp_directory_path() / "f3quest_pausa.txt").string());
    a.guests = 2, a.told.clear();
    a.pause(help_text::kSendPublic);
    t.until(3, [&] { return a.help.relay().in(); });
    auto come = [&](Friend& p) {
        type(p, a.help.relay().code());
        t.until(5, [&] { return p.all().size() == 1; });
        const auto m = p.all();
        if (m.empty() || !p.map(m[0].onMap ? help_text::mark(m[0].name) : help_text::elsewhere(m[0].name))) return false;
        p.cs.menus().input(MenuInput::Accept), p.cs.menus().input(MenuInput::Accept);
        return t.until(15, [&] { return p.help.visit().away() && a.said(help_text::here(p.name)); });
    };
    CHECK(come(b), "Bob viaja otra vez: " + b.last());
    t.run(2);
    c.pause(help_text::kPublicList);
    t.until(4, [&] { return c.help.publicList().state() == f3net::PublicList::State::kReady; });
    shot(c, "lista");
    c.cs.closeMenu();
    CHECK(select(a, help_text::kVoice), help_text::kVoice); shot(a, "sitio");
    a.cs.closeMenu();
    CHECK(come(c), "y Carol: " + c.last());
    a.pause(help_text::kVoice), a.cs.closeMenu();
    c.help.askMeta = [](const std::string&, std::function<void(const std::string&)> done) { done("carol_quest3"); };
    b.pause(help_text::kShareMeta), c.pause(help_text::kShareMeta), t.run(1);
    CHECK(select(a, help_text::kVoice), help_text::kVoice); shot(a, "tres");
    CHECK(select(a, help_text::block("Carol")), help_text::block("Carol")); shot(a, "tres_abajo");
    a.cs.closeMenu();
    std::printf("lo que más tarda: %.1f ms\n", worst * 1000);
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

// La página de las balizas públicas: abrirla, esperar y leerla; y elegir a alguien
using Lines = std::vector<std::string>;
Lines readPublic(Table& t, Friend& p) {
    p.pause(help_text::kPublicList);
    t.until(8, [&] { return p.help.publicList().state() != f3net::PublicList::State::kLooking; });
    Lines out;
    const MenuScreen s = p.cs.menus().screen();
    for (const MenuLine& l : s.lines) out.push_back(l.value.empty() ? l.text : l.text + ", " + l.value);
    if (!s.info.empty()) out.push_back(s.info[0]);
    return out;
}
std::string joined(const Lines& l) {
    std::string s;
    for (const std::string& x : l) s += (s.empty() ? "" : " | ") + x;
    return s;
}
bool answer(Table& t, Friend& p, const std::string& who) {
    readPublic(t, p);
    CharacterMenus& m = p.cs.menus();
    for (int i = 0; i < 40; ++i) {
        const MenuScreen s = m.screen();
        if (s.selected >= 0 && s.lines[size_t(s.selected)].text == who) return m.input(MenuInput::Accept), true;
        m.input(MenuInput::Down);
    }
    p.cs.closeMenu();
    return false;
}

// Elegir una baliza de la lista lleva hasta quien la ha puesto, y cada uno sabe dónde está el otro
int answering(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    FakeRooms rooms;
    FakeInternet net;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    if (!t.start()) return 1;
    t.napMs = 0;
    t.before = [&](double now) { rooms.now = net.now = now; };
    int k = 0;
    for (Friend* p : {&a, &b, &c}) {
        const std::string ip = std::to_string(80 + k++) + ".1.1.1:1";
        online(*p, std::make_unique<FakeRooms::Client>(rooms), "wss://prueba", std::make_unique<FakeInternet::Box>(net, FakeInternet::kNormal, "192.168.1.2:5000", ip), std::make_unique<FakeRooms::Client>(rooms));
    }
    const uint32_t megaton = t.form("MegatonWorld"), shop = t.form("MegatonCratersideSupply");
    a.go(megaton), b.go(t.form("Vault101a"));
    t.run(0.5);
    struct Seen { bool map = false, local = false, compass = false; float off = 1e9f, compassOff = 1e9f; int marks = 0; };
    // Cómo ve uno al otro en los dos mapas y en la brújula
    auto look = [&](Friend& me, Friend& other) {
        Seen s;
        for (const bool big : {true, false})
            for (const auto& m : me.w->friendMarks(big))
                if (m.here && m.name == other.name) {
                    (big ? s.map : s.local) = m.onMap;
                    if (!big) s.off = std::hypot(m.pos[0] - other.pose.eye[0], m.pos[1] - other.pose.eye[1]);
                }
        Compass comp;
        for (const CompassMark& m : comp.update(0.1f, *me.w, &me.cs, nullptr).marks)
            if (m.kind == CompassMark::kFriend) ++s.marks, s.compass = true, s.compassOff = std::hypot(m.pos[0] - other.pose.eye[0], m.pos[1] - other.pose.eye[1]);
        return s;
    };

    std::puts("De la lista a su partida");
    a.pause(help_text::kSendPublic);
    t.run(2);
    CHECK(!look(a, b).map && !look(a, b).compass, "sin nadie no hay ninguna marca");
    a.sounds.clear(), a.told.clear();
    CHECK(answer(t, b, "Alice") && b.last() == help_text::answering("Alice"), b.last());
    CHECK(t.until(5, [&] { return a.said(help_text::coming("")); }) && a.heard("UIRadioSignalFound"), "Alice se entera de que alguien responde, con sonido: " + a.last());
    CHECK(t.until(20, [&] { return t.away(); }), "Bob viaja sin tocar nada más: " + b.last());
    CHECK(t.until(4, [&] { return a.said(help_text::here("Bob")); }) && std::count(a.told.begin(), a.told.end(), help_text::coming("")) == 1, a.last());
    CHECK(b.said(help_text::arrived("Alice")), b.last());

    std::puts("Dónde está cada uno");
    t.run(1);
    Seen s = look(a, b), r = look(b, a);
    CHECK(s.map && s.local && s.compass && s.marks == 1 && s.off < 5 && s.compassOff < 5, "Alice ve a Bob en los dos mapas y en la brújula");
    CHECK(r.map && r.local && r.compass && r.marks == 1 && r.off < 5 && r.compassOff < 5, "y Bob a Alice");
    CHECK(b.all().size() == 1 && a.map("Bob"), "una sola marca, con su nombre");
    a.cs.closeMenu();
    CHECK(b.map("Alice"), "también en el mapa de Bob");
    b.cs.menus().input(MenuInput::Accept);
    CHECK(b.help.visit().away() && !b.help.visit().calling(), "elegirla no intenta viajar otra vez");
    b.cs.closeMenu();
    float at[3];
    b.w->playerSpace(at);
    at[0] += 2000, at[1] += 700;
    b.w->setPlayerPos(at, 0);
    t.run(1);
    s = look(a, b);
    CHECK(s.off < 5 && s.compassOff < 5 && std::hypot(b.pose.eye[0] - a.pose.eye[0], b.pose.eye[1] - a.pose.eye[1]) > 1000, "se aleja, y la marca va con él");
    // Alice entra en la tienda y Bob aún está fuera: la marca lleva a la puerta
    b.ready = false;
    a.go(shop);
    t.run(0.5);
    s = look(a, b), r = look(b, a);
    CHECK(s.map && s.compass && r.map && r.compass, "en sitios distintos, cada uno ve por dónde ir hasta el otro");
    CHECK(a.w->stations().size() == [&] { size_t n = 0; for (const auto& x : a.w->stations()) n += x.name != help_text::station("Bob"); return n; }(), "Bob no es una emisora de radio");
    b.ready = true;
    CHECK(t.until(20, [&] { return b.space() == shop && b.sees(a); }), "y Bob le sigue");

    std::puts("Se va");
    a.sounds.clear();
    b.pause(help_text::kBack);
    CHECK(t.until(5, [&] { return a.said(help_text::left("Bob")); }) && a.heard("UIRadioSignalLost"), a.last());
    t.run(2);
    CHECK(!look(a, b).map && !look(a, b).compass && !look(b, a).compass, "ya no hay marcas");

    std::puts("Con una versión de antes, o si no se puede ir");
    t.run(12);
    c.help.goAtOnce = false;
    a.pause(help_text::kSendPublic);
    t.run(2);
    a.told.clear();
    CHECK(answer(t, c, "Alice") && t.until(5, [&] { return a.said(help_text::coming("")) && c.said(help_text::found("Alice")); }), "quien no viaja solo también se anuncia: " + c.last());
    t.run(20);
    CHECK(!c.help.visit().away() && std::count(a.told.begin(), a.told.end(), help_text::coming("")) == 1, "un solo aviso aunque tarde");
    CHECK(c.map(help_text::mark("Alice")), "la tiene en su mapa");
    c.cs.menus().input(MenuInput::Accept), c.cs.menus().input(MenuInput::Accept);
    CHECK(t.until(15, [&] { return c.help.visit().away(); }) && t.until(4, [&] { return a.said(help_text::here("Carol")); }), "y viaja como antes");
    CHECK(look(a, c).compass && look(c, a).compass, "los dos se ven en la brújula");
    for (Friend* p : {&a, &b, &c}) p->help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int open(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    FakeRooms rooms;
    FakeInternet net;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    Friend* all[3] = {&a, &b, &c};
    if (!t.start()) return 1;
    t.napMs = 0;  // nada va por la red de verdad
    for (Friend* p : all) p->help.goAtOnce = false;  // paso a paso; el viaje directo, en "acudir"
    t.before = [&](double now) { rooms.now = net.now = now; };
    if (std::getenv("F3_TRAZA")) for (Friend* p : all) p->help.log = [p, &t](const std::string& s) { std::printf("  [%.2f %s] %s\n", t.now, p->name.c_str(), s.c_str()); };
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "f3quest_publicas";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const std::string file = (folder / "alice.txt").string();
    a.help.remember(file);
    const auto bobFile = (folder / "bob.txt").string();
    b.help.remember(bobFile);

    FakeRooms::Client* line[3];
    int k = 0;
    for (Friend* p : all) {
        auto x = std::make_unique<FakeRooms::Client>(rooms);
        line[k] = x.get();
        const std::string ip = std::to_string(80 + k) + ".1.1.1:1";
        online(*p, std::move(x), "wss://prueba", std::make_unique<FakeInternet::Box>(net, FakeInternet::kNormal, "192.168.1.2:5000", ip), std::make_unique<FakeRooms::Client>(rooms));
        ++k;
    }
    const uint32_t cola = t.form("NukaCola");
    a.go(t.form("MegatonWorld"));
    t.run(0.5);
    auto direct = [&](Friend& p) { return a.help.relay().isDirect() && p.help.relay().isDirect(); };

    std::puts("La lista");
    Lines l = readPublic(t, b);
    CHECK(l == Lines{help_text::kPublicNone}, joined(l));
    b.cs.menus().input(MenuInput::Back);
    CHECK(b.cs.menus().open() && b.cs.menus().screen().lines[size_t(b.cs.menus().screen().selected)].text == help_text::kPublicList, "B vuelve a la pausa, en la misma línea");
    b.cs.closeMenu();
    rooms.up = false;
    l = readPublic(t, b);
    CHECK(l == Lines{help_text::kPublicFailed}, joined(l));
    CHECK(b.cs.menus().screen().footer.find("Y: REFRESH") != std::string::npos, "la lista fallida ofrece reintentar");
    rooms.up = true;
    a.pause(help_text::kSendPublic);
    CHECK(a.last() == help_text::kPublicSent && t.until(3, [&] { return a.last() == help_text::kPublicOn; }) && pauseValue(a, help_text::kRemove) == help_text::kPublic, a.last());
    CHECK(!a.line(help_text::kSendPublic) && !a.line(help_text::kMayTake), "con la baliza puesta no se ofrece otra, ni nada de visitantes");
    c.pause(help_text::kSend);
    t.run(1);
    using ListState = f3net::PublicList::State;
    auto& menu = b.cs.menus();
    menu.input(MenuInput::Alt);
    CHECK(b.help.publicList().state() == ListState::kLooking, "Y repite la búsqueda sin salir del menú");
    menu.input(MenuInput::Accept);
    CHECK(menu.open() && !b.help.relay().joined(), "mientras busca no entra en una sala antigua");
    CHECK(t.until(3, [&] {
        if (b.help.publicList().state() == ListState::kLooking) menu.input(MenuInput::Alt);
        return b.help.publicList().state() == ListState::kReady;
    }), "pulsar Y mientras espera no reinicia la solicitud");
    CHECK(menu.screen().footer.size() <= 30 && menu.screen().footer.find("Y: REFRESH") != std::string::npos,
          "las tres acciones caben en el panel de las gafas");
    CHECK(menu.open() && !menu.screen().lines.empty() && menu.screen().lines.front().text == "Alice",
          "al volver el servidor, Alice aparece en la misma pantalla");
    b.cs.closeMenu();
    l = readPublic(t, b);
    CHECK(l == (Lines{"Alice, LEVEL 1", "Megaton. 1 of 2 players"}), "sale Alice, y Carol, que la ha puesto con código, no: " + joined(l));
    b.cs.closeMenu();
    l = readPublic(t, a);
    CHECK(l == Lines{help_text::kPublicNone}, "Alice no se ve a sí misma");
    a.cs.closeMenu();
    c.pause(help_text::kRemove);
    a.go(t.form("MegatonCratersideSupply"));
    t.run(12);
    l = readPublic(t, b);
    CHECK(l.size() == 2 && l[1] == "Craterside Supply. 1 of 2 players", "si se mueve, cambia: " + joined(l));
    b.cs.closeMenu();
    a.go(t.form("MegatonWorld"));
    a.w->huntWeekend = 5;
    t.run(14);
    l = readPublic(t, b);
    CHECK(a.w->hunt().on() && l.size() == 2 && l[1] == "BEHEMOTH HUNT. 1 of 2 players", "de cacería, la lista lo dice: " + joined(l));
    b.cs.closeMenu();
    a.w->huntWeekend = 0;
    t.run(14);
    const size_t cards = rooms.cards;
    t.stride = 0.3;
    t.run(60);
    t.stride = 0.05;
    CHECK(rooms.cards - cards <= 2 && rooms.messages == 0, "quieta un minuto, no gasta");

    std::puts("La visita");
    size_t sent = net.sent;
    CHECK(answer(t, b, "Alice") && b.last() == help_text::answering("Alice") && t.until(5, [&] { return b.all().size() == 1; }) && b.last() == help_text::found("Alice"), b.last());
    t.run(3);
    CHECK(net.sent == sent && !direct(b), "antes de viajar, ninguno sabe la dirección del otro");
    l = readPublic(t, c);
    CHECK(l == Lines{help_text::kPublicNone}, "con Bob dentro, Alice ya no sale");
    c.cs.closeMenu();
    CHECK(t.travel() && t.until(15, [&] { return t.away(); }) && t.until(4, [&] { return a.said(help_text::here("Bob")); }), "Bob viaja");
    CHECK(t.until(6, [&] { return direct(b); }), "y entonces van directos");
    // El chat de voz con un desconocido: por internet, y sin que se quede puesto para el siguiente
    {
        size_t got = 0;
        for (Friend* p : {&a, &b}) {
            p->help.microphone = [](bool want) { return want ? HelpSignal::Mic::kOn : HelpSignal::Mic::kOff; };
            p->help.hearMic = [k = 0](int16_t* o, size_t n, int& rate) mutable {
                rate = 16000;
                const size_t m = std::min<size_t>(n, 800);
                for (size_t i = 0; i < m; ++i) o[i] = int16_t(++k / 40 % 2 ? 3000 : -3000);
                return m;
            };
            p->pause(help_text::kVoice), p->cs.closeMenu();
        }
        CHECK(t.until(3, [&] { return a.help.voiceLinked() && b.help.voiceLinked() && a.help.talking(); }), "chat de voz con un desconocido, cuando los dos quieren");
        t.run(1);
        for (int i = 0; i < 50; ++i) { int16_t pcm[320]; b.help.friendVoice()->pull(pcm, 320); got += std::abs(pcm[100]) > 500; }
        CHECK(got > 5, "y se le oye: " + std::to_string(got));
        std::ifstream in(bobFile);
        CHECK(std::string(std::istreambuf_iterator<char>(in), {}).find("~voice") == std::string::npos, "con el siguiente vuelve a estar apagado");
        for (Friend* p : {&a, &b}) p->pause(help_text::kVoice), p->cs.closeMenu();
        t.run(0.5);
        CHECK(!a.help.micLive() && !b.help.micLive(), "apagado, los micrófonos se cierran");
    }
    CHECK(a.pause("ADD FRIEND Bob") && b.pause("ADD FRIEND Alice"), "se guardan mutuamente durante la visita");
    CHECK(a.line("REMOVE FRIEND Bob") && b.line("REMOVE FRIEND Alice"), "ambos pueden borrar al amigo");
    b.help.remember(bobFile);
    CHECK(b.line("REMOVE FRIEND Alice"), "se conserva al volver a leer el fichero");

    std::puts("El nombre de Meta");
    {
        std::string typed = "Alice_Q3", shown;
        int asked = 0;
        for (Friend* p : {&a, &b}) p->help.askMeta = [&](const std::string& now, std::function<void(const std::string&)> done) { ++asked, shown = now, done(typed); };
        t.run(2);
        CHECK(a.help.friendMeta().empty() && b.help.friendMeta().empty() && !b.line(help_text::onMeta("Alice")), "sin pedirlo no se enseña nada");
        CHECK(a.pause(help_text::kShareMeta) && asked == 1 && a.last() == help_text::metaSent("Bob", "alice_q3"), a.last());
        CHECK(t.until(3, [&] { return b.said(help_text::metaOf("Alice", "alice_q3")); }) && pauseValue(b, help_text::onMeta("Alice").c_str()) == "alice_q3", b.last());
        CHECK(a.help.friendMeta().empty() && pauseValue(a, help_text::kShareMeta) == "SENT" && pauseValue(b, help_text::kShareMeta) == "", "el de Bob sigue siendo suyo");
        typed = "bob sin permiso";
        CHECK(b.pause(help_text::kShareMeta) && b.last() == help_text::kMetaBad, "uno imposible: " + b.last());
        t.run(1);
        CHECK(a.help.friendMeta().empty(), "y no sale");
        typed = "alice.nueva";
        t.run(5);
        CHECK(a.pause(help_text::kShareMeta) && shown == "alice_q3" && t.until(3, [&] { return b.help.friendMeta() == "alice.nueva"; }), "se puede corregir");
        b.help.remember(bobFile);
        CHECK(b.cs.saves.contactMeta(0) == "alice.nueva", "queda en los amigos guardados al volver a leer el fichero: " + b.cs.saves.contactMeta(0));
        std::string out;
        CHECK(f3net::cleanMeta("@Uno-2.x_") == "uno-2.x_" && f3net::cleanMeta("a").empty() && f3net::cleanMeta(std::string(33, 'a')).empty() && f3net::cleanMeta("a\nb").empty() &&
              !f3net::unpackMeta({f3net::kMetaTag, 'a', '<', 'b'}, out) && !f3net::unpackMeta({f3net::kMetaTag}, out) && f3net::unpackMeta(f3net::packMeta("Eva"), out) && out == "eva",
              "de la red solo pasa un nombre que lo parezca");
    }
    a.cs.addItem(P, cola, 3, true);
    a.cs.dropItem(cola, 1), a.cs.dropItem(cola, 1);
    std::vector<uint32_t> lying;
    t.until(3, [&] {
        lying.clear();
        for (uint32_t id : b.w->visitUsables()) if (b.w->refBase(id) == cola) lying.push_back(id);
        return lying.size() > 1;
    });
    const int had = b.cs.itemCount(P, cola);
    a.told.clear();
    for (const uint32_t id : lying) b.w->activate(id), t.run(0.5);
    CHECK(lying.size() > 1 && b.cs.itemCount(P, cola) == had && b.said(help_text::kAskFirst), "sin permiso no coge nada: " + b.last());
    CHECK(std::count(a.told.begin(), a.told.end(), help_text::wants("Bob")) == 1, "Alice se entera, una vez: " + a.last());
    CHECK(pauseValue(a, help_text::kMayTake) == "NO" && a.pause(help_text::kMayTake) && a.last() == help_text::allowed("Bob", true) && pauseValue(a, help_text::kMayTake) == "YES", a.last());
    b.w->activate(lying[0]);
    CHECK(t.until(3, [&] { return b.cs.itemCount(P, cola) == had + 1; }), "con permiso, sí");
    a.pause(help_text::kMayTake);
    b.w->activate(lying[1]);
    t.run(1);
    CHECK(b.cs.itemCount(P, cola) == had + 1 && a.said(help_text::allowed("Bob", false)), "se lo quita, y ya no");
    b.cs.dropItem(cola, 1);
    CHECK(t.until(3, [&] { return b.cs.itemCount(P, cola) == had; }) && !b.line(help_text::kMayTake), "dejar cosas sí puede, y en su pausa no sale el permiso");
    a.pause(help_text::kMayTake);

    CHECK(a.pause(help_text::kBack) && t.until(5, [&] { return !t.away(); }), "termina la primera visita");
    t.run(12);
    a.pause(help_text::kSendPublic);
    t.run(3);
    l = readPublic(t, b);
    CHECK(!l.empty() && l[0] == "Alice, FRIEND  LEVEL 1", "nueva baliza de la misma amiga: " + joined(l));
    c.pause(help_text::kSendPublic);
    t.run(2);
    menu.input(MenuInput::Alt);
    CHECK(t.until(3, [&] { return b.help.publicList().state() == ListState::kReady; }), "refresca una lista con gente");
    const auto& beacons = b.help.publicList().all();
    CHECK(beacons.size() == 2 && beacons.front().code == a.help.relay().code() &&
          beacons.back().code == c.help.relay().code() && menu.screen().selected == 0,
          "primero la amiga y después Carol, con sus códigos correctos");
    menu.input(MenuInput::Down);
    c.pause(help_text::kRemove);
    t.run(2);
    menu.input(MenuInput::Alt);
    CHECK(t.until(3, [&] { return b.help.publicList().state() == ListState::kReady; }) &&
          beacons.size() == 1 && menu.screen().selected == 0 && beacons.front().name == "Alice",
          "al desaparecer la baliza seleccionada no queda un índice antiguo");
    b.cs.closeMenu();
    CHECK(answer(t, b, "Alice") && t.until(5, [&] { return b.all().size() == 1; }) &&
          t.until(3, [&] { return b.help.net().found()[0].beacon.door != 0; }) && t.travel() &&
          t.until(15, [&] { return t.away() && a.help.visit().guestHere(); }), "segunda visita");
    CHECK(pauseValue(a, help_text::kMayTake) == "NO", "la amistad no da permiso para coger cosas");
    std::puts("Echar y bloquear");
    b.told.clear();
    CHECK(a.pause(help_text::block("Bob")) && a.last() == help_text::blocked("Bob") && t.until(4, [&] { return !t.away(); }) && b.said(help_text::ended("Alice")), "Bob: " + b.last());
    t.run(12);
    CHECK(!a.help.net().raised() && !a.help.relay().active() && !b.help.busy(), "se cierra todo");
    a.pause(help_text::kSendPublic);
    t.run(2);
    b.told.clear();
    CHECK(answer(t, b, "Alice") && t.until(4, [&] { return !b.help.relay().active(); }) && b.last() == help_text::full("Alice"), "Bob no puede volver: " + b.last());
    CHECK(answer(t, c, "Alice") && t.until(5, [&] { return c.all().size() == 1; }), "Carol sí entra");
    t.stride = 0.3;
    t.run(170);
    t.stride = 0.05;
    CHECK(c.all().size() == 1 && t.until(30, [&] { return c.all().empty(); }) && a.help.relay().in() && c.last() == help_text::lost("Alice"), "si no viene en 3 minutos, deja el sitio: " + c.last());
    t.until(12, [&] { return !c.help.busy(); });
    CHECK(answer(t, c, "Alice") && t.until(5, [&] { return c.all().size() == 1; }) && t.until(1, [&] { return c.help.net().found()[0].beacon.door != 0; }), "y puede volver a entrar");

    CHECK(c.map(help_text::mark("Alice")), "la tiene en el mapa");
    c.cs.menus().input(MenuInput::Accept), c.cs.menus().input(MenuInput::Accept);
    CHECK(t.until(15, [&] { return c.help.visit().away(); }) && t.until(4, [&] { return a.help.isStranger(); }) && pauseValue(a, help_text::kMayTake) == "NO", "Carol viaja, y el permiso de Bob no le vale a ella");
    c.pause(help_text::kBack);
    CHECK(t.until(4, [&] { return a.said(help_text::left("Carol")); }) && !a.help.net().raised(), a.last());
    t.run(12);

    std::puts("Lo que se guarda");
    HelpSignal again;
    again.remember(file);
    CHECK(again.blocked().size() == 1 && again.blocked()[0].second == "Bob", "Bob sigue bloqueado al volver a abrir el juego");
    { std::ofstream(file, std::ios::binary) << "basura\n\n1234 x\n" << std::string(5000, 'z'); }
    again.remember(file);
    std::string first;
    { std::ifstream in(file); std::getline(in, first); }
    CHECK(again.blocked().empty() && first.size() == 32, "un fichero estropeado se rehace");
    b.pause(help_text::kSendPublic);
    t.run(2);
    a.told.clear();
    CHECK(answer(t, a, "Bob") && t.until(5, [&] { return !a.help.relay().active(); }) && a.last() == help_text::kPublicGone && a.all().empty(), "Alice tampoco va con quien ha bloqueado: " + a.last());
    l = readPublic(t, a);
    CHECK(l.size() == 3 && l[1] == std::string(help_text::kUnblock) + ", 1", joined(l));
    a.cs.menus().input(MenuInput::Alt);
    a.cs.menus().input(MenuInput::Accept);
    CHECK(a.help.blocked().size() == 1 && a.cs.menus().open(), "A durante el refresco no desbloquea jugadores");
    CHECK(t.until(3, [&] { return a.help.publicList().state() == ListState::kReady; }),
          "vuelve la lista con el bloqueo intacto");
    a.cs.menus().input(MenuInput::Down), a.cs.menus().input(MenuInput::Accept);
    CHECK(a.help.blocked().empty() && a.last() == help_text::kUnblocked && a.cs.menus().screen().lines.size() == 1, a.last());
    a.cs.closeMenu();
    CHECK(answer(t, a, "Bob") && t.until(5, [&] { return a.all().size() == 1; }), "y ya puede");
    b.pause(help_text::kRemove);
    t.run(12);

    std::puts("Con código, como antes");
    a.pause(help_text::kSend);
    t.until(3, [&] { return a.help.relay().in(); });
    CHECK(pauseValue(a, help_text::kRemove) == a.help.relay().code() && readPublic(t, c) == Lines{help_text::kPublicNone}, "no sale en la lista");
    c.cs.closeMenu();
    type(b, a.help.relay().code());
    CHECK(t.until(5, [&] { return b.all().size() == 1; }) && t.travel() && t.until(15, [&] { return t.away(); }) && t.until(4, [&] { return a.help.visit().guestHere(); }), "Bob viaja");
    CHECK(!a.line(help_text::kMayTake) && !a.help.visit().items().asksFirst(), "y a un amigo no se le pide permiso");
    for (Friend* p : all) p->help.close();
    std::filesystem::remove_all(folder);
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

// Bob es Port Dev; Alice le manda un Live Report; Carol, después
int portDev(const std::string& dir, const std::string& server, const std::string& key) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    FakeRooms rooms;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    if (!t.start()) return 1;
    rooms.devKey = key.empty() ? std::string(64, 'b') : key;
    FakeRooms::Client* room[3] = {};
    Friend* all[3] = {&a, &b, &c};
    auto pipe = [&](FakeRooms::Client** keep = nullptr) -> std::unique_ptr<f3net::Pipe> {
        if (!server.empty()) return makeWebPipe();
        auto p = std::make_unique<FakeRooms::Client>(rooms);
        if (keep) *keep = p.get();
        return p;
    };
    for (int i = 0; i < 3; ++i) online(*all[i], pipe(&room[i]), server.empty() ? "wss://prueba" : server, nullptr, pipe(), pipe());
    t.before = [&](double now) { rooms.now = now; };
    if (!server.empty()) t.napMs = 50;
    if (std::getenv("F3_TRAZA")) for (Friend* p : all) p->help.log = [p, &t](const std::string& s) { std::printf("  [%.2f %s] %s\n", t.now, p->name.c_str(), s.c_str()); };
    const uint32_t megaton = t.form("MegatonWorld"), caps = t.form("Caps001"), cola = t.form("NukaCola"), stimpak = t.form("Stimpak");
    a.go(megaton);
    a.cs.addItem(P, caps, 55, true), b.cs.addItem(P, caps, 777, true), b.cs.addItem(P, stimpak, 5, true);
    t.run(0.5);
    auto button = [](Friend& p) { p.line(help_text::kLive); };  // se pregunta al dibujar la pausa, no al abrirla

    std::puts("Sin Port Dev");
    button(a);
    t.run(2);
    CHECK(!a.line(help_text::kLive), "no sale el botón");
    a.help.about = [] { return std::string("2.3.0 prueba, Quality"); };
    std::string log;
    for (int i = 0; i < 400; ++i) log += "12:00:00.000 I línea " + std::to_string(i) + "\n";
    a.help.logTail = [&] { return log; };
    std::string markText, got, aboutThem;
    int marked = 0;
    b.help.marked = [&](int n, const std::string& s) { marked = n, markText = s; };
    b.help.playerLog = [&](const std::string&, const std::string& v, const std::string& s) { aboutThem = v, got = s; };
    b.cs.saves.dev.jetpack = nullptr;
    b.help.portDev(rooms.devKey);
    b.cs.saves.dev.toggleLaser = [] {}, b.cs.saves.dev.laser = [] { return false; }, b.cs.saves.dev.kind = [] { return std::string("GRAPHICS"); };
    b.cs.saves.dev.count = [] { return 0; }, b.cs.saves.dev.outside = [] { return false; };
    std::puts("Con la clave y el modo apagado");
    const auto page = [&](Friend& p) {  // las líneas de PORT DEV
        std::string all;
        p.cs.openPauseMenu();
        for (int i = 0; i < 40 && all.empty(); ++i) {
            const MenuScreen s = p.cs.menus().screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == "PORT DEV") p.cs.menus().input(MenuInput::Accept), all = "|";
            else p.cs.menus().input(MenuInput::Down);
        }
        for (const MenuLine& l : p.cs.menus().screen().lines) all += l.text + " " + l.value + "|";
        p.cs.closeMenu();
        return all;
    };
    t.run(3);
    CHECK(page(b) == "|DEV MODE OFF|", "la página solo deja encenderlo: " + page(b));
    CHECK(!b.help.devOn() && !b.help.desk().serving() && (!server.empty() || !rooms.devAt), "no se conecta como Port Dev");
    CHECK(!b.cs.saves.dev.serving && !b.cs.saves.dev.report, "ni atiende Live Reports");
    a.pause(help_text::kSend);
    CHECK(t.until(8, [&] { return a.help.relay().in(); }), "Alice pide ayuda");
    type(b, a.help.relay().code());
    CHECK(t.until(8, [&] { return b.all().size() == 1; }) && t.travel() && t.until(20, [&] { return t.away(); }) && t.until(3, [&] { return a.sees(b); }), "y Bob va");
    CHECK(a.help.visit().friendName() == "Bob" && !a.help.relay().friendDev(), "sin insignia: " + a.help.visit().friendName());
    if (server.empty()) CHECK(room[1]->key.size() == 32 && !room[1]->dev, "la sala no recibe la clave");
    b.help.goBack();
    CHECK(t.until(8, [&] { return !t.away(); }), "y vuelve");
    t.run(1);  // que a Alice le llegue que se ha ido
    if (a.help.relay().active()) a.pause(help_text::kRemove);
    CHECK(t.until(8, [&] { return !a.help.relay().active() && !b.help.relay().active(); }), "y se recoge todo");

    std::puts("Con el modo encendido");
    int changes = 0;
    b.help.devChanged = [&](bool) { ++changes; };
    b.cs.saves.dev.toggleOn();
    CHECK(b.help.devOn() && changes == 1 && page(b).find("|DEV MODE ON|LASER OFF|") != std::string::npos, "salen las demás: " + page(b));
    CHECK(t.until(5, [&] { return b.help.desk().serving(); }) && b.cs.saves.dev.serving() == "ON", "Bob, con la clave, atiende");
    CHECK(!b.line(help_text::kLive) && b.line("PORT DEV"), "él tiene PORT DEV, y no el botón");
    button(a);
    t.run(3);
    CHECK(!a.line(help_text::kLive), "Alice no vuelve a preguntar hasta los cinco minutos");
    t.stride = 1;
    t.run(300);
    t.stride = 0.05;
    button(a), button(c);
    t.run(3);
    CHECK(a.line(help_text::kLive) && c.line(help_text::kLive), "y entonces sale el botón");

    std::puts("El Live Report");
    a.picks = false;
    a.pause(help_text::kLive);
    t.run(0.3);
    CHECK(a.w->menuOpen() && !a.help.relay().active(), "pide permiso antes de enviar nada");
    a.w->pressButton(1);
    t.run(1);
    CHECK(!a.help.relay().active() && !b.help.desk().report(), "si dice que no, nada");
    a.picks = true;
    a.pause(help_text::kLive);
    CHECK(t.until(8, [&] { return b.help.desk().report() != nullptr; }) && t.until(3, [&] { return a.said(help_text::kLiveSent); }), "si dice que sí, le llega a Bob: " + b.last());
    CHECK(b.marks().size() == 1 && b.help.desk().report()->name == "Alice" && c.marks().empty(), "la baliza la ve él, y Carol no");
    CHECK(a.line(help_text::kLiveCancel) && !a.line(help_text::kRemove) && !a.line(help_text::kSend), "Alice puede retirarlo");
    c.pause(help_text::kDetect);
    t.run(5);
    CHECK(c.said(help_text::kNone), "ni buscando en la red local");
    c.pause(help_text::kLive);
    CHECK(t.until(8, [&] { return c.said(help_text::kLiveBusy); }), "Carol lo intenta, y está ocupado");
    CHECK(t.until(3, [&] { return !c.help.relay().active(); }) && !c.help.net().raised(), "y no se queda a medias");
    const std::string secret = a.help.relay().code();
    type(c, secret);
    CHECK(t.until(5, [&] { return !c.help.relay().active(); }) && c.last() == help_text::nobody(secret), "ni entra sabiendo el código: " + c.last());

    std::puts("La visita");
    const int caps0 = b.cs.itemCount(P, caps), stims = b.cs.itemCount(P, stimpak);
    b.help.goToReport();
    CHECK(t.until(20, [&] { return t.away(); }), "Bob va: " + b.last());
    CHECK(t.until(5, [&] { return b.sees(a) && a.sees(b); }) && a.help.visit().friendName() == "Bob [PORT DEV]", "se ven, y Alice sabe quién es: " + a.help.visit().friendName());
    CHECK(!b.help.devMode(false) && b.help.devOn() && b.said(help_text::kDevAway), "de visita no se puede apagar: " + b.last());
    CHECK(a.said(help_text::liveHere("Bob [PORT DEV]")) && a.help.debugVisit() && b.help.debugVisit(), a.last());
    CHECK(t.until(10, [&] { return got == log.substr(log.size() - got.size()) && got.size() > 1000; }) && aboutThem == "2.3.0 prueba, Quality", "llega su registro, " + std::to_string(got.size()) + " bytes, y con qué juega");
    a.cs.addItem(P, cola, 3, true);
    a.cs.dropItem(cola, 2);
    uint32_t lying = 0;
    CHECK(t.until(3, [&] {
        for (uint32_t id : b.w->visitUsables())
            if (b.w->refBase(id) == cola) lying = id;
        return lying != 0;
    }), "Alice deja unas colas y Bob las ve");
    const int had = b.cs.itemCount(P, cola);
    b.w->activate(lying);
    t.run(1.5);
    CHECK(b.cs.itemCount(P, cola) == had && b.said(help_text::kLookOnly) && a.w->isLoose(lying), "no puede cogerlas");
    b.cs.dropItem(caps, 100);
    t.run(1);
    CHECK(b.cs.itemCount(P, caps) == caps0, "ni soltar nada");
    b.help.askThere(7, lying);
    CHECK(t.until(3, [&] { return marked == 7; }) && markText.find("enabled 1") != std::string::npos, "cómo está allí lo que marca: " + markText);
    CHECK(!b.w->combatHooks().visitorArmed(), "no puede pelear");
    CHECK(t.until(3, [&] { return a.help.friendLook() != nullptr; }) && !a.help.friendLook()->outfit.empty() && !a.help.friendLook()->weapon && a.help.friendLook()->name == "Bob" && b.help.avatar() == "MISTER BURKE",
          "va vestido de Mister Burke: " + std::to_string(a.help.friendLook() ? a.help.friendLook()->outfit.size() : 0) + " prendas");
    CHECK(b.help.voiceOn() && !a.help.voiceOn() && !a.help.voiceLinked(), "su voz se enciende sola; la de Alice, no");
    a.help.toggleVoice();
    CHECK(t.until(3, [&] { return a.help.voiceLinked() && b.help.voiceLinked(); }), "si ella la enciende, se oyen");
    CHECK(a.line(help_text::block("Bob [PORT DEV]")) && !a.line(help_text::kMayTake) && a.line(help_text::kBack), "Alice puede echarlo o bloquearlo");
    b.cs.addItem(P, stimpak, 20, true);  // lo que le pase allí no vuelve
    a.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !t.away(); }) && a.said(help_text::kLiveOver), "Alice lo termina: " + a.last());
    CHECK(b.cs.itemCount(P, stimpak) == stims && b.cs.itemCount(P, caps) == caps0, "Bob vuelve con lo mismo que tenía");
    CHECK(t.until(12, [&] { return !b.help.relay().active() && !b.help.desk().report(); }) && !a.help.relay().active() && !a.help.net().raised(), "y no queda nada abierto");

    std::puts("Otro");
    t.stride = 1;
    if (!server.empty()) t.napMs = 220;  // más de un minuto de verdad: lo que hace esperar el servidor entre uno y otro, con F3_FAST=15
    t.run(301);
    t.stride = 0.05;
    if (!server.empty()) t.napMs = 50;
    button(c);
    t.run(3);
    c.pause(help_text::kLive);
    CHECK(t.until(8, [&] { return b.help.desk().report() != nullptr && c.said(help_text::kLiveSent); }), "Carol envía el suyo: " + c.last());
    b.cs.saves.dev.dismiss(false);
    CHECK(t.until(5, [&] { return c.said(help_text::kLiveNo); }) && !c.help.relay().active(), "Bob no puede ir: " + c.last());
    b.cs.saves.dev.toggleServing();
    CHECK(t.until(3, [&] { return !b.help.desk().serving(); }) && b.cs.saves.dev.serving() == "OFF", "y los apaga");

    std::puts("Con un amigo");
    a.pause(help_text::kSend);
    CHECK(t.until(8, [&] { return a.help.relay().in(); }), "Alice pide ayuda");
    type(b, a.help.relay().code());
    CHECK(t.until(8, [&] { return b.all().size() == 1; }) && t.travel() && t.until(20, [&] { return t.away(); }), "y Bob va como siempre");
    CHECK(t.until(3, [&] { return a.sees(b); }) && a.help.visit().friendName() == "Bob [PORT DEV]" && !a.help.debugVisit(), "también se sabe que es él");
    t.run(1);
    a.cs.addItem(P, cola, 1, true), a.cs.dropItem(cola, 1);
    lying = 0;
    t.until(3, [&] {
        for (uint32_t id : b.w->visitUsables())
            if (b.w->refBase(id) == cola) lying = id;
        return lying != 0;
    });
    const int before = b.cs.itemCount(P, cola);
    b.w->activate(lying);
    CHECK(t.until(3, [&] { return b.cs.itemCount(P, cola) > before; }), "y ahí sí coge cosas");
    b.help.goBack();
    t.run(3);

    std::puts("Y se apaga");
    b.cs.saves.dev.toggleServing();
    if (a.help.relay().active()) a.pause(help_text::kRemove);
    CHECK(t.until(8, [&] { return b.help.desk().serving() && (!server.empty() || rooms.devAt); }), "vuelve a atender");
    t.run(1);
    b.cs.saves.dev.toggleOn();
    t.run(1);
    CHECK(!b.help.devOn() && !b.help.desk().serving() && (!server.empty() || !rooms.devAt) && changes == 2, "se cierra la conexión");
    CHECK(page(b) == "|DEV MODE OFF|", "y la página se queda como al principio: " + page(b));
    f3net::Desk look;  // otro jugador que pregunta ahora
    look.setup(pipe(), server.empty() ? "wss://prueba" : server);
    look.ask(t.now, std::string(64, 'c'));
    t.until(5, [&] { return look.update(t.now); });
    CHECK(look.status() == f3net::Desk::Status::kClosed, "a los demás les dice que no está");
    CHECK(f3net::cleanName("P0rt Dev") == "Player" && f3net::cleanName("Trasto") == "Trasto", "nadie más se llama así");
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int real(const std::string& dir, const std::string& server, bool direct) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    if (!t.start()) return 1;
    for (Friend* p : {&a, &b, &c}) online(*p, makeWebPipe(), server, direct ? f3net::makeDatagrams() : nullptr, makeWebPipe());
    a.help.log = [](const std::string& s) { if (s.find("internet") == 0) std::printf("     %s\n", s.c_str()); };
    t.napMs = 45;  // el servidor va a su ritmo
    a.go(t.form("MegatonWorld"));
    t.run(0.5);
    type(b, "BCDFG");
    CHECK(t.until(5, [&] { return !b.help.relay().active(); }) && b.last() == help_text::nobody("BCDFG"), b.last());
    a.pause(help_text::kSend);
    CHECK(t.until(8, [&] { return a.help.relay().in(); }), "Alice abre su sala");
    const std::string code = a.help.relay().code();
    type(b, code);
    CHECK(t.until(8, [&] { return b.all().size() == 1; }), "Bob escribe el código: " + b.last());
    type(c, code);
    CHECK(t.until(8, [&] { return !c.help.relay().active(); }) && c.last() == help_text::codeFull(), "Carol: " + c.last());
    const double t0 = t.now;
    CHECK(t.travel() && t.until(20, [&] { return t.away(); }), "Bob viaja");
    std::printf("     en %.1f s\n", t.now - t0);
    CHECK(t.until(4, [&] { return b.sees(a) && a.sees(b); }), "se ven");
    if (direct) t.until(5, [&] { return a.help.relay().isDirect() && b.help.relay().isDirect(); });
    const auto s = a.help.relay().stats();
    t.run(10);
    const auto e = a.help.relay().stats();
    std::printf("     Alice: %.0f mensajes por segundo; ida y vuelta, %.0f ms; %s\n", double(e.out - s.out) / 10, a.help.visit().link().rttMs(), a.help.relay().isDirect() ? "directo" : "por el servidor");
    CHECK(a.help.relay().isDirect() == direct && b.help.relay().isDirect() == direct, direct ? "van directos" : "van por el servidor");
    CHECK(t.away() && b.sees(a), "10 s juntos");
    CHECK(b.pause(help_text::kBack) && t.until(4, [&] { return !t.away(); }), b.last());
    CHECK(t.until(4, [&] { return a.said(help_text::left("Bob")); }), a.last());
    t.until(5, [&] { return b.all().empty(); });
    a.pause(help_text::kSend);
    t.until(5, [&] { return a.help.relay().in(); });
    type(b, a.help.relay().code());
    CHECK(t.until(8, [&] { return b.all().size() == 1; }), "otra vez, con otro código");
    a.pause(help_text::kRemove);
    CHECK(t.until(5, [&] { return b.all().empty(); }), b.last());
    t.until(12, [&] { return !b.help.busy(); });
    a.pause(help_text::kSendPublic);
    CHECK(t.until(8, [&] { return a.said(help_text::kPublicOn); }), a.last());
    t.run(1);
    CHECK(answer(t, b, "Alice") && t.until(8, [&] { return b.all().size() == 1; }), "baliza pública, elegida en la lista: " + b.last());
    const Lines seen = readPublic(t, c);
    CHECK(std::none_of(seen.begin(), seen.end(), [](const std::string& s) { return s.find("Alice") == 0; }), "con Bob dentro ya no sale: " + joined(seen));
    c.cs.closeMenu();
    CHECK(t.travel() && t.until(20, [&] { return t.away(); }) && t.until(4, [&] { return a.help.isStranger(); }), "viaja");
    a.pause(help_text::block("Bob"));
    CHECK(t.until(4, [&] { return !t.away(); }) && a.last() == help_text::blocked("Bob"), a.last());
    t.until(12, [&] { return !b.help.busy(); });
    a.pause(help_text::kSendPublic);
    t.until(8, [&] { return a.help.relay().in(); });
    t.run(1);
    CHECK(answer(t, b, "Alice") && t.until(8, [&] { return !b.help.relay().active(); }) && b.last() == help_text::full("Alice"), "y no puede volver: " + b.last());
    for (Friend* p : {&a, &b, &c}) p->help.close();
    nap(300);
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}

int cost(const std::string& dir) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    FakeRooms rooms;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start()) return 1;
    online(a, std::make_unique<FakeRooms::Client>(rooms), "wss://prueba"), online(b, std::make_unique<FakeRooms::Client>(rooms), "wss://prueba");
    t.before = [&](double now) { rooms.now = now; };
    a.go(t.form("MegatonWorld"));
    t.run(1);
    auto measure = [&](const char* what) {
        double spent = 0, worst = 0;
        const int n = 720;  // 10 s a 72 por segundo
        for (int i = 0; i < n; ++i) {
            t.now += 1.0 / 72, rooms.now = t.now;
            const double t0 = seconds();
            a.as([&] { a.help.update(t.now, a.w.get(), true, &a.pose); });
            const double ms = (seconds() - t0) * 1000;
            spent += ms, worst = std::max(worst, ms);
            b.step(t.now, 1.0f / 72);
        }
        std::printf("%-28s %.4f ms por fotograma de media, %.3f el peor (de 13,9)\n", what, spent / n, worst);
    };
    measure("sin baliza");
    a.pause(help_text::kSend);
    t.until(5, [&] { return a.help.relay().in(); });
    measure("con la baliza");
    type(b, a.help.relay().code());
    t.until(5, [&] { return b.all().size() == 1; });
    t.travel();
    t.until(15, [&] { return t.away(); });
    if (!t.away()) return std::puts("no ha entrado"), 1;
    measure("con un amigo de visita");
    double worst = 0;
    for (int i = 0; i < 5; ++i) {
        const double t0 = seconds();
        a.save();
        worst = std::max(worst, (seconds() - t0) * 1000);
    }
    std::printf("al entrar, una vez: preparar la partida, %.1f ms\n", worst);
    for (Friend* p : {&a, &b, &t.c}) p->help.close();
    return 0;
}

int look(const std::string& dir, const std::string& server) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    auto fnv = [](uint32_t h, const std::string& s) {  // como dataPrint (main.cpp)
        for (char c : s) h = (h ^ uint8_t(std::tolower(uint8_t(c)))) * 16777619u;
        return h;
    };
    uint32_t data = fnv(2166136261u, std::to_string(esm.records().size()));
    for (const std::string& p : esm.plugins()) data = fnv(data, p), std::printf("%s ", p.c_str());
    std::random_device rd;
    std::string key;
    while (key.size() < 64) key += "0123456789abcdef"[rd() % 16];
    f3net::PublicList l;
    l.setup(makeWebPipe(), server);
    l.look(f3net::publicList(data ? data : 1), key);
    std::printf("\nlista %s\n", f3net::publicList(data ? data : 1).c_str());
    const double t0 = seconds();
    while (!l.update(seconds() - t0) && l.state() == f3net::PublicList::State::kLooking) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (l.state() != f3net::PublicList::State::kReady) return std::puts("el servidor no contesta"), 1;
    std::printf("%zu balizas libres\n", l.all().size());
    for (const auto& b : l.all()) std::printf("  %s, nivel %d, en %s\n", b.name.c_str(), b.level, b.place.c_str());
    return 0;
}

}  // namespace

int record(const std::string& dir, const std::string& server, const std::string& who, const std::string& to, double most) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    auto fnv = [](uint32_t h, const std::string& s) {
        for (char c : s) h = (h ^ uint8_t(std::tolower(uint8_t(c)))) * 16777619u;
        return h;
    };
    uint32_t data = fnv(2166136261u, std::to_string(esm.records().size()));
    for (const std::string& p : esm.plugins()) data = fnv(data, p);
    std::ofstream f(to, std::ios::binary);
    auto put = [&](char kind, double t, const void* bytes, size_t n) {
        const uint32_t size = uint32_t(n);
        f.write(&kind, 1), f.write(reinterpret_cast<const char*>(&t), 8), f.write(reinterpret_cast<const char*>(&size), 4), f.write(static_cast<const char*>(bytes), std::streamsize(n));
    };
    Friend me(esm, db, "Camera");
    if (!me.as([&] { return me.start(); })) return std::puts("no empieza la partida"), 1;
    me.baptize();
    me.on = true;
    Beacons::Config k;
    k.port = 0, k.broadcast = false, k.data = data ? data : 1;
    me.help.setup(k, "3.0.3");
    me.help.online(makeWebPipe(), server, f3net::makeDatagrams(), makeWebPipe());
    me.help.attach(me.cs);
    me.help.log = [](const std::string& s) { std::printf("  %s\n", s.c_str()), std::fflush(stdout); };
    double now = seconds(), last = now, asked = -100, began = -1, saved = -1;
    size_t told = 0;
    uint32_t look = 0, poses = 0, seq = 0;
    me.help.visit().sawActors = [&](const f3net::Actors& a) { const auto b = f3net::packActors(1, ++seq, a); put('A', now, b.data(), b.size()); };
    std::deque<std::array<float, 3>> trail;
    float at[3] = {0, 0, 0}, yaw = 0, vel[2] = {0, 0};
    bool leaving = false;
    for (const double start = now; now < start + 900;) {
        nap(12);
        now = seconds();
        const float dt = float(std::min(now - last, 0.1));
        last = now;
        f3net::Pose h;
        const bool away = me.help.visit().away(), seen = away && me.help.visit().friendPose(h);
        if (seen) {  // detrás, por donde ha pasado
            const std::array<float, 3> p = {h.eye[0], h.eye[1], h.feetZ};
            if (trail.empty() || std::hypot(trail.back()[0] - p[0], trail.back()[1] - p[1]) > 12) trail.push_back(p);
            if (trail.size() > 400) trail.pop_front();
            float was[3];
            me.w->playerSpace(was);
            float left = 210;
            std::array<float, 3> goal = {was[0], was[1], was[2]};
            const float far = std::hypot(was[0] - p[0], was[1] - p[1]);
            if (far > 260 || far < 60)
                for (size_t i = trail.size(); i-- > 0;) {
                    goal = trail[i];
                    if (i + 1 < trail.size() && (left -= std::hypot(trail[i][0] - trail[i + 1][0], trail[i][1] - trail[i + 1][1])) <= 0) break;
                }
            const float d[2] = {goal[0] - was[0], goal[1] - was[1]}, len = std::hypot(d[0], d[1]), go = far > 1500 ? len : std::min(len, (far > 500 ? 420.0f : 190.0f) * dt);
            for (int i = 0; i < 2; ++i) at[i] = was[i] + (len > 0.01f ? d[i] / len * go : 0);
            at[2] = was[2] + (goal[2] - was[2]) * (len > 0.01f ? go / len : 0);
            yaw = std::atan2(-(p[0] - at[0]), p[1] - at[1]);
            const float v = dt > 0 ? go / dt : 0, c = len > 0.01f ? 1 / len : 0;
            vel[1] = v * c * (d[0] * -std::sin(yaw) + d[1] * std::cos(yaw)), vel[0] = v * c * (d[0] * std::cos(yaw) + d[1] * std::sin(yaw));
            me.as([&] { me.w->setPlayerPos(at, yaw); });
        }
        me.as([&] {
            me.tick(dt);
            if (me.w->menuOpen() && !me.w->hookMenuOpen()) me.w->pressButton(0);
            float p[3];
            BodyPoseInput in;
            const uint32_t place = me.w->playerSpace(p);
            in.eye[0] = p[0], in.eye[1] = p[1], in.eye[2] = p[2] + 118, in.feetZ = p[2], in.headYaw = yaw, in.scale = 1;
            in.vel[0] = vel[0], in.vel[1] = vel[1], in.run = std::hypot(vel[0], vel[1]) > 250 ? 1.0f : 0.0f;
            const float c = std::cos(yaw), s = std::sin(yaw);
            const float head[9] = {c, 0, s, s, 0, -c, 0, 1, 0};
            me.pose = friendPoseOf(in, head, place, true);
            me.help.update(now, me.w.get(), true, &me.pose);
        });
        for (; told < me.told.size(); ++told) std::printf("[%.1f] %s\n", now, me.told[told].c_str()), std::fflush(stdout);
        if (began < 0 && !me.help.visit().calling() && !me.help.relay().active() && now > asked + 8) asked = now, me.help.lookPublic();
        if (began < 0 && !me.help.relay().active() && me.help.publicList().state() == f3net::PublicList::State::kReady) {
            const auto& all = me.help.publicList().all();
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].name == who && now > asked + 1) { asked = now + 10, me.as([&] { me.help.answerPublic(i); }); break; }
        }
        if (away && began < 0) began = now, std::printf("[%.1f] dentro\n", now), std::fflush(stdout);
        if (began >= 0 && !away) break;
        if (!away) continue;
        if (saved < 0 && seen) {
            saved = now;
            const std::vector<uint8_t> w = me.save();
            put('W', now, w.data(), w.size());
            const double hour = me.w->hour();
            put('H', now, &hour, 8);
        }
        if (const f3net::Look* l = me.help.friendLook(); l && look != me.help.lookNumber()) {
            look = me.help.lookNumber();
            const auto b = f3net::packLook(*l);
            put('L', now, b.data(), b.size());
        }
        if (seen) put('P', now, &h, sizeof h), ++poses;
        put('G', now, &me.pose, sizeof me.pose);
        if (seen && int(now) != int(now - dt)) {
            std::printf("[%.0f s] %u posturas; %08X (%.0f %.0f %.0f)%s; %.0f ms; %s\n", now - began, poses, h.place, h.eye[0], h.eye[1], h.eye[2], h.armed ? ", armado" : "", me.help.visit().link().rttMs(), me.help.relay().isDirect() ? "directo" : "por el servidor");
            std::fflush(stdout), f.flush();
        }
        if (!leaving && (now > began + most || std::filesystem::exists(to + ".fin"))) leaving = true, me.as([&] { me.help.goBack(); });
    }
    me.help.close();
    nap(300);
    std::printf("%u posturas en %.0f s\n", poses, began < 0 ? 0 : now - began);
    return poses ? 0 : 1;
}

int internetCommand(int argc, char** argv) {
    const std::string mode = argc > 3 ? argv[3] : "";
    if (mode == "prueba" && argc > 4) return test(argv[4]);
    if (mode == "servidor" && argc > 5) return real(argv[4], argv[5], argc > 6 && std::string(argv[6]) == "directo");
    if (mode == "publicas" && argc > 4) return open(argv[4]);
    if (mode == "acudir" && argc > 4) return answering(argv[4]);
    if (mode == "directo" && argc > 4) return straight(argv[4]);
    if (mode == "pausa" && argc > 5) return pauseShots(argv[4], argv[5]);
    if (mode == "portdev" && argc > 4) return portDev(argv[4], argc > 6 ? argv[5] : "", argc > 6 ? argv[6] : "");
    if (mode == "lista" && argc > 5) return look(argv[4], argv[5]);
    if (mode == "grabar" && argc > 8) return record(argv[4], argv[5], argv[6], argv[7], std::atof(argv[8]));
    if (mode == "coste" && argc > 4) return cost(argv[4]);
    return 2;
}
