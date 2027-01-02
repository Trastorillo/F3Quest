// Lo que se rompe, por el lado del combate: el fuego y el humo que trae su modelo para cada etapa, las explosiones que hace y
// el daño de las explosiones a otros objetos (un coche hace arder al de al lado). Ver world/destruction.h.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/combat.h"

namespace f3 {
namespace {

constexpr int kMostFires = 5;        // objetos ardiendo a la vez, los más cercanos
constexpr int kFiresPerObject = 2;   // BurstFx no pasa de kMaxPerModel llamas iguales
constexpr float kFireReach = 6000;   // más lejos no se pintan

}  // namespace

const Placement* CombatWorld::objectPlacement(uint32_t ref, const CellScene** scene, int* index) const {
    for (const Area& a : areas_) {
        if (!a.scene) continue;
        for (size_t i = 0; i < a.scene->placements.size(); ++i) {
            const Placement& p = a.scene->placements[i];
            if (p.refId != ref || p.actor) continue;
            const int shown = int(i) + p.look;
            if (scene) *scene = a.scene;
            if (index) *index = shown;
            return &a.scene->placements[size_t(shown)];
        }
    }
    return nullptr;
}

void CombatWorld::spotAt(const CellScene& scene, int index, const NifStageSpot& spot, float m[16]) const {
    const Placement& p = scene.placements[size_t(index)];
    const NifModel& model = scene.models[size_t(p.model)];
    NifXform at = spot.at;
    // Un helicóptero en vuelo lo mueve su animación: con la forma más grande, que es el casco
    if (const auto* moved = objectDeltas ? objectDeltas(&scene, index) : nullptr; moved && moved->size() == model.shapes.size()) {
        size_t big = 0;
        for (size_t i = 1; i < model.shapes.size(); ++i)
            if (model.shapes[i].positions.size() > model.shapes[big].positions.size()) big = i;
        if (!model.shapes.empty() && (*moved)[big].s > 0) at = (*moved)[big] * at;
    }
    std::memset(m, 0, sizeof(float) * 16);
    m[15] = 1;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k) m[c * 4 + r] += p.m[k * 4 + r] * at.r[k * 3 + c] * at.s;
        m[12 + r] = p.m[12 + r];
        for (int k = 0; k < 3; ++k) m[12 + r] += p.m[k * 4 + r] * at.t[k];
    }
}

void CombatWorld::objectStage(uint32_t ref, const float pos[3], int stage, uint32_t explosion, uint32_t owner) {
    auto fire = std::find_if(objectFires_.begin(), objectFires_.end(), [&](const ObjectFire& f) { return f.ref == ref; });
    if (fire != objectFires_.end())
        for (uint32_t b : fire->bursts) bursts_.stop(b);
    if (stage < 0) {
        if (fire != objectFires_.end()) objectFires_.erase(fire);
        return;
    }
    if (fire == objectFires_.end()) fire = objectFires_.insert(fire, ObjectFire{});
    fire->ref = ref, fire->stage = stage, fire->bursts.clear();
    fireTimer_ = 0;
    if (!explosion || queued_.size() >= 32) return;
    QueuedBlast b;
    b.explosion = explosion, b.owner = owner, b.source = ref;
    std::memcpy(b.pos, pos, sizeof(b.pos));
    b.top = pos[2] + 8;
    const CellScene* scene = nullptr;
    int index = 0;
    if (const Placement* p = objectPlacement(ref, &scene, &index)) {
        const NifModel& model = scene->models[size_t(p->model)];
        std::memcpy(b.pos, p->center, sizeof(b.pos));
        for (const NifStageSpot& s : model.stages)
            if (s.blast && stage >= s.first && stage <= s.last) {
                float m[16];
                spotAt(*scene, index, s, m);
                std::memcpy(b.pos, &m[12], sizeof(b.pos));
                break;
            }
        b.top = std::max(b.top, b.pos[2] + 8);
        for (const NifShape& s : model.shapes)
            for (size_t i = 0; i + 2 < s.positions.size(); i += 3)
                b.top = std::max(b.top, p->m[2] * s.positions[i] + p->m[6] * s.positions[i + 1] + p->m[10] * s.positions[i + 2] + p->m[14] + 8);
    }
    queued_.push_back(b);
}

void CombatWorld::blastObjects(const float pos[3], float radius, float damage, uint32_t owner, uint32_t source) {
    if (!events || damage <= 0) return;
    for (const Area& a : areas_) {
        if (!a.scene) continue;
        for (const Placement& p : a.scene->placements) {
            if (p.actor || p.hidden || !p.refId || p.refId == source) continue;
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (p.center[k] - pos[k]) * (p.center[k] - pos[k]);
            const float dist = std::max(0.0f, std::sqrt(d2) - p.radius * 0.5f);
            if (dist >= radius) continue;
            Destruction& d = breakable_.try_emplace(p.baseId).first->second;
            if (!d.health && !readDestruction(esm_, p.baseId, d)) d.health = -1;  // no se rompe
            if (d.health > 0) objectHits_.push_back({p.refId, p.baseId, owner, damage * (1.0f - dist / radius * 0.7f), 0.08f + 0.25f * rnd()});
        }
    }
}

void CombatWorld::updateObjects(float dt) {
    for (size_t i = 0; i < objectHits_.size();) {
        if ((objectHits_[i].wait -= dt) > 0) { ++i; continue; }
        const ObjectHit h = objectHits_[i];
        objectHits_.erase(objectHits_.begin() + long(i));
        if (events) events->objectBlast(h.ref, h.base, h.owner, h.damage);
    }
    std::vector<QueuedBlast> now;
    now.swap(queued_);
    for (const QueuedBlast& b : now) explodeAt(b.explosion, b.pos, b.owner, 0, true, b.top, b.source);
    if (objectFires_.empty() || (fireTimer_ -= dt) > 0) return;
    fireTimer_ = 0.25f;
    struct Near { float dist; size_t fire; const CellScene* scene; int index; };
    std::vector<Near> near;
    for (size_t i = 0; i < objectFires_.size(); ++i) {
        const CellScene* scene = nullptr;
        int index = 0;
        const Placement* p = objectPlacement(objectFires_[i].ref, &scene, &index);
        float d2 = 0;
        if (p) for (int k = 0; k < 3; ++k) d2 += (p->center[k] - input_.eye[k]) * (p->center[k] - input_.eye[k]);
        const auto& spots = p ? scene->models[size_t(p->model)].stages : std::vector<NifStageSpot>();
        const bool burns = p && !p->hidden && d2 < kFireReach * kFireReach && std::any_of(spots.begin(), spots.end(), [&](const NifStageSpot& s) {
            return !s.blast && objectFires_[i].stage >= s.first && objectFires_[i].stage <= s.last;
        });
        if (burns) near.push_back({d2, i, scene, index});
        else {
            for (uint32_t b : objectFires_[i].bursts) bursts_.stop(b);
            objectFires_[i].bursts.clear();
        }
    }
    std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.dist < b.dist; });
    for (size_t n = 0; n < near.size(); ++n) {
        ObjectFire& f = objectFires_[near[n].fire];
        if (n >= size_t(kMostFires)) {
            for (uint32_t b : f.bursts) bursts_.stop(b);
            f.bursts.clear();
            continue;
        }
        size_t at = 0;
        for (const NifStageSpot& s : near[n].scene->models[size_t(near[n].scene->placements[size_t(near[n].index)].model)].stages) {
            if (s.blast || f.stage < s.first || f.stage > s.last || at >= size_t(kFiresPerObject)) continue;
            float m[16];
            spotAt(*near[n].scene, near[n].index, s, m);
            if (f.bursts.size() <= at) f.bursts.push_back(0);
            uint32_t& burst = f.bursts[at++];
            if (burst && bursts_.alive(burst)) { bursts_.move(burst, m); continue; }
            BurstSpec spec;
            spec.loop = true;
            burst = bursts_.launch(bursts_.want(bursts_.addOn(s.addOn)), m, spec);  // 0 mientras se lee: otra vez dentro de un momento
        }
    }
}

}  // namespace f3
