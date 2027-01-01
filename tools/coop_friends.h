// Alice, Bob y Carol: tres partidas con sus balizas y sus visitas, para f3visita.cpp y f3internet.cpp
#pragma once
#include "coop_player.h"
#include <random>

#include "net/udp.h"
#include "world/facegen.h"

// Primero la condición y luego el texto, que suele ser lo último que se ha dicho
#define CHECK(cond, what) do { const bool ok_ = (cond); check(ok_, what); } while (0)

namespace {

// Las caras son de todo el programa (FaceState): cada uno, con las suyas mientras le toca
struct Friend : Player {
    std::string faces;
    f3net::Pose pose;
    bool on = true, ready = true;
    int besides = 0, aboards = 0;
    std::function<void(f3net::Pose&)> dress;   // la postura, si no es la de estar de pie en su sitio
    std::vector<uint8_t> home;   // la partida propia al irse
    std::vector<uint8_t> kept;   // la última que se ha guardado sola
    int keeps = 0;
    std::vector<uint8_t> hero;   // el personaje del online, como lo guardan las gafas
    bool traveler = false;       // con qué personaje viaja: el de su partida, o el del online
    bool picks = true;           // contesta él a la pregunta
    int asked = 0;
    int pick = 0;                // cuál elige al entrar en una campaña
    std::vector<std::string> heroes;  // y entre quiénes
    Friend(const EsmFile& e, const QuestDb& db, const std::string& who) : Player(e, db, who) {
        cs.saves.save = [](const std::string&) {};  // que la línea exista
        help.visit().keep = [this](const std::vector<uint8_t>& mine) {
            if (help.visit().calling()) home = mine;
            kept = mine, ++keeps;
        };
        help.visit().hero = [this] { return hero; };
        help.visit().keepHero = [this](const std::vector<uint8_t>& h) { hero = h; };
        help.visit().beside = [this](const f3net::Pose& h) {
            const float at[3] = {h.eye[0] + 90, h.eye[1], h.feetZ};
            w->setPlayerPos(at, 0), ++besides;
        };
        help.visit().takeAboard = [this](const f3net::Pose&) { return ++aboards, true; };
    }
    template <class F>
    auto as(F f) {
        FaceState::get().load(faces);
        struct Back { Friend& me; ~Back() { me.faces = FaceState::get().save(); } } back{*this};
        return f();
    }
    void step(double now, float dt) {
        if (!on) return;
        as([&] {
            tick(dt);
            if (picks && !askedHowMany() && w->menuOpen() && !w->hookMenuOpen() && w->menu().id == GameWorld::kAsk) {
                ++asked;
                const bool hero = w->menu().text.compare(0, 24, help_text::whichHero(""), 0, 24) == 0;
                if (hero) heroes = w->menu().buttons;
                w->pressButton(hero ? pick : traveler ? 1 : 0);
            }
            float at[3];
            pose = {};
            pose.place = w->playerSpace(at);
            pose.eye[0] = at[0], pose.eye[1] = at[1], pose.eye[2] = at[2] + 120, pose.feetZ = at[2];
            pose.onGround = true;
            if (dress) dress(pose);
            help.update(now, w.get(), ready, &pose);
        });
    }
    std::vector<uint8_t> save() { return as([&] { return w->saveGame(); }); }
    bool sees(const Friend& o) const {
        f3net::Pose p;
        return help.visit().friendPose(p) && std::hypot(p.eye[0] - o.pose.eye[0], p.eye[1] - o.pose.eye[1]) < 5;
    }
    uint32_t space() { float at[3]; return w->playerSpace(at); }
    bool line(const std::string& text) {
        cs.openPauseMenu();
        bool any = false;
        for (const MenuLine& l : cs.menus().screen().lines) any = any || l.text == text;
        cs.closeMenu();
        return any;
    }
    // Abrir el mapa del mundo y elegir esa línea
    bool map(const std::string& row) {
        CharacterMenus& m = cs.menus();
        w->openPipBoy();
        for (int i = 0; i < 4 && m.pipState().tab != PipState::kData; ++i) m.input(MenuInput::NextTab);
        for (int i = 0; i < 6 && m.pipState().sub != PipState::kWorldMap; ++i) m.input(MenuInput::Right);
        for (int i = 0; i < 90; ++i) {
            const MenuScreen s = m.screen();
            if (s.selected >= 0 && s.lines[size_t(s.selected)].text == row) return true;
            m.input(MenuInput::Down);
        }
        cs.closeMenu();
        return false;
    }
    std::string last() const { return told.empty() ? "" : told.back(); }
};

// Un puente entre un invitado y la puerta de una partida, por una mala red
struct Bridge {
    f3net::Udp in, out;  // in: a donde llama el invitado; out: con quien habla el anfitrión
    f3net::Address host, guest;
    std::mt19937 rng{5};
    struct Fly { double at; bool up; std::vector<uint8_t> data; };
    std::vector<Fly> fly;
    double loss = 0.1, copies = 0.05, delay = 0.02, jitter = 0.06;
    bool open(uint16_t door) {
        in.close(), out.close(), fly.clear();
        return f3net::Address::parse("127.0.0.1:" + std::to_string(door), host) && in.open(0, nullptr) && out.open(0, nullptr);
    }
    f3net::Address at() const {
        f3net::Address a;
        f3net::Address::parse("127.0.0.1:" + std::to_string(in.port()), a);
        return a;
    }
    void step(double now) {
        std::uniform_real_distribution<double> u(0, 1);
        for (f3net::Udp* s : {&in, &out}) {
            if (!s->isOpen()) return;
            uint8_t buf[f3net::kMaxPacket + 1];
            size_t n = 0;
            f3net::Address from;
            int e = 0;
            for (f3net::Udp::Got r; (r = s->receive(buf, sizeof buf, n, from, &e)) != f3net::Udp::Got::kNothing && r != f3net::Udp::Got::kBroken;) {
                if (r == f3net::Udp::Got::kSkip) continue;
                if (s == &in) guest = from;
                for (int k = u(rng) < copies ? 2 : 1; k > 0; --k)
                    if (u(rng) >= loss) fly.push_back({now + delay + jitter * u(rng), s == &in, {buf, buf + n}});
            }
        }
        for (size_t i = 0; i < fly.size();) {
            if (fly[i].at > now) { ++i; continue; }
            if (fly[i].up) out.send(host, fly[i].data);
            else in.send(guest, fly[i].data);
            fly.erase(fly.begin() + long(i));
        }
    }
};

// Alice, Bob y Carol, cada uno con su partida, y el tiempo que pasa para todos. Con four, también Dave
struct Table {
    const EsmFile& esm;
    Friend a, b, c;
    std::unique_ptr<Friend> d;
    std::vector<Friend*> all() { return d ? std::vector<Friend*>{&a, &b, &c, d.get()} : std::vector<Friend*>{&a, &b, &c}; }
    double now = 100;
    int napMs = 1;                       // por cada vuelta
    double stride = 0.05;                // s de juego en cada vuelta: más, para que pasen minutos sin que haga falta mirar
    std::function<void(double)> before;  // antes de cada vuelta
    Table(const EsmFile& e, const QuestDb& db, bool four = false) : esm(e), a(e, db, "Alice"), b(e, db, "Bob"), c(e, db, "Carol"), d(four ? std::make_unique<Friend>(e, db, "Dave") : nullptr) {}
    bool start() {
        for (Friend* p : all()) {
            if (!p->as([&] { return p->start(); })) { std::puts("no empieza la partida"); return false; }
            p->baptize();
            p->cs.equipItem(P, form("PipBoy"), true, true);
        }
        const uint16_t pa = freePort();
        auto config = [&](uint16_t port) {
            Beacons::Config k;
            k.port = port, k.address = "127.0.0.1:" + std::to_string(pa), k.broadcast = false, k.data = 77;
            return k;
        };
        a.help.setup(config(pa), "0.9"), b.help.setup(config(0), "0.9"), c.help.setup(config(0), "0.9");
        if (d) d->help.setup(config(0), "0.9");
        return true;
    }
    uint32_t form(const char* edid) const {
        const Record* r = esm.byEditorId(edid);
        if (!r) std::printf("  no está %s\n", edid);
        return r ? r->formId : 0u;
    }
    void run(double time) {
        for (double end = now + time; now < end; now += stride) {
            if (before) before(now);
            for (Friend* p : all()) p->step(now, float(stride));
            nap(napMs);
        }
    }
    bool until(double time, const std::function<bool()>& f) {
        const double from = now;
        while (now < from + time && !f()) run(0.05);
        return f();
    }
    static double xp(Friend& p) { return p.cs.getAV(P, av::XP); }
    bool away() const { return b.help.visit().away(); }
    bool offer() {  // Alice pide ayuda y Bob la encuentra
        if (!a.help.net().raised()) {
            until(20, [&] { return b.all().empty() && !b.help.net().scanning(); });  // que se haya apagado la de antes
            a.pause(help_text::kSend);
        }
        if (b.all().empty()) b.pause(help_text::kDetect);
        return until(5, [&] { return !b.all().empty() && b.help.net().found()[0].beacon.door; });
    }
    bool travel() {
        const auto m = b.all();
        if (m.empty() || !b.map(m[0].onMap ? help_text::mark(m[0].name) : help_text::elsewhere(m[0].name))) return false;
        b.cs.menus().input(MenuInput::Accept), b.cs.menus().input(MenuInput::Accept);
        return true;
    }
};

}  // namespace
