// f3info brujula <carpeta Data> <salida> [partida en la calle.sav]: la brújula del visor (world/compass.h). Comprueba con
// números el rumbo, el norte de los interiores (contra sus puertas a la calle) y dónde cae cada marca, y la pinta en
// <salida>\*.png: sola y en su sitio de la vista. Aquí solo hay EditorID.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "preview.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/compass.h"
#include "world/game_world.h"

using namespace f3;

namespace {
constexpr uint32_t P = CharacterSystem::kPlayerRef;
constexpr float kPi = 3.14159265f;
struct Quiet : GameView {
    void log(const std::string&) override {}
};

// Pinta los cuadros en un lienzo RGB; at pasa de unidades del menú a píxeles (paso igual en x e y)
struct Plotter {
    int w, h;
    std::vector<uint8_t> rgb;
    Plotter(int w_, int h_) : w(w_), h(h_), rgb(size_t(w_) * size_t(h_) * 3, 18) {}
    // Para cada píxel, inverse da el punto del menú que cae en él (false: ninguno)
    template <class F> void draw(const CompassView& v, const std::vector<CompassQuad>& quads, F inverse) {
        const Image& a = v.atlas();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float mx, my;
                if (!inverse(float(x) + 0.5f, float(y) + 0.5f, mx, my)) continue;
                for (const CompassQuad& q : quads) {
                    if (mx < q.x || my < q.y || mx >= q.x + q.w || my >= q.y + q.h) continue;
                    const float u = (q.u0 + (q.u1 - q.u0) * (mx - q.x) / q.w) * float(a.width) - 0.5f;
                    const float t = (q.v0 + (q.v1 - q.v0) * (my - q.y) / q.h) * float(a.height) - 0.5f;
                    const int x0 = int(std::floor(u)), y0 = int(std::floor(t));
                    float c[4] = {0, 0, 0, 0};
                    for (int j = 0; j < 2; ++j)
                        for (int i = 0; i < 2; ++i) {
                            const float k = (i ? u - float(x0) : 1 - u + float(x0)) * (j ? t - float(y0) : 1 - t + float(y0));
                            const uint8_t* p = &a.rgba[(size_t(std::clamp(y0 + j, 0, a.height - 1)) * size_t(a.width) + size_t(std::clamp(x0 + i, 0, a.width - 1))) * 4];
                            for (int n = 0; n < 4; ++n) c[n] += k * float(p[n]);
                        }
                    const float* tint = q.alt ? CompassView::kAlt : CompassView::kMain;
                    const float al = c[3] / 255 * q.alpha * kCompass.alpha;
                    uint8_t* o = &rgb[(size_t(y) * size_t(w) + size_t(x)) * 3];
                    for (int n = 0; n < 3; ++n) o[n] = uint8_t(float(o[n]) * (1 - al) + c[n] * tint[n] / 255 * al);
                }
            }
    }
};
}  // namespace

int brujulaCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string dir = argv[2], out = argv[3];
    std::string err;
    EsmFile esm;
    QuestDb db;
    GameData gd;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (const char* n : {"Misc", "Textures", "Meshes"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/Fallout - " + n + ".bsa", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        gd.addArchive(std::move(a));
    }
    std::filesystem::create_directories(out);
    int bad = 0;
    auto check = [&](const std::string& what, bool ok) {
        std::printf("%-4s %s\n", ok ? "OK" : "MAL", what.c_str());
        bad += !ok;
    };
    CompassView view(gd);
    check("se lee del menú del juego", view.load(&err));
    if (!err.empty()) { std::printf("     %s\n", err.c_str()); return 1; }
    std::vector<CompassQuad> q;
    const float zero[3] = {0, 0, 0};

    auto alone = [&](const std::string& name) {
        Plotter p(CompassView::kW * 3, CompassView::kH * 3);
        p.draw(view, q, [](float x, float y, float& mx, float& my) { mx = x / 3, my = y / 3; return true; });
        writePng(out + "/" + name + ".png", p.w, p.h, p.rgb);
    };
    // En la vista: 96° × 90° a 14 píxeles por grado en el centro, con el recuadro de ±29° × ±27° y una cruz en el centro
    auto inView = [&](const std::string& name) {
        constexpr int W = 1782, H = 1604;
        const float f = 14 * 180 / kPi;
        Plotter p(W, H);
        float m[16];
        compassToHead(m);
        auto dot = [&](float a, float b) {
            const int x = int(W / 2 + f * std::tan(a * kPi / 180)), y = int(H / 2 - f * std::tan(b * kPi / 180));
            if (x >= 0 && y >= 0 && x < W && y < H) std::fill_n(&p.rgb[(size_t(y) * W + size_t(x)) * 3], 3, uint8_t(110));
        };
        for (float t = -1; t <= 1; t += 0.001f) dot(29 * t, 27), dot(29 * t, -27), dot(29, 27 * t), dot(-29, 27 * t), dot(t, 0), dot(0, t);
        p.draw(view, q, [&](float x, float y, float& mx, float& my) {
            // Rayo del ojo contra el plano: m0·x + m1·y - d·k = -m3
            const float d[3] = {(x - W / 2) / f, (H / 2 - y) / f, -1};
            const float n[3] = {m[8], m[9], m[10]}, o[3] = {m[12], m[13], m[14]};
            const float k = (n[0] * o[0] + n[1] * o[1] + n[2] * o[2]) / (n[0] * d[0] + n[1] * d[1] + n[2] * d[2]);
            const float u2 = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
            mx = my = 0;
            for (int i = 0; i < 3; ++i) mx += (d[i] * k - o[i]) * m[i] / u2, my += (d[i] * k - o[i]) * m[4 + i] / u2;
            return k > 0;
        });
        writePng(out + "/" + name + ".png", W, H, p.rgb);
    };
    // Rumbo que enseña la tira justo encima de la flecha
    auto shownHeading = [&]() {
        for (size_t i = 1; i < q.size() && i < 3; ++i)
            if (view.centre() >= q[i].x && view.centre() < q[i].x + q[i].w) return (q[i].u0 + (q[i].u1 - q[i].u0) * (view.centre() - q[i].x) / q[i].w) * 360;
        return -1.0f;
    };

    // --- Rumbo
    {
        static const char* const kNames[8] = {"N", "NE", "E", "SE", "S", "SO", "O", "NO"};
        CompassInfo c;
        c.shown = true;
        float worst = 0;
        for (int i = 0; i < 72; ++i) {
            const float yaw = float(i) * 5 * kPi / 180;
            view.build(c, zero, yaw, q);
            worst = std::max(worst, std::fabs(std::remainder(shownHeading() - float(i) * 5, 360.0f)));
            float width = 0;
            for (size_t k = 1; k < q.size(); ++k) width += q[k].w;
            if (std::fabs(width - 345) > 0.01f) worst = 999;
            if (i % 9 == 0) alone(std::string("rumbo_") + std::to_string(i * 5) + "_" + kNames[i / 9]);
        }
        std::printf("     peor diferencia de rumbo en 72 giros: %.3f°\n", worst);
        check("la tira enseña el rumbo al que se mira", worst < 0.1f);
    }
    // --- Marcas: cada una sobre su rumbo en la tira
    {
        CompassInfo c;
        c.shown = true;
        float worst = 0;
        int seen = 0;
        for (int b = 0; b < 360; b += 5)
            for (int look = 0; look < 360; look += 15) {
                CompassMark m;
                m.pos[0] = 3000 * std::sin(float(b) * kPi / 180), m.pos[1] = 3000 * std::cos(float(b) * kPi / 180);
                c.marks = {m};
                const float yaw = float(look) * kPi / 180;
                const float rel = std::remainder(float(b - look), 360.0f);
                worst = std::max(worst, std::fabs(std::remainder(CompassView::bearing(zero, m.pos, yaw) - rel, 360.0f)));
                view.build(c, zero, yaw, q);
                size_t strips = 1;
                while (strips < q.size() && q[strips].h > 60) ++strips;
                const bool drawn = strips < q.size();
                if (drawn != (std::fabs(rel) < 137 * CompassView::kDegrees)) worst = 999;
                if (!drawn) continue;
                ++seen;
                // La punta del dibujo está a 18 píxeles de su borde
                const float tip = q[strips].x + 18, want = view.centre() + rel / CompassView::kDegrees;
                worst = std::max(worst, std::fabs(tip - want) * CompassView::kDegrees);
            }
        std::printf("     %d marcas pintadas, peor diferencia con la tira: %.2f°\n", seen, worst);
        check("cada marca cae sobre su rumbo", worst < 1);
        CompassMark far;
        far.kind = CompassMark::kQuest;
        far.pos[1] = -3000;
        far.pos[0] = 10;
        c.marks = {far};
        view.build(c, zero, 0, q);
        check("el objetivo a la espalda se queda en el borde derecho", q.back().x > view.centre() + 110);
        CompassMark pal;
        pal.kind = CompassMark::kFriend;
        pal.pos[0] = 500, pal.pos[1] = 3000;
        c.marks = {pal};
        view.build(c, zero, 0, q);
        const float tip = q.back().x + q.back().w / 2 - view.centre(), want = CompassView::bearing(zero, pal.pos, 0) / CompassView::kDegrees;
        std::printf("     amigo: %.2f° de diferencia\n", std::fabs(tip - want) * CompassView::kDegrees);
        check("el amigo cae sobre su rumbo", std::fabs(tip - want) * CompassView::kDegrees < 1);  // como los demás
        CompassMark place;
        place.pos[0] = -900, place.pos[1] = 3000;
        c.marks = {place, pal};
        view.build(c, zero, 0, q);
        alone("amigo");
        c.marks = {far};
        c.marks[0].kind = CompassMark::kFriend;
        view.build(c, zero, 0, q);
        check("y a la espalda, en el borde", q.back().x > view.centre() + 100);
    }

    Quiet quiet;
    auto cs = std::make_unique<CharacterSystem>(esm);
    if (!cs->load(&err)) return 1;
    // --- Norte de los interiores: al salir por una puerta a la calle el rumbo no salta
    {
        GameWorld world(esm, db, quiet);
        GameHooks h;
        h.actors = cs.get(), h.character = cs.get();
        world.setHooks(h);
        auto field = [&](const Record& r, const char (&tag)[5], size_t n) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch, o;
            if (esm.subRecords(r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc(tag) && s.size >= n) o.assign(s.data, s.data + n);
            return o;
        };
        int with = 0, without = 0, good = 0, goodPlain = 0;
        std::string last;
        for (const Record& c : esm.records()) {
            if (c.type != fourcc("CELL") || esm.worldOf(c)) continue;
            uint32_t mark = 0;
            for (const Record* r : esm.cellChildren(c)) {
                if (r->type != fourcc("REFR")) continue;
                const auto base = field(*r, "NAME", 4);
                uint32_t b = 0;
                if (!base.empty()) std::memcpy(&b, base.data(), 4);
                if (b == 3) mark = r->formId;
            }
            if (!mark) { ++without; continue; }
            const std::string edid = esm.editorId(c);
            if (edid.empty() || !world.newGame(edid, "DialogueMegaton")) continue;
            const float north = world.cellNorth();
            if (std::fabs(std::remainder(north, 2 * kPi)) < 0.05f) continue;
            for (const Record* r : esm.cellChildren(c)) {
                if (r->type != fourcc("REFR")) continue;
                const auto to = field(*r, "XTEL", 28);
                if (to.empty()) continue;
                uint32_t other = 0;
                float yawOut, yawIn;
                std::memcpy(&other, to.data(), 4), std::memcpy(&yawOut, to.data() + 24, 4);
                const Record* o = esm.byFormId(other);
                if (!o || !esm.worldOf(*o)) continue;
                const auto back = field(*o, "XTEL", 28);
                if (back.empty()) continue;
                std::memcpy(&yawIn, back.data() + 24, 4);
                // Se entra mirando hacia dentro: al salir se mira al revés
                auto off = [&](float a) { return std::fabs(std::remainder(CompassView::heading(yawIn + kPi, a) - CompassView::heading(yawOut, 0), 360.0f)); };
                ++with, good += off(north) < 23, goodPlain += off(0) < 23;
            }
        }
        std::printf("     %d puertas a la calle en interiores girados: el rumbo sigue en %d (sin contar el giro, en %d); %d celdas sin norte\n", with, good, goodPlain, without);
        check("el norte de los interiores casa con sus puertas", with > 20 && good * 2 > with && good > goodPlain * 3);
    }
    // --- Personajes, en un sitio con saqueadores
    {
        const std::string cell = "SuperDuperMart";
        cs = std::make_unique<CharacterSystem>(esm);
        cs->load(&err);
        GameWorld world(esm, db, quiet);
        CellScene sc;
        CollisionWorld cw;
        CombatWorld combat(esm, gd);
        GameHooks h;
        h.actors = cs.get(), h.character = cs.get(), h.combat = &combat;
        world.setHooks(h);
        if (!buildCell(esm, gd, cell, sc, &err) || !world.newGame(cell, "DialogueMegaton")) { std::printf("%s\n", err.c_str()); return 1; }
        cw.build(sc);
        world.cellReady(true);
        combat.setScene(&sc, &cw);
        const Combatant* foe = nullptr;
        for (const Combatant& c : combat.combatants())
            if (!c.off && c.state != Combatant::kDead && combat.hostileTo(c, P)) { foe = &c; break; }
        check("hay enemigos en " + cell, foe != nullptr);
        if (foe) {
            const uint32_t id = foe->ref;
            const float at[3] = {foe->pos[0], foe->pos[1], foe->pos[2]};
            Compass compass;
            auto look = [&](float dx, int per) {
                PlayerCombatInput in;
                in.feet[0] = at[0] + dx, in.feet[1] = at[1], in.feet[2] = at[2];
                std::memcpy(in.eye, in.feet, sizeof in.eye), in.eye[2] += 115;
                in.fight = false;
                world.setPlayerPos(in.feet, 0);
                cs->setAV(P, av::Perception, per);
                for (int i = 0; i < 150; ++i) {
                    combat.playerInput(in);
                    combat.tick(1 / 30.0f);
                    combat.placeActor(id, at, 0);
                }
                const auto all = combat.sensed();
                return std::find_if(all.begin(), all.end(), [&](const auto& s) { return s.ref == id; }) != all.end();
            };
            check("a su lado se le nota", look(150, 5));
            cs->removeItem(P, 0x15038, cs->playerInventory().count(0x15038), true);
            compass.refresh();
            check("sin Pip-Boy no hay brújula", !compass.update(0.1f, world, cs.get(), &combat).shown);
            cs->addItem(P, 0x15038, 1, true);
            compass.refresh();
            const CompassInfo& c = compass.update(0.1f, world, cs.get(), &combat);
            check("con él, sí", c.shown);
            check("sale en rojo", std::any_of(c.marks.begin(), c.marks.end(), [](const CompassMark& m) { return m.kind == CompassMark::kActor && m.hostile; }));
            float me[3];
            world.refPos(P, me);
            view.build(c, me, -kPi / 2, q);
            alone("enemigos");
            float limit[2] = {0, 0};
            for (int k = 0; k < 2; ++k)
                for (float d = 200; d < 2600; d += 100)
                    if (look(d, k ? 10 : 1)) limit[k] = d;
            std::printf("     se le nota hasta %.0f con Percepción 1 y %.0f con 10\n", limit[0], limit[1]);
            check("con más Percepción se le nota desde más lejos", limit[1] > limit[0]);
            // --- Su salud, al apuntarle o mirarlo, y la del jugador
            {
                look(300, 5);
                float eye[3] = {at[0] + 300, at[1], at[2] + 100}, to[3] = {-1, 0, 0}, away[3] = {1, 0, 0};
                Compass bar;
                auto run = [&](const float dir[3], float seconds) {
                    const CompassInfo* c = nullptr;
                    for (float t = 0; t < seconds; t += 0.05f) c = &bar.update(0.05f, world, cs.get(), &combat, eye, dir);
                    return *c;
                };
                check("mirando a otro lado no hay barra de enemigo", !run(away, 0.5f).foe);
                CompassInfo c1 = run(to, 0.5f);
                check("mirándolo, sí, llena", c1.foe && c1.foeHealth > 0.99f && c1.foeName == combat.combatant(id)->name);
                check("se queda un rato y se va", run(away, 2).foe && !run(away, 2).foe);
                combat.setHealth(id, combat.combatant(id)->maxHealth * 0.4f);
                c1 = run(to, 0.5f);
                check("herido, a medias", c1.foe && std::fabs(c1.foeHealth - 0.4f) < 0.05f);
                combat.damagePlayer(combat.playerHealth() * 0.5f, 0, 0);
                c1 = run(to, 0.2f);
                std::printf("     jugador %.2f, enemigo %.2f (%s)\n", c1.health, c1.foeHealth, combat.combatant(id)->edid.c_str());
                check("la salud del jugador baja", c1.health > 0.3f && c1.health < 0.7f);
                view.setFoeName(c1.foeName);
                view.build(c1, eye, -kPi / 2, q);
                alone("salud");
                inView("salud_en_la_vista");
                // En rojo, solo la barra del que es hostil; la del jugador y la del neutral, del color del HUD
                check("el que ataca, hostil", c1.foeHostile);
                auto reds = [&](bool hostile) {
                    CompassInfo c;
                    c.shown = c.foe = true, c.health = c.foeHealth = 1, c.foeHostile = hostile;
                    view.build(c, zero, 0, q);
                    return std::count_if(q.begin(), q.end(), [](const auto& x) { return x.alt; });
                };
                check("roja si es hostil, y si no, verde", reds(true) == 2 + 41 && reds(false) == 0);
                c1.foeHostile = false;
                view.build(c1, eye, -kPi / 2, q);
                alone("salud_neutral");
                auto bars = [&](float mine, float his) {
                    CompassInfo c;
                    c.shown = c.foe = true, c.health = mine, c.foeHealth = his;
                    view.build(c, zero, 0, q);
                    const size_t n = q.size();
                    c.health = -1, c.foe = false;
                    view.build(c, zero, 0, q);
                    return n - q.size();
                };
                // Letras HP, 36 rayitas; dibujo, nombre y 41 rayitas
                check("llenas y vacías", bars(1, 1) == 1 + 36 + 2 + 41 && bars(0, 0) == 3 && bars(0.001f, 0.001f) == 5);
                CompassInfo c;
                c.shown = c.foe = true, c.health = 1, c.foeHealth = 1;
                view.setFoeName("Enclave Hellfire Trooper Commander of the Wasteland");
                view.build(c, zero, 0, q);
                inView("salud_nombre_largo");
            }
            combat.kill(id, P);
            combat.tick(0.1f);
            const auto all = combat.sensed();
            check("muerto ya no sale", std::none_of(all.begin(), all.end(), [&](const auto& s) { return s.ref == id; }));
        }
    }
    // --- En la calle, con una partida
    if (argc > 4) {
        cs = std::make_unique<CharacterSystem>(esm);
        cs->load(&err);
        GameWorld world(esm, db, quiet);
        cs->attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
        GameHooks h;
        h.actors = cs.get(), h.character = cs.get();
        world.setHooks(h);
        std::ifstream f(argv[4], std::ios::binary);
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
        if (!world.loadGame(bytes, &err)) { std::printf("no se carga: %s\n", err.c_str()); return 1; }
        world.cellReady(true);
        for (int i = 0; i < 8 && world.menuOpen(); ++i) world.pressButton(0), world.tick(0.1f);
        // Al Yermo: el sitio más cercano a Megatón al que se pueda viajar y que tenga otros alrededor
        {
            float at[3], yaw;
            world.playerOnMap(at, yaw);
            std::vector<GameWorld::MapMarker> all = world.mapMarkers();
            auto far = [&](const GameWorld::MapMarker& m) { return std::hypot(m.pos[0] - at[0], m.pos[1] - at[1]); };
            std::sort(all.begin(), all.end(), [&](const auto& x, const auto& y) { return far(x) < far(y); });
            for (const GameWorld::MapMarker& m : all) {
                if (m.state != 2 || !world.fastTravel(m.ref)) continue;
                world.cellReady(true);
                world.tick(0.1f);
                if (world.landmarks(12000).size() > 2) { std::printf("     viaja a un sitio de tipo %d\n", m.type); break; }
            }
        }
        world.cellReady(true);
        for (int i = 0; i < 20; ++i) world.tick(0.1f);
        float me[3];
        world.refPos(P, me);
        world.setMarker(false, me[0] + 4000, me[1] + 2500);
        // Una misión con destino en este mundo pasa a ser la activa
        auto& shown = const_cast<std::set<std::pair<uint32_t, uint32_t>>&>(world.objectivesShown());
        for (const auto& [id, quest] : db.quests) {
            if (quest.objectives.empty() || !cs->menus().questDots(false).empty()) continue;
            const std::pair<uint32_t, uint32_t> key{id, uint32_t(quest.objectives[0].index)};
            const bool had = shown.count(key) != 0;
            shown.insert(key);
            cs->menus().setActiveQuest(id);
            if (cs->menus().questDots(false).empty() && !had) shown.erase(key);
        }
        Compass compass;
        const auto t0 = std::chrono::steady_clock::now();
        const CompassInfo c = compass.update(0.1f, world, cs.get(), nullptr);
        const auto t1 = std::chrono::steady_clock::now();
        for (int i = 0; i < 1000; ++i) view.build(c, me, float(i) * 0.01f, q);
        const auto t2 = std::chrono::steady_clock::now();
        compass.refresh();
        compass.update(0.1f, world, cs.get(), nullptr);
        const auto t3 = std::chrono::steady_clock::now();
        auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        int n[5] = {};
        for (const CompassMark& m : c.marks) {
            ++n[m.kind];
            std::printf("     marca %d a %.0f unidades, rumbo %.0f°\n", int(m.kind), std::hypot(m.pos[0] - me[0], m.pos[1] - me[1]), CompassView::heading(std::atan2(m.pos[0] - me[0], m.pos[1] - me[1]), 0));
        }
        std::printf("     sitios %d, descubiertos %d, tuyo %d, objetivos %d; juntar %.2f ms (la primera vez %.1f), montar %.4f ms\n",
                    n[CompassMark::kPlace], n[CompassMark::kKnown], n[CompassMark::kMine], n[CompassMark::kQuest], ms(t2, t3), ms(t0, t1), ms(t1, t2) / 1000);
        check("salen sitios de los dos tipos", n[CompassMark::kPlace] && n[CompassMark::kKnown]);
        check("sale tu marcador", n[CompassMark::kMine] == 1);
        check("sale el objetivo de la misión activa", n[CompassMark::kQuest] > 0);
        // Mirando al que tiene más marcas a la vista
        float best = 0;
        int most = -1;
        for (int d = 0; d < 360; d += 10) {
            int k = 0;
            for (const CompassMark& m : c.marks) k += std::fabs(CompassView::bearing(me, m.pos, float(d) * kPi / 180)) < 40;
            if (k > most) most = k, best = float(d) * kPi / 180;
        }
        view.build(c, me, best, q);
        alone("yermo");
        inView("en_la_vista");
        for (const CompassMark& m : c.marks)
            if (m.kind == CompassMark::kMine) view.build(c, me, std::atan2(m.pos[0] - me[0], m.pos[1] - me[1]), q), alone("tu_marcador");
        world.setMarker(false, me[0], me[1]);
    }
    std::printf("%s\n", bad ? ("HAY FALLOS: " + std::to_string(bad)).c_str() : "todo bien");
    return bad ? 1 : 0;
}
