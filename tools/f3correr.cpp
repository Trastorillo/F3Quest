// f3info correr <carpeta Data> <celda>: andar y correr (world/player_move), los clics de los sticks y la colisión a esa
// velocidad: desde el inicio, las puertas y los personajes de la celda, en 16 direcciones y a 72, 36 y 10 fotogramas
// por segundo, cuenta las paredes atravesadas, las caídas del mundo y lo que se va por el aire. Antes recorre la celda
// entera andando desde donde se puede llegar a ella, con las puertas abiertas, y dice dónde se cae y dónde no se sale.
//   --saltos     el recorrido, también saltando
//   --havok      lo mismo con las mallas de colisión del original (Havok), para saber si un hueco está en el nivel
//   --marcas     con las paredes invisibles del nivel (CollisionMarker), que el juego todavía no tiene
//   --recorrido  solo el recorrido
//   --camino     por dónde se llega a cada caída
//   --caidas     cada caída desde las salidas de siempre, con lo que se pinta y con Havok
//   --traza x,y,z,rumbo   cada paso desde un punto
//   --suelo x,y,z         dónde hay suelo alrededor de un punto
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/combat_anim.h"
#include "data/nif.h"
#include "world/inventory.h"
#include "world/navmesh.h"
#include "world/player_move.h"
#include "world/player_stats.h"
#include "world/stick_clicks.h"

using namespace f3;

namespace {
struct FallSpot { float at[3]; float angle; bool jump; int node; };
// Hasta dónde se llega andando desde unos puntos, con las puertas que se abren ya abiertas: se recorre la celda en
// casillas de kStep, en 8 direcciones (y con jumps, también saltando), y se apuntan los sitios donde se cae del mundo.
struct Reach {
    static constexpr float kStep = 24, kLayer = 48;
    std::unordered_map<uint64_t, std::vector<std::array<float, 3>>> nodes;
    std::vector<FallSpot> falls;
    size_t count = 0;
    std::vector<std::array<float, 3>> all;  // por orden, con el sitio del que se vino
    std::vector<int> parent;
    std::vector<int> stuck;                 // de estos no se sale
    static uint64_t key(float x, float y) {
        return (uint64_t(uint32_t(int(std::floor(x / kStep)))) << 32) | uint32_t(int(std::floor(y / kStep)));
    }
    bool add(const float* p, int by = -1) {
        auto& v = nodes[key(p[0], p[1])];
        for (const auto& q : v)
            if (std::fabs(q[2] - p[2]) < kLayer) return false;
        v.push_back({p[0], p[1], p[2]});
        all.push_back({p[0], p[1], p[2]});
        parent.push_back(by);
        ++count;
        return true;
    }
    // A menos de dos casillas de donde se llega y, si se da la colisión, sin pared por medio
    bool near(const float* p, const CollisionWorld* cw = nullptr) const {
        for (int i = -2; i <= 2; ++i)
            for (int j = -2; j <= 2; ++j)
                if (auto it = nodes.find(key(p[0] + float(i) * kStep, p[1] + float(j) * kStep)); it != nodes.end())
                    for (const auto& q : it->second)
                        if (std::fabs(q[2] - p[2]) < kLayer && std::hypot(q[0] - p[0], q[1] - p[1]) < 2 * kStep) {
                            const float a[3] = {q[0], q[1], q[2] + 74}, b[3] = {p[0], p[1], p[2] + 74};
                            if (!cw || cw->lineOfSight(a, b)) return true;
                        }
        return false;
    }
    void run(const CollisionWorld& cw, const std::vector<std::array<float, 3>>& from, bool jumps, float speed) {
        std::deque<int> open;
        for (const auto& f : from) {
            float p[3] = {f[0], f[1], f[2]}, g;
            if (cw.groundHeight(p[0], p[1], p[2] + 40, p[2] - 200, g) && add((p[2] = g, p))) open.push_back(int(count) - 1);
        }
        // Por tandas, repartidas en hilos: cada uno con su copia de la colisión (sus consultas no valen desde varios)
        constexpr float dt = 1.0f / 36;
        struct End { int from; float p[3], last[3], angle; bool jump, on, fell; };
        const size_t threads = std::max(2u, std::thread::hardware_concurrency() / 2);
        std::vector<CollisionWorld> worlds(threads, cw);
        while (!open.empty() && count < 400000) {
            const std::vector<int> now(open.begin(), open.end());
            open.clear();
            std::vector<std::vector<End>> ends(threads);
            auto work = [&](size_t t) {
                for (size_t i = t; i < now.size(); i += threads)
                    for (int d = 0; d < 8; ++d)
                        for (int j = 0; j <= int(jumps); ++j) {
                            const auto n = all[size_t(now[i])];
                            const float a = float(d) * 0.78539816f, fx = std::sin(a), fy = std::cos(a);
                            End e{now[i], {n[0], n[1], n[2]}, {n[0], n[1], n[2]}, a * 57.29578f, j != 0, false, false};
                            float vz = j ? CollisionWorld::jumpVelocity() : 0, gone = 0;
                            for (int k = 0; k < 200; ++k) {
                                e.on = worlds[t].move(e.p, fx * speed * dt, fy * speed * dt, vz, dt);
                                gone += speed * dt;
                                if (e.on) std::memcpy(e.last, e.p, 12);
                                if (e.on && gone >= kStep) break;
                                if (e.p[2] < n[2] - 1500) { e.fell = true; break; }
                            }
                            ends[t].push_back(e);
                        }
            };
            std::vector<std::thread> pool;
            for (size_t t = 0; t < threads; ++t) pool.emplace_back(work, t);
            for (std::thread& t : pool) t.join();
            for (const auto& v : ends)
                for (const End& e : v) {
                    if (e.fell) falls.push_back({{e.last[0], e.last[1], e.last[2]}, e.angle, e.jump, e.from});
                    else if (e.on && add(e.p, e.from)) open.push_back(int(count) - 1);
                }
        }
        // Los sitios de los que no se sale: ni andando ni saltando se avanza más de 24 unidades
        struct Stuck { std::vector<int> v; };
        std::vector<Stuck> jam(threads);
        std::vector<std::thread> pool;
        for (size_t t = 0; t < threads; ++t)
            pool.emplace_back([&, t] {
                for (size_t i = t; i < all.size(); i += threads) {
                    bool out = false;
                    for (int d = 0; d < 32 && !out; ++d) {
                        const float a = float(d % 16) * 0.3926991f;
                        float p[3] = {all[i][0], all[i][1], all[i][2]}, vz = d >= 16 ? CollisionWorld::jumpVelocity() : 0;
                        for (int k = 0; k < 40 && !out; ++k) {
                            worlds[t].move(p, std::sin(a) * speed * dt, std::cos(a) * speed * dt, vz, dt);
                            out = std::hypot(p[0] - all[i][0], p[1] - all[i][1]) > 24;
                        }
                    }
                    if (!out) jam[t].v.push_back(int(i));
                }
            });
        for (std::thread& t : pool) t.join();
        for (const Stuck& s : jam) stuck.insert(stuck.end(), s.v.begin(), s.v.end());
    }
    // Las caídas, juntando las que están a menos de 100 unidades
    std::vector<std::pair<FallSpot, int>> groups() const {
        std::vector<std::pair<FallSpot, int>> out;
        for (const FallSpot& f : falls) {
            bool old = false;
            for (auto& g : out)
                if (!old && std::hypot(g.first.at[0] - f.at[0], g.first.at[1] - f.at[1]) < 100 && std::fabs(g.first.at[2] - f.at[2]) < 100) ++g.second, old = true;
            if (!old) out.push_back({f, 1});
        }
        return out;
    }
};
}  // namespace

int correrCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::string dir = argv[2], err;
    EsmFile esm;
    GameData gd;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        gd.addArchive(std::move(a));
    }

    // Lo que trae el ESM: con dos valores de reserva distintos se ve si el ajuste está o no
    StatsDb db;
    db.load(esm);
    for (const char* n : {"fMoveBaseSpeed", "fMoveRunMult", "fMoveSneakMult", "fMoveRunAthleticsMult", "fMoveOneCrippledLegSpeedMult",
                          "fMoveTwoCrippledLegsSpeedMult", "fMoveLegConditionMult", "fSneakRunningMult", "fMoveWeightMin",
                          "fMoveWeightMax", "fMoveEncumEffect", "fMoveEncumEffectNoWea", "fMoveNoWeaponMult", "fMoveSwimMult"}) {
        const float a = db.gmst(n, -1), b = db.gmst(n, -2);
        if (a == b) std::printf("  %-30s %g\n", n, a);
        else std::printf("  %-30s no está en el ESM\n", n);
    }
    PlayerMove pm;
    pm.settings.read([&](const std::string& n, double f) { return double(db.gmst(n, float(f))); });
    auto settle = [&](PlayerMoveInput in) {
        PlayerMove m;
        m.settings = pm.settings;
        in.dt = 1.0f / 72;
        float v = 0;
        for (int i = 0; i < 72; ++i) v = m.update(in);
        std::printf(" %6.1f u/s = %.2f m/s%s\n", v, v / 70, m.running() ? " (corre)" : m.blockedByWeight() ? " (sin correr: peso)" : "");
        return v;
    };
    PlayerMoveInput in;
    std::printf("andando 0,10:      "); in.stick = 0.10f; settle(in);
    std::printf("andando 0,30:      "); in.stick = 0.30f; settle(in);
    std::printf("andando 1,00:      "); in.stick = 1.00f; const float walk = settle(in);
    in.run = true;
    std::printf("corriendo 0,20:    "); in.stick = 0.20f; settle(in);
    std::printf("corriendo 0,50:    "); in.stick = 0.50f; settle(in);
    std::printf("corriendo 0,75:    "); in.stick = 0.75f; settle(in);
    std::printf("corriendo 1,00:    "); in.stick = 1.00f; const float run = settle(in);
    std::printf("agachado, andando: "); in.sneaking = true; in.run = false; settle(in);
    std::printf("agachado, corre:   "); in.run = true; settle(in);
    std::printf("una pierna, corre: "); in.sneaking = false; in.crippledLegs = 1; settle(in);
    std::printf("dos piernas, corre:"); in.crippledLegs = 2; settle(in);
    std::printf("con mucho peso:    "); in.crippledLegs = 0; in.overEncumbered = true; settle(in);
    std::printf("bebé, corre:       "); in.overEncumbered = false; in.toddler = true; settle(in);
    // Lo que avanza la propia animación en cada dirección: el juego la pone al ritmo de la de ir hacia delante, así que
    // hacia atrás y de lado se va en proporción a esto
    std::printf("avance de las animaciones (u/s): delante, atrás, izquierda, derecha\n");
    const auto way = [&](const std::string& dir, const std::string& name) {
        float v[4] = {0, 0, 0, 0};
        const char* const w[4] = {"forward", "backward", "left", "right"};
        for (int i = 0; i < 4; ++i) {
            std::vector<uint8_t> bytes;
            KfAnim a;
            if (gd.read("meshes\\characters\\" + dir + name + w[i] + ".kf", bytes) && loadKf(bytes.data(), bytes.size(), a, nullptr)) v[i] = rootSpeed(a);
        }
        if (v[0] > 0)
            std::printf("  %-26s %-14s %4.0f %4.0f %4.0f %4.0f   (x%.2f x%.2f x%.2f)\n", dir.c_str(), name.c_str(), v[0], v[1], v[2], v[3],
                        v[1] / v[0], v[2] / v[0], v[3] / v[0]);
    };
    for (const char* d : {"_male\\locomotion\\male\\", "_male\\locomotion\\female\\", "_male\\locomotion\\", "_male\\", "_1stperson\\locomotion\\", "_1stperson\\"})
        for (const char* n : {"mt", "mtfast", "h2h", "h2hfast", "1hm", "1hmfast", "2hm", "2hmfast", "1hp", "1hpfast", "2hr", "2hrfast", "2ha", "2hafast", "2hh", "2hhfast",
                              "2hl", "2hlfast", "sneakmt", "sneakmtfast", "sneak1hp", "sneak1hpfast", "sneak2hr", "sneak2hrfast", "sneak2hh", "sneak2hhfast", "swimmt", "swimmtfast"}) way(d, n);
    int bad = 0;
    auto check = [&bad](const char* what, bool ok) {
        bad += !ok;
        std::printf("  %s %s\n", ok ? "bien:" : "MAL: ", what);
    };
    {
        // Lo que se lleva puesto: jugador (desde el inventario, con la colisión del stick) y personaje, contra la cuenta
        // del original hecha aparte, en double y con los números a mano
        ItemDb items(esm);
        CombatWorld combat(esm, gd);
        struct Kit { const char* name; std::vector<const char*> wear; const char* weapon; };
        const Kit kits[] = {{"sin nada", {}, nullptr},
                            {"traje del Refugio y pistola 10 mm", {"VaultSuit101"}, "Weap10mmPistol"},
                            {"armadura combate, casco y fusil", {"ArmorCombat", "ArmorCombatHelmet"}, "WeapAssaultRifle"},
                            {"servoarmadura, casco y minigun", {"ArmorPower", "ArmorPowerHelmet"}, "WeapMinigun"}};
        bool same = true, npc = true, runs = true, reads = true;
        std::printf("m/s con lo puesto (antes, el jugador: 1,10 andando, 4,40 corriendo, 0,63 y 2,51 agachado)\n");
        for (const Kit& k : kits)
            for (bool out : {true, false}) {
                Inventory inv;
                double weight = 0;
                std::vector<const char*> all = k.wear;
                if (k.weapon) all.push_back(k.weapon);
                for (const char* n : all) {
                    const Record* r = esm.byEditorId(n);
                    const ItemInfo* it = r ? items.item(r->formId) : nullptr;
                    if (!it) { std::printf("  no está %s\n", n); reads = false; continue; }
                    inv.equip(items, it->form);
                    weight += it->weight;
                }
                reads = reads && std::fabs(inv.equippedWeight(items) - weight) < 0.01;
                PlayerMoveInput t;
                t.dt = 1.0f / 72, t.stick = 1, t.load = {inv.equippedWeight(items), out};
                double got[4];
                for (int i = 0; i < 4; ++i) {
                    t.run = i & 1, t.sneaking = i & 2;
                    PlayerMove m;
                    m.settings = pm.settings;
                    float v = 0;
                    for (int f = 0; f < 72; ++f) v = m.update(t);
                    runs = runs && m.running() == t.run && std::fabs(m.runBlend() - (t.run ? 1.0f : 0.0f)) < 0.01f;
                    const double level = std::min(weight, 150.0);
                    double want = out ? 77.0 * (1 - level / 150 * 0.4) : 77.0 * 1.1 * (1 - level / 150 * 0.3);
                    want *= (t.run ? 4 : 1) * (t.sneaking ? 0.57 : 1);
                    same = same && std::fabs(v - want) < 0.05;
                    got[i] = v / 70;
                }
                Combatant c;
                c.scale = 1, c.speedMult = 1, c.hasWeapon = k.weapon != nullptr, c.weaponOut = out;
                if (k.weapon) c.weapon.weight = items.item(esm.byEditorId(k.weapon)->formId)->weight;
                c.armorWeight = float(weight) - (c.hasWeapon ? c.weapon.weight : 0);
                npc = npc && std::fabs(combat.runSpeed(c) / 70 - got[1]) < 0.001;
                std::printf("  %-34s %5.1f lb, arma %-8s andando %.2f, corriendo %.2f, agachado %.2f y %.2f\n", k.name, weight,
                            out ? "sacada" : "guardada", got[0], got[1], got[2], got[3]);
            }
        check("los objetos están y su peso sale del inventario", reads);
        check("el jugador va como la cuenta del original", same);
        check("un personaje con lo mismo corre igual que el jugador", npc);
        check("con mucho peso, correr sigue contando como correr", runs);
        PlayerMoveSettings s = pm.settings;
        check("más de 150 lb ya no frena más", s.walkSpeed(100, 0, {150, true}, 0) == s.walkSpeed(100, 0, {900, true}, 0));
        if (const Record* p = esm.byEditorId("Weap10mmPistol"), *g = esm.byEditorId("WeapGrenadeFrag"); p && g) {
            Inventory inv;
            inv.add(p->formId, 3);
            inv.equip(items, p->formId);
            const float one = items.item(p->formId)->weight, three = inv.equippedWeight(items);
            inv.unequip(items, p->formId);
            const float none = inv.equippedWeight(items);
            inv.add(g->formId, 5);
            inv.equip(items, g->formId);
            check("tres pistolas iguales pesan las tres; quitada, nada; de cinco granadas, una",
                  std::fabs(three - 3 * one) < 0.01f && none == 0 && std::fabs(inv.equippedWeight(items) - items.item(g->formId)->weight) < 0.01f);
        }
    }
    {
        // El stick recorrido despacio: corriendo nunca se va más lento que andando ni hay saltos de velocidad
        const float dt = 1.0f / 72;
        PlayerMove r, w;
        r.settings = w.settings = pm.settings;
        PlayerMoveInput t;
        t.dt = dt, t.stick = 1;
        int frames = 0;
        t.run = true;
        while (r.update(t) < run - 0.1f && frames < 500) ++frames;
        std::printf("de parado a correr, %.2f s\n", float(frames) * dt);
        bool slower = false;
        float jump = 0, was = run;
        for (int i = 0; i < 800; ++i) {
            t.stick = 1 - float(i) * 0.001f;
            t.run = true;
            const float a = r.update(t);
            t.run = false;
            slower = slower || a < w.update(t) - 0.01f;
            jump = std::max(jump, std::fabs(a - was)), was = a;
        }
        check("corriendo nunca se va más despacio que andando", !slower);
        check("la velocidad sigue al stick sin saltos", jump < 1);
        // Apagado con el stick a tope: vuelve a andar; la animación y IsRunning, también
        t.stick = 1, t.run = true;
        for (int i = 0; i < 72; ++i) r.update(t);
        const bool ran = r.running() && r.runBlend() > 0.99f;
        t.run = false;
        float v = 0;
        for (int i = 0; i < 72; ++i) v = r.update(t);
        check("a tope sin correr encendido solo se anda", ran && !r.running() && r.runBlend() < 0.01f && std::fabs(v - walk) < 0.1f);
        int changes = 0;
        bool on = false;
        for (int i = 0; i < 300; ++i) {
            t.stick = 0.50f + 0.02f * std::sin(float(i) * 1.7f), t.run = true;
            r.update(t);
            if (i > 72) changes += r.running() != on;
            on = r.running();
        }
        check("el dedo temblando a medio stick no cambia de paso", changes == 0);
    }
    {
        // Los clics de los sticks (world/stick_clicks.h): L izquierdo, R derecho, D los dos, '.' ninguno; un signo por décima
        struct Out { bool crouched, run; int lasers, runs; };
        const auto play = [](const std::string& s, bool canRun = true, bool canLaser = true) {
            StickClicks c;
            Out o{false, false, 0, 0};
            for (char k : s)
                for (int i = 0; i < 7; ++i) {
                    const auto e = c.update(k == 'L' || k == 'D', k == 'R' || k == 'D', canRun, canLaser, 0.1f / 7);
                    o.lasers += e.laser, o.runs += e.run;
                }
            return Out{c.crouched, c.run, o.lasers, o.runs};
        };
        const std::string both(35, 'D'), brief(20, 'D');
        const auto is = [](Out o, bool c, bool r, int l) { return o.crouched == c && o.run == r && o.lasers == l; };
        check("R3 enciende correr y sigue al soltar", is(play("RR....."), false, true, 0));
        check("R3 otra vez vuelve a andar", is(play("RR..RR.."), false, false, 0));
        check("R3 mantenido 10 s solo cambia una vez y sin láser", is(play(std::string(100, 'R') + "."), false, true, 0));
        check("L3 agacha, otra vez levanta", is(play("L.."), true, false, 0) && is(play("L..L.."), false, false, 0));
        check("agachado y corriendo a la vez", is(play("L..R.."), true, true, 0));
        check("los dos 3 s: láser una vez, sin agachar ni correr", is(play("L" + both + both + "R.."), false, false, 1));
        check("lo mismo si llega antes el derecho", is(play("RR" + both + "LL.."), false, false, 1));
        check("lo mismo si llegan a la vez", is(play(both + ".."), false, false, 1));
        check("ya agachado y corriendo, se queda igual", is(play("L..R..L" + both + "R.."), true, true, 1));
        check("los dos 2 s no hacen nada", is(play("L" + brief + "R.."), false, false, 0));
        check("tras la combinación, los clics vuelven a valer", is(play(both + "..R..L.."), true, true, 1));
        check("con un menú, R3 y la combinación no hacen nada",
              is(play("RR..", false, false), false, false, 0) && is(play("R" + both + "..", false, false), false, false, 0));
        StickClicks c;  // R3 pulsado con un menú y aún apretado al cerrarlo
        c.update(false, true, false, false, 0.01f);
        c.update(false, true, true, true, 0.01f);
        check("R3 apretado al cerrar un menú no cuenta", !c.run);
    }

    CellScene sc;
    if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    // El mismo nivel con la colisión de Havok del original en vez de lo que se pinta
    CellScene hs;
    hs.placements = sc.placements;
    hs.models.resize(sc.models.size());
    {
        std::map<std::string, int> skipped;
        size_t with = 0, tris = 0;
        for (size_t i = 0; i < sc.models.size(); ++i) {
            std::vector<uint8_t> bytes;
            std::vector<float> t;
            if (!gd.read(sc.modelKeys[i], bytes) || !loadNifCollision(bytes.data(), bytes.size(), sc.models[i], t, &skipped) || t.empty()) continue;
            ++with, tris += t.size() / 9;
            for (size_t k = 0; k < t.size(); k += 9 * 20000) {
                NifShape s;
                s.positions.assign(t.begin() + long(k), t.begin() + long(std::min(t.size(), k + 9 * 20000)));
                for (size_t v = 0; v < s.positions.size() / 3; ++v) s.indices.push_back(uint16_t(v));
                hs.models[i].shapes.push_back(std::move(s));
            }
        }
        std::printf("Havok: %zu de %zu modelos con colisión, %zu triángulos;", with, sc.models.size(), tris);
        for (const auto& [k, v] : skipped) std::printf(" %s x%d", k.c_str(), v);
        std::printf("\n");
    }
    bool marks = false, route = false, havok = false, jumps = false;
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i];
        marks = marks || a == "--marcas", route = route || a == "--camino", havok = havok || a == "--havok", jumps = jumps || a == "--saltos";
    }
    CollisionWorld hw;
    hw.build(hs);
    NavWorld nav(esm);
    const Record* cellRec = esm.byEditorId(argv[3]);
    const std::vector<uint32_t> cells{cellRec ? cellRec->formId : 0};
    struct P { float p[3]; std::string what; bool outside = false; };
    std::vector<P> starts;
    size_t noFloor = 0;
    auto add = [&](float x, float y, float z, std::string what) {
        P s{{x, y, z}, std::move(what)};
        float g;
        if (!cw.groundHeight(x, y, z + 40, z - 200, g)) return;
        s.p[2] = g;
        cw.pushOut(s.p);
        // Apartada de la pared puede haber quedado sobre el vacío: no es un sitio donde estar de pie
        if (!cw.groundHeight(s.p[0], s.p[1], s.p[2] + 40, s.p[2] - 200, g)) { ++noFloor; return; }
        s.p[2] = g;
        starts.push_back(s);
    };
    add(sc.spawn[0], sc.spawn[1], sc.spawn[2], "llegada");
    for (const Placement& p : sc.placements)
        if (p.actor) add(p.m[12] + 45, p.m[13], p.m[14], "personaje");
    for (const Door& d : sc.doors)
        for (int s : {-1, 1}) {
            char w[100];
            std::snprintf(w, sizeof(w), "puerta %08X lado %+d%s%s", d.refId, s, d.teleport ? " de carga" : "", d.inaccessible ? " de adorno" : "");
            add(d.pos[0] + 70.0f * float(s), d.pos[1] + 70.0f * float(s), d.pos[2], w);
        }
    if (starts.size() > 40) {
        std::vector<P> some;
        for (size_t i = 0; i < 40; ++i) some.push_back(starts[i * starts.size() / 40]);
        starts = some;
    }
    // Lo jugable: desde la llegada y desde donde dejan las puertas de carga que traen aquí
    std::vector<std::array<float, 3>> from{{sc.spawn[0], sc.spawn[1], sc.spawn[2]}};
    for (const Door& d : sc.doors)
        if (const Record* r = d.teleport ? esm.byFormId(d.destRef) : nullptr) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (esm.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("XTEL") && s.size >= 28) {
                        std::array<float, 3> p;
                        std::memcpy(p.data(), s.data + 4, 12);
                        std::printf("se llega por %08X a (%.0f %.0f %.0f)\n", d.refId, p[0], p[1], p[2]);
                        from.push_back(p);
                    }
        }
    // Paredes invisibles del nivel (CollisionMarker con su caja, XPRM): el juego de momento no las tiene
    if (cellRec)
        for (const Record* r : esm.cellChildren(*cellRec)) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (!esm.subRecords(*r, subs, scratch)) continue;
            uint32_t base = 0;
            float at[6] = {}, half[3] = {};
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
                else if (s.type == fourcc("DATA") && s.size >= 24) std::memcpy(at, s.data, 24);
                else if (s.type == fourcc("XPRM") && s.size >= 12) std::memcpy(half, s.data, 12);
            }
            if (base != 0x21 || !(half[0] > 0)) continue;
            NifShape s;
            const float c = std::cos(at[5]), n = std::sin(at[5]);
            for (int k = 0; k < 8; ++k) {
                const float x = (k & 1 ? 1 : -1) * half[0], y = (k & 2 ? 1 : -1) * half[1], z = (k & 4 ? 1 : -1) * half[2];
                for (float v : {at[0] + x * c + y * n, at[1] - x * n + y * c, at[2] + z}) s.positions.push_back(v);
            }
            s.indices = {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5};
            if (!marks) continue;
            sc.models.emplace_back().shapes.push_back(s);
            hs.models.emplace_back().shapes.push_back(std::move(s));
            Placement p = hs.placements.empty() ? Placement{} : hs.placements[0];
            p.actor = p.hidden = false;
            p.model = int(hs.models.size()) - 1;
            for (int i = 0; i < 16; ++i) p.m[i] = i % 5 == 0 ? 1.0f : 0.0f;
            hs.placements.push_back(p);
            p.model = int(sc.models.size()) - 1;
            sc.placements.push_back(p);
            std::printf("pared invisible en (%.0f %.0f %.0f), medias medidas %.0f %.0f %.0f\n", at[0], at[1], at[2], half[0], half[1], half[2]);
        }
    if (marks) hw.build(hs), cw.build(sc), cw.setActors(sc);
    // El suelo alrededor de un punto, en una rejilla de 41 x 41 cada 2 unidades: # hay, . no
    for (int i = 4; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--suelo") {
            float t[3] = {};
            std::sscanf(argv[i + 1], "%f,%f,%f", &t[0], &t[1], &t[2]);
            for (int w = 0; w < 2; ++w) {
                std::printf("%s\n", w ? "Havok" : "pintado");
                for (int y = 20; y >= -20; --y) {
                    for (int x = -20; x <= 20; ++x) {
                        float g;
                        std::putchar((w ? hw : cw).groundHeight(t[0] + 2.0f * float(x), t[1] + 2.0f * float(y), t[2] + 40, t[2] - 100, g) ? '#' : '.');
                    }
                    std::printf("\n");
                }
            }
            return 0;
        }
    for (int i = 4; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--traza") {
            float t[4] = {};
            std::sscanf(argv[i + 1], "%f,%f,%f,%f", &t[0], &t[1], &t[2], &t[3]);
            for (int w = 0; w < 2; ++w) {
                const CollisionWorld& c = w ? hw : cw;
                float p[3] = {t[0], t[1], t[2]}, vz = 0;
                const float a = t[3] / 57.29578f;
                std::printf("%s\n", w ? "Havok" : "pintado");
                for (int f = 0; f < 90; ++f) {
                    const float q[3] = {p[0], p[1], p[2]};
                    const bool on = c.move(p, std::sin(a) * walk / 72, std::cos(a) * walk / 72, vz, 1.0f / 72);
                    if (std::hypot(p[0] - q[0], p[1] - q[1]) > 3 || !on || f < 25 || f % 10 == 0)
                        std::printf("  %2d (%.1f %.1f %.1f) %s\n", f, p[0], p[1], p[2], on ? "" : "aire");
                    const float o[3] = {p[0], p[1], p[2] + 60};
                    if (f % 15 == 0)
                        for (int d = 0; d < 8; ++d) {
                            const float dir[3] = {std::sin(float(d) * 0.785398f), std::cos(float(d) * 0.785398f), 0};
                            CollisionWorld::RayHit h;
                            if (c.raycast(o, dir, 150, h)) std::printf("      rayo %d: %.0f normal (%.2f %.2f %.2f) ref %08X\n", d * 45, h.t, h.n[0], h.n[1], h.n[2], (w ? hs : sc).placements[size_t(h.placement)].refId);
                        }
                }
            }
            return 0;
        }
    Reach reach[2];
    auto flood = [&](int w) {
        CollisionWorld c = w ? hw : cw;
        for (const Door& d : sc.doors)
            if (!d.teleport && !d.inaccessible && d.placement >= 0) c.setEnabled(d.placement, false);
        reach[w].run(c, from, jumps, walk);
    };
    {
        flood(0);
        if (havok) flood(1);
    }
    for (int i = 4; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--sitios")
            if (FILE* f = std::fopen(argv[i + 1], "w")) {
                for (int w = 0; w < 2; ++w)
                    for (size_t q = 0; q < reach[w].all.size(); ++q) {
                        const int up = reach[w].parent[q];
                        std::fprintf(f, "%d %zu %d %.1f %.1f %.1f\n", w, q, up, reach[w].all[q][0], reach[w].all[q][1], reach[w].all[q][2]);
                    }
                std::fclose(f);
            }
    for (int w = 0; w < 1 + int(havok); ++w) {
        std::printf("%s: %zu sitios a los que se llega andando, %zu caídas, de %zu no se sale\n", w ? "Havok" : "pintado", reach[w].count, reach[w].falls.size(), reach[w].stuck.size());
        for (size_t i = 0; i < reach[w].stuck.size() && i < 12; ++i) {
            const auto& n = reach[w].all[size_t(reach[w].stuck[i])];
            std::printf("   encajado en (%.0f %.0f %.0f)\n", n[0], n[1], n[2]);
        }
        for (const auto& [g, k] : reach[w].groups()) {
            const auto m = nav.locate(cells, g.at, 2000);
            std::printf("   cae en (%.0f %.0f %.0f) hacia %.0f, x%d; navmesh a %.0f; el otro llega: %s\n", g.at[0], g.at[1], g.at[2], g.angle, k,
                        m ? m.off : -1.0f, reach[1 - w].near(g.at) ? "sí" : "no");
            // Las puertas por las que se ha pasado, de la caída a la salida
            if (route)
                for (int q = g.node; q >= 0; q = reach[w].parent[size_t(q)])
                    std::printf(" %.0f,%.0f,%.0f", reach[w].all[size_t(q)][0], reach[w].all[size_t(q)][1], reach[w].all[size_t(q)][2]);
            std::printf("     por:");
            const Door* before = nullptr;
            int k2 = g.node;
            while (k2 >= 0) {
                const auto& n = reach[w].all[size_t(k2)];
                for (const Door& d : sc.doors)
                    if (&d != before && std::hypot(d.pos[0] - n[0], d.pos[1] - n[1]) < 60 && std::fabs(d.pos[2] - n[2]) < 60)
                        std::printf(" %08X", d.refId), before = &d;
                if (reach[w].parent[size_t(k2)] < 0) std::printf(" desde (%.0f %.0f %.0f)", n[0], n[1], n[2]);
                k2 = reach[w].parent[size_t(k2)];
            }
            std::printf("\n");
        }
    }
    std::fflush(stdout);
    for (int i = 4; i < argc; ++i)
        if (std::string(argv[i]) == "--recorrido") return 0;
    // Las salidas a las que no se llega andando (detrás de una puerta de adorno, fuera de las salas) no cuentan
    size_t outside = 0;
    CollisionWorld open = cw;
    for (const Door& d : sc.doors)
        if (!d.teleport && !d.inaccessible && d.placement >= 0) open.setEnabled(d.placement, false);
    for (P& s : starts)
        if (!reach[0].near(s.p, &open)) {
            s.outside = true, ++outside;
            std::printf("   no se llega a %s (%.0f %.0f %.0f)\n", s.what.c_str(), s.p[0], s.p[1], s.p[2]);
        }
    std::printf("%s: %zu triángulos, %zu salidas x 16 direcciones, 3 s cada una (%zu sin contar, sobre el vacío)\n", argv[3], cw.triangleCount(), starts.size(), noFloor);
    // Cada ritmo, en su hilo y con su copia de la colisión (sus consultas no se pueden hacer desde varios hilos)
    struct Fall { float from[3], angle; };
    const float rates[3] = {72, 36, 10};
    std::string text[2][3];
    std::vector<Fall> falls[2];
    auto runs = [&](int fi) {
        const CollisionWorld cw2 = cw, hw2 = hw;
        for (int si = 0; si < 2; ++si) {
            const float speed = si ? run : walk, fps = rates[fi];
            const float dt = 1 / fps;
            long crossed = 0, fell = 0, off = 0, original = 0, air = 0, frames = 0;
            double dist = 0;
            for (const P& s : starts)
                for (int d = 0; d < 16; ++d) {
                    float p[3] = {s.p[0], s.p[1], s.p[2]}, vz = 0;
                    const float a = float(d) * 0.3926991f, fx = std::sin(a), fy = std::cos(a);
                    bool cross = false;
                    float last[3] = {p[0], p[1], p[2]};
                    for (int i = 0; i < int(3 * fps); ++i) {
                        const float q[3] = {p[0], p[1], p[2]};
                        const bool on = cw2.move(p, fx * speed * dt, fy * speed * dt, vz, dt);
                        air += !on, ++frames;
                        if (on) std::memcpy(last, p, sizeof(last));
                        const float dx = p[0] - q[0], dy = p[1] - q[1], l = std::hypot(dx, dy);
                        dist += l;
                        if (l < 0.01f) continue;
                        const float dirv[3] = {dx / l, dy / l, 0};
                        for (float h : {CollisionWorld::kStepHeight + 18, 74.0f, CollisionWorld::kHeight - 18}) {
                            const float o[3] = {q[0], q[1], std::max(q[2], p[2]) + h};
                            CollisionWorld::RayHit hit;
                            if (cw2.raycast(o, dirv, l, hit) && std::fabs(hit.n[2]) < 0.3f) {
                                if (!cross) std::printf("  atraviesa a %.0f u/s y %.0f fps: (%.1f %.1f %.1f) -> (%.1f %.1f %.1f), altura %.0f, pared a %.1f de %.1f, "
                                                        "normal (%.2f %.2f %.2f)\n", speed, fps, q[0], q[1], q[2], p[0], p[1], p[2], h, hit.t, l,
                                                        hit.n[0], hit.n[1], hit.n[2]);
                                cross = true;
                            }
                        }
                    }
                    crossed += cross;
                    if (p[2] < s.p[2] - 1500) {
                        if (fi == 0 && si == 1 && !s.outside)
                            std::printf("  cae de %s (%.0f %.0f %.0f) hacia %.0f, en (%.0f %.0f %.0f)\n", s.what.c_str(), s.p[0], s.p[1], s.p[2],
                                        a * 57.29578f, last[0], last[1], last[2]);
                        if (s.outside) { ++off; continue; }
                        // ¿Se cae por el mismo sitio con la colisión del original? Entonces el hueco es del nivel
                        float h[3] = {s.p[0], s.p[1], s.p[2]}, hl[3] = {s.p[0], s.p[1], s.p[2]}, hz = 0;
                        for (int i = 0; i < int(3 * fps); ++i)
                            if (hw2.move(h, fx * speed * dt, fy * speed * dt, hz, dt)) std::memcpy(hl, h, sizeof(hl));
                        if (h[2] < s.p[2] - 1500 && std::hypot(hl[0] - last[0], hl[1] - last[1]) < 60) { ++original; continue; }
                        ++fell;
                        if (fi == 0) falls[si].push_back({{last[0], last[1], last[2]}, a * 57.29578f});
                    }
                }
            char buf[300];
            std::snprintf(buf, sizeof(buf), "  %5.0f u/s a %2.0f fps: %ld paredes atravesadas, %ld caídas al vacío (más %ld por huecos que también tiene el original y %ld desde sitios a los que no se llega), %.1f %% en el aire, %.0f u de media\n",
                        speed, fps, crossed, fell, original, off, 100.0 * double(air) / double(frames), dist / double(starts.size() * 16));
            text[si][fi] = buf;
        }
    };
    std::thread a(runs, 1), b(runs, 2);
    runs(0);
    a.join(), b.join();
    for (const auto& s : text)
        for (const std::string& l : s) std::printf("%s", l.c_str());
    if (argc > 4 && std::string(argv[4]) == "--caidas") {
        for (const P& s : starts)
            for (int d = 0; d < 16; ++d) {
                const float a = float(d) * 0.3926991f;
                float end[2] = {0, 0}, last[2][3];
                for (int w = 0; w < 2; ++w) {
                    const CollisionWorld& c = w ? hw : cw;
                    float p[3] = {s.p[0], s.p[1], s.p[2]}, vz = 0;
                    std::memcpy(last[w], p, 12);
                    for (int i = 0; i < 216; ++i)
                        if (c.move(p, std::sin(a) * run / 72, std::cos(a) * run / 72, vz, 1.0f / 72)) std::memcpy(last[w], p, 12);
                    end[w] = p[2];
                }
                if (end[0] > s.p[2] - 1500 && end[1] > s.p[2] - 1500) continue;
                float g;
                const auto n = nav.locate(cells, s.p, 2000), m = nav.locate(cells, last[0], 2000);
                std::printf("CAE pintado %s Havok %s | %s | sale (%.0f %.0f %.0f), navmesh a %.0f, suelo Havok %s | %3.0f grados | pierde el suelo (%.0f %.0f %.0f), navmesh a %.0f; Havok en (%.0f %.0f %.0f)\n",
                            end[0] <= s.p[2] - 1500 ? "sí" : "no", end[1] <= s.p[2] - 1500 ? "sí" : "no", s.what.c_str(), s.p[0], s.p[1], s.p[2],
                            n ? n.off : -1.0f, hw.groundHeight(s.p[0], s.p[1], s.p[2] + 40, s.p[2] - 40, g) ? "sí" : "NO", a * 57.29578f,
                            last[0][0], last[0][1], last[0][2], m ? m.off : -1.0f, last[1][0], last[1][1], last[1][2]);
            }
    }
    // Desde dónde se cae al correr y no al andar: bordes que andando no se alcanzan en 3 s, o un fallo de la colisión
    for (const Fall& f : falls[1]) {
        bool also = false;
        for (const Fall& g : falls[0]) also = also || std::hypot(f.from[0] - g.from[0], f.from[1] - g.from[1]) < 60;
        if (also) continue;
        float near = 1e9f;
        const Door* door = nullptr;
        for (const Door& d : sc.doors)
            if (float l = std::hypot(f.from[0] - d.pos[0], f.from[1] - d.pos[1]); l < near) near = l, door = &d;
        std::printf("  cae solo corriendo desde (%.0f %.0f %.0f) hacia %.0f°; puerta más cercana %08X a %.0f%s\n", f.from[0], f.from[1],
                    f.from[2], f.angle, door ? door->refId : 0, near, door && door->inaccessible ? " (inaccesible)" : "");
    }
    if (bad) std::printf("%d comprobaciones MAL\n", bad);
    return bad ? 1 : 0;
}
