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
    else {
        combatPose(rig, st, world);
        if (c.state != Combatant::kDead) return;
        // Otra vez si un guion o un empujón lo ha llevado a otro sitio
        if (!st.sloped || std::hypot(c.pos[0] - st.slopeAt[0], c.pos[1] - st.slopeAt[1]) > 15) lieOnSlope(c, rig, st);
        if (!st.sloped) return;
        const float k = std::clamp(st.flip >= 0 ? st.flip : st.progress(), 0.0f, 1.0f);
        const float l = std::hypot(st.slope[0], st.slope[1]);
        NifXform tilt;
        if (l > 1e-4f) {  // girar la vertical hasta la del suelo, alrededor de los pies
            const float a = std::atan(l) * k, s = std::sin(a), q = 1 - std::cos(a), ux = st.slope[1] / l, uy = -st.slope[0] / l;
            const float r[9] = {1 - q * uy * uy, q * ux * uy, s * uy, q * ux * uy, 1 - q * ux * ux, -s * ux, -s * uy, s * ux, 1 - q};
            std::memcpy(tilt.r, r, sizeof(r));
        }
        tilt.t[2] = st.lift * k;
        for (NifXform& x : world) x = tilt * x;
    }
}

// La animación de caer acaba tendida en llano: en una cuesta quedaría medio enterrada. Se busca el plano del suelo que
// hay bajo el cuerpo ya caído. Una vez por muerte, y solo fuera (dentro el suelo es llano, y puede haber una mesa encima).
void CombatWorld::lieOnSlope(const Combatant& c, const ActorRig& rig, CombatAnimState& st) const {
    float z;
    if (!exterior_ || !terrain || !terrain(c.pos[0], c.pos[1], z)) return;
    CombatAnimState end = st;
    end.blend = 1;
    if (end.cur) end.t = end.cur->duration;
    if (end.flip >= 0) end.flip = 1;
    std::vector<NifXform> w;
    combatPose(rig, end, w);
    const float* m = c.scene->placements[size_t(c.placement)].m;
    const float size = std::max(0.01f, std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]));
    struct P { float x, y, z, g; };
    std::vector<P> all;
    for (size_t i = 0; i < w.size(); ++i) {
        if (rig.skeleton->nodes[i].name.rfind("Bip01", 0) != 0) continue;
        const float* t = w[i].t;
        const float x = m[0] * t[0] + m[4] * t[1] + m[12], y = m[1] * t[0] + m[5] * t[1] + m[13];
        const float far = 40 + 1.2f * std::hypot(x - m[12], y - m[13]);
        if (groundAt(x, y, m[14] + far, m[14] - far, z)) all.push_back({t[0], t[1], t[2], (z - m[14]) / size});
    }
    st.sloped = true;
    st.slopeAt[0] = c.pos[0], st.slopeAt[1] = c.pos[1];
    st.slope[0] = st.slope[1] = st.lift = 0;
    if (all.size() < 3) return;
    // Mínimos cuadrados: g = a + b·x + c·y. Tres vueltas, cada una sin lo que se sale del plano (una piedra, un bordillo)
    float a = 0;
    std::vector<P> use = all;
    for (int turn = 0; turn < 3; ++turn) {
        double n = double(use.size()), mx = 0, my = 0, mg = 0, xx = 0, xy = 0, yy = 0, xg = 0, yg = 0;
        for (const P& p : use) mx += p.x / n, my += p.y / n, mg += p.g / n;
        for (const P& p : use) {
            const double x = p.x - mx, y = p.y - my, g = p.g - mg;
            xx += x * x, xy += x * y, yy += y * y, xg += x * g, yg += y * g;
        }
        xx += n, yy += n;  // un cuerpo estrecho no dice nada de la cuesta a través: ahí se queda como estaba
        const double det = xx * yy - xy * xy;
        st.slope[0] = float((xg * yy - yg * xy) / det), st.slope[1] = float((yg * xx - xg * xy) / det);
        if (const float l = std::hypot(st.slope[0], st.slope[1]); l > 1.2f) st.slope[0] *= 1.2f / l, st.slope[1] *= 1.2f / l;
        a = float(mg - st.slope[0] * mx - st.slope[1] * my);
        std::vector<P> flat;
        for (const P& p : use)
            if (std::fabs(p.g - (a + st.slope[0] * p.x + st.slope[1] * p.y)) < 12) flat.push_back(p);
        if (flat.size() == use.size() || flat.size() * 2 < all.size()) break;
        use = std::move(flat);
    }
    // Lo más bajo del cuerpo toca ese plano, y como mucho se levanta un poco más por lo que sobresalga debajo
    const float cosA = 1 / std::sqrt(1 + st.slope[0] * st.slope[0] + st.slope[1] * st.slope[1]);
    float low = 1e9f, over = -1e9f;
    for (const P& p : all) low = std::min(low, p.z * cosA);
    for (const P& p : use) over = std::max(over, p.g - (st.slope[0] * p.x + st.slope[1] * p.y + p.z * cosA));
    st.lift = std::clamp(std::clamp(over, a - low, a - low + 12) + 3.0f, -150.0f, 150.0f);
}

bool CombatWorld::startRagdoll(Combatant& c, const float* velocity) {
    if (!ragdollLimits.on || c.off || c.ashed || !c.scene || c.placement < 0) return false;
    if (haveInput_) {
        const float d[3] = {c.pos[0] - input_.feet[0], c.pos[1] - input_.feet[1], c.pos[2] - input_.feet[2]};
        // Lejos basta con la animación de muerte. Quien no la trae (necrófagos, supermutantes) cae igual, si su suelo está cargado; las torretas, no
        const bool acts = c.immobile || (c.anims && (!c.anims->deaths.empty() || c.anims->getUp));
        float z;
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > ragdollLimits.maxDistance * ragdollLimits.maxDistance &&
            (acts || !groundAt(c.pos[0], c.pos[1], c.pos[2] + 40, c.pos[2] - 200, z)))
            return false;
    }
    const ActorRig* rig = rigOf(c);
    if (!rig || !rig->skeleton || !rig->skeleton->ragdoll) return false;
    int active = 0;
    Combatant* oldest = nullptr;
    for (Combatant& o : actors_) {
        if (!o.ragdoll || o.ragdoll->frozen()) continue;
        ++active;
        // Se puede parar ya al que casi ha terminado; a uno en el aire o de pie, no: se quedaría así
        if (!o.ragdoll->grabbed() && o.ragdoll->age() > 1.0f && o.ragdoll->maxSpeed() < 40 && !o.ragdoll->upright() &&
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
        terrainIn(lo, hi, out);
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
        if (c.ragdoll->upright() && c.ragdoll->tall() > 40) {  // encajado de pie entre cosas y ni a empujones: cae con la animación
            c.ragdoll.reset();
            fallen_.erase(c.ref);
            c.anim.sloped = c.anim.deathFixed = false;
            dropAnimated(c);
            continue;
        }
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

bool CombatWorld::placeCorpse(Combatant& c) {
    const Record* ref = esm_.byFormId(c.ref);
    const ActorRig* rig = rigOf(c);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!ref || !rig || !rig->skeleton || !rig->skeleton->ragdoll || !esm_.subRecords(*ref, subs, scratch)) return false;
    std::vector<PlacedBone> pose;
    float at[6] = {0, 0, 0, 0, 0, 0}, biped[3] = {0, 0, 0};
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("DATA") && s.size >= 24) std::memcpy(at, s.data, sizeof(at));
        else if (s.type == fourcc("XRGB") && s.size >= 12) std::memcpy(biped, s.data, sizeof(biped));
        else if (s.type == fourcc("XRGD"))
            for (uint32_t k = 0; k + 28 <= s.size; k += 28) {
                PlacedBone b;
                b.depth = s.data[k];
                std::memcpy(b.t, s.data + k + 4, sizeof(b.t)), std::memcpy(b.rot, s.data + k + 16, sizeof(b.rot));
                pose.push_back(b);
            }
    }
    // En otro sitio (lo ha llevado un guion, o andaba vivo en una partida de antes) esa postura no vale. La altura sí puede
    // cambiar: a los personajes se les pone de pie en el suelo
    if (pose.empty() || std::hypot(c.pos[0] - at[0], c.pos[1] - at[1]) > 2 || std::fabs(c.pos[2] - at[2]) > 200) return false;
    std::vector<NifXform> world;
    if (!placedSkeleton(*rig->skeleton, pose, biped, world)) return false;
    // La referencia está en la cadera del cuerpo, no en sus pies
    std::memcpy(c.pos, at, sizeof(c.pos));
    c.yaw = at[5];
    writePlacement(c);
    c.ragdoll = Ragdoll::create(*rig->skeleton, world, c.scene->placements[size_t(c.placement)].m);
    if (!c.ragdoll) return false;
    c.ragdoll->freeze();
    lying_[c.ref] = uint8_t((c.ragdoll->faceUp() ? 1 : 0) | (c.ragdoll->leftUp() ? 2 : 0));
    followBody(c);
    return true;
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
