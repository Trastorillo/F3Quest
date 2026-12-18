// Compañeros del jugador: Dogmeat y los que se contratan (Charon, Fawkes, Jericho, Clover, Butch, Cross, RL-3...).
// Todo lo de contratarlos, esperar, las tácticas y despedirlos lo llevan los guiones del juego (misión Followers y
// sus diálogos); aquí está lo que el motor pone de su parte: quién sigue al jugador y cómo.
#include <cmath>
#include <functional>
#include <cstring>
#include <set>

#include "world/inventory.h"

#include "world/game_world.h"
#include "world/savegame.h"

namespace f3 {
namespace {
constexpr uint8_t kFollow = 1, kAccompany = 7;
}

bool GameWorld::followsPlayer(uint32_t id) {
    RefState* a = ref(id);
    if (!a || !a->actor) return false;
    const Package* p = package(a->current);
    return p && (p->type == kFollow || p->type == kAccompany) && p->target == QuestRuntime::kPlayerRef;
}

void GameWorld::runInfoScript(const DialogInfo& in, uint32_t speaker) {
    rt_.runResultScript(in.beginScript, speaker, "INFO " + name(in.formId) + " (a mano)");
    rt_.runResultScript(in.endScript, speaker, "INFO " + name(in.formId) + " (a mano, al acabar)");
}

// Paquete de buscar un objeto: el más cercano que encaje, dentro del radio del paquete. PTDT 0: esa referencia;
// 1: esa base; 2: un tipo (2 armadura, 3 libros, 9 varios, 12 armas, 13 munición, 16 llaves, 17 ayuda o químicos,
// 18 comida, 19/20 ropa, 21 armas a distancia, 22 cuerpo a cuerpo). 0 si no es de objetos o no hay ninguno.
uint32_t GameWorld::findItem(const RefState& a, const Package& p) {
    if (p.targetType == 0) {
        RefState* r = p.target ? ref(p.target) : nullptr;
        return r && r->enabled && isItem(p.target) && sameSpace(*r, a) ? p.target : 0;
    }
    if (p.targetType == 1 && !ItemDb::isItemType(esm_.byFormId(p.target) ? esm_.byFormId(p.target)->type : 0)) return 0;
    if (p.targetType == 2 && !(p.target == 2 || p.target == 3 || p.target == 9 || (p.target >= 12 && p.target <= 13) ||
                               (p.target >= 16 && p.target <= 22)))
        return 0;
    auto fits = [&](const RefState& r) {
        if (p.targetType == 1) return r.base == p.target;
        const uint32_t t = r.baseType;
        switch (p.target) {
            case 2: case 19: case 20: return t == fourcc("ARMO");
            case 3: return t == fourcc("BOOK");
            case 9: return t == fourcc("MISC");
            case 12: case 21: case 22: return t == fourcc("WEAP");
            case 13: return t == fourcc("AMMO");
            case 16: return t == fourcc("KEYM");
            case 17: case 18: {
                if (t != fourcc("ALCH")) return false;
                // ENIT: valor (4) y banderas (1): 0x02 comida
                bool food = false;
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (const Record* b = esm_.byFormId(r.base); b && esm_.subRecords(*b, subs, scratch))
                    for (const SubRecord& x : subs)
                        if (x.type == fourcc("ENIT") && x.size >= 5) food = (x.data[4] & 0x02) != 0;
                return food == (p.target == 18);
            }
            default: return false;
        }
    };
    float c[3];
    std::memcpy(c, a.pos, sizeof(c));
    if (p.locType == 0 && p.locRef)
        if (RefState* m = ref(p.locRef)) std::memcpy(c, m->pos, sizeof(c));
    const float r = p.radius > 0 ? p.radius : 2000.0f;
    std::set<uint32_t> taken;
    for (const auto& [who, item] : fetching_)
        if (who != a.ref) taken.insert(item);
    uint32_t best = 0;
    float bestD = r * r;
    for (uint32_t id : hereRefs_) {
        RefState* s = ref(id);
        if (!s || !s->enabled || !isItem(id) || !sameSpace(*s, a) || taken.count(id) || !fits(*s)) continue;
        const float dx = s->pos[0] - c[0], dy = s->pos[1] - c[1], d = dx * dx + dy * dy;
        if (d < bestD) bestD = d, best = id;
    }
    return best;
}

// Ha llegado al objeto: lo coge (lo lleva encima; el guion se lo da luego al jugador con RemoveAllItems)
void GameWorld::fetchArrived(uint32_t actor) {
    auto it = fetching_.find(actor);
    if (it == fetching_.end()) return;
    const uint32_t item = it->second;
    fetching_.erase(it);
    RefState* s = ref(item);
    if (!s || !s->enabled) return;
    const int n = std::max(1, s->count);
    hooks_.actors->addItem(actor, s->base, n, false);
    setEnabled(item, false);
    log("  " + name(actor) + " coge " + name(s->base) + (n > 1 ? " x" + std::to_string(n) : ""));
}

// Pasa a ser compañero del jugador: el paquete que le hubiera puesto un guion (Butch en el bar de Rivet City) deja
// paso a los suyos de seguir al jugador, que el diálogo de contratarle elige con sus variables
void GameWorld::teammateChanged(uint32_t actor, bool on) {
    log("  " + name(actor) + (on ? " va con el jugador" : " deja de ir con el jugador") + " (SetPlayerTeammate)");
    RefState* a = ref(actor);
    if (!on || !a || !a->package) return;
    log("  " + name(actor) + " deja su paquete de guion " + name(a->package) + " (ahora va con el jugador)");
    a->package = 0;
}

// Wait <paquete>: se queda parado mientras siga en ese paquete (Cherry, el doctor Li en el túnel), hasta StopWaiting
void GameWorld::waitIn(uint32_t actor, uint32_t pkg, bool on) {
    if (on) waiting_[actor] = pkg;
    else if (auto it = waiting_.find(actor); it != waiting_.end() && (!pkg || it->second == pkg)) waiting_.erase(it);
    evaluatePackage(actor);
}

bool GameWorld::waitingIn(uint32_t actor, uint32_t pkg) const {
    auto it = waiting_.find(actor);
    return it != waiting_.end() && it->second == pkg;
}

// EnterTrigger: la caja (la referencia enlazada de otro disparador, MS06) corre su OnTriggerEnter como si who entrara
void GameWorld::enterTrigger(uint32_t trigger, uint32_t who) {
    constexpr int kOnTriggerEnter = 26;
    RefState* s = ref(trigger);
    if (!s || !s->script || !rt_.scriptHasBlock(s->script, kOnTriggerEnter)) return;
    log("  " + name(trigger) + ": entra " + name(who) + " (EnterTrigger)");
    rt_.runObjectScript(trigger, s->script, kOnTriggerEnter, who ? who : QuestRuntime::kPlayerRef);
}

bool GameWorld::isGreetingPlayer(uint32_t actor) {
    const uint32_t greeting = greetingTopic();
    for (const Talk& t : talks_)
        if (t.speaker == actor && t.target == QuestRuntime::kPlayerRef && t.topic == greeting) return true;
    return false;
}

// Grupo de combate: él (si lucha) y los que luchan con él, del mismo bando (aliados o compañeros del jugador) y
// cerca (4000); sus objetivos, los distintos a los que atacan
namespace {
std::vector<uint32_t> combatGroup(GameWorld& w, CombatHooks& c, const std::vector<uint32_t>& here, uint32_t actor,
                                  const float at[3], std::function<bool(uint32_t)> pos) {
    std::vector<uint32_t> out;
    if (!c.isInCombat(actor)) return out;
    out.push_back(actor);
    for (uint32_t id : here) {
        if (id == actor || !c.isInCombat(id) || c.isDead(id)) continue;
        float p[3];
        if (!pos(id) || !w.refPos(id, p)) continue;
        const float dx = p[0] - at[0], dy = p[1] - at[1];
        if (dx * dx + dy * dy > 4000.0f * 4000.0f) continue;
        if (w.reaction(actor, id) >= 2 || w.reaction(id, actor) >= 2) out.push_back(id);
    }
    return out;
}
}  // namespace

int GameWorld::groupMemberCount(uint32_t actor) {
    float at[3];
    if (!refPos(actor, at)) return 0;
    return int(combatGroup(*this, *hooks_.combat, hereRefs_, actor, at, [&](uint32_t id) { return isActor(id); }).size());
}

int GameWorld::groupTargetCount(uint32_t actor) {
    float at[3];
    if (!refPos(actor, at)) return 0;
    std::set<uint32_t> targets;
    for (uint32_t id : combatGroup(*this, *hooks_.combat, hereRefs_, actor, at, [&](uint32_t i) { return isActor(i); }))
        if (uint32_t t = hooks_.combat->combatTarget(id)) targets.insert(t);
    return int(targets.size());
}

// Lo de los compañeros que va en la partida (sección CMPN): quién espera con Wait y qué va a buscar cada uno
template <class A>
void GameWorld::persistCompanions(A& a) {
    io(a, waiting_, fetching_);
}
template void GameWorld::persistCompanions(SaveWriter&);
template void GameWorld::persistCompanions(SaveReader&);

}  // namespace f3
