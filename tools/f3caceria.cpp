// f3info caceria <Data>: las cacerías de fin de semana (world/hunt.h): qué días hay, dónde, qué pasa con el behemoth de siempre y con
// uno nuevo, los acompañantes, el premio, guardar y cargar, y lo que ve un invitado.
// f3info caceria <Data> sitios: puntos de la malla de andar para los acompañantes
#include <array>

#include "coop_friends.h"
#include "net/scene.h"
#include "world/compass.h"
#include "world/hunt.h"
#include "world/navmesh.h"
#include "world/whale.h"

namespace {

uint32_t cellOf(GameWorld& w, int site, float pos[3]) {
    w.refPos(huntSite(site).ref, pos);
    return w.refCell(huntSite(site).ref);
}

int spots(Table& t, const EsmFile& esm) {
    NavWorld nav(esm);
    for (int i = 0; i < kHuntSites; ++i) {
        float at[3];
        const uint32_t cell = cellOf(*t.a.w, i, at);
        const auto from = nav.locate({cell}, at, 400);
        std::printf("%s: celda %08X, malla a %.0f\n", huntSite(i).name, cell, from ? from.off : -1);
        int found = 0;
        for (uint32_t seed = 1; from && seed < 400 && found < 3; ++seed) {
            NavPoint p;
            if (!nav.randomNear({cell}, at, 900, seed * 7919, p, 0)) continue;
            static std::vector<NavPoint> taken;
            if (!found) taken.clear();
            auto near = [&](const float* q, float d) { return std::hypot(p[0] - q[0], p[1] - q[1]) < d; };
            if (near(at, 300) || std::fabs(p[2] - at[2]) > 250 || std::any_of(taken.begin(), taken.end(), [&](const NavPoint& q) { return near(q.data(), 200); })) continue;
            std::vector<NavPoint> way;
            bool whole = false;
            if (!nav.path(nav.locate({cell}, p.data(), 50), from, way, whole) || !whole) continue;
            taken.push_back(p), ++found;
            std::printf("    {%.0f, %.0f, %.0f}\n", p[0], p[1], p[2]);
        }
    }
    return 0;
}

std::tm day(int y, int m, int d) {
    std::tm t{};
    t.tm_year = y - 1900, t.tm_mon = m - 1, t.tm_mday = d;
    return t;
}

}  // namespace

int caceriaCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) return std::printf("%s\n", err.c_str()), 1;
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start()) return 1;
    if (argc > 3) return spots(t, esm);

    std::puts("Qué días");
    const int first = HuntClock::weekendOf(day(2027, 1, 8));
    CHECK(first > 0 && HuntClock::weekendOf(day(2027, 1, 9)) == first && HuntClock::weekendOf(day(2027, 1, 10)) == first, "viernes, sábado y domingo, la misma");
    CHECK(!HuntClock::weekendOf(day(2027, 1, 7)) && !HuntClock::weekendOf(day(2027, 1, 11)) && !HuntClock::weekendOf(day(2028, 2, 29)), "jueves, lunes y un martes bisiesto, no");
    CHECK(HuntClock::weekendOf(day(2027, 1, 15)) == first + 1 && HuntClock::weekendOf(day(2028, 3, 3)) == first + 60, "a la siguiente, otra");
    HuntClock clock;
    clock.cycle();
    const int forced = clock.weekend(0);
    clock.cycle();
    CHECK(forced && !clock.weekend(0), "a mano se enciende y se apaga");

    struct Dead : CombatHooks {
        std::set<uint32_t> dead;
        bool isDead(uint32_t r) override { return dead.count(r) > 0; }
    } ca, cb;
    auto hook = [&](Friend& p, Dead& c) {
        GameHooks h;
        h.actors = &p.cs, h.character = &p.cs, h.combat = &c;
        p.w->setHooks(h);
    };
    hook(a, ca), hook(b, cb);
    auto calm = [&](double s) { t.run(s); };
    auto box = [&](Friend& p) { return p.w->menuOpen() && p.w->menu().title == hunt_text::kTitle; };
    auto marked = [&](Friend& p) {
        int n = 0;
        for (const auto& m : p.w->friendMarks(true)) n += m.hunt && m.onMap && m.name == hunt_text::kTitle;
        return n;
    };
    auto caps = [&](uint32_t ref) { return a.cs.itemCount(ref, 0xF); };
    const uint32_t shop = t.form("MegatonCratersideSupply");

    std::puts("El de siempre");
    a.picks = false;  // los avisos los cierra la prueba
    int week = kHuntSites * 600;  // toca Evergreen Mills
    a.w->huntWeekend = week;
    calm(6);
    CHECK(!a.w->hunt().on() && !box(a), "bajo techo no empieza");
    a.go(kWasteland), a.w->cellReady(true);
    t.until(6, [&] { return box(a); });
    CHECK(box(a) && a.w->hunt().site == 0 && !a.w->hunt().fresh && a.w->hunt().ref == huntSite(0).ref, "al salir al Yermo se avisa: " + a.w->menu().text.substr(0, 70));
    if (a.w->menuOpen()) a.w->pressButton(0);
    calm(6);
    CHECK(!box(a) && marked(a) == 1, "una vez, y está en el mapa");
    {
        Compass comp;
        int n = 0;
        for (const CompassMark& m : comp.update(0.1f, *a.w, &a.cs, nullptr).marks) n += m.kind == CompassMark::kMine;
        CHECK(n == 1, "y en la brújula");
    }
    const int before = caps(huntSite(0).ref);
    ca.dead.insert(huntSite(0).ref);
    calm(2);
    CHECK(!a.w->hunt().on() && !marked(a) && a.shownText == hunt_text::kDone && caps(huntSite(0).ref) == before + Hunt::kCaps, "al matarlo se acaba, y lleva las chapas: " + std::to_string(caps(huntSite(0).ref) - before));
    calm(4);
    CHECK(!a.w->hunt().on(), "ese fin de semana ya no hay otra");

    std::puts("Otro, donde ya no queda ninguno");
    week += kHuntSites, a.w->huntWeekend = week;
    calm(6);
    const uint32_t fresh = a.w->hunt().ref;
    CHECK(a.w->hunt().fresh && a.w->hunt().site == 0 && fresh != huntSite(0).ref && a.w->enabled(fresh), "ha llegado otro al mismo sitio");
    if (box(a)) a.w->pressButton(0);
    float p[3], q[3];
    a.w->refPos(fresh, p), a.w->refPos(huntSite(0).ref, q);
    CHECK(std::hypot(p[0] - q[0], p[1] - q[1]) < 1 && a.w->hunt().mates.empty(), "justo allí, y jugando solo no trae compañía");
    const auto save = a.save();
    a.w->huntWeekend = 0;
    CHECK(a.as([&] { return a.w->loadGame(save, &err); }) && a.w->hunt().ref == fresh && a.w->hunt().told && a.w->enabled(fresh), "se guarda con la partida " + err);
    a.w->cellReady(true);
    a.told.clear();
    calm(3);
    CHECK(!a.w->hunt().on() && !a.w->enabled(fresh) && a.shownText == hunt_text::kOver, "pasado el domingo se va");

    std::puts("Lo que no se señala");
    ca.dead.clear();
    for (int i = 0; i < kHuntSites; ++i) {
        a.w->huntWeekend = ++week;
        calm(6);
        if (box(a)) a.w->pressButton(0);
        const int s = a.w->hunt().site;
        std::printf("    toca %s: %s\n", huntSite(week % kHuntSites).name, s < 0 ? "nada" : huntSite(s).name);
        CHECK(s == 0 || s == 1, "solo los que están de verdad desde el principio");
    }
    a.w->huntWeekend = 0, calm(3);

    std::puts("Con un amigo");
    for (int i = 0; i < kHuntSites; ++i) ca.dead.insert(huntSite(i).ref);
    b.as([&] { return b.go(shop); });
    t.run(1);
    t.stride = 0.1, t.napMs = 1;
    CHECK(t.offer() && t.travel() && t.until(8, [&] { return t.away() && b.w->visiting(); }), "Bob va con Alice");
    b.picks = false;
    t.until(5, [&] { return a.help.visit().guestHere() && b.space() == a.space(); });
    b.w->cellReady(true);
    week = (week / kHuntSites + 2) * kHuntSites + 1;
    a.w->huntWeekend = week;
    CHECK(t.until(8, [&] { return a.w->hunt().on() && b.w->hunt().on(); }) && a.w->hunt().site == 1 && a.w->hunt().ref == b.w->hunt().ref, "empieza para los dos, en Takoma Park");
    CHECK(t.until(8, [&] { return box(a) && box(b); }), "se lo dice a los dos");
    if (box(a)) a.w->pressButton(0);
    if (box(b)) b.w->pressButton(0);
    CHECK(marked(a) == 1 && marked(b) == 1, "y los dos lo tienen en el mapa");
    t.until(5, [&] { return !a.w->hunt().mates.empty(); });
    CHECK(a.w->hunt().mates.size() == 1, "con un supermutante más por el invitado");
    const uint32_t big = a.w->hunt().ref;
    a.told.clear(), b.told.clear();
    ca.dead.insert(big);
    CHECK(t.until(5, [&] { return a.shownText == hunt_text::kDone && b.shownText == hunt_text::kDone; }) && !marked(a) && !marked(b), "se acaba para los dos");
    CHECK(caps(big) >= 2 * Hunt::kCaps, "con chapas para los dos: " + std::to_string(caps(big)));
    b.pause(help_text::kBack);
    CHECK(t.until(8, [&] { return !t.away(); }) && !b.w->hunt().on() && !b.w->hunt().weekend, "y en la partida de Bob no queda nada");

    std::puts("Los cinco sitios");
    t.stride = 0.1;
    for (int i = 0; i < kHuntSites; ++i) {
        a.w->huntWeekend = (week / kHuntSites + 3 + i) * kHuntSites + i;
        calm(6);
        if (box(a)) a.w->pressButton(0);
        CHECK(a.w->hunt().site == i && a.w->hunt().fresh && marked(a) == 1, std::string(huntSite(i).name) + ", con su marca");
    }
    NavWorld nav(esm);
    int off = 0;
    for (int i = 0; i < kHuntSites; ++i) {
        float at[3];
        const uint32_t cell = cellOf(*a.w, i, at);
        for (const auto& m : huntSite(i).mates) off += !nav.locate({cell}, m, 60);
    }
    CHECK(!off, "los acompañantes, en la malla de andar: " + std::to_string(off) + " fuera");
    // Al llegar allí se monta con su celda, como cualquiera que haya puesto un guion
    a.w->huntWeekend = 0, calm(4);
    a.w->huntWeekend = (week / kHuntSites + 20) * kHuntSites;
    calm(6);
    if (box(a)) a.w->pressButton(0);
    float at[3];
    a.w->refPos(a.w->hunt().ref, at);
    a.w->setPlayerPos(at, 0);
    a.arrived.clear();
    calm(0.3);
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) a.as([&] { return a.w->exteriorCellShown(f3::cellCoord(at[0]) + x, f3::cellCoord(at[1]) + y), true; });
    CHECK(a.w->hunt().on() && a.arrived.count(a.w->hunt().ref) == 1, "al llegar, está");
    a.w->huntWeekend = 0;
    calm(4);
    CHECK(a.w->hunt().on(), "si se acaba el domingo con él delante, no se esfuma");
    a.help.close(), b.help.close();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
