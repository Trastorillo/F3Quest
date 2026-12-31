// f3info pantallas <carpeta Data> <salida> [partida.sav [partida vieja.sav]]: cada página del Pip-Boy tal como se pinta en la muñeca, con los menús y los
// datos de la copia del jugador, a <salida>\*.png. Monta una partida de prueba en Megatón (objetos, efectos, notas,
// misiones y sitios descubiertos), se mueve por las páginas con las mismas pulsaciones que en las gafas y comprueba que
// lo que se hace en ellas cambia la partida. Con el último argumento
// guarda esa partida en Megatón (sirve para f3info sistemas), y con una partida de una versión anterior comprueba que
// carga y que su mapa local empieza a oscuras ("-" en vez de partida.sav: sin guardar). Aquí solo hay EditorID.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "preview.h"
#include "hit_boxes.h"
#include "world/cabin_radio.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/game_world.h"
#include "world/pipboy_view.h"

using namespace f3;

namespace {
constexpr uint32_t P = CharacterSystem::kPlayerRef;
struct Quiet : GameView {
    void log(const std::string&) override {}
};
}  // namespace

int pantallasCommand(int argc, char** argv) {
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
    std::filesystem::create_directories(out + "/zonas");
    int bad = 0;
    auto check = [&](const char* what, bool ok) {
        std::printf("%-4s %s\n", ok ? "OK" : "MAL", what);
        bad += !ok;
    };
    auto F = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r) std::printf("     no está %s\n", edid);
        return r ? r->formId : 0u;
    };

    Quiet quiet;
    GameWorld world(esm, db, quiet);
    CharacterSystem cs(esm);
    if (!cs.load(&err)) return 1;
    cs.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
    GameHooks h;
    h.actors = &cs;
    h.character = &cs;
    world.setHooks(h);
    if (!world.newGame("MegatonCratersideSupply", "DialogueMegaton")) return 1;
    world.cellReady(true);
    auto run = [&](float secs) {
        for (float t = 0; t < secs; t += 0.1f) world.tick(0.1f), cs.tick(0.1f);
    };
    run(1);

    // Geometría para el mapa local: la celda interior o las de alrededor del jugador en la calle
    std::vector<std::unique_ptr<CollisionWorld>> solid;
    auto load = [&] {
        solid.clear();
        float me[3];
        world.refPos(P, me);
        const uint32_t cell = world.refCell(P);
        const Record* c = esm.byFormId(cell);
        const uint32_t w = c ? esm.worldOf(*c) : 0;
        if (!w) {
            CellScene sc;
            if (c && buildCell(esm, gd, esm.editorId(*c), sc, &err)) solid.push_back(std::make_unique<CollisionWorld>()), solid.back()->build(sc);
            return;
        }
        Worldspace ws;
        if (!ws.open(esm, w, &err)) return;
        LandTextures tex(esm, gd);
        const int cx = cellCoord(me[0]), cy = cellCoord(me[1]);
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                ExteriorCell ec;
                if (!buildExteriorCell(esm, gd, ws, tex, cx + x, cy + y, true, ec, &err)) continue;
                solid.push_back(std::make_unique<CollisionWorld>());
                solid.back()->build(ec.scene);
            }
    };
    cs.sceneTriangles = [&](const float lo[3], const float hi[3], std::vector<CollisionTri>& t) {
        for (const auto& s : solid) s->trianglesIn(lo, hi, t);
    };

    // Dentro, al lado de quien haya en la tienda
    for (const Record& r : esm.records())
        if (r.type == fourcc("ACHR") && world.refCell(r.formId) == world.refCell(P)) {
            float at[3];
            if (!world.refPos(r.formId, at)) continue;
            world.setPlayerPos(at, 2.2f);
            break;
        }

    // Partida de prueba
    for (const char* e : {"PipBoy", "Weap10mmPistol", "WeapHuntingRifle", "WeapBaseballBat", "WeapLaserPistol",
                          "ArmorCombat", "ArmorCombatHelmet", "ArmorVault101Security", "Lockpick"})
        if (const uint32_t f = F(e)) cs.addItem(P, f, 1, true);
    cs.addItem(P, F("WeapHuntingRifle"), 1, true);
    for (const auto& [e, n] : std::vector<std::pair<const char*, int>>{{"Ammo10mm", 120}, {"AmmoShotgunShell", 34}, {"Stimpak", 9}, {"RadAway", 3}, {"RadX", 2}, {"Jet", 1}, {"NukaCola", 4}, {"Caps001", 347}})
        if (const uint32_t f = F(e)) cs.addItem(P, f, n, true);
    int extra = 0;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("MISC") || extra >= 18) continue;
        const ItemInfo* in = cs.items().item(r.formId);
        if (in && in->playable && !in->name.empty() && !in->icon.empty() && ++extra) cs.addItem(P, r.formId, 1 + extra % 3, true);
    }
    int keys = 0;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("KEYM") || keys >= 5) continue;
        const ItemInfo* in = cs.items().item(r.formId);
        if (in && in->playable && !in->name.empty() && ++keys) cs.addItem(P, r.formId, 1, true);
    }
    cs.setItemCondition(P, F("Weap10mmPistol"), 0.62f);
    cs.setItemCondition(P, F("WeapHuntingRifle"), 0.35f);
    cs.setItemCondition(P, F("ArmorCombat"), 0.8f);
    cs.equipItem(P, F("PipBoy"), true, true);
    cs.equipItem(P, F("Weap10mmPistol"), false, true);
    cs.equipItem(P, F("ArmorCombat"), false, true);
    cs.setTags({av::SmallGuns, av::Lockpick, av::Science});
    int notes[4] = {0, 0, 0, 0};
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("NOTE")) continue;
        const ItemInfo* in = cs.items().item(r.formId);
        if (!in || in->name.empty() || in->noteType < 0 || in->noteType > 3 || (in->noteType == 1 && in->text.size() < 700 && notes[1] > 2)) continue;
        if (notes[in->noteType]++ < 4) cs.addNote(r.formId);
    }
    // Por EditorID: el orden de los nombres cambia con el idioma, y algunas ventajas abren un menú al ponerlas
    for (const char* e : {"ChemResistant", "DaddysBoy", "GrimReaperSprint", "Lawbringer", "NightPerson", "SizeMatters"})
        if (const uint32_t f = F(e)) cs.addPerk(f);
    cs.modMiscStat(1, 7), cs.modMiscStat(2, 3), cs.modMiscStat(3, 21), cs.modMiscStat(4, 5);
    // Sitios: como si los hubiera puesto un guion
    {
        int n = 0;
        for (const GameWorld::MapMarker& m : world.mapMarkers(true)) {
            ScriptCall c;
            c.op = 0x1055;  // ShowMap
            ScriptArg a;
            a.kind = ScriptArg::kForm, a.form = m.ref;
            c.args.push_back(a);
            a.kind = ScriptArg::kNumber, a.form = 0, a.num = n++ % 3 ? 1 : 0;
            c.args.push_back(a);
            world.call(c);
        }
    }
    // Misiones con destinos: se enseñan sus dos primeros objetivos
    std::set<std::pair<uint32_t, uint32_t>> shown, done;
    int quests = 0;
    for (const auto& [id, q] : db.quests) {
        size_t targets = 0;
        for (const QuestObjective& o : q.objectives) targets += o.targets.size();
        if (q.name.empty() || q.objectives.size() < 3 || targets < 3 || ++quests > 11) continue;
        for (size_t i = 0; i < 3; ++i) {
            shown.insert({id, uint32_t(q.objectives[i].index)});
            if (i == 0 || quests == 4) done.insert({id, uint32_t(q.objectives[i].index)});
        }
    }
    if (const Record* r = esm.byEditorId("MQ05"))  // una con muchos: no caben en la página
        for (const QuestObjective& o : db.quests.at(r->formId).objectives) shown.insert({r->formId, uint32_t(o.index)});
    cs.attachQuests(&db, &shown, &done);
    run(1);
    load();

    PipboyView view(gd);
    if (!view.load(&err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CharacterMenus& m = cs.menus();
    int n = 0;
    double slowest = 0;
    auto shot = [&](const char* name) {
        std::vector<uint8_t> px, rgb;
        const auto t0 = std::chrono::steady_clock::now();
        const PipState s = m.pipState();
        const auto t1 = std::chrono::steady_clock::now();
        view.render(s, px);
        const auto t2 = std::chrono::steady_clock::now();
        m.setTextEnd(view.textEnd());
        const double a = 1000 * std::chrono::duration<double>(t1 - t0).count(), b = 1000 * std::chrono::duration<double>(t2 - t1).count();
        slowest = std::max(slowest, a);
        for (size_t i = 0; i < px.size(); ++i)
            if (i % 4 != 3) rgb.push_back(px[i]);
        char file[80];
        std::snprintf(file, sizeof file, "/%02d_%s.png", ++n, name);
        writePng(out + file, PipboyView::kW, PipboyView::kH, rgb);
        drawHits(rgb, PipboyView::kW, PipboyView::kH, view.hits());
        writePng(out + "/zonas" + file, PipboyView::kW, PipboyView::kH, rgb);
        std::printf("%-24s datos %5.1f ms, dibujo %5.0f ms, %zu líneas\n", name, a, b, s.rows.size());
        return s;
    };
    auto go = [&](MenuInput in, int times = 1) { for (int i = 0; i < times; ++i) m.input(in); };
    using I = MenuInput;
    for (int i = 0; i < 8 && world.menuOpen(); ++i) world.pressButton(0), run(0.5f);  // avisos de ayuda del juego
    check("se abre", world.openPipBoy());
    const uint32_t stim = F("Stimpak");
    cs.damageAV(P, av::Health, 90);
    cs.damageAV(P, av::LeftAttackCondition, 60);
    cs.damageAV(P, av::RightMobilityCondition, 200);
    shot("estado_salud");
    const double before = cs.getAV(P, av::Health);
    const int stims = cs.playerInventory().count(stim);
    go(I::Accept);
    run(1);
    check("A gasta un estimulante y cura", cs.playerInventory().count(stim) == stims - 1 && cs.getAV(P, av::Health) > before);
    // Una parte concreta
    {
        auto limb = [&](int a) { return cs.getAV(P, a); };
        cs.restoreAV(P, av::Health, 1000);
        for (int a = av::PerceptionCondition; a <= av::BrainCondition; ++a) cs.restoreAV(P, a, 1000);
        cs.damageAV(P, av::Health, 60), cs.damageAV(P, av::LeftAttackCondition, 95), cs.damageAV(P, av::RightMobilityCondition, 50);
        go(I::Alt);
        PipState s = shot("estado_curar_parte");
        check("Y entra a elegir qué se cura, por lo peor", s.limb == 2);
        const double h0 = cs.getAV(P, av::Health), arm0 = limb(av::LeftAttackCondition), leg0 = limb(av::RightMobilityCondition);
        const int n0 = cs.playerInventory().count(stim);
        go(I::Accept);
        const double arm = limb(av::LeftAttackCondition) - arm0, body = cs.getAV(P, av::Health) - h0;
        std::printf("     brazo +%.1f, salud +%.1f\n", arm, body);
        const double want = 30 * (1 + cs.gameSetting("fMagicMedicineSkillMult", 2) * cs.getAV(P, av::Medicine) / 100);
        check("el estimulante va al brazo, con Medicina, y a la salud solo un resto", std::fabs(arm - want) < 0.1 && body > 0 && body < arm / 2);
        check("las otras partes no se curan y se gasta uno", limb(av::RightMobilityCondition) == leg0 && cs.playerInventory().count(stim) == n0 - 1);
        go(I::Up);
        s = m.pipState();
        go(I::Accept);
        check("en una parte sana no se gasta", s.limb == 0 && cs.playerInventory().count(stim) == n0 - 1);
        go(I::Down, 2);
        s = m.pipState();
        go(I::Accept);
        check("el stick llega a la otra pierna", s.limb == 5 && limb(av::RightMobilityCondition) > leg0);
        go(I::Back);
        check("B deja de curar sin cerrar", m.open() && m.pipState().limb < 0);
    }
    cs.radiate(P, 430);
    run(1);
    go(I::Down);
    shot("estado_radiacion");
    const double rads = cs.getAV(P, av::RadiationRads);
    go(I::Accept);
    run(1);
    check("A con la radiación gasta un RadAway", cs.getAV(P, av::RadiationRads) < rads);
    go(I::Alt);
    run(1);
    go(I::Down);
    shot("estado_efectos");
    go(I::Right);
    go(I::Down, 3);
    shot("special");
    go(I::Right);
    go(I::Down, 8);
    shot("habilidades");
    go(I::Right);
    shot("ventajas");
    go(I::Right);
    go(I::Down, 3);
    shot("general");

    // Con el láser: señalar un renglón lo elige sin mover la lista, y los demás botones hacen lo suyo
    const auto hit = [&](int kind, int index) -> const MenuHit* {
        for (const MenuHit& b : view.hits().all) if (b.kind == kind && b.index == index) return &b;
        return nullptr;
    };
    {
        m.setPointing(true);
        shot("laser_general");
        int seen = 0, moved = 0, wrong = 0;
        const std::vector<MenuHit> all = view.hits().all;
        for (const MenuHit& b : all) {
            if (b.kind != MenuHit::kRow) continue;
            ++seen;
            m.pointRow(b.index);
            const PipState s = m.pipState();
            std::vector<uint8_t> px;
            view.render(s, px);
            wrong += s.selected != b.index;
            const MenuHit* now = hit(MenuHit::kRow, b.index);
            moved += !now || std::fabs(now->y0 - b.y0) > 0.03f;
        }
        std::printf("     %d renglones a la vista\n", seen);
        check("señalar cada renglón lo elige, y se queda donde estaba", seen > 5 && !wrong && !moved);
        const float y = all.empty() ? 0 : hit(MenuHit::kRow, m.pipState().selected)->y0;
        const int was = m.pipState().selected;
        m.pointScroll(2, false);
        shot("laser_arrastrado");
        const MenuHit* now = hit(MenuHit::kRow, was + 2);
        check("arrastrar pasa la lista", m.pipState().selected == was + 2 && now && std::fabs(now->y0 - y) < 0.04f);
        m.pointTab(0, hit(MenuHit::kSub, -4) ? -4 : 0);
        check("la pestaña de abajo que se pulsa", m.pipState().sub == PipState::kStatus);
        shot("laser_estado");
        check("las seis partes del cuerpo y las tres páginas se pueden señalar", hit(MenuHit::kLimb, 0) && hit(MenuHit::kLimb, 5) && hit(MenuHit::kPick, 0) && hit(MenuHit::kPick, 2) && hit(MenuHit::kButton, int(I::Accept)));
        cs.damageAV(P, av::LeftAttackCondition, 60);
        m.pointLimb(2);
        const int n0 = cs.playerInventory().count(stim);
        const double arm = cs.getAV(P, av::LeftAttackCondition);
        check("la primera vez se elige la parte", m.pipState().limb == 2 && n0 > 0);
        m.pointLimb(2);
        check("y la segunda se cura", cs.getAV(P, av::LeftAttackCondition) > arm && cs.playerInventory().count(stim) == n0 - 1);
        m.pointRow(1);
        check("señalar otra página lo deja", m.pipState().limb < 0 && m.pipState().status == 1);
        m.pointTab(0, 4);
        m.setPointing(false);
    }
    go(I::NextTab);
    shot("armas");
    const uint32_t before1 = cs.playerWeapon();
    go(I::Down);
    go(I::Accept);
    shot("armas_otra");
    check("A cambia de arma", cs.playerWeapon() != before1);
    go(I::Alt);
    shot("armas_acciones");
    go(I::Back);
    check("B vuelve a la lista sin cerrar", m.open());
    {
        // Reparar: con los ajustes del juego, a mano. Estado de 0 a 10
        const uint32_t gun = F("WeapHuntingRifle");
        auto skill = [&](double v) { cs.setAV(P, av::Repair, v); return cs.getAV(P, av::Repair); };
        auto expect = [&](double a, double b, double sk) {
            return std::min(std::max(a, b) + 0.5 + 1.5 * sk / 100 + std::min(a, b) * 0.05, 4 + 6 * sk / 100) / 10;
        };
        for (const double want : {0.0, 40.0, 100.0}) {
            const double sk = skill(want);
            cs.addItem(P, gun, 3 - cs.playerInventory().count(gun), true);
            cs.setItemCondition(P, gun, 0.2f);
            const double good = expect(2, 2, sk);
            const int n0 = cs.playerInventory().count(gun);
            const bool did = cs.repairOwn(gun);
            const float c = cs.itemCondition(P, gun);
            std::printf("     Reparar %.0f: 20%% -> %.1f%% (debe dar %.1f%%), tope %.0f%%\n", sk, c * 100, good * 100, cs.repairLimit(P) * 100);
            check("reparar gasta el otro y deja el estado que toca", did && cs.playerInventory().count(gun) == n0 - 1 && std::fabs(c - good) < 0.001);
        }
        const double sk = skill(30);
        cs.setItemCondition(P, gun, float(cs.repairLimit(P)) - 0.03f);
        check("no pasa del tope de la habilidad", cs.repairOwn(gun) && std::fabs(cs.itemCondition(P, gun) - (0.4 + 0.006 * sk)) < 0.001);
        cs.addItem(P, gun, 1, true);
        cs.setItemCondition(P, gun, cs.repairLimit(P));
        const int n1 = cs.playerInventory().count(gun);
        check("en el tope ni se ofrece ni gasta nada", !cs.canRepair(gun) && !cs.repairOwn(gun) && cs.playerInventory().count(gun) == n1);
        // Con otra cosa de su lista de recambios
        uint32_t a = 0, b = 0;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("ARMO") || a) continue;
            const ItemInfo* in = cs.items().item(r.formId);
            if (!in || !in->playable || !in->repairList || in->health <= 0 || in->quest || cs.playerInventory().count(r.formId)) continue;
            for (uint32_t f : cs.items().formList(in->repairList)) {
                const ItemInfo* o = cs.items().item(f);
                if (o && f != r.formId && o->type == in->type && o->playable && o->health > 0 && !o->quest && !cs.playerInventory().count(f)) a = r.formId, b = f;
            }
        }
        if (a) {
            const double s2 = skill(50);
            cs.addItem(P, a, 1, true), cs.addItem(P, b, 1, true);
            cs.setItemCondition(P, a, 0.3f), cs.setItemCondition(P, b, 0.5f);
            std::printf("     %s con %s\n", cs.formName(a).c_str(), cs.formName(b).c_str());
            const bool did = cs.repairOwn(a, b);
            check("se repara con uno de su lista de recambios", did && !cs.playerInventory().count(b) && std::fabs(cs.itemCondition(P, a) - expect(3, 5, s2)) < 0.001);
            cs.equipItem(P, b, false, true);  // lo que se lleva puesto no se gasta
            check("lo puesto no sirve de recambio", !cs.repairOwn(a, b) && cs.playerInventory().count(b) == 1);
            cs.removeItem(P, a, 1, true), cs.removeItem(P, b, 1, true);
            cs.equipItem(P, F("ArmorCombat"), false, true);
        } else check("hay recambios en los datos", false);
        // Desde el menú
        skill(60);
        cs.addItem(P, gun, 2, true);
        cs.setItemCondition(P, gun, 0.3f);
        for (int i = 0; i < 12 && m.pipState().rows[size_t(m.pipState().selected)].text.find(cs.formName(gun)) != 0; ++i) go(i < 6 ? I::Up : I::Down);
        go(I::Alt);
        go(I::Down);
        shot("armas_reparar");
        check("la cantidad que se suelta tiene sus flechas", hit(MenuHit::kLess, 2) && hit(MenuHit::kMore, 2));
        const int n2 = cs.playerInventory().count(gun);
        go(I::Accept);
        check("se repara desde el Pip-Boy", cs.playerInventory().count(gun) == n2 - 1 && cs.itemCondition(P, gun) > 0.4f);
    }
    go(I::Right);
    shot("ropa");
    {
        // Los signos de la ficha: cada objeto de la lista frente a lo que se quitaría al ponérselo, con los números que se leen
        const uint32_t extra[] = {F("WeapMinigun"), F("WeapKnife"), F("ArmorLeather")};
        for (uint32_t f : extra) cs.addItem(P, f, 1, true);
        cs.setItemCondition(P, extra[2], 0.5f);
        struct Seen { uint32_t form; bool worn; int value; std::string sign; };
        auto walk = [&](ItemKind kind) {
            std::vector<Seen> all;
            go(I::Up, 80);
            for (int i = 0; i < 80; ++i, go(I::Down)) {
                const PipState s = m.pipState();
                if (s.selected != i) break;
                const std::string& t = kind == ItemKind::Weapon ? s.item.damage : s.item.dr;
                Seen e{0, false, std::atoi(t.c_str()), t.find(' ') == std::string::npos ? "" : t.substr(t.find(' ') + 1)};
                for (const InvEntry& x : cs.playerInventory().items())
                    if (const ItemInfo* in = cs.items().item(x.form); in && in->kind == kind && in->playable && s.rows[size_t(i)].text.rfind(cs.formName(x.form), 0) == 0)
                        e.form = x.form, e.worn = x.equipped;
                all.push_back(e);
            }
            return all;
        };
        auto signs = [&](const std::vector<Seen>& all, bool weapon) {
            int up = 0, down = 0, wrong = 0;
            for (const Seen& e : all) {
                int off = 0;
                bool any = false;
                for (const Seen& o : all)
                    if (o.worn && o.form != e.form && (weapon || (cs.items().item(o.form)->slots & cs.items().item(e.form)->slots))) off += o.value, any = true;
                const std::string want = e.worn || !any || e.value == off ? "" : e.value > off ? "(+)" : "(-)";
                if (e.sign != want) ++wrong;
                up += e.sign == "(+)", down += e.sign == "(-)";
                std::printf("   %-28s %4d %-3s %s\n", cs.formName(e.form).c_str(), e.value, e.sign.c_str(), e.worn ? "puesto" : "");
            }
            std::printf("   %d mejores, %d peores, %d mal\n", up, down, wrong);
            return !wrong && up + down > 0;
        };
        auto pick = [&](uint32_t f, const char* name) {
            go(I::Up, 80);
            for (int i = 0; i < 80 && m.pipState().rows[size_t(m.pipState().selected)].text.rfind(cs.formName(f), 0) != 0; ++i) go(I::Down);
            const PipState s = shot(name);
            if (!view.cardFits()) check("el número y su signo caben en la casilla", false);
            return s;
        };
        check("la ropa se compara con la puesta", signs(walk(ItemKind::Apparel), false));
        check("peor que la puesta, (-)", pick(extra[2], "ropa_peor").item.dr.find("(-)") != std::string::npos);
        {
            const uint32_t best = F("ArmorCombat");
            const float worn = cs.itemCondition(P, best);
            cs.setItemCondition(P, best, 1);
            cs.equipItem(P, extra[2], false, true);
            check("mejor que la puesta, (+)", pick(best, "ropa_mejor").item.dr.find("(+)") != std::string::npos);
            cs.equipItem(P, best, false, true);
            cs.setItemCondition(P, best, worn);
        }
        go(I::Left);
        const uint32_t held = cs.playerWeapon();
        cs.equipItem(P, F("WeapHuntingRifle"), false, true);
        check("las armas se comparan con la empuñada", signs(walk(ItemKind::Weapon), true));
        check("mejor, (+)", pick(extra[0], "arma_mejor").item.damage.find("(+)") != std::string::npos);
        check("peor, (-)", pick(extra[1], "arma_peor").item.damage.find("(-)") != std::string::npos);
        {
            // El DAM de las automáticas y las explosivas, a mano con los datos de cada arma (habilidad 100 y estado entero)
            const char* const kAuto[] = {"WeapMinigun", "Weap10mmSubmachineGun", "WeapChineseAssaultRifle", "WeapAssaultRifle", "WeapGatlingLaser"};
            const int kWant[] = {75, 37, 51, 38, 128};
            for (int i = 0; i < 5; ++i) {
                const uint32_t f = F(kAuto[i]);
                const WeaponStats* w = cs.weaponStats(f);
                const double was = w ? cs.getAV(P, int(w->skill)) : 0;
                const bool had = cs.playerInventory().count(f) > 0;
                if (!had) cs.addItem(P, f, 1, true);
                const float cond = cs.itemCondition(P, f);
                cs.setItemCondition(P, f, 1);
                if (w) cs.setAV(P, int(w->skill), 100);
                const int got = std::atoi(pick(f, (std::string("dam_") + kAuto[i]).c_str()).item.damage.c_str());
                std::printf("   %s: DAM %d, el del original %d\n", kAuto[i], got, kWant[i]);
                check("el DAM de la automática es el del original", got == kWant[i]);
                if (w) cs.setAV(P, int(w->skill), was);
                cs.setItemCondition(P, f, cond);
                if (!had) cs.removeItem(P, f, 1, true);
            }
            for (const char* e : {"WeapFatMan", "WeapMissileLauncher", "WeapGrenadeFrag"})
                if (const uint32_t f = F(e)) {
                    const bool had = cs.playerInventory().count(f) > 0;
                    if (!had) cs.addItem(P, f, 1, true);
                    const std::string d = pick(f, (std::string("dam_") + e).c_str()).item.damage;
                    std::printf("   %s: DAM %s\n", e, d.c_str());
                    check("la explosiva cuenta su explosión", std::atoi(d.c_str()) > 40 && d.find("(+)") != std::string::npos);
                    if (!had) cs.removeItem(P, f, 1, true);
                }
        }
        const std::string own = pick(F("WeapHuntingRifle"), "arma_empunada").item.damage;
        check("la empuñada, sin signo", !own.empty() && own.find('(') == std::string::npos);
        if (held) cs.equipItem(P, held, false, true);
        for (uint32_t f : extra) cs.removeItem(P, f, 1, true);
        go(I::Right);
    }
    go(I::Right);
    shot("ayuda");
    go(I::Right);
    go(I::Down, 12);
    shot("varios");
    go(I::Down, 60);
    shot("varios_llavero");
    go(I::Accept);
    {
        const PipState s = shot("llavero");
        check("las llaves van juntas en el llavero", keys && s.keyring && int(s.rows.size()) == keys);
        go(I::Back);
        check("B cierra el llavero, no el Pip-Boy", m.open() && !m.pipState().keyring && m.pipState().buttonA == "Open");
    }
    go(I::Right);
    shot("municion");
    go(I::Alt);
    go(I::Down);
    go(I::Left, 2);
    shot("municion_soltar");
    {
        const PipState s = m.pipState();
        const int total = cs.playerInventory().count(F("Ammo10mm"));
        go(I::Accept);
        check("se sueltan los que se dicen", s.rows.size() >= 2 && cs.playerInventory().count(F("Ammo10mm")) == total - (total - 20 < 1 ? 1 : total - 20));
    }

    go(I::NextTab);
    shot("mapa_local_dentro");
    {
        // Marcador puesto dentro de la tienda: en el mapa grande sale donde está su puerta a la calle
        float me[3], big[3], on[3], yaw0;
        world.refPos(P, me);
        world.setMarker(false, me[0], me[1]);
        world.playerOnMap(on, yaw0);
        check("marcado en un interior, sale en el mundial por su puerta", world.marker(true, big) && std::hypot(big[0] - on[0], big[1] - on[1]) < 8000);
        world.clearMarker();
    }
    go(I::Right);
    shot("mapa_mundial");
    go(I::Alt);
    shot("mapa_mundial_cerca");
    go(I::Alt);
    shot("mapa_mundial_lejos");
    {
        m.setPointing(true);
        shot("laser_mapa");
        const PipState s0 = m.pipState();
        m.pointMap(0.1f, 0.05f);
        const PipState s1 = m.pipState();
        std::printf("     centro del mapa: %.3f %.3f -> %.3f %.3f, zoom %.1f\n", s0.atU, s0.atV, s1.atU, s1.atV, s1.zoom);
        check("arrastrar el mapa lo lleva con el dedo", s1.atU < s0.atU - 0.05f && s1.atV < s0.atV - 0.02f);
        const MenuHit* dot = nullptr;
        for (const MenuHit& b : view.hits().all) if (b.kind == MenuHit::kDot) dot = &b;
        check("las marcas se señalan", dot != nullptr);
        if (dot) {
            const int row = dot->index;
            m.pointRow(row);
            check("y pulsar una la elige", m.pipState().selected == row);
        }
        m.pointRow(s0.selected);
        m.setPointing(false);
    }
    go(I::Right);
    go(I::Down);
    shot("misiones");
    {   // La misión con más objetivos: los de abajo se leen con el stick derecho
        const int rows = int(m.pipState().rows.size());
        size_t most = 0;
        int which = 0;
        const int first = m.pipState().selected;
        go(I::Up, rows);
        for (int i = 0; i < rows; ++i) {
            const PipState s = m.pipState();
            size_t letters = 0;
            for (const PipRow& r : s.objectives) letters += r.text.size() + 20;
            if (letters > most) most = letters, which = s.selected;
            go(I::Down);
        }
        go(I::Up, rows);
        for (int i = 0; i < rows && m.pipState().selected != which; ++i) go(I::Down);
        shot("objetivos_arriba");
        const int end = view.textEnd();
        for (int i = 0; i < 100; ++i) m.pan(0, -1, 0.05f);
        const PipState low = shot("objetivos_abajo");
        check("los objetivos que no caben se bajan con el stick derecho", end > 0 && low.scroll == end);
        for (int i = 0; i < 100; ++i) m.pan(0, 1, 0.05f);
        check("y vuelven arriba", m.pipState().scroll == 0);
        for (int i = 0; i < 100; ++i) m.pan(0, -1, 0.05f);
        go(rows > 1 && which + 1 < rows ? I::Down : I::Up);
        check("otra misión empieza por arriba", m.pipState().scroll == 0);
        for (int i = 0; i < 2 * rows && m.pipState().selected != first; ++i) go(m.pipState().selected < first ? I::Down : I::Up);
    }
    go(I::Accept);
    const uint32_t active = m.activeQuest();
    go(I::Alt);
    check("Y en una misión abre el mapa", m.pipState().sub == PipState::kWorldMap && active);
    shot("mision_en_el_mapa");
    go(I::Right, 2);
    int k = 0;
    for (const uint32_t id : cs.noteList()) {
        const ItemInfo* in = cs.items().item(id);
        const PipState s = m.pipState();
        if (in && in->noteType == 1 && s.text.size() > 700) break;
        go(I::Down), ++k;
    }
    shot("nota_texto");
    go(I::Accept);
    go(I::Down, 3);
    shot("nota_leyendo");
    go(I::Back);
    check("B deja de leer sin cerrar", m.open() && !m.pipState().reading);
    for (size_t i = 0; i < cs.noteList().size() * 2 && m.pipState().image.empty(); ++i) go(i < cs.noteList().size() ? I::Up : I::Down);
    shot("nota_imagen");
    // Holocinta: suena sin cerrar y se para
    for (size_t i = 0; i < cs.noteList().size() * 2 && m.pipState().buttonA != "Play Audio"; ++i) go(i < cs.noteList().size() ? I::Up : I::Down);
    go(I::Accept);
    check("la holocinta suena con el Pip-Boy abierto", m.open() && world.notePlaying());
    run(0.3f);
    {
        const PipState s = shot("nota_sonando");
        check("y se puede parar", s.buttonA == "Stop Audio");
        go(I::Accept);
        check("parada", m.open() && !world.notePlaying());
        go(I::Accept);
        run(120);
        check("acaba sola con el Pip-Boy abierto", m.open() && !world.notePlaying());
        go(I::Accept);
        go(I::Back);
        check("al cerrar sigue sonando", !m.open() && world.notePlaying());
        world.stopNote();
        world.openPipBoy();
        go(I::Alt);
        check("sin notas de la misión activa, el filtro lo dice", m.pipState().rows.empty() && !m.pipState().text.empty());
        // Una misión con notas suyas pasa a ser la activa
        uint32_t quest = 0;
        size_t mine = 0;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("NOTE") || mine >= 3) continue;
            const ItemInfo* in = cs.items().item(r.formId);
            for (uint32_t q : in ? in->noteQuests : std::vector<uint32_t>{})
                if (auto qi = db.quests.find(q); qi != db.quests.end() && !qi->second.objectives.empty() && !in->name.empty() && (!quest || quest == q)) {
                    quest = q;
                    cs.addNote(r.formId), ++mine;
                }
        }
        if (quest) shown.insert({quest, uint32_t(db.quests.at(quest).objectives[0].index)});
        m.setActiveQuest(quest);
        size_t want = 0;
        for (uint32_t id : cs.noteList()) {
            const auto& q = cs.items().item(id)->noteQuests;
            want += std::find(q.begin(), q.end(), quest) != q.end();
        }
        const PipState f = shot("notas_mision_activa");
        check("el filtro deja solo las de la misión activa", want && f.buttonY == "Show All Notes" && f.rows.size() == want);
        go(I::Alt);
        check("y vuelve a enseñarlas todas", m.pipState().rows.size() == cs.noteList().size());
        size_t dim = 0;
        for (const PipRow& r : m.pipState().rows) dim += r.dim;
        check("las leídas se ven apagadas", dim >= 2 && dim < cs.noteList().size());
    }
    go(I::Right);
    go(I::Accept);
    const PipState radio = shot("radio");
    check("la radio se enciende desde su página", radio.rows.empty() || world.station() != 0);
    go(I::Accept);
    check("y se apaga", world.station() == 0);
    go(I::Back);
    check("B cierra", !m.open());

    // En la calle: radio, mapa local del pueblo y viaje
    world.crossDoor(0x00003A43);
    run(1);
    world.cellReady(true);
    load();
    std::printf("     en la calle: %zu trozos de escenario\n", solid.size());
    {
        ScriptCall c;
        c.op = 0x1021;  // Enable: la enciende un guion al salir del Refugio
        c.target = F("RadioEnclaveREF");
        world.call(c);
    }
    run(2);
    for (int i = 0; i < 8 && world.menuOpen(); ++i) world.pressButton(0), run(0.5f);
    if (argc > 4 && std::string(argv[4]) != "-")
        if (FILE* f = std::fopen(argv[4], "wb")) {
            const std::vector<uint8_t> b = world.saveGame();
            std::fwrite(b.data(), 1, b.size(), f);
            std::fclose(f);
        }
    for (int i = 0; i < 8 && world.menuOpen(); ++i) world.pressButton(0), run(0.5f);
    check("se abre en la calle", world.openPipBoy());
    check("vuelve por donde se quedó", m.pipState().tab == PipState::kData && m.pipState().sub == PipState::kRadio);
    {
        const PipState s = m.pipState();
        std::printf("     %zu emisoras\n", s.rows.size());
        go(I::Accept);
        run(1);
        shot("radio_encendida");
        check("la radio suena desde su página", s.rows.size() >= 2 && world.station() != 0);
        const float w0 = m.pipState().wave;
        run(0.2f);
        check("la onda se mueve", m.pipState().wave != w0);
        shot("radio_onda");
        // La radio mundial, con un reproductor de mentira
        RadioLine line;
        std::string asked = "nada", played = "nada";
        line.look = [&](const std::string& c) { asked = c; };
        line.play = [&](const std::string& id) { played = id; };
        cs.worldRadio = &line.pip;
        const auto id = [](int i) { char b[40]; std::snprintf(b, sizeof b, "%08x-1111-2222-3333-444444444444", i + 1); return std::string(b); };
        const auto tick = [&] {
            if (world.station()) line.pip.off();
            line.pip.aboard(m.airOpen() || line.pip.tuned().on()), line.update(0.1f), world.outsideRadio = line.on();
            if (line.pip.changed()) m.airChanged();
        };
        go(I::Down, 20);
        const PipState last = m.pipState();
        check("World Radio, la última de la lista", last.rows.size() == s.rows.size() + 1 && last.rows.back().text == "World Radio" && last.buttonA == "Open");
        go(I::Accept), tick();
        shot("radio_mundial_busca");
        check("pide las más oídas, y la del juego sigue", asked.empty() && m.pipState().text == "Searching the world..." && world.station() != 0);
        std::string list = "\n";
        const char* const names[] = {"Classic Swing FM", "\xd0\xa0\xd0\xb0\xd0\xb4\xd0\xb8\xd0\xbe \xd0\x9c\xd0\xb8\xd1\x80", "Radio Espa\xc3\xb1" "a", "BBC World Service", "Jazz & Blues 24h"};
        for (int i = 0; i < 200; ++i) list += id(i) + "\t" + names[i % 5] + (i < 5 ? "" : " " + std::to_string(i)) + "\tES\n";
        line.give(list), tick();
        check("llegan 200, con letras que el juego tiene", m.pipState().rows.size() == 201 && m.pipState().rows[2].text == "Radio Mir");
        const int first = m.pipState().selected;
        go(I::Accept), tick();
        check("A la pone y apaga la del juego", first == 1 && played == id(0) && !world.station() && world.outsideRadio && m.pipState().buttonA == "Turn Off");
        line.hear(CabinRadio::kOn, "Classic Swing FM"), tick();
        shot("radio_mundial");
        check("sale la onda", m.pipState().tuned);
        go(I::Back), check("B vuelve a las del juego", m.open() && !m.airOpen() && m.pipState().rows.back().mark && m.pipState().selected == int(s.rows.size()));
        tick(), check("y sigue sonando", played == id(0) && line.on());
        // A bordo manda la de la cabina; al bajar vuelve la suya
        line.cabin.aboard(true), line.update(0.1f);
        check("a bordo, sin nada puesto, sigue la suya", played == id(0));
        line.give(list), line.cabin.press({0, 0, 0, 0, MenuHit::kRow, 7}), line.update(0.1f);
        check("la de la cabina la tapa", played == id(7));
        line.cabin.aboard(false), line.update(0.1f);
        check("y al bajar vuelve", played == id(0));
        go(I::Accept), tick(), go(I::Alt), tick();
        check("Y, los países", asked == "?" && line.pip.countries());
        line.give("?\nES\tSpain\t900\nJP\tJapan\t300\n"), tick();
        shot("radio_paises");
        go(I::Down), go(I::Accept), tick();
        check("A abre uno, sin parar la que suena", asked == "JP" && played == id(0));
        line.give("JP\n!"), tick();
        check("sin internet se dice", m.pipState().text.rfind("No internet", 0) == 0);
        go(I::Back), go(I::Up, 30), go(I::Accept), tick();
        check("poner una del juego apaga la mundial", world.station() != 0 && played.empty() && !line.on() && !world.outsideRadio);
        cs.worldRadio = nullptr;
        go(I::Accept);
        world.tune(0);
    }
    go(I::Right);
    shot("mapa_local_fuera");
    {
        // La flecha va hacia donde se mira, aunque el cuerpo no gire
        float here[3], yaw = 0;
        world.refPos(P, here);
        const char* const kWay[4] = {"flecha_norte", "flecha_este", "flecha_sur", "flecha_oeste"};
        bool all = true;
        for (int i = 0; i < 4; ++i) {
            world.setPlayerPos(here, 0.3f);
            world.setPlayerLook(float(i) * 1.5707963f);
            all = all && std::fabs(m.pipState().yaw - float(i) * 1.5707963f) < 1e-4f && m.mapHeading(yaw) && yaw == m.pipState().yaw;
            shot(kWay[i]);
        }
        check("la flecha del mapa mira hacia donde se mira", all);
    }
    go(I::Alt, 2);
    shot("mapa_local_niebla");
    {
        const PipState s = m.pipState();
        float lo = 1, hi = 0;
        for (float f : s.local->fog) lo = std::min(lo, f), hi = std::max(hi, f);
        check("lo lejano está a oscuras y lo cercano no", lo == 0 && hi == 1);
        // Andar descubre: se vuelve a donde se estaba y sigue visto
        float me[3];
        world.refPos(P, me);
        const float far[3] = {me[0] + 2500, me[1], me[2]};
        const int gx = int(std::floor((me[0] + 2500) / 256)), gy = int(std::floor(me[1] / 256));
        const float before2 = world.seenAt(gx, gy);
        go(I::Back);
        world.setPlayerPos(far, 0);
        run(2);
        world.setPlayerPos(me, 0);
        run(1.2f);
        check("andar descubre el mapa", before2 == 0 && world.seenAt(gx, gy) == 1);
        world.openPipBoy();
        shot("mapa_local_tras_andar");
    }
    // Marcador: se pone en el local, se ve en los dos, se mueve en el grande y se quita
    go(I::Accept);
    go(I::Up, 6), go(I::Right, 5);
    shot("marcador_poniendo");
    float mk[3], mk2[3];
    check("aún no hay marcador", !world.marker(false, mk));
    go(I::Accept);
    check("A lo pone", m.open() && world.marker(false, mk));
    shot("marcador_local");
    go(I::Right);
    {
        const PipState s = m.pipState();
        const bool both = std::any_of(s.dots.begin(), s.dots.end(), [](const PipDot& d) { return d.kind == PipDot::kMarker; });
        check("también sale en el mundial", both);
    }
    for (int i = 0; i < 40 && m.pipState().buttonA != "Move or Remove"; ++i) go(I::Down);
    shot("marcador_mundial");
    world.marker(true, mk);
    go(I::Accept);
    go(I::Left, 6), go(I::Down, 3);
    shot("marcador_moviendo");
    go(I::Accept);
    check("se mueve", world.marker(true, mk2) && std::hypot(mk[0] - mk2[0], mk[1] - mk2[1]) > 5000);
    go(I::Accept);
    go(I::Right);
    go(I::Back);
    check("B lo deja como estaba", m.open() && world.marker(true, mk) && mk[0] == mk2[0]);
    {
        // Guardar y cargar
        go(I::Back);
        float me[3];
        world.refPos(P, me);
        const int gx = int(std::floor((me[0] + 2500) / 256)), gy = int(std::floor(me[1] / 256));
        const std::vector<uint8_t> save = world.saveGame();
        world.clearMarker();
        const bool ok = world.loadGame(save, &err);
        world.cellReady(true);
        cs.attachQuests(&db, &shown, &done);
        check("la partida guarda el marcador y lo descubierto", ok && world.marker(true, mk) && mk[0] == mk2[0] && world.seenAt(gx, gy) == 1);
        size_t read = 0;
        for (uint32_t id : cs.noteList()) read += cs.noteRead(id);
        check("y las notas leídas", read >= 2);
        check("guardar otra vez da lo mismo", world.saveGame().size() == save.size());
        run(1);
        for (int i = 0; i < 8 && world.menuOpen(); ++i) world.pressButton(0), run(0.5f);
        world.openPipBoy();
    }
    for (int i = 0; i < 40 && m.pipState().buttonA != "Move or Remove"; ++i) go(I::Down);
    go(I::Accept);
    go(I::Alt);
    check("Y lo quita", m.open() && !world.marker(true, mk));
    go(I::Left);
    go(I::Down);
    shot("mapa_local_fuera_lejos");
    go(I::Right);
    for (int i = 0; i < 200; ++i) {
        const PipState s = m.pipState();
        if (s.buttonA == "Travel") break;
        go(I::Down);
    }
    {
        // Los botones de las gafas: X al mapa y al local, los gatillos cambian de pestaña y el stick derecho lo arrastra
        go(I::PrevTab);
        check("el gatillo izquierdo, la pestaña de antes", m.pipState().tab == PipState::kItems);
        go(I::NextTab), go(I::NextTab), go(I::NextTab), go(I::NextTab);
        check("el derecho da la vuelta", m.pipState().tab == PipState::kData);
        go(I::PrevTab);
        go(I::Map);
        check("X, al mapa del mundo", m.pipState().tab == PipState::kData && m.pipState().sub == PipState::kWorldMap && m.mapShown());
        go(I::Map);
        check("y otra vez, al local", m.pipState().sub == PipState::kLocalMap);
        const PipState l0 = m.pipState();
        m.pan(1, 0, 0.1f);
        check("el local se arrastra", m.pipState().atU > l0.atU + 0.01f);
        go(I::Map);
        const PipState w0 = m.pipState();
        for (int i = 0; i < 5; ++i) m.pan(0, 1, 0.05f);
        const PipState w1 = m.pipState();
        check("y el del mundo, hacia el norte", w1.atV < w0.atV - 0.005f && std::fabs(w1.atU - w0.atU) < 0.001f);
        go(I::Alt);
        check("ampliar no lo mueve", std::fabs(m.pipState().atV - w1.atV) < 0.001f && m.pipState().zoom != w1.zoom);
        go(I::Alt), go(I::Alt);
        go(I::Back);
        check("B vuelve a la lista", m.open() && std::fabs(m.pipState().atV - w0.atV) < 0.001f);
        // Hasta un sitio conocido, arrastrando: queda elegido, y A pide confirmar el viaje
        PipDot goal;
        for (const PipDot& q : m.pipState().dots) if (q.kind == PipDot::kPlace) goal = q;
        for (int i = 0; i < 2000; ++i) {
            const PipState s = m.pipState();
            const float du = goal.u - s.atU, dv = goal.v - s.atV, n = std::hypot(du, dv);
            if (n < 0.004f) break;
            m.pan(du / n, -dv / n, std::min(0.02f, n * 0.5f));
        }
        const PipState s = m.pipState();
        shot("mapa_arrastrado");
        check("sobre un sitio conocido, A viaja", s.buttonA == "Travel" && s.highlight == goal.name);
        go(I::Accept);
        check("y pide confirmarlo", m.open() && m.pipState().buttonA == "Sure? Travel");
        go(I::Back);
        check("B dice que no", m.open());
    }
    float a[3], b[3], yaw;
    world.playerOnMap(a, yaw);
    go(I::Down, 12);
    while (m.open() && m.pipState().buttonA != "Travel" && ++k < 400) go(I::Down);
    go(I::Accept);
    shot("viaje_confirmar");
    check("la primera pulsación no viaja", m.open());
    go(I::Accept);
    world.playerOnMap(b, yaw);
    check("la segunda sí", !m.open() && std::hypot(a[0] - b[0], a[1] - b[1]) > 1000);
    if (argc > 5) {
        std::vector<uint8_t> bytes;
        if (FILE* f = std::fopen(argv[5], "rb")) {
            uint8_t buf[65536];
            for (size_t got; (got = std::fread(buf, 1, sizeof buf, f)) > 0;) bytes.insert(bytes.end(), buf, buf + got);
            std::fclose(f);
        }
        const uint32_t version = bytes.size() > 8 ? bytes[4] | bytes[5] << 8 : 0;
        const bool ok = world.loadGame(bytes, &err);
        std::printf("     partida vieja: versión %u, %s\n", version, ok ? "cargada" : err.c_str());
        check("una partida anterior carga, sin marcador", ok && version < 10 && !world.marker(true, a));
        world.cellReady(true);
        run(1.5f);
        load();
        for (int i = 0; i < 8 && world.menuOpen(); ++i) world.pressButton(0), run(0.5f);
        check("y se abre el Pip-Boy", world.openPipBoy());
        for (int i = 0; i < 9 && m.pipState().tab != PipState::kData; ++i) go(I::NextTab);
        for (int i = 0; i < 9 && m.pipState().sub != PipState::kLocalMap; ++i) go(I::Right);
        shot("partida_vieja_mapa");
        const std::vector<uint8_t> now = world.saveGame();
        check("y se guarda con la versión nueva", now.size() > 8 && now[4] == 10 && world.loadGame(now, &err));
    }
    std::printf("datos de una página: %.1f ms como mucho. %s\n", slowest, bad ? "HAY FALLOS" : "todo bien");
    return bad ? 1 : 0;
}
