// Explosivos: explosiones con daño en área (EXPL), granadas que se lanzan con el mando, minas (las del mundo y las
// que pone el jugador), misiles que explotan al tocar algo, y los casquillos que suelta el arma del jugador.
// Ver combat.h (CombatWorld, "Explosivos").
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "world/player_body.h"
#include "world/combat.h"
#include "world/effects.h"
#include "world/player_stats.h"

namespace f3 {
namespace {

float len3(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// Matriz de columnas: eje Y del modelo hacia fwd, girado spin radianes alrededor de él
void orientY(const float pos[3], const float fwdIn[3], float spin, float m[16]) {
    float f[3] = {fwdIn[0], fwdIn[1], fwdIn[2]};
    float l = len3(f);
    if (l < 1e-4f) f[0] = 0, f[1] = 1, f[2] = 0, l = 1;
    for (float& v : f) v /= l;
    float up[3] = {0, 0, 1};
    if (std::fabs(f[2]) > 0.95f) up[0] = 1, up[2] = 0;
    float x[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0]};
    float xl = len3(x);
    for (float& v : x) v /= xl;
    float z[3] = {x[1] * f[2] - x[2] * f[1], x[2] * f[0] - x[0] * f[2], x[0] * f[1] - x[1] * f[0]};
    const float c = std::cos(spin), s = std::sin(spin);
    float xr[3], zr[3];
    for (int k = 0; k < 3; ++k) xr[k] = x[k] * c + z[k] * s, zr[k] = z[k] * c - x[k] * s;
    float out[16] = {xr[0], xr[1], xr[2], 0, f[0], f[1], f[2], 0, zr[0], zr[1], zr[2], 0, pos[0], pos[1], pos[2], 1};
    std::memcpy(m, out, sizeof(out));
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

const ExplosionStats* CombatWorld::explosionStats(uint32_t id) {
    if (!id) return nullptr;
    auto it = explosionCache_.find(id);
    if (it == explosionCache_.end()) {
        ExplosionStats x;
        if (!readExplosion(esm_, id, x)) x.formId = 0;
        it = explosionCache_.emplace(id, std::move(x)).first;
    }
    return it->second.formId ? &it->second : nullptr;
}

void CombatWorld::explode(uint32_t expl, const float pos[3], uint32_t owner) { explodeAt(expl, pos, owner, 0); }

void CombatWorld::explodeAt(uint32_t expl, const float pos[3], uint32_t owner, uint32_t weapon, bool harm, float top, uint32_t source) {
    const ExplosionStats* x = explosionStats(expl);
    if (!x) return;
    const float radius = std::max(x->radius, 1.0f);
    showBlast(*x, pos, harm);
    sound(x->sound, pos);
    if (x->sound2) sound(x->sound2, pos);
    if (!harm) return;
    if (visited() && !frozen_) {
        f3net::Fight e;
        e.type = f3net::Fight::Blast, e.weapon = expl;
        std::memcpy(e.from, pos, sizeof(e.from));
        sendVisit(e, -1, quietBlast_ ? acting_ : -1);
    }
    ++explosionCount_;
    const bool visit = isVisitor(owner);  // del invitado: con sus habilidades, y solo a los enemigos
    const uint32_t by = visit ? kHookPlayerRef : owner;
    {
        // Quién está cerca (para el registro)
        std::string near;
        for (const Combatant& c : actors_) {
            if (c.off || c.ashed) continue;
            float d[3] = {c.pos[0] - pos[0], c.pos[1] - pos[1], c.pos[2] + c.height * 0.5f - pos[2]};
            if (len3(d) < radius * 2) near += " " + c.edid + " a " + std::to_string(int(len3(d)));
        }
        say("  explosión " + x->edid + " (daño " + std::to_string(int(x->damage)) + ", radio " + std::to_string(int(radius)) +
            ") en (" + std::to_string(int(pos[0])) + ", " + std::to_string(int(pos[1])) + ", " + std::to_string(int(pos[2])) +
            ")" + (near.empty() ? std::string() : ":" + near));
    }
    float from[3] = {pos[0], pos[1], std::max(top, pos[2] + 8)};
    explosiveHit_ = true;
    for (size_t i = 0; i < actors_.size() && !frozen_; ++i) {  // de visita, el daño lo hace el anfitrión
        Combatant& c = actors_[i];
        if (c.off || c.ashed) continue;
        if (visit && c.state != Combatant::kDead && !visitorMayHurt(c)) continue;
        float center[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
        float d[3] = {center[0] - pos[0], center[1] - pos[1], center[2] - pos[2]};
        float dist = std::max(0.0f, len3(d) - c.radius);
        if (dist > radius) continue;
        float f = 1.0f - dist / radius * 0.7f;  // en el borde, el 30 %
        if (!clearLine(from, center)) f *= 0.3f;
        if (x->force > 0) pushFrom(c, pos, x->force * f);
        if (c.state == Combatant::kDead) continue;
        float limb = 1;
        float dmg = x->damage * f * (visit ? visitorPower_ : 1);
        if (actors) dmg = strike(visit ? 0 : owner, c.ref, weapon, false, dmg, 0, 0, limb);
        // Las piernas y los brazos también sufren
        for (int k = kPartLeftArm; k < kPartCount; ++k)
            c.limb[k] = std::max(0.0f, c.limb[k] - dmg * 50.0f / std::max(c.maxHealth, 1.0f));
        applyDamage(c, dmg, kPartTorso, by, weapon, 1);
    }
    explosiveHit_ = false;
    for (const Guest& g : guests_) {
        if (!g.at.valid || by == kHookPlayerRef) continue;
        const float center[3] = {g.at.pos[0], g.at.pos[1], g.at.pos[2] + 60};
        const float dist = std::max(0.f, std::hypot(center[0]-pos[0], center[1]-pos[1], center[2]-pos[2]) - g.at.radius);
        if (dist < radius) {
            const float f = (1 - 0.7f * dist / radius) * (clearLine(from, center) ? 1.f : 0.3f);
            hitVisitor(g.at.ref, owner, weapon, x->damage * f, false);
        }
    }
    // El jugador
    if (haveInput_ && !playerDead_ && !visit) {
        float center[3] = {input_.feet[0], input_.feet[1], input_.feet[2] + 60};
        float d[3] = {center[0] - pos[0], center[1] - pos[1], center[2] - pos[2]};
        float dist = std::max(0.0f, len3(d) - CollisionWorld::kRadius);
        if (dist < radius) {
            float f = 1.0f - dist / radius * 0.7f;
            if (!clearLine(from, center)) f *= 0.3f;
            float dmg = x->damage * f;
            if (actors) {
                float limb = 1;
                dmg = strike(owner, kHookPlayerRef, weapon, false, dmg, 0, 0, limb);
            }
            damagePlayer(dmg, owner, weapon);
            if (onShake) onShake(1.0f, 0.4f);
        }
        // Lo que se nota sin que haga daño: hasta donde llega el efecto de imagen de la explosión, y menos cuanto más lejos
        const float reach = x->imageEffect ? x->imageRadius : 0;
        if (dist < reach) {
            const float k = 1.0f - dist / reach;
            if (dist >= radius && onShake) onShake(0.15f + 0.6f * k, 0.3f);
            if (onImageEffect) onImageEffect(x->imageEffect, k);
        }
    }
    if (frozen_) return;
    // Las minas de alrededor saltan también
    for (Mine& m : mines_) {
        if (m.off || m.alarm >= 0) continue;
        float d[3] = {m.pos[0] - pos[0], m.pos[1] - pos[1], m.pos[2] - pos[2]};
        if (len3(d) < radius * 0.8f) m.alarm = 0.15f + rnd() * 0.2f;
    }
    blastObjects(pos, radius, x->damage, by, source);
}

// ------------------------------------------------------------------ minas

// Las armadas son referencias a un proyectil (PGRE); las que son un arma por ahí suelta (la de la tienda de Moira, las de los
// armeros) son un objeto que se coge, y no saltan
void CombatWorld::registerMines(CellScene* scene) {
    for (size_t pi = 0; pi < scene->placements.size(); ++pi) {
        const Placement& p = scene->placements[pi];
        if (p.actor || !p.baseId) continue;
        const Record* r = esm_.byFormId(p.baseId);
        if (!r || r->type != fourcc("PROJ")) continue;
        const auto [item, fresh] = mineWeapon_.try_emplace(p.baseId, 0);
        if (fresh) item->second = mineWeaponOf(esm_, p.baseId);
        Mine m;
        if (!item->second || !readWeapon(esm_, item->second, m.weapon)) continue;
        const Record* placed = esm_.byFormId(p.refId);
        if (!placed || placed->type != fourcc("PGRE")) {  // la puso el jugador, y el sitio se ha vuelto a cargar
            m.owner = kHookPlayerRef;
            mines_.erase(std::remove_if(mines_.begin(), mines_.end(), [&](const Mine& o) { return o.ref == p.refId; }), mines_.end());
        }
        wantWeaponFx(m.weapon);
        m.scene = scene;
        m.placement = int(pi);
        m.ref = p.refId;
        m.pos[0] = p.m[12], m.pos[1] = p.m[13], m.pos[2] = p.m[14];
        mines_.push_back(std::move(m));
    }
}

void CombatWorld::shootMine(uint32_t ref) {
    if (frozen_ || !ref) return;
    for (Mine& m : mines_)
        if (m.ref == ref && !m.off) m.alarm = 0;
}

void CombatWorld::disableAllMines(uint32_t ref) {
    (void)ref;
    int n = 0;
    for (Mine& m : mines_)
        if (!m.off) m.off = true, ++n;
    say("  DisableAllMines: " + std::to_string(n) + " minas");
}

void CombatWorld::dropMine() {
    const WeaponStats& w = playerWeapon_;
    const bool pressed = input_.trigger > 0.55f && !input_.triggerBlocked;
    const bool edge = pressed && !triggerWas_;
    triggerWas_ = pressed;
    if (!edge || shotCd_ > 0) return;
    const int have = actors ? actors->itemCount(kHookPlayerRef, w.formId) : ownThrown_;
    if (have == 0) return;
    shotCd_ = 0.8f;
    notePlayerAction(4);
    Mine m;
    m.weapon = w;
    m.owner = kHookPlayerRef;
    float fx = input_.aim[0], fy = input_.aim[1];
    float l = std::max(0.01f, std::sqrt(fx * fx + fy * fy));
    m.pos[0] = input_.feet[0] + fx / l * 50, m.pos[1] = input_.feet[1] + fy / l * 50, m.pos[2] = input_.feet[2];
    float z;
    if (groundAt(m.pos[0], m.pos[1], m.pos[2] + 60, m.pos[2] - 200, z)) m.pos[2] = z;
    m.armTime = 2.0f;
    if (events) m.ref = events->mineLaid(w.formId, m.pos);
    mines_.push_back(m);
    if (visited()) {
        f3net::Fight e;
        bool crit = false;
        e.type = f3net::Fight::Mine, e.weapon = w.formId;
        e.amount = frozen_ ? visitPower(w, float(w.damage), 0, crit) : 1;
        std::memcpy(e.from, m.pos, sizeof(e.from));
        sendVisit(e);
    }
    if (actors) actors->removeItem(kHookPlayerRef, w.formId, 1, true);
    else if (ownThrown_ > 0) --ownThrown_;
    sound(w.soundEquip, m.pos);
    say("  el jugador pone una mina (" + w.edid + ")");
}

// ------------------------------------------------------------------ granadas

void grenadeVelocity(float v[3], const float look[2], const float aim[3], float maxSpeed) {
    // Con el puño quieto o al frenar al soltar, usar la mirada. El modelo no tiene cañón fiable.
    const float gaze = std::hypot(look[0], look[1]);
    const bool vr = gaze > 0.1f;
    const float horizontal = std::hypot(v[0], v[1]);
    if (vr) {
        const float forward = (v[0]*look[0] + v[1]*look[1]) / gaze;
        if (horizontal < 200 || forward < 0.15f * horizontal) {
            v[0] = 720 * look[0] / gaze;
            v[1] = 720 * look[1] / gaze;
        } else {
            const float scale = std::max(1.0f, 600.0f / horizontal);
            v[0] *= scale;
            v[1] *= scale;
        }
        // Un arco mínimo incluso si la muñeca ya bajaba al soltar el gatillo.
        v[2] = std::clamp(v[2], 320.0f, 0.95f * std::hypot(v[0], v[1]));
    } else if (len3(v) < 250) {
        for (int k = 0; k < 3; ++k) v[k] = aim[k] * 650;
        v[2] += 180;
    }
    const float speed = len3(v);
    if (speed > maxSpeed)
        for (int k = 0; k < 3; ++k) v[k] *= maxSpeed / speed;
}

void CombatWorld::playerThrow(float dt) {
    if (!input_.weaponPose || input_.triggerBlocked) {
        gripN_ = 0, holdThrow_ = false, swingAge_ = 1;
        return;
    }
    // Historial de la empuñadura para la velocidad de la mano
    for (int i = 3; i > 0; --i) {
        std::memcpy(gripHist_[i], gripHist_[i - 1], sizeof(gripHist_[i]));
        gripDt_[i] = gripDt_[i - 1];
    }
    std::memcpy(gripHist_[0], input_.grip, sizeof(gripHist_[0]));
    gripDt_[0] = dt;
    gripN_ = std::min(gripN_ + 1, 4);
    const WeaponStats& w = playerWeapon_;
    const bool pressed = input_.trigger > 0.55f && !input_.triggerBlocked && input_.weaponPose;
    const int have = actors ? actors->itemCount(kHookPlayerRef, w.formId) : ownThrown_;
    if (pressed && !holdThrow_ && have != 0 && shotCd_ <= 0) holdThrow_ = true, swingAge_ = 1;
    if (!holdThrow_) return;
    float v[3] = {0, 0, 0};
    float span = 0;
    for (int i = 0; i + 1 < gripN_; ++i) span += gripDt_[i];
    if (gripN_ >= 2 && span > 1e-3f)
        for (int k = 0; k < 3; ++k) v[k] = (gripHist_[0][k] - gripHist_[gripN_ - 1][k]) / span * 1.6f;
    // Conservar el impulso hacia delante durante los últimos 120 ms del gesto.
    swingAge_ += dt;
    auto forward = [&](const float* u) { return u[0]*input_.look[0] + u[1]*input_.look[1]; };
    if (forward(v) > 200 && (swingAge_ > 0.12f || forward(v) > forward(swingVelocity_))) {
        std::memcpy(swingVelocity_, v, sizeof v);
        swingAge_ = 0;
    }
    if (pressed) return;
    holdThrow_ = false;
    if (have == 0) return;
    shotCd_ = 0.6f;
    if (swingAge_ <= 0.12f) std::memcpy(v, swingVelocity_, sizeof v);
    grenadeVelocity(v, input_.look, input_.aim, std::max(750.0f, w.projectile.speed * 1.5f));
    Projectile p;
    std::memcpy(p.pos, input_.weaponPose ? input_.grip : input_.eye, sizeof(p.pos));
    std::memcpy(p.vel, v, sizeof(p.vel));
    p.gravity = w.projectile.gravity > 0 ? w.projectile.gravity : 1.0f;
    p.life = w.projectile.timer > 0.2f ? w.projectile.timer : 3.0f;
    p.owner = kHookPlayerRef, p.weapon = w.formId, p.impactData = w.impactData;
    p.damage = float(w.damage), p.critDamage = 0, p.critChance = 0, p.limbMult = 1;
    p.explosion = w.projectile.explosionId;
    p.bounce = true;
    p.model = !w.projectile.model.empty() ? w.projectile.model : w.model;
    noteThrow(p);
    projectiles_.push_back(p);
    notePlayerAction(2);
    if (actors) actors->removeItem(kHookPlayerRef, w.formId, 1, true);
    else if (ownThrown_ > 0) --ownThrown_;
    sound(w.soundSwingOrEmpty ? w.soundSwingOrEmpty : w.soundShoot3D, input_.grip);
    if (onHaptic) onHaptic(0.5f, 0.05f);
    say("  el jugador lanza " + w.edid + " a " + std::to_string(int(len3(v))) + " u/s");
}

// ------------------------------------------------------------------ proyectiles

bool CombatWorld::flyProjectile(Projectile& p, float dt) {
    float from[3] = {p.pos[0], p.pos[1], p.pos[2]};
    p.vel[2] -= p.gravity * CollisionWorld::kGravity * dt;
    for (int k = 0; k < 3; ++k) p.pos[k] += p.vel[k] * dt;
    p.life -= dt;
    p.spin += dt * 9.0f;
    float d[3] = {p.pos[0] - from[0], p.pos[1] - from[1], p.pos[2] - from[2]};
    float l = len3(d);
    if (l > 1e-3f)
        for (float& v : d) v /= l;
    if (p.bounce) {
        // Granada: rebota en lo que toca y explota por tiempo
        CollisionWorld::RayHit h;
        if (l > 1e-3f && rayWorld(from, d, l + 2, h)) {
            for (int k = 0; k < 3; ++k) p.pos[k] = from[k] + d[k] * std::max(0.0f, h.t - 1.5f);
            float vn = p.vel[0] * h.n[0] + p.vel[1] * h.n[1] + p.vel[2] * h.n[2];
            for (int k = 0; k < 3; ++k) p.vel[k] = (p.vel[k] - 2 * vn * h.n[k]) * 0.4f;
            if (len3(p.vel) < 60 && h.n[2] > 0.6f) p.vel[0] = p.vel[1] = p.vel[2] = 0, p.gravity = 0;
        }
        for (const Combatant& c : actors_) {
            if (c.off || c.ref == p.owner) continue;
            float dx = p.pos[0] - c.pos[0], dy = p.pos[1] - c.pos[1];
            if (dx * dx + dy * dy < c.radius * c.radius && p.pos[2] > c.pos[2] && p.pos[2] < c.pos[2] + c.height)
                for (float& v : p.vel) v *= 0.2f;
        }
        if (p.life <= 0) {
            projectileBlast(p, p.pos);
            return true;
        }
        return false;
    }
    if (p.explosion) {
        // Misil: explota en lo primero que toca (pared, personaje o el jugador)
        float best = l;
        bool hit = false;
        CollisionWorld::RayHit h;
        if (l > 1e-3f && rayWorld(from, d, l, h)) best = h.t, hit = true;
        for (Combatant& c : actors_) {
            if (c.off || c.ref == p.owner || c.state == Combatant::kDead) continue;
            float t;
            int part;
            if (l > 1e-3f && hitBones(c, from, d, best, 1.3f, t, part) && t < best) best = t, hit = true;
        }
        auto touchPlayer = [&](const float* feet) {
            float c[3] = {feet[0], feet[1], feet[2] + 60};
            float w[3] = {c[0] - from[0], c[1] - from[1], c[2] - from[2]};
            float t = std::clamp(w[0] * d[0] + w[1] * d[1] + w[2] * d[2], 0.0f, best);
            float q[3] = {from[0] + d[0] * t - c[0], from[1] + d[1] * t - c[1], from[2] + d[2] * t - c[2]};
            if (len3(q) < 45) best = t, hit = true;
        };
        if (p.owner != kHookPlayerRef && haveInput_) touchPlayer(input_.feet);
        for (const Guest& g : guests_)
            if (p.owner != kHookPlayerRef && g.at.valid) touchPlayer(g.at.pos);
        if (hit || p.life <= 0) {
            float at[3] = {from[0] + d[0] * best, from[1] + d[1] * best, from[2] + d[2] * best};
            if (!hit) std::memcpy(at, p.pos, sizeof(at));
            for (int k = 0; k < 3; ++k) blastOut_[k] = -1.5f * d[k];
            if (p.owner == kHookPlayerRef) std::memcpy(shotEnd_, at, sizeof(shotEnd_));
            projectileBlast(p, at);
            blastOut_[0] = blastOut_[1] = blastOut_[2] = 0;
            return true;
        }
        return false;
    }
    bool hit = false;
    if (l > 1e-3f) {
        act(p.seat, p.power), visitorActs_ = p.visitor && !frozen_, visitorCrit_ = p.crit;
        hit = traceShot(from, d, l, p.owner, p.weapon, p.damage, p.critDamage, p.critChance, p.limbMult, p.impactData, p.visitor);
        visitorActs_ = false;
    }
    return hit || p.life <= 0;
}

// ------------------------------------------------------------------ casquillos

// El de su ficha, y solo si su modelo tiene por dónde sacarlo: los láseres y el Gauss llevan uno en la ficha que nunca sale, y las
// escopetas de abrir y los revólveres los sueltan al recargar
void CombatWorld::wantCasing(const WeaponStats& w) {
    casing_.clear();
    std::vector<uint8_t> raw;
    static const std::string kNode = "ShellCasingNode";
    if (w.casing.empty() || !data_.read(BsaArchive::normalize("meshes\\" + w.model), raw) || std::search(raw.begin(), raw.end(), kNode.begin(), kNode.end()) == raw.end()) return;
    NifModel m;
    if (!data_.read(BsaArchive::normalize("meshes\\" + w.casing), raw) || !loadNif(raw.data(), raw.size(), m) || m.shapes.empty()) return;
    casing_ = w.casing, casingHalf_ = 0;
    for (const NifShape& s : m.shapes)
        for (size_t v = 2; v < s.positions.size(); v += 3) casingHalf_ = std::max(casingHalf_, -s.positions[v]);
}

void CombatWorld::ejectCasing(const float from[3], const float aim[3]) {
    if (casing_.empty()) return;
    // Sale a la derecha del arma y un poco hacia arriba
    float right[3] = {aim[1], -aim[0], 0};
    float rl = std::max(0.01f, std::sqrt(right[0] * right[0] + right[1] * right[1]));
    Casing c;
    for (int k = 0; k < 3; ++k) c.pos[k] = from[k] - aim[k] * 8;
    for (int k = 0; k < 3; ++k) c.vel[k] = right[k] / rl * (110 + rnd() * 60) - aim[k] * 20;
    c.vel[2] += 120 + rnd() * 60;
    c.life = 10;
    c.spin = rnd() * 6;
    c.model = casing_;
    c.half = casingHalf_;
    if (casings_.size() >= 40) casings_.erase(casings_.begin());
    casings_.push_back(c);
}

// ------------------------------------------------------------------ cada fotograma

void CombatWorld::updateExplosives(float dt) {
    const float outside = exterior_ ? float(query ? query->gameSetting("fMineExteriorRadiusMult", 1.6) : 1.6) : 1;  // en la calle se notan de más lejos
    int light = -1;  // Light Step: con el jugador no saltan (se mira solo si hay una cerca)
    for (Mine& m : mines_) {
        if (m.off) continue;
        if (m.placement >= 0 && m.scene && m.scene->placements[size_t(m.placement)].hidden) {
            m.off = true;  // desactivada (GameWorld::disarm), saltada en otra visita o quitada por un guion
            continue;
        }
        if (m.ref && query && !query->refEnabled(m.ref)) {  // igual, sin esperar a que la vista la quite
            m.off = true;
            continue;
        }
        if (m.armTime > 0) {
            m.armTime -= dt;
            continue;
        }
        const float prox = (m.weapon.projectile.proximity > 1 ? m.weapon.projectile.proximity : 90.0f) * outside;
        float pd[2] = {input_.feet[0] - m.pos[0], input_.feet[1] - m.pos[1]};
        const float playerDist = haveInput_ ? std::sqrt(pd[0] * pd[0] + pd[1] * pd[1]) : 1e9f;
        const bool laid = m.owner == kHookPlayerRef || isVisitor(m.owner);  // de uno de ellos: no salta con ellos
        if (m.alarm < 0 && !frozen_) {  // de visita, cuándo saltan lo dice el anfitrión
            bool near = !laid && playerDist < prox && std::fabs(input_.feet[2] - m.pos[2]) < 90;
            if (near && light < 0) light = actors && actors->perkEntry(entry::MineExplodes, 1) <= 0;
            near = near && light != 1;
            for (const Guest& g : guests_)
                if (!laid && g.at.valid) near |= std::hypot(g.at.pos[0] - m.pos[0], g.at.pos[1] - m.pos[1]) < prox && std::fabs(g.at.pos[2] - m.pos[2]) < 90;
            for (const Combatant& c : actors_) {
                if (near) break;
                if (c.off || c.state == Combatant::kDead || c.ref == m.owner || !laid) continue;
                if (isVisitor(m.owner) && !visitorMayHurt(c)) continue;
                float dx = c.pos[0] - m.pos[0], dy = c.pos[1] - m.pos[1];
                near = dx * dx + dy * dy < prox * prox && std::fabs(c.pos[2] - m.pos[2]) < 90;
            }
            if (near) {
                // Cuanto más Explosives, más tiempo hay para desactivarla: con 100, el que da la mina
                const float full = m.weapon.projectile.timer > 0.05f ? m.weapon.projectile.timer : 0.6f, least = std::min(full, 1.2f);
                const float skill = !laid && actors ? std::clamp(float(actors->getAV(kHookPlayerRef, av::Explosives)) / 100, 0.0f, 1.0f) : 0;
                m.alarm = least + (full - least) * skill;
                sound(m.weapon.projectile.countdownSound, m.pos);
                say("  una mina pita");
            }
        }
        // La luz que parpadea (deprisa si pita)
        m.blink -= dt;
        if (m.blink <= 0 && playerDist < 1500) {
            CombatEffect e;
            e.pos[0] = m.pos[0], e.pos[1] = m.pos[1], e.pos[2] = m.pos[2] + 5;
            e.life = 0.12f, e.size = 2.5f;
            if (effects_.size() < 32) effects_.push_back(e);
            m.blink = m.alarm >= 0 ? 0.15f : 1.0f;
        }
        if (m.alarm >= 0) {
            m.alarm -= dt;
            if (m.alarm < 0) {
                m.off = true;
                if (m.placement >= 0 && m.scene) m.scene->placements[size_t(m.placement)].hidden = true;
                if (events && m.ref) events->mineGone(m.ref);  // no vuelve
                act(isVisitor(m.owner) ? int(kVisitor - m.owner) : 0, m.power), visitorActs_ = isVisitor(m.owner);
                explodeAt(m.weapon.projectile.explosionId, m.pos, m.owner, m.weapon.formId);
                visitorActs_ = false;
            }
        }
    }
    mines_.erase(std::remove_if(mines_.begin(), mines_.end(), [](const Mine& m) { return m.off && m.placement < 0; }),
                 mines_.end());
    for (Casing& c : casings_) {
        c.life -= dt;
        if (c.rest) continue;
        c.vel[2] -= CollisionWorld::kGravity * dt;
        for (int k = 0; k < 3; ++k) c.pos[k] += c.vel[k] * dt;
        c.spin += dt * 25;
        float z;
        if (c.vel[2] < 0 && groundAt(c.pos[0], c.pos[1], c.pos[2] + 10, c.pos[2] - 5, z) && c.pos[2] <= z + c.half) {
            c.pos[2] = z + c.half;
            if (std::fabs(c.vel[2]) < 50) c.rest = true;
            c.vel[2] = -c.vel[2] * 0.3f, c.vel[0] *= 0.5f, c.vel[1] *= 0.5f;
        }
    }
    casings_.erase(std::remove_if(casings_.begin(), casings_.end(), [](const Casing& c) { return c.life <= 0; }), casings_.end());
}

bool loadHeldModel(const GameData& data, const std::string& key, NifModel& out, std::string* why) {
    std::vector<uint8_t> bytes;
    // El juego pone a cero la transformación de la raíz del arma al colgarla del nodo Weapon (el bate la trae girada)
    const size_t cut = key.find('#');
    const std::string path = key.substr(0, cut);
    const bool weapon = path.find("\\weapons\\") != std::string::npos, prop = key.find("#forma:") != std::string::npos;
    if (!data.read(path, bytes) || !loadNif(bytes.data(), bytes.size(), out, why, weapon || prop)) return false;
    const std::string what = cut == std::string::npos ? "" : key.substr(cut + 1), kOut = "sacada:", kShape = "forma:";
    if (what.rfind(kShape, 0) == 0) {  // una pieza de lo que se tiene en la mano en un gesto
        const size_t k = size_t(std::stoul(what.substr(kShape.size())));
        if (k >= out.shapes.size()) return false;
        NifShape one = std::move(out.shapes[k]);
        out.shapes.clear();
        if (one.parentNode > 0 && !one.skinned) {
            const NifXform back = out.nodes[size_t(one.parentNode)].world.inverse();
            for (size_t v = 0; v + 2 < one.positions.size(); v += 3) {
                float o[3];
                back.apply(&one.positions[v], o);
                std::memcpy(&one.positions[v], o, sizeof(o));
            }
            for (size_t v = 0; v + 2 < one.normals.size(); v += 3) {
                float o[3];
                back.applyDir(&one.normals[v], o);
                const float l = std::max(1e-6f, std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]));
                for (int i = 0; i < 3; ++i) one.normals[v + size_t(i)] = o[i] / l;
            }
            one.tangents.clear();  // iban en el espacio del modelo
        }
        one.skinned = false;  // las que tienen sus propios huesos, como vienen
        out.shapes.push_back(std::move(one));
        return true;
    }
    if (!weapon) return true;
    if (what.rfind(kOut, 0) == 0) {
        KfAnim equip;
        if (data.read(weaponEquipPath(what.substr(kOut.size())), bytes) && loadKf(bytes.data(), bytes.size(), equip)) unfoldWeapon(equip, out);
    }
    if (what == "guante") rigidFromSkin(out);
    // La mochila de las armas pesadas va aparte ("ruta#mochila"). Y las formas sin sombreador (la caja "Minigun:0") el
    // juego no las pinta: aquí salían como un trozo blanco.
    const auto inPack = [&](int n) {
        for (; n > 0; n = out.nodes[size_t(n)].parent)
            if (out.nodes[size_t(n)].name == "Backpack") return true;
        return false;
    };
    const bool pack = what == "mochila";
    out.shapes.erase(std::remove_if(out.shapes.begin(), out.shapes.end(), [&](const NifShape& s) {
        return inPack(s.parentNode) != pack || s.propertyTypes.find("Shader") == std::string::npos;
    }), out.shapes.end());
    return true;
}

std::pair<float, float> CombatWorld::foldTimes(const std::string& model, const CombatAnimSet& s) {
    auto [it, fresh] = folds_.try_emplace(model, -1.0f, -1.0f);
    if (!fresh || !s.equip) return it->second;
    std::string key = BsaArchive::normalize(model);
    if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    NifModel m;
    if (!loadHeldModel(data_, key, m)) return it->second;
    it->second = {unfoldTime(*s.equip, m), s.unequip ? unfoldTime(*s.unequip, m) : -1.0f};
    return it->second;
}

// Hueso del que cuelga la mochila del arma (vacío si no tiene)
const std::string& CombatWorld::backpackBone(const std::string& model) {
    auto [it, fresh] = backpacks_.try_emplace(model);
    if (!fresh) return it->second;
    std::string key = BsaArchive::normalize(model);
    if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
    NifModel m;
    if (loadHeldModel(data_, key, m))
        for (const NifNode& n : m.nodes)
            if (n.name == "Backpack") it->second = n.prn;
    return it->second;
}

// Lo que el combate pinta con un modelo además de las armas en la mano: lo que vuela, las minas del jugador, los
// casquillos, los muñones y los montones de ceniza
void CombatWorld::heldWeapons(std::vector<HeldWeapon>& out) const {
    out.clear();
    const CellScene* light = areas_.empty() ? nullptr : areas_.front().scene;
    for (const Combatant& c : actors_) {
        if (c.off || !c.scene || c.placement < 0 || c.scene->placements[size_t(c.placement)].hidden) continue;
        if (c.weaponShown && !c.weapon.embedded() && !c.ashed && !(c.throwing && c.thrown)) {  // la granada ya va por el aire
            HeldWeapon h;
            h.scene = c.scene, h.owner = c.ref;
            h.model = c.gloveNode >= 0 ? c.glove + "#guante" : c.weapon.model;
            if (c.unfolded()) h.model += std::string("#sacada:") + weaponAnimPrefix(int(c.weapon.anim));
            std::memcpy(h.m, c.weaponM, sizeof(h.m));
            out.push_back(h);
            if (c.backpackNode >= 0) {
                h.model += "#mochila";
                std::memcpy(h.m, c.backpackM, sizeof(h.m));
                out.push_back(std::move(h));
            }
        }
        if (c.state != Combatant::kDead && !c.ashed)
            for (const HeldWeapon& g : c.props) out.push_back(g);
        for (const HeldWeapon& g : c.gore) out.push_back(g);
        if (c.ashed && !c.ashModel.empty()) {
            HeldWeapon h;
            h.scene = c.scene;
            h.model = c.ashModel;
            float f[3] = {std::sin(c.yaw), std::cos(c.yaw), 0};
            orientY(c.pos, f, 0, h.m);
            out.push_back(std::move(h));
        }
    }
    for (const Projectile& p : projectiles_) {
        if (p.model.empty() || p.burst) continue;
        HeldWeapon h;
        h.scene = light;
        h.model = p.model;
        orientY(p.pos, p.vel, p.bounce ? p.spin : 0, h.m);
        out.push_back(std::move(h));
    }
    for (const Mine& m : mines_) {
        if (m.placement >= 0 || m.off || m.weapon.model.empty()) continue;
        HeldWeapon h;
        h.scene = light;
        h.model = m.weapon.model;
        float f[3] = {0, 1, 0};
        orientY(m.pos, f, 0, h.m);
        out.push_back(std::move(h));
    }
    for (const Casing& c : casings_) {
        HeldWeapon h;
        h.scene = light;
        h.model = c.model;
        float f[3] = {std::cos(c.spin), std::sin(c.spin), 0};
        orientY(c.pos, f, c.rest ? 0 : c.spin * 0.7f, h.m);  // posado, tumbado: a lo largo van por X o por Y, nunca por Z
        out.push_back(std::move(h));
    }
}

}  // namespace f3
