// Caída con física de los muertos: cuándo empieza, cuántos a la vez, quién vuelve a moverse y cómo queda guardada.
// La simulación está en world/ragdoll.*
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "world/actor.h"
#include "world/combat.h"

namespace f3 {

namespace {
const ActorRig* rigOf(const Combatant& c) {
    if (!c.scene || c.placement < 0) return nullptr;
    const Placement& p = c.scene->placements[size_t(c.placement)];
    const int ri = p.model >= 0 && size_t(p.model) < c.scene->modelRig.size() ? c.scene->modelRig[size_t(p.model)] : -1;
    return ri < 0 ? nullptr : &c.scene->rigs[size_t(ri)];
}
}  // namespace

void CombatWorld::drivenPose(const Combatant& c, const ActorRig& rig, CombatAnimState& st, std::vector<NifXform>& world) const {
    if (c.ragdoll) c.ragdoll->pose(c.scene->placements[size_t(c.placement)].m, world);
    else combatPose(rig, st, world);
}

bool CombatWorld::startRagdoll(Combatant& c, const float* velocity) {
    if (!ragdollLimits.on || c.off || c.ashed || !c.scene || c.placement < 0) return false;
    if (haveInput_) {
        const float d[3] = {c.pos[0] - input_.feet[0], c.pos[1] - input_.feet[1], c.pos[2] - input_.feet[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > ragdollLimits.maxDistance * ragdollLimits.maxDistance) return false;
    }
    const ActorRig* rig = rigOf(c);
    if (!rig || !rig->skeleton || !rig->skeleton->ragdoll) return false;
    int active = 0;
    Combatant* oldest = nullptr;
    for (Combatant& o : actors_) {
        if (!o.ragdoll || o.ragdoll->frozen()) continue;
        ++active;
        // Se puede parar ya al que casi ha terminado; a uno en el aire, no: se quedaría colgado
        if (!o.ragdoll->grabbed() && o.ragdoll->age() > 1.0f && o.ragdoll->maxSpeed() < 40 &&
            (!oldest || o.ragdoll->age() > oldest->ragdoll->age()))
            oldest = &o;
    }
    if (active >= ragdollLimits.maxActive) {
        if (!oldest) return false;
        oldest->ragdoll->freeze();
    }
    std::vector<NifXform> world;
    if (c.driven) {
        CombatAnimState st = c.anim;
        combatPose(*rig, st, world);
    } else {
        restWorld(c, world);
    }
    c.ragdoll = Ragdoll::create(*rig->skeleton, world, c.scene->placements[size_t(c.placement)].m);
    if (!c.ragdoll) return false;
    c.driven = true;
    if (velocity) c.ragdoll->addVelocity(velocity);
    ++ragdollStats_.started;
    return true;
}

bool CombatWorld::wakeRagdoll(Combatant& c) {
    if (c.state != Combatant::kDead) return false;
    if (!c.ragdoll) return startRagdoll(c, nullptr);
    if (!c.ragdoll->frozen()) return true;
    int active = 0;
    for (const Combatant& o : actors_) active += o.ragdoll && !o.ragdoll->frozen();
    if (active >= ragdollLimits.maxActive) return false;
    c.ragdoll->wake();
    return true;
}

void CombatWorld::bodyHit(Combatant& c, const float at[3], const float dir[3], float damage) {
    if (c.ashed || !wakeRagdoll(c)) return;
    // Lo que mueve a una persona; a una criatura muy pesada, menos
    const float dv = std::clamp(20.0f + damage * 3.0f, 30.0f, 300.0f);
    const float k = dv * std::min(100.0f, c.ragdoll->mass());
    const float mo[3] = {dir[0] * k, dir[1] * k, dir[2] * k};
    c.ragdoll->hit(at, mo);
}

void CombatWorld::followBody(Combatant& c) {
    float root[3];
    c.ragdoll->rootPos(root);
    c.pos[0] = root[0], c.pos[1] = root[1], c.pos[2] = c.ragdoll->lowest();
    writePlacement(c);
    Placement& p = c.scene->placements[size_t(c.placement)];
    std::memcpy(p.center, root, sizeof(p.center));  // para no pintarlo si no se ve
}

void CombatWorld::updateGrab() {
    const bool pressed = input_.grab && input_.handPose && haveInput_ && !playerDead_ && vatsMode_ == 0;
    if (!pressed) {
        if (Combatant* c = grabbed_ ? combatant(grabbed_) : nullptr; c && c->ragdoll) c->ragdoll->release();
        grabbed_ = 0;
        grabWas_ = false;
        return;
    }
    if (!grabWas_) {
        grabWas_ = true;
        for (Combatant& c : actors_) {
            if (c.state != Combatant::kDead || c.off || c.ashed) continue;
            const float dx = c.pos[0] - input_.hand[0], dy = c.pos[1] - input_.hand[1], reach = c.height + c.radius;
            if (dx * dx + dy * dy > reach * reach || !wakeRagdoll(c)) continue;
            if (!c.ragdoll->grab(input_.hand, 9.0f)) continue;  // ~13 cm; si no llega, se vuelve a parar sola
            grabbed_ = c.ref;
            if (onHaptic) onHaptic(0.3f, 0.05f);
            break;
        }
    }
    if (Combatant* c = grabbed_ ? combatant(grabbed_) : nullptr) {
        if (c->ragdoll && c->ragdoll->grabbed()) c->ragdoll->moveGrab(input_.hand);
        else grabbed_ = 0;
    }
}

void CombatWorld::updateRagdolls(float dt) {
    updateGrab();
    ragdollStats_.active = 0;
    const auto t0 = std::chrono::steady_clock::now();
    auto gather = [this](const float lo[3], const float hi[3], std::vector<CollisionTri>& out) {
        for (const Area& a : areas_)
            if (a.cw) a.cw->trianglesIn(lo, hi, out);
    };
    for (Combatant& c : actors_) {
        if (!c.ragdoll) continue;
        if (c.ashed) {
            c.ragdoll.reset();
            continue;
        }
        // Un guion lo ha llevado a otro sitio (MoveTo): el cuerpo va con él
        const float* m = c.scene->placements[size_t(c.placement)].m;
        const float moved[3] = {m[12] - c.pos[0], m[13] - c.pos[1], m[14] - c.pos[2]};
        if (moved[0] * moved[0] + moved[1] * moved[1] + moved[2] * moved[2] > 1) {
            c.ragdoll->translate(moved);
            for (int i = 0; i < 3; ++i) c.pos[i] = m[12 + i];
        }
        if (c.off || c.ragdoll->frozen()) continue;
        ++ragdollStats_.active;
        c.ragdoll->step(dt, gather);
        followBody(c);
        if (!c.ragdoll->frozen()) continue;
        lying_[c.ref] = uint8_t((c.ragdoll->faceUp() ? 1 : 0) | (c.ragdoll->leftUp() ? 2 : 0));
        const Ragdoll::Cost& k = c.ragdoll->cost();
        char line[200];
        std::snprintf(line, sizeof(line), "  caída de %s: %.1f s, %zu cuerpos, %zu triángulos, media %.0f us, peor %.0f us",
                      c.edid.c_str(), c.ragdoll->age(), c.ragdoll->bodyCount(), k.tris, k.total / std::max(1, k.steps), k.worst);
        say(line);
    }
    if (ragdollStats_.active) {
        ragdollStats_.lastUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        ragdollStats_.worstUs = std::max(ragdollStats_.worstUs, ragdollStats_.lastUs);
        ragdollStats_.totalUs += ragdollStats_.lastUs;
        ++ragdollStats_.frames;
    }
}

void CombatWorld::keepRagdoll(const Combatant& c) {
    if (!c.ragdoll) return;
    Fallen f;
    std::memcpy(f.pos, c.pos, sizeof(f.pos));
    f.yaw = c.yaw;
    const ActorRig* rig = rigOf(c);
    if (!rig || !rig->skeleton) return;
    c.ragdoll->save(*rig->skeleton, f.pos, f.bodies);
    fallen_[c.ref] = std::move(f);
}

void CombatWorld::restoreRagdoll(Combatant& c) {
    auto it = fallen_.find(c.ref);
    const ActorRig* rig = rigOf(c);
    if (it == fallen_.end() || !rig || !rig->skeleton || !rig->skeleton->ragdoll) return;
    std::vector<NifXform> world;
    CombatAnimState st = c.anim;
    combatPose(*rig, st, world);
    auto rd = Ragdoll::restore(*rig->skeleton, world, c.scene->placements[size_t(c.placement)].m, it->second.pos, it->second.bodies);
    if (!rd) return;
    std::memcpy(c.pos, it->second.pos, sizeof(c.pos));
    c.yaw = it->second.yaw;
    c.ragdoll = std::move(rd);
    followBody(c);
}

}  // namespace f3
