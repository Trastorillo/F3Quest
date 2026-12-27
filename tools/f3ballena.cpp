// f3info ballena <Data>: la ballena de origami (world/whale.h). Dos amigos juntos por el Yermo la ven pasar una vez, cada uno con su
// cifra; Trastorillo pregunta por las dos y marca el museo en el mapa; y el invitado se lo lleva a su partida.
// Verla: F3_BALLENA=<s desde que asoma>,<cifra> f3info extrender ... (addWhale)
#include <array>
#include <set>
#include <fstream>

#include "audio/decode.h"
#include "coop_friends.h"
#include "data/own_records.h"
#include "net/scene.h"
#include "world/origami.h"
#include "world/wanderer.h"
#include "world/cell.h"
#include "world/whale.h"

namespace {

struct Talker {
    Friend& p;
    std::vector<std::string> buttons() const { return p.w->menuOpen() && p.w->menu().kind == MessageBox::kDialogue ? p.w->menu().buttons : std::vector<std::string>(); }
    void wait() { for (int i = 0; i < 1500 && buttons().empty(); ++i) p.as([&] { p.tick(0.1f); }); }
    bool greet() {
        for (int i = 0; i < 300 && !p.w->talkTo(kWandererRef); ++i) p.as([&] { p.tick(0.1f); if (p.w->menuOpen() && p.w->menu().kind != MessageBox::kDialogue) p.w->pressButton(0); });
        wait();
        return !buttons().empty();
    }
    bool choose(const std::string& what) {
        const auto all = buttons();
        const auto it = std::find(all.begin(), all.end(), what);
        if (it == all.end()) return std::printf("    no está: %s\n", what.c_str()), false;
        p.as([&] { p.w->pressButton(int(it - all.begin())); });
        wait();
        return true;
    }
    bool offers(const std::string& what) const { const auto all = buttons(); return std::find(all.begin(), all.end(), what) != all.end(); }
    void bye() { if (!buttons().empty()) p.w->pressButton(int(buttons().size()) - 1); p.as([&] { p.tick(0.1f); }); }
};

// En Megaton, junto a la bomba
void toMegaton(Friend& p) {
    p.as([&] {
        p.call(0x109E, 0x00055470);
        p.w->cellReady(true);
        for (int i = 0; i < 40; ++i) p.tick(0.1f);
    });
}

}  // namespace

namespace { Image whaleSkin; }
Image paintedWhale() { return whaleSkin; }

// La ballena en una vista previa: el papel movido y la cifra pintada en su textura, con las mismas cuentas que el shader
void addWhale(CellScene& scene, float t, int digit, const float eye[3], float yaw) {
    const NifModel* model = origamiModel("whale");
    std::vector<uint8_t> dds;
    Image small;
    if (!model || !origamiFile("textures\\origami\\whale.dds", &dds) || !decodeDds(dds.data(), dds.size(), small, 1024)) return;
    if (std::ifstream f("android/assets/whale_numbers.r8", std::ios::binary); f) loadWhaleNumbers({std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()});
    WhaleFlight w;
    w.begin(eye, yaw, false, digit);
    w.t = t;
    NifModel m = *model;
    NifShape& s = m.shapes[0];
    constexpr int kSide = 2048;
    whaleSkin = {};
    whaleSkin.width = whaleSkin.height = kSide;
    whaleSkin.rgba.resize(size_t(kSide) * kSide * 4);
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) std::memcpy(&whaleSkin.rgba[size_t(y * kSide + x) * 4], &small.rgba[size_t(y * small.height / kSide * small.width + x * small.width / kSide) * 4], 4);
    const uint8_t* number = whaleNumber(digit);
    for (size_t i = 0; number && i + 2 < s.indices.size(); i += 3) {
        const uint16_t* k = &s.indices[i];
        float u[3], v[3];
        for (int j = 0; j < 3; ++j) u[j] = s.uvs[k[j] * 2u] * kSide, v[j] = s.uvs[k[j] * 2u + 1] * kSide;
        const float area = (u[1] - u[0]) * (v[2] - v[0]) - (u[2] - u[0]) * (v[1] - v[0]);
        if (std::fabs(area) < 1e-6f) continue;
        for (int y = int(std::min({v[0], v[1], v[2]})); y <= int(std::max({v[0], v[1], v[2]})) && y < kSide; ++y)
            for (int x = int(std::min({u[0], u[1], u[2]})); x <= int(std::max({u[0], u[1], u[2]})) && x < kSide; ++x) {
                const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                const float b = ((px - u[0]) * (v[2] - v[0]) - (u[2] - u[0]) * (py - v[0])) / area, c = ((u[1] - u[0]) * (py - v[0]) - (px - u[0]) * (v[1] - v[0])) / area, a = 1 - b - c;
                if (a < -0.01f || b < -0.01f || c < -0.01f) continue;
                float p[3], ny = a * s.normals[k[0] * 3u + 1] + b * s.normals[k[1] * 3u + 1] + c * s.normals[k[2] * 3u + 1], uv[2];
                for (int j = 0; j < 3; ++j) p[j] = a * s.positions[k[0] * 3u + size_t(j)] + b * s.positions[k[1] * 3u + size_t(j)] + c * s.positions[k[2] * 3u + size_t(j)];
                whalePaint(p, ny > 0 ? 1 : -1, uv);
                if (std::fabs(ny) < 0.05f || uv[0] < 0 || uv[0] >= 1 || uv[1] < 0 || uv[1] >= 1) continue;
                const float ink = number[int(uv[1] * kNumberHigh) * kNumberWide + int(uv[0] * kNumberWide)] / 255.0f * 0.95f;
                uint8_t* o = &whaleSkin.rgba[size_t(y * kSide + x) * 4];
                for (int j = 0; j < 3; ++j) o[j] = uint8_t(o[j] * (1 - ink) + (28 + 0.1f * o[j]) * ink);
            }
    }
    for (size_t i = 0; i + 2 < s.positions.size(); i += 3) {
        const float p[3] = {s.positions[i], s.positions[i + 1], s.positions[i + 2]};
        whaleSwim(p, t, &s.positions[i]);
    }
    s.doubleSided = true;
    Placement at;
    at.model = int(scene.models.size());
    w.matrix(at.m);
    w.place(at.center);
    at.radius = WhaleFlight::kLength;
    scene.models.push_back(m), scene.modelKeys.push_back("ballena"), scene.shapeTexture.push_back({int(scene.textures.size())});
    scene.textures.push_back("ballena"), scene.fxTexture.push_back({}), scene.modelRig.push_back(-1);
    scene.placements.push_back(at);
    std::printf("ballena en (%.0f, %.0f, %.0f), a los %.0f s; la bruma deja ver %.2f\n", at.center[0], at.center[1], at.center[2], t, w.haze());
}

int ballenaCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) return std::printf("%s\n", err.c_str()), 1;
    CHECK(origamiHas("whale"), "hay figura");

    std::puts("El vuelo");
    {
        WhaleFlight f;
        const float eye[3] = {1000, 2000, 3000};
        f.begin(eye, 0.7f, false, 4);
        float a[3], b[3], least = 1e9f, most = 0, fastest = 0, was = 0;
        f.place(a);
        bool first = true;
        for (float t = 0; t < WhaleFlight::kSeconds; t += 1) {
            f.t = t, f.place(b);
            const float d = std::hypot(b[0] - eye[0], b[1] - eye[1], b[2] - eye[2]), at = std::atan2(b[0] - eye[0], b[1] - eye[1]);
            least = std::min(least, d), most = std::max(most, d);
            if (!first) fastest = std::max(fastest, std::fabs(std::remainder(at - was, 6.2831853f)));
            was = at, first = false;
        }
        std::printf("    de %.0f a %.0f m, como mucho %.1f grados por segundo; mide %.0f grados de cerca y la cifra %.1f\n", least * 0.01428f, most * 0.01428f, fastest * 57.3f,
                    WhaleFlight::kLength / least * 57.3f, 0.19f * WhaleFlight::kLength / least * 57.3f);
        CHECK(most * 0.01428f < 2300 && fastest * 57.3f < 3, "cabe en lo que se pinta (2,5 km) y va despacio");
        f.t = 0;
        CHECK(f.haze() == 0, "sale de la bruma");
        f.t = 90;
        CHECK(f.haze() > 0.8f, "delante se ve");
        f.t = WhaleFlight::kSeconds - 0.01f;
        CHECK(f.haze() < 0.01f, "y se pierde en la bruma del otro lado");
        f.t = 90;
        float m[16];
        f.matrix(m);
        const float ahead = m[0] * std::sin(f.heading) + m[1] * std::cos(f.heading);
        CHECK(ahead > 0 && m[2] < 0, "va con la cabeza por delante");
        const float det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5]);
        CHECK(det > 0, "sin espejo");
        const auto song = whaleSong();
        CHECK(song && song->seconds() > 8 && *std::max_element(song->samples.begin(), song->samples.end()) > 20000, "canta");
    }

    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    if (!t.start()) return 1;
    std::puts("El aviso");
    {
        f3net::SceneNews n, back;
        n.what = f3net::SceneNews::What::kWhale, n.value = 7 | 3 << 8 | 1 << 16, n.place = kWasteland;
        CHECK(f3net::unpackScene(f3net::packScene(n), back) && back.value == n.value, "va y vuelve");
        n.value = 10;
        CHECK(!f3net::unpackScene(f3net::packScene(n), back), "una cifra que no es, no");
    }

    std::puts("Trastorillo, antes");
    toMegaton(a);
    Talker ask{a};
    CHECK(ask.greet() && ask.offers("About the paper whale..."), "habla de ella");
    CHECK(ask.choose("About the paper whale...") && !ask.offers("7"), "sin pedir cifras");
    ask.bye();

    std::puts("Juntos por el Yermo");
    a.as([&] { return a.go(kWasteland); }), b.as([&] { return b.go(t.form("MegatonCratersideSupply")); });
    CHECK(a.space() == kWasteland, "Alice sale al Yermo");
    t.run(1);
    t.stride = 0.1, t.napMs = 1;
    CHECK(t.offer() && t.travel() && t.until(8, [&] { return t.away() && b.w->visiting(); }), "Bob va con ella");
    t.until(5, [&] { return a.help.visit().guestHere() && b.space() == a.space(); });
    b.w->cellReady(true);
    CHECK(!a.w->whale().on, "al llegar no hay ballena");
    CHECK(!t.until(60, [&] { return a.w->whale().on; }), "sobrios, no viene");
    auto drink = [&](Friend& who, const char* what) {
        const uint32_t form = t.form(what);
        return who.as([&] { return who.cs.addItem(P, form, 1, true), who.cs.useItem(form); }) && who.cs.drunk();
    };
    CHECK(!drink(b, "NukaCola") && drink(b, "Beer"), "a Bob le hace efecto la cerveza, y no la Nuka-Cola");
    CHECK(!t.until(60, [&] { return a.w->whale().on; }), "bebiendo uno solo, tampoco");
    CHECK(drink(a, "Whiskey"), "Alice, un whisky");
    const double from = t.now;
    const bool came = t.until(100, [&] { return a.w->whale().on; });
    std::printf("    son las %.1f; asoma a los %.0f s\n", a.w->hour(), t.now - from);
    CHECK(came && t.now - from > 15, "los dos, sí: asoma");
    CHECK(t.until(2, [&] { return b.w->whale().on; }), "y la ve también Bob");
    const int mine = a.w->whale().digit, theirs = b.w->whale().digit;
    std::printf("    Alice ve un %d y Bob un %d\n", mine, theirs);
    CHECK(mine != theirs, "cada uno, su cifra");
    float pa[3], pb[3];
    a.w->whale().place(pa), b.w->whale().place(pb);
    CHECK(std::hypot(pa[0] - pb[0], pa[1] - pb[1], pa[2] - pb[2]) < 1500, "en el mismo sitio del cielo");
    CHECK(!a.w->whaleSecret().stage, "al asomar aún no cuenta");
    t.until(130, [&] { return a.w->whaleSecret().stage != 0; });
    CHECK(a.w->whaleSecret().stage == WhaleSecret::kSeen && a.w->whaleSecret().mine == mine && a.w->whaleSecret().theirs == theirs, "al pasar por delante, sí");
    CHECK(t.until(120, [&] { return !a.w->whale().on && !b.w->whale().on; }), "se va");
    CHECK(!t.until(300, [&] { return a.w->whale().on || b.w->whale().on; }), "y no vuelve");
    CHECK(b.pause(help_text::kBack) && t.until(5, [&] { return !t.away(); }), "Bob vuelve a su partida");
    CHECK(b.w->whaleSecret().stage == WhaleSecret::kSeen && b.w->whaleSecret().mine == theirs && b.w->whaleSecret().theirs == mine, "con las cifras al revés que ella");

    std::puts("El museo");
    {
        const Record *cell = esm.byEditorId(kMuseumName), *hatch = esm.byFormId(kMuseumHatch), *door = esm.byFormId(kMuseumDoor);
        CHECK(cell && hatch && door && esm.cellOf(*door) == cell && !esm.worldOf(*door) && esm.worldOf(*hatch) == kWasteland, "la trampilla da al Yermo, y la puerta a la galería");
        CellScene scene;
        GameData none;
        CHECK(buildCell(esm, none, kMuseumName, scene, &err) && scene.placements.size() == museumSpots().size() && scene.lights.size() > 10, "con sus figuras y sus luces");
        std::set<std::string> here;
        for (const OrigamiSpot& s : museumSpots()) here.insert(s.figure);
        CHECK(here.size() == origamiCount(), "están todas");
        CHECK(scene.doors.size() == 1 && scene.doors[0].teleport && scene.doors[0].destWorld == kWasteland, "y se sale");
        for (Friend* who : {&a, &b}) {
            who->as([&] { return who->go(kWasteland); });
            CHECK(!who->w->enabled(kMuseumHatch), who->name + ": la trampilla no está hasta que se sepa");
        }
    }

    std::puts("Trastorillo, después");
    for (Friend* who : {&a, &b}) {
        const int x = who == &a ? mine : theirs, y = who == &a ? theirs : mine;
        const auto saved = who->save();
        CHECK(who->as([&] { return who->w->loadGame(saved, &err); }) && who->w->whaleSecret().stage == WhaleSecret::kSeen, who->name + ": se guarda");
        toMegaton(*who);
        Talker k{*who};
        CHECK(k.greet() && k.choose("About the paper whale...") && k.offers("0") && k.offers("9") && k.offers("I didn't see it."), "pregunta la cifra");
        CHECK(k.choose("I didn't see it.") && k.choose(std::to_string(x)) && k.offers("My friend didn't see it."), "con una adivinanza para quien no la vio");
        CHECK(k.choose(std::to_string((y + 1) % 10)) && who->w->whaleSecret().stage == WhaleSecret::kSeen, "una mal, y nada");
        k.choose("About the paper whale...");
        CHECK(k.choose(std::to_string(x)) && k.choose("My friend didn't see it.") && k.choose(std::to_string(y)), "las dos bien");
        k.bye();
        for (int i = 0; i < 20 && who->w->menuOpen(); ++i) who->w->pressButton(0), who->as([&] { who->tick(0.1f); });
        float at[3] = {};
        CHECK(who->w->whaleSecret().stage == WhaleSecret::kFound && who->w->marker(true, at) && std::hypot(at[0] - kMuseumAt[0], at[1] - kMuseumAt[1]) < 1, "y el museo queda marcado en el mapa");
        CHECK(who->w->enabled(kMuseumHatch), "y la trampilla, a la vista");
        const auto known = who->save();
        CHECK(who->as([&] { return who->w->loadGame(known, &err); }) && who->w->enabled(kMuseumHatch), "también al volver a la partida");
    }
    std::printf("%d fallos\n", failures);
    return failures ? 1 : 0;
}
