// Partes del cuerpo (BPTD): ver combat_body.h
#include "world/combat_body.h"
#include "world/actor.h"

#include "data/charset.h"
#include <cstring>

namespace f3 {
namespace {

uint32_t fcc(const char* s) { return uint32_t(s[0]) | uint32_t(s[1]) << 8 | uint32_t(s[2]) << 16 | uint32_t(s[3]) << 24; }
uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
float rdf(const uint8_t* p) {
    uint32_t v = rd32(p);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
std::string zs(const SubRecord& s) {
    const char* c = reinterpret_cast<const char*>(s.data);
    return std::string(c, strnlen(c, s.size));
}

}  // namespace

const BodyPartDef* BodyPartData::byLimb(int limb) const {
    for (const BodyPartDef& p : parts)
        if (p.limb == limb) return &p;
    return nullptr;
}

std::shared_ptr<const BodyPartData> readBodyParts(const EsmFile& esm, uint32_t id) {
    const Record* r = esm.byFormId(id);
    if (!r || r->type != fcc("BPTD")) return nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return nullptr;
    auto out = std::make_shared<BodyPartData>();
    out->formId = id;
    out->edid = esm.editorId(*r);
    BodyPartDef* cur = nullptr;
    for (const SubRecord& s : subs) {
        if (s.type == fcc("BPTN")) {
            out->parts.emplace_back();
            cur = &out->parts.back();
            cur->name = gameTextToUtf8(s.data, s.size);
        } else if (!cur) {
            continue;
        } else if (s.type == fcc("BPNN")) {
            cur->node = zs(s);
        } else if (s.type == fcc("BPNT")) {
            cur->target = zs(s);
        } else if (s.type == fcc("NAM4")) {
            cur->goreBone = zs(s);
        } else if (s.type == fcc("NAM1")) {
            cur->goreModel = zs(s);
        } else if (s.type == fcc("BPND") && s.size >= 84) {
            // daño ×, indicadores, tipo de parte, salud %, valor de actor, probabilidad en V.A.T.S., probabilidad de
            // reventar, restos al reventar (cuántos, cuáles, explosión), ángulo, escala, restos al cortar (cuántos,
            // cuáles, explosión), escala, posición y giro del muñón, impactos al cortar y al reventar...
            const uint8_t* d = s.data;
            cur->damageMult = rdf(d);
            cur->flags = d[4];
            cur->limb = d[5];
            cur->healthPct = d[6];
            cur->toHit = d[8];
            cur->explodeChance = d[9];
            cur->explodeDebris = rd32(d + 12);
            cur->explodeExplosion = rd32(d + 16);
            cur->severDebris = rd32(d + 32);
            cur->severExplosion = rd32(d + 36);
            std::memcpy(cur->gorePos, d + 44, 12);
            cur->severImpact = rd32(d + 68);
            cur->explodeImpact = rd32(d + 72);
        }
    }
    // Los nombres de los huesos que empiezan por "BASE " (la ruta del esqueleto) no son huesos
    for (BodyPartDef& p : out->parts)
        if (p.goreBone.rfind("BASE ", 0) == 0) p.goreBone.clear();
    return out;
}

int bodyPartOfLimb(int limb) {
    // BodyPart: 0 tronco, 1 cabeza, 2 brazo izq., 3 brazo der., 4 pierna izq., 5 pierna der.
    switch (limb) {
        case kLimbHead1: case kLimbHead2: case kLimbBrain: return 1;
        case kLimbLeftArm1: case kLimbLeftArm2: return 2;
        case kLimbRightArm1: case kLimbRightArm2: return 3;
        case kLimbLeftLeg1: case kLimbLeftLeg2: case kLimbLeftLeg3: return 4;
        case kLimbRightLeg1: case kLimbRightLeg2: case kLimbRightLeg3: return 5;
        default: return 0;
    }
}

int limbOfBodyPart(int part) {
    static const int k[6] = {kLimbTorso, kLimbHead1, kLimbLeftArm1, kLimbRightArm1, kLimbLeftLeg1, kLimbRightLeg1};
    return part >= 0 && part < 6 ? k[part] : -1;
}

const char* limbName(int limb) {
    static const char* n[kLimbCount] = {"tronco", "cabeza", "cabeza 2", "brazo izquierdo", "brazo izquierdo 2",
                                        "brazo derecho", "brazo derecho 2", "pierna izquierda", "pierna izquierda 2",
                                        "pierna izquierda 3", "pierna derecha", "pierna derecha 2", "pierna derecha 3",
                                        "cerebro", "arma"};
    return limb >= 0 && limb < kLimbCount ? n[limb] : "?";
}

}  // namespace f3

// ------------------------------------------------------------------ el cuerpo en el combate (CombatWorld)
#include <algorithm>
#include <cmath>

#include "world/combat.h"

namespace f3 {
namespace {

void xformPoint(const float* m, const float* p, float* o) {
    for (int i = 0; i < 3; ++i) o[i] = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i];
}

// Matriz de columnas (como Placement::m) de un nodo posado, colocado en el mundo
void nodeMatrix(const float* pm, const NifXform& x, float out[16]) {
    float m[16] = {x.r[0] * x.s, x.r[3] * x.s, x.r[6] * x.s, 0, x.r[1] * x.s, x.r[4] * x.s, x.r[7] * x.s, 0,
                   x.r[2] * x.s, x.r[5] * x.s, x.r[8] * x.s, 0, x.t[0], x.t[1], x.t[2], 1};
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            float v = 0;
            for (int k = 0; k < 4; ++k) v += pm[k * 4 + row] * m[col * 4 + k];
            out[col * 4 + row] = v;
        }
}

int nodeIndex(const NifModel& skel, const std::string& name) {
    for (size_t i = 0; i < skel.nodes.size(); ++i)
        if (skel.nodes[i].name == name) return int(i);
    return -1;
}

std::string modelOf(const EsmFile& esm, uint32_t id) {
    const Record* r = esm.byFormId(id);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (r && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fcc("MODL")) return zs(s);
    return {};
}

}  // namespace

bool CombatWorld::poseOf(const Combatant& c, std::vector<NifXform>& world, const ActorRig** rigOut) const {
    CellScene* sc = c.scene;
    if (!sc || c.placement < 0) return false;
    const Placement& p = sc->placements[size_t(c.placement)];
    int ri = p.model >= 0 && size_t(p.model) < sc->modelRig.size() ? sc->modelRig[size_t(p.model)] : -1;
    if (ri < 0) return false;
    const ActorRig& rig = sc->rigs[size_t(ri)];
    if (c.driven) {
        CombatAnimState st = c.anim;
        drivenPose(c, rig, st, world);
    } else {
        const_cast<CombatWorld*>(this)->restWorld(c, world);
    }
    if (world.size() != rig.skeleton->nodes.size()) return false;
    if (rigOut) *rigOut = &rig;
    return true;
}

// Rayo contra la malla de un personaje tal como está posado. Solo se mira a quien ya ha tocado el rayo contra los huesos
bool CombatWorld::bodySurface(const Combatant& c, const float o[3], const float d[3], float maxDist, float& tOut) const {
    std::vector<NifXform> world, pal;
    const ActorRig* rig = nullptr;
    if (!poseOf(c, world, &rig)) return false;
    if (c.driven) hideGone(c, *rig, world);
    const Placement& p = c.scene->placements[size_t(c.placement)];
    NifXform place;  // la colocación, con su escala dentro de los ejes
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) place.r[r * 3 + k] = p.m[k * 4 + r];
        place.t[r] = p.m[12 + r];
    }
    // Ejes con d hacia delante: el rayo pasa por el origen de (u, v)
    const float up[3] = {std::fabs(d[2]) > 0.9f ? 1.0f : 0.0f, 0, std::fabs(d[2]) > 0.9f ? 0.0f : 1.0f};
    float u[3] = {d[1] * up[2] - d[2] * up[1], d[2] * up[0] - d[0] * up[2], d[0] * up[1] - d[1] * up[0]};
    const float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (float& x : u) x /= ul;
    const float v[3] = {u[1] * d[2] - u[2] * d[1], u[2] * d[0] - u[0] * d[2], u[0] * d[1] - u[1] * d[0]};
    float best = maxDist;
    bool found = false;
    std::vector<float> at;
    for (const NifShape& sh : c.scene->models[size_t(p.model)].shapes) {
        const size_t nv = sh.rawPositions.size() / 3;
        if (!nv || sh.skin.vBone.size() < nv * 4 || sh.skin.vWeight.size() < nv * 4) continue;
        skinPalette(sh.skin, world, pal);
        // Cada hueso, ya en (u, v, d): así cada vértice cuesta lo justo
        std::vector<float> m(pal.size() * 12);
        for (size_t b = 0; b < pal.size(); ++b) {
            const NifXform x = place * pal[b];
            const float* axis[3] = {u, v, d};
            for (int r = 0; r < 3; ++r) {
                float* q = &m[b * 12 + size_t(r) * 4];
                for (int k = 0; k < 3; ++k) q[k] = x.s * (axis[r][0] * x.r[k] + axis[r][1] * x.r[3 + k] + axis[r][2] * x.r[6 + k]);
                q[3] = axis[r][0] * (x.t[0] - o[0]) + axis[r][1] * (x.t[1] - o[1]) + axis[r][2] * (x.t[2] - o[2]);
            }
        }
        at.assign(nv * 3, 0);
        for (size_t i = 0; i < nv; ++i) {
            const float* s = &sh.rawPositions[i * 3];
            float sum = 0;
            for (size_t k = 0; k < 4; ++k) {
                const float w = sh.skin.vWeight[i * 4 + k];
                const size_t b = sh.skin.vBone[i * 4 + k];
                if (w <= 0 || b >= pal.size()) continue;
                sum += w;
                for (size_t r = 0; r < 3; ++r) {
                    const float* q = &m[b * 12 + r * 4];
                    at[i * 3 + r] += w * (q[0] * s[0] + q[1] * s[1] + q[2] * s[2] + q[3]);
                }
            }
            if (sum > 0)
                for (size_t r = 0; r < 3; ++r) at[i * 3 + r] /= sum;
        }
        for (size_t i = 0; i + 2 < sh.indices.size(); i += 3) {
            if (sh.indices[i] >= nv || sh.indices[i + 1] >= nv || sh.indices[i + 2] >= nv) continue;
            const float *a = &at[sh.indices[i] * 3u], *b = &at[sh.indices[i + 1] * 3u], *e = &at[sh.indices[i + 2] * 3u];
            const float wa = b[0] * e[1] - b[1] * e[0], wb = e[0] * a[1] - e[1] * a[0], wc = a[0] * b[1] - a[1] * b[0];
            if ((wa < 0 || wb < 0 || wc < 0) && (wa > 0 || wb > 0 || wc > 0)) continue;
            const float area = wa + wb + wc;
            if (std::fabs(area) < 1e-6f) continue;
            const float t = (wa * a[2] + wb * b[2] + wc * e[2]) / area;
            if (t > 0 && t < best) best = t, found = true;
        }
    }
    if (found) tOut = best;
    return found;
}

bool CombatWorld::bonePos(const Combatant& c, const std::string& node, float out[3]) const {
    std::vector<NifXform> world;
    const ActorRig* rig = nullptr;
    if (node.empty() || !poseOf(c, world, &rig)) return false;
    int i = nodeIndex(*rig->skeleton, node);
    if (i < 0) return false;
    xformPoint(c.scene->placements[size_t(c.placement)].m, world[size_t(i)].t, out);
    return true;
}

void CombatWorld::hideGone(const Combatant& c, const ActorRig& rig, std::vector<NifXform>& world) const {
    if (!c.ashed && !c.limbsGone) return;
    const NifModel& skel = *rig.skeleton;
    auto collapse = [&](int root) {
        const NifXform base = world[size_t(root)];
        for (size_t i = 0; i < skel.nodes.size(); ++i) {
            bool under = false;
            for (int a = int(i); a >= 0 && !under; a = skel.nodes[size_t(a)].parent) under = a == root;
            if (!under) continue;
            world[i].s = 0;
            std::memcpy(world[i].t, base.t, sizeof(base.t));
        }
    };
    if (c.ashed || (c.limbsGone & 1u)) {  // ceniza, o el tronco reventado: no queda cuerpo
        for (size_t i = 0; i < world.size(); ++i)
            if (skel.nodes[i].parent < 0) collapse(int(i));
        return;
    }
    if (!c.bodyParts) return;
    for (const BodyPartDef& p : c.bodyParts->parts)
        if ((c.limbsGone >> p.limb) & 1)
            if (int n = nodeIndex(skel, p.node); n >= 0) collapse(n);
}

void CombatWorld::loseLimb(Combatant& v, const BodyPartDef& part, bool exploded) {
    if (part.limb < 0 || part.limb >= 32 || ((v.limbsGone >> part.limb) & 1)) return;
    v.limbsGone |= 1u << part.limb;
    float at[3] = {v.pos[0], v.pos[1], v.pos[2] + v.height * 0.5f};
    bonePos(v, part.node, at);
    // Sangre, los restos (su explosión: solo se ve y se oye) y el muñón
    if (const uint32_t ex = exploded ? part.explodeExplosion : part.severExplosion) explodeAt(ex, at, v.ref, 0, false);
    const uint32_t imp = exploded ? part.explodeImpact : part.severImpact;
    if (imp) spout(v, part, imp);
    say("  " + v.edid + ": " + (exploded ? "revienta " : "pierde ") + std::string(limbName(part.limb)) + " (" + part.name + ")");
}

void CombatWorld::dismember(Combatant& v) {
    if (!v.bodyParts) return;
    // Bloody Mess (valor de actor del juego, el 55): a quien mata el jugador lo revienta como una explosión. Cuánto, es nuestro
    const bool mess = actors && v.lastAttacker == kHookPlayerRef && actors->getAV(kHookPlayerRef, 55) > 0;
    // Explosión: cada parte que puede reventar, con su probabilidad
    if (v.lastExplosive || mess) {
        for (const BodyPartDef& p : v.bodyParts->parts)
            if (p.explodable() && p.limb != kLimbTorso && rnd() * 100.0f < float(p.explodeChance) * 0.6f) loseLimb(v, p, true);
        const BodyPartDef* torso = v.bodyParts->byLimb(kLimbTorso);
        if (torso && torso->explodable() && (mess || v.lastDamage > v.maxHealth * 1.5f) && rnd() * 100.0f < float(torso->explodeChance))
            loseLimb(v, *torso, true);
        const BodyPartDef* hit = mess && v.killLimb >= 0 && v.killLimb != kLimbTorso ? v.bodyParts->byLimb(v.killLimb) : nullptr;
        if (hit && (hit->explodable() || hit->severable())) loseLimb(v, *hit, hit->explodable());
        return;
    }
    // Golpe que mata: corta o revienta la parte que recibió el golpe si es fuerte (crítico o el doble de lo que le
    // quedaba)
    const BodyPartDef* p = v.killLimb >= 0 ? v.bodyParts->byLimb(v.killLimb) : nullptr;
    if (!p) return;
    const bool strong = v.lastCrit || v.lastDamage > v.maxHealth * 0.5f;
    if (!strong) return;
    if (p->explodable() && p->limb != kLimbTorso && v.lastDamage > v.maxHealth * 0.8f && rnd() * 100.0f < float(p->explodeChance))
        loseLimb(v, *p, true);
    else if (p->severable() && rnd() < 0.6f)
        loseLimb(v, *p, false);
}

bool CombatWorld::isLimbGone(uint32_t ref, int limb) {
    const Combatant* c = combatant(ref);
    return c && limb >= 0 && limb < 32 && ((c->limbsGone >> limb) & 1);
}

int CombatWorld::hitLocation(uint32_t ref) {
    const Combatant* c = combatant(ref);
    return c ? c->lastHitLimb : -1;
}

int CombatWorld::killingBlowLimb(uint32_t ref) {
    const Combatant* c = combatant(ref);
    return c ? c->killLimb : -1;
}

void CombatWorld::pushActorAway(uint32_t ref, uint32_t from, float force) {
    Combatant* c = combatant(ref);
    if (!c || c->off || c->ashed) return;
    float src[3] = {c->pos[0] - std::sin(c->yaw) * 10, c->pos[1] - std::cos(c->yaw) * 10, c->pos[2]};
    if (from == kHookPlayerRef) std::memcpy(src, input_.feet, sizeof(src));
    else if (const Combatant* f = combatant(from); f && f != c) std::memcpy(src, f->pos, sizeof(src));
    else if (query && from && from != ref) query->refPos(from, src);
    pushFrom(*c, src, force);
}

void CombatWorld::pushFrom(Combatant& c, const float src[3], float force) {
    float dx = c.pos[0] - src[0], dy = c.pos[1] - src[1];
    float l = std::sqrt(dx * dx + dy * dy);
    if (l < 1) dx = -std::sin(c.yaw), dy = -std::cos(c.yaw), l = 1;
    const float speed = std::clamp(std::fabs(force) * 6.0f, 120.0f, 1400.0f);
    c.push[0] = dx / l * speed, c.push[1] = dy / l * speed;
    c.pushTime = 0.5f;
    // Muerto con física: sale despedido de verdad, y un poco hacia arriba
    if (c.state == Combatant::kDead && c.ragdoll) {
        c.pushTime = 0;
        const float v[3] = {dx / l * speed * 0.6f, dy / l * speed * 0.6f, speed * 0.3f};
        if (wakeRagdoll(c)) c.ragdoll->addVelocity(v);
        return;
    }
    // Vivo: cae y se levanta al rato
    if (c.state != Combatant::kDead && c.state != Combatant::kDown) {
        c.state = Combatant::kDown;
        c.downTime = 1.5f + std::min(3.0f, std::fabs(force) / 150.0f);
        if (c.anims && !c.anims->deaths.empty()) playClip(c, kClipDeath, false, 1.4f, 0.08f);
        say("  " + c.edid + " sale despedido");
    }
}

void CombatWorld::attachAshPile(uint32_t ref, uint32_t base) {
    Combatant* c = combatant(ref);
    if (!c) return;
    std::string m = modelOf(esm_, base ? base : 0x1B);  // DefaultAshPile1
    if (m.empty()) m = "Effects\\AshPile01.NIF";
    c->ashed = true;
    c->ashModel = m;
    c->weaponShown = false;
    c->driven = true;
    say("  " + c->edid + " queda hecho un montón (" + m + ")");
}

}  // namespace f3
