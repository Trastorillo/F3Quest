// f3info premio <Data>: las figuras de origami encontradas (GameWorld::foundOrigami), el kit que dan cada tres, los trofeos y lo
// que hace el kit con la servoarmadura (CharacterSystem::useRepairKit)
#include "coop_player.h"
#include "data/own_records.h"
#include "world/origami.h"

namespace {
struct Told : Player {
    using Player::Player;
    std::vector<MessageBox> boxes;
    void showMessage(const MessageBox& m) override { boxes.push_back(m); }
    MessageBox last() const { return boxes.empty() ? MessageBox{} : boxes.back(); }
};
}  // namespace

int premioCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, argv[2], &err)) return std::printf("%s\n", err.c_str()), 1;
    QuestDb db;
    if (!db.load(esm, &err)) return std::printf("%s\n", err.c_str()), 1;
    const Record* kit = esm.byFormId(kRepairKit);
    check(kit && esm.byEditorId("F3QPowerArmorRepairKit") == kit, "el kit se encuentra por su número y por su nombre");
    check(std::none_of(esm.records().begin(), esm.records().end(), [](const Record& r) { return r.formId >> 24 == 0xF3; }), "y no cambia cuántos registros hay");

    Told p(esm, db, "Uno");
    if (!check(p.start(), "empieza una partida")) return 1;
    const std::vector<uint8_t> before = p.w->saveGame();
    const auto kits = [&] { return p.cs.itemCount(P, kRepairKit); };

    std::set<std::string> names;
    for (const OrigamiSpot& s : origamiSpots()) names.insert(s.figure);
    check(names.size() == origamiSpots().size(), "cada figura sale una vez: " + std::to_string(names.size()));
    for (const OrigamiSpot& s : againSpots()) {
        check(names.count(s.figure) && esm.byEditorId(s.cell), std::string("la repetida es de las que cuentan, en una celda del juego: ") + s.figure);
        const float eye[3] = {s.x - 60, s.y, s.z + 40}, dir[3] = {0.83f, 0, -0.55f};
        bool direct = false;
        const OrigamiSpot* o = aimedOrigami(s.cell, eye, s.z - 55, dir, &direct);
        check(!origamiCount() || (o == &s && direct), "y se lee al mirarla");
    }
    size_t n = 0;
    int wrong = 0, collector = 0, master = 0;
    std::vector<uint8_t> half;
    for (const std::string& f : names) {
        p.boxes.clear();
        p.w->foundOrigami(f);
        ++n;
        const MessageBox m = p.last();
        const bool prize = n % 3 == 0, box = prize || n == names.size();
        wrong += kits() || p.w->kitsOwed() != int(n / 3) || p.w->origamiFound() != n || m.text.find(std::to_string(n) + " of 26") != 0;
        wrong += box != (m.kind == MessageBox::kMessage) && box != p.w->menuOpen();
        wrong += box && (m.title.find("Trophy: ") != 0 || prize != (m.text.find("has a Power Armor Repair Kit for you") != std::string::npos));
        collector += m.title == "Trophy: Origami Collector", master += m.title == "Trophy: Origami Master";
        if (n <= 3 || box && n >= 24 || n == 25) std::printf("    [%s] %s\n", m.title.c_str(), m.text.c_str());
        if (p.w->menuOpen()) p.w->pressButton(0);
        const size_t shown = p.boxes.size();
        p.w->foundOrigami(f);
        wrong += p.boxes.size() != shown || p.w->kitsOwed() != int(n / 3);  // leerla otra vez no da nada
        if (n == 10) half = p.w->saveGame();
    }
    check(!wrong && collector == 8 && master == 1, "las 26: 8 kits esperando, 8 trofeos y el final; repetir no cuenta");
    p.w->foundOrigami("no_es_una_figura");
    check(p.w->origamiFound() == 26, "una que no existe no cuenta");

    check(p.w->loadGame(half, &err) && p.w->origamiFound() == 10 && p.cs.origamiFound() == 10 && p.w->kitsOwed() == 3, "se guarda: con 10 encontradas, 10 y 3 kits " + err);
    check(p.w->saveGame().size() == half.size(), "y vuelve a guardarse igual");
    // Una partida de antes de esto, sin la sección
    std::vector<SaveSection> secs;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> old;
    unpackSave(half, secs);
    for (const SaveSection& s : secs)
        if (s.tag != fourcc("ORIG")) old.push_back({s.tag, {s.data, s.data + s.size}});
    check(old.size() + 1 == secs.size() && p.w->loadGame(packSave(old), &err) && !p.w->origamiFound(), "una partida anterior se abre, sin ninguna");
    p.w->cellReady(true), p.tick(0.1f);

    // El kit
    p.cs.addItem(P, kRepairKit, 3, true);
    const auto F = [&](const char* e) { const Record* r = esm.byEditorId(e); return r ? r->formId : 0u; };
    const uint32_t armor = F("ArmorPower"), helmet = F("ArmorPowerHelmet"), cloth = F("ArmorLeather");
    const int had = kits();
    p.boxes.clear();
    check(!p.cs.useItem(kRepairKit) && kits() == had && p.last().text == "You are not wearing power armor", "sin servoarmadura no se gasta");
    p.cs.addItem(P, armor, 1, true), p.cs.addItem(P, helmet, 1, true), p.cs.addItem(P, cloth, 1, true);
    p.cs.equipItem(P, armor, false, true), p.cs.equipItem(P, helmet, false, true);
    check(p.cs.isEquipped(P, armor) && p.cs.isEquipped(P, helmet), "se pone la servoarmadura y su casco");
    check(!p.cs.useItem(kRepairKit) && kits() == had && p.last().text == "Your power armor does not need repairs", "nueva, tampoco");
    p.cs.setItemCondition(P, armor, 0.3f), p.cs.setItemCondition(P, helmet, 0.5f), p.cs.setItemCondition(P, cloth, 0.4f);
    const double dr0 = p.cs.getAV(P, av::DamageResist);
    check(p.cs.useItem(kRepairKit) && kits() == had - 1 && p.last().text == "Power armor fully repaired", "gastada, se usa uno");
    p.tick(0.1f);
    check(p.cs.itemCondition(P, armor) == 1 && p.cs.itemCondition(P, helmet) == 1, "y queda al 100 %, con su casco");
    check(p.cs.itemCondition(P, cloth) == 0.4f, "lo demás, como estaba");
    std::printf("    resistencia al daño: %.0f -> %.0f\n", dr0, p.cs.getAV(P, av::DamageResist));

    // En la mano y en el suelo, como cualquier objeto
    const auto listed = p.cs.playerInventory().count(kRepairKit);
    check(p.cs.dropItem(kRepairKit, 1) && p.cs.playerInventory().count(kRepairKit) == listed - 1, "se puede soltar");
    const std::vector<uint8_t> dropped = p.w->saveGame();
    check(p.w->loadGame(dropped, &err) && kits() == listed - 1, "y la partida se guarda y se abre con él en el suelo " + err);
    {   // El Vertibird se queda donde se dejó, también en la partida guardada
        ParkedVertibird& v = p.w->vertibirds.moved[0];
        const uint32_t world = esm.byEditorId("Wasteland")->formId;
        const float at[3] = {-2931, -21602, 12966}, by[3] = {-1500, -20000, 13000}, far[3] = {40000, 20000, 9000};
        v.world = world, v.yaw = 1.25f, std::memcpy(v.pos, at, sizeof at);
        const std::vector<uint8_t> parked = p.w->saveGame();
        check(p.w->loadGame(before, &err) && !v.world, "el Vertibird no pasa a otra partida que no lo tenía");
        check(p.w->loadGame(parked, &err) && v.world == world && v.yaw == 1.25f && !std::memcmp(v.pos, at, sizeof at), "y se guarda dónde se dejó " + err);
        check(v.near(world, by) && !v.near(world, far) && !v.near(world + 1, by), "está al volver cerca, y no lejos ni en otro mundo");
        Vertibird c;
        c.park(v);
        check(c.here && !c.flying && !c.aboard && c.yaw == 1.25f && !std::memcmp(c.pos, at, sizeof at), "en el mismo sitio, parado");
        v.pos[1] = std::nanf("");
        check(p.w->loadGame(p.w->saveGame(), &err) && !v.world, "y un sitio roto se olvida, sin perder la partida");
        // Los del mapa: cada uno en su sitio hasta que se mueve, y cada uno se guarda por su cuenta
        VertibirdFleet& f = p.w->vertibirds;
        const float mart[3] = {20125, -17747, 11026};
        check(world == VertibirdFleet::kWasteland && f.nearest(world, mart, ParkedVertibird::kNear) == 1 && f.nearest(world, mart, ParkedVertibird::kNear, 1) == -1, "junto al Super-Duper Mart está el suyo");
        check(f.nearest(world + 1, mart, 1e9f) == -1, "en otro mundo, ninguno");
        f.leave(1, world, f.at(1).pos, f.at(1).yaw);
        check(!f.moved[1].world, "sin moverlo no se apunta nada");
        f.leave(3, world, at, 0.5f), f.leave(7, world, by, -2);
        const std::vector<uint8_t> two = p.w->saveGame();
        check(p.w->loadGame(before, &err) && !f.moved[3].world && f.at(3).pos[0] == kVertibirdSpots[2].pos[0], "en otra partida siguen en su sitio");
        check(p.w->loadGame(two, &err) && f.at(3).yaw == 0.5f && f.at(7).pos[0] == by[0] && !f.moved[0].world && !f.moved[1].world, "los dos que se movieron, donde se dejaron " + err);
        check(f.nearest(world, at, 500) == 3 && f.nearest(world, at, 3000, 3) == 7, "y el más cercano es el que toca");
    }
    check(p.w->loadGame(before, &err) && !p.w->origamiFound() && !p.w->kitsOwed() && !kits(), "otra partida, de cero");
    std::printf("%d fallos\n", failures);
    return failures ? 1 : 0;
}
