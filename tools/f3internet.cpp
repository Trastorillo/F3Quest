// La baliza y la visita por internet (net/relay.h), sin gafas:
//   red internet prueba <Data>                  con un servidor de mentira: el código, viajar, objetos, y todo lo que puede ir mal
//   red internet directo <Data>                 y de unas gafas a otras, sin pasar por el servidor, con routers de mentira
//   red internet servidor <Data> <ws://...> [directo]  lo principal con uno de verdad (node servidor/local.mjs, o el de Cloudflare)
//   red internet coste <Data>                   lo que le cuesta al anfitrión tener a alguien de visita
#include "coop_friends.h"
#include "fake_nat.h"
#include "relay_pc.h"

namespace {

bool openGame(const std::string& dir, EsmFile& esm, QuestDb& db) {
    std::string err;
    if (loadGame(esm, dir, &err) && db.load(esm, &err)) return true;
    std::printf("%s\n", err.c_str());
    return false;
}

// Sin nada en común en la red local: solo internet
void online(Friend& p, std::unique_ptr<f3net::Pipe> pipe, const std::string& server, std::unique_ptr<f3net::Datagrams> net = nullptr) {
    Beacons::Config k;
    k.port = 0, k.broadcast = false, k.data = 77;
    p.help.setup(k, "0.9");
    p.help.online(std::move(pipe), server, std::move(net));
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
    CHECK(b.pause(help_text::kBack) && t.until(3, [&] { return !t.away(); }) && b.cs.itemCount(P, cola) == got, "vuelve a casa con las colas: " + b.last());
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

int real(const std::string& dir, const std::string& server, bool direct) {
    EsmFile esm;
    QuestDb db;
    if (!openGame(dir, esm, db)) return 1;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b, &c = t.c;
    if (!t.start()) return 1;
    for (Friend* p : {&a, &b, &c}) online(*p, makeWebPipe(), server, direct ? f3net::makeDatagrams() : nullptr);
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

}  // namespace

int internetCommand(int argc, char** argv) {
    const std::string mode = argc > 3 ? argv[3] : "";
    if (mode == "prueba" && argc > 4) return test(argv[4]);
    if (mode == "servidor" && argc > 5) return real(argv[4], argv[5], argc > 6 && std::string(argv[6]) == "directo");
    if (mode == "directo" && argc > 4) return straight(argv[4]);
    if (mode == "coste" && argc > 4) return cost(argv[4]);
    return 2;
}
