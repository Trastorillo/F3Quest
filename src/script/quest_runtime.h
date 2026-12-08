// Estado de las misiones en una partida: cuáles están activas, su etapa, las etapas hechas, sus variables y las
// globales. Ejecuta los guiones de misión (GameMode cada cierto tiempo), los de resultado de las etapas y los de
// los objetos (OnActivate...). Las funciones de misión las resuelve aquí; el resto se lo pasa a un WorldHost.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "script/script_data.h"
#include "script/vm.h"
#include "world/quest.h"

namespace f3 {

// El mundo: mover, activar, habilitar, hablar... Lo implementa el juego (o una herramienta que solo lo cuenta).
class WorldHost {
public:
    virtual ~WorldHost() = default;
    virtual double call(const ScriptCall& c) = 0;
};

class QuestRuntime : public ScriptHost {
public:
    static constexpr uint32_t kPlayerRef = 0x14;
    static constexpr float kDefaultDelay = 5.0f;  // segundos entre ejecuciones del guion de una misión

    QuestRuntime(const EsmFile& esm, const QuestDb& db, WorldHost* world = nullptr);

    // Partida nueva: las misiones marcadas "empieza activa" y las globales con su valor inicial
    void newGame();
    void startQuest(uint32_t quest);
    void stopQuest(uint32_t quest);
    void setStage(uint32_t quest, uint16_t stage);
    int getStage(uint32_t quest) const;
    bool stageDone(uint32_t quest, uint16_t stage) const;
    bool running(uint32_t quest) const;

    // Cada fotograma (o cada paso de la simulación): guiones de misión cuyo retardo se ha cumplido
    void tick(float dt);
    // Bloques MenuMode de las misiones activas (al abrir un menú; la partida nueva empieza así)
    void runMenuMode();
    // Guion de un objeto: bloque blockType del guion de su base, con las variables de esa referencia
    bool runObjectScript(uint32_t ref, uint32_t script, uint16_t blockType, uint32_t actionRef = 0);

    // Actores con guion en la celda cargada: su bloque GameMode corre en cada tick (sustituye la lista anterior)
    void setActors(std::vector<std::pair<uint32_t /*ref*/, uint32_t /*guion*/>> actors);

    // Diálogo. Say / SayTo eligen la primera INFO del tema cuyas condiciones se cumplen (en el orden del ESM),
    // corren su guion de inicio, dicen sus respuestas una tras otra y al acabar corren su guion de fin y el
    // bloque SayToDone del que habla.
    struct Line {
        uint32_t speaker = 0, target = 0, topic = 0, info = 0;
        const Response* response = nullptr;
        size_t index = 0, count = 0;  // respuesta index de count
    };
    // El juego enseña el subtítulo y pone la voz; devuelve cuánto dura (segundos)
    std::function<float(const Line&)> onLine;
    // Se acaba lo que decía speaker (para quitar el subtítulo)
    std::function<void(uint32_t speaker)> onLineEnd;
    bool say(uint32_t speaker, uint32_t target, uint32_t topic);
    bool speaking(uint32_t speaker) const;
    size_t speechCount() const { return speeches_.size(); }

    // Sexo del jugador (lo cambia SexChange; lo miran GetPCIsSex y GetIsSex sobre el jugador)
    bool playerFemale = false;
    // Base (NPC_, CREA...) de una referencia; el jugador es la 7
    uint32_t baseOf(uint32_t ref) const;
    uint32_t voiceTypeOf(uint32_t ref) const;  // VTCK de su base

    // Trazas (etapas, llamadas que no son de misión); vacío: nada
    std::function<void(const std::string&)> log;

    // ScriptHost
    double call(const ScriptCall& c) override;
    double getRemoteVar(uint32_t owner, uint32_t index) override;
    void setRemoteVar(uint32_t owner, uint32_t index, double value) override;
    double getGlobal(uint32_t glob) override;
    void setGlobal(uint32_t glob, double value) override;
    bool blockMatches(uint16_t blockType, const std::vector<ScriptArg>& params, uint16_t wanted) override;

    uint32_t actionRef() const { return actionRef_; }
    const QuestDb& db() const { return db_; }

private:
    struct QuestState {
        bool running = false;
        int stage = -1;  // última etapa puesta
        std::set<uint16_t> done;
        ScriptLocals locals;
        float timer = 0;
    };
    const ScriptCode* script(uint32_t formId);
    QuestState& state(uint32_t quest) { return quests_[quest]; }
    void runQuestScript(uint32_t quest, uint16_t blockType, float secondsPassed);
    struct Speech {
        uint32_t speaker = 0, target = 0, topic = 0, info = 0;
        size_t next = 0;   // siguiente respuesta
        float left = 0;    // segundos que le quedan a la actual
    };
    const DialogInfo* pickInfo(uint32_t topic, uint32_t speaker, uint32_t target);
    void advanceSpeech(size_t i);   // siguiente respuesta o fin
    void finishSpeech(size_t i);
    void tickSpeech(float dt);
    bool isFemale(uint32_t ref) const;
    void trace(const std::string& s) {
        if (log) log(s);
    }
    std::string name(uint32_t formId) const;

    const EsmFile& esm_;
    const QuestDb& db_;
    WorldHost* world_;
    std::unordered_map<uint32_t, QuestState> quests_;
    std::unordered_map<uint32_t, ScriptLocals> refLocals_;   // variables del guion de cada referencia
    std::unordered_map<uint32_t, uint32_t> refScript_;       // referencia -> su guion (para las variables remotas)
    std::unordered_map<uint32_t, double> globals_;
    std::unordered_map<uint32_t, std::unique_ptr<ScriptCode>> scripts_;
    std::vector<std::pair<uint32_t, uint32_t>> actors_;
    std::vector<Speech> speeches_;
    std::set<uint32_t> saidOnce_;    // INFO con "di una vez" ya dichas
    uint32_t doneTopic_ = 0;         // tema del SayToDone que se está corriendo
    float secondsPassed_ = 0;
    uint32_t actionRef_ = 0;
    int depth_ = 0;  // SetStage dentro de SetStage
};

}  // namespace f3
