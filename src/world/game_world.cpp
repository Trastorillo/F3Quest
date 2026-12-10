#include "world/game_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "script/opcodes.h"
#include "world/actor.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

// Los textos del ESM van en Windows-1252: a UTF-8 (lo que no es Latin-1 se queda en '?')
std::string utf8(const uint8_t* p, size_t n) {
    std::string o;
    for (size_t i = 0; i < n && p[i]; ++i) {
        uint8_t c = p[i];
        if (c < 0x80) o += char(c);
        else if (c >= 0xA0) {
            o += char(0xC0 | (c >> 6));
            o += char(0x80 | (c & 0x3F));
        } else if (c == 0x92 || c == 0x91) o += '\'';
        else if (c == 0x93 || c == 0x94) o += '"';
        else if (c == 0x85) o += "...";
        else if (c == 0x96 || c == 0x97) o += '-';
        else o += '?';
    }
    return o;
}

uint32_t argForm(const ScriptCall& c, size_t i) { return i < c.args.size() ? c.args[i].form : 0; }
double argNum(const ScriptCall& c, size_t i) { return i < c.args.size() ? c.args[i].num : 0.0; }

std::string lower(std::string s) {
    for (char& ch : s) ch = char(std::tolower(uint8_t(ch)));
    return s;
}

// Valor de actor que no ha puesto ningún guion: S.P.E.C.I.A.L. (5-11) a 5, salud (16) a 100, partes del cuerpo
// (25-31) sanas, puntos de acción (12) a 70; lo demás 0
double defaultAV(int av) {
    if (av >= 5 && av <= 11) return 5;
    if (av == 16 || (av >= 25 && av <= 31)) return 100;
    if (av == 12) return 70;
    return 0;
}

constexpr uint16_t kBlockGameMode = 0, kBlockOnActivate = 2, kBlockSayToDone = 7, kBlockOnPackageStart = 15,
                   kBlockOnPackageDone = 16, kBlockOnPackageChange = 20, kBlockOnLoad = 21, kBlockOnTrigger = 24,
                   kBlockOnTriggerEnter = 26, kBlockOnTriggerLeave = 27;
// Paquetes de IA
constexpr float kWalkSpeed = 85;        // unidades/s de un personaje que anda
constexpr float kEscortWait = 350;      // escoltar: espera si el jugador está más lejos
constexpr float kReevaluate = 1.0f;     // cada cuánto se mira otra vez qué paquete toca (s)
constexpr uint8_t kPackFind = 0, kPackEscort = 2, kPackTravel = 6;
constexpr uint32_t kPlayerBase = 0x7;

}  // namespace

GameWorld::GameWorld(const EsmFile& esm, const QuestDb& db, GameView& view)
    : esm_(esm), db_(db), view_(view), rt_(esm, db, this) {
    rt_.log = [this](const std::string& s) { view_.log(s); };
    RefState& p = refs_[QuestRuntime::kPlayerRef];
    p.ref = QuestRuntime::kPlayerRef;
    p.base = kPlayerBase;
    p.actor = true;
    p.name = "Player";
}

std::string GameWorld::name(uint32_t id) const {
    if (id == QuestRuntime::kPlayerRef) return "player";
    if (const Record* r = esm_.byFormId(id)) {
        std::string e = esm_.editorId(*r);
        if (!e.empty()) return e;
    }
    char b[16];
    std::snprintf(b, sizeof b, "%08X", id);
    return b;
}

std::string GameWorld::cellName(uint32_t cell) const { return cell ? name(cell) : std::string(); }

GameWorld::RefState* GameWorld::ref(uint32_t id) {
    if (!id) return nullptr;
    auto it = refs_.find(id);
    if (it != refs_.end()) return &it->second;
    const Record* r = esm_.byFormId(id);
    if (!r || (r->type != fourcc("REFR") && r->type != fourcc("ACHR") && r->type != fourcc("ACRE"))) return nullptr;
    RefState s;
    s.ref = id;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return nullptr;
    for (const SubRecord& sr : subs) {
        if (sr.type == fourcc("NAME") && sr.size >= 4) s.base = rd32(sr.data);
        else if (sr.type == fourcc("DATA") && sr.size >= 24)
            for (int i = 0; i < 3; ++i) {
                s.pos[i] = rdf(sr.data + i * 4);
                s.rot[i] = rdf(sr.data + 12 + i * 4);
            }
        else if (sr.type == fourcc("XPRM") && sr.size >= 12)
            for (int i = 0; i < 3; ++i) s.box[i] = rdf(sr.data + i * 4);  // medias medidas de la caja
    }
    if (const Record* b = esm_.byFormId(s.base)) s.baseType = b->type;
    if (const Record* c = esm_.cellOf(*r)) s.cell = c->formId;
    s.enabled = initiallyEnabled(esm_, *r);
    // La base: guion, nombre; si es un personaje, sexo y tipo de voz (de la plantilla si los hereda)
    uint32_t baseId = s.base;
    for (int depth = 0; depth < 4 && baseId; ++depth) {
        const Record* b = esm_.byFormId(baseId);
        if (!b || !esm_.subRecords(*b, subs, scratch)) break;
        bool isActor = b->type == fourcc("NPC_") || b->type == fourcc("CREA");
        s.actor = s.actor || isActor;
        uint32_t tpl = 0;
        uint16_t tplFlags = 0;
        uint32_t flags = 0, vtck = 0, scri = 0;
        std::string full;
        std::vector<uint32_t> pkid;
        for (const SubRecord& sr : subs) {
            if (sr.type == fourcc("PKID") && sr.size >= 4) pkid.push_back(rd32(sr.data));
            else if (sr.type == fourcc("SCRI") && sr.size >= 4) scri = rd32(sr.data);
            else if (sr.type == fourcc("VTCK") && sr.size >= 4) vtck = rd32(sr.data);
            else if (sr.type == fourcc("TPLT") && sr.size >= 4) tpl = rd32(sr.data);
            else if (sr.type == fourcc("FULL")) full = utf8(sr.data, sr.size);
            else if (sr.type == fourcc("ACBS") && sr.size >= 24) {
                flags = rd32(sr.data);
                tplFlags = uint16_t(sr.data[22] | (sr.data[23] << 8));
            }
        }
        if (depth == 0) {
            s.script = scri;
            s.name = full;
            s.female = isActor && b->type == fourcc("NPC_") && (flags & 1);
            s.voiceType = vtck;
            s.packages = pkid;
        } else {
            // Plantilla: lo que se hereda (rasgos 0x1: sexo y voz; guion 0x200; paquetes 0x10; nombre 0x1...)
            if (!s.voiceType) s.voiceType = vtck;
            if (s.packages.empty() && (tplFlags & 0x10)) s.packages = pkid;
            if (!s.script && (tplFlags & 0x200)) s.script = scri;
            if (s.name.empty()) s.name = full;
        }
        baseId = (tpl && (tplFlags & 0x211)) ? tpl : 0;
        if (depth == 0 && tpl && (tplFlags & 0x1) && b->type == fourcc("NPC_")) {
            const Record* tb = esm_.byFormId(tpl);
            if (tb && tb->type == fourcc("NPC_") && esm_.subRecords(*tb, subs, scratch))
                for (const SubRecord& sr : subs)
                    if (sr.type == fourcc("ACBS") && sr.size >= 4) s.female = rd32(sr.data) & 1;
        }
    }
    return &refs_.emplace(id, std::move(s)).first->second;
}

bool GameWorld::newGame(const std::string& cellEdid, const std::string& questEdid) {
    const Record* cell = esm_.byEditorId(cellEdid);
    const Quest* q = db_.questByEdid(questEdid);
    if (!cell || cell->type != fourcc("CELL") || !q) {
        log("partida nueva: no está la celda " + cellEdid + " o la misión " + questEdid);
        return false;
    }
    player().cell = cell->formId;
    enterCell(cell->formId);
    rt_.newGame();
    rt_.startQuest(q->formId);
    rt_.runMenuMode();  // la partida nueva empieza en un menú: el MenuMode de CG00 pone la etapa 0
    return true;
}

void GameWorld::enterCell(uint32_t cell) {
    enteredCell_ = cell;
    scripted_.clear();
    actors_.clear();
    std::set<uint32_t> seen, seenActors;
    if (const Record* c = esm_.byFormId(cell))
        for (const Record* r : esm_.cellChildren(*c)) {
            if (r->type != fourcc("REFR") && r->type != fourcc("ACHR") && r->type != fourcc("ACRE")) continue;
            RefState* s = ref(r->formId);
            if (s && s->script && s->cell == cell && seen.insert(s->ref).second) scripted_.push_back(s->ref);
            if (s && s->actor && s->cell == cell && seenActors.insert(s->ref).second) actors_.push_back(s->ref);
        }
    // Las que han llegado con MoveTo desde otra celda
    for (auto& [id, s] : refs_) {
        if (id == QuestRuntime::kPlayerRef || s.cell != cell) continue;
        if (s.script && seen.insert(id).second) scripted_.push_back(id);
        if (s.actor && seenActors.insert(id).second) actors_.push_back(id);
    }
    // Disparadores: caja con guion que tiene OnTrigger, OnTriggerEnter u OnTriggerLeave
    int nTriggers = 0;
    for (uint32_t id : scripted_) {
        RefState* s = ref(id);
        if (!s) continue;
        s->trigger = s->box[0] > 0 && s->box[1] > 0 && s->box[2] > 0 &&
                     (rt_.scriptHasBlock(s->script, kBlockOnTrigger) || rt_.scriptHasBlock(s->script, kBlockOnTriggerEnter) ||
                      rt_.scriptHasBlock(s->script, kBlockOnTriggerLeave));
        s->inside = false;
        nTriggers += s->trigger;
    }
    log("celda " + name(cell) + ": " + std::to_string(scripted_.size()) + " referencias con guion, " +
        std::to_string(nTriggers) + " disparadores, " + std::to_string(actors_.size()) + " personajes");
    for (uint32_t id : scripted_) {
        RefState* s = ref(id);
        if (s && s->enabled) rt_.runObjectScript(id, s->script, kBlockOnLoad);
    }
}

void GameWorld::setPlayerPos(const float pos[3], float yaw) {
    RefState& p = player();
    std::memcpy(p.pos, pos, sizeof(p.pos));
    p.rot[2] = yaw;
}

void GameWorld::tick(float dt) {
    if (menuOpen()) {
        rt_.runMenuMode();
        return;
    }
    if (player().cell != enteredCell_) enterCell(player().cell);
    // Frases: cuando acaba una, la siguiente respuesta de la misma INFO o se termina la INFO
    std::vector<Talk> finished;
    for (size_t i = 0; i < talks_.size();) {
        Talk& t = talks_[i];
        t.left -= dt;
        if (t.left > 0) { ++i; continue; }
        const DialogInfo* in = db_.infos.count(t.info) ? &db_.infos.at(t.info) : nullptr;
        if (in && t.response + 1 < in->responses.size()) {
            ++t.response;
            startLine(t);
            ++i;
            continue;
        }
        finished.push_back(t);
        talks_.erase(talks_.begin() + long(i));
    }
    for (const Talk& t : finished) finishTalk(t);
    rt_.tick(dt);
    if (!cellReady_) return;
    runTriggers();
    if (menuOpen()) return;
    runPackages(dt);
    // GameMode de los objetos de la celda del jugador, cada fotograma
    std::vector<uint32_t> list = scripted_;
    for (uint32_t id : list) {
        RefState* s = ref(id);
        if (!s || !s->enabled || s->cell != player().cell || menuOpen()) continue;
        rt_.runObjectScript(id, s->script, kBlockGameMode, 0, 0, dt);
    }
}

// ---------------------------------------------------------------- diálogo

const std::vector<uint32_t>& GameWorld::orderedInfos(uint32_t topic) {
    auto it = ordered_.find(topic);
    if (it != ordered_.end()) return it->second;
    std::vector<uint32_t>& out = ordered_[topic];
    auto ti = db_.topics.find(topic);
    if (ti == db_.topics.end()) return out;
    // Orden del tema: cada INFO dice cuál va antes (PNAM). Se empieza por las que no tienen anterior en el tema.
    const std::vector<uint32_t>& infos = ti->second.infos;
    std::set<uint32_t> inTopic(infos.begin(), infos.end());
    std::multimap<uint32_t, uint32_t> next;
    std::vector<uint32_t> heads;
    for (uint32_t id : infos) {
        uint32_t prev = db_.infos.count(id) ? db_.infos.at(id).prevInfo : 0;
        if (prev && inTopic.count(prev) && prev != id) next.emplace(prev, id);
        else heads.push_back(id);
    }
    std::set<uint32_t> done;
    std::vector<uint32_t> stack(heads.rbegin(), heads.rend());
    while (!stack.empty()) {
        uint32_t id = stack.back();
        stack.pop_back();
        if (!done.insert(id).second) continue;
        out.push_back(id);
        auto range = next.equal_range(id);
        std::vector<uint32_t> kids;
        for (auto k = range.first; k != range.second; ++k) kids.push_back(k->second);
        for (auto k = kids.rbegin(); k != kids.rend(); ++k) stack.push_back(*k);
    }
    for (uint32_t id : infos)  // ciclos: al final, en el orden del ESM
        if (done.insert(id).second) out.push_back(id);
    return out;
}

bool GameWorld::infoUsable(const DialogInfo& in, uint32_t speaker, uint32_t target) {
    if ((in.flags & 0x04) && said_.count(in.formId)) return false;
    if (in.quest && !rt_.running(in.quest)) return false;
    return evalConditions(in.conditions, speaker, target, rt_);
}

bool GameWorld::say(uint32_t speaker, uint32_t target, uint32_t topic) {
    for (const Talk& t : talks_)
        if (t.speaker == speaker) return false;  // ya está hablando
    RefState* s = ref(speaker);
    if (!s || !s->enabled || s->cell != player().cell) return false;  // fuera de la celda del jugador: nada
    for (uint32_t id : orderedInfos(topic)) {
        auto ii = db_.infos.find(id);
        if (ii == db_.infos.end() || !infoUsable(ii->second, speaker, target)) continue;
        Talk t;
        t.speaker = speaker;
        t.target = target;
        t.topic = topic;
        t.info = id;
        talks_.push_back(t);
        rt_.runResultScript(ii->second.beginScript, speaker, "INFO " + name(id) + " (al empezar)");
        // El guion del principio puede cambiarlo todo; se busca otra vez la charla
        for (Talk& tt : talks_)
            if (tt.speaker == speaker && tt.info == id) {
                startLine(tt);
                break;
            }
        return true;
    }
    log("  " + name(speaker) + " no tiene nada que decir en " + name(topic));
    return false;
}

void GameWorld::startLine(Talk& t) {
    const DialogInfo& in = db_.infos.at(t.info);
    SpeechLine l;
    l.speaker = t.speaker;
    l.target = t.target;
    l.topic = t.topic;
    l.info = t.info;
    l.response = int(t.response);
    RefState* s = ref(t.speaker);
    if (s) {
        l.speakerName = s->name;
        std::memcpy(l.pos, s->pos, sizeof(l.pos));
        if (s->voiceType) l.voiceFolder = "sound\\voice\\fallout3.esm\\" + lower(name(s->voiceType));
    }
    int number = 1;
    if (t.response < in.responses.size()) {
        const Response& r = in.responses[t.response];
        l.text = utf8(reinterpret_cast<const uint8_t*>(r.text.data()), r.text.size());
        number = r.number ? r.number : int(t.response) + 1;
    }
    char b[32];
    std::snprintf(b, sizeof b, "_%08x_%d.ogg", t.info, number);
    l.voiceSuffix = b;
    float d = view_.speak(l);
    if (d < 0) d = std::max(2.0f, float(l.text.size()) * 0.07f);
    t.left = d + 0.4f;  // un respiro entre frases
}

void GameWorld::finishTalk(const Talk& t) {
    const DialogInfo& in = db_.infos.at(t.info);
    said_.insert(t.info);
    rt_.runResultScript(in.endScript, t.speaker, "INFO " + name(t.info) + " (al acabar)");
    view_.speechDone(t.speaker);
    if (RefState* s = ref(t.speaker); s && s->script)
        rt_.runObjectScript(t.speaker, s->script, kBlockSayToDone, 0, t.topic);
    // Opciones para el jugador (TCLT): los temas que el que habla puede contestar
    if (t.target != QuestRuntime::kPlayerRef || in.choices.empty() || (in.flags & 0x01)) return;
    MessageBox m;
    m.kind = MessageBox::kDialogue;
    m.title = ref(t.speaker) ? ref(t.speaker)->name : name(t.speaker);
    std::vector<uint32_t> topics;
    for (uint32_t topic : in.choices) {
        for (uint32_t id : orderedInfos(topic)) {
            auto ii = db_.infos.find(id);
            if (ii == db_.infos.end() || !infoUsable(ii->second, t.speaker, t.target)) continue;
            const std::string& prompt = ii->second.prompt;
            std::string text = !prompt.empty() ? prompt
                               : db_.topics.count(topic) ? db_.topics.at(topic).name : name(topic);
            m.buttons.push_back(utf8(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
            topics.push_back(topic);
            break;
        }
    }
    if (m.buttons.empty()) return;
    menuTopics_ = topics;
    menuSpeaker_ = t.speaker;
    openMenu(m);
}

// ---------------------------------------------------------------- menús

void GameWorld::openMenu(const MessageBox& m) {
    if (m.kind != MessageBox::kNotification) menu_ = m;
    std::string line = "  [menú] " + m.title + (m.title.empty() ? "" : ": ") + m.text;
    for (size_t i = 0; i < m.buttons.size(); ++i) line += "  <" + std::to_string(i) + ": " + m.buttons[i] + ">";
    log(line);
    view_.showMessage(m);
}

void GameWorld::pressButton(int index) {
    if (!menuOpen()) return;
    MessageBox m = menu_;
    menu_ = MessageBox{};
    menu_.kind = MessageBox::kNotification;
    log("  botón " + std::to_string(index) + (index >= 0 && size_t(index) < m.buttons.size() ? " (" + m.buttons[size_t(index)] + ")" : ""));
    if (m.kind == MessageBox::kDialogue) {
        if (index >= 0 && size_t(index) < menuTopics_.size()) say(menuSpeaker_, QuestRuntime::kPlayerRef, menuTopics_[size_t(index)]);
        return;
    }
    if (m.kind == MessageBox::kMessage) button_ = index;
}

void GameWorld::showMessage(uint32_t mesg) {
    const Record* r = esm_.byFormId(mesg);
    if (!r || r->type != fourcc("MESG")) return;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return;
    MessageBox m;
    m.id = mesg;
    uint32_t flags = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("FULL")) m.title = utf8(s.data, s.size);
        else if (s.type == fourcc("DESC")) m.text = utf8(s.data, s.size);
        else if (s.type == fourcc("ITXT")) m.buttons.push_back(utf8(s.data, s.size));
        else if (s.type == fourcc("DNAM") && s.size >= 4) flags = rd32(s.data);
    }
    // DNAM 0x1: caja de mensaje (espera un botón). Si no, aviso en una esquina.
    if (flags & 1) {
        m.kind = MessageBox::kMessage;
        if (m.buttons.empty()) m.buttons.push_back("OK");
    } else {
        m.kind = MessageBox::kNotification;
        m.buttons.clear();
    }
    if (m.title.empty() && m.text.empty()) m.title = name(mesg);
    button_ = -1;
    openMenu(m);
}

// ---------------------------------------------------------------- funciones del mundo

void GameWorld::moveTo(uint32_t who, uint32_t marker, const float offset[3]) {
    RefState* w = ref(who);
    RefState* m = ref(marker);
    if (!w || !m) {
        log("  MoveTo: no se encuentra " + name(who) + " o " + name(marker));
        return;
    }
    uint32_t fromCell = w->cell;
    for (int i = 0; i < 3; ++i) w->pos[i] = m->pos[i] + offset[i];
    w->rot[2] = m->rot[2];
    w->cell = m->cell;
    if (who == QuestRuntime::kPlayerRef) {
        view_.movePlayer(w->cell, cellName(w->cell), w->pos, w->rot[2]);
        return;
    }
    if (w->cell == player().cell) view_.moveRef(who, w->pos, w->rot);
    else if (fromCell == player().cell) view_.enableRef(who, false);  // se va de la celda
}

// ---------------------------------------------------------------- activar, puertas y disparadores

bool GameWorld::hasActivate(uint32_t id) {
    RefState* s = ref(id);
    return s && s->script && rt_.scriptHasBlock(s->script, kBlockOnActivate);
}

bool GameWorld::activate(uint32_t id) {
    RefState* s = ref(id);
    if (!s || !s->enabled) return false;
    if (hasActivate(id) && !activating_.count(id)) {
        activating_.insert(id);
        rt_.runObjectScript(id, s->script, kBlockOnActivate, QuestRuntime::kPlayerRef);
        activating_.erase(id);
        return true;
    }
    return defaultActivate(id);
}

// Lo que hace una referencia al activarla si su guion no dice otra cosa (o su guion llama a Activate)
bool GameWorld::defaultActivate(uint32_t id) {
    RefState* s = ref(id);
    if (!s || s->baseType != fourcc("DOOR")) return false;
    if (s->locked) {
        log("  " + name(id) + " está cerrada con llave");
        return true;
    }
    setOpen(id, !s->open);
    return true;
}

void GameWorld::setOpen(uint32_t id, bool open) {
    RefState* s = ref(id);
    if (!s || s->open == open) return;
    s->open = open;
    log("  " + name(id) + (open ? " se abre" : " se cierra"));
    if (s->cell == player().cell) view_.setOpenState(id, open);
}

std::vector<uint32_t> GameWorld::usables() {
    std::vector<uint32_t> out;
    for (uint32_t id : scripted_) {
        RefState* s = ref(id);
        if (s && s->enabled && s->cell == player().cell && !s->actor && !s->trigger && s->baseType != fourcc("DOOR") &&
            hasActivate(id))
            out.push_back(id);
    }
    return out;
}

bool GameWorld::refPos(uint32_t id, float out[3]) {
    RefState* s = ref(id);
    if (!s) return false;
    std::memcpy(out, s->pos, sizeof(s->pos));
    return true;
}

std::vector<uint32_t> GameWorld::triggers() const {
    std::vector<uint32_t> out;
    for (uint32_t id : scripted_) {
        auto it = refs_.find(id);
        if (it != refs_.end() && it->second.trigger && it->second.cell == player().cell) out.push_back(id);
    }
    return out;
}

bool GameWorld::playerInside(uint32_t trigger) const {
    auto it = refs_.find(trigger);
    return it != refs_.end() && it->second.inside;
}

// El jugador en las cajas de los disparadores: OnTriggerEnter al entrar, OnTrigger mientras está dentro y
// OnTriggerLeave al salir. La caja gira con la referencia (solo alrededor de Z); se prueban dos puntos del
// jugador, cerca de los pies y a media altura.
void GameWorld::runTriggers() {
    const RefState& p = player();
    std::vector<uint32_t> list = scripted_;
    for (uint32_t id : list) {
        RefState* s = ref(id);
        if (!s || !s->trigger || s->cell != p.cell) continue;
        bool inside = false;
        if (s->enabled) {
            float dx = p.pos[0] - s->pos[0], dy = p.pos[1] - s->pos[1];
            float c = std::cos(s->rot[2]), sn = std::sin(s->rot[2]);
            float lx = c * dx - sn * dy, ly = sn * dx + c * dy;
            for (float h : {10.0f, 60.0f * scale_}) {
                float lz = p.pos[2] + h - s->pos[2];
                if (std::fabs(lx) <= s->box[0] && std::fabs(ly) <= s->box[1] && std::fabs(lz) <= s->box[2]) inside = true;
            }
        }
        bool was = s->inside;
        s->inside = inside;
        if (inside && !was) {
            log("  el jugador entra en " + name(id));
            rt_.runObjectScript(id, s->script, kBlockOnTriggerEnter, QuestRuntime::kPlayerRef);
        }
        if (inside) rt_.runObjectScript(id, s->script, kBlockOnTrigger, QuestRuntime::kPlayerRef);
        if (!inside && was) rt_.runObjectScript(id, s->script, kBlockOnTriggerLeave, QuestRuntime::kPlayerRef);
    }
}

// ---------------------------------------------------------------- paquetes de IA
//
// Lo mínimo para la coreografía de CG01: cada personaje sigue el primer paquete de su lista (PKID) cuyas
// condiciones se cumplen (o el que le ha puesto AddScriptPackage). Si el paquete lleva a una referencia (PLDT
// tipo 0), anda hacia ella en línea recta (aún no hay malla de navegación); al llegar, en los de viajar, buscar y
// escoltar, corre el guion del final (POEA) y el bloque OnPackageDone. Escoltar espera si el jugador se queda atrás.

const GameWorld::Package* GameWorld::package(uint32_t id) {
    if (!id) return nullptr;
    auto it = packs_.find(id);
    if (it != packs_.end()) return &it->second;
    const Record* r = esm_.byFormId(id);
    if (!r || r->type != fourcc("PACK")) return nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return nullptr;
    Package p;
    p.id = id;
    ScriptCode* next = nullptr;  // guion que viene detrás de POBA / POEA / POCA
    ScriptCode change;
    for (size_t i = 0; i < subs.size();) {
        const SubRecord& s = subs[i];
        if (s.type == fourcc("PKDT") && s.size >= 5) p.type = s.data[4];
        else if (s.type == fourcc("PLDT") && s.size >= 12) {
            p.locType = int32_t(rd32(s.data));
            p.locRef = rd32(s.data + 4);
            p.radius = float(int32_t(rd32(s.data + 8)));
        } else if (s.type == fourcc("CTDA")) {
            Condition c;
            if (readCondition(s, c)) p.conditions.push_back(c);
        } else if (s.type == fourcc("POBA")) next = &p.begin;
        else if (s.type == fourcc("POEA")) next = &p.end;
        else if (s.type == fourcc("POCA")) next = &change;
        else if (s.type == fourcc("SCHR") && next) {
            size_t j = readScriptSubs(subs, i, *next);
            i = j > i ? j : i + 1;
            next = nullptr;
            continue;
        }
        ++i;
    }
    return &packs_.emplace(id, std::move(p)).first->second;
}

void GameWorld::evaluatePackage(uint32_t actor) {
    RefState* a = ref(actor);
    if (!a || !a->actor || actor == QuestRuntime::kPlayerRef) return;
    uint32_t pick = a->package;
    if (!pick)
        for (uint32_t pid : a->packages) {
            const Package* p = package(pid);
            if (p && evalConditions(p->conditions, actor, 0, rt_)) {
                pick = pid;
                break;
            }
        }
    if (pick == a->current) return;
    uint32_t old = a->current;
    a->current = pick;
    a->packageDone = false;
    log("  " + name(actor) + ": paquete " + (pick ? name(pick) : std::string("ninguno")));
    if (old && a->script) rt_.runObjectScript(actor, a->script, kBlockOnPackageChange, 0, old);
    if (const Package* p = package(pick)) {
        rt_.runResultScript(p->begin, actor, name(pick) + " (al empezar)");
        if (a->script) rt_.runObjectScript(actor, a->script, kBlockOnPackageStart, 0, pick);
    }
}

void GameWorld::runPackages(float dt) {
    std::vector<uint32_t> list = actors_;
    const RefState& pl = player();
    for (uint32_t id : list) {
        RefState* a = ref(id);
        if (!a || !a->enabled || a->cell != pl.cell || (a->packages.empty() && !a->package)) continue;
        a->evalTimer -= dt;
        if (a->evalTimer <= 0) {
            a->evalTimer = kReevaluate;
            evaluatePackage(id);
            a = ref(id);
        }
        if (!a->current || a->packageDone) continue;
        const Package* p = package(a->current);
        if (!p || p->locType != 0) continue;  // solo "cerca de una referencia"
        RefState* m = ref(p->locRef);
        if (!m || m->cell != a->cell) continue;
        float dx = m->pos[0] - a->pos[0], dy = m->pos[1] - a->pos[1];
        float dist = std::sqrt(dx * dx + dy * dy);
        float arrive = std::max(p->radius, 24.0f);
        if (dist > arrive) {
            if (p->type == kPackEscort) {
                float px = pl.pos[0] - a->pos[0], py = pl.pos[1] - a->pos[1];
                if (px * px + py * py > kEscortWait * kEscortWait) continue;  // espera al jugador
            }
            float step = std::min(dist, kWalkSpeed * dt);
            a->pos[0] += dx / dist * step;
            a->pos[1] += dy / dist * step;
            a->rot[2] = std::atan2(dx, dy);  // el giro del juego va en sentido horario desde +Y
            view_.moveRef(id, a->pos, a->rot);
            if (dist - step > arrive) continue;
        }
        // Ha llegado
        a->packageDone = true;
        if (m->baseType == fourcc("STAT")) a->rot[2] = m->rot[2];  // los marcadores dicen hacia dónde mirar
        view_.moveRef(id, a->pos, a->rot);
        uint32_t pid = a->current;
        log("  " + name(id) + " llega a " + name(p->locRef) + " (" + name(pid) + ")");
        if (p->type != kPackTravel && p->type != kPackEscort && p->type != kPackFind) continue;
        if (a->package == pid) a->package = 0;  // los paquetes de guion se quitan al acabar
        rt_.runResultScript(p->end, id, name(pid) + " (al acabar)");
        if (RefState* b = ref(id); b && b->script) rt_.runObjectScript(id, b->script, kBlockOnPackageDone, 0, pid);
    }
}

void GameWorld::unsupported(const std::string& f, const ScriptCall& c) {
    if (unsupported_[f]++ == 0) {
        std::string line = "  (aún no se hace) ";
        if (c.explicitTarget) line += name(c.target) + ".";
        line += f;
        for (const ScriptArg& a : c.args) {
            line += " ";
            if (a.kind == ScriptArg::kForm) line += name(a.form);
            else if (a.kind == ScriptArg::kString) line += "\"" + a.str + "\"";
            else {
                char b[32];
                std::snprintf(b, sizeof b, "%g", a.num);
                line += b;
            }
        }
        log(line);
    }
}

double GameWorld::call(const ScriptCall& c) {
    const char* nm = opcodeName(c.op);
    std::string f = nm ? nm : "?";
    uint32_t t = c.target ? c.target : c.self;
    RefState* T = ref(t);
    auto sameCell = [&](RefState* a, RefState* b) { return a && b && a->cell == b->cell; };

    // Consultas
    if (f == "GetIsID") return T && T->base == argForm(c, 0);
    if (f == "GetIsReference") return t == argForm(c, 0);
    if (f == "GetDisabled") return T ? !T->enabled : 0;
    if (f == "GetInCell") return T && T->cell == argForm(c, 0);
    if (f == "GetInSameCell") return sameCell(T, ref(argForm(c, 0)));
    if (f == "GetIsSex") return T && double(t == QuestRuntime::kPlayerRef ? female_ : T->female) == argNum(c, 0);
    if (f == "GetPCIsSex") return double(female_) == argNum(c, 0);
    if (f == "GetIsVoiceType") {
        if (!T) return 0;
        uint32_t v = argForm(c, 0);
        if (T->voiceType == v) return 1;
        // Puede ser una lista de formularios (FLST)
        if (const Record* r = esm_.byFormId(v); r && r->type == fourcc("FLST")) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (esm_.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("LNAM") && s.size >= 4 && rd32(s.data) == T->voiceType) return 1;
        }
        return 0;
    }
    if (f == "GetDistance") {
        RefState* o = ref(argForm(c, 0));
        if (!sameCell(T, o)) return 1e9;
        float dx = T->pos[0] - o->pos[0], dy = T->pos[1] - o->pos[1], dz = T->pos[2] - o->pos[2];
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    if (f == "IsTalking" || f == "GetTalkedToPC") {
        if (f == "GetTalkedToPC") return 0;
        for (const Talk& k : talks_)
            if (k.speaker == t) return 1;
        return 0;
    }
    if (f == "GetIsCurrentPackage") return T && T->current == argForm(c, 0);
    if (f == "GetOpenState") return T && T->baseType == fourcc("DOOR") ? (T->open ? 1 : 3) : 0;  // 1 abierta, 3 cerrada
    if (f == "GetLocked") return T && T->locked;
    if (f == "GetScale") return t == QuestRuntime::kPlayerRef ? scale_ : 1;
    if (f == "GetObjectiveCompleted") return (double)objectivesDone_.count({argForm(c, 0), uint32_t(argNum(c, 1))});
    if (f == "GetButtonPressed") {
        int b = button_;
        button_ = -1;
        return b;
    }
    if (f == "GetAV" || f == "GetBaseAV" || f == "GetActorValue") {
        int av = int(argNum(c, 0));
        if (T) {
            auto it = T->av.find(av);
            if (it != T->av.end()) return it->second;
        }
        return defaultAV(av);
    }
    if (f == "GetHealthPercentage") return 1;
    if (f == "GetCurrentTime") return 10;
    if (f == "GetObjectiveDisplayed") return (double)objectivesShown_.count({argForm(c, 0), uint32_t(argNum(c, 1))});
    if (f == "GetLevel") return 1;
    if (f.rfind("Get", 0) == 0 || f.rfind("Is", 0) == 0 || f.rfind("Has", 0) == 0) {
        ++unsupported_[f];  // consulta sin hacer: 0 (sin traza, que salen en cada fotograma)
        return 0;
    }

    // Órdenes
    if (f == "MoveTo") {
        float off[3] = {float(argNum(c, 1)), float(argNum(c, 2)), float(argNum(c, 3))};
        moveTo(t, argForm(c, 0), off);
        return 0;
    }
    if (f == "Enable" || f == "Disable") {
        if (!T) return 0;
        bool on = f == "Enable";
        if (T->enabled != on) {
            T->enabled = on;
            log("  " + f + " " + name(t));
            if (T->cell == player().cell) view_.enableRef(t, on);
        }
        return 0;
    }
    if (f == "SayTo") {
        say(t, argForm(c, 0), argForm(c, 1));
        return 0;
    }
    if (f == "Say") {
        say(t, 0, argForm(c, 0));
        return 0;
    }
    if (f == "ShowMessage") {
        showMessage(argForm(c, 0));
        return 0;
    }
    if (f == "SexChange") {
        female_ = argNum(c, 0) != 0;
        log(std::string("  el jugador es ") + (female_ ? "mujer" : "hombre"));
        return 0;
    }
    if (f == "DisablePlayerControls" || f == "EnablePlayerControls") {
        controls_ = f == "EnablePlayerControls";
        view_.playerControls(controls_);
        return 0;
    }
    if (f == "PlaySound" || f == "PlaySound3D") {
        view_.playSound(argForm(c, 0), f == "PlaySound3D" && T ? T->pos : nullptr);
        return 0;
    }
    if (f == "ShowRaceMenu" || f == "GetPlayerName" || f == "PlayBink" || f == "ShowSPECIALBookMenu" ||
        f == "ShowTagSkillsMenu" || f == "ShowNameMenu") {
        // Menús que aún no existen: un cartel con un botón para seguir (mientras, corre el MenuMode)
        MessageBox m;
        m.kind = MessageBox::kPlaceholder;
        if (f == "ShowRaceMenu") m.title = "EDITOR DE CARA", m.text = "Aun no esta hecho: se queda la cara por defecto.";
        else if (f == "GetPlayerName" || f == "ShowNameMenu") m.title = "NOMBRE", m.text = "Aun no se puede escribir el nombre.";
        else if (f == "PlayBink") {
            std::string v = c.args.empty() ? "" : c.args[0].str;
            size_t sl = v.find_last_of("\\/");
            if (sl != std::string::npos) v = v.substr(sl + 1);
            if (v.size() > 4 && lower(v.substr(v.size() - 4)) == ".bik") v.resize(v.size() - 4);
            // Salto de tiempo ("1 year later"): el nombre del vídeo de título, en mayúsculas
            for (char& ch : v) ch = char(std::toupper(uint8_t(ch)));
            m.title = v;
            m.text = "(Salto de tiempo. El video aun no se reproduce.)";
        } else m.title = f, m.text = "Aun no esta hecho.";
        m.buttons.push_back("Continuar");
        openMenu(m);
        return 0;
    }
    if (f == "AddScriptPackage") {
        if (!T) return 0;
        T->package = argForm(c, 0);
        log("  " + name(t) + ".AddScriptPackage " + name(argForm(c, 0)) +
            (t == QuestRuntime::kPlayerRef ? " (el jugador no se mueve solo)" : ""));
        evaluatePackage(t);
        return 0;
    }
    if (f == "RemoveScriptPackage") {
        if (!T) return 0;
        T->package = 0;
        evaluatePackage(t);
        return 0;
    }
    if (f == "EvaluatePackage") {
        if (T) T->evalTimer = kReevaluate;
        evaluatePackage(t);
        return 0;
    }
    if (f == "SetOpenState") {
        setOpen(t, argNum(c, 0) != 0);
        return 0;
    }
    if (f == "Lock" || f == "Unlock") {
        if (T) T->locked = f == "Lock";
        return 0;
    }
    if (f == "SetScale") {
        if (t != QuestRuntime::kPlayerRef) { unsupported(f, c); return 0; }
        scale_ = float(argNum(c, 0));
        log("  el jugador mide " + std::to_string(scale_));
        view_.playerScale(scale_, toddler_);
        return 0;
    }
    if (f == "SetPCToddler") {
        toddler_ = argNum(c, 0) != 0;
        log(std::string("  el jugador ") + (toddler_ ? "anda como un bebé" : "anda como siempre"));
        view_.playerScale(scale_, toddler_);
        return 0;
    }
    if (f == "Look" || f == "LookAt") {
        // Mirar a alguien: de momento se gira el cuerpo, si no va andando a algún sitio
        RefState* o = ref(argForm(c, 0));
        if (!T || !o || !T->actor || t == QuestRuntime::kPlayerRef || T->cell != o->cell) return 0;
        if (T->current && !T->packageDone) return 0;
        T->rot[2] = std::atan2(o->pos[0] - T->pos[0], o->pos[1] - T->pos[1]);
        if (T->cell == player().cell) view_.moveRef(t, T->pos, T->rot);
        return 0;
    }
    if (f == "SetObjectiveCompleted") {
        std::pair<uint32_t, uint32_t> k{argForm(c, 0), uint32_t(argNum(c, 1))};
        if (argNum(c, 2) != 0) objectivesDone_.insert(k);
        else objectivesDone_.erase(k);
        return 0;
    }
    if (f == "CompleteAllObjectives") {
        for (const auto& k : objectivesShown_)
            if (k.first == argForm(c, 0)) objectivesDone_.insert(k);
        return 0;
    }
    if (f == "SetAV" || f == "ForceAV" || f == "ModAV" || f == "SetActorValue" || f == "ModActorValue") {
        if (!T) return 0;
        int av = int(argNum(c, 0));
        bool mod = f.rfind("Mod", 0) == 0;
        double base = T->av.count(av) ? T->av[av] : defaultAV(av);
        T->av[av] = mod ? base + argNum(c, 1) : argNum(c, 1);
        return 0;
    }
    if (f == "SetObjectiveDisplayed") {
        std::pair<uint32_t, uint32_t> k{argForm(c, 0), uint32_t(argNum(c, 1))};
        if (argNum(c, 2) == 0) {
            objectivesShown_.erase(k);
            return 0;
        }
        if (!objectivesShown_.insert(k).second) return 0;
        // Aviso con el texto del objetivo
        auto qi = db_.quests.find(k.first);
        if (qi != db_.quests.end())
            for (const QuestObjective& o : qi->second.objectives)
                if (uint32_t(o.index) == k.second && !o.text.empty()) {
                    MessageBox m;
                    m.kind = MessageBox::kNotification;
                    m.title = "Objetivo";
                    m.text = utf8(reinterpret_cast<const uint8_t*>(o.text.data()), o.text.size());
                    openMenu(m);
                }
        return 0;
    }
    if (f == "Activate") {
        // Dentro de su propio OnActivate, "Activate" es hacer lo de siempre (abrir la puerta...)
        if (activating_.count(t)) defaultActivate(t);
        else {
            RefState* a = ref(t);
            if (a && hasActivate(t)) {
                uint32_t who = argForm(c, 0) ? argForm(c, 0) : c.self ? c.self : QuestRuntime::kPlayerRef;
                activating_.insert(t);
                rt_.runObjectScript(t, a->script, kBlockOnActivate, who);
                activating_.erase(t);
            } else {
                defaultActivate(t);
            }
        }
        return 0;
    }
    // Sin efecto visible todavía, pero conocidas: se dejan en la traza una vez
    unsupported(f, c);
    return 0;
}

}  // namespace f3
