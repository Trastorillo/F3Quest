// Los gestos que cada uno hace por su cuenta: al hablar, al escuchar, comiendo, sentado o de pie sin hacer nada, al coger
// algo, al recibir un golpe en una parte tullida y en plena pelea. También las criaturas, cada una con los suyos.
// Sin el ajuste Extra Gestures (GameWorld::moreGestures), solo las personas al hablar, al comer y sentadas.
//
// Como en el original, salen del árbol IDLE del ESM: el primer nodo cuyas condiciones se cumplen. Se elige al empezar cada
// frase (quien habla y quien escucha) y, si no, en cuanto se acaba el anterior. Comiendo, un bocado cada 1 a 6 s. Quien
// tiene sus propios gestos en el paquete (IDLA) solo hace esos.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "data/esm.h"
#include "world/game_world.h"
#include "world/script_edits.h"

namespace f3 {

namespace {
constexpr float kMannerReach = 2000;  // más lejos del jugador nadie hace gestos (fAIIdleAnimationDistance)
// Lo que pasa entre un gesto al azar y el siguiente. fAIIdleWaitTime: no está en los datos, lo trae el programa
constexpr double kIdleWait = 1;
constexpr float kLowItem = 30;  // por encima de los pies, ya no se agacha a cogerlo
constexpr uint8_t kPackEat = 3;
constexpr uint32_t kDefaultFood = 18;  // DOBJ: lo que come quien no lleva nada de comer

uint32_t rd32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
}  // namespace

bool GameWorld::formIs(uint32_t form, uint32_t what) {
    if (!form || form == what) return form != 0;
    const Record* r = esm_.byFormId(what);
    if (!r || r->type != fourcc("FLST")) return false;
    const auto [it, fresh] = formLists_.try_emplace(what);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (fresh && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("LNAM") && s.size >= 4) it->second.push_back(rd32(s.data));
    if (std::find(it->second.begin(), it->second.end(), form) != it->second.end()) return true;
    const std::vector<uint32_t> more = addedForms(what);
    return std::find(more.begin(), more.end(), form) != more.end();
}

bool GameWorld::endlessIdle(const std::string& idle) {
    const auto [it, fresh] = endlessIdles_.try_emplace(idle, false);
    const Record* r = fresh ? esm_.byEditorId(idle) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && r->type == fourcc("IDLE") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("DATA") && s.size >= 3) it->second = s.data[2] == 255;
    return it->second;
}

// En una charla con otro, o con el jugador (también con el menú de temas delante). Un Say o un SayTo sueltos no lo son
uint32_t GameWorld::talkingWith(uint32_t id) {
    if (!id || id == QuestRuntime::kPlayerRef) return 0;
    if (id == conversation_) return QuestRuntime::kPlayerRef;
    for (const Talk& t : talks_)
        if (t.scene && t.target && t.target != QuestRuntime::kPlayerRef && (t.speaker == id || t.target == id))
            return t.speaker == id ? t.target : t.speaker;
    return 0;
}

bool GameWorld::lineIdle(uint32_t idle, uint32_t who, uint32_t other) {
    idleAllowed(idle, who);  // lo lee; aquí solo cuentan las suyas, no las de sus padres en el árbol
    for (const std::vector<Condition>& g : idleNodes_[idle].groups)
        if (!evalConditions(g, who, other, rt_)) return false;
    return true;
}

// El árbol de su esqueleto: las personas, todas el mismo; las criaturas, el de su carpeta
const std::vector<size_t>& GameWorld::idleRootsOf(uint32_t id) {
    static const std::vector<size_t> none;
    loadSeatIdles();
    const RefState* a = ref(id);
    if (!a || !a->actor) return none;
    std::string folder = a->creature ? hooks_.combat->animFolder(id) : "characters\\_male";
    for (char& c : folder) c = char(std::tolower(uint8_t(c)));
    const auto it = idleRoots_.find(folder);
    return it == idleRoots_.end() ? none : it->second;
}

const GameWorld::SeatIdle* GameWorld::pickManner(const MannerAsk& ask, uint32_t other) {
    const std::vector<size_t>& roots = idleRootsOf(ask.who);
    const uint32_t id = ask.who;
    mannerAsk_ = ask;
    bool stop = false;
    // hit: alguna condición del camino pregunta por el golpe. Recibiendo uno, los demás gestos no valen
    const std::function<const SeatIdle*(size_t, bool)> look = [&](size_t i, bool hit) -> const SeatIdle* {
        const SeatIdle& n = seatIdles_[i];
        hit = hit || n.hit;
        for (const std::vector<Condition>& g : n.groups)
            if (!evalConditions(g, id, other, rt_)) return nullptr;
        for (size_t k : n.kids) {
            const SeatIdle* in = look(k, hit);
            if (in || stop) return in;
        }
        if (!n.kf.empty()) {
            if (ask.hit >= 0 && !hit) return nullptr;
            const auto r = idleRest_.find({id, n.id});
            return r == idleRest_.end() || time_ >= r->second ? &n : nullptr;
        }
        stop = n.stops;
        return nullptr;
    };
    const SeatIdle* out = nullptr;
    for (size_t k = 0; k < roots.size() && !out && !stop; ++k)
        if (moreGestures || seatIdles_[roots[k]].basic) out = look(roots[k], false);
    mannerAsk_ = MannerAsk();
    return out;
}

// Le han dado en una parte que ya tiene tullida: el gesto con el que lo acusa
std::string GameWorld::hitIdle(uint32_t id, int limb) {
    const RefState* a = ref(id);
    if (!a || limb < 0 || a->sittingOn || isUnconscious(id)) return {};
    MannerAsk ask;
    ask.who = id, ask.hit = limb;
    const SeatIdle* n = pickManner(ask, 0);
    return n ? n->kf : std::string();
}

// Antes de coger algo, el gesto de agacharse o alargar la mano. true: ya lo ha hecho (o no tiene)
bool GameWorld::grabbed(uint32_t id) {
    const auto f = fetching_.find(id);
    const RefState* a = ref(id);
    const RefState* item = f == fetching_.end() ? nullptr : ref(f->second);
    if (!moreGestures || !a || !item || !item->enabled) return true;
    if (const auto g = grabUntil_.find(id); g != grabUntil_.end()) {
        if (time_ < g->second) return false;
        grabUntil_.erase(g);
        return true;
    }
    MannerAsk ask;
    ask.who = id, ask.item = item->base, ask.grab = true;
    ask.level = item->pos[2] - a->pos[2] < kLowItem ? 0 : 1;
    const SeatIdle* n = pickManner(ask, 0);
    const float d = n ? gesture(id, name(n->id)) : 0;
    if (d <= 0) return true;
    grabUntil_[id] = time_ + d;
    return false;
}

// Peleando: amenazas de las criaturas, y encogerse quien huye y ya no tiene a dónde ir. Los pinta el combate
void GameWorld::fightManner(uint32_t id, const RefState& a) {
    double& next = fightNext_[id];
    if (!hooks_.combat->taunt(id, "")) next = time_ + kIdleWait;  // cuenta desde que se queda quieto
    if (time_ < next) return;
    next = time_ + kIdleWait;
    MannerAsk ask;
    ask.who = id, ask.cower = hooks_.combat->cowering(id);
    if (!a.creature && !ask.cower) return;
    const SeatIdle* n = pickManner(ask, 0);
    if (n && hooks_.combat->taunt(id, n->kf) && n->rest > 0) idleRest_[{id, n->id}] = time_ + n->rest;
}

// Lo que come: lo que dice el paquete; si no, algo de comer que lleve; si no, algo de la lista del juego. No se gasta
uint32_t GameWorld::mealOf(uint32_t id, const Package& p) {
    const auto food = [&](uint32_t form) {
        const Record* r = esm_.byFormId(form);
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (!r || r->type != fourcc("ALCH") || !esm_.subRecords(*r, subs, scratch)) return false;
        return std::any_of(subs.begin(), subs.end(), [](const SubRecord& s) { return s.type == fourcc("ENIT") && s.size >= 5 && (s.data[4] & 2); });
    };
    if (p.targetType == 1)
        if (const Record* r = esm_.byFormId(p.target); r && r->type == fourcc("ALCH")) return p.target;
    for (uint32_t i : hooks_.actors->itemsOf(id))
        if (food(i)) return i;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm_.records()) {
        if (r.type != fourcc("DOBJ") || !esm_.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            if (s.type != fourcc("DATA") || s.size < 4 * (kDefaultFood + 1)) continue;
            const uint32_t list = rd32(s.data + 4 * kDefaultFood);
            formIs(1, list);  // la lee
            const std::vector<uint32_t>& all = formLists_[list];
            if (!all.empty()) return all[size_t(std::rand()) % all.size()];
        }
    }
    return 0;
}

void GameWorld::runManner(uint32_t id, bool now) {
    const RefState* a = ref(id);
    if (!a || !a->actor || id == QuestRuntime::kPlayerRef) return;
    const auto had = manners_.find(id);
    if (a->creature && !moreGestures && had == manners_.end()) return;
    const float* me = player().pos;
    const bool near = a->enabled && here(*a) && !hooks_.combat->isDead(id) && !x_.noAi.count(id) &&
                      std::hypot(std::hypot(a->pos[0] - me[0], a->pos[1] - me[1]), a->pos[2] - me[2]) < kMannerReach;
    const bool fights = near && hooks_.combat->isInCombat(id);
    if (fights && moreGestures) fightManner(id, *a);
    const uint32_t other = talkingWith(id);
    const Package* p = a->current ? package(a->current) : nullptr;
    const auto walk = walkers_.find(id);
    const bool still = walk == walkers_.end() || walk->second.speed <= 0;
    const bool seated = a->sittingOn && a->sitStep == kSeated && !a->sitLeave;
    const auto at = roam_.find(id);
    const bool posing = at != roam_.end() && at->second.posing;
    const bool off = near && moreGestures && x_.unconscious.count(id);  // sin sentido: solo los robots tienen su postura de apagados
    SeatSpot spot;
    bool can = near && !fights && (moreGestures || (!a->creature && !isUnconscious(id))) && (!a->sittingOn || (seated && seatSpot(a->sittingOn, a->sitPlace, spot) && spot.seat())) && !(p && !p->idles.empty() && !off) &&
               !hooks_.combat->isRestrained(id) && !hooks_.combat->knockedState(id);
    const bool eat = can && !off && p && p->type == kPackEat && !a->packageDone && (seated || (!a->furnitureGoal && a->arrivedAt == a->current && still));
    // De pie y parado, aunque no hable ni coma: fumar, rascarse, mirar a los lados. En un marcador de gestos, los del marcador
    can = can && (seated || (still && (other || eat || (moreGestures && !posing && !a->furnitureGoal))));
    if (!can || (had != manners_.end() && ((had->second.talk && !other) || (had->second.off && !off)))) {
        if (had == manners_.end()) return;
        const bool mine = had->second.mine && !seatBusy(*a) && time_ < gestureUntil_[id];
        const bool talked = had->second.talk;
        manners_.erase(had);
        if (mine) gesture(id, "");
        if (const auto r = roam_.find(id); talked && r != roam_.end()) r->second.idle = 0;  // en un marcador, sigue con lo suyo
        return;
    }
    if (barTalk_ == id || speechIdles_.count(id)) return;  // el camarero en la barra, o el gesto de la frase
    if (!now && time_ < gestureUntil_[id]) return;
    Manner& m = manners_[id];
    m.talk = other != 0;
    if (!eat) m.item = 0;
    else if (!m.item) m.item = mealOf(id, *p), m.bite = 0;
    if (eat && !other) {
        if (time_ < m.bite) return;
    }
    MannerAsk ask;
    ask.who = id, ask.item = m.item, ask.talk = other != 0, ask.eat = eat;
    const SeatIdle* n = pickManner(ask, other);
    if (n && off && !n->off) n = nullptr;
    if (!n) {
        if (!now) gestureUntil_[id] = time_ + kIdleWait;
        return;
    }
    const float d = gesture(id, name(n->id));
    m.off = off;
    if (off && d > 0) gestureUntil_[id] = 1e18;  // hasta que lo enciendan: el que se hace una vez se queda en su final
    if (!other && !eat && !seated && !off && d > 0 && gestureUntil_[id] < 1e17) gestureUntil_[id] += kIdleWait;
    m.mine = d > 0;
    if (n->rest > 0) idleRest_[{id, n->id}] = time_ + n->rest;
    if (eat && !other) m.bite = time_ + std::max(d, 0.0f) + 1 + double(std::rand() % 1000) / 200;
}

void GameWorld::runManners() {
    const std::set<uint32_t> now = std::move(mannerNow_);
    mannerNow_.clear();
    const std::vector<uint32_t> list = actors_;
    for (uint32_t id : list) runManner(id, now.count(id) != 0);
}

}  // namespace f3
