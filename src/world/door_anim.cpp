#include "world/door_anim.h"

#include <map>
#include <string>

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
    s.open = open;
    s.t = t;
    s.running = true;
    pose(sc, placement, s);
    return true;
}

void DoorAnimator::update(const CellScene& sc, float dt, std::vector<Finished>* finished) {
    for (auto it = states_.begin(); it != states_.end();) {
        State& s = it->second;
        if (!s.running) { ++it; continue; }
        s.t += dt;
        if (s.t >= s.anim->duration) {
            s.t = s.anim->duration;
            s.running = false;
            if (finished) finished->push_back({it->first, s.open});
        }
        pose(sc, it->first, s);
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
