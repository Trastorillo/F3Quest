#include "world/quest.h"

#include "data/own_records.h"
#include "world/wanderer.h"

#include <cstring>

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
float rdf(const uint8_t* p) {
    uint32_t u = rd32(p);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
std::string cstr(const SubRecord& s) {
    return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
}
uint32_t fid(const SubRecord& s) { return s.size >= 4 ? rd32(s.data) : 0; }

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

}  // namespace

bool readCondition(const SubRecord& s, Condition& c) {
    if (s.size < 20) return false;  // hay CTDA antiguas de 20 bytes (sin "sobre quién")
    c.op = uint8_t(s.data[0] >> 5);
    c.flags = uint8_t(s.data[0] & 0x1f);
    if (c.flags & 0x04)
        c.global = rd32(s.data + 4);
    else
        c.value = rdf(s.data + 4);
    c.function = rd16(s.data + 8);
    c.param1 = rd32(s.data + 12);
    c.param2 = rd32(s.data + 16);
    c.runOn = s.size >= 24 ? rd32(s.data + 20) : 0;
    c.reference = s.size >= 28 ? rd32(s.data + 24) : 0;
    // En las antiguas lo dicen las banderas: 0x02 sobre el objetivo, 0x08 sobre una referencia
    if (c.flags & 0x02) c.runOn = 1;
    else if (c.flags & 0x08) c.runOn = 2;
    return true;
}

const char* conditionOpText(uint8_t op) {
    static const char* t[] = {"==", "!=", ">", ">=", "<", "<=", "?6", "?7"};
    return t[op & 7];
}

const char* topicTypeName(uint8_t t) {
    static const char* n[] = {"Topic", "Conversation", "Combat", "Persuasion", "Detection", "Service", "Misc", "Radio"};
    return t < 8 ? n[t] : "?";
}

bool QuestDb::load(const EsmFile& esm, std::string* error) {
    const auto& groups = esm.groups();
    std::vector<uint32_t> infoOrder;  // en el orden del fichero: es el orden de las INFO dentro de su tema
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("QUST"))
            loadQuest(esm, r);
        else if (r.type == fourcc("DIAL"))
            loadTopic(esm, r);
        else if (r.type == fourcc("GLOB"))
            loadGlobal(esm, r);
        else if (r.type == fourcc("INFO")) {
            // Las INFO cuelgan de un GRUP tipo 7 cuya etiqueta es el formID del tema
            uint32_t topic = 0;
            if (r.parentGroup >= 0 && groups[size_t(r.parentGroup)].type == kGroupTopicChildren)
                topic = groups[size_t(r.parentGroup)].label;
            loadInfo(esm, r, topic);
            infoOrder.push_back(r.formId);
        }
    }
    for (uint32_t id : infoOrder) {
        auto ii = infos.find(id);
        if (ii == infos.end()) continue;
        const DialogInfo& info = ii->second;
        auto t = topics.find(info.topic);
        if (t != topics.end()) t->second.infos.push_back(id);
        if (info.quest) infosByQuest[info.quest].push_back(id);
    }
    if (quests.empty()) {
        if (error) *error = "no hay misiones (QUST) en " + esm.path();
        return false;
    }
    if (esm.byFormId(kWandererBase))
        for (const auto& [id, t] : topics)
            if (t.edid == "GREETING") {
                addWandererDialogue(*this, id);
                break;
            }
    return true;
}

const Quest* QuestDb::questByEdid(const std::string& edid) const {
    std::string l = lower(edid);
    for (const auto& [id, q] : quests)
        if (lower(q.edid) == l) return &q;
    return nullptr;
}

void QuestDb::loadQuest(const EsmFile& esm, const Record& r) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return;
    Quest q;
    q.formId = r.formId;
    QuestStage* stage = nullptr;
    QuestLogEntry* entry = nullptr;
    QuestObjective* obj = nullptr;
    QuestTarget* target = nullptr;
    // Dónde van las CTDA según lo último leído
    enum { kInQuest, kInStage, kInTarget } where = kInQuest;
    for (size_t i = 0; i < subs.size();) {
        const SubRecord& s = subs[i];
        uint32_t t = s.type;
        if (t == fourcc("EDID")) q.edid = cstr(s);
        else if (t == fourcc("FULL")) q.name = cstr(s);
        else if (t == fourcc("SCRI")) q.script = fid(s);
        else if (t == fourcc("DATA") && s.size >= 2) {
            q.flags = s.data[0];
            q.priority = s.data[1];
            if (s.size >= 8) q.delay = rdf(s.data + 4);
        } else if (t == fourcc("INDX")) {
            q.stages.push_back({});
            stage = &q.stages.back();
            stage->index = s.size >= 2 ? rd16(s.data) : 0;
            entry = nullptr;
        } else if (t == fourcc("QSDT")) {
            if (stage) {
                stage->entries.push_back({});
                entry = &stage->entries.back();
                entry->flags = s.size ? s.data[0] : 0;
                where = kInStage;
            }
        } else if (t == fourcc("CNAM")) {
            if (entry) entry->logText = cstr(s);
        } else if (t == fourcc("NAM0")) {
            if (entry) entry->nextQuest = fid(s);
        } else if (t == fourcc("SCHR")) {
            ScriptCode sc;
            i = readScriptSubs(subs, i, sc);
            if (entry) entry->script = std::move(sc);
            continue;
        } else if (t == fourcc("QOBJ")) {
            q.objectives.push_back({});
            obj = &q.objectives.back();
            obj->index = s.size >= 4 ? int32_t(rd32(s.data)) : 0;
            target = nullptr;
            stage = nullptr;
            entry = nullptr;
        } else if (t == fourcc("NNAM")) {
            if (obj) obj->text = cstr(s);
        } else if (t == fourcc("QSTA")) {
            if (obj) {
                obj->targets.push_back({});
                target = &obj->targets.back();
                target->ref = fid(s);
                target->flags = s.size >= 5 ? s.data[4] : 0;
                where = kInTarget;
            }
        } else if (t == fourcc("CTDA")) {
            Condition c;
            if (readCondition(s, c)) {
                if (where == kInStage && entry) entry->conditions.push_back(c);
                else if (where == kInTarget && target) target->conditions.push_back(c);
                else q.conditions.push_back(c);
            }
        }
        ++i;
    }
    quests[q.formId] = std::move(q);
}

void QuestDb::loadTopic(const EsmFile& esm, const Record& r) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return;
    DialogTopic d;
    d.formId = r.formId;
    for (const SubRecord& s : subs) {
        uint32_t t = s.type;
        if (t == fourcc("EDID")) d.edid = cstr(s);
        else if (t == fourcc("FULL")) d.name = cstr(s);
        else if (t == fourcc("QSTI")) d.quests.push_back(fid(s));
        else if (t == fourcc("PNAM") && s.size >= 4) d.priority = rdf(s.data);
        else if (t == fourcc("DATA") && s.size >= 1) {
            d.type = s.data[0];
            d.flags = s.size >= 2 ? s.data[1] : 0;
        }
    }
    topics[d.formId] = std::move(d);
}

void QuestDb::loadInfo(const EsmFile& esm, const Record& r, uint32_t topic) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return;
    DialogInfo d;
    d.formId = r.formId;
    d.topic = topic;
    bool afterNext = false;  // NEXT separa el guion de inicio del de fin
    for (size_t i = 0; i < subs.size();) {
        const SubRecord& s = subs[i];
        uint32_t t = s.type;
        if (t == fourcc("DATA") && s.size >= 2) {
            d.type = s.data[0];
            d.nextSpeaker = s.data[1];
            d.flags = uint16_t(s.size >= 3 ? s.data[2] : 0) | uint16_t(s.size >= 4 ? s.data[3] << 8 : 0);
        } else if (t == fourcc("QSTI")) d.quest = fid(s);
        else if (t == fourcc("DNAM") && s.size >= 1) d.challenge = s.data[0];
        else if (t == fourcc("TPIC")) { if (!d.topic) d.topic = fid(s); }
        else if (t == fourcc("PNAM")) d.prevInfo = fid(s), d.hasPrev = true;
        else if (t == fourcc("NAME")) d.addTopics.push_back(fid(s));
        else if (t == fourcc("TRDT") && s.size >= 16) {
            Response rs;
            rs.emotionType = rd32(s.data);
            rs.emotionValue = int32_t(rd32(s.data + 4));
            rs.number = s.data[12];
            rs.sound = s.size >= 20 ? rd32(s.data + 16) : 0;
            d.responses.push_back(rs);
        } else if (t == fourcc("NAM1")) { if (!d.responses.empty()) d.responses.back().text = cstr(s); }
        else if (t == fourcc("SNAM")) { if (!d.responses.empty()) d.responses.back().speakerIdle = fid(s); }
        else if (t == fourcc("LNAM")) { if (!d.responses.empty()) d.responses.back().listenerIdle = fid(s); }
        else if (t == fourcc("NAM2")) { if (!d.responses.empty()) d.responses.back().notes = cstr(s); }
        else if (t == fourcc("CTDA")) {
            Condition c;
            if (readCondition(s, c)) d.conditions.push_back(c);
        } else if (t == fourcc("TCLT")) d.choices.push_back(fid(s));
        else if (t == fourcc("TCLF")) d.linkFrom.push_back(fid(s));
        else if (t == fourcc("NEXT")) afterNext = true;
        else if (t == fourcc("SCHR")) {
            i = readScriptSubs(subs, i, afterNext ? d.endScript : d.beginScript);
            continue;
        } else if (t == fourcc("RNAM")) d.prompt = cstr(s);
        else if (t == fourcc("ANAM")) d.speaker = fid(s);
        ++i;
    }
    infos[d.formId] = std::move(d);
}

void QuestDb::loadGlobal(const EsmFile& esm, const Record& r) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return;
    Global g;
    g.formId = r.formId;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("EDID")) g.edid = cstr(s);
        else if (s.type == fourcc("FNAM") && s.size >= 1) g.type = char(s.data[0]);
        else if (s.type == fourcc("FLTV") && s.size >= 4) g.value = rdf(s.data);
    }
    globals[g.formId] = std::move(g);
}

}  // namespace f3
