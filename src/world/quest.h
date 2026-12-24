// Misiones, diálogos y variables globales de Fallout 3 leídos del ESM del usuario:
// QUST (etapas, objetivos, guiones de resultado), DIAL/INFO (temas y respuestas), GLOB.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "script/script_data.h"

namespace f3 {

// Condición (CTDA). La función es el opcode de guion menos 0x1000.
struct Condition {
    uint8_t op = 0;        // 0 ==, 1 !=, 2 >, 3 >=, 4 <, 5 <=  (bits altos del primer byte)
    uint8_t flags = 0;     // 0x01 OR con la siguiente, 0x04 el valor es una global, 0x02 sobre el objetivo
    float value = 0;
    uint32_t global = 0;   // formID de la GLOB si flags & 4
    uint16_t function = 0; // índice de función (opcode - 0x1000)
    uint32_t param1 = 0, param2 = 0;
    uint32_t runOn = 0;    // 0 sujeto, 1 objetivo, 2 referencia, 3 objetivo de combate, 4 ref. enlazada
    uint32_t reference = 0;
};
bool readCondition(const SubRecord& s, Condition& c);
const char* conditionOpText(uint8_t op);

struct QuestLogEntry {
    uint8_t flags = 0;  // QSDT: 1 completa la misión, 2 falla la misión
    std::vector<Condition> conditions;
    std::string logText;  // CNAM (texto del diario)
    ScriptCode script;    // guion de resultado de la etapa
    uint32_t nextQuest = 0;
};

struct QuestStage {
    uint16_t index = 0;
    std::vector<QuestLogEntry> entries;
};

struct QuestTarget {
    uint32_t ref = 0;
    uint8_t flags = 0;
    std::vector<Condition> conditions;
};

struct QuestObjective {
    int32_t index = 0;
    std::string text;
    std::vector<QuestTarget> targets;
};

struct Quest {
    uint32_t formId = 0;
    std::string edid, name;
    uint32_t script = 0;  // SCRI: guion de misión (SCPT)
    uint8_t flags = 0;    // 0x01 empieza activa, 0x04 temas repetibles, 0x08 etapas repetibles
    uint8_t priority = 0;
    float delay = 0;      // segundos entre ejecuciones del guion de misión (0 = por defecto)
    std::vector<Condition> conditions;
    std::vector<QuestStage> stages;
    std::vector<QuestObjective> objectives;

    const QuestStage* stage(uint16_t idx) const {
        for (const QuestStage& s : stages)
            if (s.index == idx) return &s;
        return nullptr;
    }
};

// Tipos de tema (DIAL DATA)
enum TopicType : uint8_t {
    kTopicTopic = 0, kTopicConversation = 1, kTopicCombat = 2, kTopicPersuasion = 3,
    kTopicDetection = 4, kTopicService = 5, kTopicMisc = 6, kTopicRadio = 7
};
const char* topicTypeName(uint8_t t);

struct Response {
    uint32_t emotionType = 0;
    int32_t emotionValue = 0;
    uint8_t number = 0;   // 1, 2, 3...: da nombre al fichero de voz
    uint32_t sound = 0;
    std::string text;     // NAM1: subtítulo
    std::string notes;    // NAM2: nota para el actor
    uint32_t speakerIdle = 0, listenerIdle = 0;  // SNAM, LNAM: animaciones (IDLE) del que habla y del que escucha
};

enum InfoFlags : uint16_t { kInfoGoodbye = 0x01, kInfoRandom = 0x02, kInfoSayOnce = 0x04, kInfoRunNow = 0x08, kInfoRandomEnd = 0x20, kInfoChallenge = 0x80,
                            kInfoOnceADay = 0x100 };

struct DialogInfo {
    uint32_t formId = 0;
    uint32_t topic = 0;
    uint32_t quest = 0;     // QSTI
    uint8_t type = 0, nextSpeaker = 0;  // quién sigue: 0 el otro, 1 el mismo, 2 cualquiera
    uint16_t flags = 0;     // InfoFlags
    uint32_t prevInfo = 0;  // PNAM: orden dentro del tema
    bool hasPrev = false;   // con PNAM a 0 va la primera de su misión; sin PNAM, la última
    std::vector<Response> responses;
    std::vector<Condition> conditions;
    std::vector<uint32_t> choices;    // TCLT: temas que se ofrecen como respuesta del jugador
    std::vector<uint32_t> linkFrom;   // TCLF
    std::vector<uint32_t> addTopics;  // NAME
    ScriptCode beginScript, endScript;
    std::string prompt;     // RNAM: lo que dice el jugador al elegirla
    uint8_t challenge = 0;  // DNAM: dificultad del reto de Conversación (1-5), si la bandera 0x80 está puesta
    uint32_t speaker = 0;   // ANAM
};

struct DialogTopic {
    uint32_t formId = 0;
    std::string edid, name;  // FULL: texto de la opción del jugador
    uint8_t type = 0, flags = 0;
    float priority = 0;
    std::vector<uint32_t> quests;  // QSTI
    std::vector<uint32_t> infos;   // en el orden del ESM
};

struct Global {
    uint32_t formId = 0;
    std::string edid;
    char type = 'f';  // 's' short, 'l' long, 'f' float
    float value = 0;
};

// Todo lo anterior indexado por formID
class QuestDb {
public:
    bool load(const EsmFile& esm, std::string* error = nullptr);

    std::unordered_map<uint32_t, Quest> quests;
    std::unordered_map<uint32_t, DialogTopic> topics;
    std::unordered_map<uint32_t, DialogInfo> infos;
    std::unordered_map<uint32_t, Global> globals;
    std::unordered_map<uint32_t, std::vector<uint32_t>> infosByQuest;  // QSTI -> INFO

    const Quest* questByEdid(const std::string& edid) const;

private:
    void loadQuest(const EsmFile& esm, const Record& r);
    void loadTopic(const EsmFile& esm, const Record& r);
    void loadInfo(const EsmFile& esm, const Record& r, uint32_t topic);
    void loadGlobal(const EsmFile& esm, const Record& r);
};

}  // namespace f3
