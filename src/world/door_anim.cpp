#include "world/door_anim.h"

#include <algorithm>
#include <cmath>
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
    if (const NifSequence* s = seqs.mover(open ? "Open" : "Close")) return &s->anim;
    // Solo trae una de las dos: la otra es la misma hacia atrás
    if (const NifSequence* s = seqs.mover(open ? "Close" : "Open")) {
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
        // Un activador cualquiera (la consola con la palanca de los refugios): no es una puerta, se queda en su sitio
        if (std::none_of(sc.doors.begin(), sc.doors.end(), [&](const Door& d) { return d.placement == placement; })) return false;
        sc.placements[size_t(placement)].hidden = open;
        collision.setEnabled(placement, !open);
        return false;
    }
    State& s = states_[placement];
    if (!open) {  // se cierra: choca ya, y cerrada
        std::vector<NifXform> shut(s.delta.size());
        const size_t mi = size_t(sc.placements[size_t(placement)].model);
        hideShapes(sc.models[mi], *sc.modelAnims[mi], nullptr, 0, shut);
        collision.poseShapes(sc, placement, shut);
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
        case 16: return "TurnRight";
        case 24: return "Equip";
        case 25: return "Unequip";
        // Los números de los guiones compilados de Fallout 3 (los del generador de Zeta)
        case 142: return "ReloadA";
        case 143: return "ReloadB";
        case 144: return "ReloadC";
        case 145: return "ReloadD";
        case 146: return "ReloadE";
        case 147: return "ReloadF";
        default: return nullptr;
    }
}

float DoorAnimator::playGroup(const CellScene& sc, int placement, int group, float since, CollisionWorld* collision) {
    const char* n = groupName(group);
    return n ? playSequence(sc, placement, n, since, collision) : -1;
}

float DoorAnimator::playSequence(const CellScene& sc, int placement, const char* n, float since, CollisionWorld* collision) {
    if ( placement < 0 || size_t(placement) >= sc.placements.size()) return -1;
    const size_t mi = size_t(sc.placements[size_t(placement)].model);
    if (mi >= sc.modelAnims.size() || !sc.modelAnims[mi]) return -1;
    const NifSequence* q = sc.modelAnims[mi]->findAny(n);
    if (!q || q->anim.duration <= 0) return -1;
    if (q->anim.tracks.empty() && q->anim.vis.empty()) return lasts(q->anim);  // ni mueve ni esconde nada: solo cuenta el tiempo
    State& s = states_[placement];
    s = {};
    s.anim = &q->anim;
    s.open = s.group = true;
    const bool loops = q->anim.cycle != 2;
    s.t = loops ? std::fmod(std::max(0.0f, since), 2 * q->anim.duration) : std::clamp(since, 0.0f, q->anim.duration);
    s.running = loops || s.t < q->anim.duration;
    pose(sc, placement, s);
    if (collision) collision->poseShapes(sc, placement, s.delta);
    return lasts(q->anim);
}

void DoorAnimator::rest(const CellScene& sc, int placement) {
    const Placement& p = sc.placements[size_t(placement)];
    if (p.actor || p.model < 0 || size_t(p.model) >= sc.modelAnims.size() || !sc.modelAnims[size_t(p.model)] || states_.count(placement)) return;
    std::vector<NifXform> delta;
    if (hideShapes(sc.models[size_t(p.model)], *sc.modelAnims[size_t(p.model)], nullptr, 0, delta)) states_[placement].delta = std::move(delta);
}

void DoorAnimator::update(const CellScene& sc, float dt, CollisionWorld* collision) {
    if (!rested_) {
        rested_ = true;
        for (size_t i = 0; i < sc.placements.size(); ++i) rest(sc, int(i));
    }
    constexpr float kCollisionStep = 0.25f;  // cada cuánto se mueve la colisión mientras dura la animación
    std::vector<int> closed;
    for (auto it = states_.begin(); it != states_.end();) {
        State& s = it->second;
        if (!s.running) { ++it; continue; }
        s.t += dt;
        if (s.group && s.anim->cycle != 2) {
            if (s.t >= 2 * s.anim->duration) s.t = std::fmod(s.t, 2 * s.anim->duration);
        } else if (s.t >= s.anim->duration) {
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
        if (!s.running && !s.open) { closed.push_back(it->first), it = states_.erase(it); continue; }
        ++it;
    }
    for (int placement : closed) rest(sc, placement);
}

void DoorAnimator::pose(const CellScene& sc, int placement, State& s) {
    const size_t mi = size_t(sc.placements[size_t(placement)].model);
    const NifModel& m = sc.models[mi];
    const float len = s.anim->duration;
    float t = s.reverse ? len - s.t : s.t;
    if (s.group && s.anim->cycle != 2 && t >= len) t = s.anim->cycle == 1 ? 2 * len - t : t - len;
    std::map<std::string, KfKey> keys;
    s.anim->sample(s.anim->start + t, keys);
    poseRigidShapes(m, keys, s.delta);
    hideShapes(m, *sc.modelAnims[mi], s.anim, s.anim->start + t, s.delta);
}

const std::vector<NifXform>* DoorAnimator::shapeDeltas(int placement) const {
    auto it = states_.find(placement);
    return it == states_.end() ? nullptr : &it->second.delta;
}

bool DoorAnimator::moving(int placement) const {
    auto it = states_.find(placement);
    return it != states_.end() && it->second.running;
}

bool DoorAnimator::swinging(int placement) const {
    auto it = states_.find(placement);
    return it != states_.end() && it->second.running && !it->second.group;
}

}  // namespace f3
