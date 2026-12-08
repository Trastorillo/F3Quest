#include "script/quest_runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "script/opcodes.h"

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
             getSelf = opcodeByName("GetSelf"), say = opcodeByName("Say"), sayTo = opcodeByName("SayTo"),
             getIsVoiceType = opcodeByName("GetIsVoiceType"), getPCIsSex = opcodeByName("GetPCIsSex"),
             getIsSex = opcodeByName("GetIsSex"), sexChange = opcodeByName("SexChange");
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
    for (const auto& [id, g] : db_.globals) globals_[id] = g.value;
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
    speeches_.clear();
    saidOnce_.clear();
    for (const auto& [id, g] : db_.globals) globals_[id] = g.value;
    for (const auto& [id, q] : db_.quests)
        if (q.flags & 0x01) startQuest(id);
}

void QuestRuntime::startQuest(uint32_t quest) {
    if (!db_.quests.count(quest)) return;
    QuestState& s = state(quest);
    if (s.running) return;
    s.running = true;
    s.timer = 0;
    trace("StartQuest " + name(quest));
}

void QuestRuntime::stopQuest(uint32_t quest) {
    auto it = quests_.find(quest);
    if (it == quests_.end() || !it->second.running) return;
    it->second.running = false;
    trace("StopQuest " + name(quest));
}

void QuestRuntime::setStage(uint32_t quest, uint16_t stage) {
    auto qi = db_.quests.find(quest);
    if (qi == db_.quests.end()) return;
    const Quest& q = qi->second;
    QuestState& s = state(quest);
    // SetStage arranca la misión si no lo estaba
    if (!s.running) startQuest(quest);
    if (s.done.count(stage) && !(q.flags & 0x08)) {
        trace("SetStage " + q.edid + " " + std::to_string(stage) + " (ya hecha)");
        return;
    }
    s.stage = stage;
    s.done.insert(stage);
    trace("SetStage " + q.edid + " " + std::to_string(stage));
    if (depth_ > 32) return;  // cadenas de etapas sin fin
    const QuestStage* st = q.stage(stage);
    if (!st) return;
    // La primera entrada cuyas condiciones se cumplan
    for (const QuestLogEntry& e : st->entries) {
        if (!evalConditions(e.conditions, kPlayerRef, 0, *this)) continue;
        if (!e.script.empty()) {
            ++depth_;
            std::string err;
            if (!runScript(e.script, state(quest).locals, 0, *this, 0xFFFF, &err))
                trace("  error en el guion de la etapa: " + err);
            --depth_;
        }
        if (e.flags & 0x01) trace("  misión completada: " + q.edid);
        if (e.flags & 0x02) trace("  misión fallida: " + q.edid);
        if (e.flags & 0x03) stopQuest(quest);
        break;
    }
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

void QuestRuntime::runQuestScript(uint32_t quest, uint16_t blockType, float secondsPassed) {
    auto qi = db_.quests.find(quest);
    if (qi == db_.quests.end()) return;
    const ScriptCode* sc = script(qi->second.script);
    if (!sc) return;
    secondsPassed_ = secondsPassed;
    std::string err;
    if (!runScript(*sc, state(quest).locals, 0, *this, blockType, &err))
        trace("error en " + sc->edid + ": " + err);
}

void QuestRuntime::tick(float dt) {
    // Copia de las activas: un guion puede arrancar o parar otras
    std::vector<uint32_t> active;
    for (const auto& [id, s] : quests_)
        if (s.running) active.push_back(id);
    for (uint32_t id : active) {
        QuestState& s = state(id);
        if (!s.running) continue;
        const Quest& q = db_.quests.at(id);
        float delay = q.delay > 0 ? q.delay : kDefaultDelay;
        s.timer += dt;
        if (s.timer < delay) continue;
        float passed = s.timer;
        s.timer = 0;
        runQuestScript(id, 0 /* GameMode */, passed);
    }
    // Guiones de los actores de la celda: cada fotograma
    std::vector<std::pair<uint32_t, uint32_t>> actors = actors_;
    for (const auto& [ref, sc] : actors) {
        secondsPassed_ = dt;
        runObjectScript(ref, sc, 0 /* GameMode */);
    }
    tickSpeech(dt);
}

void QuestRuntime::setActors(std::vector<std::pair<uint32_t, uint32_t>> actors) {
    actors_ = std::move(actors);
    for (const auto& [ref, sc] : actors_) refScript_[ref] = sc;
}

// ---------------------------------------------------------------- diálogo
uint32_t QuestRuntime::baseOf(uint32_t ref) const {
    if (ref == kPlayerRef) return 7;
    const Record* r = esm_.byFormId(ref);
    if (!r) return 0;
    if (r->type != fourcc("ACHR") && r->type != fourcc("ACRE") && r->type != fourcc("REFR")) return ref;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return 0;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("NAME") && s.size >= 4) {
            uint32_t v;
            std::memcpy(&v, s.data, 4);
            return v;
        }
    return 0;
}

uint32_t QuestRuntime::voiceTypeOf(uint32_t ref) const {
    const Record* r = esm_.byFormId(baseOf(ref));
    if (!r) return 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return 0;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("VTCK") && s.size >= 4) {
            uint32_t v;
            std::memcpy(&v, s.data, 4);
            return v;
        }
    return 0;
}

bool QuestRuntime::isFemale(uint32_t ref) const {
    if (ref == kPlayerRef) return playerFemale;
    const Record* r = esm_.byFormId(baseOf(ref));
    if (!r || r->type != fourcc("NPC_")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return false;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("ACBS") && s.size >= 4) return s.data[0] & 0x01;  // bandera "mujer"
    return false;
}

const DialogInfo* QuestRuntime::pickInfo(uint32_t topic, uint32_t speaker, uint32_t target) {
    auto t = db_.topics.find(topic);
    if (t == db_.topics.end()) return nullptr;
    // Las INFO "aleatorias" seguidas que se cumplen forman un grupo y se elige una al azar
    std::vector<const DialogInfo*> random;
    for (uint32_t id : t->second.infos) {
        const DialogInfo& d = db_.infos.at(id);
        if ((d.flags & 0x04) && saidOnce_.count(id)) continue;
        if (d.quest && !running(d.quest)) continue;
        if (!evalConditions(d.conditions, speaker, target, *this)) continue;
        if (d.flags & 0x02) {
            random.push_back(&d);
            if (!(d.flags & 0x10)) continue;  // "aleatorio final" cierra el grupo
        }
        if (!random.empty()) break;
        return &d;
    }
    if (random.empty()) return nullptr;
    return random[size_t(std::rand()) % random.size()];
}

bool QuestRuntime::speaking(uint32_t speaker) const {
    for (const Speech& s : speeches_)
        if (s.speaker == speaker) return true;
    return false;
}

bool QuestRuntime::say(uint32_t speaker, uint32_t target, uint32_t topic) {
    const DialogInfo* d = pickInfo(topic, speaker, target);
    if (!d) {
        trace("Say " + name(speaker) + " " + name(topic) + ": ninguna INFO se cumple");
        return false;
    }
    // Lo que estuviera diciendo se corta
    for (size_t i = 0; i < speeches_.size(); ++i)
        if (speeches_[i].speaker == speaker) {
            if (onLineEnd) onLineEnd(speaker);
            speeches_.erase(speeches_.begin() + long(i));
            break;
        }
    if (d->flags & 0x04) saidOnce_.insert(d->formId);
    char b[16];
    std::snprintf(b, sizeof b, "%08X", d->formId);
    trace("Say " + name(speaker) + " " + name(topic) + " INFO " + b);
    if (!d->beginScript.empty() && depth_ < 32) {
        ++depth_;
        ScriptLocals tmp;
        std::string err;
        if (!runScript(d->beginScript, tmp, speaker, *this, 0xFFFF, &err)) trace("  error al empezar: " + err);
        --depth_;
    }
    Speech s;
    s.speaker = speaker;
    s.target = target;
    s.topic = topic;
    s.info = d->formId;
    speeches_.push_back(s);
    advanceSpeech(speeches_.size() - 1);
    return true;
}

void QuestRuntime::advanceSpeech(size_t i) {
    Speech& s = speeches_[i];
    const DialogInfo& d = db_.infos.at(s.info);
    if (s.next >= d.responses.size()) {
        finishSpeech(i);
        return;
    }
    Line l;
    l.speaker = s.speaker;
    l.target = s.target;
    l.topic = s.topic;
    l.info = s.info;
    l.response = &d.responses[s.next];
    l.index = s.next;
    l.count = d.responses.size();
    float dur = onLine ? onLine(l) : 0;
    // Sin voz: lo que se tarda en leer el subtítulo
    if (dur <= 0) dur = std::max(2.0f, 0.07f * float(l.response->text.size()));
    s.left = dur;
    ++s.next;
}

void QuestRuntime::finishSpeech(size_t i) {
    Speech s = speeches_[i];
    speeches_.erase(speeches_.begin() + long(i));
    if (onLineEnd) onLineEnd(s.speaker);
    const DialogInfo& d = db_.infos.at(s.info);
    if (!d.endScript.empty() && depth_ < 32) {
        ++depth_;
        ScriptLocals tmp;
        std::string err;
        if (!runScript(d.endScript, tmp, s.speaker, *this, 0xFFFF, &err)) trace("  error al acabar: " + err);
        --depth_;
    }
    // SayToDone del que habla, con este tema
    auto sc = refScript_.find(s.speaker);
    if (sc != refScript_.end()) {
        uint32_t prev = doneTopic_;
        doneTopic_ = s.topic;
        runObjectScript(s.speaker, sc->second, 7 /* SayToDone */);
        doneTopic_ = prev;
    }
}

void QuestRuntime::tickSpeech(float dt) {
    for (size_t i = 0; i < speeches_.size();) {
        uint32_t who = speeches_[i].speaker;
        speeches_[i].left -= dt;
        if (speeches_[i].left > 0) {
            ++i;
            continue;
        }
        size_t before = speeches_.size();
        advanceSpeech(i);
        // Si sigue en la misma posición y es del mismo, pasa al siguiente; si se quitó, la posición vale
        if (speeches_.size() == before && i < speeches_.size() && speeches_[i].speaker == who) ++i;
    }
}

void QuestRuntime::runMenuMode() {
    std::vector<uint32_t> active;
    for (const auto& [id, s] : quests_)
        if (s.running) active.push_back(id);
    for (uint32_t id : active) runQuestScript(id, 1 /* MenuMode */, 0);
}

bool QuestRuntime::runObjectScript(uint32_t ref, uint32_t scriptId, uint16_t blockType, uint32_t actionRef) {
    const ScriptCode* sc = script(scriptId);
    if (!sc || !hasBlock(*sc, blockType)) return false;
    refScript_[ref] = scriptId;
    uint32_t prev = actionRef_;
    actionRef_ = actionRef;
    std::string err;
    bool ok = runScript(*sc, refLocals_[ref], ref, *this, blockType, &err);
    actionRef_ = prev;
    if (!ok) trace("error en " + sc->edid + ": " + err);
    return true;
}

bool QuestRuntime::blockMatches(uint16_t blockType, const std::vector<ScriptArg>& params, uint16_t wanted) {
    if (blockType != wanted) return false;
    // SayToDone con tema: solo el de lo que se acaba de decir
    if (wanted == 7 && !params.empty() && params[0].kind == ScriptArg::kForm && params[0].form)
        return params[0].form == doneTopic_;
    // OnActivate / OnTrigger... con parámetro: solo si quien lo hace es ese
    if (!params.empty() && params[0].kind == ScriptArg::kForm && params[0].form && actionRef_ &&
        (wanted == 2 || wanted == 24 || wanted == 26 || wanted == 27))
        return params[0].form == actionRef_;
    return true;
}

double QuestRuntime::call(const ScriptCall& c) {
    const QuestOps& o = ops();
    if (c.op == o.getStage) return getStage(form(c, 0));
    if (c.op == o.setStage) { setStage(form(c, 0), uint16_t(num(c, 1))); return 0; }
    if (c.op == o.getStageDone) return stageDone(form(c, 0), uint16_t(num(c, 1)));
    if (c.op == o.startQuest) { startQuest(form(c, 0)); return 0; }
    if (c.op == o.stopQuest) { stopQuest(form(c, 0)); return 0; }
    if (c.op == o.completeQuest) { trace("CompleteQuest " + name(form(c, 0))); stopQuest(form(c, 0)); return 0; }
    if (c.op == o.getQuestRunning) return running(form(c, 0));
    if (c.op == o.getQuestVariable) return getRemoteVar(form(c, 0), uint32_t(num(c, 1)));
    if (c.op == o.getGlobalValue) return getGlobal(form(c, 0));
    if (c.op == o.getSecondsPassed) return secondsPassed_;
    if (c.op == o.getActionRef) return double(actionRef_);
    if (c.op == o.isActionRef) return actionRef_ && actionRef_ == form(c, 0);
    if (c.op == o.getSelf) return double(c.self);
    if (c.op == o.say) { say(c.target ? c.target : c.self, 0, form(c, 0)); return 0; }
    if (c.op == o.sayTo) { say(c.target ? c.target : c.self, form(c, 0), form(c, 1)); return 0; }
    if (c.op == o.getIsVoiceType) return voiceTypeOf(c.target) == form(c, 0);
    if (c.op == o.getPCIsSex) return playerFemale == (num(c, 0) != 0);
    if (c.op == o.getIsSex) return isFemale(c.target) == (num(c, 0) != 0);
    if (c.op == o.sexChange) {
        playerFemale = num(c, 0) != 0;
        trace(std::string("SexChange: el jugador es ") + (playerFemale ? "mujer" : "hombre"));
        return 0;
    }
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

double QuestRuntime::getGlobal(uint32_t glob) {
    auto it = globals_.find(glob);
    return it == globals_.end() ? 0.0 : it->second;
}

void QuestRuntime::setGlobal(uint32_t glob, double value) { globals_[glob] = value; }

}  // namespace f3
