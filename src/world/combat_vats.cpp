// V.A.T.S.: el mundo se para, se eligen blancos y partes del cuerpo con su probabilidad de acierto, los disparos van
// a una cola que cuesta puntos de acción y luego salen a cámara lenta. Ver combat.h (CombatWorld, "V.A.T.S.").
// La probabilidad es una cuenta propia con los datos del juego: habilidad del arma, Percepción, la suma del arma
// (DNAM), la de la parte (BPTD), la distancia respecto al alcance del arma y si se ve la parte.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/combat.h"
#include "world/effects.h"
#include "world/player_stats.h"

namespace f3 {
namespace {

float len3(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

constexpr float kMostChance = 0.95f;
// Lo que suma Concentrated Fire por cada disparo ya puesto en esa parte: los datos solo dicen que se tiene, no cuánto da
constexpr float kConcentrate = 0.05f;
constexpr float kPalmTime = 30;       // lo que dura la parálisis de Paralyzing Palm (la de su SPEL)
// El Mysterious Stranger, en segundos de verdad: lo que se espera a que esté leído, lo que apunta y lo que se queda
constexpr float kStrangerWait = 4, kStrangerAim = 1.2f, kStrangerStay = 1.6f;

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
    const WeaponStats& w = inHand();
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
    if (w.melee()) {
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
    // Las ventajas del jugador: Commando, Gunslinger, Sniper (solo a la cabeza), Wired Reflexes
    if (actors) {
        const int condition = limb == kLimbBrain ? int(av::BrainCondition) : bodyPartOfLimb(limb) == kPartHead ? int(av::PerceptionCondition) : -1;
        ch = float(actors->perkEntry(entry::HitChance, ch, c.ref, w.formId, condition));
    }
    return std::clamp(ch, 0.0f, kMostChance);
}

void CombatWorld::vatsConcentrate() {
    const bool on = actors && actors->perkEntry(entry::ConcentratedFire, 0) > 0;
    for (VatsTarget& t : vatsTargets_)
        for (VatsPart& p : t.parts) {
            p.chance = p.base;
            if (!on || p.base <= 0) continue;
            for (const VatsShot& s : vatsShots_) if (s.ref == t.ref && s.limb == p.limb) p.chance += kConcentrate;
            p.chance = std::min(std::max(kMostChance, p.base), p.chance);
        }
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
    if (vatsClassic && (input_.look[0] != 0 || input_.look[1] != 0)) look[0] = input_.look[0], look[1] = input_.look[1];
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
        for (VatsPart& p : t.parts) p.base = p.chance;
        vatsTargets_.push_back(std::move(t));
    }
    vatsConcentrate();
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
    const WeaponStats& w = inHand();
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
    if (bulletCamera) bursts_.want(bulletModel(playerWeapon_));  // que esté leída al disparar
    say("  V.A.T.S.: " + std::to_string(vatsTargets_.size()) + " blancos, " + std::to_string(int(actionPoints())) +
        " puntos de acción");
    return true;
}

void CombatWorld::vatsCancel() {
    if (stranger_.ref && events) events->strangerLeaves(stranger_.ref);
    stranger_ = {};
    vatsMode_ = 0;
    vatsShots_.clear();
    bulletCancel();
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
    const float cost = inHand().actionCost();
    if (vatsPointsLeft() < cost || p.chance <= 0) return false;
    vatsShots_.push_back({t.ref, p.limb, p.chance, cost});
    say("  V.A.T.S.: " + t.name + ", " + p.name + " (" + std::to_string(int(std::lround(p.chance * 100))) + "%)");
    vatsConcentrate();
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
    vatsKill_ = false;
    stranger_ = {};
}

void CombatWorld::vatsInput(const PlayerCombatInput& in) {
    bool edge = in.vats && !vatsWas_;
    if (vatsMode_ == 0 && !playerWeapon_.formId && in.fistPose[0]) {
        // Con la izquierda vacía, su gatillo también es para pegar: entra al soltarlo, si ha sido un toque sin golpe
        if (edge) leftTap_ = true, leftHeld_ = 0;
        edge = !in.vats && vatsWas_ && leftTap_ && leftHeld_ < 0.4f;
    }
    vatsWas_ = in.vats;
    if (edge) {
        if (vatsMode_ == 0) vatsSound(vatsEnter() ? "UIVATSEnter" : "UIVATSEnterFail");
        else if (vatsMode_ == 1) vatsExecute();
    }
    const bool trig = in.trigger > 0.55f;
    if (vatsMode_ == 1 && vatsClassic) {
        vatsClassicInput(in, trig && !vatsTrigWas_);
    } else if (vatsMode_ == 1) {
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
        // Como en el otro modo: A ejecuta lo que hay en la cola, y B quita el último disparo o sale
        if (in.accept && !acceptWas_ && !vatsShots_.empty()) vatsExecute();
        else if (in.back && !backWas_) vatsUndo();
    }
    vatsTrigWas_ = trig;
    stickWas_[0] = in.stick[0], stickWas_[1] = in.stick[1];
    const float left = std::hypot(in.leftStick[0], in.leftStick[1]);
    leftWas_ = left > (leftWas_ ? 0.3f : 0.6f);  // hay que soltarlo para dar otro paso
    acceptWas_ = in.accept, backWas_ = in.back;
}

void CombatWorld::vatsSound(const char* edid) {
    if (vatsClassic) sound(soundNamed(edid), nullptr);
}

// El mundo está parado: lo que se vio al entrar (quién está a la vista, qué probabilidad tiene cada parte) no cambia
void CombatWorld::vatsClassicInput(const PlayerCombatInput& in, bool pull) {
    if (std::fabs(in.stick[0]) > 0.6f && std::fabs(stickWas_[0]) <= 0.6f) {
        const int was = vatsT_;
        vatsTurn(in.stick[0] > 0 ? 1 : -1);
        if (vatsT_ != was) vatsSound("UIVATSSelectTarget");
    }
    if (!leftWas_ && std::hypot(in.leftStick[0], in.leftStick[1]) > 0.6f) {
        const int was = vatsP_;
        vatsStep(in.leftStick[0], in.leftStick[1]);
        if (vatsP_ != was) vatsSound("UIVATSMove");
    }
    if (pull) vatsSound(vatsAddShot() ? "UIVATSSelectTargetPart" : "UIVATSInsufficientAP");
    if (in.accept && !acceptWas_) {
        if (vatsShots_.empty()) vatsSound("UIVATSInsufficientAP");
        else vatsSound("UIVATSReady"), vatsExecute();
    } else if (in.back && !backWas_) {
        vatsUndo();
        vatsSound(vatsMode_ == 0 ? "UIVATSExit" : "UIVATSMove");
    }
}

namespace {
// Derecha y arriba de quien mira de eye a at
void viewAxes(const float eye[3], const float at[3], float right[3], float up[3]) {
    float f[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    const float l = std::max(1e-3f, len3(f)), h = std::max(1e-3f, std::hypot(f[0], f[1]));
    right[0] = f[1] / h, right[1] = -f[0] / h, right[2] = 0;
    up[0] = -f[0] * f[2] / (h * l), up[1] = -f[1] * f[2] / (h * l), up[2] = h / l;
}
}  // namespace

void CombatWorld::vatsTurn(int dir) {
    const int n = int(vatsTargets_.size());
    if (n < 2 || !dir) return;
    // De izquierda a derecha desde donde se mira (ángulo respecto al primero: caben todos en menos de media vuelta)
    auto angle = [&](int i) {
        const Combatant *a = combatant(vatsTargets_[0].ref), *b = combatant(vatsTargets_[size_t(i)].ref);
        if (!a || !b) return 0.0f;
        const float ax = a->pos[0] - input_.eye[0], ay = a->pos[1] - input_.eye[1], bx = b->pos[0] - input_.eye[0], by = b->pos[1] - input_.eye[1];
        return std::atan2(ay * bx - ax * by, ax * bx + ay * by);
    };
    std::vector<std::pair<float, int>> order;
    for (int i = 0; i < n; ++i) order.push_back({angle(i), i});
    std::sort(order.begin(), order.end());
    for (int i = 0; i < n; ++i)
        if (order[size_t(i)].second == vatsT_) {
            vatsSelect(order[size_t(((i + dir) % n + n) % n)].second - vatsT_, 0);
            return;
        }
}

void CombatWorld::vatsStep(float x, float y) {
    if (vatsT_ >= int(vatsTargets_.size())) return;
    const auto& parts = vatsTargets_[size_t(vatsT_)].parts;
    const float l = std::hypot(x, y);
    if (vatsP_ >= int(parts.size()) || l < 1e-3f) return;
    const float* from = parts[size_t(vatsP_)].pos;
    float right[3], up[3];
    viewAxes(input_.eye, from, right, up);
    int best = -1;
    float least = 1e30f;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (int(i) == vatsP_) continue;
        const float d[3] = {parts[i].pos[0] - from[0], parts[i].pos[1] - from[1], parts[i].pos[2] - from[2]};
        const float px = d[0] * right[0] + d[1] * right[1], py = d[0] * up[0] + d[1] * up[1] + d[2] * up[2];
        const float far = std::max(0.5f, std::hypot(px, py)), along = (px * x + py * y) / (far * l);
        if (along < 0.25f) continue;  // hacia otro lado
        const float cost = far / (along * along);
        if (cost < least) least = cost, best = int(i);
    }
    if (best >= 0) vatsP_ = best;
}

bool CombatWorld::vatsCanAdd() const {
    if (vatsMode_ != 1 || vatsT_ >= int(vatsTargets_.size())) return false;
    const auto& parts = vatsTargets_[size_t(vatsT_)].parts;
    return vatsP_ < int(parts.size()) && parts[size_t(vatsP_)].chance > 0 && vatsPointsLeft() >= inHand().actionCost();
}

void CombatWorld::vatsUndo() {
    if (vatsMode_ != 1) return;
    if (vatsShots_.empty()) vatsCancel();
    else vatsShots_.pop_back(), vatsConcentrate();
}

bool CombatWorld::vatsBody(uint32_t ref, VatsBody& out) const {
    const Combatant* c = combatant(ref);
    if (!c || !poseOf(*c, out.world, &out.rig)) return false;
    if (c->driven) hideGone(*c, *out.rig, out.world);
    const Placement& p = c->scene->placements[size_t(c->placement)];
    out.model = &c->scene->models[size_t(p.model)];
    out.parts = c->bodyParts.get();
    out.place = p.m;
    std::memcpy(out.center, c->pos, sizeof out.center);
    out.center[2] += c->height * 0.5f;
    return true;
}

void CombatWorld::vatsTick(float dt) {
    if (vatsMode_ == 0) {
        // Los puntos de acción vuelven solos (unos 4 por segundo y algo más con Agilidad)
        const float agi = actors ? float(actors->getAV(kHookPlayerRef, av::Agility)) : 5.0f;
        if (actionPoints() < maxActionPoints()) spendActionPoints(-dt * (3.0f + agi * 0.2f));
        return;
    }
    if (vatsMode_ != 2 || bullet_.phase == BulletFlight::kLeave || bullet_.phase == BulletFlight::kFly) return;
    vatsTimer_ -= dt;
    if (vatsTimer_ > 0) return;
    if (vatsShots_.empty()) {
        if (vatsStranger(dt)) return;
        vatsMode_ = 0;
        bulletHome();
        if (vatsKill_ && actors) {  // Grim Reaper's Sprint: los puntos, otra vez
            const float now = actionPoints(), then = std::min(maxActionPoints(), float(actors->perkEntry(entry::ActionPoints, now)));
            if (then > now) spendActionPoints(now - then);
        }
        vatsSound("UIVATSExit");
        say("  V.A.T.S.: fin");
        return;
    }
    VatsShot s = vatsShots_.front();
    vatsShots_.erase(vatsShots_.begin());
    vatsFire(s);
    if (bullet_.phase == BulletFlight::kWatch) bulletHome();  // este no se sigue: desde el jugador
    vatsTimer_ = vatsShots_.empty() ? 0.5f : 0.4f;
}

void CombatWorld::vatsPalm(Combatant& c) {
    auto gs = [&](const char* n, double f) { return float(query ? query->gameSetting(n, f) : f); };
    if (!actors || c.state == Combatant::kDead || c.state == Combatant::kDown || actors->perkEntry(entry::ParalyzingPalm, 0) <= 0) return;
    if (rnd() >= gs("fVATSParalyzePalmChance", 0.3)) return;
    const Record* spell = esm_.byEditorId("PerkParalyzingPalm");
    if (!spell || isRestrained(c.ref)) return;
    actors->castOnSelf(c.ref, spell->formId);  // su efecto lo sujeta mientras dura; a los robots no les hace nada
    if (!isRestrained(c.ref)) return;
    actors->modMiscStat(kParalyzingPunches, 1);
    c.state = Combatant::kDown;
    c.downTime = kPalmTime;
    if (c.anims && !c.anims->deaths.empty()) playClip(c, kClipDeath, false, 1, 0.1f);
    say("  Paralyzing Palm: " + c.edid + " cae paralizado");
}

// Al acabarse la cola, si el último blanco sigue vivo y le queda poca salud, a veces aparece a su lado y lo remata.
// La probabilidad, la salud y la distancia son las del juego (fVATSStrangerOdds, iVATSStrangerMaxHP, fVATSStrangerDistance)
bool CombatWorld::vatsStranger(float dt) {
    auto gs = [&](const char* n, double f) { return float(query ? query->gameSetting(n, f) : f); };
    auto leave = [&]() {
        if (stranger_.ref && events) events->strangerLeaves(stranger_.ref);
        stranger_.ref = 0;
        return false;
    };
    Combatant* t = combatant(stranger_.tried ? stranger_.target : vatsLast_);
    if (!stranger_.tried) {
        stranger_.tried = true;
        if (!t || t->off || t->state == Combatant::kDead || t->state == Combatant::kDown || visitor_.valid || !events || !actors) return false;
        if (actors->perkEntry(entry::Stranger, 0) <= 0 || t->health > gs("iVATSStrangerMaxHP", 150)) return false;
        if ((query && query->isEssential(t->ref)) || rnd() >= gs("fVATSStrangerOdds", 0.1)) return false;
        // Un sitio con suelo desde el que se le vea, mejor a un lado de por donde mira el jugador
        const float dist = gs("fVATSStrangerDistance", 164), chest[3] = {t->pos[0], t->pos[1], t->pos[2] + t->height * 0.6f};
        const float line = std::atan2(input_.feet[0] - t->pos[0], input_.feet[1] - t->pos[1]);
        for (const float turn : {1.4f, -1.4f, 1.0f, -1.0f, 2.0f, -2.0f, 2.6f, -2.6f}) {
            float p[3] = {t->pos[0] + std::sin(line + turn) * dist, t->pos[1] + std::cos(line + turn) * dist, t->pos[2]};
            if (!groundAt(p[0], p[1], t->pos[2] + 60, t->pos[2] - 60, p[2])) continue;
            const float eye[3] = {p[0], p[1], p[2] + 100};
            if (!clearLine(eye, chest)) continue;
            stranger_.ref = events->strangerComes(p, std::atan2(t->pos[0] - p[0], t->pos[1] - p[1]));
            break;
        }
        if (!stranger_.ref) return false;
        stranger_.target = t->ref;
        setRestrained(stranger_.ref, true);  // lo lleva esto, no su IA
        sound(soundNamed(rnd() < 0.5f ? "MUSMysteriousStrangerA01" : "MUSMysteriousStrangerA02"), nullptr);
        say("  Mysterious Stranger: viene por " + t->edid);
        return true;
    }
    if (!stranger_.ref) return false;
    stranger_.time += dt / kFireScale;
    Combatant* s = combatant(stranger_.ref);
    if (stranger_.step == 0) {
        if (!s) return stranger_.time < kStrangerWait || leave();
        s->weaponOut = true, s->driven = true;
        playClip(*s, kClipIdle, true, 1, 0.1f);
        actors->modMiscStat(kStrangerVisits, 1);
        stranger_.step = 1, stranger_.time = 0;
    } else if (stranger_.step == 1 && stranger_.time >= kStrangerAim) {
        if (!s || !t || t->state == Combatant::kDead) return leave();
        const float from[3] = {s->weaponShown ? s->weaponM[12] : s->pos[0], s->weaponShown ? s->weaponM[13] : s->pos[1],
                               s->weaponShown ? s->weaponM[14] : s->pos[2] + s->height * 0.72f};
        const float to[3] = {t->pos[0], t->pos[1], t->pos[2] + t->height * 0.65f};
        float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const float l = std::max(1e-3f, len3(d));
        for (float& v : d) v /= l;
        const float back[3] = {-d[0], -d[1], -d[2]};
        playClip(*s, kClipAttack, false, 1, 0.05f, true);
        if (s->hasWeapon) {
            sound(s->weapon.soundShoot3D, from);
            muzzleFlash(s->weapon, from, d, s->ref);
            shotTrail(s->weapon, from, to, s->ref);
            bodyImpact(to, back, s->weapon.impactData, *t);
        }
        applyDamage(*t, t->maxHealth * 10, kPartTorso, kHookPlayerRef, s->hasWeapon ? s->weapon.formId : 0, 1);  // cuenta como del jugador
        stranger_.step = 2, stranger_.time = 0;
    } else if (stranger_.step == 2 && stranger_.time >= kStrangerStay) {
        return leave();
    }
    return true;
}

void CombatWorld::vatsFire(const VatsShot& s) {
    vatsLast_ = s.ref;
    Combatant* c = combatant(s.ref);
    if (!c || c->off || c->state == Combatant::kDead) return;  // ya caído: no se gastan los puntos
    const WeaponStats& w = inHand();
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
    if (w.melee()) {
        sound(w.soundSwingOrEmpty, nullptr);
        if (!hit) return;
        float back[3] = {-d[0], -d[1], -d[2]};
        bodyImpact(aimAt, back, w.impactData, *c);
        float limb = w.limbDamageMult;
        float dmg = strike(kHookPlayerRef, c->ref, w.formId, true, float(w.damage), float(w.critDamage), w.critChanceMult, limb);
        applyDamage(*c, dmg, part, kHookPlayerRef, w.formId, limb);
        c->lastHitLimb = s.limb;
        if (c->state == Combatant::kDead) c->killLimb = s.limb;
        if (!playerWeapon_.formId) vatsPalm(*c);
        if (onHaptic) onHaptic(0.9f, 0.12f);
        return;
    }
    VatsPlan p;
    p.shot = s, p.weapon = w.formId, p.hit = hit;
    p.missile = !w.projectile.hitscan && w.projectileId && w.projectile.explosionId;
    std::memcpy(p.from, from, sizeof p.from), std::memcpy(p.dir, d, sizeof p.dir);
    for (int k = 0; k < 3; ++k) p.end[k] = hit ? aimAt[k] : from[k] + d[k] * dist;
    if (bulletFollows(p)) {
        bulletStart(p);
        return;
    }
    vatsShoot(p, true);
    vatsLand(p);
}

void CombatWorld::vatsRoll(VatsPlan& p) {
    if (p.rolled) return;
    const WeaponStats& w = inHand();
    p.rolled = true;
    for (int i = 0; i < std::max(1, w.numProjectiles); ++i) {
        float limb = w.limbDamageMult;
        p.damage += strike(kHookPlayerRef, p.shot.ref, w.formId, false, w.pelletDamage(), float(w.critDamage), w.critChanceMult, limb);
    }
}

// Arma de fuego: como un disparo del gatillo, pero hacia la parte elegida
void CombatWorld::vatsShoot(const VatsPlan& p, bool trail) {
    const WeaponStats& w = inHand();
    sound(w.soundShoot2D ? w.soundShoot2D : w.soundShoot3D, nullptr);
    muzzleFlash(w, p.from, p.dir, 0);
    recoil_ = 1;
    shotHaptic(w);
    if (actors) actors->weaponFired(kHookPlayerRef, w.formId);
    if (w.usesAmmo()) {
        clip_ -= w.ammoUse;
        useAmmo(w.ammoUse);
    }
    if (trail && p.hit && !p.missile) shotTrail(w, p.from, p.end, kHookPlayerRef);
}

void CombatWorld::vatsLand(VatsPlan& plan) {
    const WeaponStats& w = inHand();
    const float *from = plan.from, *d = plan.dir;
    const bool seen = bullet_.phase == BulletFlight::kWatch;  // ya se la ha visto volar
    if (plan.missile) {
        // Misiles: salen hacia la parte; explotan al tocar
        Projectile p;
        std::memcpy(p.pos, from, sizeof(p.pos));
        if (seen)  // lo que queda, desde donde ha llegado
            for (int k = 0; k < 3; ++k) p.pos[k] = bulletView_.bullet[k] - d[k] * 20;
        for (int k = 0; k < 3; ++k) p.vel[k] = d[k] * w.projectile.speed;
        p.life = w.projectile.range / w.projectile.speed;
        p.gravity = 0;
        p.owner = kHookPlayerRef, p.weapon = w.formId, p.impactData = w.impactData;
        p.damage = float(w.damage), p.critDamage = float(w.critDamage), p.critChance = w.critChanceMult;
        p.limbMult = w.limbDamageMult;
        p.explosion = w.projectile.explosionId;
        p.model = w.projectile.model;
        noteThrow(p);
        projectiles_.push_back(p);
        showProjectile(projectiles_.back());
        return;
    }
    if (!plan.hit) {
        traceShot(from, d, std::max(w.projectile.range, 4000.0f), kHookPlayerRef, w.formId, w.pelletDamage(),
                  float(w.critDamage), w.critChanceMult, w.limbDamageMult, w.impactData);
        if (!seen) shotTrail(w, from, shotEnd_, kHookPlayerRef);
        return;
    }
    Combatant* c = combatant(plan.shot.ref);
    if (!c) return;
    float back[3] = {-d[0], -d[1], -d[2]};
    bodyImpact(plan.end, back, w.impactData, *c);
    vatsRoll(plan);
    applyDamage(*c, plan.damage, bodyPartOfLimb(plan.shot.limb), kHookPlayerRef, w.formId, w.limbDamageMult);
    c->lastHitLimb = plan.shot.limb;
    if (c->state == Combatant::kDead) c->killLimb = plan.shot.limb;
}

}  // namespace f3
