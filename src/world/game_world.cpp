#include "world/game_world.h"

#include "data/charset.h"
#include "data/own_records.h"
#include "world/origami.h"
#include "world/idle.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <queue>
#include <random>

#include "script/opcodes.h"
#include "world/actor.h"
#include "world/facegen.h"
#include "world/leveled.h"
#include "world/script_edits.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

uint32_t argForm(const ScriptCall& c, size_t i) { return i < c.args.size() ? c.args[i].form : 0; }
double argNum(const ScriptCall& c, size_t i) { return i < c.args.size() ? c.args[i].num : 0.0; }

std::string lower(std::string s) {
    for (char& ch : s) ch = char(std::tolower(uint8_t(ch)));
    return s;
}

constexpr uint16_t kBlockGameMode = 0, kBlockOnActivate = 2, kBlockOnAdd = 3, kBlockOnEquip = 4, kBlockSayToDone = 7,
                   kBlockOnHit = 8, kBlockOnHitWith = 9, kBlockOnDeath = 10, kBlockOnCombatEnd = 12,
                   kBlockOnStartCombat = 25, kBlockOnGrab = 33, kBlockOnRelease = 34, kBlockOnPackageStart = 15,
                   kBlockOnPackageDone = 16, kBlockOnPackageChange = 20, kBlockOnLoad = 21, kBlockOnTrigger = 24,
                   kBlockOnTriggerEnter = 26, kBlockOnTriggerLeave = 27;
// Paquetes de IA
constexpr float kWalkSpeed = 85;        // unidades/s de un personaje que anda
constexpr float kRunSpeed = 230;         // corriendo
constexpr uint32_t kPackAlwaysRun = 0x2000;
constexpr float kEscortWait = 350;      // escoltar: espera si el jugador está más lejos
constexpr float kOtherFloor = 200;      // un mueble más arriba o más abajo que esto está en otro piso
constexpr float kResume = 1.0f;        // lo que tardan en retomar una charla que el jugador interrumpió (s)
constexpr float kChatRest = 20.0f;     // lo que tarda un personaje en empezar otra charla con alguien (s)
constexpr float kAfterChat = 5.0f;     // lo que espera a mirar sus paquetes quien contestaba en una charla (s)
constexpr float kReevaluate = 1.0f;     // cada cuánto se mira otra vez qué paquete toca (s)
constexpr uint8_t kPackFind = 0, kPackFollow = 1, kPackEscort = 2, kPackEat = 3, kPackSleep = 4, kPackWander = 5, kPackTravel = 6,
                  kPackAccompany = 7, kPackUseItemAt = 8, kPackSandbox = 12, kPackPatrol = 13, kPackGuard = 14, kPackDialogue = 15,
                  kPackUseWeapon = 16;
constexpr uint32_t kPlayerBase = 0x7;

}  // namespace

GameWorld::GameWorld(const EsmFile& esm, const QuestDb& db, GameView& view)
    : esm_(esm), db_(db), view_(view), rt_(esm, db, this) {
    rt_.log = [this](const std::string& s) { view_.log(s); };
    setHooks(GameHooks{});
    setScriptEdits({});
    RefState& p = refs_[QuestRuntime::kPlayerRef];
    p.ref = QuestRuntime::kPlayerRef;
    p.base = kPlayerBase;
    {   // Sus facciones (PlayerFaction...): de ellas sale quién es su enemigo
        RefState b;
        b.ref = QuestRuntime::kPlayerRef;
        b.base = kPlayerBase;
        fillBase(b);
        p.factions = b.factions;
    }
    p.actor = true;
    p.name = "Player";
    for (const auto& [id, g] : db_.globals) {
        std::string e = lower(g.edid);
        if (e == "gamehour") hourGlob_ = id;
        else if (e == "gameday") dayGlob_ = id;
        else if (e == "gamemonth") monthGlob_ = id;
        else if (e == "gameyear") yearGlob_ = id;
        else if (e == "gamedayspassed") daysGlob_ = id;
        else if (e == "timescale") scaleGlob_ = id;
    }
}

// ---------------------------------------------------------------- reloj

double GameWorld::hour() const { return const_cast<QuestRuntime&>(rt_).getGlobal(hourGlob_); }
double GameWorld::daysPassed() const { return const_cast<QuestRuntime&>(rt_).getGlobal(daysGlob_); }

void GameWorld::advanceHours(double h) {
    if (h <= 0 || !hourGlob_) return;
    double hr = hour() + h;
    rt_.setGlobal(daysGlob_, daysPassed() + h / 24.0);
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    while (hr >= 24) {
        hr -= 24;
        double d = rt_.getGlobal(dayGlob_) + 1, m = rt_.getGlobal(monthGlob_);
        if (d > kDays[std::clamp(int(m), 0, 11)]) {
            d = 1;
            if (++m > 11) m = 0, rt_.setGlobal(yearGlob_, rt_.getGlobal(yearGlob_) + 1);
            rt_.setGlobal(monthGlob_, m);
        }
        rt_.setGlobal(dayGlob_, d);
    }
    rt_.setGlobal(hourGlob_, hr);
}

std::string GameWorld::textOf(const std::string& s) {
    return gameTextToUtf8(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

std::string GameWorld::placeName(uint32_t cell) const {
    auto full = [&](uint32_t id) {
        const Record* r = id ? esm_.byFormId(id) : nullptr;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (r && esm_.subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs)
                if (s.type == fourcc("FULL")) return gameTextToUtf8(s.data, s.size);
        return std::string();
    };
    if (auto it = x_.names.find(cell); it != x_.names.end()) return it->second;
    std::string n = full(cell);
    if (n.empty())
        if (const Record* c = esm_.byFormId(cell)) n = full(esm_.worldOf(*c));
    return n.empty() ? cellName(cell) : n;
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
    if (notRefs_.count(id)) return nullptr;
    for (uint32_t r : reading_)
        if (r == id) return nullptr;  // padres de activación en círculo
    const Record* r = esm_.byFormId(id);
    if (!r || !isPlacedType(r->type)) {
        notRefs_.insert(id);
        return nullptr;
    }
    RefState s;
    s.ref = id;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return nullptr;
    std::vector<std::pair<uint32_t, ActivateLink>> activatedBy;
    for (const SubRecord& sr : subs) {
        if (sr.type == fourcc("NAME") && sr.size >= 4) s.base = rd32(sr.data);
        else if (sr.type == fourcc("DATA") && sr.size >= 24)
            for (int i = 0; i < 3; ++i) {
                s.pos[i] = rdf(sr.data + i * 4);
                s.rot[i] = rdf(sr.data + 12 + i * 4);
            }
        else if (sr.type == fourcc("ONAM") && !sr.size) s.open = true;  // REFR: empieza abierta hasta que la partida lo cambie
        else if (sr.type == fourcc("XIBS")) s.noSandbox = true;
        else if (sr.type == fourcc("XPRM") && sr.size >= 12)
            for (int i = 0; i < 3; ++i) s.box[i] = rdf(sr.data + i * 4);  // medias medidas de la caja
        else if (sr.type == fourcc("XESP") && sr.size >= 5) {
            s.enableParent = rd32(sr.data);
            s.enableOpposite = (sr.data[4] & 1) != 0;
        } else if (sr.type == fourcc("XLKR") && sr.size >= 4) s.linkedRef = rd32(sr.data);
        else if (sr.type == fourcc("XTEL") && sr.size >= 28) {
            s.teleport = rd32(sr.data);
            for (int i = 0; i < 6; ++i) s.teleportPos[i] = rdf(sr.data + 4 + i * 4);
        } else if (sr.type == fourcc("XLOC") && sr.size >= 8) {  // cerradura: nivel, llave
            s.locked = s.lockable = true;
            s.lockDiff = sr.data[0];
            s.lockKey = rd32(sr.data + 4);
        } else if (sr.type == fourcc("XAPD") && sr.size >= 1) s.parentOnly = (sr.data[0] & 1) != 0;
        else if (sr.type == fourcc("XAPR") && sr.size >= 8) activatedBy.push_back({rd32(sr.data), {id, rdf(sr.data + 4)}});
        else if (sr.type == fourcc("XCNT") && sr.size >= 4) s.count = std::max(1, int(int32_t(rd32(sr.data))));
        else if (sr.type == fourcc("XOWN") && sr.size >= 4) s.ownerForm = rd32(sr.data);
    }
    if (s.teleport) adjustDoorExit(esm_, s.base, s.teleport, s.teleportPos, s.teleportPos[5]);
    s.selfEnabled = (r->flags & 0x800) == 0;
    // Con "enable parent" manda el padre: si los dos empiezan desactivados, al activarlo aparecen los dos
    if (!s.selfEnabled && s.enableParent && s.enableParent != s.ref) {
        const Record* p = esm_.byFormId(s.enableParent);
        s.selfEnabled = s.enableOpposite || (p && (p->flags & 0x800));
    }
    if (const Record* c = esm_.cellOf(*r)) setCell(s, c->formId);
    s.homeCell = s.cell;
    std::memcpy(s.homePos, s.pos, sizeof(s.pos));
    std::memcpy(s.homeRot, s.rot, sizeof(s.rot));
    reading_.push_back(id);
    computeEnabled(s);
    reading_.pop_back();
    fillBase(s);
    if (s.actor && placedDead(esm_, *r)) s.bornDead = true, hooks_.combat->markBornDead(id);
    s.inaccessible = s.baseType == fourcc("DOOR") && doorToNowhere(*r);
    if (s.inaccessible || (s.baseType != fourcc("DOOR") && s.baseType != fourcc("ACTI"))) s.open = false;
    s.pristine = refHash(s);
    if (s.enableParent) enableChildren_.emplace(s.enableParent, id);
    for (const auto& [parent, link] : activatedBy) activateChildren_.emplace(parent, link);
    return &refs_.emplace(id, std::move(s)).first->second;
}

void GameWorld::fillBase(RefState& s) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* b = esm_.byFormId(s.base)) s.baseType = b->type;
    // La base: guion, nombre; si es un personaje, sexo y tipo de voz (de la plantilla si los hereda)
    uint32_t baseId = s.base;
    LeveledScope leveled(s.ref);
    uint16_t wanted = 0xFFFF;
    for (int depth = 0; depth < 16 && baseId; ++depth) {
        const Record* b = esm_.byFormId(baseId);
        if (!b || !esm_.subRecords(*b, subs, scratch)) break;
        bool isActor = b->type == fourcc("NPC_") || b->type == fourcc("CREA");
        s.actor = s.actor || isActor;
        uint32_t tpl = 0;
        uint16_t tplFlags = 0;
        uint32_t flags = 0, vtck = 0, scri = 0;
        std::string full;
        std::vector<uint32_t> pkid;
        std::map<uint32_t, int> facs;
        uint32_t race = 0, cls = 0;
        for (const SubRecord& sr : subs) {
            if (sr.type == fourcc("PKID") && sr.size >= 4) pkid.push_back(rd32(sr.data));
            else if (sr.type == fourcc("SNAM") && sr.size >= 5 && isActor) facs[rd32(sr.data)] = sr.data[4];
            else if (sr.type == fourcc("RNAM") && sr.size >= 4 && b->type == fourcc("NPC_")) race = rd32(sr.data);
            else if (sr.type == fourcc("CNAM") && sr.size >= 4 && b->type == fourcc("NPC_")) cls = rd32(sr.data);
            else if (sr.type == fourcc("SCRI") && sr.size >= 4) scri = rd32(sr.data);
            else if (sr.type == fourcc("VTCK") && sr.size >= 4) vtck = rd32(sr.data);
            else if (sr.type == fourcc("VNAM") && sr.size == 4 && b->type == fourcc("TACT")) vtck = rd32(sr.data);
            else if (sr.type == fourcc("TPLT") && sr.size >= 4) tpl = rd32(sr.data);
            else if (sr.type == fourcc("FULL")) full = gameTextToUtf8(sr.data, sr.size);
            else if (sr.type == fourcc("ACBS") && sr.size >= 24) {
                flags = rd32(sr.data);
                tplFlags = uint16_t(sr.data[22] | (sr.data[23] << 8));
            }
        }
        // Plantilla (ACBS): cada dato marcado sale de ella y no de este registro. have() dice si a este nivel le toca
        // darlo: lo han pedido todos los de antes y este lo tiene propio.
        auto have = [&](uint16_t f) { return (wanted & f) && (!tpl || !(tplFlags & f)); };
        if (!isActor) {
            s.script = scri;
            s.name = full;
            s.voiceType = vtck;
            if (b->type == fourcc("PROJ"))  // mina armada: se llama como el arma que se saca de ella
                if (const Record* w = esm_.byFormId(mineItem(s.base)); w && esm_.subRecords(*w, subs, scratch))
                    for (const SubRecord& sr : subs)
                        if (sr.type == fourcc("FULL")) s.name = gameTextToUtf8(sr.data, sr.size);
            break;
        }
        if (depth == 0) s.creature = b->type == fourcc("CREA");
        if (have(0x1)) {  // rasgos
            s.female = b->type == fourcc("NPC_") && (flags & 1);
            s.voiceType = vtck;
            s.race = race;
            s.npcClass = cls;
        }
        if (have(0x4)) s.factions = facs;
        if (have(0x20)) s.packages = pkid;
        if (have(0x80)) {  // datos de base
            s.name = full;
            s.essential = (flags & 2) != 0;
        }
        if (have(0x200)) s.script = scri;
        wanted &= tplFlags;
        baseId = tpl && wanted ? pickLeveled(esm_, tpl, b->type) : 0;
    }
    // Raza de niño (RACE DATA, banderas tras las bonificaciones, alturas y pesos: 0x4 niño)
    if (const Record* rr = esm_.byFormId(s.race); rr && rr->type == fourcc("RACE") && esm_.subRecords(*rr, subs, scratch))
        for (const SubRecord& sr : subs)
            if (sr.type == fourcc("DATA") && sr.size >= 36) s.child = (rd32(sr.data + 32) & 0x4) != 0;
}

// Activada de verdad: la suya, y la de su padre de activación (XESP), al revés si lo pide
bool GameWorld::computeEnabled(RefState& s) {
    bool on = s.selfEnabled;
    if (on && s.enableParent && s.enableParent != s.ref) {
        RefState* p = ref(s.enableParent);
        bool parentOn = p ? p->enabled : true;
        on = s.enableOpposite ? !parentOn : parentOn;
    }
    s.enabled = on;
    return on;
}

bool GameWorld::enabled(uint32_t id) {
    RefState* s = ref(id);
    return s && s->enabled;
}

void GameWorld::setEnabled(uint32_t id, bool on) {
    RefState* s = ref(id);
    if (!s) return;
    s->selfEnabled = on;
    refreshEnabled(id);
}

// Vuelve a calcular si está activada y, si cambia, se lo dice a la vista y sigue con sus hijas
void GameWorld::refreshEnabled(uint32_t id) {
    std::vector<uint32_t> todo{id};
    std::set<uint32_t> seen;
    while (!todo.empty()) {
        uint32_t r = todo.back();
        todo.pop_back();
        if (!seen.insert(r).second) continue;
        RefState* s = ref(r);
        if (!s) continue;
        bool was = s->enabled;
        if (computeEnabled(*s) == was && r != id) continue;
        if (s->enabled != was) {
            log("  " + std::string(s->enabled ? "Enable " : "Disable ") + name(r));
            if (!s->enabled && s->actor) releaseSeat(*s);
            s->back = s->enabled && s->actor;
            if (here(*s)) view_.enableRef(r, s->enabled);
            else if (s->enabled && s->world && s->world == player().world) hiddenAway_.insert(r);  // se enseña al acercarse
            if (trade && !s->enabled && isLoose(r)) trade->gone(r);
            if (trade && !visiting_ && !s->actor && r == id) trade->refShown(r, s->enabled);  // las hijas van detrás, también allí
        }
        auto range = enableChildren_.equal_range(r);
        for (auto it = range.first; it != range.second; ++it) todo.push_back(it->second);
    }
}

void GameWorld::setHooks(const GameHooks& h) {
    hooks_.actors = h.actors ? h.actors : &defaultActors_;
    hooks_.combat = h.combat ? h.combat : &defaultCombat_;
    hooks_.race = h.race ? h.race : &noMenus_;
    hooks_.character = h.character ? h.character : &noMenus_;
    auto lg = [this](const std::string& s) { view_.log(s); };
    hooks_.actors->attach(this, this);
    hooks_.actors->log = lg;
    hooks_.combat->attach(this, this, hooks_.actors);
    hooks_.combat->log = lg;
}

bool GameWorld::newGame(const std::string& cellEdid, const std::string& questEdid) {
    const Record* cell = esm_.byEditorId(cellEdid);
    const Quest* q = db_.questByEdid(questEdid);
    if (!cell || cell->type != fourcc("CELL") || !q) {
        log("partida nueva: no está la celda " + cellEdid + " o la misión " + questEdid);
        return false;
    }
    ++loads_;
    vertibirds = {};
    pcBase = 0;
    campaign = {};
    skip_ = kSkipNo;
    setCell(player(), cell->formId);
    enterCell(cell->formId);
    rt_.newGame();
    rt_.startQuest(q->formId);
    rt_.runMenuMode();  // la partida nueva empieza en un menú: el MenuMode de CG00 pone la etapa 0
    return true;
}

// ---------------------------------------------------------------- dónde está cada cosa
//
// En un interior, lo que cuenta es la celda. En el exterior, la zona cargada: las celdas a kAreaRadius o menos de la
// del jugador (5x5). Las referencias persistentes del mundo cuelgan de una celda sin coordenadas: dónde están lo
// dice su posición. La celda del jugador en el exterior es siempre la de la rejilla.

uint32_t GameWorld::worldOfCell(uint32_t cell) {
    if (!cell) return 0;
    auto it = cellWorld_.find(cell);
    if (it != cellWorld_.end()) return it->second;
    const Record* c = esm_.byFormId(cell);
    return cellWorld_[cell] = c ? esm_.worldOf(*c) : 0;
}

void GameWorld::setCell(RefState& s, uint32_t cell) {
    s.cell = cell;
    s.world = worldOfCell(cell);
}

std::shared_ptr<const Worldspace> GameWorld::worldspace(uint32_t world) {
    if (!world) return nullptr;
    auto it = worlds_.find(world);
    if (it != worlds_.end()) return it->second;
    std::shared_ptr<const Worldspace> ws = view_.worldspace(world);  // la vista puede tenerlo ya
    if (!ws) {
        auto w = std::make_shared<Worldspace>();
        if (w->open(esm_, world)) ws = w;
    }
    return worlds_[world] = ws;
}

uint32_t GameWorld::cellAt(uint32_t world, float x, float y) {
    auto ws = worldspace(world);
    const Worldspace::CellInfo* ci = ws ? ws->cell(cellCoord(x), cellCoord(y)) : nullptr;
    return ci && ci->cell ? ci->cell->formId : 0;
}

// Celda de verdad: en el exterior, la de la rejilla
uint32_t GameWorld::cellOf(const RefState& s) {
    if (!s.world) return s.cell;
    uint32_t c = cellAt(s.world, s.pos[0], s.pos[1]);
    return c ? c : s.cell;
}

bool GameWorld::here(const RefState& s) const {
    const RefState& p = player();
    if (s.world != p.world) return false;
    if (!s.world) return s.cell == p.cell;
    return std::abs(cellCoord(s.pos[0]) - cellCoord(p.pos[0])) <= kAreaRadius &&
           std::abs(cellCoord(s.pos[1]) - cellCoord(p.pos[1])) <= kAreaRadius;
}

bool GameWorld::sameSpace(const RefState& a, const RefState& b) const {
    return a.world == b.world && (a.world || a.cell == b.cell);
}

// El jugador en el exterior: su celda es la de la rejilla donde está (si existe)
void GameWorld::fixPlayerCell() {
    RefState& p = player();
    if (!p.world) return;
    if (uint32_t c = cellAt(p.world, p.pos[0], p.pos[1])) p.cell = c;
}

void GameWorld::enterCell(uint32_t cell) {
    enteredCell_ = cell;
    const uint32_t world = worldOfCell(cell);
    // Si se sigue en el mismo mundo, lo que ya estaba en la zona se queda y solo entra lo nuevo
    const bool moving = world && world == areaWorld_ && !restoring_;
    areaWorld_ = world;
    if (!moving) hiddenAway_.clear();  // la vista lo monta todo otra vez
    std::set<uint32_t> before;
    for (uint32_t id : actors_)
        if (RefState* s = ref(id); s && s->current && !here(*s)) away_.insert(id), awayFor_[id] = 0;
    for (uint32_t id : hereRefs_)  // cuándo se ha dejado cada celda, para restablecerlas
        if (RefState* s = ref(id); s && !s->placed && !here(*s)) x_.cellLeft[s->homeCell] = daysPassed();
    if (moving) before.insert(hereRefs_.begin(), hereRefs_.end());
    // Se ha ido por una puerta (o lo han llevado) estando en una zona sin viaje rápido: también es salir de ella. Sin esto se
    // quedaba apagado para siempre
    if (!restoring_ && !x_.canTravel) {
        const Record* zone = esm_.byEditorId("DefaultDisableFastTravelSCRIPT");
        const std::vector<uint32_t> left = scripted_;
        for (uint32_t id : left)
            if (RefState* s = ref(id); s && zone && s->script == zone->formId && s->inside && !here(*s)) {
                s->inside = false;
                log("  el jugador sale de " + name(id));
                rt_.runObjectScript(id, zone->formId, kBlockOnTriggerLeave, QuestRuntime::kPlayerRef);
            }
    }
    if (x_.guestCell != cell) x_.guestCell = 0;  // ha salido: ya no es un encerrado
    arriving_ = !restoring_ && !visiting_;
    if (!visiting_) settleArrivals(world ? world : cell);
    hereRefs_.clear();
    scripted_.clear();
    actors_.clear();
    doors_.clear();
    if (!moving) walkers_.clear();
    std::set<uint32_t> seen;
    auto add = [&](RefState* s) {
        if (!s || s->ref == QuestRuntime::kPlayerRef || !here(*s) || !seen.insert(s->ref).second) return;
        hereRefs_.push_back(s->ref);
        if (s->script) scripted_.push_back(s->ref);
        if (s->actor) actors_.push_back(s->ref);
        if (s->baseType == fourcc("DOOR") && !s->teleport) doors_.push_back(s->ref);
    };
    if (world) {
        auto ws = worldspace(world);
        const RefState& p = player();
        for (int dy = -kAreaRadius; dy <= kAreaRadius; ++dy)
            for (int dx = -kAreaRadius; dx <= kAreaRadius; ++dx)
                if (const Worldspace::CellInfo* ci = ws ? ws->cell(cellCoord(p.pos[0]) + dx, cellCoord(p.pos[1]) + dy) : nullptr)
                    for (const Record* r : ci->refs) add(ref(r->formId));
    } else if (const Record* c = esm_.byFormId(cell)) {
        for (const Record* r : esm_.cellChildren(*c))
            if (isPlacedType(r->type)) add(ref(r->formId));
    }
    // Los que a esta hora estarían en otra parte (o en otro punto) se van a su sitio antes de que se les vea
    if (!restoring_ && !inCharGen_ && !visiting_) {
        std::vector<uint32_t> fresh;
        for (uint32_t id : hereRefs_)
            if (!before.count(id)) fresh.push_back(id);
        maybeReset(fresh);
        for (uint32_t id : fresh)
            if (RefState* s = ref(id); s && s->actor && settle(id)) { s = ref(id); }
        auto gone = [&](uint32_t id) { const RefState* s = ref(id); return !s || !here(*s); };
        for (std::vector<uint32_t>* v : {&hereRefs_, &scripted_, &actors_})
            v->erase(std::remove_if(v->begin(), v->end(), gone), v->end());
    }
    arriving_ = false;
    if (oldLocks_ || (!restoring_ && !moving && !visiting_)) updateKeepers(true);
    if (oldLocks_) freeTrappedPlayer();
    oldLocks_ = false;
    // Las que han llegado con MoveTo desde otra celda (o las de PlaceAtMe)
    std::vector<uint32_t> arrived;
    for (auto& [id, s] : refs_)
        if (here(s) && !seen.count(id)) arrived.push_back(id);
    std::sort(arrived.begin(), arrived.end());
    for (uint32_t id : arrived) add(ref(id));
    // Disparadores: caja con guion que tiene OnTrigger, OnTriggerEnter u OnTriggerLeave
    int nTriggers = 0;
    for (uint32_t id : scripted_) {
        RefState* s = ref(id);
        if (!s) continue;
        const bool asks = rt_.scriptHasBlock(s->script, kBlockOnTrigger) || rt_.scriptHasBlock(s->script, kBlockOnTriggerEnter) ||
                          rt_.scriptHasBlock(s->script, kBlockOnTriggerLeave);
        if (asks && s->box[0] <= 0) fillModelBox(*s);
        s->trigger = s->box[0] > 0 && s->box[1] > 0 && s->box[2] > 0 && asks;
        if (!restoring_ && !before.count(id)) s->inside = false;
        nTriggers += s->trigger;
    }
    log((moving ? "zona " : "celda ") + name(cell) + ": " + std::to_string(scripted_.size()) + " referencias con guion, " +
        std::to_string(nTriggers) + " disparadores, " + std::to_string(actors_.size()) + " personajes");
    std::vector<uint32_t> fresh;
    for (uint32_t id : hereRefs_)
        if (!before.count(id)) fresh.push_back(id);
    // Las de la celda que se han ido a otra parte: la vista las ha montado donde dice el ESM
    if (!world)
        if (const Record* c = esm_.byFormId(cell))
            for (const Record* r : esm_.cellChildren(*c))
                if (auto it = refs_.find(r->formId); it != refs_.end() && !here(it->second)) fresh.push_back(r->formId);
    syncView(fresh);
    if (seatPlayer_) {  // la partida se guardó con el jugador sentado
        seatPlayer_ = false;
        RefState& p = player();
        showSeated(p);
        std::memcpy(playerSeat_, p.pos, sizeof(playerSeat_));
        atSeat_ = false;
        view_.movePlayer(p.cell, cellName(p.cell), p.pos, p.rot[2]);
        SeatSpot seat;
        const int type = seatSpot(p.sittingOn, p.sitPlace, seat) ? seat.type : 0;
        view_.sit(QuestRuntime::kPlayerRef, SitPhase::kSeated, seatClips(QuestRuntime::kPlayerRef, baseOf(p.sittingOn), type));
    }
    if (restoring_ && !playerAnim_.idle.empty()) {  // guardada con el jugador en la mesa de la sonda, en el rayo...
        if (view_.playAnim(QuestRuntime::kPlayerRef, playerAnim_.idle) > 0) view_.animSince(QuestRuntime::kPlayerRef, playerAnim_.at);
    }
    bool restored = restoring_;
    restoring_ = false;
    (void)restored;
    for (uint32_t id : fresh) {
        RefState* s = ref(id);
        if (s && s->script && s->enabled && here(*s)) rt_.runObjectScript(id, s->script, kBlockOnLoad);
    }
}

void GameWorld::showGroup(uint32_t id) {
    auto g = animGroups_.find(id);
    if (g == animGroups_.end()) return;
    const auto [group, from] = g->second;
    const float d = view_.animGroup(id, group, float(time_ - from));
    animUntil_[id] = from + (d < 0 ? 3.0 : double(d));  // hay guiones que esperan a que acabe
    animPlays_[id] = group;
}

// El original arranca solo el reposo en bucle de los objetos al cargarlos, y hay guiones que cuentan con ello: los botones
// del rayo de la muerte de Zeta no hacen nada si no está sonando su SpecialIdle, y nadie se lo pone.
bool GameWorld::animPlaying(uint32_t id, int group) {
    const RefState* s = ref(id);
    if (!s || !here(*s)) return false;
    if (auto u = animUntil_.find(id); u != animUntil_.end())
        return u->second > time_ && (group < 0 || animPlays_[id] == group);
    if (s->actor || s->open) return false;
    auto [it, first] = restGroups_.try_emplace(s->base, -1);
    if (first) it->second = view_.restGroup(s->base);
    return it->second >= 0 && (group < 0 || it->second == group);
}

// La vista monta la celda con lo que dice el ESM: aquí se le cuenta lo que ha cambiado en la partida
void GameWorld::syncView(const std::vector<uint32_t>& refs) {
    for (uint32_t id : refs) {
        RefState* p = ref(id);
        if (!p || id == QuestRuntime::kPlayerRef) continue;
        RefState& s = *p;
        bool in = here(s);
        // ¿La vista la ha montado aquí? En un interior, si es de esta celda; en el exterior, donde la pone el ESM
        bool native = !s.placed && (player().world ? worldOfCell(s.homeCell) == player().world : s.homeCell == player().cell);
        if (native) {
            const Record* r = esm_.byFormId(id);
            // Lo que sigue en su celda se enseña aunque esa celda quede fuera de la zona: la vista carga alrededor del centro
            // de la zona de juego y aquí cuenta la cabeza, así que una celda puede llegar un poco antes de pisar la de al lado.
            // Escondida entonces, ya no volvía a salir: faltaban las murallas, las casas y las piedras de media Megaton
            const bool home = s.world && s.world == player().world && cellCoord(s.pos[0]) == cellCoord(s.homePos[0]) &&
                              cellCoord(s.pos[1]) == cellCoord(s.homePos[1]);
            const bool on = (in || home) && s.enabled, was = hiddenAway_.erase(id) != 0;
            if (r && (on != initiallyEnabled(esm_, *r) || (on && was))) view_.enableRef(id, on);
            if (!on && s.enabled) hiddenAway_.insert(id);
        }
        if (!in) continue;
        if (s.actor && s.sittingOn) showSeated(s);
        if (!native) {
            if (s.enabled) view_.placed(id, s.base, s.pos, s.rot);
        } else if (std::memcmp(s.pos, s.homePos, sizeof(s.pos)) || std::memcmp(s.rot, s.homeRot, sizeof(s.rot))) {
            view_.moveRef(id, s.pos, s.rot);
        }
        if (s.open) view_.setOpenState(id, true, true);
        if (auto h = x_.objectHealth.find(id); h != x_.objectHealth.end() && !s.actor) {  // roto, o a medias
            const Destruction& d = destruction(s.base);
            const int at = d.stageAt(h->second);
            if (const int look = d.lookAt(h->second)) view_.setLook(id, look, 1e6f);
            if (at >= 0) hooks_.combat->objectStage(id, s.pos, d.stages[size_t(at)].number, 0, 0), burning_.emplace(id, 0u);
        }
        showGroup(id);
        if (s.actor && s.sittingOn)  // ya estaba sentado: no se le ve sentarse
            if (const int type = furnitureMarker(id); type && type <= 20)
                view_.sit(id, s.sitStep == kStanding ? SitPhase::kExit : SitPhase::kSeated, seatClips(id, baseOf(s.sittingOn), type));
        if (s.actor && hooks_.combat->isDead(id)) view_.actorDied(id);
    }
}

// Se va a otra parte: la vista lo esconde, y se apunta para enseñarlo otra vez si vuelve
void GameWorld::hideAway(uint32_t id) {
    view_.enableRef(id, false);
    hiddenAway_.insert(id);
}

void GameWorld::exteriorCellShown(int x, int y) {
    auto ws = worldspace(player().world);
    const Worldspace::CellInfo* ci = ws ? ws->cell(x, y) : nullptr;
    if (!ci) return;
    std::vector<uint32_t> ids;
    for (const Record* r : ci->refs) ids.push_back(r->formId), hiddenAway_.erase(r->formId);  // recién montada: como en el ESM
    for (uint32_t id : hereRefs_)  // y las que no son de aquí pero han venido
        if (RefState* s = ref(id); s && s->placed && cellCoord(s->pos[0]) == x && cellCoord(s->pos[1]) == y) ids.push_back(id);
    syncView(ids);
}

void GameWorld::setPlayerCamera(const float* base, float yaw) {
    playerAnim_.based = base != nullptr;
    if (base) std::memcpy(playerAnim_.base, base, sizeof(playerAnim_.base)), playerAnim_.yaw = yaw;
}

void GameWorld::setPlayerPos(const float pos[3], float yaw) {
    RefState& p = player();
    // Sentado: en las gafas se levanta con standUp (el stick). Aquí solo si se ha ido lejos de verdad (un guion lo
    // mueve, o el piloto anda): con 40 bastaba con echarse hacia delante en el sofá para levantarse sin querer
    if (p.sittingOn && !seatPlayer_) {
        float dx = pos[0] - playerSeat_[0], dy = pos[1] - playerSeat_[1];
        if (dx * dx + dy * dy <= 150.0f * 150.0f) {
            atSeat_ = true;
        } else if (!atSeat_) {
            // Recién sentado, la vista aún no lo ha llevado: a quien juega lejos del centro de su zona de juego (el sofá
            // a más de 2 m) se le levantaba en el mismo fotograma en que se sentaba
            return;
        } else {
            releaseSeat(p);
            log("  el jugador se levanta");
        }
    }
    std::memcpy(p.pos, pos, sizeof(p.pos));
    p.rot[2] = yaw;
    fixPlayerCell();
}

// ---- los diálogos en el registro de la sesión: sin textos, solo quién, qué INFO y por qué

static std::string hex8(uint32_t id) {
    char b[12];
    std::snprintf(b, sizeof b, "%08X", id);
    return b;
}

void GameWorld::logLine(const Talk& t, size_t of) {
    noteConversation();
    const RefState* s = ref(t.speaker);
    char b[48];
    std::snprintf(b, sizeof b, " dice %08X %d/%d ", t.info, int(t.response) + 1, int(of));
    std::string far = "lejos";
    if (s && here(*s)) {
        const RefState& p = player();
        far = "a " + std::to_string(int(std::hypot(std::hypot(s->pos[0] - p.pos[0], s->pos[1] - p.pos[1]), s->pos[2] - p.pos[2])));
    }
    log("diálogo: " + name(t.speaker) + b + "[" + name(t.topic) + "] a " + (t.target ? name(t.target) : "nadie") + "; por " +
        (lineCause_.empty() ? "guion" : lineCause_) + "; " + far);
}

// La conversación con el jugador empieza cuando se dice o se ofrece algo: las que no llegan a tanto no se apuntan
void GameWorld::noteConversation() {
    if (!conversation_ || conversation_ == loggedTalk_) return;
    loggedTalk_ = conversation_;
    log("diálogo: empieza la conversación con " + name(conversation_) + "; por " + (lineCause_.empty() ? "guion" : lineCause_));
}

void GameWorld::endConversation(const char* why) {
    if (conversation_ && conversation_ == loggedTalk_) log("diálogo: " + std::string(why) + "; con " + name(conversation_));
    through_.erase(conversation_);
    conversation_ = loggedTalk_ = 0;
    talkSeat_ = -1;
}

void GameWorld::cutTalks(uint32_t speaker, const char* why) {
    for (const Talk& t : talks_)
        if (t.speaker == speaker) log("diálogo: corte, " + std::string(why) + "; " + name(speaker) + " no acaba " + hex8(t.info));
    talks_.erase(std::remove_if(talks_.begin(), talks_.end(), [&](const Talk& k) { return k.speaker == speaker; }), talks_.end());
}

bool GameWorld::skipDialogueLine() {
    // Un saludo ambiental o un SayTo de una escena no debe robar la A de activar.
    if (!conversation_ || !cellReady_ || replayTalks_ || menuOpen()) return false;
    for (Talk& t : talks_) {
        if (t.speaker != conversation_ || t.target != QuestRuntime::kPlayerRef ||
            t.speaker == voiceRef_ || t.voiceSuffix.empty()) continue;
        SpeechLine l;
        l.speaker = t.speaker;
        l.voiceSuffix = t.voiceSuffix;
        view_.hush(l);
        tellHush(t.speaker);
        speaking_.erase(t.speaker);
        log("diálogo: A pasa la línea " + std::to_string(t.response + 1) + " de " + hex8(t.info));
        t.left = 0;  // runTalks pasa a la siguiente respuesta o ejecuta el guion final una sola vez
        t.voiceSuffix.clear();
        return true;
    }
    return false;
}

void GameWorld::runTalks(float dt, uint32_t only) {
    // Frases: cuando acaba una, la siguiente respuesta de la misma INFO o se termina la INFO
    std::vector<Talk> finished;
    for (size_t i = 0; i < talks_.size();) {
        Talk& t = talks_[i];
        if (only && t.speaker != only) { ++i; continue; }
        t.left -= dt;
        if (t.left > 0) { ++i; continue; }
        const DialogInfo* in = db_.infos.count(t.info) ? &db_.infos.at(t.info) : nullptr;
        if (in && t.response + 1 < in->responses.size()) {
            ++t.response;
            const Because why(*this, "continuación");
            startLine(t);
            ++i;
            continue;
        }
        finished.push_back(t);
        talks_.erase(talks_.begin() + long(i));
    }
    for (const Talk& t : finished) finishTalk(t);
}

void GameWorld::tick(float dt) {
    time_ += dt;
    runRadio(dt);
    runWhale(dt);
    if (!heldHooks_.empty() && !menuOpen() && !hookMenu_) {
        const HeldHook m = heldHooks_.front();
        heldHooks_.erase(heldHooks_.begin());
        openHookMenu(m.menu, m.arg, m.title, m.text);
    }
    tellParty(dt);
    if (visiting_) return tickVisit(dt);
    if (!heldMenus_.empty() && !menuOpen() && !hookMenu_ && !conversation_) {
        MessageBox m = heldMenus_.front();
        heldMenus_.erase(heldMenus_.begin());
        openMenu(m);
    }
    if (menuOpen() || hookMenu_) {
        rt_.runMenuMode();
        if (conversation_ && !hookMenu_ && cellReady_) runManner(conversation_, false);  // escucha mientras el jugador elige tema
        if (pipBoyOpen_ && voiceRef_) runTalks(dt, voiceRef_);  // la holocinta sigue con el Pip-Boy abierto
        return;
    }
    if (skip_ != kSkipNo) return cellReady_ ? runSkip() : void();
    if (!playerAnim_.idle.empty() && cellReady_ && !restoring_ && (playerAnim_.at += dt) >= playerAnim_.length) playerAnim_ = {};
    runActivations(dt);
    if (player().cell != enteredCell_ && cellReady_) {
        // De una celda a otra por una puerta o un guion; en el exterior, andar de una a otra no cuenta
        bool arrived = enteredCell_ != 0 && !restoring_ && !(player().world && player().world == areaWorld_);
        enterCell(player().cell);
        if (arrived) autosavePending_ = true;
    }
    if (replayTalks_ && cellReady_) {
        replayTalks_ = false;
        const Because why(*this, "carga de partida");
        for (Talk& t : talks_)
            if (db_.infos.count(t.info)) startLine(t);
    }
    {
        double scale = scaleGlob_ ? rt_.getGlobal(scaleGlob_) : 30.0;
        advanceHours(double(dt) * scale / 3600.0);
    }
    if (autosavePending_ && canSave()) {
        autosavePending_ = false;
        view_.autosave();
    }
    runTalks(dt, 0);
    runWaitingLines(dt);
    runPaused(dt);
    rt_.tick(dt);
    if (!cellReady_) return;
    // En las celdas de Zeta, la muerte del hablante cancela su frase y su guion de fin.
    // Reanudar solo esa espera. El guion de la misión sigue controlando las puertas y bajas.
    if ((player().cell & 0x00FFFFFFu) == 0x96F) {
        const uint32_t zeta = player().cell & 0xFF000000u;
        const uint32_t quest = zeta | 0x802;
        const auto q = db_.quests.find(quest);
        if (q != db_.quests.end() && q->second.edid == "DLC05MZ1" && rt_.running(quest) && rt_.getStage(quest) < 30) {
            constexpr uint16_t kFight = 10;
            const int fight = int(rt_.getRemoteVar(quest, kFight));
            if (fight == 2 && isDead(zeta | 0x40A3)) rt_.setRemoteVar(quest, kFight, 3);
            if (fight == 5 && isDead(zeta | 0x988)) rt_.setRemoteVar(quest, kFight, 6);
            // Si Somah murió durante la última frase, repetir la comprobación de los dos guardias.
            if (fight == -1 && isDead(zeta | 0x988) && isDead(zeta | 0x40A3) && isDead(zeta | 0x40A4))
                rt_.setRemoteVar(quest, kFight, 6);
        }
    }
    runAway(dt);
    runCarried();
    // Conversación parada (se ha cerrado la tienda que abrió una frase...): otra vez el menú de temas
    if (conversation_ && !menuOpen()) {
        bool talking = false;
        for (const Talk& t : talks_) talking = talking || t.speaker == conversation_ || t.target == conversation_;
        quiet_ = talking ? 0 : quiet_ + dt;
        if (quiet_ > 0.3f) {
            quiet_ = 0;
            const uint32_t who = conversation_;
            RefState* w = ref(who);
            if (hooks_.combat->isDead(who) || !enabled(who) || !w || (!here(*w) && !speaksThrough(who)) || !openTopicMenu(who))
                endConversation("corte, no puede seguir");
        }
    } else quiet_ = 0;
    runTriggers();
    if (menuOpen()) return;
    runPlayer(dt);
    if (hookMenu_) return;
    runSeats(dt);
    runPackages(dt);
    runManners();
    runWanderer(dt);
    burnObjects(dt);
    hooks_.combat->tick(dt);
    // GameMode de los objetos de la celda del jugador, cada fotograma
    std::vector<uint32_t> list = scripted_;
    for (uint32_t id : list) {
        RefState* s = ref(id);
        if (!s || !here(*s) || menuOpen()) continue;
        // Los apagados también corren el suyo: así se encienden solos los soldados de Tranquility Lane. Los que ya no
        // existen (borrados, o cogidos por el jugador), no.
        if (!s->enabled && (x_.deleted.count(id) || isItem(id))) continue;
        rt_.runObjectScript(id, s->script, kBlockGameMode, 0, 0, dt);
    }
}

// De visita: el sitio donde se está, y nada más
void GameWorld::tickVisit(float dt) {
    // El mundo es del otro y no se para: con un menú delante solo deja de correr el reloj de aquí
    const bool menu = menuOpen() || hookMenu_;
    if (!menu && player().cell != enteredCell_ && cellReady_) enterCell(player().cell);
    if (!menu) advanceHours(double(dt) * (scaleGlob_ ? rt_.getGlobal(scaleGlob_) : 30.0) / 3600.0);
    if (cellReady_) hooks_.combat->tick(dt);
    for (auto it = friendLines_.begin(); it != friendLines_.end();) {
        const uint32_t who = it->first;
        const bool done = time_ >= it->second.until;
        ++it;
        if (done) friendHushes(who, false);
    }
    if (!menu && cellReady_ && making_ >= 0) runMaking();
    tickShared();
    tickAsked();
}

void GameWorld::runMaking() {
    switch (making_++) {
        case 0: return openHookMenu(GameMenu::kName, 0, "NAME", "");
        case 1: return openHookMenu(GameMenu::kRace, 0, "FACE EDITOR", "");
        case 2:
            hooks_.actors->setSPECIALPoints(40);
            return openHookMenu(GameMenu::kSpecialBook, 40, "S.P.E.C.I.A.L.", "");
        case 3:
            hooks_.actors->setTagSkills(3);
            return openHookMenu(GameMenu::kTagSkills, 3, "SKILLS", "");
        default:
            hooks_.actors->resetHealth(QuestRuntime::kPlayerRef);  // la salud depende de lo elegido
            making_ = -1;
            log("  personaje hecho: " + playerName_);
    }
}

void GameWorld::friendKill(uint32_t id) {
    if (visiting_ && ref(id)) rewardKill(id, QuestRuntime::kPlayerRef);
}

void GameWorld::friendStands(uint32_t id) {
    RefState* s = visiting_ ? ref(id) : nullptr;
    if (s && s->actor && s->sittingOn) releaseSeat(*s);
}

void GameWorld::friendLeaves(uint32_t id) {
    if (RefState* s = visiting_ ? ref(id) : nullptr; s && s->actor) setEnabled(id, false);
}

// Alguien que el anfitrión tiene aquí y esta copia no: apareció después, un guion lo ha activado, o ha venido de otro sitio
bool GameWorld::friendAppears(uint32_t id, uint32_t base, const float pos[3], float yaw) {
    if (!visiting_ || id == QuestRuntime::kPlayerRef) return true;
    uint32_t cell = player().world ? cellAt(player().world, pos[0], pos[1]) : 0;
    if (!cell) cell = player().cell;
    RefState* s = ref(id);
    if (!s) {
        const Record* b = base ? esm_.byFormId(base) : nullptr;
        if (!b) return base != 0;  // sin saber qué es, hay que preguntar
        if (b->type != fourcc("NPC_") && b->type != fourcc("CREA")) return true;
        notRefs_.erase(id);
        RefState n;
        n.ref = id, n.base = base, n.placed = true;
        setCell(n, cell);
        std::memcpy(n.pos, pos, sizeof(n.pos));
        n.rot[2] = yaw;
        fillBase(n);
        s = &refs_.emplace(id, std::move(n)).first->second;
        addHere(id);
        log("  visita: aparece " + name(base));
        view_.placed(id, s->base, s->pos, s->rot);
        return true;
    }
    if (!s->actor) return true;
    const bool was = here(*s);
    if (was && s->enabled) return true;  // la vista aún no lo ha montado
    releaseSeat(*s);
    std::memcpy(s->pos, pos, sizeof(s->pos));
    s->rot[2] = yaw;
    if (!was) setCell(*s, cell), addHere(id);
    s->enableParent = 0, s->selfEnabled = true;  // aquí manda lo que ve el anfitrión
    refreshEnabled(id);
    if (was) view_.moveRef(id, s->pos, s->rot);
    else syncView({id});
    log("  visita: viene " + name(id));
    return true;
}

void GameWorld::visitMove(uint32_t space, const float pos[3], float yaw) {
    const Record* r = esm_.byFormId(space);
    if (!visiting_ || !r || (r->type != fourcc("WRLD") && r->type != fourcc("CELL"))) return;
    friendSilence();  // los de donde estaba
    visitScreenOff();
    RefState& p = player();
    std::memcpy(p.pos, pos, sizeof(p.pos));
    p.rot[2] = yaw;
    if (r->type == fourcc("CELL")) setCell(p, space);
    else p.world = space, p.cell = 0, fixPlayerCell();
    if (!p.cell) return log("  visita: ahí no hay nada");
    log("  visita: detrás del amigo, a " + cellName(p.cell));
    view_.movePlayer(p.cell, cellName(p.cell), p.pos, yaw);
}

// ---------------------------------------------------------------- diálogo

const std::vector<uint32_t>& GameWorld::orderedInfos(uint32_t topic) {
    auto it = ordered_.find(topic);
    if (it != ordered_.end()) return it->second;
    std::vector<uint32_t>& out = ordered_[topic];
    auto ti = db_.topics.find(topic);
    if (ti == db_.topics.end()) return out;
    // Como el original: cada misión tiene su lista de frases en el tema, y dentro de ella cada INFO dice cuál va antes
    // (PNAM; 0 la primera, sin él la última). Las misiones van por prioridad y, a igual prioridad, en el orden en que
    // las nombra el tema (QSTI), no en el de sus frases.
    const std::vector<uint32_t>& infos = ti->second.infos;
    const std::set<uint32_t> inTopic(infos.begin(), infos.end());
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> lists;
    for (uint32_t q : ti->second.quests) lists.push_back({q, {}});
    for (uint32_t id : infos) {
        auto ii = db_.infos.find(id);
        if (ii == db_.infos.end()) continue;
        const DialogInfo& in = ii->second;
        auto l = std::find_if(lists.begin(), lists.end(), [&](const auto& e) { return e.first == in.quest; });
        if (l == lists.end()) l = lists.insert(lists.end(), {in.quest, {}});
        std::vector<uint32_t>& list = l->second;
        if (std::find(list.begin(), list.end(), id) != list.end()) continue;
        auto prev = in.prevInfo ? std::find(list.begin(), list.end(), in.prevInfo) : list.end();
        // Una del juego base que un DLC cambia para ponerla detrás de otra que aún no está: se queda donde estaba
        const bool stays = in.prevInfo && inTopic.count(in.prevInfo) && !(id >> 24);
        if (!in.hasPrev || (prev == list.end() && stays)) list.push_back(id);
        else if (prev == list.end()) list.insert(list.begin(), id);
        else list.insert(prev + 1, id);
    }
    auto prio = [&](uint32_t quest) {
        auto qi = db_.quests.find(quest);
        return qi == db_.quests.end() ? 0 : int(qi->second.priority);
    };
    std::stable_sort(lists.begin(), lists.end(), [&](const auto& a, const auto& b) { return prio(a.first) > prio(b.first); });
    for (const auto& [quest, list] : lists) out.insert(out.end(), list.begin(), list.end());
    return out;
}

bool GameWorld::infoUsable(const DialogInfo& in, uint32_t speaker, uint32_t target) {
    if ((speaker == kWandererRef || isWandererLine(in.formId)) && !wandererSays(in.formId, speaker)) return false;
    if ((in.flags & 0x04) && said_.count(in.formId)) return false;
    if (x_.failedSpeech.count(in.formId)) return false;
    if (in.flags & kInfoOnceADay) {  // una vez al día cada personaje
        auto it = x_.saidToday.find({speaker, in.formId});
        if (it != x_.saidToday.end() && daysPassed() - it->second < 1.0) return false;
    }
    if (in.quest && !rt_.running(in.quest)) return false;
    // Condiciones de diálogo de la misión (facción, tipo de voz...): valen para todas sus frases
    if (auto qi = db_.quests.find(in.quest); qi != db_.quests.end() && !qi->second.conditions.empty() &&
                                             !evalConditions(qi->second.conditions, speaker, target, rt_))
        return false;
    return evalConditions(in.conditions, speaker, target, rt_);
}

void GameWorld::markSaid(const DialogInfo& in, uint32_t speaker) {
    said_.insert(in.formId);
    if (!(in.flags & kInfoOnceADay)) return;
    const double now = daysPassed();
    for (auto it = x_.saidToday.begin(); it != x_.saidToday.end();)
        it = now - it->second >= 1.0 ? x_.saidToday.erase(it) : std::next(it);
    x_.saidToday[{speaker, in.formId}] = now;
}

uint32_t GameWorld::conditionRef(uint32_t runOn, uint32_t subject) {
    if (runOn == 3) return subject ? hooks_.combat->combatTarget(subject) : 0;
    const RefState* s = runOn == 4 ? ref(subject) : nullptr;
    return s ? s->linkedRef : 0;
}

void GameWorld::questReset(uint32_t quest) {
    for (auto* set : {&objectivesShown_, &objectivesDone_})
        set->erase(set->lower_bound({quest, 0}), set->upper_bound({quest, 0xFFFFFFFFu}));
    for (auto it = said_.begin(); it != said_.end();) {
        auto in = db_.infos.find(*it);
        it = in != db_.infos.end() && in->second.quest == quest ? said_.erase(it) : std::next(it);
    }
}

const QuestObjective* GameWorld::objective(uint32_t quest, uint32_t index) const {
    auto q = db_.quests.find(quest);
    if (q == db_.quests.end()) return nullptr;
    for (const QuestObjective& o : q->second.objectives)
        if (uint32_t(o.index) == index) return &o;
    return nullptr;
}

// La INFO que este personaje dice ahora en el tema. La primera que puede, salvo que sea aleatoria (0x02): entonces
// entra en el sorteo con las aleatorias que la siguen, hasta la que cierra el grupo (0x20) o la primera normal.
// Sin sorteo, una frase aleatoria era siempre la misma.
uint32_t GameWorld::infoFor(uint32_t topic, uint32_t speaker, uint32_t target, uint32_t from,
                            const std::vector<Talk::Line>* before) {
    constexpr uint32_t kAnyTopic = 0xD3;
    std::vector<uint32_t> group;
    auto skip = [&](const DialogInfo& in) {
        // Entre personajes, la que solo contesta a ciertos temas (TCLF) no se dice si no se viene de uno de ellos
        if (target != QuestRuntime::kPlayerRef && !in.linkFrom.empty() &&
            (!from || std::none_of(in.linkFrom.begin(), in.linkFrom.end(), [&](uint32_t f) { return f == from || f == kAnyTopic; })))
            return true;
        if (!before) return false;
        // En la misma charla no se repite ni la frase ni, salvo que la misión lo permita, el tema
        auto q = db_.quests.find(in.quest);
        const bool again = q != db_.quests.end() && (q->second.flags & 0x04);
        return std::any_of(before->begin(), before->end(), [&](const Talk::Line& l) {
            auto said = db_.infos.find(l.info);
            return l.info == in.formId ||
                   (!again && l.topic == topic && said != db_.infos.end() && said->second.quest == in.quest);
        });
    };
    for (uint32_t id : orderedInfos(topic)) {
        auto ii = db_.infos.find(id);
        if (ii == db_.infos.end() || !infoUsable(ii->second, speaker, target) || skip(ii->second)) continue;
        if (!(ii->second.flags & kInfoRandom)) {
            if (group.empty()) return id;
            break;
        }
        group.push_back(id);
        if (ii->second.flags & kInfoRandomEnd) break;
    }
    if (group.empty()) return 0;
    return group.size() == 1 ? group[0] : group[std::uniform_int_distribution<size_t>(0, group.size() - 1)(dice_)];
}

// Hablar con un activador que habla (el interfono) es hablar con quien está detrás (SetTalkingActivatorActor)
uint32_t GameWorld::behindActivator(uint32_t id) {
    const RefState* r = ref(id);
    if (!r || r->actor || !r->talkingActor) return id;
    through_.insert(r->talkingActor);
    return r->talkingActor;
}

bool GameWorld::say(uint32_t speaker, uint32_t target, uint32_t topic, uint32_t info) {
    if (const uint32_t who = behindActivator(target); who != target) {
        const bool said = say(speaker, who, topic, info);
        through_.erase(who);
        return said;
    }
    for (const Talk& t : talks_)
        if (t.speaker == speaker) {  // ya está hablando
            log("  " + name(speaker) + " aún está diciendo " + name(t.info));
            return false;
        }
    RefState* s = ref(speaker);
    if (!s || !s->enabled) return false;
    if (!here(*s) && !speaksThrough(speaker)) return false;  // fuera de la celda del jugador: nada
    if (const uint32_t id = info ? info : infoFor(topic, speaker, target)) {
        Talk t;
        t.speaker = speaker;
        t.target = target;
        t.topic = topic;
        t.info = id;
        return playLine(t);
    }
    log("  " + name(speaker) + " no tiene nada que decir en " + name(topic));
    return false;
}

bool GameWorld::playLine(const Talk& t) {
    const DialogInfo& in = db_.infos.at(t.info);
    talks_.push_back(t);
    if (!t.scene || !(in.flags & kInfoRunNow))
        rt_.runResultScript(in.beginScript, t.speaker, "INFO " + name(t.info) + " (al empezar)");
    // El guion del principio puede cambiarlo todo; se busca otra vez la charla
    for (Talk& tt : talks_)
        if (tt.speaker == t.speaker && tt.info == t.info) {
            startLine(tt);
            break;
        }
    return true;
}

// Los dos guiones de una INFO, y sus temas, sin decirla
void GameWorld::runInfoResults(const DialogInfo& in, uint32_t who) {
    rt_.runResultScript(in.beginScript, who, "INFO " + name(in.formId) + " (al empezar)");
    rt_.runResultScript(in.endScript, who, "INFO " + name(in.formId) + " (al acabar)");
    markSaid(in, who);
    for (uint32_t a : in.addTopics) knownTopics_.insert(a);
}

// Una charla entre dos personajes. Como en el original, se decide entera al empezar: cada INFO se elige con las
// condiciones de ese momento, y las "inmediatas" (0x08) corren ya sus guiones, con quien la empieza. Así, si el jugador
// se va a mitad, la misión no se queda esperando una frase que nadie dirá.
bool GameWorld::converse(uint32_t speaker, uint32_t target, uint32_t topic) {
    if (const uint32_t who = behindActivator(target); who != target) {
        if (converse(speaker, who, topic)) return true;
        through_.erase(who);
        return false;
    }
    RefState* s = ref(speaker);
    if (!s || !s->enabled || !target || (!here(*s) && !speaksThrough(speaker))) return false;
    for (const Talk& t : talks_)
        if (t.speaker == speaker) return false;
    std::vector<Talk::Line> lines;
    uint32_t first = speaker, second = target, current = topic ? topic : helloTopic(), previous = 0;
    // Sin nada que decir: se despiden, salvo que el paquete pida un tema que no es de charla
    auto closes = [&] {
        auto t = db_.topics.find(topic);
        return !topic || (t != db_.topics.end() && t->second.type == kTopicConversation);
    };
    while (current && lines.size() < 100) {
        uint32_t id = infoFor(current, first, second, previous, &lines);
        if (!id) {
            if (!closes()) break;
            current = goodbyeTopic();
            id = infoFor(current, first, second, previous, &lines);
            if (!id) break;
        }
        const DialogInfo& in = db_.infos.at(id);
        if (in.flags & kInfoRunNow) runInfoResults(in, speaker);
        lines.push_back({first, second, current, id});
        previous = current;
        current = 0;
        // Las opciones (TCLT), en un orden al azar. Contesta el otro (0), sigue el mismo (1) o cualquiera (2)
        std::vector<uint32_t> links = in.choices;
        std::shuffle(links.begin(), links.end(), dice_);
        for (uint32_t link : links) {
            current = link;
            if (in.nextSpeaker == 0 || (in.nextSpeaker == 2 && dice_() % 2 == 0)) std::swap(first, second);
            if (infoFor(link, first, second, previous, &lines)) break;
        }
    }
    if (lines.empty()) {
        log("  " + name(speaker) + " no tiene nada que decir en " + name(topic ? topic : helloTopic()));
        return false;
    }
    Talk t;
    t.speaker = speaker;
    t.target = lines.front().target;
    t.topic = lines.front().topic;
    t.info = lines.front().info;
    t.scene = true;
    t.rest.assign(lines.begin() + 1, lines.end());
    return playLine(t);
}

void GameWorld::scriptSay(uint32_t speaker, uint32_t target, uint32_t topic) {
    const Because why(*this, "guion");
    // Lejos del jugador nadie le oye, pero los guiones de la frase corren igual y al momento, como en el original: hay
    // misiones que siguen desde ahí
    if (const RefState* s = ref(speaker); s && s->actor && s->enabled && !here(*s) && !speaksThrough(speaker)) {
        if (hooks_.combat->isDead(speaker)) return;
        const uint32_t script = s->script;
        if (const uint32_t id = infoFor(topic, speaker, target)) {
            log("  " + name(speaker) + " dice lejos " + name(id) + ": solo sus guiones");
            runInfoResults(db_.infos.at(id), speaker);
            if (script) rt_.runObjectScript(speaker, script, kBlockSayToDone, 0, topic);
        }
        return;
    }
    // Un SayTo puede encadenar la escena en su guion de fin. Si se solapa con
    // otra frase del actor, esperar en vez de perder la llamada (p. ej. Somah y Sally).
    bool busy = conversation_ == speaker;
    for (const Talk& t : talks_) {
        if (t.speaker != speaker) continue;
        if (t.topic == topic && t.target == target) return;
        if (target) busy = true;
    }
    if (!busy) {
        say(speaker, target, topic);
        return;
    }
    for (const WaitingLine& w : waitingLines_)
        if (w.speaker == speaker && w.target == target && w.topic == topic) return;  // un guion que lo pide en cada fotograma
    log("  " + name(speaker) + " dirá " + name(topic) + " al acabar de hablar");
    WaitingLine w;
    w.speaker = speaker;
    w.target = target;
    w.topic = topic;
    waitingLines_.push_back(w);
}

void GameWorld::runWaitingLines(float dt) {
    for (size_t i = 0; i < waitingLines_.size();) {
        WaitingLine& w = waitingLines_[i];
        const RefState* s = ref(w.speaker);
        if ((w.left -= dt) <= 0 || !s || !s->enabled || hooks_.combat->isDead(w.speaker)) {
            waitingLines_.erase(waitingLines_.begin() + long(i));
            continue;
        }
        const bool busy = menuOpen() || conversation_ == w.speaker ||
                          std::any_of(talks_.begin(), talks_.end(), [&](const Talk& t) { return t.speaker == w.speaker; });
        if (busy) { ++i; continue; }
        const WaitingLine now = w;
        waitingLines_.erase(waitingLines_.begin() + long(i));
        const Because why(*this, "guion, tras esperar");
        say(now.speaker, now.target, now.topic);
    }
}

// Activador de la celda del jugador por el que habla este personaje (el interfono), o 0
uint32_t GameWorld::speaksThrough(uint32_t speaker) {
    for (uint32_t id : scripted_) {
        RefState* r = ref(id);
        if (r && r->talkingActor == speaker && here(*r)) return id;
    }
    for (uint32_t id : hereRefs_)
        if (RefState* r = ref(id); r && r->talkingActor == speaker && here(*r)) return id;
    return 0;
}

// El archivo de voz pertenece al plugin de la INFO. El nombre lleva el ID local
// sin el índice del orden de carga, incluso si se han instalado los cinco DLC.
void GameWorld::voicePath(SpeechLine& line, uint32_t voice, int number) const {
    const Record* info = esm_.byFormId(line.info);
    if (voice) {
        const auto plugins = esm_.plugins();
        const std::string type = lower(name(voice));
        const std::string base = "sound\\voice\\fallout3.esm\\" + type;
        line.voiceFolder = base;
        if (info && info->file && info->file < plugins.size()) {
            line.voiceFolder = "sound\\voice\\" + lower(plugins[info->file]) + "\\" + type;
            // Broken Steel modifica INFO de Fallout3 sin sustituir todas las voces.
            // Solo se permite volver al original si el FormID pertenece al juego base.
            if (!(line.info & 0xFF000000u)) line.baseVoiceFolder = base;
        }
    }
    char b[32];
    std::snprintf(b, sizeof b, "_%08x_%d.ogg", line.info & 0x00ffffffu, number);
    line.voiceSuffix = b;
}

void GameWorld::startLine(Talk& t) {
    const DialogInfo& in = db_.infos.at(t.info);
    logLine(t, in.responses.size());
    SpeechLine l;
    l.speaker = t.speaker;
    l.target = t.target;
    l.topic = t.topic;
    l.info = t.info;
    l.response = int(t.response);
    l.conversation = conversation_ && t.speaker == conversation_;
    RefState* s = ref(t.speaker);
    if (s) {
        l.speakerName = refName(t.speaker);
        std::memcpy(l.pos, s->pos, sizeof(l.pos));
        if (uint32_t via = speaksThrough(t.speaker); via && !here(*s))
            if (RefState* v = ref(via)) std::memcpy(l.pos, v->pos, sizeof(l.pos));  // la voz sale del interfono
    }
    int number = 1;
    if (t.response < in.responses.size()) {
        const Response& r = in.responses[t.response];
        l.text = gameTextToUtf8(reinterpret_cast<const uint8_t*>(r.text.data()), r.text.size());
        if (isWandererLine(t.info)) l.text = wandererText(l.text, wandererState()), l.silent = true;
        number = r.number ? r.number : int(t.response) + 1;
    }
    voicePath(l, s ? s->voiceType : 0, number);
    t.voiceSuffix = l.voiceSuffix;
    if (t.speaker == voiceRef_) noteSuffix_ = l.voiceSuffix;
    float d = view_.speak(l);
    tellLine(t, l, s ? s->voiceType : 0);
    {
        Speaking& sp = speaking_[t.speaker];
        sp.emotion = t.response < in.responses.size() ? int(in.responses[t.response].emotionType) : 0;
        sp.value = t.response < in.responses.size() ? in.responses[t.response].emotionValue : 0;
        sp.until = time_ + (d > 0 ? d : std::max(2.0f, float(l.text.size()) * 0.07f));
        sp.throughActivator = s && speaksThrough(t.speaker) && !here(*s);
    }
    if (t.response < in.responses.size()) {  // gestos de la frase
        const Response& rs = in.responses[t.response];
        for (const auto& [who, other, idle] : {std::tuple(t.speaker, t.target, rs.speakerIdle), std::tuple(t.target, t.speaker, rs.listenerIdle)}) {
            const RefState* a = ref(who);
            if (!a || !here(*a) || who == QuestRuntime::kPlayerRef) continue;
            if (idle && lineIdle(idle, who, other)) gesture(who, name(idle)), speechIdles_.insert(who);
            else if (speechIdles_.erase(who)) gesture(who, "");
        }
    }
    mannerNow_.insert(t.speaker), mannerNow_.insert(t.target);
    if (d < 0) d = std::max(2.0f, float(l.text.size()) * 0.07f);
    t.left = d + 0.4f;  // un respiro entre frases
}

void GameWorld::finishTalk(const Talk& t) {
    const DialogInfo& in = db_.infos.at(t.info);
    const bool ran = t.scene && (in.flags & kInfoRunNow);  // converse ya corrió sus guiones
    if (!ran) {
        markSaid(in, t.speaker);
        for (uint32_t a : in.addTopics) knownTopics_.insert(a);
    }
    // Un SayTo de ambientación no cuenta como conversación con el jugador.
    // Somah llama al jugador antes de su primer GREETING, que le devuelve el control.
    if (t.target == QuestRuntime::kPlayerRef && conversation_ == t.speaker)
        if (RefState* sp = ref(t.speaker)) sp->talkedToPC = true;
    if (!ran) rt_.runResultScript(in.endScript, t.speaker, "INFO " + name(t.info) + " (al acabar)");
    view_.speechDone(t.speaker);
    if (isWandererLine(t.info)) wandererSaid(t.info);
    for (uint32_t who : {t.speaker, t.target})
        if (speechIdles_.erase(who)) gesture(who, "");  // deja el gesto con el que hablaba
    if (t.speaker == voiceRef_) {  // se acabó la holocinta
        if (RefState* s = ref(voiceRef_)) s->enabled = false;
        voiceRef_ = 0;
        return;
    }
    if (RefState* s = ref(t.speaker); s && s->script)
        rt_.runObjectScript(t.speaker, s->script, kBlockSayToDone, 0, t.topic);
    // Paquete de diálogo: se acaba con la charla entera, la diga quien la diga
    auto endPackage = [&](uint32_t who) {
        RefState* s = ref(who);
        if (!s || !s->talkPackage || s->talkPackage != s->current || s->packageDone) return;
        for (const Talk& k : paused_)  // la charla de su paquete es otra, que ha dejado a medias
            if (k.speaker == who || k.target == who) return;
        if (const Package* p = package(s->current)) {
            s->talkPackage = 0;
            s->evalTimer = 0;
            packageArrived(who, *p);
        }
    };
    const bool amongActors = t.target && t.target != QuestRuntime::kPlayerRef;
    if (!amongActors) endPackage(t.speaker);
    bool inConversation = conversation_ == t.speaker && t.target == QuestRuntime::kPlayerRef;
    if (inConversation && ((in.flags & 0x01) || t.topic == goodbyeTopic())) {  // adiós (o la frase del tema GOODBYE)
        endConversation("fin, se despide");
        log("  fin de la conversación con " + name(t.speaker));
        return;
    }
    if (inConversation && in.choices.empty()) {
        // Sin respuestas: el menú de temas (si no hay, se acaba)
        if (!menuOpen()) openTopicMenu(t.speaker);
        return;
    }
    // Entre personajes: lo que converse decidió, si los dos siguen aquí. Una frase suelta de guion (SayTo) no encadena nada
    if (amongActors) {
        if (!t.rest.empty()) {
            const Because why(*this, "charla, respuesta");
            const Talk::Line& l = t.rest.front();
            const RefState *who = ref(l.speaker), *to = ref(l.target);
            const bool can = who && to && who->enabled && to->enabled && (here(*who) || speaksThrough(l.speaker)) &&
                             !hooks_.combat->isDead(l.speaker) && !hooks_.combat->isDead(l.target) &&
                             std::none_of(talks_.begin(), talks_.end(), [&](const Talk& k) { return k.speaker == l.speaker; });
            if (can && db_.infos.count(l.info)) {
                Talk next;
                next.speaker = l.speaker;
                next.target = l.target;
                next.topic = l.topic;
                next.info = l.info;
                next.scene = true;
                next.rest.assign(t.rest.begin() + 1, t.rest.end());
                playLine(next);
                return;
            }
        }
        log("diálogo: fin de la charla de " + name(t.speaker) + " con " + name(t.target));
        through_.erase(t.speaker);
        through_.erase(t.target);
        // Quien solo contestaba tarda en mirar qué le toca: en el original el que empezó la charla se mueve antes
        for (uint32_t id : {t.speaker, t.target})
            if (RefState* s = ref(id); s && id != QuestRuntime::kPlayerRef && s->talkPackage != s->current)
                s->evalTimer = std::max(s->evalTimer, kAfterChat);
        endPackage(t.speaker);
        endPackage(t.target);
        if (t.topic == kWandererPreach) answerWanderer(t.target);
        return;
    }
    // Opciones para el jugador (TCLT): los temas que el que habla puede contestar
    if (t.target != QuestRuntime::kPlayerRef || in.choices.empty() || (in.flags & 0x01)) return;
    if (RefState* sp = ref(t.speaker); !sp || (!here(*sp) && !speaksThrough(t.speaker))) {  // ya no está aquí
        if (conversation_ == t.speaker) endConversation("corte, ya no está aquí");
        return;
    }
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
            m.buttons.push_back(challengeTag(ii->second) + gameTextToUtf8(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
            topics.push_back(topic);
            break;
        }
    }
    if (m.buttons.empty()) {
        if (inConversation) openTopicMenu(t.speaker);
        return;
    }
    menuTopics_ = topics;
    menuSpeaker_ = t.speaker;
    openMenu(m);
}

// ---------------------------------------------------------------- menús

bool GameWorld::playVideo(const std::string& path) {
    if (path.empty()) return false;
    std::string file = path;
    if (size_t sl = file.find_last_of("\\/"); sl != std::string::npos) file = file.substr(sl + 1);
    if (file.size() < 4 || lower(file.substr(file.size() - 4)) != ".bik") file += ".bik";
    if (videoPlaying_) {  // detrás del que suena
        videoQueue_.push_back(file);
        log("  [vídeo, en cola] " + file);
        return true;
    }
    if (hookMenu_) return false;
    hookMenu_ = videoPlaying_ = true;
    if (view_.playVideo(file, [this, file] {
            hookMenu_ = videoPlaying_ = false;
            log("  fin del vídeo " + file);
            nextVideo();
        })) {
        if (videoPlaying_) log("  [vídeo] " + file);
        return true;
    }
    hookMenu_ = videoPlaying_ = false;
    return false;
}

void GameWorld::nextVideo() {
    while (!videoQueue_.empty() && !videoPlaying_) {
        const std::string file = videoQueue_.front();
        videoQueue_.erase(videoQueue_.begin());
        if (!playVideo(file)) log("  no se puede poner el vídeo " + file);
    }
    if (!videoPlaying_ && videoQueue_.empty() && exitAfterVideos_) {
        exitAfterVideos_ = false;
        log("  se sale del juego");
        view_.exitGame();
    }
}

uint32_t GameWorld::playerRace() {
    ActorLook look;
    if (FaceState::get().playerLook(look) && look.race) return look.race;
    if (const RefState* p = ref(QuestRuntime::kPlayerRef); p && p->race) return p->race;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(7); r && esm_.subRecords(*r, subs, scratch))  // el NPC_ del jugador
        for (const SubRecord& s : subs)
            if (s.type == fourcc("RNAM") && s.size >= 4) return uint32_t(s.data[0] | s.data[1] << 8 | s.data[2] << 16 | uint32_t(s.data[3]) << 24);
    return 0;
}

void GameWorld::exitGame() {
    if (videoPlaying_ || !videoQueue_.empty()) {
        exitAfterVideos_ = true;
        return;
    }
    log("  se sale del juego");
    view_.exitGame();
}

// Aviso de objeto que entra o sale del inventario del jugador ("Recibes: Pistola BB", "... (50)")
void GameWorld::itemNotice(const char* verb, uint32_t item, int n) {
    std::string what;
    if (const Record* r = esm_.byFormId(item)) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (esm_.subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs)
                if (s.type == fourcc("FULL")) what = gameTextToUtf8(s.data, s.size);
    }
    if (what.empty()) return;  // objetos sin nombre (de guion): no se avisa
    MessageBox m;
    m.kind = MessageBox::kNotification;
    m.text = what + (n > 1 ? " (" + std::to_string(n) + ")" : "") + " " + verb;
    openMenu(m);
}

std::string GameWorld::expandText(const std::string& s) const {
    if (s.find('&') == std::string::npos) return s;
    std::string out = s;
    // El original agarra con una tecla y suelta con la misma; aquí se suelta al abrir la mano
    if (const size_t at = out.find("&sUActnGrab; again"); at != std::string::npos) out.replace(at, 18, freeHands ? "open your right hand" : "release the right grip");
    const std::pair<const char*, std::string> keys[] = {
        {"&PCName;", playerName_.empty() ? std::string("Vault Dweller") : playerName_},
        {"&PCSex;", female_ ? "Female" : "Male"},
    };
    for (const auto& [k, v] : keys)
        for (size_t at = 0; (at = out.find(k, at)) != std::string::npos; at += v.size()) out.replace(at, std::strlen(k), v);
    // Los controles que nombran los avisos del juego: "&sUActnJump;" es la frase ("push B") y "&-sUActnJump;" solo el
    // botón. Los de los mandos Touch (README, Controles)
    struct Control { const char* name; const char* phrase; const char* button; const char* gesture; const char* hand; };
    static const Control kControls[] = {
        {"sUActnJump", "push B", "B", "raise your flat right hand quickly, palm down", "flat right hand up"},
        {"sUActnMenumode", "push Y", "Y", "look at your left wrist", "left wrist"},
        {"sUActnRun", "push in the right stick", "right stick click", "tilt your closed left fist further", "left fist"},
        {"sUActnForward", "push the left stick", "the left stick", "close your left fist and tilt it", "your left fist"},
        {"sUActnBack", "push the left stick", "the left stick", "close your left fist and tilt it", "your left fist"},
        {"sUActnSldleft", "push the left stick", "the left stick", "close your left fist and tilt it", "your left fist"},
        {"sUActnSldright", "push the left stick", "the left stick", "close your left fist and tilt it", "your left fist"},
        {"sUActnActivate", "push A", "A", "pinch with your right hand", "right pinch"},
        {"sUActnRdyitem", "push X", "X", "raise your right thumb with the index finger straight", "right thumb"},
        {"sUActnUse", "pull the right trigger", "the right trigger", "bend your right index finger", "your right index finger"},
        {"sUActnBlock", "point the right controller", "the right controller", "raise your right hand", "your right hand"},
        {"sUActnVats", "pull the left trigger", "the left trigger", "close your left hand with the index finger straight and bend it", "your left index finger"},
        {"sUActnCrouch", "push in the left stick", "left stick click", "lower your flat right hand, palm down", "flat right hand down"},
        {"sUActnGrab", "squeeze the right grip", "the right grip", "close your right hand", "your right hand"},
    };
    for (const Control& c : kControls)
        for (bool phrase : {true, false}) {
            const std::string k = std::string(phrase ? "&" : "&-") + c.name + ";", v = freeHands ? phrase ? c.gesture : c.hand : phrase ? c.phrase : c.button;
            for (size_t at = 0; (at = out.find(k, at)) != std::string::npos; at += v.size()) out.replace(at, k.size(), v);
        }
    return out;
}

void GameWorld::openMenu(const MessageBox& in) {
    if (untold_) return;
    // Un aviso con botones en mitad de una conversación (un DLC que anuncia su señal de radio) espera a que acabe:
    // si no, tapa el menú de respuestas y al cerrarlo vuelve el de temas sin las respuestas
    if (in.kind == MessageBox::kMessage && (conversation_ || (menuOpen() && menu_.kind == MessageBox::kDialogue))) {
        heldMenus_.push_back(in);
        log("  (aviso para después de la conversación: " + in.title + ")");
        return;
    }
    MessageBox m = in;
    m.title = expandText(m.title);
    m.text = expandText(m.text);
    for (std::string& b : m.buttons) b = expandText(b);
    if (m.kind != MessageBox::kNotification) menu_ = m, ++menuId_, sharedOn_ = false;
    if (m.kind == MessageBox::kDialogue) {
        noteConversation();
        log("diálogo: menú de " + name(menuSpeaker_) + " con " + std::to_string(m.buttons.size()) + " opciones");
    }
    std::string line = "  [menú] " + m.title + (m.title.empty() ? "" : ": ") + m.text;
    for (size_t i = 0; i < m.buttons.size(); ++i) line += "  <" + std::to_string(i) + ": " + m.buttons[i] + ">";
    log(line);
    view_.showMessage(m);
}

bool GameWorld::ask(const std::string& text, const std::vector<std::string>& buttons, std::function<void(int)> done, const std::string& title) {
    if (menuOpen() || hookMenu_ || conversation_ || !player().cell) return false;
    MessageBox m;
    m.id = kAsk, m.title = title, m.text = text, m.buttons = buttons;
    answer_ = std::move(done);
    openMenu(m);
    return true;
}

void GameWorld::notify(const std::string& text) {
    MessageBox m;
    m.kind = MessageBox::kNotification, m.text = text;
    openMenu(m);
}

void GameWorld::foundOrigami(const std::string& figure) {
    if (player().cell == kMuseumCell) return;  // en el museo no se encuentran: ya están todas
    if (visiting_ || !origamiNote(figure) || !origamiFound_.insert(figure).second) return;
    constexpr size_t kEach = 3;
    const size_t n = origamiFound_.size(), all = origamiSpots().size();
    hooks_.actors->setOrigamiFound(int(n));
    const std::string count = std::to_string(n) + " of " + std::to_string(all) + " origami figures found";
    log("origami: " + figure + ", " + count);
    const bool prize = n % kEach == 0;
    const bool alone = !esm_.byFormId(kWandererBase);  // sin quien los dé, llegan solos
    if (prize && alone) hooks_.actors->addItem(QuestRuntime::kPlayerRef, kRepairKit, 1, false), ++kitsGiven_;
    if (!prize && n < all) {
        const size_t left = kEach - n % kEach;
        return notify(count + (n + left <= all ? ". " + std::to_string(left) + " more for a Power Armor Repair Kit" : ""));
    }
    const std::string title = n < all ? "Trophy: Origami Collector" : "Trophy: Origami Master";
    std::string text = count + ".";
    if (prize && !alone) text += "\nTrAsToRiLlo, the crazy wanderer of Megaton, has a Power Armor Repair Kit for you.";
    if (prize && alone) text += "\nReward: Power Armor Repair Kit.\nUse it from your Pip-Boy (Items > Aid) to fully repair the power armor you are wearing.";
    if (!ask(text, {"OK"}, nullptr, title)) notify(title + "\n" + text);
}

void GameWorld::pressButton(int index) {
    if (!menuOpen() || hookMenu_) return;
    if (visiting_ && menu_.kind == MessageBox::kTerminal && trade) return visitPress(index);
    if (visiting_ && pressShared(index)) return;
    MessageBox m = menu_;
    menu_ = MessageBox{};
    menu_.kind = MessageBox::kNotification;
    log("  botón " + std::to_string(index) + (index >= 0 && size_t(index) < m.buttons.size() ? " (" + m.buttons[size_t(index)] + ")" : ""));
    if (m.id == kAsk && m.kind == MessageBox::kMessage) {  // los guiones no se enteran
        if (const auto done = std::exchange(answer_, nullptr)) done(index);
        return;
    }
    if (m.kind == MessageBox::kDialogue) {
        uint32_t topic = index >= 0 && size_t(index) < menuTopics_.size() ? menuTopics_[size_t(index)] : 0;
        if (!topic) {  // adiós
            endConversation("fin, el jugador cierra el menú");
            return;
        }
        // El que hablaba ya no está aquí (un guion se ha llevado al jugador): se acaba la conversación
        if (RefState* sp = ref(menuSpeaker_); !sp || (!here(*sp) && !speaksThrough(menuSpeaker_))) {
            log("  " + name(menuSpeaker_) + " ya no está: se acaba la conversación");
            endConversation("corte, ya no está aquí");
            return;
        }
        // Lo que estuviera diciendo por su cuenta (un saludo al pasar) se corta: ahora contesta al jugador
        cutTalks(menuSpeaker_, "contesta al jugador");
        const Because why(*this, "botón A, opción " + std::to_string(index));
        const uint32_t info = infoFor(topic, menuSpeaker_, QuestRuntime::kPlayerRef);
        if (speechFails(menuSpeaker_, info)) return;
        if (!say(menuSpeaker_, QuestRuntime::kPlayerRef, topic, info) && conversation_ == menuSpeaker_) openTopicMenu(menuSpeaker_);
        return;
    }
    if (m.kind == MessageBox::kTerminal) {
        if (std::exchange(termPage_, false)) {
            openTerminal(termRef_, termBase_);
            return;
        }
        if (size_t(index) == termItems_.size() && !termPath_.empty()) {  // Volver
            const uint32_t before = termPath_.back();
            termPath_.pop_back();
            openTerminal(termRef_, before);
            return;
        }
        if (index < 0 || size_t(index) >= termItems_.size()) {  // Salir
            termItems_.clear();
            termPath_.clear();
            return;
        }
        TermItem it = termItems_[size_t(index)];
        uint32_t tref = termRef_, tbase = termBase_;
        termBack_ = false;
        rt_.runResultScript(it.script, tref, "terminal " + name(tbase) + " (" + it.text + ")");
        if (it.note && it.flags & 1) hooks_.actors->addNote(it.note);  // las demás solo se leen en la pantalla
        if (menuOpen()) return;  // el guion ha abierto otro menú
        if (termBack_) {
            termBack_ = false;
            termItems_.clear();
            if (termPath_.empty()) return;
            const uint32_t before = termPath_.back();
            termPath_.pop_back();
            openTerminal(tref, before);
        } else if (it.submenu) {
            termPath_.push_back(tbase);
            openTerminal(tref, it.submenu);
        } else if (const std::string read = noteText(it.note); !read.empty()) {
            showTerminalPage(it.note, it.text, read);
        } else if (it.result.size() > 120) {
            showTerminalPage(0, it.text, it.result);
        } else {
            openTerminal(tref, tbase, it.result);
        }
        return;
    }
    if (m.kind == MessageBox::kMessage) button_ = index;
}

void GameWorld::showMessage(uint32_t mesg, const std::vector<double>& args) {
    const Record* r = esm_.byFormId(mesg);
    if (!r || r->type != fourcc("MESG")) return;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return;
    MessageBox m;
    m.id = mesg;
    uint32_t flags = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("FULL")) m.title = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("DESC")) m.text = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("ITXT")) m.buttons.push_back(gameTextToUtf8(s.data, s.size));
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
    // Los números del texto ("%.0f") son los argumentos de ShowMessage, en orden
    std::string text;
    size_t used = 0;
    for (size_t i = 0; i < m.text.size(); ++i) {
        if (m.text[i] != '%') { text += m.text[i]; continue; }
        if (i + 1 < m.text.size() && m.text[i + 1] == '%') { text += '%'; ++i; continue; }
        size_t j = i + 1;
        int prec = 0;
        bool dot = false;
        while (j < m.text.size() && (std::isdigit(uint8_t(m.text[j])) || m.text[j] == '.')) {
            if (m.text[j] == '.') dot = true;
            else if (dot) prec = m.text[j] - '0';
            ++j;
        }
        if (j >= m.text.size() || !std::strchr("fgdeu", m.text[j]) || used >= args.size()) { text += '%'; continue; }
        char b[48];
        std::snprintf(b, sizeof b, "%.*f", prec, args[used++]);
        text += b;
        i = j;
    }
    m.text = text;
    if (guestActs_ && trade && args.empty() && m.buttons.size() < 2) {  // solo informa: a quien lo ha tocado. Lo que se elige, al anfitrión
        f3net::Use u;
        u.what = f3net::Use::What::kTell, u.ref = guestActs_, u.form = mesg;
        trade->use(u);
        button_ = m.buttons.empty() ? -1 : 0;
        guestTold_ = guestTold_ || !m.buttons.empty();
        return;
    }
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
    bool wasHere = here(*w);
    std::vector<uint32_t> with;
    if (who == QuestRuntime::kPlayerRef) with = followers();
    if (w->actor || who == QuestRuntime::kPlayerRef) releaseSeat(*w);
    for (int i = 0; i < 3; ++i) w->pos[i] = m->pos[i] + offset[i];
    w->rot[2] = m->rot[2];
    setCell(*w, m->cell);
    // Ese pasa a ser su sitio: los encuentros del yermo esperan en otro mundo, se traen así y se quedan donde se les deja
    if (w->actor && who != QuestRuntime::kPlayerRef) ownSpot_[who] = startSpot_[who] = spotNow(*w), goBack_.erase(who);
    if (who == QuestRuntime::kPlayerRef) {
        fixPlayerCell();
        bringFollowers(with);
        view_.movePlayer(w->cell, cellName(w->cell), w->pos, w->rot[2]);
        return;
    }
    if (trade && !visiting_ && !w->actor) trade->refMoved(who);
    if (here(*w)) {
        if (wasHere) {
            view_.moveRef(who, w->pos, w->rot);
        } else {  // llega de otra parte
            addHere(who);
            syncView({who});
        }
    } else {
        if (wasHere) hideAway(who);  // se va de la celda
        if (w->actor) away_.insert(who), awayFor_[who] = 0;
    }
}

// ---------------------------------------------------------------- activar, puertas y disparadores

bool GameWorld::hasActivate(uint32_t id) {
    RefState* s = ref(id);
    return s && s->script && rt_.scriptHasBlock(s->script, kBlockOnActivate);
}

// Puerta que se abre y se cierra: las DOOR y los activadores con modelo de puerta (la engranaje del Refugio 101)
bool GameWorld::isGate(const RefState& s) const {
    if (s.baseType == fourcc("DOOR")) return true;
    const Record* r = s.baseType == fourcc("ACTI") ? esm_.byFormId(s.base) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || !esm_.subRecords(*r, subs, scratch)) return false;
    for (const SubRecord& m : subs)
        if (m.type == fourcc("MODL")) {
            std::string path(reinterpret_cast<const char*>(m.data), m.size);
            for (char& c : path) c = char(std::tolower(uint8_t(c)));
            return path.find("door") != std::string::npos;
        }
    return false;
}

bool GameWorld::activate(uint32_t id) {
    RefState* s = ref(id);
    if (!s || !s->enabled) return false;
    if (visiting_) return visitActivate(id);
    if (s->inaccessible || s->parentOnly) return true;  // no es cosa del jugador: no pasa nada
    if (s->baseType == fourcc("DOOR") && !s->teleport) {
        // A medio abrir no se le hace caso: otra pulsación la volvía a cerrar
        if (view_.doorMoving(id)) return true;
        // En las escenas de la infancia en que aún no se anda, tampoco: la verja del parque, abierta antes de que papá se
        // vaya, la cerraba después su guion justo al pedir que se abriera
        if (inCharGen_ && !controls_) return true;
    }
    const Because why(*this, "botón A");
    if (hasActivate(id) && !activating_.count(id)) {
        activating_.insert(id);
        rt_.runObjectScript(id, s->script, kBlockOnActivate, QuestRuntime::kPlayerRef);
        activating_.erase(id);
        return true;
    }
    if (s->actor && id != QuestRuntime::kPlayerRef) {
        // Delitos (world_crime.cpp): las ventajas que dan otra opción, y agachado, robarle del bolsillo (a un
        // compañero no: con él se habla y se intercambia)
        if (!plainActivate_ && crimeListener && crimeListener->activateChoice(id)) return true;
        if (!plainActivate_ && crimeListener && sneaking_ && !isDead(id) && !isCreature(id) && !isTeammate(id) && !hooks_.combat->isInCombat(id) &&
            crimeListener->pickpocket(id)) {
            openHookMenu(GameMenu::kContainer, int(id), refName(id), "");
            return true;
        }
        return isDead(id) ? loot(id) : talkTo(id);
    }
    // Activador que habla (SetTalkingActivatorActor: el interfono)
    if (s->talkingActor) return talkTo(id);
    return defaultActivate(id);
}

// Lo que hace una referencia al activarla si su guion no dice otra cosa (o su guion llama a Activate)
uint32_t GameWorld::freeFurnitureNear(const float pos[3], float r) {
    uint32_t pick = 0;
    float best = r * r;
    for (uint32_t id : hereRefs_) {
        RefState* f = ref(id);
        if (!f || f->baseType != fourcc("FURN") || !f->enabled || !here(*f) || freePlace(id, QuestRuntime::kPlayerRef) < 0) continue;
        if (std::fabs(f->pos[2] - pos[2]) > kOtherFloor) continue;
        float dx = f->pos[0] - pos[0], dy = f->pos[1] - pos[1], d = dx * dx + dy * dy;
        if (d < best) best = d, pick = id;
    }
    return pick;
}

std::vector<uint32_t> GameWorld::usablesInPlayerCell() {
    std::vector<uint32_t> out;
    for (uint32_t id : hereRefs_) {
        RefState* s = ref(id);
        if (s && here(*s) && s->enabled && !s->actor &&
            (s->baseType == fourcc("TERM") ||
             (s->baseType == fourcc("ACTI") &&
              (hasActivate(id) || activateChildren_.count(id) || radioStationOf(s->base) || drinkWaterOf(s->base)))))  // radios y agua que se bebe
            out.push_back(id);
    }
    return out;
}

bool GameWorld::isTerminal(uint32_t id) {
    RefState* s = ref(id);
    return s && (s->baseType == fourcc("TERM") || s->baseType == fourcc("TACT"));
}

bool GameWorld::readTerminal(uint32_t term, MessageBox& m, std::vector<TermItem>& all) {
    const Record* r = esm_.byFormId(term);
    if (!r || r->type != fourcc("TERM")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return false;
    m.kind = MessageBox::kTerminal;
    m.id = term;
    for (size_t i = 0; i < subs.size(); ++i) {
        const SubRecord& s = subs[i];
        if (s.type == fourcc("FULL")) m.title = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("DESC")) m.text = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("ITXT")) {
            all.push_back({});
            all.back().text = gameTextToUtf8(s.data, s.size), all.back().index = uint8_t(all.size() - 1);
        } else if (all.empty()) continue;
        else if (s.type == fourcc("RNAM")) all.back().result = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("ANAM") && s.size >= 1) all.back().flags = s.data[0];
        else if (s.type == fourcc("INAM") && s.size >= 4) all.back().note = rd32(s.data);
        else if (s.type == fourcc("TNAM") && s.size >= 4) all.back().submenu = rd32(s.data);
        else if (s.type == fourcc("SCHR")) {
            i = readScriptSubs(subs, i, all.back().script) - 1;
        } else if (s.type == fourcc("CTDA")) {
            Condition c;
            if (readCondition(s, c)) all.back().conditions.push_back(c);
        }
    }
    return true;
}

bool GameWorld::openTerminal(uint32_t ref, uint32_t term, const std::string& shown) {
    MessageBox m;
    std::vector<TermItem> all;
    if (!readTerminal(term, m, all)) return false;
    termRef_ = ref;
    termBase_ = term;
    termPage_ = false;
    termItems_.clear();
    for (TermItem& it : all)
        if (evalConditions(it.conditions, ref, QuestRuntime::kPlayerRef, rt_)) {
            m.buttons.push_back(it.text);
            termItems_.push_back(std::move(it));
        }
    if (!shown.empty()) m.text = shown;
    // En el original, salir de un submenú lleva al anterior. Casi ninguno trae una opción para volver
    if (!termPath_.empty()) m.buttons.push_back("Back");
    m.buttons.push_back("Exit");
    log("  terminal " + name(term) + ": " + std::to_string(termItems_.size()) + " opciones");
    openMenu(m);
    return true;
}

std::string GameWorld::noteText(uint32_t note) {
    const Record* r = note ? esm_.byFormId(note) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    std::string text;
    bool written = false;
    if (r && r->type == fourcc("NOTE") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("DATA") && s.size >= 1) written = s.data[0] == 1;  // en las de voz, TNAM es otra cosa
            else if (s.type == fourcc("TNAM")) text = gameTextToUtf8(s.data, s.size);
        }
    return written && text.find_first_not_of(" \r\n\t") != std::string::npos ? text : std::string();
}

void GameWorld::showTerminalPage(uint32_t note, const std::string& title, const std::string& text) {
    MessageBox m;
    m.kind = MessageBox::kTerminal, m.id = note, m.title = title, m.text = text, m.buttons = {"Back"};
    termPage_ = true;
    openMenu(m);
}

bool GameWorld::isBed(uint32_t base) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(base); r && r->type == fourcc("FURN") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MNAM") && s.size >= 4) return (s.data[3] & 0x80) != 0;
    return false;
}

// Lo enlazado con ella (XAPR) se activa después. Va en la activación por defecto, no en la de su guion: los guiones que
// quieren pasarla llaman a Activate (interruptores del reactor, cables de trampa), y los que no, la cortan (la puerta
// engranaje, cuando la toca el jugador, no enciende las sirenas).
void GameWorld::activateChildren(uint32_t parent) {
    auto range = activateChildren_.equal_range(parent);
    if (range.first == range.second) return;
    std::vector<uint32_t> chain = activationChain_;
    chain.push_back(parent);
    for (auto it = range.first; it != range.second; ++it)
        if (std::find(chain.begin(), chain.end(), it->second.child) == chain.end())
            pendingActivations_.push_back({it->second.delay, it->second.child, chain});
}

void GameWorld::runActivations(float dt) {
    std::vector<PendingActivation> now;
    for (size_t i = 0; i < pendingActivations_.size();) {
        PendingActivation& p = pendingActivations_[i];
        if ((p.left -= dt) > 0) { ++i; continue; }
        now.push_back(std::move(p));
        pendingActivations_.erase(pendingActivations_.begin() + long(i));
    }
    for (PendingActivation& p : now) {
        RefState* s = ref(p.child);
        if (!s || !s->enabled || activating_.count(p.child)) continue;
        const uint32_t parent = p.chain.back();
        log("  " + name(parent) + " activa " + name(p.child));
        activationChain_ = std::move(p.chain);
        if (hasActivate(p.child)) {
            activating_.insert(p.child);
            rt_.runObjectScript(p.child, s->script, kBlockOnActivate, parent);  // quien la activa es el padre
            activating_.erase(p.child);
        } else if (s->baseType == fourcc("ACTI") || s->baseType == fourcc("DOOR")) {
            defaultActivate(p.child);
        }
        activationChain_.clear();
    }
}

bool GameWorld::defaultActivate(uint32_t id) {
    activateChildren(id);
    RefState* s = ref(id);
    if (s && s->actor && isDead(id)) return loot(id);
    if (s && s->baseType == fourcc("TACT")) return startConversation(id, 0);
    if (isItem(id)) {
        if (crimeListener) crimeListener->takingItem(id);  // si tiene dueño, es robar
        return take(id);
    }
    if (isMine(id)) return disarm(id);
    if (isContainer(id)) return loot(id);
    if (s && s->baseType == fourcc("TERM")) {
        if (guestActs_) {  // la pantalla la ve el invitado
            if (guestActs_ != id) return true;
            guestTerm() = {id, terminalOf(id) < 0 ? s->base : 0, {}};
            if (guestTerm().base) guestScreen(f3net::Use::View::kMenu);
            return true;
        }
        termPath_.clear();
        return tryTerminal(id) ? openTerminal(id, s->base) : true;
    }
    // Activador que se abre y se cierra con su animación (la puerta engranaje del Refugio: su guion llama a Activate)
    if (s && s->baseType == fourcc("ACTI")) {
        if (drinkFrom(id)) return true;  // lavabo, fuente...
        setOpen(id, !s->open);
        return true;
    }
    if (s && s->baseType == fourcc("FURN")) {
        // Una cama: a dormir. Si no se puede, se dice por qué, y no se queda sentado en ella
        std::string why;
        if (isBed(s->base) && !hookMenu_ && controls_ && !canWait(&why)) {
            notify(why);
            return true;
        }
        if (isBed(s->base) && !hookMenu_ && controls_) {
            hookMenu_ = true;
            bed_ = id;
            if (hooks_.character->open(GameMenu::kWait, 1, [this] { hookMenu_ = false; })) return true;
            hookMenu_ = false;
        }
        return sitPlayer(id);
    }
    if (!s || s->baseType != fourcc("DOOR")) return false;
    // Abierta desde un interruptor, la cerradura no cuenta (y no se le pide la llave al jugador)
    if (activationChain_.empty() && !tryLock(id)) return true;
    if (s->teleport) return false;  // cruzarla es cosa de la vista (o useTeleportDoor)
    setOpen(id, !s->open);
    return true;
}

void GameWorld::setOpen(uint32_t id, bool open) {
    RefState* s = ref(id);
    if (!s || s->open == open) return;
    s->open = open;
    animGroups_.erase(id);
    if (trade && !visiting_ && !s->teleport && s->baseType == fourcc("DOOR")) trade->doorChanged(id, open);
    log("  " + name(id) + (open ? " se abre" : " se cierra"));
    if (here(*s)) view_.setOpenState(id, open, false);
}

// ---------------------------------------------------------------- consultas de los enchufes (WorldQuery)

bool GameWorld::refPos(uint32_t id, float out[3]) {
    RefState* s = ref(id);
    if (!s) return false;
    std::memcpy(out, s->pos, sizeof(s->pos));
    return true;
}

uint32_t GameWorld::refBase(uint32_t id) {
    RefState* s = ref(id);
    return s ? s->base : 0;
}

uint32_t GameWorld::refCell(uint32_t id) {
    RefState* s = ref(id);
    return s ? cellOf(*s) : 0;
}

bool GameWorld::isActor(uint32_t id) {
    RefState* s = ref(id);
    return s && s->actor;
}

std::vector<uint32_t> GameWorld::actorsInPlayerCell() {
    std::vector<uint32_t> out;
    for (uint32_t id : actors_) {
        RefState* s = ref(id);
        if (s && s->enabled && here(*s)) out.push_back(id);
    }
    return out;
}

int GameWorld::factionRank(uint32_t id, uint32_t faction) {
    RefState* s = ref(id);
    if (!s) return -1;
    auto it = s->factions.find(faction);
    return it == s->factions.end() ? -1 : it->second;
}

int GameWorld::reaction(uint32_t a, uint32_t b) {
    RefState *x = ref(a), *y = ref(b);
    if (!x || !y || a == b) return 0;
    auto ours = [&](uint32_t id) { return id == QuestRuntime::kPlayerRef || x_.teammates.count(id) != 0; };
    if (ours(a) && ours(b)) return 2;
    if (b == QuestRuntime::kPlayerRef && crimeListener)  // facciones enfadadas por los delitos del jugador
        for (const auto& [fa, ra] : x->factions)
            if (crimeListener->factionAngry(fa)) return 1;
    // Entre facciones: la peor gana; lo que han cambiado los guiones va por delante de los datos (FACT XNAM)
    int best = 0;
    for (const auto& [fa, ra] : x->factions) {
        auto rel = factionRelations_.find(fa);
        if (rel == factionRelations_.end()) {
            rel = factionRelations_.emplace(fa, std::map<uint32_t, int>{}).first;
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (const Record* r = esm_.byFormId(fa); r && esm_.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("XNAM") && s.size >= 12) rel->second[rd32(s.data)] = int(rd32(s.data + 8));
        }
        auto over = x_.relations.find(fa);
        for (const auto& [fb, rb] : y->factions) {
            int r = 0;
            if (auto i = rel->second.find(fb); i != rel->second.end()) r = i->second;
            if (over != x_.relations.end())
                if (auto i = over->second.find(fb); i != over->second.end()) r = i->second;
            if (r == 1) return 1;
            best = std::max(best, r);
        }
    }
    return best;
}

bool GameWorld::isEssential(uint32_t id) {
    RefState* s = ref(id);
    if (!s || !s->actor) return false;
    for (uint32_t k : {id, s->base})
        if (auto it = x_.essential.find(k); it != x_.essential.end()) return it->second;
    return s->essential;
}

uint32_t GameWorld::playerWeapon() {
    for (uint32_t it : hooks_.actors->equipped(QuestRuntime::kPlayerRef))
        if (const Record* r = esm_.byFormId(it); r && r->type == fourcc("WEAP")) return it;
    return 0;
}

bool GameWorld::isCreature(uint32_t id) {
    RefState* s = ref(id);
    return s && s->creature;
}

bool GameWorld::shootable(uint32_t id) {
    RefState* s = ref(id);
    if (!s || !s->enabled || id == QuestRuntime::kPlayerRef) return false;
    if (s->actor) return !hooks_.combat->isDead(id);
    return s->script && (rt_.scriptHasBlock(s->script, kBlockOnHit) || rt_.scriptHasBlock(s->script, kBlockOnHitWith));
}

// El jugador dispara (gatillo en las gafas, o el piloto de f3info). Primero se lo dice al combate (hilo combate).
// Si el combate es el de por defecto, aquí se busca lo que hay en la línea de tiro (un cono estrecho, sin mirar
// paredes): una diana o un objeto con OnHit recibe el golpe; un personaje, además, pierde salud y muere a cero.
uint32_t GameWorld::playerFired(uint32_t weapon, const float from[3], const float dir[3]) {
    if (!weapon) weapon = playerWeapon();
    hooks_.combat->playerFired(weapon, from, dir);
    if (hooks_.combat != &defaultCombat_) return 0;
    float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len <= 0) return 0;
    uint32_t best = 0;
    float bestD = 1e9f;
    std::vector<uint32_t> cands = scripted_;
    cands.insert(cands.end(), actors_.begin(), actors_.end());
    for (uint32_t id : cands) {
        RefState* s = ref(id);
        if (!s || !here(*s) || !shootable(id)) continue;
        float c[3] = {s->pos[0] - from[0], s->pos[1] - from[1], s->pos[2] + (s->actor && !s->creature ? 60.0f : 10.0f) - from[2]};
        float along = (c[0] * dir[0] + c[1] * dir[1] + c[2] * dir[2]) / len;
        if (along <= 0 || along > 4000) continue;
        float d2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] - along * along;
        float r = s->actor ? 40.0f : 25.0f;
        if (d2 > r * r || along >= bestD) continue;
        bestD = along;
        best = id;
    }
    if (!best) return 0;
    log("  el jugador da a " + name(best) + " con " + name(weapon));
    RefState* s = ref(best);
    if (s && s->actor) {
        hooks_.actors->damageAV(best, 16, 25);
        actorHit(best, QuestRuntime::kPlayerRef, weapon);
        if (hooks_.actors->getAV(best, 16) <= 0) hooks_.combat->kill(best, QuestRuntime::kPlayerRef);
        else if (s->creature && !hooks_.combat->isInCombat(best)) hooks_.combat->startCombat(best, QuestRuntime::kPlayerRef);
    } else {
        objectHit(best, QuestRuntime::kPlayerRef, weapon);
    }
    return best;
}

std::vector<uint32_t> GameWorld::wantToTalk() {
    std::vector<uint32_t> out;
    for (uint32_t id : actors_) {
        RefState* a = ref(id);
        if (!a || !a->enabled || !here(*a) || !a->current || a->packageDone || a->packageTalked) continue;
        const Package* p = package(a->current);
        if (p && p->type == kPackDialogue && (p->target == QuestRuntime::kPlayerRef || !p->target)) out.push_back(id);
    }
    return out;
}

uint32_t GameWorld::currentPackage(uint32_t actor) {
    RefState* s = ref(actor);
    return s ? s->current : 0;
}

// ---------------------------------------------------------------- avisos de los enchufes (WorldEvents)

void GameWorld::actorDied(uint32_t id, uint32_t killer) {
    RefState* s = ref(id);
    if (!s) return;
    log("  muere " + name(id) + (killer ? " (lo mata " + name(killer) + ")" : ""));
    killedBy_[id] = killer;
    rewardKill(id, killer);
    if (crimeListener) crimeListener->actorKilled(id, killer);  // karma y asesinato
    s->current = 0;
    s->package = 0;
    cutTalks(id, "muere");
    releaseSeat(*s);
    view_.actorDied(id);
    // OnDeath es una marca que el guion del muerto mira la próxima vez que corre: nunca en mitad del que lo mata
    // (el de la lámpara de MQ04 hace Kill y después pone lo que ese OnDeath consulta)
    if (s->script && rt_.insideScript()) justDied_.push_back(id);
    else if (s->script) rt_.runObjectScript(id, s->script, kBlockOnDeath, killer);
}

void GameWorld::scriptsDone() {
    while (!justDied_.empty()) {
        const uint32_t id = justDied_.front();
        justDied_.erase(justDied_.begin());
        if (const RefState* s = ref(id); s && s->script) rt_.runObjectScript(id, s->script, kBlockOnDeath, killedBy_[id]);
    }
}

void GameWorld::actorHit(uint32_t id, uint32_t attacker, uint32_t weapon) {
    if (attacker == QuestRuntime::kPlayerRef && crimeListener && id != attacker) crimeListener->actorAssaulted(id);
    RefState* s = ref(id);
    if (!s || !s->script) return;
    rt_.runObjectScript(id, s->script, kBlockOnHit, attacker);
    if (weapon) rt_.runObjectScript(id, s->script, kBlockOnHitWith, weapon);
}

void GameWorld::actorMoved(uint32_t id, const float pos[3], float yaw) {
    RefState* s = ref(id);
    if (!s) return;
    std::memcpy(s->pos, pos, sizeof(s->pos));
    s->rot[2] = yaw;
}

void GameWorld::combatStarted(uint32_t id, uint32_t target) {
    RefState* s = ref(id);
    if (s && s->script) rt_.runObjectScript(id, s->script, kBlockOnStartCombat, target);
}

// En el PKDT de los paquetes: 0x1000 deja los comportamientos de fondo a los que diga behavior (0x40, el del radio de
// agresión), y 0x10000000 quita avisos y ataques, los que haga y los que le hagan. Es lo que frena a las cucarachas del
// Refugio 101 mientras huyen.
bool GameWorld::radiusApplies(uint32_t actor, uint32_t target) {
    const auto pack = [&](uint32_t id) { const RefState* s = ref(id); return s && id != QuestRuntime::kPlayerRef ? package(s->current) : nullptr; };
    const Package *mine = pack(actor), *its = pack(target);
    if (mine && ((mine->flags & 0x10000000) || ((mine->flags & 0x1000) && !(mine->behavior & 0x40)))) return false;
    if (its && (its->flags & 0x10000000)) return false;
    if (inScene(actor) || inScene(target) || (conversation_ && (conversation_ == actor || conversation_ == target))) return false;
    return target != QuestRuntime::kPlayerRef || !playerInConversation(actor);
}

// El tema de los guardias del juego (GuardTrespass). Sus frases miran GetTrespassWarningLevel, 0 o 1: aquí, el primer aviso
// y los demás (estimado). Las criaturas sin voz no tienen ninguna
void GameWorld::warned(uint32_t id, uint32_t target, int number) {
    const Record* topic = esm_.byEditorId("GuardTrespass");
    if (!topic) return;
    const Because why(*this, "aviso");
    warnLevel_ = number > 1 ? 1 : 0;
    say(id, target, topic->formId);
    warnLevel_ = -1;
}

void GameWorld::combatEnded(uint32_t id) {
    walkers_.erase(id);
    RefState* s = ref(id);
    if (const Package* p = s && s->packageDone ? package(s->current) : nullptr; p && (p->type == kPackTravel || p->type == kPackUseWeapon)) goBack_.insert(id);
    if (s && s->script) rt_.runObjectScript(id, s->script, kBlockOnCombatEnd);
}

void GameWorld::grabbed(uint32_t id, bool grab) {
    RefState* s = ref(id);
    if (s) log("  el jugador " + std::string(grab ? "agarra " : "suelta ") + name(id));
    if (s && s->script) rt_.runObjectScript(id, s->script, grab ? kBlockOnGrab : kBlockOnRelease, QuestRuntime::kPlayerRef);
}

bool GameWorld::openPipBoy() {
    if (!canUsePipBoy()) return false;
    hookMenu_ = pipBoyOpen_ = true;
    bool opened = hooks_.character->open(GameMenu::kPipboy, 0, [this]() { hookMenu_ = pipBoyOpen_ = false; });
    if (!opened) hookMenu_ = pipBoyOpen_ = false;
    return opened;
}

// Menú de un enchufe (editor de cara, libro...). Si el enchufe no lo tiene, un cartel con "Continue".
void GameWorld::openHookMenu(GameMenu menu, int arg, const std::string& title, const std::string& text) {
    if (menu == GameMenu::kBarter && shopForGuest(uint32_t(arg))) return;
    if (menu == GameMenu::kName && !hookMenu_) {
        hookMenu_ = true;
        if (view_.askName(playerName_, [this](const std::string& n) {
                if (!n.empty()) playerName_ = n;
                hookMenu_ = false;
                log("  nombre del jugador: " + playerName_);
            })) {
            if (hookMenu_) log("  [menú] " + title);
            return;
        }
        hookMenu_ = false;
    }
    MenuHooks* h = menu == GameMenu::kRace ? hooks_.race : hooks_.character;
    if (h && hookMenu_) {  // una ventaja cogida al subir de nivel (Intense Training, Tag!): al cerrarse el que hay
        heldHooks_.push_back({menu, arg, title, text});
        log("  (menú para después: " + title + ")");
        return;
    }
    if (h) {
        hookMenu_ = true;
        bool opened = h->open(menu, arg, [this, menu]() {
            hookMenu_ = false;
            // En el editor de cara se puede cambiar de sexo: los guiones (GetPCIsSex) tienen que enterarse
            ActorLook look;
            if (menu == GameMenu::kRace && FaceState::get().playerLook(look) && look.female != female_) {
                female_ = look.female;
                view_.playerSex(female_);
            }
            log("  se cierra el menú");
        });
        if (opened) {
            log("  [menú] " + title);
            return;
        }
        hookMenu_ = false;
    }
    MessageBox m;
    m.kind = MessageBox::kPlaceholder;
    m.title = title;
    m.text = text;
    m.buttons.push_back("Continue");
    openMenu(m);
}

// PlaceAtMe: una referencia nueva de esa base junto a 'at' (solo las cuenta el mundo; la vista la pinta si sabe)
uint32_t GameWorld::placeAtMe(uint32_t at, uint32_t base, int count) {
    RefState* a = ref(at);
    if (!a) return 0;
    // Una explosión no es una referencia: la hace el combate
    if (const Record* b = esm_.byFormId(base); b && b->type == fourcc("EXPL")) {
        for (int i = 0; i < count; ++i) hooks_.combat->explode(base, a->pos, at);
        return 0;
    }
    uint32_t last = 0;
    for (int i = 0; i < count; ++i) {
        RefState s;
        s.ref = nextPlaced_++;
        s.base = base;
        {   // Una lista por nivel: el que toque
            LeveledScope leveled(s.ref);
            if (const Record* b = esm_.byFormId(base); b && (b->type == fourcc("LVLN") || b->type == fourcc("LVLC")))
                s.base = pickLeveled(esm_, base, b->type == fourcc("LVLN") ? fourcc("NPC_") : fourcc("CREA"));
        }
        if (!s.base) continue;
        s.placed = true;
        setCell(s, a->cell);
        std::memcpy(s.pos, a->pos, sizeof(s.pos));
        s.pos[0] += 40.0f * float(i);
        fillBase(s);
        last = s.ref;
        RefState& r = refs_.emplace(s.ref, std::move(s)).first->second;
        const bool in = here(r);
        if (in) addHere(r.ref);
        log("  aparece " + name(base) + " junto a " + name(at));
        if (in) view_.placed(r.ref, r.base, r.pos, r.rot);
        if (trade && !visiting_ && !r.actor && !isItem(r.ref)) trade->refMoved(r.ref);
        if (in && r.script && !restoring_) rt_.runObjectScript(r.ref, r.script, kBlockOnLoad);
    }
    return last;
}

uint32_t GameWorld::strangerComes(const float pos[3], float yaw) {
    const Record* who = esm_.byEditorId("Stranger");
    const uint32_t id = who ? placeAtMe(QuestRuntime::kPlayerRef, who->formId, 1) : 0;
    if (RefState* s = ref(id)) std::memcpy(s->pos, pos, sizeof(s->pos)), s->rot[2] = yaw;
    return id;
}

void GameWorld::strangerLeaves(uint32_t id) {
    x_.deleted.insert(id);
    setEnabled(id, false);
}

// ---------------------------------------------------------------- puertas con destino

std::vector<std::pair<uint32_t, uint32_t>> GameWorld::doorsHere() {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    for (uint32_t id : hereRefs_) {
        RefState* s = ref(id);
        if (!s || !s->teleport || s->baseType != fourcc("DOOR")) continue;
        RefState* d = ref(s->teleport);
        out.push_back({id, d ? cellOf(*d) : 0});
    }
    return out;
}

// Todas las puertas con destino del juego, por el sitio donde están (una celda interior o un mundo). Se lee una vez:
// son referencias persistentes.
const std::map<uint32_t, std::vector<GameWorld::DoorLink>>& GameWorld::doorGraph() {
    if (!doorGraph_.empty()) return doorGraph_;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    std::map<uint32_t, DoorLink> all;
    std::vector<const Record*> refs;
    std::map<uint32_t, bool> little;  // DOOR -> FNAM con «uso mínimo» (0x08)
    const auto avoided = [&](const std::vector<SubRecord>& door) {
        uint32_t base = 0;
        for (const SubRecord& s : door)
            if (s.type == fourcc("NAME") && s.size >= 4) base = rd32(s.data);
        auto [it, fresh] = little.try_emplace(base, false);
        std::vector<SubRecord> its;
        std::vector<uint8_t> raw;
        if (const Record* b = fresh ? esm_.byFormId(base) : nullptr; b && esm_.subRecords(*b, its, raw))
            for (const SubRecord& s : its)
                if (s.type == fourcc("FNAM") && s.size >= 1) it->second = (s.data[0] & 0x08) != 0;
        return it->second;
    };
    for (const Record& r : esm_.records())
        if (r.type == fourcc("REFR") && (r.flags & 0x400)) refs.push_back(&r);
    for (const Record& r : esm_.own())
        if (r.type == fourcc("REFR") && (r.flags & 0x400)) refs.push_back(&r);
    for (const Record* each : refs) {
        const Record& r = *each;
        if (!esm_.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("XTEL") && s.size >= 4) {
                DoorLink l;
                l.door = r.formId;
                l.other = rd32(s.data);
                if (const Record* c = esm_.cellOf(r)) {
                    uint32_t w = esm_.worldOf(*c);
                    l.space = w ? w : c->formId;
                }
                l.avoided = avoided(subs);
                all[r.formId] = l;
            }
    }
    for (auto& [id, l] : all) {
        auto o = all.find(l.other);
        if (o != all.end()) l.toSpace = o->second.space;
        else if (const Record* r = esm_.byFormId(l.other))
            if (const Record* c = esm_.cellOf(*r)) l.toSpace = esm_.worldOf(*c) ? esm_.worldOf(*c) : c->formId;
        if (l.space && l.toSpace) doorGraph_[l.space].push_back(l);
    }
    return doorGraph_;
}

uint32_t GameWorld::doorToward(uint32_t cell) {
    uint32_t w = worldOfCell(cell);
    return doorBetween(spaceOf(player()), w ? w : cell, player().pos);
}

// Primera puerta para ir de un sitio a otro: el camino de menos puertas y, entre las que lo empiezan igual, la más
// cercana a 'from'. 0 si es el mismo sitio o no hay camino. Las cerradas sin llave que valga (nivel 255: solo las abre un
// guion) no cuentan mientras haya otro camino: Desmond entraba al laboratorio por la escotilla de salida (DLC04MQ05a).
uint32_t GameWorld::doorBetween(uint32_t start, uint32_t goal, const float from[3]) {
    const uint32_t door = doorBetween(start, goal, from, false);
    return door ? door : doorBetween(start, goal, from, true);
}

uint32_t GameWorld::doorBetween(uint32_t start, uint32_t goal, const float from[3], bool sealed) {
    if (!start || !goal || start == goal) return 0;
    const auto shut = [&](uint32_t door) {
        const RefState* k = sealed ? nullptr : ref(lockRef(door));
        return k && k->locked && k->lockDiff == 255 && !k->lockKey;
    };
    const auto& graph = doorGraph();
    // Distancia en puertas desde el destino (las puertas van en los dos sentidos)
    std::map<uint32_t, int> dist{{goal, 0}};
    std::vector<uint32_t> frontier{goal};
    for (int d = 1; !frontier.empty() && !dist.count(start); ++d) {
        std::vector<uint32_t> next;
        for (uint32_t c : frontier) {
            auto g = graph.find(c);
            if (g == graph.end()) continue;
            for (const DoorLink& l : g->second) {
                if (RefState* o = ref(l.other); !o || !o->enabled || shut(l.other)) continue;
                if (dist.emplace(l.toSpace, d).second) next.push_back(l.toSpace);
            }
        }
        frontier = std::move(next);
    }
    auto ds = dist.find(start);
    auto g = graph.find(start);
    if (ds == dist.end() || g == graph.end()) return 0;
    uint32_t best = 0;
    float bestD = 1e18f;
    for (const DoorLink& l : g->second) {
        auto t = dist.find(l.toSpace);
        if (t == dist.end() || t->second != ds->second - 1) continue;
        RefState* s = ref(l.door);
        if (!s || !s->enabled || shut(l.door)) continue;
        float dx = s->pos[0] - from[0], dy = s->pos[1] - from[1], dz = s->pos[2] - from[2], d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < bestD) bestD = d2, best = l.door;
    }
    return best;
}

const std::vector<uint32_t>& GameWorld::doorRoute(uint32_t start, uint32_t goal, const float from[3]) {
    // Varios objetivos suelen estar en el mismo sitio, y buscar el camino mira muchas puertas
    if (routes_.start != start || routes_.at != time_ || std::memcmp(routes_.from, from, sizeof routes_.from)) {
        routes_.start = start, routes_.at = time_, routes_.to.clear();
        std::memcpy(routes_.from, from, sizeof routes_.from);
    }
    auto [memo, first] = routes_.to.try_emplace(goal);
    std::vector<uint32_t>& out = memo->second;
    if (!first || !start || !goal || start == goal) return out;
    constexpr float kDetour = 409600;  // lo que se rodea antes que pasar por una puerta cerrada o de uso mínimo (100 celdas)
    struct Stop { float walked = 0; const DoorLink* by = nullptr; float at[3] = {0, 0, 0}; bool done = false; };
    const auto& graph = doorGraph();
    std::unordered_map<uint32_t, Stop> stops;
    std::priority_queue<std::pair<float, uint32_t>, std::vector<std::pair<float, uint32_t>>, std::greater<>> next;
    std::memcpy(stops[start].at, from, 3 * sizeof(float));
    next.push({0, start});
    while (!next.empty()) {
        const uint32_t space = next.top().second;
        next.pop();
        if (stops[space].done) continue;
        stops[space].done = true;
        if (space == goal) break;
        const Stop here = stops[space];
        auto g = graph.find(space);
        if (g == graph.end()) continue;
        for (const DoorLink& l : g->second) {
            if (auto known = stops.find(l.toSpace); known != stops.end() && known->second.done) continue;
            const RefState* s = ref(l.door);
            if (!s || !s->enabled) continue;
            const float dx = s->pos[0] - here.at[0], dy = s->pos[1] - here.at[1], dz = s->pos[2] - here.at[2];
            float walked = here.walked + std::sqrt(dx * dx + dy * dy + dz * dz);
            const RefState* k = ref(lockRef(l.door));
            const bool shut = s->inaccessible || (k && k->locked && !(k->lockKey && hooks_.actors->itemCount(QuestRuntime::kPlayerRef, k->lockKey) > 0));
            if (shut || l.avoided) walked += kDetour;
            auto [it, fresh] = stops.try_emplace(l.toSpace);
            if (!fresh && it->second.walked <= walked) continue;
            it->second.walked = walked, it->second.by = &l;
            std::memcpy(it->second.at, s->teleportPos, 3 * sizeof(float));
            next.push({walked, l.toSpace});
        }
    }
    auto end = stops.find(goal);
    if (end == stops.end()) return out;
    for (const DoorLink* l = end->second.by; l; l = stops[l->space].by) out.push_back(l->door);
    std::reverse(out.begin(), out.end());
    return out;
}

bool GameWorld::useTeleportDoor(uint32_t door) {
    if (visiting_) return true;  // se va detrás del amigo
    RefState* s = ref(door);
    if (!s || !s->teleport || !s->enabled || s->inaccessible) return false;
    if (hasActivate(door) && !activating_.count(door)) {
        // Su OnActivate decide (Vault101ExitScript...): si llama a Activate, se cruza
        activating_.insert(door);
        crossed_ = false;
        rt_.runObjectScript(door, s->script, kBlockOnActivate, QuestRuntime::kPlayerRef);
        activating_.erase(door);
        return crossed_;
    }
    if (!tryLock(door)) return false;
    crossDoor(door);
    return true;
}

void GameWorld::crossDoor(uint32_t door) {
    RefState* s = ref(door);
    if (!s || !s->teleport) return;
    RefState* d = ref(s->teleport);
    RefState& p = player();
    std::vector<uint32_t> with = followers();
    for (int i = 0; i < 3; ++i) p.pos[i] = s->teleportPos[i];
    p.rot[2] = s->teleportPos[5];
    if (d) setCell(p, d->cell);
    fixPlayerCell();
    crossed_ = true;
    bringFollowers(with);
    log("  el jugador cruza " + name(door) + " hacia " + cellName(p.cell));
    view_.movePlayer(p.cell, cellName(p.cell), p.pos, p.rot[2]);
}

bool GameWorld::sameSpaceAsPlayer(uint32_t id) {
    RefState* s = ref(id);
    return s && sameSpace(*s, player());
}

std::vector<uint32_t> GameWorld::objectiveTargets(uint32_t quest, int index) {
    std::vector<uint32_t> out;
    auto q = db_.quests.find(quest);
    if (q == db_.quests.end()) return out;
    for (const QuestObjective& o : q->second.objectives)
        if (o.index == index)
            for (const QuestTarget& t : o.targets)
                if (ref(t.ref) && enabled(t.ref) && evalConditions(t.conditions, t.ref, 0, rt_))
                    out.push_back(t.ref);
    return out;
}

std::string GameWorld::useText(uint32_t id) {
    RefState* s = ref(id);
    if (!s) return {};
    std::string what = refName(id);
    const char* verb = "Use";
    if (s->actor) verb = isDead(id) ? "Search" : visiting_ && !together ? "Trade with" : "Talk to";
    else if (s->baseType == fourcc("DOOR")) {
        verb = s->open ? "Close" : "Open";
        if (const RefState* to = s->teleport ? ref(s->teleport) : nullptr) {
            const Record* c = esm_.byFormId(to->cell);
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (c && esm_.subRecords(*c, subs, scratch))
                for (const SubRecord& r : subs)
                    if (r.type == fourcc("FULL")) what = gameTextToUtf8(r.data, r.size), verb = "Go to";
        }
    } else if (grabOnly(id)) return grabText(id);
    else if (isContainer(id)) verb = "Open";
    else if (isItem(id)) verb = "Take";
    else if (isMine(id)) verb = "Disarm";
    else if (s->baseType == fourcc("FURN")) verb = "Sit:";
    else if (s->baseType == fourcc("ACTI") && drinkWaterOf(s->base)) verb = "Drink:";
    else if (s->baseType == fourcc("ACTI") && what.empty()) verb = "Activate";
    std::string out = std::string(verb) + (what.empty() ? "" : " " + what);
    if (isItem(id) && s->count > 1) out += " (" + std::to_string(s->count) + ")";
    if (s->inaccessible) return (what.empty() ? "Door" : what) + " [Inaccessible]";
    if (const RefState* k = ref(lockRef(id)); k->locked) {
        const int d = k->lockDiff;
        out += d == 255 ? " [Locked: Requires Key]"
                        : std::string(" [Locked: ") + (d >= 100 ? "Very Hard" : d >= 75 ? "Hard" : d >= 50 ? "Average" : d >= 25 ? "Easy" : "Very Easy") + "]";
    }
    return out;
}

bool GameWorld::refRot(uint32_t id, float out[3]) {
    const RefState* s = ref(id);
    if (s) std::memcpy(out, s->rot, sizeof(s->rot));
    return s != nullptr;
}

std::vector<uint32_t> GameWorld::usables() {
    std::vector<uint32_t> out;
    for (uint32_t id : scripted_) {
        RefState* s = ref(id);
        if (s && s->enabled && here(*s) && !s->actor && !s->trigger && s->baseType != fourcc("DOOR") &&
            !s->parentOnly && hasActivate(id) && !grabOnly(id))
            out.push_back(id);
    }
    // Terminales, muebles (sentarse), objetos, contenedores y muertos se usan sin guion
    for (uint32_t id : hereRefs_) {
        RefState* s = ref(id);
        if (!s || !s->enabled || !here(*s) || s->trigger) continue;
        if (id == player().sittingOn) continue;  // el suyo: activarlo lo volvía a sentar, sin dejarle levantarse
        // Un asiento ocupado no se ofrece, como en el original. Solo se mira en los que están a mano
        if (s->baseType == fourcc("FURN") && std::hypot(s->pos[0] - player().pos[0], s->pos[1] - player().pos[1]) < 250 && !isBed(s->base) && playerPlace(id) < 0) continue;
        // Los muertos, también con OnActivate en su guion: los de Point Lookout, el brahmán de Doc Hoff... no se podían registrar
        if (s->actor ? isDead(id)
                     : !hasActivate(id) && ((s->baseType == fourcc("ACTI") && !s->parentOnly && activateChildren_.count(id)) ||  // interruptor
                                            s->baseType == fourcc("TERM") || s->baseType == fourcc("FURN") || s->baseType == fourcc("TACT") || isLoose(id) || isContainer(id)))
            out.push_back(id);
    }
    return out;
}

const GameWorld::UseBox& GameWorld::useBox(uint32_t id) {
    auto it = useBox_.find(id);
    if (it != useBox_.end()) return it->second;
    UseBox b{{0, 0, 0}, {-1, -1, -1}, 1};
    const RefState* s = ref(id);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = s ? esm_.byFormId(s->base) : nullptr; r && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& sr : subs)
            if (sr.type == fourcc("OBND") && sr.size >= 12)
                for (int i = 0; i < 3; ++i) {
                    const float lo = float(int16_t(sr.data[i * 2] | (sr.data[i * 2 + 1] << 8))), hi = float(int16_t(sr.data[i * 2 + 6] | (sr.data[i * 2 + 7] << 8)));
                    b.mid[i] = (hi + lo) / 2, b.half[i] = (hi - lo) / 2;
                }
    if (b.half[0] <= 0 || b.half[1] <= 0 || b.half[2] <= 0) b.half[0] = -1;
    if (const Record* r = esm_.byFormId(id); r && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& sr : subs)
            if (sr.type == fourcc("XSCL") && sr.size >= 4) b.scale = rdf(sr.data);
    if (b.scale <= 0) b.scale = 1;
    return useBox_[id] = b;
}

uint32_t GameWorld::usableAhead(const float eye[3], const float dir[3]) {
    const float reach = float(gameSetting("iActivatePickLength", 150)), long1 = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (long1 <= 0) return 0;
    const float unit[3] = {dir[0] / long1, dir[1] / long1, dir[2] / long1};
    constexpr float kAcross = 110;  // en planta, lo mismo que para todo lo demás
    uint32_t best = 0;
    float bestCos = std::cos(0.3f), bestDist = 1e9f;
    for (uint32_t id : visiting_ ? visitUsables() : usables()) {
        const RefState* s = ref(id);
        if (!s || s->actor || isLoose(id)) continue;
        if (std::fabs(s->pos[0] - eye[0]) > 1500 || std::fabs(s->pos[1] - eye[1]) > 1500) continue;
        const UseBox& b = useBox(id);
        if (b.half[0] < 0) continue;
        // Los ojos y la mirada, en los ejes del objeto
        float m[16], e[3], d[3];
        refMatrix(s->pos, s->rot, b.scale, m);
        const float to[3] = {eye[0] - m[12], eye[1] - m[13], eye[2] - m[14]}, k = 1 / (b.scale * b.scale);
        for (int i = 0; i < 3; ++i) {
            e[i] = (m[i * 4] * to[0] + m[i * 4 + 1] * to[1] + m[i * 4 + 2] * to[2]) * k - b.mid[i];
            d[i] = (m[i * 4] * unit[0] + m[i * 4 + 1] * unit[1] + m[i * 4 + 2] * unit[2]) * k;  // por unidad del mundo
        }
        // La caja es más grande que el objeto: con los ojos dentro, una más pequeña
        float h[3] = {b.half[0], b.half[1], b.half[2]};
        for (int n = 0; n < 12 && std::fabs(e[0]) <= h[0] && std::fabs(e[1]) <= h[1] && std::fabs(e[2]) <= h[2]; ++n)
            for (float& v : h) v *= 0.7f;
        // El punto de la caja más cerca de la mirada (un segmento de largo reach), yendo de uno a otro
        float t = 0, q[3] = {0, 0, 0};
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        for (int n = 0; n < 24; ++n) {
            for (int i = 0; i < 3; ++i) q[i] = std::clamp(e[i] + d[i] * t, -h[i], h[i]);
            t = std::clamp(((q[0] - e[0]) * d[0] + (q[1] - e[1]) * d[1] + (q[2] - e[2]) * d[2]) / dd, 0.0f, reach);
        }
        const float v[3] = {q[0] - e[0], q[1] - e[1], q[2] - e[2]};
        const float dist = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) * b.scale;
        if (dist > reach || dist < 0.01f) continue;
        const float up = (m[2] * v[0] + m[6] * v[1] + m[10] * v[2]);
        if (dist * dist - up * up > kAcross * kAcross) continue;
        const float c = (v[0] * d[0] + v[1] * d[1] + v[2] * d[2]) / std::sqrt(dd) / (dist / b.scale);
        // Si la mirada da en varios, el más cercano
        if (c > bestCos + 1e-4f || (c > bestCos - 1e-4f && dist < bestDist)) bestCos = std::max(bestCos, c), bestDist = dist, best = id;
    }
    return best;
}

uint32_t GameWorld::pickUsable(uint32_t flat, const float eye[3], const float dir[3]) {
    // Entre asientos, ordenadores y botones, el que tiene el centro más cerca de la mirada
    auto small = [&](uint32_t id, const RefState* s) {
        if (!s || s->actor) return false;
        const uint32_t t = s->baseType;
        return t == fourcc("TERM") || (t == fourcc("FURN") && !isBed(s->base)) || (t == fourcc("ACTI") && std::max({useBox(id).half[0], useBox(id).half[1], useBox(id).half[2]}) * useBox(id).scale < 40);
    };
    if (!small(flat, ref(flat))) return flat;
    const float across = std::hypot(dir[0], dir[1]), length = std::hypot(across, dir[2]);
    if (across <= 0) return flat;
    uint32_t best = flat;
    float bestCos = -1;
    for (uint32_t id : visiting_ ? visitUsables() : usables()) {
        const RefState* s = ref(id);
        if (!s || std::hypot(s->pos[0] - eye[0], s->pos[1] - eye[1]) > 110 || !small(id, s)) continue;
        const UseBox& b = useBox(id);
        float m[16], v[3];
        refMatrix(s->pos, s->rot, b.scale, m);
        for (int i = 0; i < 3; ++i) v[i] = m[12 + i] - eye[i] + (b.half[0] < 0 ? 0 : m[i] * b.mid[0] + m[4 + i] * b.mid[1] + m[8 + i] * b.mid[2]);
        if (v[2] < -200 || v[2] > 60) continue;  // de otro piso
        const float flatWay = std::hypot(v[0], v[1]), way = std::hypot(flatWay, v[2]);
        if (way < 0.01f || (flatWay > 1 && (v[0] * dir[0] + v[1] * dir[1]) / flatWay / across < std::cos(0.5f))) continue;
        const float c = (v[0] * dir[0] + v[1] * dir[1] + v[2] * dir[2]) / way / length;
        if (c > bestCos) bestCos = c, best = id;
    }
    return best;
}

std::string GameWorld::grabText(uint32_t id) {
    const std::string what = refName(id);
    return what.empty() ? "Grab" : "Grab " + what;
}

bool GameWorld::grabOnly(uint32_t id) {
    const RefState* s = ref(id);
    return s && s->baseType == fourcc("ACTI") && s->script && rt_.scriptBlockEmpty(s->script, kBlockOnActivate) &&
           (rt_.scriptHasBlock(s->script, kBlockOnGrab) || rt_.scriptHasBlock(s->script, kBlockOnRelease));
}

std::vector<uint32_t> GameWorld::grabCandidates() {
    std::vector<uint32_t> out;
    for (uint32_t id : hereRefs_) {
        const RefState* s = ref(id);
        if (s && s->enabled && here(*s) && !s->actor && !s->trigger && (s->baseType == fourcc("ACTI") || isItem(id))) out.push_back(id);
    }
    return out;
}

bool GameWorld::pushable(uint32_t id) {
    const RefState* s = ref(id);
    return s && s->enabled && here(*s) && !s->actor && !s->trigger &&
           (s->baseType == fourcc("MSTT") || s->baseType == fourcc("ACTI") || isItem(id));
}

std::vector<uint32_t> GameWorld::pushCandidates() {
    std::vector<uint32_t> out;
    for (uint32_t id : hereRefs_)
        if (pushable(id)) out.push_back(id);
    return out;
}

void GameWorld::leftAt(uint32_t id, const float pos[3], const float rot[3]) {
    RefState* s = ref(id);
    if (!s) return;
    std::memcpy(s->pos, pos, sizeof(s->pos));
    std::memcpy(s->rot, rot, sizeof(s->rot));
}

std::vector<uint32_t> GameWorld::triggers() const {
    std::vector<uint32_t> out;
    for (uint32_t id : scripted_) {
        auto it = refs_.find(id);
        if (it != refs_.end() && it->second.trigger && here(it->second)) out.push_back(id);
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
float GameWorld::bodyRadius(uint32_t base) {
    auto it = bodyRadius_.find(base);
    if (it != bodyRadius_.end()) return it->second;
    float r = 16;
    const Record* b = esm_.byFormId(base);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (b && b->type == fourcc("CREA") && esm_.subRecords(*b, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("OBND") && s.size >= 12) {
                auto i16 = [&](int i) { return float(int16_t(s.data[i * 2] | (s.data[i * 2 + 1] << 8))); };
                r = std::max(r, std::min(i16(3) - i16(0), i16(4) - i16(1)) / 2);
            }
    return bodyRadius_[base] = r;
}

bool GameWorld::doorBounds(uint32_t base, std::array<float, 4>& out) {
    auto it = doorBounds_.find(base);
    if (it == doorBounds_.end()) {
        std::array<float, 4> v{0, 0, 0, 0};
        const Record* b = esm_.byFormId(base);
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (b && esm_.subRecords(*b, subs, scratch))
            for (const SubRecord& s : subs)
                if (s.type == fourcc("OBND") && s.size >= 12) {
                    auto i16 = [&](int i) { return float(int16_t(s.data[i * 2] | (s.data[i * 2 + 1] << 8))); };
                    v = {i16(0), i16(1), i16(3), i16(4)};
                }
        it = doorBounds_.emplace(base, v).first;
    }
    out = it->second;
    return out[2] > out[0] && out[3] > out[1];
}

void GameWorld::runTriggers() {
    const RefState& p = player();
    // Basta con que lo toque el cuerpo, como a los demás: los de la foto del cumpleaños miden 26 x 45 unidades
    const float body = bodyRadius(p.base) * scale_;
    std::vector<uint32_t> list = scripted_;
    for (uint32_t id : list) {
        RefState* s = ref(id);
        if (!s || !s->trigger || !here(*s)) continue;
        bool inside = false;
        if (s->enabled) {
            float dx = p.pos[0] - s->pos[0], dy = p.pos[1] - s->pos[1];
            float c = std::cos(s->rot[2]), sn = std::sin(s->rot[2]);
            float lx = c * dx - sn * dy - s->boxMid[0], ly = sn * dx + c * dy - s->boxMid[1];
            for (float h : {10.0f, 60.0f * scale_}) {
                float lz = p.pos[2] + h - s->pos[2] - s->boxMid[2];
                if (std::fabs(lx) <= s->box[0] + body && std::fabs(ly) <= s->box[1] + body && std::fabs(lz) <= s->box[2]) inside = true;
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
    // Los demás personajes también los pisan: Liberty Prime abre así las barreras, y las trampas saltan con cualquiera
    // (sus guiones miran a quien las toca, y algunos solo al jugador)
    for (uint32_t id : list) {
        RefState* s = ref(id);
        if (!s || !s->trigger || !here(*s) || !s->script) continue;
        if (!rt_.scriptHasBlock(s->script, kBlockOnTriggerEnter) && !rt_.scriptHasBlock(s->script, kBlockOnTriggerLeave) &&
            !rt_.scriptHasBlock(s->script, kBlockOnTrigger))
            continue;
        const std::set<uint32_t> was = x_.inTrigger.count(id) ? x_.inTrigger[id] : std::set<uint32_t>{};
        std::set<uint32_t> now;
        if (s->enabled) {
            const float c = std::cos(s->rot[2]), sn = std::sin(s->rot[2]);
            for (uint32_t who : actors_) {
                RefState* a = ref(who);
                if (!a || !a->enabled || hooks_.combat->isDead(who)) continue;
                const float dx = a->pos[0] - s->pos[0], dy = a->pos[1] - s->pos[1], dz = a->pos[2] - s->pos[2] - s->boxMid[2];
                const float wide = bodyRadius(a->base);  // basta con que lo toque el cuerpo
                if (std::fabs(c * dx - sn * dy - s->boxMid[0]) > s->box[0] + wide || std::fabs(sn * dx + c * dy - s->boxMid[1]) > s->box[1] + wide)
                    continue;
                if (dz > s->box[2] || dz + 100 < -s->box[2]) continue;  // de los pies a la altura del pecho
                now.insert(who);
            }
            // Y las cosas, cuando acaba la animación que las mueve, si el guion las nombra: la lámpara que cae en MQ04
            for (const auto& [what, until] : animUntil_) {
                const RefState* o = time_ >= until ? ref(what) : nullptr;
                if (!o || o->actor || !o->enabled || !here(*o) || !rt_.scriptBlockNames(s->script, kBlockOnTriggerEnter, what))
                    continue;
                const float dx = o->pos[0] - s->pos[0], dy = o->pos[1] - s->pos[1], dz = o->pos[2] - s->pos[2] - s->boxMid[2];
                if (std::fabs(c * dx - sn * dy - s->boxMid[0]) <= s->box[0] && std::fabs(sn * dx + c * dy - s->boxMid[1]) <= s->box[1] &&
                    std::fabs(dz) <= s->box[2])
                    now.insert(what);
            }
        }
        if (now.empty() && was.empty()) continue;
        if (now.empty()) x_.inTrigger.erase(id);
        else x_.inTrigger[id] = now;
        const uint32_t script = s->script;
        for (uint32_t who : now) {
            if (!was.count(who)) rt_.runObjectScript(id, script, kBlockOnTriggerEnter, who);
            rt_.runObjectScript(id, script, kBlockOnTrigger, who);
        }
        for (uint32_t who : was)
            if (!now.count(who)) rt_.runObjectScript(id, script, kBlockOnTriggerLeave, who);
    }
}

// ---------------------------------------------------------------- paquetes de IA
//
// Lo mínimo para la coreografía del Refugio: cada personaje sigue el primer paquete de su lista (PKID) cuyas
// condiciones se cumplen (o el que le ha puesto AddScriptPackage). No hay malla de navegación: se anda en línea
// recta. Por tipos (PKDT):
//   - buscar (0), comer (3), viajar (6): ir al sitio (PLDT referencia) o al objetivo (PTDT referencia); si es un
//     mueble, sentarse. Al llegar, en buscar/viajar/escoltar, guion POEA y OnPackageDone.
//   - seguir (1) / acompañar (7): ir detrás del objetivo, sin acabar nunca.
//   - escoltar (2): ir al sitio esperando al jugador si se queda atrás.
//   - diálogo (15): acercarse al objetivo (o quedarse en su sitio si lo tiene) y, cerca, decirle el tema (PKDD;
//     sin tema, GREETING al jugador y HELLO a los demás). Si el objetivo es el jugador, empieza una conversación con menú. Al acabar, POEA.
//   - vagar (5), sandbox (12), patrulla (13), vigilar (14): ir al sitio si está lejos y quedarse.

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
    std::string* nextIdle = &p.idleBegin;  // y su animación (INAM)
    uint32_t* nextTopic = nullptr;         // y su frase (TNAM)
    bool firstLoc = true;
    for (size_t i = 0; i < subs.size();) {
        const SubRecord& s = subs[i];
        if (s.type == fourcc("PKDT") && s.size >= 5) {
            p.type = s.data[4];
            p.flags = rd32(s.data);
            if (s.size >= 8) p.behavior = uint16_t(s.data[6] | s.data[7] << 8);
            if (s.size >= 10) p.cannot = uint16_t(s.data[8] | s.data[9] << 8);
        } else if (s.type == fourcc("PLDT") && s.size >= 12 && firstLoc) {
            p.locType = int32_t(rd32(s.data));
            p.locRef = rd32(s.data + 4);
            p.radius = float(int32_t(rd32(s.data + 8)));
            firstLoc = false;
        } else if (s.type == fourcc("PLD2") && s.size >= 12 && p.talkType < 0) {
            p.talkType = int32_t(rd32(s.data));
            p.talkRef = rd32(s.data + 4);
            p.talkRadius = float(int32_t(rd32(s.data + 8)));
        } else if (s.type == fourcc("PTDT") && s.size >= 12) {
            p.targetType = int32_t(rd32(s.data));
            p.target = rd32(s.data + 4);
            p.targetDist = float(int32_t(rd32(s.data + 8)));
        } else if (s.type == fourcc("PTD2") && s.size >= 8) {
            if (rd32(s.data) == 0) p.target2 = rd32(s.data + 4);
        } else if (s.type == fourcc("PSDT") && s.size >= 8) {
            p.month = int8_t(s.data[0]);
            p.weekDay = int8_t(s.data[1]);
            p.date = s.data[2];
            p.startHour = int8_t(s.data[3]);
            p.duration = int32_t(rd32(s.data + 4));
        } else if (s.type == fourcc("INAM") && s.size >= 4) {
            if (uint32_t idle = rd32(s.data)) *nextIdle = name(idle);
        } else if (s.type == fourcc("IDLA")) {
            for (size_t k = 0; k + 4 <= s.size; k += 4)
                if (uint32_t idle = rd32(s.data + k)) p.idles.push_back(name(idle));
        } else if (s.type == fourcc("IDLT") && s.size >= 4) {
            std::memcpy(&p.idleEvery, s.data, 4);
        } else if (s.type == fourcc("IDLF") && s.size >= 1) {
            p.idleFlags = s.data[0];
        } else if (s.type == fourcc("PKPT") && s.size >= 1) {
            p.repeats = s.data[0] != 0;
        } else if (s.type == fourcc("PKDD") && s.size >= 8) {
            p.topic = rd32(s.data + 4);
        } else if (s.type == fourcc("CTDA")) {
            Condition c;
            if (readCondition(s, c)) p.conditions.push_back(c);
        } else if (s.type == fourcc("POBA")) next = &p.begin, nextIdle = &p.idleBegin, nextTopic = &p.topicBegin;
        else if (s.type == fourcc("POEA")) next = &p.end, nextIdle = &p.idleEnd, nextTopic = &p.topicEnd;
        else if (s.type == fourcc("POCA")) next = &p.change, nextIdle = &p.idleChange, nextTopic = &p.topicChange;
        else if (s.type == fourcc("TNAM") && s.size >= 4 && nextTopic) *nextTopic = rd32(s.data);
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

// ¿Está en una charla entre personajes que empezó un paquete de diálogo, suyo o del otro?
bool GameWorld::inScene(uint32_t actor) {
    auto owner = [&](uint32_t who) {
        RefState* s = ref(who);
        return s && s->talkPackage && s->talkPackage == s->current && !s->packageDone;
    };
    for (const std::vector<Talk>* list : {&talks_, &paused_})
        for (const Talk& t : *list)
            if (t.target && t.target != QuestRuntime::kPlayerRef && (t.speaker == actor || t.target == actor) &&
                (owner(t.speaker) || owner(t.target)))
                return true;
    return false;
}

bool GameWorld::playerInConversation(uint32_t but) const {
    for (const Talk& t : talks_)
        if (t.speaker != but && (t.target == QuestRuntime::kPlayerRef || t.speaker == QuestRuntime::kPlayerRef)) return true;
    return conversation_ && conversation_ != but && menuOpen();
}

// La animación de un paquete que empieza; si no trae, la que el anterior deja al cambiar
void GameWorld::startPackageIdle(uint32_t actor, const Package* old, const Package* now) {
    idleRuns_.erase(actor);
    std::string idle = now && !now->idleBegin.empty() ? now->idleBegin : old ? old->idleChange : std::string();
    // Con una de las suyas en marcha, la quita (las que se repiten no acaban solas)
    if (!idle.empty()) gesture(actor, idle, true);
    else if (old && (!old->idleBegin.empty() || !old->idles.empty())) gesture(actor, "");
}

// Animaciones que un personaje hace mientras dura su paquete, ya en su sitio
void GameWorld::runIdles(uint32_t id, const Package& p, float dt) {
    if (p.idles.empty()) return;
    IdleRun& r = idleRuns_[id];
    if (r.pack != p.id) {
        r = IdleRun();
        r.pack = p.id;
        if (p.idles.front() == p.idleBegin) r.done = p.idles.size() == 1;  // ya la ha puesto startPackageIdle
    }
    if (r.done || (r.left -= dt) > 0) return;
    for (const Talk& t : talks_)
        if (t.speaker == id || t.target == id) return;  // no se pone a otra cosa en mitad de una frase
    size_t i = p.idleFlags & 1 ? r.next % p.idles.size() : size_t(std::rand()) % p.idles.size();
    float d = gesture(id, p.idles[i]);
    r.left = (d > 0 ? d : 5.0f) + p.idleEvery;
    if (++r.next >= p.idles.size() && (p.idleFlags & 4)) r.done = true;
}

// A quién sigue con la cabeza (Look), o 0 si a nadie o si ahora no puede
uint32_t GameWorld::lookingAt(uint32_t actor) {
    auto it = looking_.find(actor);
    if (it == looking_.end()) return 0;
    const uint32_t who = it->second;
    const RefState *a = ref(actor), *o = ref(who);
    if (!a || !o || a->creature || !a->enabled || !o->enabled || !sameSpace(*a, *o)) return 0;
    if (hooks_.combat->isDead(actor) || hooks_.combat->isInCombat(actor) || isUnconscious(actor)) return 0;
    return who;
}

// El punto al que mira con la cabeza: los ojos del jugador (donde los tenga de verdad) o la cara del otro
bool GameWorld::lookPoint(uint32_t actor, const float playerEye[3], float out[3]) {
    const uint32_t who = lookingAt(actor);
    if (!who) return false;
    if (who == QuestRuntime::kPlayerRef) {
        std::memcpy(out, playerEye, sizeof(float) * 3);
        return true;
    }
    const RefState* o = ref(who);
    std::memcpy(out, o->pos, sizeof(float) * 3);
    out[2] += (o->child ? 85.0f : 112.0f) - (o->sittingOn ? 35.0f : 0.0f);
    return true;
}

// ¿Paquete de charla con otro personaje?
bool GameWorld::chatPackage(uint32_t pack) {
    const Package* p = package(pack);
    return p && p->type == kPackDialogue && p->target && p->target != QuestRuntime::kPlayerRef;
}

// periodic: la revisión de cada poco, no la que pide un guion
void GameWorld::evaluatePackage(uint32_t actor, bool periodic) {
    RefState* a = ref(actor);
    if (actor == QuestRuntime::kPlayerRef && a) {
        // El jugador no sigue paquetes, pero los de CG00 llevan su animación: la cámara del recién nacido
        if (a->current == a->package) return;
        const Package* old = package(a->current);
        a->current = a->package;
        startPackageIdle(actor, old, package(a->current));
        return;
    }
    if (!a || !a->actor || hooks_.combat->isDead(actor)) return;  // un muerto no cambia de paquete, ni con EVP
    // En mitad de la charla de su paquete: no cambia hasta que se acabe, aunque sus condiciones ya no se cumplan
    if (inScene(actor)) return;
    // El original revisa los paquetes cada 20 s, y aquí cada segundo: quien acaba una charla y vuelve a lo suyo no
    // empieza otra hasta entonces. Si no, los que se turnan entre charlar y estar sentados no callaban nunca.
    const auto rest = chatRest_.find(actor);
    const bool resting = periodic && rest != chatRest_.end() && time_ < rest->second;
    uint32_t pick = a->package;
    // Un viaje que tiene que llegar (0x02) o acabar (0x04) no se deja a medias en los repasos, aunque sus condiciones ya no
    // se cumplan: el de Hannibal a su monumento solo vale junto a la salida. Si se lo pide un guion, sí se mira.
    // Tampoco el de usar un mueble (8), hasta acabar de colocarse en él: el del segundo conducto de Sally en Zeta solo vale
    // durante un paso del guion, y desde ahí la misión espera a que esté entrando.
    // Al que han quitado y vuelto a poner (Ashur, al salir de su palacio) ya no le vale el viaje de antes.
    if (const Package* now = periodic && !pick && !a->packageDone ? package(a->current) : nullptr;
        now && !a->back && (now->type == kPackTravel || (now->type == kPackUseItemAt && (a->arrivedAt != a->current || sitState(actor, false) == 2))) &&
        (now->flags & 0x06) &&
        std::find(a->packages.begin(), a->packages.end(), a->current) != a->packages.end()) {
        packageDoors(actor, now, now);
        return;
    }
    a->back = false;
    if (!pick)
        for (uint32_t pid : a->packages) {
            const Package* p = package(pid);
            if (!p) continue;
            bool ok = scheduleOk(*p) && packageConditions(actor, *p);
            // "Una vez al día" (0x400) ya hecho: se salta mientras sus condiciones se sigan cumpliendo
            if (ok && (p->flags & 0x400) && a->donePackages.count(pid)) continue;
            if (!ok) a->donePackages.erase(pid);
            if (ok && resting && pid != a->current && chatPackage(pid)) continue;
            if (ok) {
                pick = pid;
                break;
            }
        }
    if (pick != a->current && staysForPlayer(actor, pick)) pick = a->current;
    if (pick == a->current) {
        if (const Package* p = package(pick)) packageDoors(actor, p, p);
        return;
    }
    uint32_t old = a->current;
    if (chatPackage(old) && !chatPackage(pick)) chatRest_[actor] = time_ + kChatRest;
    a->current = pick;
    a->furnitureGoal = 0;
    a->packageDone = false;
    a->packageTalked = a->atTalkSpot = false;
    if (const Package* np = package(pick); np && (np->locType == 2 || np->locType < 0)) startSpot_[actor] = spotNow(*a);
    if (a->sittingOn) {
        // Se levanta, salvo que el paquete nuevo sea en la misma silla (Butch en el cumpleaños pasa de "sentado" a
        // "habla con Wally" en su silla cada pocos segundos: se levantaba y se volvía a sentar en bucle). Si el
        // paquete nuevo lo lleva a otro sitio, se levanta al echar a andar.
        float goal[3];
        uint32_t goalRef = 0;
        const Package* np = package(pick);
        // De un paquete normal a otro en la misma silla, sí: Burke tiene que ponerse en pie para disparar a Simms.
        const bool chat = chatPackage(old) || chatPackage(pick);
        const bool sameSeat = chat && np && packageGoal(*a, *np, goal, goalRef) && goalRef == a->sittingOn;
        a = ref(actor);
        if (!sameSeat) requestStand(*a);
        else a->sitLeave = false;
    }
    packageDoors(actor, package(old), package(pick));
    log("  " + name(actor) + ": paquete " + (pick ? name(pick) : std::string("ninguno")));
    if (const Package* op = package(old)) {
        rt_.runResultScript(op->change, actor, name(old) + " (al cambiar)");
        packageLine(actor, op->topicChange);
    }
    if (RefState* b = ref(actor); old && b && b->script) rt_.runObjectScript(actor, b->script, kBlockOnPackageChange, 0, old);
    a = ref(actor);
    if (!here(*a)) away_.insert(actor), awayFor_[actor] = 0;
    dropSpot(actor);
    roam_.erase(actor);
    goBack_.erase(actor);
    if (const Package* p = package(pick)) {
        if (here(*a)) startPackageIdle(actor, package(old), p);
        rt_.runResultScript(p->begin, actor, name(pick) + " (al empezar)");
        packageLine(actor, p->topicBegin);
        if (RefState* b = ref(actor); b && b->script) rt_.runObjectScript(actor, b->script, kBlockOnPackageStart, 0, pick);
    }
}

// Adónde va un personaje con su paquete. false: se queda donde está.
NavWorld& GameWorld::nav() {
    if (!nav_) {
        nav_ = std::make_unique<NavWorld>(esm_);
        nav_->waterOf = [this](uint32_t cell, const float p[3]) { return cellWater(cell, p); };
    }
    return *nav_;
}

float GameWorld::cellWater(uint32_t cell, const float p[3]) {
    if (const uint32_t world = worldOfCell(cell)) {
        auto ws = worldspace(world);
        const Worldspace::CellInfo* ci = ws ? ws->cell(cellCoord(p[0]), cellCoord(p[1])) : nullptr;
        return ci && ci->hasWater ? ci->waterHeight : NavMesh::kDry;
    }
    const Record* c = esm_.byFormId(cell);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    bool has = false;
    float h = NavMesh::kDry;
    if (c && esm_.subRecords(*c, subs, scratch))
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("DATA") && s.size >= 1) has = (s.data[0] & 0x02) != 0;
            else if (s.type == fourcc("XCLW") && s.size >= 4) std::memcpy(&h, s.data, 4);
        }
    return has && std::fabs(h) < 1e30f ? h : NavMesh::kDry;
}

// Celdas en las que buscar la malla de un punto: la interior, o la del punto y sus vecinas
std::vector<uint32_t> GameWorld::navCells(uint32_t world, uint32_t cell, const float p[3]) {
    if (!world) return {cell};
    std::vector<uint32_t> out;
    if (auto ws = worldspace(world))
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                if (const Worldspace::CellInfo* ci = ws->cell(cellCoord(p[0]) + x, cellCoord(p[1]) + y); ci && ci->cell)
                    out.push_back(ci->cell->formId);
    return out;
}

bool GameWorld::plan(uint32_t id, Walker& w, const float from[3], const float goal[3]) {
    float gx = goal[0] - w.goal[0], gy = goal[1] - w.goal[1], gz = goal[2] - w.goal[2];
    const bool moved = gx * gx + gy * gy + gz * gz > 48 * 48;
    if (w.planned && (!moved || w.retry > 0)) return w.found;
    if (plansLeft_ <= 0) return w.found;
    --plansLeft_;
    const RefState* a = ref(id);
    w.planned = true;
    w.retry = 0.7f;
    std::memcpy(w.goal, goal, sizeof(w.goal));
    w.next = 0;
    w.found = w.complete = w.shore = w.sunkGoal = false;
    if (!a) return false;
    NavWorld::Spot s = nav().locate(navCells(a->world, a->cell, from), from, 250);
    NavWorld::Spot e = nav().locate(navCells(a->world, a->cell, goal), goal, 500);
    if (!s || !e) return false;
    // Las puertas cerradas con llave se evitan si hay otro camino
    std::vector<const RefState*> locked;
    for (uint32_t d : doors_)
        if (const RefState* r = ref(d); r && r->enabled && r->locked && !r->open) locked.push_back(r);
    auto penalty = [&locked](const NavPoint& p) {
        for (const RefState* r : locked) {
            float x = r->pos[0] - p[0], y = r->pos[1] - p[1];
            if (x * x + y * y < 70 * 70 && std::fabs(r->pos[2] - p[2]) < 100) return 4000.0f;
        }
        return 0.0f;
    };
    const float wade = hooks_.combat ? hooks_.combat->wade(id) : 0;
    w.found = nav().path(s, e, w.pts, w.complete, 12000, locked.empty() ? std::function<float(const NavPoint&)>() : penalty, wade, &w.shore);
    if (w.shore) {  // no sabe nadar y no hay otro camino: ha mirado toda su orilla, que cuesta. No tan a menudo
        w.retry = 3;
        w.sunkGoal = e.mesh->water - e.p[2] > wade;
    }
    // Lo que lleva parado solo se olvida si el camino nuevo llega o le acerca de verdad. Antes se olvidaba siempre, y como
    // se recalcula a los 4 s nunca pasaba de ahí: Crimson se quedaba en su balcón sin bajar a hablar con Forty (MQ07)
    const auto off = [&](const float* p) { return std::hypot(p[0] - goal[0], p[1] - goal[1], p[2] - goal[2]); };
    if (w.complete || (w.found && !w.pts.empty() && off(w.pts.back().data()) < off(from) - 100)) w.waited = 0;
    return w.found;
}

// Si lo que le queda de camino, en los próximos pasos, pasa por el hueco de la puerta. Tenerla al lado no basta: Beatrice
// aparece en el cumpleaños pegada a la de la Clínica, cerrada con llave y sin nada detrás, y al echar a andar la abría.
bool GameWorld::pathCrosses(const Walker& w, const RefState& a, const RefState& door) {
    std::array<float, 4> b;
    if (!doorBounds(door.base, b)) return true;  // sin medidas: como si la cruzara
    constexpr float kAhead = 90, kMargin = 10;
    const float c = std::cos(door.rot[2]), sn = std::sin(door.rot[2]);
    const float lo[2] = {b[0] - kMargin, b[1] - kMargin}, hi[2] = {b[2] + kMargin, b[3] + kMargin};
    float from[2] = {a.pos[0], a.pos[1]}, left = kAhead;
    // Tramo desde from hasta (x, y), recortado a lo que queda por mirar, contra el hueco
    auto crosses = [&](float x, float y) {
        float dx = x - from[0], dy = y - from[1];
        const float len = std::hypot(dx, dy);
        if (len > left) dx *= left / len, dy *= left / len;
        const float ox = from[0] - door.pos[0], oy = from[1] - door.pos[1];
        const float o[2] = {c * ox - sn * oy, sn * ox + c * oy}, d[2] = {c * dx - sn * dy, sn * dx + c * dy};
        float t0 = 0, t1 = 1;
        for (int i = 0; i < 2; ++i) {
            if (std::fabs(d[i]) < 1e-4f) {
                if (o[i] < lo[i] || o[i] > hi[i]) t1 = -1;
                continue;
            }
            const float p = (lo[i] - o[i]) / d[i], q = (hi[i] - o[i]) / d[i];
            t0 = std::max(t0, std::min(p, q));
            t1 = std::min(t1, std::max(p, q));
        }
        left -= len;
        from[0] = x, from[1] = y;
        return t0 <= t1;
    };
    if (w.found)
        for (size_t i = w.next; i < w.pts.size() && left > 0; ++i)
            if (crosses(w.pts[i][0], w.pts[i][1])) return true;
    // Sin malla, o con un camino que se corta antes de llegar (a veces, en la propia puerta): derecho al destino
    return left > 0 && !(w.found && w.complete) && crosses(w.goal[0], w.goal[1]);
}

// Las puertas que se encuentra al andar las abre
void GameWorld::openDoorsAhead(const RefState& a) {
    auto it = walkers_.find(a.ref);
    if (it == walkers_.end()) return;
    for (uint32_t d : doors_) {
        RefState* r = ref(d);
        if (!r || r->open || !r->enabled || r->inaccessible) continue;
        float x = r->pos[0] - a.pos[0], y = r->pos[1] - a.pos[1], z = r->pos[2] - a.pos[2];
        // Desde el gozne o el centro hasta el final del camino que se mira
        if (x * x + y * y >= 220 * 220 || std::fabs(z) >= 110 || !pathCrosses(it->second, a, *r)) continue;
        if (!hasActivate(d)) {
            setOpen(d, true);
        } else if (!activating_.count(d)) {
            // Con guion decide él según quién la abre (la del comedor del cumpleaños solo deja al Supervisor: si la
            // abría cualquiera, el jugador podía salir a un pasillo que acaba en el vacío)
            activating_.insert(d);
            rt_.runObjectScript(d, r->script, kBlockOnActivate, a.ref);
            activating_.erase(d);
        }
    }
}

void GameWorld::stopWalking(uint32_t id) {
    auto it = walkers_.find(id);
    if (it == walkers_.end()) return;
    if (it->second.speed > 0) hooks_.combat->walking(id, 0);
    walkers_.erase(it);
}

float GameWorld::apart(const RefState& a, const RefState& b) {
    auto half = [&](const RefState& s) { return s.creature ? std::clamp(bodyRadius(s.base), 12.0f, 60.0f) : 17.0f; };
    return half(a) + half(b);
}

bool GameWorld::inTheWay(const RefState& a, uint32_t other) {
    const RefState* o = other == a.ref ? nullptr : ref(other);
    return o && o->enabled && here(*o) && !o->sittingOn && std::fabs(o->pos[2] - a.pos[2]) < 60 && !hooks_.combat->isDead(other) &&
           !hooks_.combat->knockedState(other);
}

// Los caminos de cada uno no saben de los demás: quien se cruza con otro se aparta de lado sin dejar de andar, y de frente
// los dos a su derecha. Nunca se sale de la malla ni pierde de vista su siguiente punto; si no cabe, pasa como antes.
void GameWorld::stepAside(RefState& a, const Walker& w, float yaw, float speed, float dt) {
    const float fx = std::sin(yaw), fy = std::cos(yaw);
    float shift = 0;
    auto mind = [&](uint32_t id) {
        if (!inTheWay(a, id)) return;
        const RefState& o = *ref(id);
        const float dx = o.pos[0] - a.pos[0], dy = o.pos[1] - a.pos[1], room = apart(a, o);
        const float ahead = dx * fx + dy * fy, right = dx * fy - dy * fx;
        if (ahead < -room * 0.5f || ahead > room + 50 || std::fabs(right) >= room) return;
        const float want = room - std::fabs(right);
        if (want > std::fabs(shift)) shift = right > 4 ? -want : want;
    };
    for (uint32_t id : actors_)
        if (id != QuestRuntime::kPlayerRef) mind(id);
    mind(QuestRuntime::kPlayerRef);
    if (std::fabs(shift) < 0.5f || w.next >= w.pts.size()) return;
    const float step = std::clamp(shift, -0.7f * speed * dt, 0.7f * speed * dt);
    float to[3] = {a.pos[0] + fy * step, a.pos[1] - fx * step, a.pos[2]};
    const std::vector<uint32_t> cells = navCells(a.world, a.cell, to);
    const NavWorld::Spot s = nav().locate(cells, to, 40);
    if (!s || std::hypot(s.p[0] - to[0], s.p[1] - to[1]) > 1) return;
    const NavPoint& next = w.pts[w.next];
    const float far = std::hypot(next[0] - to[0], next[1] - to[1]);
    for (float d = 30; d < std::min(far, 121.0f); d += 30) {
        const float k = d / far, q[3] = {to[0] + (next[0] - to[0]) * k, to[1] + (next[1] - to[1]) * k, s.p[2] + (next[2] - s.p[2]) * k};
        const NavWorld::Spot on = nav().locate(cells, q, 60);
        if (!on || std::hypot(on.p[0] - q[0], on.p[1] - q[1]) > 3) return;
    }
    for (size_t i = 0; i < 2; ++i) a.pos[i] = to[i];
    a.pos[2] = s.p[2];
}

bool GameWorld::placeTaken(const RefState& a, const float goal[3]) {
    auto there = [&](uint32_t id) {
        if (!inTheWay(a, id)) return false;
        const RefState& o = *ref(id);
        const auto w = walkers_.find(id);
        const float room = apart(a, o);
        return (w == walkers_.end() || w->second.speed <= 0) && std::hypot(o.pos[0] - goal[0], o.pos[1] - goal[1]) < room &&
               std::hypot(o.pos[0] - a.pos[0], o.pos[1] - a.pos[1]) < room + 4;
    };
    return there(QuestRuntime::kPlayerRef) || std::any_of(actors_.begin(), actors_.end(), there);
}

float GameWorld::walkStep(RefState& a, const float goal[3], float arrive, float speed, float dt) {
    const uint32_t id = a.ref;
    Walker& w = walkers_[id];
    w.retry -= dt;
    const bool onMesh = plan(id, w, a.pos, goal);
    if (!w.planned) return 1e9f;  // le toca en otro paso
    auto flat = [](const float* p, const float* q) { return std::hypot(p[0] - q[0], p[1] - q[1]); };
    float left = speed * dt, yaw = a.rot[2];
    if (!onMesh) {
        // Sin malla: en línea recta, como último recurso
        float d = flat(goal, a.pos);
        if (d > 1) {
            float s = std::min(left, d);
            yaw = std::atan2(goal[0] - a.pos[0], goal[1] - a.pos[1]);
            const float ahead[3] = {a.pos[0] + (goal[0] - a.pos[0]) * s / d, a.pos[1] + (goal[1] - a.pos[1]) * s / d, a.pos[2]};
            if (hooks_.combat->sinks(id, ahead)) {  // agua honda, y no sabe nadar: en la orilla se queda
                w.waited += dt;
                if (w.speed > 0) hooks_.combat->walking(id, w.speed = 0);
                if (w.retry <= -4) w.planned = false;
                return 1e9f;
            }
            a.pos[2] += (goal[2] - a.pos[2]) * s / d;
            a.pos[0] += (goal[0] - a.pos[0]) * s / d;
            a.pos[1] += (goal[1] - a.pos[1]) * s / d;
        }
        left = 0;
    } else {
        while (left > 0 && w.next < w.pts.size()) {
            const NavPoint& p = w.pts[w.next];
            float d = flat(p.data(), a.pos);
            if (d < 1) {
                a.pos[2] = p[2];
                ++w.next;
                continue;
            }
            float s = std::min(left, d);
            yaw = std::atan2(p[0] - a.pos[0], p[1] - a.pos[1]);
            a.pos[2] += (p[2] - a.pos[2]) * s / d;
            a.pos[0] += (p[0] - a.pos[0]) * s / d;
            a.pos[1] += (p[1] - a.pos[1]) * s / d;
            left -= s;
        }
        // A sentarse hay que llegar a la marca justa: ahí ya no se aparta
        if (arrive > 2 || flat(a.pos, goal) > 80) stepAside(a, w, yaw, speed, dt);
    }
    // Gira hacia donde anda, sin saltos
    float turn = std::remainder(yaw - a.rot[2], 6.2831853f);
    a.rot[2] += std::clamp(turn, -6.0f * dt, 6.0f * dt);
    float rest = 0;
    if (onMesh) {
        const float* q = a.pos;
        for (size_t i = w.next; i < w.pts.size(); ++i) {
            rest += flat(q, w.pts[i].data());
            q = w.pts[i].data();
        }
        rest = std::max(rest, flat(a.pos, goal) * (w.next < w.pts.size() ? 1.0f : 0.0f));
        if (w.next >= w.pts.size() && !w.complete) {
            // El camino no llega (una compuerta, un hueco): espera a que se abra y, si no, se le deja en el sitio
            w.waited += dt;
            if (w.speed > 0) hooks_.combat->walking(id, w.speed = 0);
            if (w.waited < 8 || w.sunkGoal) {
                if (w.waited > 4 && w.retry <= -4) w.planned = false;
                return 1e9f;
            }
            log("  " + name(id) + " no encuentra camino: aparece en su destino");
            std::memcpy(a.pos, goal, sizeof(a.pos));
            // El destino puede ser otro personaje sentado, o su silla: en el suelo más cercano, no encima. A sentarse sí va justo
            if (arrive > 2)
                if (const NavWorld::Spot s = nav().locate(navCells(a.world, a.cell, goal), goal, 250))
                    for (size_t i = 0; i < 3; ++i) a.pos[i] = s.p[i];
            rest = 0;
        }
    } else {
        rest = flat(a.pos, goal);
    }
    if (arrive > 2 && rest > arrive && rest < 100 && placeTaken(a, goal)) rest = 0;  // a su lado, no encima
    // En cada paso, no solo al cambiar de velocidad: si la escena se monta (o se vuelve a montar) con el personaje ya
    // andando, el aviso anterior se perdió y se deslizaba con la postura de reposo
    if (rest > arrive) {
        w.speed = speed;
        hooks_.combat->walking(id, speed);
    }
    float at[3], rot[3];
    std::memcpy(at, a.pos, sizeof(at));
    std::memcpy(rot, a.rot, sizeof(rot));
    openDoorsAhead(a);
    view_.moveRef(id, at, rot);
    return rest;
}

void GameWorld::passDoor(uint32_t id, uint32_t door) {
    RefState* a = ref(id);
    RefState* d = ref(door);
    if (!a || !d || !d->teleport) return;
    RefState* o = ref(d->teleport);
    if (!o) return;
    for (int i = 0; i < 3; ++i) a->pos[i] = d->teleportPos[i];
    a->rot[2] = d->teleportPos[5];
    setCell(*a, o->cell);
    a->arrivedAt = 0;
    stopWalking(id);
    log("  " + name(id) + " cruza " + name(door) + " hacia " + cellName(a->cell));
    if (here(*a)) view_.moveRef(id, a->pos, a->rot);
    else hideAway(id);
}

bool GameWorld::navStep(uint32_t id, const float from[3], const float to[3], float next[3]) {
    Walker& w = walkers_[id];
    w.retry -= stepDt_;  // en combate no pasa por walkStep: sin esto seguía para siempre el primer camino
    const bool found = plan(id, w, from, to);
    w.ashore = found && w.shore && (w.pts.empty() || std::hypot(w.pts.back()[0] - from[0], w.pts.back()[1] - from[1]) < 40);
    if (w.ashore) {
        std::memcpy(next, from, sizeof(float) * 3);
        return true;
    }
    if (!found || w.pts.empty()) return false;
    // Los que ya ha pasado
    while (w.next + 1 < w.pts.size() && std::hypot(w.pts[w.next][0] - from[0], w.pts[w.next][1] - from[1]) < 20) ++w.next;
    // Al final del camino ya no hay camino: derecho a por él. Antes seguía yendo a ese último punto, lo pasaba y volvía en cada
    // fotograma, temblando en el sitio, si la malla no llega hasta el blanco (un tablón, una roca) o si este ya se había ido
    if (w.next + 1 >= w.pts.size()) {
        const NavPoint& end = w.pts.back();
        const float left = std::hypot(end[0] - from[0], end[1] - from[1]);
        if (left < 20) w.next = w.pts.size();
        // El camino que se corta no acerca más de lo que ya está: que no vuelva a él cada vez que se recalcula
        else if (!w.complete && std::hypot(end[0] - to[0], end[1] - to[1]) > std::hypot(from[0] - to[0], from[1] - to[1]) - 20) return false;
    }
    if (w.next >= w.pts.size()) return false;
    for (size_t i = 0; i < 3; ++i) next[i] = w.pts[w.next][i];
    if (const RefState* a = ref(id)) openDoorsAhead(*a);
    return true;
}

// Los que dicen solo la celda (PLDT 1), sin marcador: basta con entrar en ella
uint32_t GameWorld::cellToReach(const RefState& a, const Package& p) {
    if (p.locType != 1 || !p.locRef || p.type == kPackFollow || p.type == kPackAccompany) return 0;
    const uint32_t world = worldOfCell(p.locRef), space = world ? world : p.locRef;
    return space == spaceOf(a) ? 0 : space;
}

bool GameWorld::inTalkPlace(const RefState& a, const Package& p) {
    const RefState* t = ref(p.target ? p.target : QuestRuntime::kPlayerRef);
    if (!t || !t->enabled || !sameSpace(*t, a)) return false;
    if (p.talkType == 1) return t->cell == p.talkRef;
    const float* c = p.talkType == 3 ? a.homePos : a.pos;
    if (p.talkType == 0) {
        const RefState* m = ref(p.talkRef);
        if (!m || !sameSpace(*m, *t)) return false;
        c = m->pos;
    }
    const float x = t->pos[0] - c[0], y = t->pos[1] - c[1], z = t->pos[2] - c[2];
    return x * x + y * y + z * z <= p.talkRadius * p.talkRadius;
}

bool GameWorld::packageGoal(RefState& a, const Package& p, float out[3], uint32_t& goalRef) {
    goalRef = 0;
    auto at = [&](uint32_t id) {
        RefState* m = ref(id);
        if (!m || m->ref == a.ref) return false;
        if (!sameSpace(*m, a)) {
            // Está en otra celda: se va por la puerta que lleva allí
            uint32_t d = doorBetween(spaceOf(a), spaceOf(*m), a.pos);
            m = ref(d);
            if (!m || !m->teleport) return false;
            id = d;
        }
        std::memcpy(out, m->pos, sizeof(m->pos));
        goalRef = id;
        return true;
    };
    // PLDT 6 usa la referencia enlazada del actor (XLKR), p. ej. los guardias de Zeta.
    if (p.locType == 6 && p.type != kPackFollow && p.type != kPackAccompany && p.type != kPackDialogue && a.linkedRef) return at(a.linkedRef);
    if (const uint32_t space = cellToReach(a, p)) {  // por la puerta que lleva allí
        const uint32_t d = doorBetween(spaceOf(a), space, a.pos);
        return d && ref(d)->teleport && at(d);
    }
    bool hasLoc = p.locType == 0 && p.locRef;
    bool hasTarget = p.targetType == 0 && p.target;
    switch (p.type) {
        case kPackFollow:
        case kPackAccompany:
            return hasTarget ? at(p.target) : p.targetType == 3 && a.linkedRef && at(a.linkedRef);
        case kPackDialogue:
            // Primero a su sitio; allí espera a que el otro entre donde dice el paquete, y entonces va a él, hasta tenerlo
            // cerca. Yendo derecho a él, Rothchild hablaba antes de llegar al mapa y MQ06 no seguía.
            if (p.talkRadius > 0 && hasTarget) {
                if (!a.atTalkSpot && hasLoc) {
                    const RefState* m = ref(p.locRef);
                    const float reach = std::max(p.radius, 24.0f) + 10;
                    if (m && sameSpace(*m, a)) {
                        const float x = m->pos[0] - a.pos[0], y = m->pos[1] - a.pos[1];
                        a.atTalkSpot = x * x + y * y <= reach * reach && std::fabs(m->pos[2] - a.pos[2]) < kOtherFloor;
                    }
                }
                if ((hasLoc && !a.atTalkSpot) || !inTalkPlace(a, p)) return hasLoc && at(p.locRef);
                const RefState* t = ref(p.target);
                const float x = t->pos[0] - a.pos[0], y = t->pos[1] - a.pos[1], z = t->pos[2] - a.pos[2], near = talkReach(p);
                return x * x + y * y + z * z > near * near && at(p.target);
            }
            if (hasLoc) return at(p.locRef);
            return hasTarget && at(p.target);
        default:
            // Buscar/usar un mueble por su base (PTDT 1) o por tipo (PTDT 2, 11 = muebles) cerca del sitio: el
            // libre más cercano (CG03: los alumnos se sientan en los pupitres de la clase)
            if (p.type == kPackFind)  // un objeto que se coge (Dogmeat: armas, munición, químicos, comida)
                if (uint32_t item = findItem(a, p)) {
                    fetching_[a.ref] = item;
                    return at(item);
                }
            if ((p.type == kPackFind || p.type == kPackUseItemAt) && (p.targetType == 1 || (p.targetType == 2 && p.target == 11))) {
                float c[3];
                std::memcpy(c, a.pos, sizeof(c));
                if (OwnSpot s; p.locType == 3 && packageSpot(a, p, s)) std::memcpy(c, s.pos, sizeof(c));
                if (hasLoc)
                    if (RefState* m = ref(p.locRef)) std::memcpy(c, m->pos, sizeof(c));
                float r = std::max(p.radius, 200.0f), best = 1e18f;
                uint32_t pick = 0;
                for (uint32_t id : hereRefs_) {
                    RefState* fp = ref(id);
                    if (!fp || fp->baseType != fourcc("FURN") || !fp->enabled || !sameSpace(*fp, a)) continue;
                    const RefState& f = *fp;
                    if (p.targetType == 1 && f.base != p.target) continue;
                    float dx = f.pos[0] - c[0], dy = f.pos[1] - c[1];
                    if (dx * dx + dy * dy > r * r || std::fabs(f.pos[2] - c[2]) > kOtherFloor) continue;
                    const int place = a.sittingOn == id ? a.sitPlace : freePlace(id, a.ref);
                    if (place < 0) continue;
                    float ex = f.pos[0] - a.pos[0], ey = f.pos[1] - a.pos[1], d = ex * ex + ey * ey;
                    if (a.sittingOn == id || a.furnitureGoal == id) d = -1;  // el que ya tiene
                    if (d >= best) continue;
                    SeatSpot spot;  // uno que no se alcance no vale
                    if (a.sittingOn != id && a.furnitureGoal != id && (!seatSpot(id, place, spot) || !reachable(a, id, spot))) continue;
                    best = d, pick = id;
                }
                if (pick) return at(pick);
            }
            if (p.type == kPackSleep)
                if (const uint32_t bed = bedFor(a, p)) return at(bed);
            if (hasLoc) return at(p.locRef);
            // A su sitio, o a donde estaba al empezar. Sin esto, el guardia con un puesto se iba hasta lo que vigila y quien se
            // apartaba de su sitio (una pelea, una charla) no volvía
            if (OwnSpot s; p.type != kPackFind && packageSpot(a, p, s)) {
                const uint32_t world = worldOfCell(s.cell), space = world ? world : s.cell;
                if (space != spaceOf(a)) {
                    const uint32_t d = doorBetween(spaceOf(a), space, a.pos);
                    return d && ref(d)->teleport && at(d);
                }
                std::memcpy(out, s.pos, sizeof(s.pos));
                return true;
            }
            if (hasTarget) return at(p.target);
            return false;
    }
}

bool GameWorld::packageConditions(uint32_t actor, const Package& p) {
    choosingPackage_ = true;
    const bool ok = evalConditions(p.conditions, actor, packageTarget(p), rt_);
    choosingPackage_ = false;
    return ok;
}

// La frase que un paquete dice al empezar, al acabar o al cambiar: algunas llevan el guion que mueve la misión
void GameWorld::packageLine(uint32_t actor, uint32_t topic) {
    const RefState* a = topic ? ref(actor) : nullptr;
    if (!a || !here(*a) || hooks_.combat->isDead(actor)) return;
    const Because why(*this, "paquete");
    say(actor, 0, topic);
}

void GameWorld::packageArrived(uint32_t id, const Package& p) {
    RefState* a = ref(id);
    if (!a) return;
    a->packageDone = true;
    uint32_t pid = a->current;
    if (a->package == pid) a->package = 0;  // los paquetes de guion se quitan al acabar
    if (p.flags & 0x400) {                  // una vez al día: hecho, y se mira el siguiente
        a->donePackages.insert(pid);
        a->evalTimer = 0;
    }
    if (!p.idleEnd.empty()) gesture(id, p.idleEnd, true);
    rt_.runResultScript(p.end, id, name(pid) + " (al acabar)");
    packageLine(id, p.topicEnd);
    if (RefState* b = ref(id); b && b->script) rt_.runObjectScript(id, b->script, kBlockOnPackageDone, 0, pid);
}

// El que ya había llegado a su sitio y se ha ido a pelear vuelve, como en el original (allí la pelea es otro paquete, y al
// acabarla el suyo empieza otra vez). Sin repetir lo que su paquete hace al acabar: hay misiones que cuentan con ello.
// false: ya está, o no hay por dónde.
bool GameWorld::comeBack(RefState& a, const Package& p, float dt) {
    float goal[3];
    uint32_t goalRef = 0;
    if (!packageGoal(a, p, goal, goalRef)) return false;
    const RefState* g = ref(goalRef);
    const float gait = p.flags & kPackAlwaysRun ? kRunSpeed : kWalkSpeed;
    if (g && g->baseType == fourcc("FURN") && !spotsOf(g->base).empty()) return goSit(a, goalRef, gait, dt, true) == SitGo::kGoing;
    const bool viaDoor = g && g->teleport && goalRef != p.locRef && goalRef != p.target;
    const float arrive = viaDoor ? 60.0f : std::max(p.radius, 24.0f), yaw = g ? g->rot[2] : a.rot[2];
    const bool facing = g && g->baseType == fourcc("STAT");
    if (std::hypot(goal[0] - a.pos[0], goal[1] - a.pos[1]) > arrive || std::fabs(goal[2] - a.pos[2]) > 110) {
        if (a.sittingOn) requestStand(a);
        else if (walkStep(a, goal, arrive, gait, dt) <= arrive) stopWalking(a.ref);
        return true;
    }
    if (viaDoor) {
        passDoor(a.ref, goalRef);
        return true;
    }
    if (OwnSpot s; !g && p.radius <= 20 && p.locType == 3 && packageSpot(a, p, s)) a.rot[2] = s.yaw;
    else if (facing) a.rot[2] = yaw;
    view_.moveRef(a.ref, a.pos, a.rot);
    return false;
}

void GameWorld::runPackages(float dt) {
    plansLeft_ = 3;
    stepDt_ = dt;
    std::vector<uint32_t> list = actors_;
    for (uint32_t id : list) {
        RefState* a = ref(id);
        const RefState& pl = player();
        if (!a || !a->enabled || !here(*a) || (a->packages.empty() && !a->package)) continue;
        if (hooks_.combat->isInCombat(id)) {  // el combate usa su camino (navStep)
            dropSpot(id);
            continue;
        }
        if (x_.noAi.count(id)) {  // SetActorsAI 0: quieto como esté, también a medio sentarse
            stopWalking(id);
            continue;
        }
        if (seatBusy(*a) && !hooks_.combat->isDead(id)) continue;  // hasta que acabe de sentarse o levantarse, nada más
        // En el suelo sin sentido tampoco: iba a su pupitre tumbado y se sentaba antes de volver en sí
        if (hooks_.combat->isDead(id) || hooks_.combat->isRestrained(id) || isUnconscious(id) || hooks_.combat->knockedState(id)) {
            stopWalking(id);
            continue;
        }
        a->evalTimer -= dt;
        if (a->evalTimer <= 0) {
            a->evalTimer = kReevaluate;
            evaluatePackage(id, true);
            a = ref(id);
            if (seatBusy(*a)) continue;  // para el paquete nuevo, primero se levanta
        }
        if (hooks_.combat->warningAt(id)) {  // avisando a quien ha entrado en su radio de agresión: quieto
            stopWalking(id);
            continue;
        }
        if (!a->current || a->packageDone) {
            const Package* done = a->current ? package(a->current) : nullptr;
            if (done && goBack_.count(id)) {
                if (comeBack(*a, *done, dt)) continue;
                goBack_.erase(id);
            }
            if (done) runIdles(id, *done, dt);
            stopWalking(id);
            continue;
        }
        const Package* p = package(a->current);
        if (!p) continue;
        // En una charla no anda. Lo que dice al aire (Say, sin destinatario) no le para: Brotch despide la clase
        // mientras va a su mesa.
        bool talking = inScene(id);
        for (const Talk& k : talks_)
            if (k.speaker == id && k.target) talking = true;
        if (talking || waitingIn(id, a->current)) {  // Wait: parado en este paquete hasta StopWaiting
            stopWalking(id);
            continue;
        }
        if (roam(*a, *p, dt)) continue;
        float goal[3];
        uint32_t goalRef = 0;
        bool moving = packageGoal(*a, *p, goal, goalRef);
        if (!moving && cellToReach(*a, *p)) {  // no hay por dónde: llegará cuando el jugador no le vea (runAway)
            stopWalking(id);
            continue;
        }
        RefState* g = ref(goalRef);
        float arrive = std::max(p->radius, 24.0f);
        if (p->type == kPackFollow || p->type == kPackAccompany) arrive = std::max(p->targetDist * 0.5f, 120.0f);
        if (p->type == kPackDialogue && goalRef == p->target) arrive = 100.0f;
        // Va a otra celda por esta puerta
        const bool viaDoor = moving && g && g->teleport && goalRef != p->locRef && goalRef != p->target;
        if ((p->type == kPackSandbox || p->type == kPackWander || p->type == kPackGuard || p->type == kPackPatrol))
            arrive = p->type == kPackGuard && p->radius < 120 ? std::max(p->radius * 0.5f, 24.0f) : std::max(arrive * 0.5f, 60.0f);
        // Una criatura enorme entra de lleno en el sitio, no se queda en el borde (Liberty Prime ante las barreras)
        if (a->creature && p->type == kPackTravel && bodyRadius(a->base) > 80) arrive = std::max(24.0f, p->radius * 0.4f);
        if (viaDoor) arrive = 60.0f;
        float dist = 0;
        const float gait = p->flags & kPackAlwaysRun ? kRunSpeed : kWalkSpeed;
        if (g && g->baseType == fourcc("FURN") && !spotsOf(g->base).empty()) {
            // A sentarse, apoyarse o lo que se haga en ese mueble
            const SitGo go = goSit(*a, goalRef, gait, dt, (p->type == kPackFind && p->targetType != 0) || (p->type == kPackSleep && goalRef != p->locRef));
            a = ref(id);
            if (go == SitGo::kGoing) continue;
            if (go == SitGo::kNoSeat) {  // se lo han quitado, o no se llega: se busca otro o se espera a que quede libre
                stopWalking(id);
                continue;
            }
        } else if (moving) {
            float dx = goal[0] - a->pos[0], dy = goal[1] - a->pos[1];
            dist = std::sqrt(dx * dx + dy * dy);
            const bool floorOff = std::fabs(goal[2] - a->pos[2]) > 110;  // otro piso
            if (dist > arrive || floorOff) {
                bool wait = false;
                if (p->type == kPackEscort) {
                    float px = pl.pos[0] - a->pos[0], py = pl.pos[1] - a->pos[1];
                    wait = px * px + py * py > kEscortWait * kEscortWait;  // espera al jugador
                }
                if (!wait) {
                    if (a->sittingOn) {
                        requestStand(*a);
                        continue;
                    }
                    const bool follows = p->type == kPackFollow || p->type == kPackAccompany;
                    float speed = follows && dist > 400 ? kRunSpeed : gait;
                    dist = walkStep(*a, goal, arrive, speed, dt);
                    a = ref(id);
                    g = ref(goalRef);
                    if (dist > arrive) continue;
                } else {
                    stopWalking(id);
                    continue;
                }
            }
            stopWalking(id);
            if (viaDoor) {
                passDoor(id, goalRef);
                continue;
            }
        }
        // Ha llegado (o se queda en su sitio)
        if (!a->arrivedAt || a->arrivedAt != a->current) {
            a->arrivedAt = a->current;
            if (g && (g->baseType == fourcc("STAT") || g->baseType == fourcc("IDLM"))) a->rot[2] = g->rot[2];  // los marcadores dicen hacia dónde mirar
            else if (OwnSpot s; !g && p->radius <= 20 && p->locType == 3 && packageSpot(*a, *p, s)) a->rot[2] = s.yaw;
            if (moving) {
                view_.moveRef(id, a->pos, a->rot);
                log("  " + name(id) + " llega a " + name(goalRef) + " (" + name(a->current) + ")");
            }
        }
        runIdles(id, *p, dt);
        switch (p->type) {
            case kPackUseWeapon:
                if (p->target2) useWeaponAt(id, p->targetType == 1 ? p->target : 0, p->target2, 3);
                packageArrived(id, *p);
                break;
            case kPackFind:
                if (!grabbed(id)) break;
                fetchArrived(id);
                packageArrived(id, *p);
                break;
            case kPackTravel:
            case kPackEscort:
                packageArrived(id, *p);
                break;
            case kPackDialogue: {
                if (a->packageTalked) break;
                if (a->waitLeft > 0) {
                    a->waitLeft -= dt;
                    break;
                }
                uint32_t to = p->target ? p->target : QuestRuntime::kPlayerRef;
                RefState* tr = ref(to);
                if (!tr || !tr->enabled || !sameSpace(*tr, *a)) break;
                // Con la altura, como el original: si no, hablaban al jugador desde el piso de arriba
                float tx = tr->pos[0] - a->pos[0], ty = tr->pos[1] - a->pos[1], tz = tr->pos[2] - a->pos[2];
                const float reach = talkReach(*p);
                if (p->talkRadius > 0 && (!inTalkPlace(*a, *p) || (p->locType == 0 && p->locRef && !a->atTalkSpot))) break;
                if (tx * tx + ty * ty + tz * tz > reach * reach) break;
                // Al jugador: cuando nadie le esté hablando (lo que digan otros entre ellos, Cromwell predicando, no cuenta)
                if (to == QuestRuntime::kPlayerRef &&
                    (menuOpen() || conversation_ || std::any_of(talks_.begin(), talks_.end(), [](const Talk& k) {
                         return k.target == QuestRuntime::kPlayerRef || k.speaker == QuestRuntime::kPlayerRef;
                     })))
                    break;
                for (const Talk& k : talks_)
                    if (k.speaker == to) to = 0;  // el otro está hablando: luego
                // Ni a quien está en otra charla (aunque ahora escuche), ni a quien se está sentando o levantando
                if (to && to != QuestRuntime::kPlayerRef && (inScene(to) || seatBusy(*tr))) to = 0;
                // Mientras el jugador habla con otro, nadie empieza a hablar (ni con él ni con un tercero): se oían varios
                // a la vez, como si el jugador hablara con todos. Esperan a que acabe.
                if (to && playerInConversation(id)) {
                    a->waitLeft = std::max(a->waitLeft, 1.0f);
                    break;
                }
                if (!to) break;
                a->packageTalked = true;
                if (!a->sittingOn) a->rot[2] = std::atan2(tx, ty);
                view_.moveRef(id, a->pos, a->rot);
                const bool toPlayer = to == QuestRuntime::kPlayerRef;
                // GREETING es lo que se le dice al jugador; entre ellos se saludan con HELLO. Con GREETING, Butch le
                // soltaba a Wally los insultos del jugador, cuyos guiones hacen contestar a Paul una y otra vez.
                uint32_t topic = p->topic ? p->topic : toPlayer ? greetingTopic() : helloTopic();
                bool ok;
                const Because why(*this, (toPlayer ? "paquete " : "charla, paquete ") + name(a->current));
                if (!toPlayer && !p->topic && !infoFor(topic, id, to)) {
                    if (!infoFor(goodbyeTopic(), id, to)) {  // nada que decirse: hecho
                        log("  " + name(id) + " no tiene nada que decir a " + name(to) + " (" + name(a->current) + ")");
                        packageArrived(id, *p);
                        break;
                    }
                }
                // Al jugador solo si tiene algo que decirle: sin frase (la de saludo ya dicha, "di una vez") el
                // paquete se da por hecho, en vez de abrirle el menú de temas una y otra vez
                if (to == QuestRuntime::kPlayerRef && !infoFor(topic, id, to)) {
                    log("  " + name(id) + " no tiene nada que decir al jugador (" + name(a->current) + ")");
                    packageArrived(id, *p);
                    break;
                }
                if (to == QuestRuntime::kPlayerRef) ok = startConversation(id, topic);
                else ok = converse(id, to, p->topic);
                if (ok) a->talkPackage = a->current;
                else {
                    // Nada que decir todavía: se vuelve a probar dentro de un rato
                    a->packageTalked = false;
                    a->waitLeft = 2.0f;
                }
                break;
            }
            default:
                break;
        }
    }
}

// ---------------------------------------------------------------- conversación con el jugador

// ¿La INFO dice quién la puede decir? (GetIsID, GetIsReference, GetInFaction, GetIsVoiceType, GetIsClass o
// GetIsRace sobre quien habla). Las que no lo dicen son genéricas (combate, avisos) y no van al menú de temas.
bool GameWorld::speakerSpecific(const DialogInfo& in) {
    static const std::set<std::string> who = {"GetIsID", "GetIsReference", "GetInFaction", "GetIsVoiceType",
                                              "GetIsClass", "GetIsRace"};
    for (const Condition& c : in.conditions) {
        if (c.runOn != 0) continue;
        const char* n = opcodeName(uint16_t(c.function + 0x1000));
        if (n && who.count(n)) return true;
    }
    return false;
}

uint32_t GameWorld::goodbyeTopic() {
    if (!goodbye_)
        if (const Record* r = esm_.byEditorId("GOODBYE")) goodbye_ = r->formId;
    return goodbye_;
}

uint32_t GameWorld::helloTopic() {
    if (!hello_)
        if (const Record* r = esm_.byEditorId("HELLO")) hello_ = r->formId;
    return hello_;
}

uint32_t GameWorld::greetingTopic() {
    if (!greeting_)
        if (const Record* r = esm_.byEditorId("GREETING")) greeting_ = r->formId;
    return greeting_;
}

// Empieza una conversación (el jugador activa a alguien o le saluda un paquete de diálogo): el tema (GREETING si
// no se dice otro) y, al acabar cada frase, el menú con las respuestas o los temas.
// El jugador le habla. Si está en una charla con otro personaje, la deja para atenderle, como en el original, y la
// retoma luego. A quien dice una frase de guion no se le interrumpe.
bool GameWorld::talkTo(uint32_t speaker) {
    const RefState* s = ref(speaker);
    if (s && !s->actor && s->talkingActor) s = ref(s->talkingActor);
    if (s && s->enabled && !seatBusy(*s) && !menuOpen() && inScene(s->ref)) pauseScene(s->ref);
    return startConversation(speaker, 0);
}

// Corta la charla entre personajes en la que está este, con el paquete que la empezó tal como estaba: los dos esperan y
// luego se dice la misma frase (runPaused). Su guion de resultado corre entonces, al acabarla: ni se pierde ni se repite.
void GameWorld::pauseScene(uint32_t actor) {
    for (size_t i = 0; i < talks_.size(); ++i) {
        const Talk t = talks_[i];
        if (!t.target || t.target == QuestRuntime::kPlayerRef || (t.speaker != actor && t.target != actor)) continue;
        log("diálogo: corte, el jugador interrumpe a " + name(actor) + "; " + name(t.speaker) + " no acaba " + hex8(t.info) +
            ", se retomará");
        SpeechLine l;
        l.speaker = t.speaker;
        l.voiceSuffix = t.voiceSuffix;
        view_.hush(l);
        tellHush(t.speaker);
        speaking_.erase(t.speaker);
        for (uint32_t who : {t.speaker, t.target})
            if (speechIdles_.erase(who)) gesture(who, "");
        talks_.erase(talks_.begin() + long(i));
        paused_.push_back(t);
        paused_.back().left = kResume;
        return;
    }
}

void GameWorld::runPaused(float dt) {
    for (size_t i = 0; i < paused_.size();) {
        Talk& t = paused_[i];
        bool busy = menuOpen(), gone = !db_.infos.count(t.info);
        for (uint32_t who : {t.speaker, t.target}) {
            const RefState* s = ref(who);
            gone = gone || !s || !s->enabled || !here(*s) || hooks_.combat->isDead(who) || hooks_.combat->isInCombat(who);
            busy = busy || conversation_ == who ||
                   std::any_of(talks_.begin(), talks_.end(), [&](const Talk& k) { return k.speaker == who; });
        }
        if (gone) {  // ya no puede ser: el paquete la empezará otra vez si aún toca
            log("diálogo: corte, la charla de " + name(t.speaker) + " con " + name(t.target) + " ya no sigue");
            for (uint32_t who : {t.speaker, t.target})
                if (RefState* s = ref(who); s && s->talkPackage) s->packageTalked = false, s->talkPackage = 0;
            paused_.erase(paused_.begin() + long(i));
            continue;
        }
        if (busy) t.left = kResume;
        if ((t.left -= dt) > 0) { ++i; continue; }
        const Talk now = t;
        paused_.erase(paused_.begin() + long(i));
        log("diálogo: se retoma la charla de " + name(now.speaker) + " con " + name(now.target) + " en " + hex8(now.info));
        const Because why(*this, "charla retomada");
        talks_.push_back(now);  // el guion del principio ya corrió
        startLine(talks_.back());
    }
}

bool GameWorld::startConversation(uint32_t speaker, uint32_t topic) {
    if (const uint32_t who = behindActivator(speaker); who != speaker) {
        if (startConversation(who, topic)) return true;
        if (conversation_ != who) through_.erase(who);
        return false;
    }
    RefState* s = ref(speaker);
    // Un personaje o un activador que habla (TACT: interfonos, ordenadores)
    if (!s || !s->enabled || (!s->actor && s->baseType != fourcc("TACT")) || hooks_.combat->isDead(speaker)) return false;
    if (!here(*s) && !speaksThrough(speaker)) return false;  // no está donde el jugador
    for (const Talk& t : talks_)
        // Está hablando con otro, o le están hablando a él: no se le interrumpe
        if (t.speaker == speaker || (t.target == speaker && t.speaker != QuestRuntime::kPlayerRef)) return false;
    if (seatBusy(*s) || hooks_.combat->knockedState(speaker)) return false;  // cuando acabe de sentarse o levantarse, o vuelva en sí
    conversation_ = speaker;
    if (say(speaker, QuestRuntime::kPlayerRef, topic ? topic : greetingTopic())) return true;
    // Sin saludo: el menú de temas directamente
    if (openTopicMenu(speaker)) return true;
    endConversation("fin, nada que decir");
    return false;
}

// Temas que el jugador puede sacar con este personaje: los que conoce (de primer nivel, o añadidos por una frase o un
// guion) de las misiones activas, con alguna INFO que este personaje pueda decir. Y "adiós". Que un tema sea además la
// respuesta (TCLT) de otra INFO no lo quita de aquí: así se cobran las misiones de Uncle Roe o de Moira.
bool GameWorld::openTopicMenu(uint32_t speaker) {
    // Ya no está donde el jugador (un guion se lo ha llevado, o la partida se guardó a mitad de charla): se acaba
    if (RefState* sp = ref(speaker); !sp || ((!sp->enabled || !here(*sp)) && !speaksThrough(speaker))) {
        if (conversation_ == speaker) endConversation("corte, ya no está aquí");
        return false;
    }
    // Aún dice una frase (la de abrir el inventario, al volver de él): el menú, cuando acabe (lo abre tick)
    for (const Talk& t : talks_)
        if (t.speaker == speaker && conversation_ == speaker) return true;
    MessageBox m;
    m.kind = MessageBox::kDialogue;
    m.title = ref(speaker) ? ref(speaker)->name : name(speaker);
    std::vector<uint32_t> topics;
    for (const auto& [tid, topic] : db_.topics) {
        if (topic.type != 0 || tid == greetingTopic() || topic.edid == "GOODBYE") continue;
        for (uint32_t id : orderedInfos(tid)) {
            auto ii = db_.infos.find(id);
            if (ii == db_.infos.end() || !ii->second.quest) continue;
            // Solo temas que el jugador ya conoce (otra frase los ha añadido, o son de primer nivel) y frases que
            // son de este personaje
            if (!knownTopics_.count(tid) && !(topic.flags & 0x02)) continue;  // DIAL DATA 0x02: de primer nivel
            if (!infoUsable(ii->second, speaker, QuestRuntime::kPlayerRef)) continue;
            const std::string& prompt = ii->second.prompt;
            std::string text = !prompt.empty() ? prompt : topic.name;
            m.buttons.push_back(challengeTag(ii->second) + gameTextToUtf8(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
            topics.push_back(tid);
            break;
        }
    }
    // Adiós: la frase de despedida (tema GOODBYE) si este personaje tiene una; si no, sin más
    uint32_t bye = goodbyeTopic();
    bool hasBye = false;
    for (uint32_t id : orderedInfos(bye)) {
        auto ii = db_.infos.find(id);
        if (ii != db_.infos.end() && ii->second.quest && speakerSpecific(ii->second) &&
            infoUsable(ii->second, speaker, QuestRuntime::kPlayerRef)) {
            hasBye = true;
            break;
        }
    }
    if (topics.empty() && !hasBye) {
        endConversation("fin, sin más temas");
        return false;
    }
    std::string byeText = "Goodbye";
    if (hasBye && db_.topics.count(bye) && !db_.topics.at(bye).name.empty()) {
        const std::string& n = db_.topics.at(bye).name;
        byeText = gameTextToUtf8(reinterpret_cast<const uint8_t*>(n.data()), n.size());
    }
    m.buttons.push_back(byeText);
    topics.push_back(hasBye ? bye : 0);
    menuTopics_ = topics;
    menuSpeaker_ = speaker;
    openMenu(m);
    return true;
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
    std::string f = nm ? nm : [&] { char b[16]; std::snprintf(b, sizeof b, "op%04X", c.op); return std::string(b); }();
    uint32_t t = c.target ? c.target : c.self;
    if (untold_ && mutedCall(f, t)) return 0;
    RefState* T = ref(t);
    auto sameCell = [&](RefState* a, RefState* b) { return a && b && sameSpace(*a, *b); };

    // Consultas
    if (f == "GetIsID") return T && T->base == argForm(c, 0);
    if (f == "GetIsReference") return t == argForm(c, 0);
    if (f == "GetDisabled") return T ? !T->enabled : 0;
    if (f == "GetInCell") {
        // Como en el juego: vale cualquier celda cuyo EditorID empiece por el de la dada (Vault101 -> Vault101d)
        if (!T) return 0;
        const uint32_t tc = cellOf(*T);
        if (tc == argForm(c, 0) || T->cell == argForm(c, 0)) return 1;
        const Record* a = esm_.byFormId(tc);
        const Record* b = esm_.byFormId(argForm(c, 0));
        if (!a || !b) return 0;
        std::string ea = esm_.editorId(*a), eb = esm_.editorId(*b);
        if (eb.empty() || ea.size() < eb.size()) return 0;
        for (size_t i = 0; i < eb.size(); ++i)
            if (std::tolower(uint8_t(ea[i])) != std::tolower(uint8_t(eb[i]))) return 0;
        return 1;
    }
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
    if (f == "IsTalking") {
        for (const Talk& k : talks_)
            if (k.speaker == t) return 1;
        return 0;
    }
    if (f == "GetIsCurrentPackage") return T && T->current == argForm(c, 0);
    // 1 abierta, 2 abriéndose, 3 cerrada, 4 cerrándose; también muebles y activadores con animación de abrir (el escritorio del
    // supervisor). A medio abrir, la palanca de un refugio no hace nada
    if (f == "GetOpenState") return T ? (T->open ? 1 : 3) + (here(*T) && view_.doorMoving(t)) : 0;
    if (f == "GetLocked") return T && doorLocked(t);
    if (f == "GetScale") return t == QuestRuntime::kPlayerRef ? scale_ : 1;
    if (f == "GetObjectiveCompleted") return (double)objectivesDone_.count({argForm(c, 0), uint32_t(argNum(c, 1))});
    if (f == "GetButtonPressed") {
        // Solo quien preguntó, y sin prisa. Dárselo a otro hacía que la antena de MQ02 se cogiera sola con el botón de
        // un aviso cualquiera.
        if (button_ < 0 || askedBy_ != askerOf(c) || (!askedBy_ && asked_ != c.script)) return -1;
        int b = button_;
        button_ = -1;
        return b;
    }
    ActorHooks& A = *hooks_.actors;
    CombatHooks& C = *hooks_.combat;
    if (f == "GetAV" || f == "GetActorValue") {
        const int v = int(argNum(c, 0));  // 25 a 31: lo que le queda a cada parte. Se pregunta por el golpe en una ya tullida
        return mannerAsk_.who == t && t && mannerAsk_.hit >= 0 && v >= 25 && v <= 31 ? 0 : A.getAV(t, v);
    }
    if (f == "GetBaseAV" || f == "GetBaseActorValue") return A.getBaseAV(t, int(argNum(c, 0)));
    if (f == "GetHealthPercentage") {
        double b = A.getBaseAV(t, 16);
        return b > 0 ? A.getAV(t, 16) / b : 0;
    }
    if (f == "GetItemCount") return A.itemCount(t, argForm(c, 0));
    if (f == "GetEquipped") {
        const uint32_t what = argForm(c, 0);  // un objeto, o una lista: cualquiera de ellos
        if (const Record* r = esm_.byFormId(what); !r || r->type != fourcc("FLST")) return A.isEquipped(t, what);
        for (uint32_t i : A.equipped(t))
            if (formIs(i, what)) return 1;
        return 0;
    }
    if (f == "GetHasNote") return A.hasNote(argForm(c, 0));
    if (f == "GetPCMiscStat") return A.miscStat(int(argNum(c, 0)));
    if (f == "HasPerk") return A.hasPerk(t, argForm(c, 0));
    if (f == "GetDead") return C.isDead(t);
    if (f == "GetDeadCount") return C.deadCount(argForm(c, 0));
    if (f == "IsInCombat") return C.isInCombat(t);
    if (f == "GetCombatTarget") return double(C.combatTarget(t));
    if (f == "IsCombatTarget") return C.isCombatTarget(t);
    if (f == "GetRestrained") return C.isRestrained(t);
    if (f == "GetInFaction") return factionRank(t, argForm(c, 0)) >= 0;
    if (f == "GetFactionRank") return factionRank(t, argForm(c, 0));
    if (f == "IsChild") return T && (t == QuestRuntime::kPlayerRef ? child_ : T->child);
    if (f == "GetIsCreature") return T && T->creature;
    if (f == "GetIsRace") return T && T->race == argForm(c, 0);
    if (f == "GetLinkedRef") return T ? double(T->linkedRef) : 0;
    if (f == "GetRandomPercent") {
        // El original tira el dado cada vez. Solo en las condiciones de los paquetes sale el mismo número durante un rato:
        // aquí se miran cada segundo, y allí cada 20.
        if (!choosingPackage_) return std::rand() % 100;
        auto& r = random_[t];
        if (time_ >= r.second) r = {std::rand() % 100, time_ + 15.0};
        return r.first;
    }
    if (f == "GetSitting") return sitState(t, false);  // 0 no, 2 sentándose, 3 sentado, 4 levantándose
    if (f == "GetFurnitureMarkerID") return furnitureMarker(t);
    if (f == "GetTalkedToPC") return T && T->talkedToPC;
    // subject.GetDetected target: subject ha detectado a target (lo ve). GetDetectionLevel: 0-3 (detection.cpp)
    if (f == "GetDetected") return detectionLevel(t, argForm(c, 0)) == 3;
    if (f == "GetDetectionLevel") return detectionLevel(t, argForm(c, 0));
    if (f == "IsPlayerTagSkill") return A.isTagSkill(int(argNum(c, 0)));
    if (f == "IsInInterior") return T && !T->world;
    if (f == "GetIsClass") return T && T->npcClass == argForm(c, 0);
    if (f == "GetIsPlayableRace") return t == QuestRuntime::kPlayerRef;
    if (f == "IsXBox" || f == "IsPS3") return 0;
    if (f == "GetInWorldSpace") {
        return T && T->world && T->world == argForm(c, 0);
    }
    if (f == "IsInList") {
        uint32_t want = T ? T->base : 0;
        if (const Record* r = esm_.byFormId(argForm(c, 0)); r && r->type == fourcc("FLST")) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            if (esm_.subRecords(*r, subs, scratch))
                for (const SubRecord& sr : subs)
                    if (sr.type == fourcc("LNAM") && sr.size >= 4 && (rd32(sr.data) == want || rd32(sr.data) == t)) return 1;
        }
        for (uint32_t f : addedForms(argForm(c, 0)))
            if (f == want || f == t) return 1;
        return 0;
    }
    if (f == "GetHeadingAngle") {
        RefState* o = ref(argForm(c, 0));
        if (!T || !o) return 0;
        const float yaw = t == QuestRuntime::kPlayerRef && playerLookSet_ ? playerLook_ : T->rot[2];
        float a = std::remainder(std::atan2(o->pos[0] - T->pos[0], o->pos[1] - T->pos[1]) - yaw, 6.2831853f);
        return a * 57.29578f;
    }
    if (f == "GetScriptVariable") return rt_.getRemoteVar(argForm(c, 0), uint32_t(argNum(c, 1)));
    if (f == "GetCurrentTime") return hour();
    if (f == "GetObjectiveDisplayed") return (double)objectivesShown_.count({argForm(c, 0), uint32_t(argNum(c, 1))});
    if (double v; callMore(f, c, t, T, v)) return v;
    // GetPlayerName no es una consulta: abre el menú del nombre (CG00 y la salida del Refugio)
    if (f == "GetPlayerName" || f == "ShowNameMenu") {
        openHookMenu(GameMenu::kName, 0, "NAME", "Names cannot be entered yet.");
        return 0;
    }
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
        setEnabled(t, f == "Enable");
        return 0;
    }
    if (f == "SayTo") {
        scriptSay(t, argForm(c, 0), argForm(c, 1));
        return 0;
    }
    if (f == "Say") {
        scriptSay(t, 0, argForm(c, 0));
        return 0;
    }
    if (f == "ShowMessage" || f == "ShowWarning") {
        std::vector<double> args;
        for (size_t i = 1; i < c.args.size(); ++i) args.push_back(c.args[i].num);
        asked_ = c.script;
        askedBy_ = askerOf(c);
        showMessage(argForm(c, 0), args);
        return 0;
    }
    if (f == "SexChange") {
        female_ = argNum(c, 0) != 0;
        log(std::string("  el jugador es ") + (female_ ? "mujer" : "hombre"));
        view_.playerSex(female_);
        if (FaceState::get().setPlayerFemale(esm_, female_)) view_.facesChanged();
        return 0;
    }
    if (f == "DisablePlayerControls" || f == "EnablePlayerControls") {
        // Argumentos: andar, Pip-Boy, pelear, vista, mirar, activar... (1 = este sí). Sin ellos: andar, Pip-Boy, pelear
        // y vista (y EnablePlayerControls devuelve también activar). "DisablePlayerControls 0 0 1" solo quita pelear: el jugador sigue andando.
        bool on = f == "EnablePlayerControls";
        auto flag = [&](size_t i) { return c.args.empty() ? i < 4 : i < c.args.size() && argNum(c, i) != 0; };
        if (flag(0)) controls_ = on;
        if (flag(1)) pipBoyControls_ = on;
        if (flag(2)) fightControls_ = on;
        if (flag(5) || (on && c.args.empty())) activateControls_ = on;
        view_.playerControls(controls_);
        return 0;
    }
    if (f == "PlaySound" || f == "PlaySound3D") {
        view_.playSound(argForm(c, 0), f == "PlaySound3D" && T ? T->pos : nullptr);
        if (trade && !visiting_ && f == "PlaySound3D" && T && here(*T)) trade->soundAt(t, argForm(c, 0));
        return 0;
    }
    if (f == "ShowRaceMenu") {
        openHookMenu(GameMenu::kRace, int(argNum(c, 0)), "FACE EDITOR", "Not available yet: keeping the default face.");
        return 0;
    }
    if (f == "ShowSPECIALBookMenu" || f == "Ssbmp") {
        // Ssbmp es el nombre corto: lo usa el libro de CG01, con los puntos que se reparten
        openHookMenu(GameMenu::kSpecialBook, int(argNum(c, 0)), "S.P.E.C.I.A.L.", "Not available yet: everything at 5.");
        return 0;
    }
    if (f == "ShowTagSkillsMenu") {
        openHookMenu(GameMenu::kTagSkills, 0, "SKILLS", "Not available yet.");
        return 0;
    }
    if (f == "PlayBink") {
        if (playVideo(c.args.empty() ? "" : c.args[0].str)) return 0;
        // Sin vídeo: un cartel con un botón para seguir (mientras, corre el MenuMode)
        MessageBox m;
        m.kind = MessageBox::kPlaceholder;
        {
            std::string v = c.args.empty() ? "" : c.args[0].str;
            size_t sl = v.find_last_of("\\/");
            if (sl != std::string::npos) v = v.substr(sl + 1);
            if (v.size() > 4 && lower(v.substr(v.size() - 4)) == ".bik") v.resize(v.size() - 4);
            // Salto de tiempo ("1 year later"): el nombre del vídeo de título, en mayúsculas
            for (char& ch : v) ch = char(std::toupper(uint8_t(ch)));
            m.title = v;
            m.text = "(Time passes. The video cannot be played.)";
        }
        m.buttons.push_back("Continue");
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
        if (RefState* k = T ? ref(lockRef(t)) : nullptr) {
            const bool was = k->locked;
            k->locked = f == "Lock";
            x_.pickedLocks.erase(k->ref);
            if (k->locked && !c.args.empty()) k->lockDiff = uint8_t(argNum(c, 0));
            if (k->locked != was) tellLock(k->ref);
        }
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
        // Look objetivo [girarCuerpo]: le sigue con la cabeza hasta StopLook (lookingAt). El cuerpo solo se gira si se
        // pide: el cumpleaños ordena mirar al jugador justo antes de traerlo (CG02 etapa 5) y, girándolo siempre,
        // los invitados se quedaban de espaldas a él, mirando a donde estaba antes
        RefState* o = ref(argForm(c, 0));
        if (!T || !o || !T->actor || t == QuestRuntime::kPlayerRef) return 0;
        looking_[t] = o->ref;
        log("  " + name(t) + " mira a " + name(o->ref));
        if (argNum(c, 1) == 0 || !sameSpace(*T, *o)) return 0;
        if ((T->current && !T->packageDone) || T->sittingOn) return 0;
        T->rot[2] = std::atan2(o->pos[0] - T->pos[0], o->pos[1] - T->pos[1]);
        if (here(*T)) view_.moveRef(t, T->pos, T->rot);
        return 0;
    }
    if (f == "SetObjectiveCompleted") {
        // En una misión acabada los objetivos ya no cambian. "Sin cumplir" lo deja como al principio: también se esconde
        std::pair<uint32_t, uint32_t> k{argForm(c, 0), uint32_t(argNum(c, 1))};
        if (!objective(k.first, k.second) || rt_.completed(k.first)) return 0;
        if (argNum(c, 2) != 0) objectivesDone_.insert(k);
        else objectivesDone_.erase(k), objectivesShown_.erase(k);
        return 0;
    }
    if (f == "CompleteAllObjectives") {
        // Todos, también los que aún no se habían enseñado
        if (auto q = db_.quests.find(argForm(c, 0)); q != db_.quests.end())
            for (const QuestObjective& o : q->second.objectives) objectivesDone_.insert({q->first, uint32_t(o.index)});
        return 0;
    }
    if (f == "SetAV" || f == "SetActorValue") { A.setAV(t, int(argNum(c, 0)), argNum(c, 1)); return 0; }
    if (f == "ForceAV" || f == "ForceActorValue") { A.forceAV(t, int(argNum(c, 0)), argNum(c, 1)); return 0; }
    if (f == "ModAV" || f == "ModActorValue") { A.modAV(t, int(argNum(c, 0)), argNum(c, 1)); return 0; }
    if (f == "RestoreAV" || f == "RestoreActorValue") { A.restoreAV(t, int(argNum(c, 0)), argNum(c, 1)); return 0; }
    if (f == "DamageAV" || f == "DamageActorValue") {
        A.damageAV(t, int(argNum(c, 0)), argNum(c, 1));
        if (int(argNum(c, 0)) == 16 && T && T->actor && A.getAV(t, 16) <= 0) healthGone(t, 0);
        return 0;
    }
    if (f == "SetSPECIALPoints") { 
        // Salida del Refugio: volver a repartir los puntos (abre el libro)
        A.setSPECIALPoints(int(argNum(c, 0)));
        openHookMenu(GameMenu::kSpecialBook, int(argNum(c, 0)), "S.P.E.C.I.A.L.", "");
        return 0;
    }
    if (f == "SetTagSkills") { 
        A.setTagSkills(int(argNum(c, 0)));
        openHookMenu(GameMenu::kTagSkills, int(argNum(c, 0)), "SKILLS", "");
        return 0;
    }
    if (f == "SetPlayerTagSkill") { A.setPlayerTagSkill(int(argNum(c, 0))); return 0; }
    if (f == "ModPCMiscStat") { A.modMiscStat(int(argNum(c, 0)), argNum(c, 1)); return 0; }
    if (f == "RewardXP") {
        A.rewardXP(int(argNum(c, 0)));
        if (const int xp = int(argNum(c, 0)); together && trade && xp > 0) trade->partyAll({f3net::Party::What::kXp, uint32_t(xp)});
        return 0;
    }
    if (f == "RewardKarma") {
        A.rewardKarma(int(argNum(c, 0)));
        if (together && trade) trade->partyAll({f3net::Party::What::kXp, 0, uint32_t(int32_t(argNum(c, 0)))});
        return 0;
    }
    if (f == "AddItem" || f == "AddItemHealthPercent") {
        uint32_t item = argForm(c, 0);
        int n = std::max(1, int(argNum(c, 1)));
        A.addItem(t, item, n, f == "AddItem" ? argNum(c, 2) != 0 : argNum(c, 3) != 0);
        if (f != "AddItem") A.setItemCondition(t, item, float(argNum(c, 2)) / 100);
        log("  " + name(t) + " recibe " + std::to_string(n) + " " + name(item));
        const bool silent = f == "AddItem" ? argNum(c, 2) != 0 : argNum(c, 3) != 0;
        if (t == QuestRuntime::kPlayerRef && !silent) itemNotice("added", item, n);
        if (T && T->script) rt_.runObjectScript(t, T->script, kBlockOnAdd, item);
        return 0;
    }
    if (f == "RemoveItem") {
        A.removeItem(t, argForm(c, 0), std::max(1, int(argNum(c, 1))), argNum(c, 2) != 0);
        if (t == QuestRuntime::kPlayerRef && argNum(c, 2) == 0) itemNotice("removed", argForm(c, 0), std::max(1, int(argNum(c, 1))));
        return 0;
    }
    if (f == "RemoveAllItems") { A.removeAllItems(t, argForm(c, 0)); return 0; }
    if (f == "EquipItem") {
        A.equipItem(t, argForm(c, 0), argNum(c, 1) != 0, argNum(c, 2) != 0);
        return 0;
    }
    if (f == "UnequipItem") { A.unequipItem(t, argForm(c, 0), argNum(c, 2) != 0); return 0; }
    if (f == "AddNote") {
        A.addNote(argForm(c, 0));
        if (together && trade && argForm(c, 0)) trade->partyAll({f3net::Party::What::kNote, argForm(c, 0)});
        return 0;
    }
    if (f == "ResetPipboyManager") { A.pipboyReset(); return 0; }
    if (f == "StartCombat") {
        if (T && T->enabled && !C.isDead(t)) {
            log("  " + name(t) + " ataca a " + name(argForm(c, 0) ? argForm(c, 0) : QuestRuntime::kPlayerRef));
            C.startCombat(t, argForm(c, 0));
        }
        return 0;
    }
    if (f == "StopCombat") { C.stopCombat(t); return 0; }
    if (f == "StopCombatAlarmOnActor") { C.stopCombatAlarm(t); return 0; }
    if (f == "Kill" || f == "KillActor") { C.kill(t, argForm(c, 0)); return 0; }
    if (f == "Resurrect") {
        if (const RefState* s = ref(t); s && s->bornDead) C.risen.insert(t);
        C.resurrect(t);
        return 0;
    }
    if (f == "SetEnemy" || f == "SetAlly") {
        // Con 1 en cada bandera, solo neutral (enemigos) o amigos (aliados) en ese sentido
        const bool enemy = f == "SetEnemy";
        x_.relations[argForm(c, 0)][argForm(c, 1)] = argNum(c, 2) != 0 ? (enemy ? 0 : 3) : (enemy ? 1 : 2);
        x_.relations[argForm(c, 1)][argForm(c, 0)] = argNum(c, 3) != 0 ? (enemy ? 0 : 3) : (enemy ? 1 : 2);
        return 0;
    }
    if (f == "SetAlert") { C.setAlert(t, argNum(c, 0) != 0); return 0; }
    if (f == "SetRestrained") { C.setRestrained(t, argNum(c, 0) != 0); return 0; }
    if (f == "AddToFaction") {
        if (T) T->factions[argForm(c, 0)] = int(argNum(c, 1));
        return 0;
    }
    if (f == "RemoveFromFaction") {
        if (T) T->factions.erase(argForm(c, 0));
        return 0;
    }
    if (f == "SetInCharGen") {
        bool was = inCharGen_;
        inCharGen_ = argNum(c, 0) != 0;
        if (was && !inCharGen_) {
            log("  fin de la creación de personaje (SetInCharGen 0)");
            view_.charGenDone();
        }
        return 0;
    }
    if (f == "AgeRace") {
        // -1: el jugador pasa a niño (CG02); 1: vuelve a adulto (CG02 etapa 100)
        child_ = argNum(c, 0) < 0;
        log(std::string("  el jugador es ") + (child_ ? "niño" : "adulto"));
        view_.playerAge(child_);
        if (FaceState::get().agePlayer(esm_, int(argNum(c, 0)))) view_.facesChanged();
        return 0;
    }
    if (f == "SetPCYoung") {
        bool young = argNum(c, 0) != 0;
        FaceState::get().setPlayerYoung(young);
        view_.playerYoung(young);
        view_.facesChanged();
        return 0;
    }
    if (f == "MatchRace" || f == "MatchFaceGeometry") {
        // ref.MatchRace src / ref.MatchFaceGeometry src porcentaje: la cara de src pasa al NPC_ de ref
        uint32_t src = argForm(c, 0), base = refBase(t);
        const Record* npc = base ? esm_.byFormId(base) : nullptr;
        if (!npc || npc->type != fourcc("NPC_")) return 0;
        FaceState& fs = FaceState::get();
        ActorLook look;
        bool ok = false;
        if (src == QuestRuntime::kPlayerRef) {
            fs.ensurePlayer(esm_);
            ok = fs.playerLook(look);
        } else if (uint32_t sb = refBase(src)) {
            ok = fs.lookFor(esm_, sb, look);
            if (!ok)
                if (const Record* r = esm_.byFormId(sb)) ok = readNpcLook(esm_, *r, look);
        }
        if (!ok) return 0;
        if (f == "MatchRace") fs.matchRace(esm_, base, look);
        else fs.matchFaceGeometry(esm_, base, look, float(argNum(c, 1)));
        log("  " + f + ": " + name(t) + " copia a " + name(src));
        view_.facesChanged();
        return 0;
    }
    if (f == "ApplyImageSpaceModifier" || f == "RemoveImageSpaceModifier") {
        const uint32_t imad = argForm(c, 0);
        view_.imageEffect(imad, name(imad), f[0] == 'A');
        if (f[0] == 'R') imageOn_.erase(imad);
        else {
            ImageEffect e;
            const bool ends = loadImageEffect(esm_, imad, e) && e.animated && e.duration > 0;
            imageOn_[imad] = ends ? time_ + e.duration : 1e300;
        }
        return 0;
    }
    if (f == "IsImageSpaceActive") {
        auto it = imageOn_.find(argForm(c, 0));
        return it != imageOn_.end() && it->second > time_;
    }
    if (f == "SetCellImageSpace") {
        const uint32_t cell = argForm(c, 0), imgs = argForm(c, 1);
        x_.cellImageSpace[cell] = imgs;
        log("  la celda " + name(cell) + " se ve con " + name(imgs));
        view_.cellImageSpace(cell, imgs);
        return 0;
    }
    if (f == "DisableNavMesh" || f == "EnableNavmesh" || f == "EnableNavMesh") {
        const uint32_t mesh = argForm(c, 0);
        if (f[0] == 'D') x_.navOff.insert(mesh);
        else x_.navOff.erase(mesh);
        nav().disabled = x_.navOff;
        log("  malla " + name(mesh) + (f[0] == 'D' ? " apagada" : " encendida"));
        return 0;
    }
    if (f == "TriggerLODApocalypse") {
        x_.lodApocalypse = true;
        log("  Megatón destruido en el horizonte");
        view_.lodApocalypse();
        if (trade && !visiting_) trade->megatonGone();
        return 0;
    }
    if (f == "PlayGroup") {
        if (T) {
            if (here(*T)) {
                const int group = int(argNum(c, 0));
                const auto was = animGroups_.find(t);  // hay guiones que lo repiten en cada fotograma
                if (trade && !visiting_ && (was == animGroups_.end() || was->second.first != group || time_ - was->second.second > 0.5)) trade->groupPlayed(t, group);
                animGroups_[t] = {group, time_}, showGroup(t);
            }
        }
        return 0;
    }
    if (f == "PlayIdle") {
        // El guion compilado lleva el nombre de la animación (texto), no su formulario
        const std::string idle = !c.args.empty() && c.args[0].kind == ScriptArg::kString ? c.args[0].str : name(argForm(c, 0));
        if (T && here(*T)) {
            const float d = gesture(t, idle, true);
            animUntil_[t] = idle.empty() ? 0 : time_ + (d < 0 ? 3.0f : d);  // hay guiones que esperan a que acabe
            animPlays_[t] = 2;
        }
        return 0;
    }
    if (f == "SetTalkingActivatorActor") {
        if (T) T->talkingActor = argForm(c, 0);
        return 0;
    }
    if (f == "Autosave" || f == "ForceSave") {
        autosavePending_ = true;
        return 0;
    }
    if (f == "PlaceAtMe") return double(placeAtMe(t, argForm(c, 0), std::max(1, int(argNum(c, 1)))));
    if (f == "SetObjectiveDisplayed") {
        std::pair<uint32_t, uint32_t> k{argForm(c, 0), uint32_t(argNum(c, 1))};
        const QuestObjective* o = objective(k.first, k.second);
        if (!o || rt_.completed(k.first)) return 0;
        // Enseñarlo o esconderlo lo deja sin cumplir; y enseñar uno arranca la misión
        if (argNum(c, 2) == 0) {
            objectivesShown_.erase(k);
            objectivesDone_.erase(k);
            return 0;
        }
        if (!objectivesShown_.insert(k).second) return 0;
        objectivesDone_.erase(k);
        rt_.startQuest(k.first);
        if (!o->text.empty()) {  // Aviso con el texto del objetivo
            MessageBox m;
            m.kind = MessageBox::kNotification;
            m.title = "Objective";
            m.text = gameTextToUtf8(reinterpret_cast<const uint8_t*>(o->text.data()), o->text.size());
            if (killUpdatesAt_ != time_) openMenu(m);  // KillQuestUpdates en este mismo momento: sin aviso
        }
        return 0;
    }
    if (f == "Activate") {
        if (!activating_.count(t)) log("  " + name(t) + ".Activate");
        // Dentro de su propio OnActivate, "Activate" es hacer lo de siempre (abrir la puerta...)
        if (activating_.count(t)) {
            RefState* a = ref(t);
            if (a && a->teleport && !crossed_) {
                useTeleportDoor(t);  // sigue en activating_: cruza sin volver a correr el guion
            } else if (a && a->actor && t != QuestRuntime::kPlayerRef && !isDead(t)) {
                startConversation(t, 0);
            } else defaultActivate(t);
        }
        else {
            RefState* a = ref(t);
            // "Activate" a secas desde otro bloque de su guion: lo de siempre. Con 1 detrás, su OnActivate
            // Una puerta "activada por el jugador" desde otro guion, sin el 1: se abre. Su OnActivate es para cuando la toca él, y solo
            // dice que se abre desde otro sitio: las palancas de los refugios 92, 101, 106 y 112 no abrían nada
            const bool opens = a && !a->teleport && argNum(c, 1) == 0 && argForm(c, 0) == QuestRuntime::kPlayerRef && isGate(*a);
            if (a && hasActivate(t) && !opens && !(t == c.self && argNum(c, 1) == 0)) {
                uint32_t who = argForm(c, 0) ? argForm(c, 0) : c.self ? c.self : QuestRuntime::kPlayerRef;
                activating_.insert(t);
                rt_.runObjectScript(t, a->script, kBlockOnActivate, who);
                activating_.erase(t);
            } else if (a && a->teleport) {
                // "Activate player" en la puerta de la cueva, al elegir salir del Refugio: es el jugador quien cruza
                const uint32_t who = argForm(c, 0);
                if ((!who || who == QuestRuntime::kPlayerRef) && a->enabled && tryLock(t)) crossDoor(t);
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

namespace f3 {
int GameWorld::detectionLevel(uint32_t observer, uint32_t target) {
    if (!target) target = QuestRuntime::kPlayerRef;
    if (!hooks_.combat || observer == target) return 3;
    if (!isActor(observer) || isDead(observer)) return 0;
    return hooks_.combat->detectionLevel(observer, target);
}
}  // namespace f3
