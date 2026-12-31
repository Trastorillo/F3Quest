// f3info gestos: las pistas de jugar sin mandos (world/hand_hints): salen cuando toca, de una en una, y dejan de salir al aprender el gesto
// f3info gestos <Data> <salida.png>: cómo se ve cada una, sobre fondo oscuro y claro
#include <cstdio>
#include <string>

#include "data/bsa.h"
#include "data/game_files.h"
#include "preview.h"
#include "world/game_options.h"
#include "world/hand_hints.h"

using namespace f3;

namespace {
int bad = 0;
void check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok " : "MAL", what.c_str());
    bad += !ok;
}
constexpr HandHint kNo = HandHint::kCount;

struct Sim {
    HandHints h;
    HandHintsInput in;
    int both = 0, shown[int(HandHint::kCount) + 1] = {};
    Sim() { in.dt = 1 / 72.0f, in.on = in.valid[0] = in.valid[1] = in.weapon = true; }
    void run(float s) {
        for (int i = 0, n = int(s * 72); i < n; ++i) {
            const float was[2] = {h.alpha(0), h.alpha(1)};
            h.update(in);
            // Las que se quitan nada más salir, porque ya hay otra, no llegan a verse
            for (int k = 0; k < 2; ++k) shown[int(h.hint(k))] += h.alpha(k) > 0.3f && was[k] <= 0.3f;
            both += !in.menu && h.alpha(0) > 0.3f && h.alpha(1) > 0.3f;
        }
    }
    bool see(int hand, HandHint w) const { return h.hint(hand) == w && h.alpha(hand) > 0.9f; }
    void knowAll(std::initializer_list<HandHint> but) {
        h.known = (1 << int(HandHint::kCount)) - 1;
        for (HandHint k : but) h.known &= ~(1 << int(k));
    }
};

int photo(const char* dir, const char* out) {
    GameData data;
    std::string err;
    for (const char* n : {"Misc", "Textures"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(std::string(dir) + "/Fallout - " + n + ".bsa", &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        data.addArchive(std::move(a));
    }
    HandHintLabel label(data);
    if (!label.ready()) return 1;
    constexpr int W = HandHintLabel::kW, H = HandHintLabel::kH, kCols = 3, kGap = 6;
    const int n = int(HandHint::kCount), rows = (n + kCols - 1) / kCols, w = kCols * (W + kGap), h = rows * (H + kGap);
    std::vector<uint8_t> rgb(size_t(w) * size_t(h) * 3, 0), px;
    for (int i = 0; i < n; ++i) {
        label.render(HandHint(i), GameOptions::color(0), px);
        const int x0 = i % kCols * (W + kGap), y0 = i / kCols * (H + kGap);
        const float back[3] = {i % 3 == 0 ? 30.0f : i % 3 == 1 ? 190.0f : 120.0f, i % 3 == 0 ? 30.0f : i % 3 == 1 ? 205.0f : 110.0f, i % 3 == 0 ? 28.0f : i % 3 == 1 ? 215.0f : 90.0f};
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const uint8_t* p = &px[size_t(y * W + x) * 4];
                for (int k = 0; k < 3; ++k) rgb[size_t((y0 + y) * w + x0 + x) * 3 + size_t(k)] = uint8_t(float(p[k]) * p[3] / 255 + back[k] * float(255 - p[3]) / 255);
            }
        // Que quepa: nada pegado al borde derecho
        bool cut = false;
        for (int y = 0; y < H; ++y) cut = cut || px[size_t(y * W + W - 2) * 4 + 3] > 40;
        check(!cut, std::string(handHint(HandHint(i)).name) + ": cabe");
    }
    writePng(out, w, h, rgb);
    return bad ? 1 : 0;
}
}  // namespace

int gestosCommand(int argc, char** argv) {
    if (argc > 3) return photo(argv[2], argv[3]);
    { Sim s; s.run(3); check(s.see(0, HandHint::kWalk) && s.h.hint(1) == kNo, "al empezar, cómo andar");
      s.in.out.move[1] = 1; s.run(0.5f); check(s.h.hint(0) == kNo, "al echar a andar se quita"); s.run(2); check(s.h.knows(HandHint::kWalk), "y a los dos segundos está aprendido");
      s.in.out.move[1] = 0; s.run(120); check(s.shown[int(HandHint::kWalk)] == 1, "no vuelve a salir"); }
    { Sim s; s.run(300); check(s.shown[int(HandHint::kWalk)] == HandHints::kSeen && !s.both, "sin hacer caso, tres veces y no más; nunca dos a la vez");
      s.run(900); int most = 0; for (int i = 0; i < int(HandHint::kCount); ++i) most = std::max(most, s.shown[i]); check(most <= HandHints::kSeen && !s.both, "las demás, igual"); const int seen = s.shown[int(HandHint::kTurn)]; check(seen > 0, "y la derecha también enseña lo suyo"); }
    { Sim s; s.knowAll({HandHint::kFire, HandHint::kDraw, HandHint::kVats}); s.run(10); s.in.combat = true; s.run(1.2f); check(s.see(1, HandHint::kDraw), "un enemigo y el arma guardada: cómo sacarla");
      s.in.out.draw = true; s.run(1 / 71.0f); s.in.out.draw = false, s.in.armed = true; s.run(3); check(s.see(1, HandHint::kFire) || s.see(0, HandHint::kVats), "con ella en la mano: disparar o V.A.T.S."); check(!s.both, "de una en una"); }
    { Sim s; s.knowAll({HandHint::kPunch}); s.in.weapon = false, s.in.combat = true; s.run(2); check(s.see(1, HandHint::kPunch), "sin armas: a puñetazos"); }
    { Sim s; s.knowAll({HandHint::kReload}); s.in.armed = s.in.combat = true; s.run(3); check(s.h.hint(0) == kNo, "con balas, nada de recargar"); s.in.dry = true; s.run(1.5f); check(s.see(0, HandHint::kReload), "cargador vacío: cómo recargar"); s.in.dry = false; s.run(0.5f); check(s.h.hint(0) == kNo, "y al llenarlo se quita"); }
    { Sim s; s.knowAll({HandHint::kStand}); s.in.crouched = true; s.run(2); check(s.h.hint(1) == kNo, "recién agachado, nada"); s.run(4); check(s.see(1, HandHint::kStand), "agachado un rato: cómo levantarse"); }
    { Sim s; s.knowAll({HandHint::kHold}); s.in.armed = true; s.run(9); check(s.h.hint(0) == kNo, "con una pistola, nada de las dos manos"); s.in.longGun = true; s.run(1); check(s.see(0, HandHint::kHold), "con un rifle, cómo sujetarlo"); s.in.support = true; s.run(2.5f); check(s.h.hint(0) == kNo && s.h.knows(HandHint::kHold), "y al hacerlo se aprende"); }
    { Sim s; s.in.menu = true; s.run(3); check(s.see(0, HandHint::kBack) && s.see(1, HandHint::kPick), "en un menú, cada mano la suya"); }
    { Sim s; s.in.on = false; s.run(30); check(s.h.hint(0) == kNo && s.h.hint(1) == kNo, "con los mandos no sale ninguna"); s.in.on = true, s.in.valid[0] = false; s.run(3); check(s.h.hint(0) == kNo, "ni junto a una mano que no se ve"); }
    { Sim s; s.knowAll({}); for (int i = 0; i < 6; ++i) s.in.combat = i & 1, s.in.armed = i & 2, s.in.crouched = i & 4, s.run(20); int all = 0; for (int i = 0; i < int(HandHint::kCount); ++i) all += s.shown[i]; check(!all, "sabiéndolas todas no molestan"); }
    {
        GameOptions o, b;
        o.handsKnown = 0x1ffff & ~(1 << 3);
        const std::string f = "gestos_prueba.txt";
        check(o.save(f) && b.load(f) && b.handsKnown == o.handsKnown, "lo aprendido se guarda");
        std::remove(f.c_str());
        check(changeOption(o, OptionsPage::kHands, 0, 1) && !o.handHints && !o.handsKnown, "quitar y poner las pistas empieza de nuevo");
    }
    std::printf("%s\n", bad ? "HAY FALLOS" : "TODO BIEN");
    return bad ? 1 : 0;
}
