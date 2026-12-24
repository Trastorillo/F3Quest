// Versiones por defecto de los enchufes (hooks.h): lo mínimo para que las misiones avancen mientras los hilos
// personaje y combate no tengan las suyas.
#include "world/hooks.h"

#include <algorithm>
#include <cmath>

namespace f3 {
namespace {

// Valor de actor que no ha puesto nadie: S.P.E.C.I.A.L. (5-11) a 5, puntos de acción (12) 70, salud (16) 100,
// partes del cuerpo (25-31) sanas, habilidades (32-45) 15; lo demás 0
double defaultAV(int av) {
    if (av >= 5 && av <= 11) return 5;
    if (av == 16 || (av >= 25 && av <= 31)) return 100;
    if (av == 12) return 70;
    if (av >= 32 && av <= 45) return 15;
    return 0;
}

}  // namespace

// ------------------------------------------------------------------ ActorHooks

double ActorHooks::getBaseAV(uint32_t ref, int av) {
    auto it = base_.find({ref, av});
    return it == base_.end() ? defaultAV(av) : it->second;
}

double ActorHooks::getAV(uint32_t ref, int av) {
    auto it = damage_.find({ref, av});
    return getBaseAV(ref, av) - (it == damage_.end() ? 0.0 : it->second);
}

void ActorHooks::setAV(uint32_t ref, int av, double value) { base_[{ref, av}] = value; }
void ActorHooks::modAV(uint32_t ref, int av, double delta) { base_[{ref, av}] = getBaseAV(ref, av) + delta; }

void ActorHooks::restoreAV(uint32_t ref, int av, double amount) {
    double& d = damage_[{ref, av}];
    d = std::max(0.0, d - amount);
}

void ActorHooks::damageAV(uint32_t ref, int av, double amount) { damage_[{ref, av}] += amount; }

void ActorHooks::setSPECIALPoints(int points) {
    specialPoints_ = points;
    if (log) log("  (personaje) puntos S.P.E.C.I.A.L. para repartir: " + std::to_string(points));
}

void ActorHooks::setTagSkills(int count) {
    tagCount_ = count;
    if (log) log("  (personaje) habilidades destacadas por elegir: " + std::to_string(count));
}

void ActorHooks::setPlayerTagSkill(int av) {
    tags_.insert(av);
    if (log) log("  (personaje) habilidad destacada: " + std::to_string(av));
}

bool ActorHooks::isTagSkill(int av) { return tags_.count(av) != 0; }

void ActorHooks::addItem(uint32_t ref, uint32_t item, int count, bool silent) {
    (void)silent;
    if (!item || count <= 0) return;
    items_[ref][item] += count;
}

void ActorHooks::removeItem(uint32_t ref, uint32_t item, int count, bool silent) {
    (void)silent;
    auto& inv = items_[ref];
    auto it = inv.find(item);
    if (it == inv.end()) return;
    it->second -= count;
    if (it->second <= 0) {
        inv.erase(it);
        equipped_[ref].erase(item);
    }
}

void ActorHooks::removeAllItems(uint32_t ref, uint32_t dest) {
    auto inv = items_[ref];
    items_[ref].clear();
    equipped_[ref].clear();
    if (dest)
        for (const auto& [item, n] : inv) items_[dest][item] += n;
}

int ActorHooks::itemCount(uint32_t ref, uint32_t item) {
    auto r = items_.find(ref);
    if (r == items_.end()) return 0;
    auto it = r->second.find(item);
    return it == r->second.end() ? 0 : it->second;
}

void ActorHooks::equipItem(uint32_t ref, uint32_t item, bool noUnequip, bool silent) {
    (void)noUnequip;
    (void)silent;
    if (itemCount(ref, item) <= 0) addItem(ref, item, 1, true);  // EquipItem de algo que no tiene: se le da
    equipped_[ref].insert(item);
}

std::vector<uint32_t> ActorHooks::itemsOf(uint32_t ref) {
    std::vector<uint32_t> out;
    if (auto it = items_.find(ref); it != items_.end())
        for (const auto& [item, n] : it->second) out.push_back(item);
    return out;
}

void ActorHooks::unequipItem(uint32_t ref, uint32_t item, bool silent) {
    (void)silent;
    equipped_[ref].erase(item);
}

bool ActorHooks::isEquipped(uint32_t ref, uint32_t item) {
    auto it = equipped_.find(ref);
    return it != equipped_.end() && it->second.count(item);
}

std::vector<uint32_t> ActorHooks::equipped(uint32_t ref) {
    auto it = equipped_.find(ref);
    if (it == equipped_.end()) return {};
    return {it->second.begin(), it->second.end()};
}

// ------------------------------------------------------------------ CombatHooks

void CombatHooks::tick(float dt) {
    if (autoKillSeconds <= 0) return;
    std::vector<uint32_t> die;
    lookTime_ += dt;
    if (autoFights && query && lookTime_ > 1) {
        lookTime_ = 0;
        std::vector<uint32_t> near = query->actorsInPlayerCell();
        near.push_back(kHookPlayerRef);
        for (uint32_t a : near) {
            if (a == kHookPlayerRef || fighting_.count(a) || dead_.count(a) || query->actorValue(a, 0) < 1 ||
                query->isUnconscious(a) || isRestrained(a))
                continue;
            float p[3], q[3];
            if (!query->refPos(a, p)) continue;
            for (uint32_t b : near) {
                if (b == a || dead_.count(b) || !query->hostile(a, b) || !query->refPos(b, q)) continue;
                const float dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
                if (dx * dx + dy * dy > 1500.0f * 1500.0f || dz * dz > 400.0f * 400.0f) continue;
                startCombat(a, b);
                break;
            }
        }
        // Entre ellos: al cabo del tiempo cae el que es enemigo del jugador; si no se puede, el atacado
        std::vector<std::pair<uint32_t, uint32_t>> fallen;
        for (const auto& [a, target] : fighting_) {
            if (target == kHookPlayerRef || dead_.count(a) || ++fightTime_[a] <= autoKillSeconds * 2) continue;
            if (query->hostile(a, kHookPlayerRef) && !query->isEssential(a)) die.push_back(a);
            else if (!query->isEssential(target)) fallen.emplace_back(target, a);
            else fightTime_[a] = 0;
        }
        for (const auto& [who, by] : fallen) {
            if (log) log("  (combate por defecto) " + query->editorId(by) + " vence a " + query->editorId(who));
            kill(who, by);
        }
    }
    for (auto& [a, target] : fighting_) {
        if (target != kHookPlayerRef || dead_.count(a)) continue;
        float& t = fightTime_[a];
        t += dt;
        if (t >= autoKillSeconds) die.push_back(a);
    }
    for (uint32_t a : die) {
        if (query && query->isEssential(a)) {
            stopCombat(a);
            continue;
        }
        if (log) log("  (combate por defecto) el jugador vence a " + (query ? query->editorId(a) : std::to_string(a)));
        kill(a, kHookPlayerRef);
    }
}

void CombatHooks::startCombat(uint32_t actor, uint32_t target) {
    if (frozen_) return;
    if (dead_.count(actor)) return;
    if (!target) target = kHookPlayerRef;
    if (dead_.count(target)) return;
    bool was = fighting_.count(actor) != 0;
    fighting_[actor] = target;
    if (!was) {
        fightTime_[actor] = 0;
        if (events) events->combatStarted(actor, target);
    }
}

void CombatHooks::stopCombat(uint32_t actor) {
    if (!fighting_.erase(actor)) return;
    fightTime_.erase(actor);
    if (events) events->combatEnded(actor);
}

void CombatHooks::stopCombatAlarm(uint32_t actor) {
    std::vector<uint32_t> all{actor};
    for (const auto& [a, t] : fighting_)
        if (t == actor && a != actor) all.push_back(a);
    for (uint32_t a : all) stopCombat(a);
}

bool CombatHooks::isInCombat(uint32_t actor) { return fighting_.count(actor) != 0; }

uint32_t CombatHooks::combatTarget(uint32_t actor) {
    auto it = fighting_.find(actor);
    return it == fighting_.end() ? 0 : it->second;
}

bool CombatHooks::isCombatTarget(uint32_t ref) {
    for (const auto& [a, t] : fighting_)
        if (t == ref) return true;
    return false;
}

bool CombatHooks::isDead(uint32_t ref) { return dead_.count(ref) != 0; }

int CombatHooks::deadCount(uint32_t base) {
    int n = 0;
    for (uint32_t r : dead_)
        if (query && query->refBase(r) == base) ++n;
    return n;
}

void CombatHooks::kill(uint32_t ref, uint32_t killer) {
    if (!dead_.insert(ref).second) return;
    fighting_.erase(ref);
    fightTime_.erase(ref);
    // Quien luchaba contra él se queda sin objetivo
    std::vector<uint32_t> idle;
    for (const auto& [a, t] : fighting_)
        if (t == ref) idle.push_back(a);
    for (uint32_t a : idle) stopCombat(a);
    if (events) events->actorDied(ref, killer);
}

void CombatHooks::resurrect(uint32_t ref) { dead_.erase(ref); }

void CombatHooks::fireWeapon(uint32_t actor, uint32_t weapon, uint32_t target) {
    (void)weapon;
    if (target && target != kHookPlayerRef && query && query->isActor(target) && !isDead(target) && !query->isEssential(target)) kill(target, actor);
}

}  // namespace f3
