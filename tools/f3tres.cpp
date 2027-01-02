// Salas de tres (world/help_signal, con sitio para dos invitados), sin gafas y con un servidor de mentira:
//   red tres salas <Data>           la pregunta, la lista pública hasta que se llena, verse, la voz, irse, volver y echar a uno
//   red tres cuatro <Data>          lo mismo con cuatro, y los asientos del Vertibird
//   red tres campana <Data>         la campaña entre todos (f3campana.h)
//   red tres betty <Data>           los encargos de Tranquility Lane con un invitado; con «pelea» detrás, los golpes y el horno
//   red tres fuera <Data>           la partida nueva que se salta el Refugio, y la campaña desde ella
//   red tres mundo <Data>           lo que hace un invitado con los objetos, los contenedores y las puertas lo ve el otro
//   red tres pelea <Data> <celda>   los dos invitados contra los mismos enemigos
//   red tres vertibird <Data>       Alice pilota y los otros dos van con ella
//   red tres cabina <Data>          cederse los mandos, cambiar de asiento y el armario del Vertibird
//   red tres local <Data>           los dos por la red local, y uno por cada lado
//   red tres anfitrion <Data> <servidor> <nombre> <s> [uno]  una baliza pública de verdad durante ese tiempo, y quién ha venido
#include <array>
#include <filesystem>
#include <random>
#include <set>

#include "coop_friends.h"
#include "data/own_records.h"
#include "fake_nat.h"
#include "relay_pc.h"
#include "world/cabin_radio.h"
#include "script/opcodes.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/compass.h"
#include "world/friend_body.h"

namespace {

struct Room {
    EsmFile esm;
    QuestDb db;
    FakeRooms rooms;
    FakeInternet net;
    std::unique_ptr<Table> t;
    FakeRooms::Client* line[4] = {};   // la conexión con la sala de cada uno
    FakeRooms::Client* second = nullptr;  // y la de la segunda plaza de Alice
    int n = 3;                         // cuántos juegan

    bool open(const std::string& dir, bool four = false) {
        n = four ? 4 : 3;
        std::string err;
        if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) return std::printf("%s\n", err.c_str()), false;
        t = std::make_unique<Table>(esm, db, four);
        return true;
    }
    Friend& p(int i) { return i == 0 ? t->a : i == 1 ? t->b : i == 2 ? t->c : *t->d; }
    bool start(bool online = true) {
        if (!t->start()) return false;
        if (std::getenv("F3_TRAZA")) for (int i = 0; i < n; ++i) p(i).help.log = [this, i](const std::string& s) { std::printf("  [%.2f %s] %s\n", t->now, p(i).name.c_str(), s.c_str()); };
        t->before = [this](double now) { rooms.now = net.now = now; };
        if (!online) return true;
        t->napMs = 0;
        for (int i = 0; i < n; ++i) {
            Beacons::Config k;
            k.port = 0, k.broadcast = false, k.data = 77;
            p(i).help.setup(k, "0.9");
            auto x = std::make_unique<FakeRooms::Client>(rooms), y = std::make_unique<FakeRooms::Client>(rooms);
            line[i] = x.get();
            if (!i) second = y.get();
            auto box = [&](int k) { return std::make_unique<FakeInternet::Box>(net, FakeInternet::kNormal, "192.168.1.2:500" + std::to_string(k), std::to_string(80 + i) + ".1.1.1:1"); };
            p(i).help.online(std::move(x), "wss://prueba", box(0), std::make_unique<FakeRooms::Client>(rooms), f3net::kStunHost, nullptr, {std::move(y), box(1)}, {std::make_unique<FakeRooms::Client>(rooms), box(2)});
            p(i).help.attach(p(i).cs);
        }
        return true;
    }
    std::string seats;                 // y cuántos dice que hay
    // La página de las públicas: lo que pone de Alice, o nada
    std::string listed(Friend& q) {
        q.pause(help_text::kPublicList);
        t->until(8, [&] { return q.help.publicList().state() != f3net::PublicList::State::kLooking; });
        std::string out;
        for (const auto& b : q.help.publicList().all())
            if (b.name == "Alice") out = b.third ? "sitio para otro" : "libre", seats = std::to_string(b.taken) + " de " + std::to_string(b.size);
        q.cs.closeMenu();
        return out;
    }
    bool come(Friend& q) {
        q.pause(help_text::kPublicList);
        t->until(8, [&] { return q.help.publicList().state() != f3net::PublicList::State::kLooking; });
        CharacterMenus& m = q.cs.menus();
        for (int i = 0; i < 40; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == "Alice") {
                m.input(MenuInput::Accept);
                return t->until(25, [&] { return q.help.visit().away() && t->a.said(help_text::here(q.name)); });
            }
            m.input(MenuInput::Down);
        }
        q.cs.closeMenu();
        return false;
    }
    bool raise(int guests, bool open = true) {
        t->a.guests = guests;
        t->a.pause(open ? help_text::kSendPublic : help_text::kSend);
        return t->until(8, [&] { return t->a.help.relay().in(); }) && (t->run(1.5), true);
    }
    static bool near(const f3net::Pose& at, const Friend& o) { return std::hypot(at.eye[0] - o.pose.eye[0], at.eye[1] - o.pose.eye[1]) < 6; }
    // q ve a o, en la plaza que sea
    static bool sees(const Friend& q, const Friend& o) {
        f3net::Pose at;
        for (int i = 0; i < HelpSignal::kFriends; ++i)
            if (q.help.friendName(i) == o.name && q.help.friendPose(i, at) && near(at, o)) return true;
        return false;
    }
    bool allSee() {
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                if (i != j && !sees(p(i), p(j))) return false;
        return true;
    }
    void shift(Friend& q, float x, float y) {
        float at[3];
        q.w->playerSpace(at);
        at[0] += x, at[1] += y;
        q.w->setPlayerPos(at, 0);
    }
};
std::string value(Friend& p, const std::string& line) {
    p.cs.openPauseMenu();
    std::string v = "(no está)";
    for (const MenuLine& l : p.cs.menus().screen().lines)
        if (l.text == line) v = l.value;
    p.cs.closeMenu();
    return v;
}

int rooms(const std::string& dir) {
    Room r;
    if (!r.open(dir)) return 1;
    struct Ears { bool talk = false, open = false; double due = 0; size_t heard[2] = {}; int tone = 0; } ears[3];
    for (int i = 0; i < 3; ++i) {
        Ears& e = ears[i];
        e.tone = 300 + 250 * i;
        r.p(i).help.microphone = [&e](bool want) { return (e.open = want) ? HelpSignal::Mic::kOn : HelpSignal::Mic::kOff; };
        r.p(i).help.hearMic = [&e, k = 0.0](int16_t* o, size_t n, int& rate) mutable {
            rate = 16000;
            size_t i = 0;
            for (; i < n && e.due >= 1; ++i, --e.due) k += e.tone * 6.2831853 / 16000, o[i] = int16_t(e.talk ? 9000 * std::sin(k) * (0.6 + 0.4 * std::sin(k / 90)) : 0);
            return i;
        };
    }
    if (!r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c;
    std::vector<int16_t> pcm(800);
    t.before = [&](double now) {
        r.rooms.now = r.net.now = now;
        for (int i = 0; i < 3; ++i) {
            ears[i].due = std::min(ears[i].due + 800, 4000.0);
            for (int s = 0; s < 2; ++s) {
                r.p(i).help.friendVoice(s)->pull(pcm.data(), 800);
                double sum = 0;
                for (int16_t x : pcm) sum += double(x) * x;
                ears[i].heard[s] += std::sqrt(sum / 800) > 300;
            }
        }
    };
    auto hush = [&] { for (Ears& e : ears) e.heard[0] = e.heard[1] = 0; };
    // Cuánto ha oído i a j
    auto hears = [&](int i, int j) {
        for (int s = 0; s < 2; ++s) if (r.p(i).help.friendName(s) == r.p(j).name) return ears[i].heard[s];
        return size_t(0);
    };
    a.go(t.form("MegatonWorld")), b.go(t.form("Vault101a")), c.go(t.form("Vault101a"));
    t.run(0.5);

    std::puts("Para cuántos es");
    a.guests = 0;
    a.pause(help_text::kSendPublic);
    CHECK(a.askedHowMany() && a.w->menu().buttons.size() == 4 && !a.help.busy(), "pregunta antes de lanzarla: " + a.w->menu().text);
    a.w->pressButton(3), t.run(0.5);
    CHECK(!a.w->menuOpen() && !a.help.net().raised(), "Cancel no la lanza");
    CHECK(r.raise(1) && a.help.guests() == 1 && r.listed(c) == "libre", "para uno, sale en la lista");
    CHECK(r.come(b), "viene Bob: " + b.last());
    t.run(2);
    CHECK(r.listed(c).empty(), "y la baliza para uno ya no está en la lista");
    b.pause(help_text::kBack);
    CHECK(t.until(6, [&] { return a.said(help_text::left("Bob")) && !a.help.net().raised(); }), "al irse, se apaga, como antes");
    t.run(12);

    std::puts("Para dos");
    a.told.clear(), b.told.clear(), c.told.clear();
    CHECK(r.raise(2) && a.help.guests() == 2, "la lanza para dos");
    CHECK(r.listed(c) == "libre", "sale en la lista");
    CHECK(r.come(b), "viene Bob: " + b.last());
    CHECK(a.said(help_text::stillOpen(1)), a.last());
    t.run(2);
    CHECK(r.listed(c) == "sitio para otro", "la baliza sigue en la lista, con sitio para otro: " + r.listed(c));
    CHECK(r.rooms.listOf(r.rooms.rooms[a.help.relay().code()].host->card[0], "").empty(), "las versiones de antes, que solo saben de dos, no la ven");
    CHECK(value(a, help_text::roomLeft(1)) != "(no está)", "en la pausa de Alice pone que cabe otro: " + value(a, help_text::roomLeft(1)));
    b.told.clear();
    CHECK(r.come(c), "viene Carol: " + c.last());
    t.run(3);
    CHECK(r.rooms.listOf(r.rooms.rooms[a.help.relay().code()].host->card[0], "", 4).empty() && value(a, help_text::roomLeft(1)) == "(no está)", "llena: ya no está en la lista");
    CHECK(b.said(help_text::alsoHere("Carol")) && c.said(help_text::alsoHere("Bob")), "cada invitado sabe del otro");
    r.shift(b, 300, 0), r.shift(c, 0, 300), t.run(1);
    CHECK(r.allSee(), "se ven los tres");
    f3net::Pose x, y;
    CHECK(b.help.friendPose(0, x) && b.help.friendPose(1, y) && Room::near(x, a) && Room::near(y, c), "cada uno en su sitio");
    CHECK(t.until(5, [&] { return a.help.friendLook(0) && a.help.friendLook(1) && b.help.friendLook(1) && c.help.friendLook(1); }) && b.help.friendLook(1)->name == "Carol" && c.help.friendLook(1)->name == "Bob", "y con su cara y su ropa");
    auto marks = [&](Friend& q) { std::set<std::string> s; for (const auto& m : q.w->friendMarks(true)) if (m.here && m.onMap) s.insert(m.name); return s.size(); };
    CHECK(marks(a) == 2 && marks(b) == 2 && marks(c) == 2, "los otros dos, en el mapa de cada uno");
    b.pose = {}, t.run(0.2);

    std::puts("La voz");
    for (Ears& e : ears) e.talk = true;
    hush(), t.run(2);
    CHECK(!ears[0].open && !ears[1].open && !ears[2].open, "apagada, los tres micrófonos cerrados");
    a.pause(help_text::kVoice), a.cs.closeMenu(), b.pause(help_text::kVoice), b.cs.closeMenu();
    t.run(1), hush(), t.run(2);
    CHECK(hears(0, 1) > 20 && hears(1, 0) > 20, "Alice y Bob la ponen y se oyen");
    CHECK(!ears[2].open && !hears(2, 0) && !hears(2, 1) && !hears(0, 2) && !hears(1, 2), "a Carol, que no, ni la oyen ni oye a nadie");
    c.pause(help_text::kVoice), c.cs.closeMenu();
    t.run(1), hush(), t.run(2);
    CHECK(hears(0, 1) > 20 && hears(0, 2) > 20 && hears(1, 0) > 20 && hears(1, 2) > 20 && hears(2, 0) > 20 && hears(2, 1) > 20, "con los tres, todos oyen a los otros dos");
    CHECK(value(b, help_text::voiceOf("Carol")) == "ON" && value(b, help_text::voiceOf("Alice")) == "ON", "y en la pausa salen los dos");
    a.pause(help_text::kVoice), a.cs.closeMenu();
    t.run(1), hush(), t.run(2);
    CHECK(!ears[0].open && !hears(0, 1) && !hears(0, 2) && hears(1, 2) > 20 && hears(2, 1) > 20 && !hears(1, 0), "Alice la quita, y los invitados se siguen oyendo entre ellos");
    for (Ears& e : ears) e.talk = false;

    std::puts("Cortes");
    r.second->cable = false, t.run(4);
    r.second->cable = true;
    CHECK(t.until(8, [&] { return r.allSee() && c.help.visit().link().silence(t.now) < 0.5; }) && c.help.visit().away() && b.help.visit().away(), "se corta la segunda plaza 4 s: vuelve, y no se va nadie");
    r.line[0]->cable = false, t.run(4);
    r.line[0]->cable = true;
    CHECK(t.until(12, [&] { return a.help.visit().link().silence(t.now) < 0.5 && a.help.visitAt(1).link().silence(t.now) < 0.5 && r.allSee(); }) && b.help.visit().away() && c.help.visit().away(), "y también cuando se corta la primera, que se lleva las dos");

    std::puts("Irse y volver");
    a.told.clear(), c.told.clear();
    b.pause(help_text::kBack);
    CHECK(t.until(6, [&] { return a.said(help_text::left("Bob")) && c.said(help_text::otherLeft("Bob")); }) && a.help.net().raised() && c.help.visit().away(), "se va Bob: Carol sigue, y la baliza también");
    t.run(3);
    CHECK(Room::sees(a, c) && Room::sees(c, a) && c.help.friendName(1).empty(), "se siguen viendo");
    {
        std::string how;
        const bool ok = t.until(20, [&] { return (how = r.listed(b)) == "libre"; });
        const auto& room = r.rooms.rooms[a.help.relay().code()];
        std::string card;
        if (room.host) for (const auto& x : room.host->card) card += x + "/";
        CHECK(ok, "vuelve a estar en la lista: " + how + ", " + std::to_string(int(b.help.publicList().state())) + ", ficha " + card + (room.guest ? " con " + room.guest->who : " vacía") + (room.guests[1] ? " y " + room.guests[1]->who : ""));
    }
    a.told.clear();
    CHECK(r.come(b), "Bob vuelve: " + b.last());
    r.shift(b, 0, 400), t.run(2);
    CHECK(r.allSee(), "y se ven los tres");

    std::puts("Echar a uno");
    int who = a.help.friendName(0) == "Carol" ? 0 : 1;
    a.told.clear();
    a.help.block(who);
    CHECK(t.until(10, [&] { return !c.help.visit().away(); }) && b.help.visit().away(), "BLOCK echa a Carol y no a Bob: " + a.last());
    t.run(4);
    CHECK(Room::sees(a, b) && Room::sees(b, a) && a.help.net().raised(), "Alice y Bob siguen");
    CHECK(!r.come(c), "Carol no puede volver: " + c.last());
    c.cs.closeMenu();
    CHECK(b.help.visit().away() && Room::sees(a, b), "y a Bob no le pasa nada");

    std::puts("Mandarlos a casa");
    a.help.unblockAll(), t.run(8);
    a.told.clear();
    CHECK(r.come(c), "sin bloquear, Carol vuelve: " + c.last());
    a.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !b.help.visit().away() && !c.help.visit().away() && !a.help.busy(); }) && !a.help.net().raised(), "el anfitrión acaba la visita: los dos vuelven a su partida: " + a.last());
    for (int i = 0; i < 3; ++i) r.p(i).help.close();
    return 0;
}

// Los cuatro: entran, se ven, se oyen, va cada uno en su asiento, y se van y vuelven sin que los demás lo noten
int four(const std::string& dir) {
    Room r;
    if (!r.open(dir, true)) return 1;
    bool open[4] = {};
    size_t heard[4][3] = {};
    double due[4] = {};
    for (int i = 0; i < 4; ++i) {
        r.p(i).help.microphone = [&open, i](bool want) { return (open[i] = want) ? HelpSignal::Mic::kOn : HelpSignal::Mic::kOff; };
        r.p(i).help.hearMic = [&due, i, k = 0.0](int16_t* o, size_t n, int& rate) mutable {
            rate = 16000;
            size_t j = 0;
            for (; j < n && due[i] >= 1; ++j, --due[i]) k += (300 + 200 * i) * 6.2831853 / 16000, o[j] = int16_t(9000 * std::sin(k) * (0.6 + 0.4 * std::sin(k / 90)));
            return j;
        };
    }
    if (!r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c, &d = *t.d;
    std::vector<int16_t> pcm(800);
    t.before = [&](double now) {
        r.rooms.now = r.net.now = now;
        for (int i = 0; i < 4; ++i) {
            due[i] = std::min(due[i] + 800, 4000.0);
            for (int s = 0; s < 3; ++s) {
                r.p(i).help.friendVoice(s)->pull(pcm.data(), 800);
                double sum = 0;
                for (int16_t x : pcm) sum += double(x) * x;
                heard[i][s] += std::sqrt(sum / 800) > 300;
            }
        }
    };
    a.go(t.form("MegatonWorld"));
    for (Friend* q : {&b, &c, &d}) q->go(t.form("Vault101a"));
    t.run(0.5);
    std::puts("Una sala de cuatro");
    CHECK(r.raise(3) && a.help.guests() == 3, "la lanza para cuatro");
    CHECK(r.listed(d) == "libre" && r.seats == "1 de 4", "en la lista: " + r.seats);
    CHECK(r.come(b) && a.said(help_text::stillOpen(2)), "viene Bob, y caben dos más: " + a.last());
    t.run(2), a.told.clear();
    CHECK(r.listed(d) == "sitio para otro" && r.seats == "2 de 4", "en la lista: " + r.seats);
    CHECK(r.come(c) && a.said(help_text::stillOpen(1)), "viene Carol, y cabe uno: " + a.last());
    t.run(2), a.told.clear();
    CHECK(r.listed(d) == "sitio para otro" && r.seats == "3 de 4", "en la lista: " + r.seats);
    CHECK(r.rooms.listOf(r.rooms.rooms[a.help.relay().code()].host->card[0], "", 3).empty(), "las versiones que solo saben de tres ya no la ven");
    CHECK(r.come(d), "viene Dave: " + d.last());
    t.run(3);
    CHECK(r.rooms.listOf(r.rooms.rooms[a.help.relay().code()].host->card[0], "", 4).empty() && value(a, help_text::roomLeft(1)) == "(no está)", "llena: ya no sale en la lista");
    r.shift(b, 300, 0), r.shift(c, 0, 300), r.shift(d, -300, 0), t.run(1.5);
    CHECK(r.allSee(), "se ven los cuatro");
    const auto looks = [&] {
        for (int i = 0; i < 4; ++i)
            for (int s = 0; s < 3; ++s)
                if (const f3net::Look* l = r.p(i).help.friendLook(s); !l || l->name != r.p(i).help.friendName(s)) return false;
        return true;
    };
    CHECK(t.until(5, looks), "cada uno sabe cómo son los otros tres");
    const auto marks = [&](Friend& q) { std::set<std::string> s; for (const auto& m : q.w->friendMarks(true)) if (m.here && m.onMap) s.insert(m.name); return s.size(); };
    CHECK(marks(a) == 3 && marks(b) == 3 && marks(c) == 3 && marks(d) == 3, "los otros tres, en el mapa de cada uno");

    std::puts("La voz");
    for (Friend* q : t.all()) q->pause(help_text::kVoice), q->cs.closeMenu();
    t.run(1), std::memset(heard, 0, sizeof heard), t.run(2);
    size_t least = 99;
    for (auto& h : heard) for (size_t n : h) least = std::min(least, n);
    CHECK(least > 20, "todos oyen a los otros tres: " + std::to_string(least));

    std::puts("El Vertibird");
    for (Friend* q : t.all()) q->dress = [&, q](f3net::Pose& p) {
        q->help.updateCabin(t.now, true);
        p.ride.on = true, p.ride.flying = true, p.ride.seat = q->help.crew().mine() > 0 ? f3net::Ride::kPassenger : f3net::Ride::kPilot;
    };
    t.run(4);
    const auto agree = [&] {
        std::set<int> used;
        for (int i = 0; i < 4; ++i) {
            used.insert(r.p(i).help.crew().mine());
            for (int j = 0; j < 4; ++j)
                for (int s = 0; s < 3; ++s)
                    if (r.p(i).help.friendName(s) == r.p(j).name && r.p(i).help.crew().seatOf(s) != r.p(j).help.crew().mine()) return false;
        }
        return used == std::set<int>{0, 1, 2, 3};
    };
    CHECK(agree(), "un asiento para cada uno, y los cuatro ven lo mismo");
    d.help.crew().want(1), t.run(1);
    CHECK(agree() && d.help.crew().mine() == 1, "Dave se cambia al de delante");
    c.told.clear(), a.help.crew().want(a.help.crew().seatOf(a.help.friendName(0) == "Carol" ? 0 : a.help.friendName(1) == "Carol" ? 1 : 2)), t.run(1);
    CHECK(agree() && c.help.crew().flies(), "Alice le da los mandos a Carol");
    d.help.crew().want(0), t.run(1);
    CHECK(agree() && c.help.crew().flies() && c.said(help_text::wantsControls("Dave")), "Dave se los pide, y ella sabe quién es: " + c.last());
    for (Friend* q : t.all()) q->dress = nullptr;

    std::puts("Irse, volver y echar");
    for (Friend* q : t.all()) q->told.clear();
    c.pause(help_text::kBack);
    CHECK(t.until(6, [&] { return a.said(help_text::left("Carol")) && b.said(help_text::otherLeft("Carol")) && d.said(help_text::otherLeft("Carol")); }) && a.help.net().raised(), "se va Carol, y lo saben todos");
    t.run(2);
    CHECK(Room::sees(a, b) && Room::sees(a, d) && Room::sees(b, d) && Room::sees(d, b), "los demás siguen viéndose");
    CHECK(t.until(20, [&] { return r.listed(c) == "sitio para otro"; }) && r.seats == "3 de 4", "y vuelve a la lista: " + r.seats);
    a.told.clear();
    CHECK(r.come(c), "Carol vuelve: " + c.last());
    t.run(2);
    CHECK(r.allSee(), "y se ven los cuatro");
    for (int i = 0; i < 3; ++i)
        if (a.help.friendName(i) == "Bob") { a.help.block(i); break; }
    CHECK(t.until(10, [&] { return !b.help.visit().away(); }) && c.help.visit().away() && d.help.visit().away(), "BLOCK echa a Bob y a nadie más");
    t.run(3);
    CHECK(Room::sees(c, d) && Room::sees(a, c) && Room::sees(a, d), "y los otros siguen");
    a.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !c.help.visit().away() && !d.help.visit().away() && !a.help.busy(); }), "el anfitrión acaba la visita: " + a.last());
    for (Friend* q : t.all()) q->help.close();
    return 0;
}

// Alice pilota y Bob y Carol van con ella: cada uno, en sus gafas, al lado del piloto, y el otro invitado detrás
int flight(const std::string& dir) {
    Room r;
    if (!r.open(dir) || !r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c;
    a.go(t.form("MegatonWorld")), b.go(t.form("Vault101a")), c.go(t.form("Vault101a"));
    t.run(0.5);
    CHECK(r.raise(2) && r.come(b), "viene Bob: " + b.last());
    t.run(1);
    CHECK(r.come(c), "viene Carol: " + c.last());
    t.run(2);
    CHECK(r.allSee(), "se ven los tres");
    float base[3];
    a.w->playerSpace(base);
    // El de cada uno: el de Alice va dando vueltas, y los otros lo llevan donde ella dice
    Vertibird craft[3];
    bool aboard[3] = {};
    double from = t.now;
    float out = 0;
    const auto sit = [&](f3net::Pose& p, int i) {
        const Vertibird& v = craft[i];
        if (!v.here) return;
        if (aboard[i]) {
            v.toWorld(kVertibirdSeats[i ? 1 : 0].eye, p.eye);
            p.feetZ = p.eye[2] - 87, p.headYaw = v.yaw;
        } else if (i) return;
        p.ride.on = true, p.ride.flying = v.flying, p.ride.yaw = v.yaw, p.ride.power = v.power, p.ride.tilt = v.tilt;
        p.ride.seat = !aboard[i] ? f3net::Ride::kNone : i ? f3net::Ride::kPassenger : f3net::Ride::kPilot;
        std::memcpy(p.ride.pos, v.pos, sizeof v.pos);
    };
    CabinRadio radio[3];
    const auto listen = [&](f3net::Pose& p, int i) {
        for (int k = 0; k < 2; ++k)
            if (f3net::Pose q; r.p(i).help.friendPose(k, q)) radio[i].adopt(q.radio);
        p.radio = radio[i].tuned();
    };
    a.dress = [&](f3net::Pose& p) {
        listen(p, 0);
        Vertibird& v = craft[0];
        const float k = float(t.now - from) * 0.8f;
        const float at[3] = {base[0] + out + 1500 * std::cos(k), base[1] + 1500 * std::sin(k), base[2] + 2000};
        v.follow(at, std::remainder(k, 6.2831853f), true, 1, 0.9f, 0.02f);  // inclinado, como de verdad
        sit(p, 0);
    };
    for (int i = 1; i < 3; ++i) r.p(i).dress = [&, i](f3net::Pose& p) {
        listen(p, i);
        f3net::Pose h;
        if (r.p(i).help.visit().friendPlace(h) && h.ride.on) craft[i].follow(h.ride.pos, h.ride.yaw, h.ride.flying, h.ride.power, h.ride.tilt, 0.02f);
        else craft[i].here = false;
        sit(p, i);
    };
    // Lo que se aparta o, visto por q, del asiento que le toca allí. -1: no lo ve a bordo
    const auto off = [&](int q, int o, int seat) {
        for (int k = 0; k < 2; ++k) {
            f3net::Pose p;
            if (r.p(q).help.friendName(k) != r.p(o).name || !r.p(q).help.friendPose(k, p) || !p.ride.seat) continue;
            seatFriend(p, craft[q], seat);
            float at[3];
            craft[q].toWorld(kVertibirdSeats[seat].eye, at);
            return std::hypot(p.eye[0] - at[0], p.eye[1] - at[1], p.eye[2] - at[2]);
        }
        return -1.0f;
    };
    aboard[0] = true, t.run(1.5);
    CHECK(craft[1].here && craft[2].here && off(1, 0, 0) >= 0 && off(2, 0, 0) >= 0, "los invitados ven el Vertibird de Alice, y a ella pilotando");
    aboard[1] = aboard[2] = true, t.run(1);
    float most = 0;
    long lost = 0, n = 0;
    for (int f = 0; f < 60; ++f) {
        t.run(0.1);
        for (const auto& s : {std::array<int, 3>{0, 1, 1}, {0, 2, 2}, {1, 0, 0}, {1, 2, 2}, {2, 0, 0}, {2, 1, 2}}) {
            const float d = off(s[0], s[1], s[2]);
            ++n, lost += d < 0, most = std::max(most, d);
        }
    }
    CHECK(!lost && most < 6, "volando 6 s los tres: cada uno ve a los otros dos en su asiento (" + std::to_string(most) + " de error, " + std::to_string(lost) + " de " + std::to_string(n) + " sin ver)");
    // La radio: la pone uno cualquiera y la oyen los tres
    for (int who : {0, 2, 1}) {
        const std::string id = "b1201e74-2979-44d8-866e-00000000000" + std::to_string(who + 1);
        radio[who].aboard(true), radio[who].give("\n" + id + "\tRadio\t\n"), radio[who].press({0, 0, 0, 0, MenuHit::kRow, 0});
        t.run(2);
        CHECK(radio[0].tuned().id() == id && radio[1].tuned().id() == id && radio[2].tuned().id() == id, "la emisora que elige " + r.p(who).name + " suena para los tres");
    }
    // Se aleja con Bob en tierra: lo suben con ellos, no lo dejan caer a su lado
    const int before = b.besides;
    aboard[1] = false, b.aboards = 0, out = 30000, t.run(4);
    CHECK(b.aboards > 0 && b.besides == before, "al irse lejos sin Bob, sube con ellos en vez de aparecer en el aire");
    a.dress = nullptr, t.run(1.5);
    CHECK(!craft[1].here && !craft[2].here, "sin aparato, los invitados se quedan sin él");
    for (int i = 0; i < 3; ++i) r.p(i).dress = nullptr, r.p(i).help.close();
    return 0;
}

// Quién va en cada asiento, sin red: recados al momento, y a lo loco
void seats() {
    std::puts("El reparto de asientos");
    std::mt19937 rng(7);
    CabinCrew crew[4];  // el anfitrión y los invitados
    bool here[4] = {true, true, true, true}, aboard[4] = {};
    double now = 0;
    struct Mail { int to, from; f3net::Cabin c; };
    std::vector<Mail> post;
    for (int i = 0; i < 4; ++i)
        crew[i].send = [&, i](int to, const f3net::Cabin& c) {
            f3net::Cabin back;
            if (f3net::unpackCabin(f3net::packCabin(c), back)) post.push_back({i ? 0 : 1 + to, i, back});
        };
    const auto step = [&] {
        now += 0.1;
        for (int i = 0; i < 4; ++i) {
            CabinCrew::Mate m[3];
            for (int k = 0; k < 3; ++k) {
                const int o = !i ? 1 + k : !k ? 0 : k < i ? k : k + 1;  // a un invitado le salen los otros en orden
                m[k].here = here[o], m[k].aboard = here[o] && aboard[o];
            }
            if (!i || here[i]) crew[i].update(i != 0, aboard[i] && here[i], m, now);
        }
        const std::vector<Mail> all = std::move(post);
        post.clear();
        for (const Mail& m : all)
            if (here[m.to] && here[m.from]) crew[m.to].hear(m.to ? 0 : m.from - 1, m.c, now);
    };
    const auto settle = [&] { for (int i = 0; i < 30; ++i) step(); };
    // El asiento de o según q
    const auto at = [&](int q, int o) { return q == o ? crew[q].mine() : crew[q].seatOf(!q ? o - 1 : !o ? 0 : o < q ? o : o - 1); };
    const auto agree = [&] {
        std::set<int> used;
        for (int o = 0; o < 4; ++o) {
            if (!here[o] || !aboard[o]) continue;
            if (at(o, o) < 0 || !used.insert(at(o, o)).second) return false;
            for (int q = 0; q < 4; ++q)
                if (here[q] && aboard[q] && at(q, o) != at(o, o)) return false;
            if (o && at(o, o) == 0 && !aboard[0]) return false;  // un invitado, sin el anfitrión, no pilota
        }
        return true;
    };
    aboard[0] = true, settle(), aboard[1] = true, settle(), aboard[2] = true, settle();
    CHECK(agree() && at(0, 0) == 0 && at(0, 1) == 1 && at(0, 2) == 2, "según suben: piloto, delante y detrás");
    crew[0].want(1), settle();
    CHECK(agree() && crew[1].flies() && crew[0].mine() == 1, "el anfitrión le da los mandos al de al lado, y se sienta en el suyo");
    int asked = -1;
    crew[1].wants = [&](int who) { asked = who; };
    crew[2].want(0), settle();
    CHECK(asked == 1 && crew[1].flies(), "el otro se los pide: se le dice a quien pilota, y nada más");
    crew[1].want(2), settle();
    CHECK(agree() && crew[2].flies() && crew[1].mine() == 2, "y se los da");
    aboard[2] = false, settle();
    CHECK(agree() && crew[0].flies(), "si se va quien pilota, los coge el anfitrión");
    aboard[2] = true, settle(), crew[0].want(crew[0].seatOf(1)), settle(), aboard[0] = false, settle();
    CHECK(agree() && !crew[2].flies(), "y si se baja el anfitrión, no se queda un invitado con ellos");
    std::string bad;
    for (int i = 0; i < 4000 && bad.empty(); ++i) {
        const int who = int(rng() % 4);
        switch (rng() % 8) {
            case 0: aboard[who] = !aboard[who]; break;
            case 1: if (who) here[who] = !here[who], aboard[who] = false; break;
            default: if (here[who]) crew[who].want(int(rng() % 6) - 1);
        }
        for (int n = int(rng() % 4); n--;) step();
        if (i % 4) continue;
        settle();
        if (!agree()) bad = "en la vuelta " + std::to_string(i);
        for (int q = 0; q < 4; ++q) {
            const std::string names[3] = {"A", "B", "C"};
            const auto all = crew[q].choices(names, true);
            std::set<std::string> labels;
            for (const CabinChoice& c : all) if (!labels.insert(c.label).second) bad = "dos veces " + c.label;
            if (here[q] && aboard[q] && (all.size() < 3 || all.size() > 7)) bad = "un menú de " + std::to_string(all.size());
        }
    }
    CHECK(bad.empty(), "4.000 cambios al azar: nunca dos en el mismo sitio, y los cuatro ven lo mismo " + bad);
    long wrong = 0;
    for (int i = 0; i < 200000; ++i) {
        std::vector<uint8_t> d(rng() % 9);
        for (uint8_t& v : d) v = uint8_t(rng() % 3 ? rng() % 6 : rng());
        if (!d.empty() && rng() % 2) d[0] = f3net::kCabinTag;
        f3net::Cabin c;
        if (!f3net::unpackCabin(d, c)) continue;
        std::set<int> used;
        for (uint8_t w : c.who) wrong += w > (c.wide ? 4 : 3) || (w && !used.insert(w).second);
        wrong += c.seat > (c.wide ? 3 : 2) && c.seat != f3net::Cabin::kAny;
    }
    CHECK(!wrong, "recados estropeados: ninguno trae un reparto imposible");
}

// Los tres a bordo: cederse los mandos, cambiar de sitio y el armario, con una baliza pública (Bob y Carol, desconocidos)
int cabin(const std::string& dir) {
    seats();
    Room r;
    if (!r.open(dir)) return 1;
    const std::filesystem::path tmp = std::filesystem::temp_directory_path();
    for (int i = 0; i < 3; ++i) {
        const std::string file = (tmp / ("f3quest_cabina_" + std::to_string(i) + ".txt")).string();
        std::filesystem::remove(file);
        r.p(i).help.remember(file);
    }
    if (!r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c;
    a.go(t.form("MegatonWorld")), b.go(t.form("Vault101a")), c.go(t.form("Vault101a"));
    t.run(0.5);
    CHECK(r.raise(2) && r.come(b), "viene Bob: " + b.last());
    t.run(1);
    CHECK(r.come(c), "viene Carol: " + c.last());
    t.run(2);
    // Como en las gafas (main.cpp): lo mueve quien pilota y los demás lo siguen
    Vertibird craft[3];
    bool aboard[3] = {};
    float fastest[3] = {};
    double last[3] = {};
    VertibirdWorld sky;
    sky.ground = [](float, float, float, float, float& z) { return z = 0, true; };
    sky.ray = [](const float*, const float*, float) { return -1.0f; };
    sky.ready = [](float, float) { return true; };
    a.w->playerSpace(craft[0].pos);
    craft[0].pos[2] = 4000, craft[0].here = craft[0].flying = true, craft[0].power = 1;
    for (int i = 0; i < 3; ++i) r.p(i).dress = [&, i](f3net::Pose& p) {
        Friend& me = r.p(i);
        Vertibird& v = craft[i];
        const float dt = std::clamp(float(t.now - last[i]), 0.0f, 0.1f);
        last[i] = t.now;
        me.help.updateCabin(t.now, aboard[i]);
        CabinCrew& crew = me.help.crew();
        v.aboard = aboard[i];
        const bool flies = aboard[i] && crew.flies(), guest = i != 0;
        const float was[3] = {v.pos[0], v.pos[1], v.pos[2]};
        const bool had = v.here;
        f3net::Pose h;
        const int lead = guest ? 0 : crew.pilot() > CabinCrew::kMe ? crew.pilot() - CabinCrew::kFriend : -1;
        VertibirdInput in;
        if (flies) in.forward = 1, in.turn = 0.3f;
        if (flies && v.here) v.update(in, dt, sky);
        else if (lead >= 0 && me.help.friendPlace(lead, h) && h.ride.on && (guest || h.ride.seat == f3net::Ride::kPilot)) v.follow(h.ride.pos, h.ride.yaw, h.ride.flying, h.ride.power, h.ride.tilt, dt, lead);
        else if (!guest) v.update({}, dt, sky);
        if (had && dt > 0) fastest[i] = std::max(fastest[i], std::hypot(v.pos[0] - was[0], v.pos[1] - was[1], v.pos[2] - was[2]) / dt);
        if (!v.here || (guest && !aboard[i])) return;
        const int seat = std::max(0, crew.mine());
        p.ride.on = true, p.ride.flying = v.flying, p.ride.yaw = v.yaw, p.ride.power = v.power, p.ride.tilt = v.tilt;
        std::memcpy(p.ride.pos, v.pos, sizeof v.pos);
        if (!aboard[i]) return;
        v.toWorld(kVertibirdSeats[seat].eye, p.eye);
        p.feetZ = p.eye[2] - 87, p.headYaw = v.yaw + kVertibirdSeats[seat].turn;
        p.ride.seat = seat ? f3net::Ride::kPassenger : f3net::Ride::kPilot;
        if (seat >= 2) moveSeat(p, v, seat, 1);
    };
    // Cada uno ve a los otros dos en su asiento, y el aparato en el mismo sitio (con lo que tarda la red)
    const auto fine = [&](std::string& why) {
        float most = 0;
        for (int q = 0; q < 3; ++q)
            for (int k = 0; k < 2; ++k) {
                f3net::Pose p;
                const int seat = r.p(q).help.crew().seatOf(k);
                if (seat < 0 || !r.p(q).help.friendPose(k, p) || !p.ride.seat) return why = r.p(q).name + " no ve a " + r.p(q).help.friendName(k), false;
                seatFriend(p, craft[q], seat);
                float at[3];
                craft[q].toWorld(kVertibirdSeats[seat].eye, at);
                most = std::max(most, std::hypot(p.eye[0] - at[0], p.eye[1] - at[1], p.eye[2] - at[2]) + 50 * std::fabs(std::remainder(p.headYaw - craft[q].yaw - kVertibirdSeats[seat].turn, 6.2831853f)));
            }
        why = std::to_string(most) + " de error";
        return most < 8;
    };
    const auto seat = [&](Friend& q) { return q.help.crew().mine(); };
    std::string why;
    std::puts("Volando");
    aboard[0] = true, t.run(1), aboard[1] = true, t.run(1.5), aboard[2] = true, t.run(3);
    CHECK(seat(a) == 0 && seat(b) == 1 && seat(c) == 2 && fine(why), "Alice pilota, Bob al lado y Carol detrás: " + why);
    const auto go = [&](const std::string& what, const std::function<void()>& change, const std::function<bool()>& done) {
        for (float& f : fastest) f = 0;
        const float from[2] = {craft[0].pos[0], craft[0].pos[1]};
        change();
        const bool ok = t.until(3, done);
        t.run(4);
        float most = 0;
        for (float f : fastest) most = std::max(most, f);
        const float moved = std::hypot(craft[0].pos[0] - from[0], craft[0].pos[1] - from[1]);
        // A toda marcha van a 1200; un salto al cambiar se vería como mucho más
        CHECK(ok && fine(why) && most < 2600 && moved > 1500, what + ": " + why + ", sin saltos (" + std::to_string(int(most)) + " u/s), y sigue volando");
    };
    const auto pick = [&](Friend& q, const std::string& label) {
        const std::string names[3] = {q.help.friendName(0), q.help.friendName(1), q.help.friendName(2)};
        for (const CabinChoice& x : q.help.crew().choices(names, false))
            if (x.label == label) return q.help.crew().want(x.seat), true;
        std::printf("     no está: %s\n", label.c_str());
        return false;
    };
    go("Alice le da los mandos a Bob", [&] { pick(a, "Give the controls to Bob"); }, [&] { return seat(b) == 0 && seat(a) == 1; });
    b.told.clear();
    pick(c, "Ask Bob for the controls"), t.run(1);
    CHECK(seat(b) == 0 && b.said(help_text::wantsControls("Carol")), "Carol se los pide: " + b.last());
    go("y Bob se los da", [&] { pick(b, "Give the controls to Carol"); }, [&] { return seat(c) == 0 && seat(b) == 2; });
    go("Alice y Bob se cambian el sitio", [&] { pick(b, "Swap seats with Alice"); }, [&] { return seat(b) == 1 && seat(a) == 2; });
    go("Alice los recupera sin preguntar", [&] { pick(a, "Take the controls"); }, [&] { return seat(a) == 0 && seat(c) == 2; });
    go("y se los vuelve a dar a Bob", [&] { pick(a, "Give the controls to Bob"); }, [&] { return seat(b) == 0; });
    aboard[1] = false;
    CHECK(t.until(4, [&] { return seat(a) == 0 && a.help.crew().seatOf(0) < 0; }), "Bob desaparece pilotando: los coge Alice");
    aboard[1] = true;

    std::puts("El armario");
    t.run(2);
    const uint32_t cola = t.form("NukaCola"), ammo = t.form("Ammo10mm");
    const auto has = [&](Friend& q, uint32_t f, uint32_t who) { return q.cs.itemCount(who, f); };
    a.cs.addItem(P, ammo, 200, true);
    const int hers = has(a, ammo, P);
    a.as([&] { a.w->openLocker(); });
    CHECK(a.cs.menus().open() && a.w->refName(kLockerRef) == "Vertibird Locker" && a.cs.itemsOf(kLockerRef).empty(), "Alice lo abre, y empieza vacío");
    a.cs.closeMenu(), t.run(0.3);
    a.cs.removeItem(P, ammo, 120, true), a.cs.addItem(kLockerRef, ammo, 120, true);
    a.told.clear(), b.told.clear();
    b.as([&] { b.w->openLocker(); }), t.run(1.5);
    CHECK(!b.cs.menus().open() && b.said(help_text::kLockerFriends) && a.said(help_text::wantsLocker("Bob")), "Bob no es amigo guardado: no puede. " + a.last());
    a.help.allowItems(true), t.run(0.5);
    b.as([&] { b.w->openLocker(); }), t.run(1.5);
    CHECK(!b.cs.menus().open(), "ni con permiso para coger cosas");
    a.help.allowItems(false), t.run(0.5);
    a.cs.saves.toggleFriend(a.help.friendName(0) == "Bob" ? 0 : 1), t.run(0.5);
    b.as([&] { b.w->openLocker(); });
    CHECK(t.until(3, [&] { return b.cs.menus().open() && has(b, ammo, kLockerRef) == 120; }), "Alice lo guarda como amigo: se abre, y están sus balas");
    c.as([&] { c.w->openLocker(); }), t.run(1.5);
    CHECK(!c.cs.menus().open(), "Carol no lo es, y a ella no");
    const int his = has(b, ammo, P);
    b.help.visit().items().takeFrom(kLockerRef, ammo, 50);
    CHECK(t.until(3, [&] { return has(b, ammo, P) == his + 50 && has(a, ammo, kLockerRef) == 70 && has(b, ammo, kLockerRef) == 70; }), "coge 50: las tiene él, y quedan 70 para todos");
    b.cs.addItem(P, cola, 4, true);
    const int drinks = has(b, cola, P);
    b.cs.removeItem(P, cola, 4, true), b.cs.addItem(kLockerRef, cola, 4, true), b.help.visit().items().putIn(kLockerRef, cola, 4, 1);
    CHECK(t.until(3, [&] { return has(a, cola, kLockerRef) == 4; }) && has(b, cola, P) == drinks - 4, "y deja cuatro botellas");
    b.cs.closeMenu(), t.run(0.5);
    CHECK(has(a, ammo, P) == hers - 120, "a Alice no le ha cambiado nada más");
    b.pause(help_text::kBack), c.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !b.help.visit().away() && !c.help.visit().away(); }), "se van");
    CHECK(has(b, ammo, kLockerRef) == 0 && has(b, cola, kLockerRef) == 0, "el de la partida de Bob es otro");
    std::vector<uint8_t> save;
    a.as([&] { save = a.w->saveGame(); });
    a.cs.addItem(kLockerRef, cola, 9, true);
    std::string err;
    a.as([&] { a.w->loadGame(save, &err); });
    CHECK(has(a, ammo, kLockerRef) == 70 && has(a, cola, kLockerRef) == 4, "y va con la partida guardada " + err);
    for (int i = 0; i < 3; ++i) r.p(i).dress = nullptr, r.p(i).help.close(), std::filesystem::remove(tmp / ("f3quest_cabina_" + std::to_string(i) + ".txt"));
    return 0;
}

// Entrar en la partida de quien va en el Vertibird: directamente sentado
int arriving(const std::string& dir) {
    Room r;
    if (!r.open(dir) || !r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c;
    a.go(t.form("MegatonWorld")), b.go(t.form("Vault101a")), c.go(t.form("Vault101a"));
    t.run(0.5);
    CHECK(r.raise(2), "Alice pone su baliza");
    Vertibird craft;
    a.w->playerSpace(craft.pos);
    craft.here = true, craft.power = 1;
    bool inside = true, pilot = true;
    a.dress = [&](f3net::Pose& p) {
        p.ride.on = true, p.ride.flying = craft.flying, p.ride.power = 1;
        std::memcpy(p.ride.pos, craft.pos, sizeof craft.pos);
        p.ride.seat = !inside ? f3net::Ride::kNone : pilot ? f3net::Ride::kPilot : f3net::Ride::kPassenger;
        if (inside) craft.toWorld(kVertibirdSeats[pilot ? 0 : 1].eye, p.eye), p.feetZ = p.eye[2] - 87;
    };
    bool sits = false;
    double blocked = -1;  // hasta cuándo no se puede sentar
    b.help.visit().takeAboard = [&](const f3net::Pose&) {
        if (blocked == 0) blocked = t.now + 1;
        return sits = t.now >= blocked;
    };
    const auto enter = [&](const std::string& what, bool want) {
        if (!a.help.relay().in()) r.raise(2);  // al irse el último se apaga
        a.told.clear(), sits = false;
        const bool in = r.come(b);
        t.run(6);
        CHECK(in && sits == want, what);
    };
    const auto leave = [&] {
        b.pause(help_text::kBack);
        t.until(8, [&] { return !b.help.visit().away(); });
        b.go(t.form("Vault101a")), t.run(12);
    };
    enter("posado y Alice a los mandos: Bob entra sentado", true), leave();
    pilot = false;
    enter("posado y Alice de pasajera: también", true), leave();
    craft.flying = true, craft.pos[2] += 4000;
    enter("volando: también", true), leave();
    pilot = true, blocked = 0;
    enter("si al llegar aún no se puede, en cuanto se puede", true), leave();
    blocked = -1, craft.flying = false, craft.pos[2] -= 4000, inside = false;
    enter("con Alice fuera, a su lado como siempre", false);
    inside = true, t.run(3);
    CHECK(!sits, "y si ella se sube después, él decide");
    a.dress = nullptr;
    for (int i = 0; i < 3; ++i) r.p(i).help.close();
    return 0;
}

int world(const std::string& dir) {
    Room r;
    if (!r.open(dir) || !r.start()) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c;
    const uint32_t supply = t.form("MegatonCratersideSupply"), cola = t.form("NukaCola");
    a.go(supply), t.run(0.5);
    CHECK(r.raise(2, false), "una baliza con código, para dos: " + a.last());
    const std::string code = a.help.relay().code();
    for (Friend* q : {&b, &c}) {
        q->help.askCode = [code](std::function<void(const std::string&)> done) { done(code); };
        q->pause(help_text::kEnter);
        t.until(10, [&] { return !q->all().empty(); });
        const auto m = q->all();
        if (!m.empty() && q->map(m[0].onMap ? help_text::mark(m[0].name) : help_text::elsewhere(m[0].name))) q->cs.menus().input(MenuInput::Accept), q->cs.menus().input(MenuInput::Accept);
        CHECK(t.until(20, [&] { return q->help.visit().away(); }), q->name + " entra con el código: " + q->last());
    }
    t.until(10, [&] { return b.space() == supply && c.space() == supply; });
    t.run(2);
    for (Friend* q : {&a, &b, &c}) q->help.visit().items();
    CHECK(r.allSee(), "los tres en la tienda");
    auto has = [&](Friend& q, uint32_t f, uint32_t who = P) { return q.cs.itemCount(who, f); };
    auto lies = [&](Friend& q, uint32_t ref) { uint32_t f; int n; float d; return q.w->lying(ref, f, n, d); };
    std::vector<uint32_t> loose, boxes;
    for (uint32_t id : b.w->visitUsables()) {
        if (b.w->mayLend(id)) loose.push_back(id);
        else if (b.w->lendKind(id) == GameWorld::Lend::kBox && !b.w->boxLocked(id) && !b.w->isActor(id)) boxes.push_back(id);
    }
    if (!check(loose.size() > 4 && !boxes.empty(), "hay de todo")) return 1;

    std::puts("Objetos");
    int n = 0;
    for (Friend* q : {&b, &c}) {
        Friend& other = q == &b ? c : b;
        const uint32_t ref = loose[size_t(n++)], form = q->w->refBase(ref);
        const int his = has(*q, form), others = has(other, form);
        q->w->activate(ref);
        CHECK(t.until(2, [&] { return has(*q, form) > his && !lies(a, ref) && !lies(*q, ref) && !lies(other, ref); }) && has(other, form) == others, q->name + " coge uno: lo tiene solo quien lo ha cogido, y desaparece para los tres");
    }
    {
        const uint32_t ref = loose[3], form = b.w->refBase(ref);
        const int before = has(b, form) + has(c, form);
        const int one = [&] { int k = has(b, form); b.w->activate(ref), c.w->activate(ref), t.run(2); return has(b, form) - k; }();
        CHECK(has(b, form) + has(c, form) > before && !lies(b, ref) && !lies(c, ref) && (one > 0) != (has(b, form) + has(c, form) - before - one > 0), "los dos a la vez por lo mismo: se lo queda uno solo");
    }
    b.cs.addItem(P, cola, 3, true);
    b.cs.dropItem(cola, 2);
    auto on = [&](Friend& q) { int all = 0; for (uint32_t id : q.w->visitUsables()) { uint32_t f; int k; float d; if (q.w->lying(id, f, k, d) && f == cola) all += k; } return all; };
    CHECK(t.until(3, [&] { return on(a) >= 2 && on(c) == on(a) && on(b) == on(a); }), "lo que suelta Bob lo ven Alice y Carol");

    std::puts("Un contenedor, los dos a la vez");
    const uint32_t box = boxes[0];
    a.cs.addItem(box, cola, 5, true), t.run(0.3);
    b.w->activate(box), c.w->activate(box);
    CHECK(t.until(3, [&] { return b.cs.menus().open() && c.cs.menus().open() && has(b, cola, box) >= 5 && has(c, cola, box) >= 5; }), "los dos lo tienen abierto");
    {
        const int in = has(a, cola, box);
        b.help.visit().items().takeFrom(box, cola, 2);
        CHECK(t.until(3, [&] { return has(a, cola, box) == in - 2 && has(b, cola, box) == in - 2 && has(c, cola, box) == in - 2; }), "Bob saca dos, y Carol lo ve en el suyo sin cerrarlo: " + std::to_string(has(c, cola, box)) + " de " + std::to_string(in));
        const int mine = has(c, cola);
        c.help.visit().items().putIn(box, cola, 1, 1), t.run(1);
        (void)mine;
        CHECK(has(b, cola, box) == has(a, cola, box) && has(c, cola, box) == has(a, cola, box), "y al revés, los tres siguen igual");
    }
    b.cs.closeMenu(), c.cs.closeMenu(), t.run(1);

    std::puts("Puertas y ordenadores");
    const uint32_t museum = t.form("MuseumAmerican03"), racer = t.form("RedRacer03");
    auto is = [](Friend& q, uint32_t ref, const char* what) { return q.w->refText(ref).find(std::string(" ") + what + " 1") != std::string::npos; };
    a.go(museum);
    CHECK(t.until(10, [&] { return b.space() == museum && c.space() == museum; }), "Alice cambia de sitio y los dos la siguen");
    b.w->cellReady(true), c.w->cellReady(true), t.run(2);
    CHECK(r.allSee(), "y se ven los tres");
    uint32_t door = 0;
    for (const Record* q : r.esm.cellChildren(*r.esm.byFormId(museum))) {
        const Record* base = q->type == fourcc("REFR") ? r.esm.byFormId(a.w->baseOf(q->formId)) : nullptr;
        if (!base || base->type != fourcc("DOOR") || !a.w->enabled(q->formId) || a.w->lockLevel(q->formId) || a.w->hasActivate(q->formId)) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        r.esm.subRecords(*q, subs, scratch);
        if (std::none_of(subs.begin(), subs.end(), [](const SubRecord& x) { return x.type == fourcc("XTEL"); })) { door = q->formId; break; }
    }
    CHECK(door != 0, "una puerta");
    const bool was = is(a, door, "open");
    b.w->activate(door);
    CHECK(t.until(3, [&] { return is(a, door, "open") != was && is(b, door, "open") != was && is(c, door, "open") != was; }), "Bob la abre, y está abierta para los tres");
    c.w->activate(door);
    CHECK(t.until(3, [&] { return is(a, door, "open") == was && is(b, door, "open") == was && is(c, door, "open") == was; }), "Carol la cierra, y para los tres");
    // Cada uno con su pantalla
    constexpr uint32_t kTerm = 0xBAE99;
    (void)racer;
    auto screen = [&](Friend& q) { return q.w->menuOpen() && q.w->menu().kind == MessageBox::kTerminal; };
    const Record* at = r.esm.byFormId(kTerm);
    const Record* cell = at ? r.esm.cellOf(*at) : nullptr;
    if (cell && a.go(cell->formId)) {
        t.until(10, [&] { return b.space() == cell->formId && c.space() == cell->formId; });
        b.w->cellReady(true), c.w->cellReady(true), t.run(2);
        b.cs.setAV(P, av::Science, 100), c.cs.setAV(P, av::Science, 100);
        b.w->activate(kTerm);
        t.until(1, [&] { return b.w->menuOpen(); });
        b.w->terminalDone(kTerm, true), b.cs.closeMenu();
        const bool his = t.until(4, [&] { return screen(b); });
        CHECK(his && !screen(c) && !c.w->menuOpen() && !a.w->menuOpen(), "el ordenador que usa Bob no le sale a Carol");
        c.w->activate(kTerm), t.run(1.5);
        CHECK(screen(b) && screen(c), "y si Carol va al mismo, Bob no pierde el suyo");
    }
    for (Friend* q : {&b, &c}) { while (q->w->menuOpen()) q->as([&] { q->w->pressButton(int(q->w->menu().buttons.size()) - 1); }), t.run(0.3); q->cs.closeMenu(); }
    t.run(1);
    b.pause(help_text::kBack), c.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !b.help.visit().away() && !c.help.visit().away() && !a.help.net().raised(); }), "se van los dos, y la baliza se apaga sola");
    CHECK(b.space() == t.form("MegatonCratersideSupply") && c.space() == b.space(), "cada uno en su partida, donde estaba");
    for (int i = 0; i < 3; ++i) r.p(i).help.close();
    return 0;
}

int fight(const std::string& dir, const std::string& cell) {
    Room r;
    GameData gd;
    std::string err;
    CellScene scene[3];
    CollisionWorld col[3];
    if (!r.open(dir) || !openGameData(r.esm, dir, gd, &err)) return 1;
    for (int i = 0; i < 3; ++i) {
        if (!buildCell(r.esm, gd, cell, scene[i], &err)) return std::puts(err.c_str()), 1;
        col[i].build(scene[i]), placeActorsOnGround(scene[i], col[i]);
    }
    CombatWorld host(r.esm, gd), bobs(r.esm, gd), carols(r.esm, gd);
    CombatWorld* w[3] = {&host, &bobs, &carols};
    for (int i = 0; i < 3; ++i) {
        GameHooks h;
        h.actors = &r.p(i).cs, h.character = &r.p(i).cs, h.combat = w[i];
        r.p(i).w->setHooks(h);
    }
    if (!r.start()) return 1;
    Table& t = *r.t;
    if (!t.a.go(t.form(cell.c_str()))) return 1;
    t.run(0.5);
    CHECK(r.raise(2) && r.come(t.b) && r.come(t.c), "los tres en la misma celda");
    if (!t.b.help.visit().away() || !t.c.help.visit().away()) return 1;
    for (int i = 0; i < 3; ++i) w[i]->setScene(&scene[i], &col[i]);
    t.run(1);
    const uint32_t kBob = CombatWorld::visitorRef(t.a.help.friendName(0) == "Bob" ? 0 : 1), kCarol = CombatWorld::visitorRef(kBob == CombatWorld::visitorRef(0) ? 1 : 0);
    CHECK(host.targetOf(kBob).valid && host.targetOf(kCarol).valid, "el anfitrión tiene a los dos");
    float eye[3];
    t.a.w->playerSpace(eye);
    f3net::Actors frame;
    frame.place = t.a.space();
    host.collectActors(0, eye, frame);
    std::vector<uint32_t> ids;
    for (const auto& x : frame.all)
        if (x.health > 1 && bobs.combatant(x.ref) && carols.combatant(x.ref) && !host.combatant(x.ref)->essential) ids.push_back(x.ref);
    if (!check(ids.size() >= 2, "enemigos en los tres mundos")) return 1;
    for (uint32_t id : ids) host.combatant(id)->restrained = true;
    const uint32_t gun = t.form("Weap10mmPistol"), nade = t.form("WeapGrenadeFrag");
    WeaponStats pistol;
    if (!readWeapon(r.esm, gun, pistol)) return 1;
    host.steadyShots = true;
    // Delante de un enemigo y apuntándole
    auto aim = [&](int i, uint32_t id, float back) {
        const auto* x = host.combatant(id);
        PlayerCombatInput in;
        std::memcpy(in.feet, x->pos, sizeof in.feet);
        in.feet[1] -= back;
        std::memcpy(in.eye, in.feet, sizeof in.eye);
        in.eye[2] += 120;
        std::memcpy(in.muzzle, in.eye, sizeof in.eye);
        in.muzzle[1] += 45, in.muzzle[2] = x->pos[2] + x->height * 0.6f;
        std::memcpy(in.grip, in.muzzle, sizeof in.grip);
        in.weaponPose = true;
        r.p(i).w->setPlayerPos(in.feet, 0);
        w[i]->playerInput(in);
        return in;
    };
    auto shoot = [&](int i, PlayerCombatInput in) {
        in.trigger = 1, w[i]->playerInput(in), t.run(0.1);
        in.trigger = 0, w[i]->playerInput(in);
    };
    for (int i : {1, 2}) {
        r.p(i).cs.addItem(P, gun, 1, true), r.p(i).cs.addItem(P, pistol.ammo, 60, true);
        CHECK(w[i]->equipPlayerWeapon(gun), r.p(i).name + " lleva una pistola");
    }
    const uint32_t id = ids[0];
    host.combatant(id)->grudges.insert(P);
    host.setHealth(id, host.combatant(id)->maxHealth);
    for (int i : {1, 2}) {
        const auto in = aim(i, id, i == 1 ? 115.0f : 140.0f);
        t.run(0.5);
        const float before = host.combatant(id)->health;
        shoot(i, in);
        CHECK(t.until(2, [&] { const float h = host.combatant(id)->health; return h < before && bobs.combatant(id)->health == h && carols.combatant(id)->health == h; }), r.p(i).name + " le da, y está igual de herido para los tres");
    }
    // Cada disparo, a quien le toca
    for (int i : {1, 2}) {
        const uint32_t ref = i == 1 ? kBob : kCarol;
        aim(3 - i, id, 420), t.run(0.3);  // el otro, que no le tape
        aim(i, id, 120), t.run(0.3);
        const float hp[3] = {host.playerHealth(), bobs.playerHealth(), carols.playerHealth()};
        host.fireWeapon(id, gun, ref);
        t.until(1.5, [&] { return w[i]->playerHealth() < hp[i]; });
        std::printf("     salud %.1f %.1f %.1f -> %.1f %.1f %.1f\n", hp[0], hp[1], hp[2], host.playerHealth(), bobs.playerHealth(), carols.playerHealth());
        CHECK(w[i]->playerHealth() < hp[i] && w[3 - i]->playerHealth() == hp[3 - i] && host.playerHealth() == hp[0], "al disparar a " + r.p(i).name + ", solo le duele a " + r.p(i).name);
    }
    // Y a quién eligen: el que está más cerca
    PlayerCombatInput far = aim(0, id, 115);
    far.feet[1] += 700, far.eye[1] += 700, host.playerInput(far);
    aim(1, id, 100), aim(2, id, 300), t.run(0.5);
    const uint32_t first = host.preferVisitor(*host.combatant(id));
    aim(1, id, 300), aim(2, id, 100), t.run(1);
    const uint32_t then = host.preferVisitor(*host.combatant(id));
    CHECK(first == kBob && then == kCarol, "van a por el que tienen más cerca");
    // Con un menú delante, a ese lo dejan; al otro, no
    t.b.cs.openPauseMenu();
    CHECK(t.until(2, [&] { return !host.targetOf(kBob).valid; }) && host.targetOf(kCarol).valid, "Bob abre un menú: a él lo dejan, y a Carol no");
    t.b.cs.closeMenu();
    CHECK(t.until(2, [&] { return host.targetOf(kBob).valid; }), "y vuelve");
    // Una granada de Carol hiere al enemigo, y Bob la ve
    if (nade) {
        const float at[3] = {host.combatant(ids[1])->pos[0], host.combatant(ids[1])->pos[1], host.combatant(ids[1])->pos[2]};
        host.setHealth(ids[1], host.combatant(ids[1])->maxHealth);
        const float before = host.combatant(ids[1])->health;
        f3net::Fight e;
        e.type = f3net::Fight::Throw, e.place = frame.place, e.weapon = nade, e.amount = 1;
        t.c.cs.addItem(P, nade, 2, true);
        auto in = aim(2, ids[1], 260);
        CHECK(carols.equipPlayerWeapon(nade), "Carol coge una granada");
        t.run(0.6);
        in.muzzle[2] += 40;
        in.trigger = 1, carols.playerInput(in), t.run(0.5);
        in.trigger = 0, carols.playerInput(in);
        CHECK(t.until(8, [&] { return host.combatant(ids[1])->health < before; }), "la tira y le hace daño");
        CHECK(t.until(2, [&] { return bobs.combatant(ids[1])->health == host.combatant(ids[1])->health && carols.combatant(ids[1])->health == host.combatant(ids[1])->health; }), "igual para los tres");
        (void)at;
        carols.equipPlayerWeapon(gun);
    }
    // La muerte: para los tres, y la experiencia para los tres
    host.setHealth(id, 1);
    const double xp[3] = {Table::xp(t.a), Table::xp(t.b), Table::xp(t.c)};
    const auto in = aim(1, id, 115);
    aim(2, id, 400), t.run(0.6);
    shoot(1, in);
    auto dead = [&](CombatWorld* x) { return x->combatant(id)->state == Combatant::kDead; };
    CHECK(t.until(3, [&] { return dead(&host) && dead(&bobs) && dead(&carols); }), "Bob lo mata, y está muerto para los tres");
    t.run(1);
    std::printf("     experiencia: %+.0f, %+.0f y %+.0f\n", Table::xp(t.a) - xp[0], Table::xp(t.b) - xp[1], Table::xp(t.c) - xp[2]);
    CHECK(Table::xp(t.b) > xp[1] && Table::xp(t.c) > xp[2] && Table::xp(t.a) > xp[0], "y les cuenta a los tres");
    // Se va uno: el otro sigue peleando
    t.b.pause(help_text::kBack);
    CHECK(t.until(5, [&] { return !t.b.help.visit().away(); }) && (t.run(1), !host.targetOf(kBob).valid) && host.targetOf(kCarol).valid, "Bob se va: ya no es un blanco, y Carol sí");
    uint32_t next = 0;  // otro que siga vivo
    for (uint32_t x : ids) if (const auto* e = host.combatant(x); e->state != Combatant::kDead && e->state != Combatant::kDown) next = x;
    if (!check(next != 0, "queda alguno vivo")) return 1;
    const auto last = aim(2, next, 115);
    t.run(0.6);
    const float before = host.combatant(next)->health;
    shoot(2, last);
    std::printf("     munición %d, enemigo a %.0f, estado %d\n", t.c.cs.itemCount(P, pistol.ammo), std::hypot(host.combatant(next)->pos[0] - last.feet[0], host.combatant(next)->pos[1] - last.feet[1]), int(host.combatant(next)->state));
    CHECK(t.until(2, [&] { return host.combatant(next)->health < before; }), "y sigue haciendo daño");
    for (int i = 0; i < 3; ++i) r.p(i).help.close();
    return 0;
}

int local(const std::string& dir) {
    Room r;
    if (!r.open(dir) || !r.start(false)) return 1;
    Table& t = *r.t;
    Friend &a = t.a, &b = t.b, &c = t.c;
    a.go(t.form("MegatonWorld")), t.run(0.5);
    auto come = [&](Friend& q) {
        if (q.all().empty()) q.pause(help_text::kDetect);
        if (!t.until(6, [&] { return !q.all().empty() && q.help.net().found()[0].beacon.door; })) return false;
        const auto m = q.all();
        if (!q.map(m[0].onMap ? help_text::mark(m[0].name) : help_text::elsewhere(m[0].name))) return false;
        q.cs.menus().input(MenuInput::Accept), q.cs.menus().input(MenuInput::Accept);
        return t.until(15, [&] { return q.help.visit().away() && a.said(help_text::here(q.name)); });
    };
    a.guests = 2;
    a.pause(help_text::kSend), t.run(1);
    CHECK(a.help.net().raised() && a.help.guests() == 2, "sin internet, para dos");
    CHECK(come(b), "Bob, por la red local: " + b.last());
    CHECK(come(c), "Carol también: " + c.last());
    r.shift(b, 300, 0), r.shift(c, 0, 300), t.run(1.5);
    CHECK(r.allSee(), "se ven los tres");
    b.pause(help_text::kBack);
    CHECK(t.until(6, [&] { return a.said(help_text::left("Bob")); }) && c.help.visit().away() && a.help.net().raised(), "se va Bob y sigue Carol");
    a.told.clear(), t.run(12);
    CHECK(come(b), "Bob vuelve: " + b.last());
    r.shift(b, 300, 0), t.run(1.5);
    CHECK(r.allSee(), "y se ven");
    a.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !b.help.visit().away() && !c.help.visit().away() && !a.help.busy(); }), "y a casa los dos");
    for (int i = 0; i < 3; ++i) r.p(i).help.close();
    return 0;
}

// Una partida de verdad contra el servidor que se diga: para probar con otra versión del juego como invitada
int hosting(const std::string& dir, const std::string& server, const std::string& name, double most, bool two) {
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) return 1;
    auto fnv = [](uint32_t h, const std::string& s) {  // como dataPrint (main.cpp)
        for (char ch : s) h = (h ^ uint8_t(std::tolower(uint8_t(ch)))) * 16777619u;
        return h;
    };
    uint32_t data = fnv(2166136261u, std::to_string(esm.records().size()));
    for (const std::string& p : esm.plugins()) data = fnv(data, p);
    Friend me(esm, db, name);
    if (!me.as([&] { return me.start(); })) return 1;
    me.baptize(), me.go(esm.byEditorId("MegatonWorld")->formId);
    Beacons::Config k;
    k.port = 0, k.broadcast = false, k.data = data ? data : 1;
    me.help.setup(k, "3.3");
    me.help.online(makeWebPipe(), server, f3net::makeDatagrams(), makeWebPipe(), f3net::kStunHost, nullptr, {makeWebPipe(), f3net::makeDatagrams()}, {makeWebPipe(), f3net::makeDatagrams()});
    me.help.attach(me.cs);
    me.guests = two ? 2 : 1;
    size_t told = 0, both = 0;
    const double from = seconds();
    bool sent = false;
    for (double last = from, now; (now = seconds()) < from + most; last = now) {
        nap(12);
        me.step(now, float(std::min(now - last, 0.1)));
        if (!sent && now > from + 1) sent = me.pause(help_text::kSendPublic);
        for (; told < me.told.size(); ++told) std::printf("[%.1f] %s\n", now - from, me.told[told].c_str()), std::fflush(stdout);
        both += !me.help.friendName(0).empty() && !me.help.friendName(1).empty();
    }
    std::printf("con los dos a la vez: %zu vueltas\n", both);
    me.help.close(), nap(300);
    return 0;
}

}  // namespace

#include "f3campana.h"

int tresCommand(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // si se cae, que se vea hasta dónde ha llegado
    const std::string mode = argc > 3 ? argv[3] : "";
    int bad = 2;
    if (mode == "salas" && argc > 4) bad = rooms(argv[4]);
    if (mode == "cuatro" && argc > 4) bad = four(argv[4]);
    if (mode == "campana" && argc > 4) bad = campaign(argv[4]);
    if (mode == "betty" && argc > 4) bad = argc > 5 ? bettyFight(argv[4]) : betty(argv[4]);
    if (mode == "fuera" && argc > 4) bad = outside(argv[4]);
    if (mode == "mundo" && argc > 4) bad = world(argv[4]);
    if (mode == "pelea" && argc > 5) bad = fight(argv[4], argv[5]);
    if (mode == "vertibird" && argc > 4) bad = flight(argv[4]);
    if (mode == "entrar" && argc > 4) bad = arriving(argv[4]);
    if (mode == "cabina" && argc > 4) bad = cabin(argv[4]);
    if (mode == "local" && argc > 4) bad = local(argv[4]);
    if (mode == "anfitrion" && argc > 7) return hosting(argv[4], argv[5], argv[6], std::atof(argv[7]), argc < 9);
    if (bad == 2) return 2;
    std::printf(failures || bad ? "%d fallos\n" : "todo bien\n", failures);
    return failures || bad ? 1 : 0;
}
