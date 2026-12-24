#include "world/door_anim.h"

#include <algorithm>
#include <map>
#include <string>

#include "world/collision.h"

namespace f3 {

const KfAnim* DoorAnimator::animFor(const CellScene& sc, int placement, bool open, bool* reverse) {
    if (reverse) *reverse = false;
    if (placement < 0 || size_t(placement) >= sc.placements.size()) return nullptr;
    size_t mi = size_t(sc.placements[size_t(placement)].model);
    if (mi >= sc.modelAnims.size() || !sc.modelAnims[mi]) return nullptr;
    const NifSequences& seqs = *sc.modelAnims[mi];
    if (const NifSequence* s = seqs.find(open ? "Open" : "Close")) return &s->anim;
    // Solo trae una de las dos: la otra es la misma hacia atrás
    if (const NifSequence* s = seqs.find(open ? "Close" : "Open")) {
        if (reverse) *reverse = true;
        return &s->anim;
    }
    return nullptr;
}

bool DoorAnimator::start(const CellScene& sc, int placement, bool open) {
    bool reverse = false;
    const KfAnim* anim = animFor(sc, placement, open, &reverse);
    if (!anim || anim->duration <= 0) return false;
    State& s = states_[placement];
    float t = 0;
    if (s.running && s.anim && s.anim->duration > 0) {
        // A medio camino: la nueva empieza en el punto equivalente (lo que le falta a la otra)
        float done = s.t / s.anim->duration;
        t = (1 - done) * anim->duration;
    }
    s.anim = anim;
    s.reverse = reverse;
    s.group = false;
    s.open = open;
    s.t = t;
    s.running = true;
    pose(sc, placement, s);
    return true;
}

bool DoorAnimator::setOpen(CellScene& sc, CollisionWorld& collision, int placement, bool open, bool instant) {
    if (placement < 0 || size_t(placement) >= sc.placements.size()) return false;
    if (!start(sc, placement, open)) {
        sc.placements[size_t(placement)].hidden = open;
        collision.setEnabled(placement, !open);
        return false;
    }
    State& s = states_[placement];
    if (!open) {  // se cierra: choca ya, y cerrada
        collision.poseShapes(sc, placement, std::vector<NifXform>(s.delta.size()));
        collision.setEnabled(placement, true);
    }
    if (instant) {
        s.t = s.anim->duration;
        s.running = false;
        pose(sc, placement, s);
        if (open) collision.poseShapes(sc, placement, s.delta), collision.setOpened(placement);
    }
    return true;
}

const char* DoorAnimator::groupName(int group) {
    switch (group) {
        case 0: return "Idle";
        case 2: return "SpecialIdle";
        case 3: return "Forward";
        case 4: return "Backward";
        case 5: return "Left";
        case 6: return "Right";
        case 7: return "FastForward";
        case 8: return "FastBackward";
        case 9: return "FastLeft";
        case 10: return "FastRight";
        case 15: return "TurnLeft";
        case 24: return "Equip";
        case 25: return "Unequip";
        default: return nullptr;
    }
}

float DoorAnimator::playGroup(const CellScene& sc, int placement, int group, float since) {
    const char* n = groupName(group);
    return n ? playSequence(sc, placement, n, since) : -1;
}

float DoorAnimator::playSequence(const CellScene& sc, int placement, const char* n, float since) {
    if ( placement < 0 || size_t(placement) >= sc.placements.size()) return -1;
    const size_t mi = size_t(sc.placements[size_t(placement)].model);
    if (mi >= sc.modelAnims.size() || !sc.modelAnims[mi]) return -1;
    const NifSequence* q = sc.modelAnims[mi]->find(n);
    if (!q || q->anim.duration <= 0) return -1;
    State& s = states_[placement];
    s = {};
    s.anim = &q->anim;
    s.open = s.group = true;
    s.t = std::clamp(since, 0.0f, q->anim.duration);
    s.running = s.t < q->anim.duration;
    pose(sc, placement, s);
    return q->anim.duration;
}

void DoorAnimator::update(const CellScene& sc, float dt, CollisionWorld* collision) {
    constexpr float kCollisionStep = 0.25f;  // cada cuánto se mueve la colisión mientras dura la animación
    for (auto it = states_.begin(); it != states_.end();) {
        State& s = it->second;
        if (!s.running) { ++it; continue; }
        s.t += dt;
        if (s.t >= s.anim->duration) {
            s.t = s.anim->duration;
            s.running = false;
        }
        pose(sc, it->first, s);
        if (collision && (s.group ? (s.wait -= dt) <= 0 || !s.running : s.open && !s.running)) {
            s.wait = kCollisionStep;
            collision->poseShapes(sc, it->first, s.delta);
            if (!s.group) collision->setOpened(it->first);
        }
        // Cerrada y quieta: vuelve a su pose guardada
        if (!s.running && !s.open) { it = states_.erase(it); continue; }
        ++it;
    }
}

void DoorAnimator::pose(const CellScene& sc, int placement, State& s) {
    const NifModel& m = sc.models[size_t(sc.placements[size_t(placement)].model)];
    float t = s.reverse ? s.anim->duration - s.t : s.t;
    std::map<std::string, KfKey> keys;
    s.anim->sample(s.anim->start + t, keys);
    poseRigidShapes(m, keys, s.delta);
}

const std::vector<NifXform>* DoorAnimator::shapeDeltas(int placement) const {
    auto it = states_.find(placement);
    return it == states_.end() ? nullptr : &it->second.delta;
}

bool DoorAnimator::moving(int placement) const {
    auto it = states_.find(placement);
    return it != states_.end() && it->second.running;
}

}  // namespace f3
