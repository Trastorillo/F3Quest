// f3info emisora <esm> <partida|-> <emisora> [minutos] [semillas]: lo que dice una emisora durante un rato, sin sonido.
//   Escucha la emisora (su editor id, p. ej. RadioGNRRef) y comprueba que no se queda dando vueltas a lo mismo: 
//   que sin más cortes vuelve la música. Con "-", una partida recién empezada.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "data/esm.h"
#include "world/character.h"
#include "world/combat.h"
#include "world/game_world.h"
#include "world/quest.h"

using namespace f3;

namespace {
struct View : GameView {
    struct Line { uint32_t info = 0; int response = 0; uint32_t sound = 0; std::string text; };
    std::vector<Line> lines;
    float radio(const SpeechLine& l, uint32_t soun) override {
        lines.push_back({l.info, l.response, soun, l.text});
        return soun ? 20.0f : 3.0f;
    }
};
}  // namespace

int radioCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!esm.load(argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    const float minutes = argc > 5 ? float(std::atof(argv[5])) : 60;
    View view;
    GameWorld world(esm, db, view);
    CharacterSystem cs(esm);
    if (!cs.load(&err)) return 1;
    cs.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
    GameHooks h;
    h.actors = &cs, h.character = &cs;
    world.setHooks(h);
    if (std::string(argv[3]) == "-") world.newGame();
    if (std::string(argv[3]) != "-") {
        std::vector<uint8_t> bytes;
        if (FILE* f = std::fopen(argv[3], "rb")) {
            uint8_t b[65536];
            while (size_t n = std::fread(b, 1, sizeof b, f)) bytes.insert(bytes.end(), b, b + n);
            std::fclose(f);
        }
        if (!world.loadGame(bytes, &err)) { std::fprintf(stderr, "no se abre: %s\n", err.c_str()); return 1; }
    }
    world.cellReady(true);
    const Record* st = esm.byEditorId(argv[4]);
    for (const auto& s : world.stations()) std::printf("  llega %s\n", world.editorIdOf(s.ref).c_str());
    if (!st) return 1;
    world.tune(st->formId);
    // Con cortes: se apaga y se vuelve a encender, o se guarda y se carga, a mitad de cualquier cosa. Y al acabar, un rato largo sin tocarla
    std::mt19937 dice(argc > 6 ? unsigned(std::atoi(argv[6])) : 0);
    auto run = [&](float secs) { for (float t = 0; t < secs; t += 0.1f) world.tick(0.1f), cs.tick(0.1f); };
    if (argc > 6)
        for (int i = 0; i < 40; ++i) {
            run(std::uniform_real_distribution<float>(2, 60)(dice));
            if (i % 3 == 0) {  // guardar y cargar
                const std::vector<uint8_t> save = world.saveGame();
                if (!world.loadGame(save, &err)) { std::fprintf(stderr, "no se carga: %s\n", err.c_str()); return 1; }
                world.cellReady(true);
            } else world.tune(0), run(1), world.tune(st->formId);
        }
    view.lines.push_back({0, 0, 0, "---- sin más cortes"});
    const size_t calm = view.lines.size();
    run(minutes * 60);
    std::map<uint32_t, int> times;
    size_t loops = 0, talk = 0, longest = 0;
    uint32_t last = 0;
    for (size_t i = 0; i < view.lines.size(); ++i) {
        const auto& l = view.lines[i];
        talk = l.sound || i < calm ? 0 : talk + 1;
        longest = std::max(longest, talk);
        if (l.response == 0) {
            const bool again = i > calm && l.info == last && !l.sound;
            loops += again;
            last = l.info;
            ++times[l.info];
            std::printf("%s %08X %s%s\n", again ? "**" : "  ", l.info, l.sound ? "[sonido] " : "", l.text.substr(0, 100).c_str());
        }
    }
    std::printf("%zu trozos, %zu distintos, %zu repetidos seguidos; lo más que habla sin música, %zu frases\n", view.lines.size(), times.size(), loops, longest);
    return longest > 60 ? 1 : 0;
}
