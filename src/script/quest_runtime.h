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

#include "data/esm.h"
#include "script/script_data.h"
#include "script/vm.h"
#include "world/export_pc.h"
#include "world/quest.h"

namespace f3 {

// El mundo: mover, activar, habilitar, hablar... Lo implementa el juego (o una herramienta que solo lo cuenta).
class WorldHost {
public:
    virtual ~WorldHost() = default;
    virtual double call(const ScriptCall& c) = 0;
    virtual uint32_t conditionRef(uint32_t runOn, uint32_t subject) { (void)runOn; (void)subject; return 0; }
    // ResetQuest: olvida los objetivos de la misión y sus frases ya dichas
    virtual void questReset(uint32_t quest) { (void)quest; }
    // Ha acabado el guion que corría, y no hay otro a medias por encima
    virtual void scriptsDone() {}
};

struct FosQuest;
struct FosVars;

class QuestRuntime : public ScriptHost {
public:
    static constexpr uint32_t kPlayerRef = 0x14;
    static constexpr float kDefaultDelay = 5.0f;  // segundos entre ejecuciones del guion de una misión

    QuestRuntime(const EsmFile& esm, const QuestDb& db, WorldHost* world = nullptr);

    // Partida nueva: las misiones marcadas "empieza activa" y las globales con su valor inicial
    void newGame();
    // Tras cargar una partida: arranca las misiones "al empezar" que la partida no conoce (las de un DLC que no
    // estaba cuando se guardó, como hace el juego al instalar uno). Devuelve cuántas.
    int startMissingQuests();
    void startQuest(uint32_t quest);
    void stopQuest(uint32_t quest);
    void setStage(uint32_t quest, uint16_t stage);
    int getStage(uint32_t quest) const;
    bool stageDone(uint32_t quest, uint16_t stage) const;
    bool running(uint32_t quest) const;
    bool completed(uint32_t quest) const;          // GetQuestCompleted
    void setDelay(uint32_t quest, float seconds);  // SetQuestDelay
    void resetQuest(uint32_t quest);               // ResetQuest: como recién empezada la partida

    // De visita en la partida de un amigo: ni corre ningún guion ni cambia ninguna misión, que eso es cosa de la suya
    void setFrozen(bool on) { frozen_ = on; }
    // La campaña entre todos (world/campaign.cpp): cómo va una misión, y dejarla igual en las gafas del invitado, sin correr nada
    void look(uint32_t quest, bool& running, bool& completed, int& stage, std::set<uint16_t>& done) const;
    void mirror(uint32_t quest, bool running, bool completed, int stage, std::set<uint16_t> done);

    // Cada fotograma (o cada paso de la simulación): guiones de misión cuyo retardo se ha cumplido
    void tick(float dt);
    // Bloques MenuMode de las misiones activas (al abrir un menú; la partida nueva empieza así)
    void runMenuMode();
    // Guion de un objeto: bloque blockType del guion de su base, con las variables de esa referencia.
    // blockParam: tema de SayToDone (solo corre el bloque de ese tema). seconds: GetSecondsPassed (GameMode).
    bool runObjectScript(uint32_t ref, uint32_t script, uint16_t blockType, uint32_t actionRef = 0,
                         uint32_t blockParam = 0, float seconds = 0);
    // Guion suelto sin variables propias (resultado de una INFO), ejecutado por self
    void runResultScript(const ScriptCode& sc, uint32_t self, const std::string& what);
    // El de una frase de radio. De visita también corre, porque la emisora lleva en sus variables qué toca poner (GNR no
    // llega a la música sin ellas), pero solo pone variables: ni misiones ni nada del mundo del amigo
    void runRadioScript(const ScriptCode& sc, uint32_t self, const std::string& what);
    // ¿Tiene este guion un bloque de ese tipo? (carga el SCPT la primera vez)
    // Guion de un efecto de magia sobre self: sus variables son de la instancia, no de quien lo recibe
    void runEffectScript(uint32_t instance, uint32_t scriptId, uint16_t blockType, uint32_t self, float seconds);
    bool scriptHasBlock(uint32_t script, uint16_t blockType);
    // ¿Lo tiene con esa referencia como parámetro ("begin OnTriggerEnter MQ04ChandelierRef")?
    bool scriptBlockNames(uint32_t script, uint16_t blockType, uint32_t form);
    bool insideScript() const { return depth_ > 0; }
    // ¿Lo tiene, pero vacío? ("begin OnActivate ... end" sin nada: el juego lo usa para que no se pueda activar)
    bool scriptBlockEmpty(uint32_t script, uint16_t blockType);

    // Trazas (etapas, llamadas que no son de misión); vacío: nada
    std::function<void(const std::string&)> log;

    // ScriptHost
    double call(const ScriptCall& c) override;
    double getRemoteVar(uint32_t owner, uint32_t index) override;
    void setRemoteVar(uint32_t owner, uint32_t index, double value) override;
    void setQuestVar(uint32_t quest, const char* name, double value);  // por su nombre; si no la tiene, nada
    double getGlobal(uint32_t glob) override;
    void setGlobal(uint32_t glob, double value) override;
    bool blockMatches(uint16_t blockType, const std::vector<ScriptArg>& params, uint16_t wanted) override;
    uint32_t conditionRef(uint32_t runOn, uint32_t subject) override {
        return world_ ? world_->conditionRef(runOn, subject) : 0;
    }

    // Estado para guardar y cargar la partida (src/world/savegame.cpp)
    template <class A>
    void persist(A& a);

    // De una partida de PC (src/world/import_pc.cpp)
    void importQuest(uint32_t quest, const FosQuest& q);
    void importVars(uint32_t ref, const FosVars& vars);
    // Y para devolverla (src/world/export_pc.cpp)
    std::map<uint32_t, PcQuest> exportQuests() const;
    std::map<uint32_t, double> exportGlobals() const { return {globals_.begin(), globals_.end()}; }
    std::map<uint32_t, double> exportVars(uint32_t ref) const;
    void exportVarRefs(std::set<uint32_t>& out) const;
    std::set<uint32_t> refVars(uint32_t script);  // cuáles de sus variables guardan una referencia

    uint32_t actionRef() const { return actionRef_; }
    const QuestDb& db() const { return db_; }

private:
    struct QuestState {
        bool running = false;
        int stage = -1;  // última etapa puesta
        std::set<uint16_t> done;
        ScriptLocals locals;
        float timer = 0;     // lo que falta para la próxima pasada del guion (0: en el próximo tick)
        float elapsed = -1;  // desde la última pasada (GetSecondsPassed); < 0: recién cargada, se deduce de timer
        bool completed = false;  // completada o fallida; no por eso deja de correr
        float delay = -1;  // SetQuestDelay; < 0: la de los datos
        template <class A>
        void persist(A& a);
    };
    const ScriptCode* script(uint32_t formId);
    QuestState& state(uint32_t quest) { return quests_[quest]; }
    void runQuestScript(uint32_t quest, uint16_t blockType, float secondsPassed);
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
    float secondsPassed_ = 0;
    uint32_t actionRef_ = 0;
    uint32_t blockParam_ = 0;
    void leaveScript() { if (--depth_ == 0 && world_) world_->scriptsDone(); }
    int depth_ = 0;  // guiones a medias, unos dentro de otros
    bool frozen_ = false;
};

}  // namespace f3
