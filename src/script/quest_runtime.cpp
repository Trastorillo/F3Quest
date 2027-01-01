#include "script/quest_runtime.h"

#include "script/bytecode.h"

#include <algorithm>
#include <cstdio>

#include "script/opcodes.h"
#include "world/leveled.h"

namespace f3 {
namespace {

// Opcodes de las funciones que se resuelven aquí (se buscan una vez por nombre en la tabla)
struct QuestOps {
    uint16_t getStage = opcodeByName("GetStage"), setStage = opcodeByName("SetStage"),
             getStageDone = opcodeByName("GetStageDone"), startQuest = opcodeByName("StartQuest"),
             stopQuest = opcodeByName("StopQuest"), getQuestRunning = opcodeByName("GetQuestRunning"),
             getQuestVariable = opcodeByName("GetQuestVariable"), getGlobalValue = opcodeByName("GetGlobalValue"),
             getSecondsPassed = opcodeByName("GetSecondsPassed"), completeQuest = opcodeByName("CompleteQuest"),
             getActionRef = opcodeByName("GetActionRef"), isActionRef = opcodeByName("IsActionRef"),
             getSelf = opcodeByName("GetSelf"), getScriptVariable = opcodeByName("GetScriptVariable");
};
const QuestOps& ops() {
    static QuestOps o;
    return o;
}

uint32_t form(const ScriptCall& c, size_t i) { return i < c.args.size() ? c.args[i].form : 0; }
double num(const ScriptCall& c, size_t i) { return i < c.args.size() ? c.args[i].num : 0.0; }

}  // namespace

QuestRuntime::QuestRuntime(const EsmFile& esm, const QuestDb& db, WorldHost* world)
    : esm_(esm), db_(db), world_(world) {
    for (const auto& [id, g] : db_.globals) setGlobal(id, g.value);
}

std::string QuestRuntime::name(uint32_t formId) const {
    if (const Record* r = esm_.byFormId(formId)) {
        std::string e = esm_.editorId(*r);
        if (!e.empty()) return e;
    }
    char b[16];
    std::snprintf(b, sizeof b, "%08X", formId);
    return b;
}

const ScriptCode* QuestRuntime::script(uint32_t formId) {
    if (!formId) return nullptr;
    auto it = scripts_.find(formId);
    if (it != scripts_.end()) return it->second.get();
    std::unique_ptr<ScriptCode> sc;
    const Record* r = esm_.byFormId(formId);
    if (r && r->type == fourcc("SCPT")) {
        sc = std::make_unique<ScriptCode>();
        if (!loadScript(esm_, *r, *sc)) sc.reset();
    }
    const ScriptCode* p = sc.get();
    scripts_[formId] = std::move(sc);
    return p;
}

void QuestRuntime::newGame() {
    quests_.clear();
    refLocals_.clear();
    for (const auto& [id, g] : db_.globals) setGlobal(id, g.value);
    for (const auto& [id, q] : db_.quests)
        if (q.flags & 0x01) startQuest(id);
}

int QuestRuntime::startMissingQuests() {
    int n = 0;
    for (const auto& [id, q] : db_.quests)
        if ((q.flags & 0x01) && !quests_.count(id)) {
            startQuest(id);
            ++n;
        }
    return n;
}

void QuestRuntime::startQuest(uint32_t quest) {
    if (frozen_ || !db_.quests.count(quest)) return;
    QuestState& s = state(quest);
    if (s.running) return;
    s.running = true;
    trace("StartQuest " + name(quest));
}

void QuestRuntime::stopQuest(uint32_t quest) {
    auto it = quests_.find(quest);
    if (frozen_ || it == quests_.end() || !it->second.running) return;
    it->second.running = false;
    trace("StopQuest " + name(quest));
}

void QuestRuntime::setStage(uint32_t quest, uint16_t stage) {
    if (frozen_) return;
    auto qi = db_.quests.find(quest);
    if (qi == db_.quests.end()) return;
    const Quest& q = qi->second;
    QuestState& s = state(quest);
    // Una etapa que no está en los datos no hace nada: ni cuenta para GetStage
    const QuestStage* st = q.stage(stage);
    if (!st) {
        trace("SetStage " + q.edid + " " + std::to_string(stage) + " (no existe)");
        return;
    }
    // SetStage arranca la misión si no lo estaba, salvo que ya esté acabada
    if (!s.running && (!s.completed || (q.flags & 0x08))) startQuest(quest);
    if (int(stage) > s.stage) s.stage = stage;
    if (s.done.count(stage) && !(q.flags & 0x08)) {
        trace("SetStage " + q.edid + " " + std::to_string(stage) + " (ya hecha)");
        return;
    }
    s.done.insert(stage);
    trace("SetStage " + q.edid + " " + std::to_string(stage));
    if (depth_ > 32) return;  // cadenas de etapas sin fin
    // Todas las entradas cuyas condiciones se cumplan, en orden (CG02 da un regalo en la primera entrada de las
    // etapas 20/21/23 y, en la segunda, si ya están los tres, pasa a la 34)
    // El guion corre sobre el jugador. Completar o fallar la misión no la para: su guion y sus frases siguen, y solo
    // StopQuest la apaga (Moira, los de Megaton... hablan de su misión cuando ya está hecha).
    for (const QuestLogEntry& e : st->entries) {
        if (!evalConditions(e.conditions, kPlayerRef, 0, *this)) continue;
        if (e.flags & 0x03) {
            trace((e.flags & 0x01 ? "  misión completada: " : "  misión fallida: ") + q.edid);
            state(quest).completed = true;  // también la fallida: es lo que contesta GetQuestCompleted
        }
        if (!e.script.empty()) {
            ++depth_;
            std::string err;
            // Con sus propias variables, no las de la misión: el número al azar del asedio del hangar (DLC05HQ 102)
            // pisaba el contador de enemigos
            ScriptLocals locals;
            if (!runScript(e.script, locals, kPlayerRef, *this, 0xFFFF, &err))
                trace("  error en el guion de la etapa: " + err);
            leaveScript();
        }
    }
}

void QuestRuntime::look(uint32_t quest, bool& running, bool& completed, int& stage, std::set<uint16_t>& done) const {
    if (const auto it = quests_.find(quest); it != quests_.end()) running = it->second.running, completed = it->second.completed, stage = it->second.stage, done = it->second.done;
}

void QuestRuntime::mirror(uint32_t quest, bool running, bool completed, int stage, std::set<uint16_t> done) {
    if (!frozen_ || !db_.quests.count(quest)) return;
    QuestState& s = state(quest);
    s.running = running, s.completed = completed, s.stage = stage, s.done = std::move(done);
}

int QuestRuntime::getStage(uint32_t quest) const {
    auto it = quests_.find(quest);
    return it == quests_.end() || it->second.stage < 0 ? 0 : it->second.stage;
}

bool QuestRuntime::stageDone(uint32_t quest, uint16_t stage) const {
    auto it = quests_.find(quest);
    return it != quests_.end() && it->second.done.count(stage);
}

bool QuestRuntime::running(uint32_t quest) const {
    auto it = quests_.find(quest);
    return it != quests_.end() && it->second.running;
}

bool QuestRuntime::completed(uint32_t quest) const {
    auto it = quests_.find(quest);
    return it != quests_.end() && it->second.completed;
}

void QuestRuntime::setDelay(uint32_t quest, float seconds) {
    if (db_.quests.count(quest)) state(quest).delay = seconds;
}

void QuestRuntime::resetQuest(uint32_t quest) {
    auto qi = db_.quests.find(quest);
    if (qi == db_.quests.end()) return;
    QuestState& s = state(quest);
    trace("ResetQuest " + qi->second.edid);
    s.stage = -1;
    s.done.clear();
    s.locals.v.clear();
    s.completed = false;
    s.running = (qi->second.flags & 0x10) != 0;
    if (world_) world_->questReset(quest);
}

void QuestRuntime::runQuestScript(uint32_t quest, uint16_t blockType, float secondsPassed) {
    if (frozen_) return;
    auto qi = db_.quests.find(quest);
    if (qi == db_.quests.end()) return;
    const ScriptCode* sc = script(qi->second.script);
    if (!sc) return;
    secondsPassed_ = secondsPassed;
    ++depth_;
    std::string err;
    if (!runScript(*sc, state(quest).locals, 0, *this, blockType, &err))
        trace("error en " + sc->edid + ": " + err);
    leaveScript();
}

void QuestRuntime::tick(float dt) {
    // Copia de las activas: un guion puede arrancar o parar otras
    std::vector<uint32_t> active;
    for (const auto& [id, s] : quests_)
        if (s.running) active.push_back(id);
    for (uint32_t id : active) {
        QuestState& s = state(id);
        if (!s.running) continue;
        // De un DLC que estaba al guardar y ya no está en la carpeta: se queda como estaba, por si vuelve
        const auto qi = db_.quests.find(id);
        if (qi == db_.quests.end()) continue;
        const Quest& q = qi->second;
        float delay = s.delay > 0 ? s.delay : q.delay > 0 ? q.delay : kDefaultDelay;
        // La primera pasada es inmediata (en el Refugio, la misión pone la escena en el mismo fotograma que arranca);
        // después, cada delay, y lo que se pase de largo se descuenta de la siguiente
        if (s.elapsed < 0) s.elapsed = s.timer > 0 ? std::max(0.0f, delay - s.timer) : 0;
        if (s.timer > 0) {
            s.timer -= dt;
            s.elapsed += dt;
            if (s.timer > 0) continue;
        }
        runQuestScript(id, 0 /* GameMode */, s.elapsed > 0 ? s.elapsed : dt);
        QuestState& after = state(id);  // el guion puede haber cambiado el retardo (SetQuestDelay)
        delay = after.delay > 0 ? after.delay : q.delay > 0 ? q.delay : kDefaultDelay;
        after.timer += delay;
        after.elapsed = 0;
    }
}

void QuestRuntime::runMenuMode() {
    std::vector<uint32_t> active;
    for (const auto& [id, s] : quests_)
        if (s.running) active.push_back(id);
    for (uint32_t id : active) runQuestScript(id, 1 /* MenuMode */, 0);
}

bool QuestRuntime::runObjectScript(uint32_t ref, uint32_t scriptId, uint16_t blockType, uint32_t actionRef,
                                   uint32_t blockParam, float seconds) {
    if (frozen_) return false;
    const ScriptCode* sc = script(scriptId);
    if (!sc || !hasBlock(*sc, blockType)) return false;
    if (depth_ > 40) {  // guiones que se activan unos a otros sin fin
        trace("demasiados guiones anidados: " + sc->edid + " en " + name(ref) + ", bloque " + std::to_string(blockType));
        return false;
    }
    ++depth_;
    refScript_[ref] = scriptId;
    uint32_t prevAction = actionRef_, prevParam = blockParam_;
    float prevSeconds = secondsPassed_;
    actionRef_ = actionRef;
    blockParam_ = blockParam;
    secondsPassed_ = seconds;
    std::string err;
    bool ok = runScript(*sc, refLocals_[ref], ref, *this, blockType, &err);
    actionRef_ = prevAction;
    blockParam_ = prevParam;
    secondsPassed_ = prevSeconds;
    leaveScript();
    if (!ok) trace("error en " + sc->edid + ": " + err);
    return true;
}

void QuestRuntime::runEffectScript(uint32_t instance, uint32_t scriptId, uint16_t blockType, uint32_t self, float seconds) {
    if (frozen_) return;
    const ScriptCode* sc = script(scriptId);
    if (sc && hasBlock(*sc, blockType) && depth_ <= 40) {
        ++depth_;
        refScript_[instance] = scriptId;
        const float before = secondsPassed_;
        secondsPassed_ = seconds;
        std::string err;
        if (!runScript(*sc, refLocals_[instance], self, *this, blockType, &err)) trace("error en " + sc->edid + ": " + err);
        secondsPassed_ = before;
        leaveScript();
    }
    if (blockType == 18) {  // ScriptEffectFinish: se acabó
        refLocals_.erase(instance);
        refScript_.erase(instance);
    }
}

bool QuestRuntime::scriptHasBlock(uint32_t scriptId, uint16_t blockType) {
    const ScriptCode* sc = script(scriptId);
    return sc && hasBlock(*sc, blockType);
}

bool QuestRuntime::scriptBlockNames(uint32_t scriptId, uint16_t blockType, uint32_t form) {
    const ScriptCode* sc = script(scriptId);
    std::vector<Statement> all;
    if (!sc || !form || !parseStatements(sc->code, all, nullptr)) return false;
    for (const Statement& st : all) {
        // begin: tipo (2), largo del bloque (4), nº de parámetros (2), 'r', índice de la referencia (2)
        if (st.op != kOpBegin || st.len < 11 || (st.data[0] | st.data[1] << 8) != blockType || st.data[8] != 'r') continue;
        const size_t i = size_t(st.data[9] | st.data[10] << 8);
        if (i && i <= sc->refs.size() && !sc->refs[i - 1].isLocal && sc->refs[i - 1].id == form) return true;
    }
    return false;
}

bool QuestRuntime::scriptBlockEmpty(uint32_t scriptId, uint16_t blockType) {
    const ScriptCode* sc = script(scriptId);
    std::vector<Statement> all;
    if (!sc || !parseStatements(sc->code, all, nullptr)) return false;
    bool found = false;
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].op != kOpBegin || all[i].len < 2 || (uint16_t(all[i].data[0]) | uint16_t(all[i].data[1] << 8)) != blockType) continue;
        if (i + 1 >= all.size() || all[i + 1].op != kOpEnd) return false;
        found = true;
    }
    return found;
}

void QuestRuntime::runResultScript(const ScriptCode& sc, uint32_t self, const std::string& what) {
    if (frozen_ || sc.empty()) return;
    ScriptLocals locals;
    ++depth_;
    std::string err;
    if (!runScript(sc, locals, self, *this, 0xFFFF, &err)) trace("error en " + what + ": " + err);
    leaveScript();
}

namespace {
// Las variables, las de siempre; las funciones, ninguna
struct OnlyVars : ScriptHost {
    ScriptHost& all;
    explicit OnlyVars(ScriptHost& h) : all(h) {}
    double call(const ScriptCall&) override { return 0; }
    double getRemoteVar(uint32_t owner, uint32_t index) override { return all.getRemoteVar(owner, index); }
    void setRemoteVar(uint32_t owner, uint32_t index, double value) override { all.setRemoteVar(owner, index, value); }
    double getGlobal(uint32_t glob) override { return all.getGlobal(glob); }
    void setGlobal(uint32_t, double) override {}
};
}  // namespace

void QuestRuntime::runRadioScript(const ScriptCode& sc, uint32_t self, const std::string& what) {
    if (!frozen_) return runResultScript(sc, self, what);
    if (sc.empty()) return;
    ScriptLocals locals;
    OnlyVars host(*this);
    std::string err;
    if (!runScript(sc, locals, self, host, 0xFFFF, &err)) trace("error en " + what + ": " + err);
}

bool QuestRuntime::blockMatches(uint16_t blockType, const std::vector<ScriptArg>& params, uint16_t wanted) {
    if (blockType != wanted) return false;
    // SayToDone con tema: solo el de la frase que acaba de terminar
    if (wanted == 7 && !params.empty() && params[0].kind == ScriptArg::kForm && params[0].form && blockParam_)
        return params[0].form == blockParam_;
    // OnPackageStart / OnPackageDone / OnPackageChange con paquete: solo ese
    if ((wanted == 15 || wanted == 16 || wanted == 20) && !params.empty() && params[0].kind == ScriptArg::kForm &&
        params[0].form)
        return params[0].form == blockParam_;
    // OnDestructionStageChange con número: solo esa clase de daño
    if (wanted == 35 && !params.empty()) return uint32_t(params[0].num) == blockParam_;
    // OnActivate, OnTrigger..., OnAdd/OnEquip (contenedor), OnHit (atacante), OnHitWith (arma), OnDeath
    // (asesino), OnStartCombat (objetivo), OnGrab... con parámetro: solo si es ese. Puede ser una lista (FLST).
    if (!params.empty() && params[0].kind == ScriptArg::kForm && params[0].form &&
        (wanted == 2 || wanted == 3 || wanted == 4 || wanted == 8 || wanted == 9 || wanted == 10 || wanted == 24 ||
         wanted == 25 || wanted == 26 || wanted == 27 || wanted == 33 || wanted == 34)) {
        if (!actionRef_) return false;
        if (params[0].form == actionRef_) return true;
        // La referencia del parámetro puede ser la base (OnHitWith arma) o una lista de formularios
        if (const Record* r = esm_.byFormId(params[0].form); r && r->type == fourcc("FLST")) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (esm_.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("LNAM") && s.size >= 4) {
                        uint32_t v = uint32_t(s.data[0]) | (uint32_t(s.data[1]) << 8) | (uint32_t(s.data[2]) << 16) |
                                     (uint32_t(s.data[3]) << 24);
                        if (v == actionRef_) return true;
                    }
        }
        return false;
    }
    return true;
}

double QuestRuntime::call(const ScriptCall& c) {
    const QuestOps& o = ops();
    if (c.op == o.getStage) return getStage(form(c, 0));
    if (c.op == o.setStage) { setStage(form(c, 0), uint16_t(num(c, 1))); return 0; }
    if (c.op == o.getStageDone) return stageDone(form(c, 0), uint16_t(num(c, 1)));
    if (c.op == o.startQuest) { startQuest(form(c, 0)); return 0; }
    if (c.op == o.stopQuest) { stopQuest(form(c, 0)); return 0; }
    if (c.op == o.completeQuest) { trace("CompleteQuest " + name(form(c, 0))); state(form(c, 0)).completed = true; return 0; }
    if (c.op == o.getQuestRunning) return running(form(c, 0));
    if (c.op == o.getQuestVariable) return getRemoteVar(form(c, 0), uint32_t(num(c, 1)));
    if (c.op == o.getGlobalValue) return getGlobal(form(c, 0));
    if (c.op == o.getSecondsPassed) return secondsPassed_;
    if (c.op == o.getActionRef) return double(actionRef_);
    if (c.op == o.isActionRef) return actionRef_ && actionRef_ == form(c, 0);
    if (c.op == o.getSelf) return double(c.self);
    if (c.op == o.getScriptVariable) return getRemoteVar(form(c, 0), uint32_t(num(c, 1)));
    if (world_) return world_->call(c);
    return 0;
}

double QuestRuntime::getRemoteVar(uint32_t owner, uint32_t index) {
    if (db_.quests.count(owner)) return state(owner).locals.get(index);
    auto it = refLocals_.find(owner);
    return it == refLocals_.end() ? 0.0 : it->second.get(index);
}

void QuestRuntime::setRemoteVar(uint32_t owner, uint32_t index, double value) {
    if (db_.quests.count(owner)) state(owner).locals.v[index] = value;
    else refLocals_[owner].v[index] = value;
}

void QuestRuntime::setQuestVar(uint32_t quest, const char* name, double value) {
    const auto q = db_.quests.find(quest);
    const ScriptCode* sc = q != db_.quests.end() ? script(q->second.script) : nullptr;
    if (!sc) return;
    for (const ScriptVar& v : sc->vars)
        if (v.name == name) setRemoteVar(quest, v.index, value);
}

double QuestRuntime::getGlobal(uint32_t glob) {
    auto it = globals_.find(glob);
    return it == globals_.end() ? 0.0 : it->second;
}

void QuestRuntime::setGlobal(uint32_t glob, double value) {
    globals_[glob] = value;
    setListGlobal(glob, value);  // las listas de objetos que dependen de ella
}

}  // namespace f3
