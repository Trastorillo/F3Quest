// f3info correr <carpeta Data> <celda>: andar y correr (world/player_move), los clics de los sticks y la colisión a esa
// velocidad: desde el inicio, las puertas y los personajes de la celda, en 16 direcciones y a 72, 36 y 10 fotogramas
// por segundo, cuenta las paredes atravesadas, las caídas del mundo y lo que se va por el aire.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/combat_anim.h"
#include "world/inventory.h"
#include "world/player_move.h"
#include "world/player_stats.h"
#include "world/stick_clicks.h"

using namespace f3;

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
    struct P { float p[3]; };
    std::vector<P> starts;
    auto add = [&](float x, float y, float z) {
        P s{{x, y, z}};
        float g;
        if (!cw.groundHeight(x, y, z + 40, z - 200, g)) return;
        s.p[2] = g;
        cw.pushOut(s.p);
        starts.push_back(s);
    };
    add(sc.spawn[0], sc.spawn[1], sc.spawn[2]);
    for (const Placement& p : sc.placements)
        if (p.actor) add(p.m[12] + 45, p.m[13], p.m[14]);
    for (const Door& d : sc.doors)
        for (int s : {-1, 1}) add(d.pos[0] + 70.0f * float(s), d.pos[1] + 70.0f * float(s), d.pos[2]);
    if (starts.size() > 40) {
        std::vector<P> some;
        for (size_t i = 0; i < 40; ++i) some.push_back(starts[i * starts.size() / 40]);
        starts = some;
    }
    std::printf("%s: %zu triángulos, %zu salidas x 16 direcciones, 3 s cada una\n", argv[3], cw.triangleCount(), starts.size());
    // Cada ritmo, en su hilo y con su copia de la colisión (sus consultas no se pueden hacer desde varios hilos)
    struct Fall { float from[3], angle; };
    const float rates[3] = {72, 36, 10};
    std::string text[2][3];
    std::vector<Fall> falls[2];
    auto runs = [&](int fi) {
        const CollisionWorld cw2 = cw;
        for (int si = 0; si < 2; ++si) {
            const float speed = si ? run : walk, fps = rates[fi];
            const float dt = 1 / fps;
            long crossed = 0, fell = 0, air = 0, frames = 0;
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
                        ++fell;
                        if (fi == 0) falls[si].push_back({{last[0], last[1], last[2]}, a * 57.29578f});
                    }
                }
            char buf[200];
            std::snprintf(buf, sizeof(buf), "  %5.0f u/s a %2.0f fps: %ld paredes atravesadas, %ld caídas al vacío, %.1f %% en el aire, %.0f u de media\n",
                        speed, fps, crossed, fell, 100.0 * double(air) / double(frames), dist / double(starts.size() * 16));
            text[si][fi] = buf;
        }
    };
    std::thread a(runs, 1), b(runs, 2);
    runs(0);
    a.join(), b.join();
    for (const auto& s : text)
        for (const std::string& l : s) std::printf("%s", l.c_str());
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
