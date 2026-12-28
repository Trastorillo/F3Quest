// Lo que gastan los personajes peleando (CombatWorld): munición, granadas y lo que se toman para curarse.
//
// Como en el juego:
//   - Las balas no se les acaban, aunque para recargar tienen que llevar al menos una. Solo gastan de verdad las armas
//     que lo dicen (granadas, minas, Fat Man) y los compañeros del jugador con las que también puede usar él.
//   - Las granadas son un arma más, que vale la décima parte (combat_arms.cpp), y además sirven para sacar a alguien de
//     donde se ha metido: una cada vez que se esconde. No las tiran si les alcanzan a ellos; a los suyos y a los que
//     miran, según su estilo de combate (CSTY).
//   - Por debajo de iAICombatRestoreHealthPercentage se toman lo que más cura de lo que llevan, como mucho cada
//     fCombatItemRestoreTimer.
// Estimado, porque no está en los datos: cuánto espera a que salga el que se esconde y el error al lanzar.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/combat.h"
#include "world/player_stats.h"

namespace f3 {

namespace {
constexpr float kPi = 3.14159265f;
constexpr uint32_t kStimpakForm = 0x15169;  // el único con animación propia (IDLE ActStimpakSource)
constexpr float kFlushAfter = 2.0f;     // segundos escondido antes de tirarle una granada
constexpr float kFlushUntil = 10.0f;    // y hasta cuándo se acuerda de dónde estaba
constexpr float kFlushMinDist = 256.0f;
constexpr float kLookEvery = 0.2f;      // cada cuánto mira si lo tiene a la vista
constexpr float kThrowError = 0.025f;   // de la velocidad
constexpr float kSelfMargin = 1.15f;    // que un tiro que se queda corto no lo mate a él
constexpr int kSpectatorCare = 50;      // Responsabilidad a partir de la cual no arriesga a los que miran

uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
float dist3(const float a[3], const float b[3]) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}
}  // namespace

// ------------------------------------------------------------------ munición

bool CombatWorld::spendsAmmo(const Combatant& a) const {
    if (!actors || !query || a.fixedWeapon || !query->isActor(a.ref)) return false;
    return a.weapon.npcsUseAmmo() || (query->isTeammate(a.ref) && a.weapon.playable());
}

bool CombatWorld::hasRounds(const Combatant& a) const {
    if (!a.weapon.usesAmmo() || a.fixedWeapon || !actors || !query || !query->isActor(a.ref)) return true;
    return actors->itemCount(a.ref, a.weapon.ammo) > 0;
}

void CombatWorld::spendRounds(Combatant& a) {
    const int n = std::max<int>(1, a.weapon.ammoUse);
    a.rounds -= n;
    if (!a.weapon.usesAmmo() || !spendsAmmo(a)) return;
    actors->removeItem(a.ref, a.weapon.ammo, n, true);
    a.rounds = std::min(a.rounds, actors->itemCount(a.ref, a.weapon.ammo));
    if (a.rounds <= 0 && !hasRounds(a)) a.armTime = 0;  // era la última: que elija otra
}

// ------------------------------------------------------------------ granadas

bool CombatWorld::sameSide(const Combatant& a, uint32_t other) const {
    if (a.ref == other) return true;
    if (a.grudges.count(other)) return false;
    if (reaction(a, other) >= 2) return true;
    if (const Combatant* o = combatant(other))
        for (uint32_t f : a.factions)
            if (std::find(o->factions.begin(), o->factions.end(), f) != o->factions.end()) return true;
    return false;
}

bool CombatWorld::blastSafe(const Combatant& a, float radius, const float at[3], uint32_t target) const {
    const auto minds = [&](uint32_t ref) {
        if (sameSide(a, ref) && (ref == kHookPlayerRef || fighting_.count(ref))) return !(a.style & Combatant::kIgnoreGroup);
        if (hostileTo(a, ref)) return false;
        const int care = query ? int(query->actorValue(a.ref, av::Responsibility)) : kSpectatorCare;
        return !(a.style & Combatant::kIgnoreSpectators) && care >= kSpectatorCare;
    };
    if (!(a.style & Combatant::kIgnoreSelf) && dist3(a.pos, at) < radius * kSelfMargin + a.radius) return false;
    for (const Combatant& c : actors_) {
        if (c.ref == a.ref || c.ref == target || c.off || c.state == Combatant::kDead) continue;
        if (dist3(c.pos, at) < radius && minds(c.ref)) return false;
    }
    if (target != kHookPlayerRef && haveInput_ && !playerDead_ && dist3(input_.feet, at) < radius && minds(kHookPlayerRef)) return false;
    return true;
}

bool CombatWorld::launchSafe(const Combatant& a, const float at[3], uint32_t target) const {
    if (!a.hasWeapon || !a.weapon.projectile.explosionId) return true;
    const auto m = std::find_if(a.arms.begin(), a.arms.end(), [&](const Combatant::Arm& x) { return x.w.formId == a.weapon.formId; });
    return m == a.arms.end() || blastSafe(a, m->blastRadius, at, target);
}

// Velocidad de salida para que caiga en 'to' con el arco bajo o el alto; false si no llega o hay algo en medio
bool CombatWorld::throwArc(const float from[3], const float to[3], const WeaponStats& w, float vel[3]) const {
    const float g = std::max(0.05f, w.projectile.gravity) * CollisionWorld::kGravity, v = std::max(100.0f, w.projectile.speed);
    const float dx = to[0] - from[0], dy = to[1] - from[1], h = to[2] - from[2];
    const float d = std::sqrt(dx * dx + dy * dy);
    const float in = v * v * v * v - g * (g * d * d + 2 * h * v * v);
    if (d < 1 || in < 0) return false;
    for (float sign : {-1.0f, 1.0f}) {
        const float ang = std::atan2(v * v + sign * std::sqrt(in), g * d);
        const float flat = v * std::cos(ang), up = v * std::sin(ang), time = d / flat;
        vel[0] = dx / d * flat, vel[1] = dy / d * flat, vel[2] = up;
        float p[3] = {from[0], from[1], from[2]};
        bool clear = true;
        constexpr int kSteps = 10;
        for (int i = 1; i <= kSteps && clear; ++i) {
            const float t = time * 0.95f * float(i) / kSteps;
            const float q[3] = {from[0] + vel[0] * t, from[1] + vel[1] * t, from[2] + vel[2] * t - g * t * t / 2};
            float dir[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
            const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            for (float& x : dir) x /= std::max(l, 1e-3f);
            CollisionWorld::RayHit hit;
            clear = l < 1e-3f || !rayWorld(p, dir, l, hit);
            std::memcpy(p, q, sizeof p);
        }
        if (clear) return true;
    }
    return false;
}

void CombatWorld::throwFrom(const Combatant& a, float out[3]) const {
    out[0] = a.pos[0] + std::sin(a.yaw) * (a.radius + 6), out[1] = a.pos[1] + std::cos(a.yaw) * (a.radius + 6);
    out[2] = a.pos[2] + a.height * 0.9f;
}

const Combatant::Arm* CombatWorld::grenadeOf(const Combatant& a) const {
    const Combatant::Arm* best = nullptr;
    for (const Combatant::Arm& m : a.arms)
        if (m.w.thrown() && (!best || m.blastDamage > best->blastDamage)) best = &m;
    return best;
}

bool CombatWorld::canThrowAt(const Combatant& a, const Combatant::Arm& m, const float at[3], uint32_t target) const {
    const float d = std::hypot(at[0] - a.pos[0], at[1] - a.pos[1]);
    if (d < kFlushMinDist || !blastSafe(a, m.blastRadius, at, target)) return false;
    float from[3], vel[3];
    throwFrom(a, from);
    return throwArc(from, at, m.w, vel);
}

bool CombatWorld::grenadeThink(Combatant& a, const Target& t, float dt) {
    if (a.creature && !a.wielder) return false;
    // Lanzándola: sale en la marca Release de la animación
    if (a.throwing) {
        faceTowards(a, a.throwAt, dt);
        const bool on = a.anim.clip == kClipAttack && !a.anim.finished();
        if (!a.thrown && (a.anim.clip == kClipAttack ? !on || a.anim.t >= a.anims->releaseTime : !a.anims)) {
            a.thrown = true;
            throwGrenade(a);
        }
        if (on) return true;
        a.throwing = false;  // si lo ha cortado un golpe, la conserva
        a.armTime = 0;
        // La última: no hay nada que guardar
        if (a.thrown && actors && actors->itemCount(a.ref, a.weapon.formId) <= 0) a.weaponOut = false;
        a.attackCd = std::max(a.attackCd, a.weapon.shotInterval());
        return false;
    }
    if (a.watching != t.ref) a.watching = t.ref, a.inSight = true, a.seenOnce = false, a.hidden = a.lookTime = 0, a.flush = Combatant::kFlushNo;
    a.lookTime -= dt;
    if (a.lookTime <= 0) {
        a.lookTime = kLookEvery;
        a.inSight = canSee(a, t.eye);
        if (a.inSight) std::memcpy(a.seenAt, t.pos, sizeof a.seenAt), a.seenOnce = true;
    }
    if (a.inSight) {
        a.hidden = 0;
        a.flush = Combatant::kFlushNo;
    } else {
        a.hidden += dt;
        if (a.flush == Combatant::kFlushNo && a.hidden >= kFlushAfter) a.flush = Combatant::kFlushReady;
    }
    const bool holding = a.hasWeapon && a.weapon.thrown();
    const Combatant::Arm* g = grenadeOf(a);
    if (!g) return false;
    const bool busy = (a.anim.clip == kClipAttack || a.anim.clip == kClipReload || a.anim.clip == kClipEquip || a.anim.clip == kClipHit ||
                       a.anim.clip == kClipAid) && !a.anim.finished();
    if (busy || a.swapping || a.fixedWeapon) return false;
    float at[3];
    bool go = false;
    if (a.flush == Combatant::kFlushReady && a.seenOnce && a.hidden <= kFlushUntil) {
        a.flushTime -= dt;
        if (a.flushTime > 0) return false;
        a.flushTime = 1.0f;  // el juego repasa su plan cada segundo
        at[0] = a.seenAt[0], at[1] = a.seenAt[1], at[2] = a.seenAt[2] + 10;
        if (!canThrowAt(a, *g, at, t.ref)) return false;
        if (!holding) {
            a.nextArm = g->w.formId;
            a.swapping = true;
            a.armTime = 5;  // que no se lo piense otra vez antes de lanzarla
            a.flushTime = 0;
            return false;
        }
        go = true;
    } else if (holding && a.inSight && a.attackCd <= 0) {
        at[0] = t.pos[0], at[1] = t.pos[1], at[2] = t.pos[2] + 10;
        go = canThrowAt(a, *g, at, t.ref);
        if (!go) a.armTime = 0, a.attackCd = 0.5f;
    } else if (holding && !a.inSight) {
        a.armTime = 0;  // se le ha pasado la ocasión
    }
    if (!go || !a.weaponOut) return false;
    if (a.flush == Combatant::kFlushReady) a.flush = Combatant::kFlushDone;
    std::memcpy(a.throwAt, at, sizeof at);
    a.throwing = true, a.thrown = false;
    playClip(a, kClipAttack, false, 1, 0.1f, true);
    faceTowards(a, a.throwAt, dt);
    return true;
}

void CombatWorld::throwGrenade(Combatant& a) {
    const WeaponStats& w = a.weapon;
    if (!w.thrown()) return;
    float from[3];
    throwFrom(a, from);
    Projectile p;
    if (!throwArc(from, a.throwAt, w, p.vel)) return;  // se ha movido y ya no llega
    std::memcpy(p.pos, from, sizeof from);
    const float speed = std::max(100.0f, w.projectile.speed);
    for (float& v : p.vel) v += (rnd() - rnd()) * speed * kThrowError;
    p.gravity = std::max(0.05f, w.projectile.gravity);
    p.life = w.projectile.timer > 0.2f ? w.projectile.timer : 3.0f;
    p.owner = a.ref, p.weapon = w.formId, p.impactData = w.impactData;
    p.damage = float(w.damage), p.critDamage = 0, p.critChance = 0, p.limbMult = 1;
    p.explosion = w.projectile.explosionId;
    p.bounce = true;
    p.model = !w.projectile.model.empty() ? w.projectile.model : w.model;
    noteThrow(p);
    projectiles_.push_back(p);
    ++grenadesThrown_;
    if (actors && query && query->isActor(a.ref)) actors->removeItem(a.ref, w.formId, 1, true);
    const char* why = a.flush == Combatant::kFlushDone ? " (estaba escondido)" : "";
    say("  " + a.edid + " lanza " + w.edid + " a " + std::to_string(int(std::hypot(a.throwAt[0] - from[0], a.throwAt[1] - from[1]))) + " unidades" + why);
}

// ------------------------------------------------------------------ curarse

const CombatWorld::Aid& CombatWorld::aidOf(uint32_t form) {
    auto [it, fresh] = aids_.try_emplace(form);
    Aid& out = it->second;
    if (!fresh) return out;
    const Record* r = esm_.byFormId(form);
    std::vector<SubRecord> s;
    std::vector<uint8_t> scratch;
    if (!r || r->type != fourcc("ALCH") || !esm_.subRecords(*r, s, scratch)) return out;
    bool heals = false;
    for (const SubRecord& x : s) {
        if (x.type == fourcc("ENIT") && x.size >= 20) out.sound = rd32(x.data + 16);
        if (x.type == fourcc("EFID") && x.size >= 4) {
            // Solo los que tocan la Salud sin quitarla: valor (0) o estimulante (34)
            heals = false;
            const Record* m = esm_.byFormId(rd32(x.data));
            std::vector<SubRecord> ms;
            std::vector<uint8_t> mscratch;
            if (!m || m->type != fourcc("MGEF") || !esm_.subRecords(*m, ms, mscratch)) continue;
            for (const SubRecord& d : ms)
                if (d.type == fourcc("DATA") && d.size >= 72) {
                    const uint32_t kind = rd32(d.data + 64);
                    heals = (kind == 0 || kind == 34) && rd32(d.data + 68) == uint32_t(av::Health) && !(rd32(d.data) & 0x4);
                }
        }
        if (x.type == fourcc("EFIT") && x.size >= 4 && heals) out.heals += float(rd32(x.data));
    }
    return out;
}

bool CombatWorld::aidThink(Combatant& a, float dt) {
    a.aidTime -= dt;
    if (a.aiding) {
        if (a.anim.clip == kClipAid && !a.anim.finished()) return true;
        const uint32_t form = a.aiding;
        a.aiding = 0;  // aunque un golpe corte la animación, hace efecto
        takeAid(a, form);
        return false;
    }
    if (a.aidTime > 0 || !actors || !query || a.throwing || a.swapping || a.hitStun > 0) return false;
    if ((a.anim.clip == kClipAttack || a.anim.clip == kClipReload || a.anim.clip == kClipEquip) && !a.anim.finished()) return false;
    const float limit = float(query->gameSetting("iAICombatRestoreHealthPercentage", 60));
    if (a.health / std::max(1.0f, a.maxHealth) * 100 >= limit || !query->isActor(a.ref)) return false;
    a.aidTime = float(query->gameSetting("fCombatItemRestoreTimer", 3));
    uint32_t best = 0;
    float most = 0;
    for (uint32_t form : actors->itemsOf(a.ref))
        if (const Aid& d = aidOf(form); d.heals > most) most = d.heals, best = form;
    if (!best) return false;
    if (best == kStimpakForm && a.anims && a.anims->aid) {
        a.aiding = best;
        playClip(a, kClipAid, false, 1, 0.15f, true);
        return true;
    }
    takeAid(a, best);  // lo demás no tiene animación de pie
    return false;
}

void CombatWorld::takeAid(Combatant& a, uint32_t form) {
    if (actors->itemCount(a.ref, form) <= 0) return;
    const float before = a.health;
    actors->removeItem(a.ref, form, 1, true);
    actors->castOnSelf(a.ref, form);
    readHealth(a);
    sound(aidOf(form).sound, a.pos);
    a.aidTime = float(query->gameSetting("fCombatItemRestoreTimer", 3));
    ++aidsTaken_;
    say("  " + a.edid + " se toma " + query->editorId(form) + ": salud " + std::to_string(int(before)) + " -> " + std::to_string(int(a.health)) +
        "/" + std::to_string(int(a.maxHealth)));
}

}  // namespace f3
