// V.A.T.S.: el mundo se para, se eligen blancos y partes del cuerpo con su probabilidad de acierto, los disparos van
// a una cola que cuesta puntos de acción y luego salen a cámara lenta. Ver combat.h (CombatWorld, "V.A.T.S.").
// La probabilidad es una cuenta propia con los datos del juego: habilidad del arma, Percepción, la suma del arma
// (DNAM), la de la parte (BPTD), la distancia respecto al alcance del arma y si se ve la parte.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/combat.h"
#include "world/player_stats.h"

namespace f3 {
namespace {

float len3(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

}  // namespace

float CombatWorld::maxActionPoints() const {
    if (actors) {
        const double m = actors->getPermanentAV(kHookPlayerRef, av::ActionPoints);
        if (m > 0) return float(m);
    }
    return 80;
}

float CombatWorld::actionPoints() const {
    if (actors && actors->getPermanentAV(kHookPlayerRef, av::ActionPoints) > 0)
        return float(actors->getAV(kHookPlayerRef, av::ActionPoints));
    return ownAp_ < 0 ? maxActionPoints() : ownAp_;
}

void CombatWorld::spendActionPoints(float n) {
    if (actors && actors->getPermanentAV(kHookPlayerRef, av::ActionPoints) > 0) {
        if (n > 0) actors->damageAV(kHookPlayerRef, av::ActionPoints, n);
        else actors->restoreAV(kHookPlayerRef, av::ActionPoints, -n);
        return;
    }
    ownAp_ = std::clamp(actionPoints() - n, 0.0f, maxActionPoints());
}

float CombatWorld::vatsPointsLeft() const {
    float n = actionPoints();
    for (const VatsShot& s : vatsShots_) n -= s.cost;
    return n;
}

void CombatWorld::setVatsTarget(uint32_t ref, bool on) {
    if (on) noVats_.erase(ref);
    else noVats_.insert(ref);
    if (Combatant* c = combatant(ref)) c->vatsTarget = on;
}

float CombatWorld::vatsChance(const Combatant& c, const BodyPartDef& part, float dist) const {
    const WeaponStats& w = playerWeapon_;
    const int limb = part.limb;
    if (limb >= 0 && limb < 32 && (c.limbsGone >> limb) & 1) return 0;
    float skill = 50, per = 5;
    if (actors) {
        if (w.skill) skill = float(actors->getAV(kHookPlayerRef, int(w.skill)));
        per = float(actors->getAV(kHookPlayerRef, av::Perception));
    }
    (void)per;
    auto gs = [&](const char* n, double f) { return float(query ? query->gameSetting(n, f) : f); };
    float ch;
    if (!w.formId || w.melee()) {
        // Cuerpo a cuerpo: al alcance del brazo, seguro; fuera, nada
        if (dist > c.radius + 100.0f * w.reach + 60.0f) return 0;
        ch = 1.0f;
    } else {
        // Armas de fuego: el cono de dispersión del arma a esa distancia frente al tamaño de la parte. La dispersión
        // baja con la habilidad (fGunSpreadSkillBase) y el margen de V.A.T.S. la recorta (fVATSRangeSpreadUncertainty)
        const float skillBase = gs("fGunSpreadSkillBase", 0.5);
        const float skillMul = std::clamp(skillBase + (1.0f - skillBase) * (1.0f - skill / 100.0f), 0.1f, 1.5f);
        const float maxDeg = gs("fVATSRangeSpreadMax", 3.0);
        const float deg = std::min(maxDeg, (w.minSpread + w.spread * skillMul) * gs("fVATSRangeSpreadUncertainty", 0.7));
        const float cone = std::max(1.0f, dist * std::tan(deg * 3.14159265f / 180.0f));
        const float h = c.height > 1 ? c.height : 100.0f;
        const bool torso = part.limb < 0 || part.name == "Torso";
        const float target = std::max(2.0f, h * (torso ? 0.22f : 0.09f));
        ch = target >= cone ? 1.0f : (target * target) / (cone * cone);
        ch = std::pow(ch, 0.5f);  // el área cuenta, pero no tan a lo bruto: lejos sigue habiendo opciones
    }
    // La parte del cuerpo (BPTD) y el arma (su bonificación de V.A.T.S.)
    ch *= float(std::max(part.toHit, 5)) / 100.0f * (1.0f + float(w.vatsChance) / 100.0f);
    return std::clamp(ch, 0.0f, 0.95f);
}

void CombatWorld::vatsBuild() {
    // Lo elegido se conserva aunque cambie el orden
    uint32_t selRef = 0;
    int selLimb = -1;
    if (vatsT_ < int(vatsTargets_.size())) {
        selRef = vatsTargets_[size_t(vatsT_)].ref;
        if (vatsP_ < int(vatsTargets_[size_t(vatsT_)].parts.size())) selLimb = vatsTargets_[size_t(vatsT_)].parts[size_t(vatsP_)].limb;
    }
    vatsTargets_.clear();
    const bool melee = !playerWeapon_.formId || playerWeapon_.melee();
    const float maxDist = melee ? 400.0f : 4500.0f;
    float look[2] = {input_.aim[0], input_.aim[1]};
    float ll = std::sqrt(look[0] * look[0] + look[1] * look[1]);
    for (const Combatant& c : actors_) {
        if (c.off || c.ashed || c.state == Combatant::kDead || !c.vatsTarget || noVats_.count(c.ref)) continue;
        float center[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
        float d[3] = {center[0] - input_.eye[0], center[1] - input_.eye[1], center[2] - input_.eye[2]};
        float dist = len3(d);
        if (dist > maxDist) continue;
        // Delante (unos 75 grados a cada lado de donde apunta el arma) y a la vista
        float hd = std::sqrt(d[0] * d[0] + d[1] * d[1]);
        if (ll > 0.1f && hd > 30 && (d[0] * look[0] + d[1] * look[1]) / (hd * ll) < 0.26f) continue;
        if (!clearLine(input_.eye, center)) continue;
        VatsTarget t;
        t.ref = c.ref;
        t.name = c.name.empty() ? c.edid : c.name;
        t.dist = dist;
        if (c.bodyParts) {
            for (const BodyPartDef& bp : c.bodyParts->parts) {
                if (bp.limb == kLimbWeapon || bp.limb == kLimbBrain) continue;
                VatsPart vp;
                vp.limb = bp.limb;
                vp.name = bp.name;
                if (!bonePos(c, bp.target.empty() ? bp.node : bp.target, vp.pos))
                    std::memcpy(vp.pos, center, sizeof(vp.pos));
                float pd[3] = {vp.pos[0] - input_.eye[0], vp.pos[1] - input_.eye[1], vp.pos[2] - input_.eye[2]};
                vp.chance = clearLine(input_.eye, vp.pos) ? vatsChance(c, bp, len3(pd)) : 0.0f;
                if ((c.limbsGone >> bp.limb) & 1) continue;
                t.parts.push_back(vp);
            }
        }
        if (t.parts.empty()) {
            BodyPartDef torso;
            torso.name = "Torso";
            torso.toHit = 60;
            VatsPart vp;
            vp.name = torso.name;
            std::memcpy(vp.pos, center, sizeof(vp.pos));
            vp.chance = vatsChance(c, torso, dist);
            t.parts.push_back(vp);
        }
        vatsTargets_.push_back(std::move(t));
    }
    std::sort(vatsTargets_.begin(), vatsTargets_.end(), [](const VatsTarget& a, const VatsTarget& b) { return a.dist < b.dist; });
    vatsT_ = 0, vatsP_ = 0;
    for (size_t i = 0; i < vatsTargets_.size(); ++i) {
        if (vatsTargets_[i].ref != selRef) continue;
        vatsT_ = int(i);
        for (size_t k = 0; k < vatsTargets_[i].parts.size(); ++k)
            if (vatsTargets_[i].parts[k].limb == selLimb) vatsP_ = int(k);
    }
    // Sin elección: el tronco
    if (!selRef && !vatsTargets_.empty())
        for (size_t k = 0; k < vatsTargets_[0].parts.size(); ++k)
            if (vatsTargets_[0].parts[k].limb == kLimbTorso) vatsP_ = int(k);
}

bool CombatWorld::vatsEnter() {
    if (vatsMode_ != 0 || playerDead_) return false;
    const WeaponStats& w = playerWeapon_;
    if (w.thrown() || w.mine()) {
        say("  V.A.T.S.: no con " + w.edid);
        return false;
    }
    if (actionPoints() < w.actionCost()) {
        say("  V.A.T.S.: faltan puntos de acción (" + std::to_string(int(actionPoints())) + ")");
        return false;
    }
    vatsT_ = vatsP_ = 0;
    pointedT_ = pointedP_ = -1;
    vatsTargets_.clear();
    vatsBuild();
    if (vatsTargets_.empty()) {
        say("  V.A.T.S.: no hay blancos");
        return false;
    }
    vatsMode_ = 1;
    vatsShots_.clear();
    say("  V.A.T.S.: " + std::to_string(vatsTargets_.size()) + " blancos, " + std::to_string(int(actionPoints())) +
        " puntos de acción");
    return true;
}

void CombatWorld::vatsCancel() {
    vatsMode_ = 0;
    vatsShots_.clear();
}

void CombatWorld::vatsSelect(int dTarget, int dPart) {
    if (vatsTargets_.empty()) return;
    const int n = int(vatsTargets_.size());
    if (dTarget) {
        vatsT_ = ((vatsT_ + dTarget) % n + n) % n;
        vatsP_ = 0;
        const auto& parts = vatsTargets_[size_t(vatsT_)].parts;
        for (size_t k = 0; k < parts.size(); ++k)
            if (parts[k].limb == kLimbTorso) vatsP_ = int(k);
    }
    const int np = int(vatsTargets_[size_t(vatsT_)].parts.size());
    if (dPart && np) vatsP_ = ((vatsP_ + dPart) % np + np) % np;
}

bool CombatWorld::vatsAddShot() {
    if (vatsMode_ != 1 || vatsT_ >= int(vatsTargets_.size())) return false;
    const VatsTarget& t = vatsTargets_[size_t(vatsT_)];
    if (vatsP_ >= int(t.parts.size())) return false;
    const VatsPart& p = t.parts[size_t(vatsP_)];
    const float cost = playerWeapon_.actionCost();
    if (vatsPointsLeft() < cost || p.chance <= 0) return false;
    vatsShots_.push_back({t.ref, p.limb, p.chance, cost});
    say("  V.A.T.S.: " + t.name + ", " + p.name + " (" + std::to_string(int(std::lround(p.chance * 100))) + "%)");
    return true;
}

void CombatWorld::vatsExecute() {
    if (vatsMode_ != 1) return;
    if (vatsShots_.empty()) {
        vatsCancel();
        return;
    }
    vatsMode_ = 2;
    vatsTimer_ = 0.12f;
}

void CombatWorld::vatsInput(const PlayerCombatInput& in) {
    const bool edge = in.vats && !vatsWas_;
    vatsWas_ = in.vats;
    if (edge) {
        if (vatsMode_ == 0) vatsEnter();
        else if (vatsMode_ == 1) vatsExecute();
    }
    const bool trig = in.trigger > 0.55f;
    if (vatsMode_ == 1) {
        vatsBuild();
        bool stickUsed = false;
        if (std::fabs(in.stick[0]) > 0.6f && std::fabs(stickWas_[0]) < 0.3f) vatsSelect(in.stick[0] > 0 ? 1 : -1, 0), stickUsed = true;
        if (std::fabs(in.stick[1]) > 0.6f && std::fabs(stickWas_[1]) < 0.3f) vatsSelect(0, in.stick[1] > 0 ? -1 : 1), stickUsed = true;
        // Apuntar con el arma: la parte que queda más cerca de la línea del cañón (si ha cambiado)
        if (!stickUsed && in.weaponPose) {
            float best = 0.12f;
            int bt = -1, bp = -1;
            for (size_t i = 0; i < vatsTargets_.size(); ++i)
                for (size_t k = 0; k < vatsTargets_[i].parts.size(); ++k) {
                    const float* q = vatsTargets_[i].parts[k].pos;
                    float d[3] = {q[0] - in.muzzle[0], q[1] - in.muzzle[1], q[2] - in.muzzle[2]};
                    float l = len3(d);
                    if (l < 1) continue;
                    float c = (d[0] * in.aim[0] + d[1] * in.aim[1] + d[2] * in.aim[2]) / l;
                    float ang = std::acos(std::clamp(c, -1.0f, 1.0f));
                    if (ang < best) best = ang, bt = int(i), bp = int(k);
                }
            if (bt >= 0 && (bt != pointedT_ || bp != pointedP_)) vatsT_ = bt, vatsP_ = bp;
            pointedT_ = bt, pointedP_ = bp;
        }
        if (trig && !vatsTrigWas_) vatsAddShot();
    }
    vatsTrigWas_ = trig;
    stickWas_[0] = in.stick[0], stickWas_[1] = in.stick[1];
}

void CombatWorld::vatsTick(float dt) {
    if (vatsMode_ == 0) {
        // Los puntos de acción vuelven solos (unos 4 por segundo y algo más con Agilidad)
        const float agi = actors ? float(actors->getAV(kHookPlayerRef, av::Agility)) : 5.0f;
        if (actionPoints() < maxActionPoints()) spendActionPoints(-dt * (3.0f + agi * 0.2f));
        return;
    }
    if (vatsMode_ != 2) return;
    vatsTimer_ -= dt;
    if (vatsTimer_ > 0) return;
    if (vatsShots_.empty()) {
        vatsMode_ = 0;
        say("  V.A.T.S.: fin");
        return;
    }
    VatsShot s = vatsShots_.front();
    vatsShots_.erase(vatsShots_.begin());
    vatsFire(s);
    vatsTimer_ = vatsShots_.empty() ? 0.5f : 0.4f;
}

void CombatWorld::vatsFire(const VatsShot& s) {
    Combatant* c = combatant(s.ref);
    if (!c || c->off || c->state == Combatant::kDead) return;  // ya caído: no se gastan los puntos
    const WeaponStats& w = playerWeapon_;
    const BodyPartDef* bp = c->bodyParts ? c->bodyParts->byLimb(s.limb) : nullptr;
    float aimAt[3] = {c->pos[0], c->pos[1], c->pos[2] + c->height * 0.5f};
    if (bp) bonePos(*c, bp->target.empty() ? bp->node : bp->target, aimAt);
    const int part = bodyPartOfLimb(s.limb);
    // Munición: si se acaba el cargador, recarga sin esperar; sin munición se acaba la cola
    if (w.usesAmmo() && clip_ <= 0) {
        if (reserve() <= 0 && playerAmmoCount() <= 0) {
            say("  V.A.T.S.: sin munición");
            vatsShots_.clear();
            return;
        }
        clip_ = std::min(w.clipSize, playerAmmoCount());
        if (onHaptic) onHaptic(0.3f, 0.05f);
    }
    spendActionPoints(s.cost);
    const bool hit = rnd() < s.chance;
    const float* from = input_.weaponPose ? input_.muzzle : input_.eye;
    float d[3] = {aimAt[0] - from[0], aimAt[1] - from[1], aimAt[2] - from[2]};
    float dist = len3(d);
    for (float& v : d) v /= std::max(dist, 1e-3f);
    if (!hit) {
        // Fallo: la bala pasa a un lado
        float side[3] = {-d[1], d[0], 0};
        float sl = std::max(1e-3f, std::sqrt(side[0] * side[0] + side[1] * side[1]));
        float off = (c->radius + 20.0f + rnd() * 25.0f) * (rnd() < 0.5f ? -1.0f : 1.0f);
        float miss[3] = {aimAt[0] + side[0] / sl * off, aimAt[1] + side[1] / sl * off, aimAt[2] + (rnd() - 0.3f) * 30.0f};
        for (int k = 0; k < 3; ++k) d[k] = miss[k] - from[k];
        dist = len3(d);
        for (float& v : d) v /= std::max(dist, 1e-3f);
    }
    const std::string who = c->name.empty() ? c->edid : c->name;
    say("  V.A.T.S.: " + std::string(hit ? "acierta en " : "falla ") + (bp ? bp->name : std::string("Torso")) + " de " + who);
    if (!w.formId || w.melee()) {
        sound(w.soundSwingOrEmpty, nullptr);
        if (!hit) return;
        float back[3] = {-d[0], -d[1], -d[2]};
        bodyImpact(aimAt, back, w.impactData, *c);
        float limb = w.limbDamageMult;
        float base = w.formId ? float(w.damage) : float(std::max(2, int(actors ? actors->getAV(kHookPlayerRef, av::MeleeDamage) : 2)));
        float dmg = strike(kHookPlayerRef, c->ref, w.formId, true, base, float(w.critDamage), w.critChanceMult, limb);
        applyDamage(*c, dmg, part, kHookPlayerRef, w.formId, limb);
        c->lastHitLimb = s.limb;
        if (c->state == Combatant::kDead) c->killLimb = s.limb;
        if (onHaptic) onHaptic(0.9f, 0.12f);
        return;
    }
    // Arma de fuego: como un disparo del gatillo, pero hacia la parte elegida
    sound(w.soundShoot2D ? w.soundShoot2D : w.soundShoot3D, nullptr);
    effect(CombatEffect::kMuzzleFlash, from, d, w.projectile.muzzleFlashTime + 0.02f, 7).model = w.projectile.muzzleFlashModel;
    recoil_ = 1;
    if (onHaptic) onHaptic(0.7f, 0.06f);
    if (actors) actors->weaponFired(kHookPlayerRef, w.formId);
    if (w.usesAmmo()) {
        clip_ -= w.ammoUse;
        useAmmo(w.ammoUse);
    }
    if (!w.projectile.hitscan && w.projectileId && w.projectile.explosionId) {
        // Misiles: salen hacia la parte; explotan al tocar
        Projectile p;
        std::memcpy(p.pos, from, sizeof(p.pos));
        for (int k = 0; k < 3; ++k) p.vel[k] = d[k] * w.projectile.speed;
        p.life = w.projectile.range / w.projectile.speed;
        p.gravity = 0;
        p.owner = kHookPlayerRef, p.weapon = w.formId, p.impactData = w.impactData;
        p.damage = float(w.damage), p.critDamage = float(w.critDamage), p.critChance = w.critChanceMult;
        p.limbMult = w.limbDamageMult;
        p.explosion = w.projectile.explosionId;
        p.model = w.projectile.model;
        projectiles_.push_back(p);
        return;
    }
    if (!hit) {
        traceShot(from, d, std::max(w.projectile.range, 4000.0f), kHookPlayerRef, w.formId, float(w.damage),
                  float(w.critDamage), w.critChanceMult, w.limbDamageMult, w.impactData);
        float end[3] = {from[0] + d[0] * dist, from[1] + d[1] * dist, from[2] + d[2] * dist};
        effect(CombatEffect::kTracer, from, d, 0.05f, 1);
        std::memcpy(effects_.back().end, end, sizeof(end));
        return;
    }
    effect(CombatEffect::kTracer, from, d, 0.05f, 1);
    std::memcpy(effects_.back().end, aimAt, sizeof(aimAt));
    float back[3] = {-d[0], -d[1], -d[2]};
    bodyImpact(aimAt, back, w.impactData, *c);
    float total = 0;
    for (int i = 0; i < std::max(1, w.numProjectiles); ++i) {
        float limb = w.limbDamageMult;
        total += strike(kHookPlayerRef, c->ref, w.formId, false, float(w.damage), float(w.critDamage), w.critChanceMult, limb);
    }
    applyDamage(*c, total, part, kHookPlayerRef, w.formId, w.limbDamageMult);
    c->lastHitLimb = s.limb;
    if (c->state == Combatant::kDead) c->killLimb = s.limb;
}

}  // namespace f3
