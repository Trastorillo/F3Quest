// f3info pantallas <carpeta Data> <salida> [partida.sav]: cada página del Pip-Boy tal como se pinta en la muñeca, con los menús y los
// datos de la copia del jugador, a <salida>\*.png. Monta una partida de prueba en Megatón (objetos, efectos, notas,
// misiones y sitios descubiertos), se mueve por las páginas con las mismas pulsaciones que en las gafas y comprueba que
// lo que se hace en ellas cambia la partida. Con el último argumento
// guarda esa partida en Megatón (sirve para f3info sistemas). Aquí solo hay EditorID.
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
    std::filesystem::create_directories(out);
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
    int perks = 0;
    for (uint32_t f : cs.effects().playablePerks())
        if (++perks % 9 == 0 && perks < 60) cs.addPerk(f);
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
    go(I::Right);
    shot("ropa");
    go(I::Right);
    shot("ayuda");
    go(I::Right);
    go(I::Down, 12);
    shot("varios");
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
    go(I::Right);
    shot("mapa_mundial");
    go(I::Alt);
    shot("mapa_mundial_cerca");
    go(I::Alt);
    shot("mapa_mundial_lejos");
    go(I::Right);
    go(I::Down);
    shot("misiones");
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
    if (argc > 4)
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
        world.tune(0);
    }
    go(I::Right);
    shot("mapa_local_fuera");
    go(I::Alt, 2);
    go(I::Down);
    shot("mapa_local_fuera_lejos");
    go(I::Right);
    for (int i = 0; i < 200; ++i) {
        const PipState s = m.pipState();
        if (s.buttonA == "Viajar") break;
        go(I::Down);
    }
    float a[3], b[3], yaw;
    world.playerOnMap(a, yaw);
    go(I::Down, 12);
    while (m.open() && m.pipState().buttonA != "Viajar" && ++k < 400) go(I::Down);
    go(I::Accept);
    shot("viaje_confirmar");
    check("la primera pulsación no viaja", m.open());
    go(I::Accept);
    world.playerOnMap(b, yaw);
    check("la segunda sí", !m.open() && std::hypot(a[0] - b[0], a[1] - b[1]) > 1000);
    std::printf("datos de una página: %.1f ms como mucho. %s\n", slowest, bad ? "HAY FALLOS" : "todo bien");
    return bad ? 1 : 0;
}
