// Piloto automático de "f3info partida" para después del Refugio: sigue los objetivos de las misiones que se le
// dicen (o los que haya), viaja por puertas y por el exterior, habla, coge, saquea, usa y pelea, y apunta dónde se
// atasca. Sirve para medir hasta dónde llega una misión sin gafas.
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "world/character.h"
#include "world/game_world.h"

namespace f3 {

class QuestPilot {
public:
    QuestPilot(const EsmFile& esm, const QuestDb& db, GameWorld& world, CharacterSystem& character)
        : esm_(esm), db_(db), w_(world), cs_(character) {}

    std::vector<uint32_t> quests;  // misiones que sigue, en orden; las demás solo si no hay nada de estas
    float stuckAfter = 300;        // segundos sin avanzar para darla por atascada
    bool push = false;             // al atascarse, fuerza la etapa siguiente y sigue
    std::vector<std::string> prefer;  // --boton: si un botón contiene uno de estos textos, se elige ese

    void tick(float t, float dt);
    int chooseButton(const MessageBox& m);
    void summary();

private:
    struct Goal {
        uint32_t quest = 0, ref = 0;
        int objective = -1;
        std::string text;
    };
    std::string name(uint32_t id) const;
    void say(const std::string& s) const;
    Goal pick();
    void act(const Goal& g);
    uint32_t hint();  // lo que un jugador sabría hacer y el objetivo no dice
    bool walk(const float to[3], float stop);  // true: ha llegado
    uint32_t nearThing(const float at[3], float r);
    void watchProgress(const Goal& g);
    void listActors();  // quién hay y cómo se lleva con el jugador (en los atascos)

    const EsmFile& esm_;
    const QuestDb& db_;
    GameWorld& w_;
    CharacterSystem& cs_;
    float t_ = 0, dt_ = 0;
    std::map<uint32_t, float> used_;        // cuándo se usó cada cosa
    std::map<uint32_t, int> uses_;
    std::set<uint32_t> played_;
    size_t hintAt_ = 0;
    std::map<std::string, int> chosen_;
    std::map<uint32_t, int> stages_;        // misión -> última etapa vista
    size_t doneCount_ = 0;                  // etapas hechas + objetivos: cuando cambia, hay progreso
    float lastProgress_ = 0, doorTry_ = -100;
    uint32_t lastRef_ = 0;
    std::map<std::string, int> stuck_;
    std::vector<std::string> path_;
    bool started_ = false;
};

}  // namespace f3
