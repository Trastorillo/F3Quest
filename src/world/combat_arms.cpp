// Con qué arma pelea cada personaje, de las que lleva encima (CombatWorld).
//
// El juego puntúa cada arma por el daño que hace con el tiempo, y aquí también: daño por ataque (con la habilidad de
// quien la lleva, el estado del arma y los críticos) entre lo que tarda, contando su parte de la recarga. No cuentan las
// que no son para los personajes, ni las que no tienen munición. El estilo de combate (CSTY) puede preferir cuerpo a
// cuerpo o distancia, y las que no llegan al objetivo quedan detrás de las que sí.
// Estimado, porque no está en los datos: cada cuánto se lo piensa, cuánto pesa la que ya lleva en la mano y cuánto
// restan el estilo y el alcance.
#include <algorithm>
#include <cmath>

#include "world/combat.h"
#include "world/player_stats.h"

namespace f3 {

namespace {
constexpr uint32_t kPlayerOnly = 0x01, kNotInCombat = 0x40;  // DNAM, segundos indicadores
constexpr float kRethink = 3.0f;        // segundos entre una elección y otra
constexpr float kKeepBonus = 1.2f;      // la de la mano: que no cambie por casi nada
constexpr float kWrongStyle = 0.01f;    // la que no quiere el estilo: solo si no hay otra
constexpr float kOutOfReach = 0.1f;     // no llega, o le estallaría encima
constexpr float kGrenadeWorth = 0.1f;   // una granada vale la décima parte de lo que hace al estallar
constexpr float kBiteDist = 120, kBiteTime = 1.5f;  // a qué distancia y cada cuánto muerde la que además dispara
constexpr float kBaseCrit = 0.05f;      // probabilidad de crítico con Suerte 5
}  // namespace

bool CombatWorld::npcCanUse(const WeaponStats& w) const {
    // Las minas no las usan peleando: el juego les da valor cero
    return !(w.flags2 & (kPlayerOnly | kNotInCombat)) && !w.mine();
}

void CombatWorld::refreshArms(Combatant& a) {
    if ((a.creature && !a.wielder) || a.fixedWeapon || !actors || !query || !query->isActor(a.ref)) return;
    // Lo que lleva ahora de verdad: le han podido robar el arma, o se la ha dado un guion
    std::vector<Combatant::Arm> now;
    for (uint32_t form : actors->itemsOf(a.ref)) {
        const auto had = std::find_if(a.arms.begin(), a.arms.end(), [form](const Combatant::Arm& m) { return m.w.formId == form; });
        if (had != a.arms.end()) now.push_back(*had);
        else addArm(a, now, form);
    }
    for (Combatant::Arm& m : now) {
        m.hasAmmo = !m.w.usesAmmo() || actors->itemCount(a.ref, m.w.ammo) > 0;
        m.condition = actors->itemCondition(a.ref, m.w.formId);
    }
    a.arms = std::move(now);
}

std::shared_ptr<const CombatAnimSet> CombatWorld::animsFor(const Combatant& a, std::shared_ptr<const KfAnim> idle) {
    if (!a.creature) return anims_.humanSet(a.hasWeapon ? int(a.weapon.anim) : -1, idle, a.servoArmor);
    if (!a.wielder) return anims_.creatureSet(a.animDir, idle);
    return anims_.creatureArmed(a.animDir, idle, a.hasWeapon ? &a.weapon : nullptr, a.specialAnims);
}

bool CombatWorld::canWield(const Combatant& a, const WeaponStats& w) {
    if (!a.creature) return true;
    // Un arma que se pone en el puño, solo si es parte de su cuerpo: un perro con unos puños americanos no se los pone
    if (w.anim == kAnimHandToHand && !w.embedded()) return false;
    return !anims_.creatureArmed(a.animDir, nullptr, &w, a.specialAnims)->attacks.empty();
}

void CombatWorld::addArm(const Combatant& a, std::vector<Combatant::Arm>& to, uint32_t form) {
    Combatant::Arm m;
    const Record* r = esm_.byFormId(form);
    if (!r || r->type != fourcc("WEAP") || !readWeapon(esm_, form, m.w) || !npcCanUse(m.w) || !canWield(a, m.w)) return;
    if (ExplosionStats x; m.w.projectile.explosionId && readExplosion(esm_, m.w.projectile.explosionId, x))
        m.blastDamage = x.damage, m.blastRadius = x.radius;
    to.push_back(std::move(m));
}

float CombatWorld::armScore(const Combatant& a, const Combatant::Arm& m) const {
    const WeaponStats& w = m.w;
    if (w.thrown()) return m.blastDamage * kGrenadeWorth;
    const float skill = query && w.skill ? float(query->actorValue(a.ref, int(w.skill))) : float(a.combatSkill);
    const float wear = w.melee() ? 0.5f + 0.5f * m.condition : 0.66f + 0.34f * m.condition;
    float hit = float(w.damage) * wear * (0.5f + 0.5f * std::clamp(skill, 0.0f, 100.0f) / 100);
    hit += kBaseCrit * w.critChanceMult * float(std::max(0, w.critDamage)) + m.blastDamage;
    float each = w.shotInterval();
    if (w.usesAmmo() && w.clipSize > 0) each += w.reloadTime * float(w.ammoUse) / float(w.clipSize);
    return hit / std::max(0.05f, each);
}

uint32_t CombatWorld::bestArm(const Combatant& a, float dist) const {
    const auto gmst = [&](const char* n, double d) { return float(query ? query->gameSetting(n, d) : d); };
    const float farMult = gmst("fCombatAbsoluteMaxRangeMult", 4), heldMult = gmst("fCombatCurrentWeaponAbsoluteMaxRangeMult", 1.25);
    float best = 0;
    uint32_t pick = 0;  // a puñetazos solo si no le queda ninguna que sirva
    for (const Combatant::Arm& m : a.arms) {
        if (!m.hasAmmo) continue;
        const bool held = a.hasWeapon && a.weapon.formId == m.w.formId;
        float s = armScore(a, m);
        if (m.w.thrown() && dist >= 0 && dist < m.blastRadius) continue;  // antes a puñetazos
        if ((a.weaponRule == 1 && !m.w.melee()) || (a.weaponRule == 2 && m.w.melee())) s *= kWrongStyle;
        if (dist >= 0 && !m.w.melee()) {
            const float reach = m.w.maxRange * a.rangeMult * farMult * (held ? heldMult : 1.0f);
            if ((reach > 0 && dist > reach) || dist < m.blastRadius) s *= kOutOfReach;
        }
        if (held) s *= kKeepBonus;
        if (s > best) best = s, pick = m.w.formId;
    }
    // Las que tienen el arma en el cuerpo también muerden o golpean: de cerca, si hace más daño (el centauro, la hormiga de fuego)
    if (pick && a.creature && a.anims && dist >= 0 && dist < a.radius + kBiteDist && !a.immobile &&
        std::all_of(a.arms.begin(), a.arms.end(), [](const Combatant::Arm& m) { return m.w.embedded(); }) &&
        a.bites && float(a.unarmedDamage) / kBiteTime > best)
        return 0;
    return pick;
}

void CombatWorld::wield(Combatant& a, uint32_t form) {
    if (form == (a.hasWeapon ? a.weapon.formId : 0)) return;
    // Lo que quedaba en el cargador de la otra
    for (Combatant::Arm& m : a.arms)
        if (a.hasWeapon && m.w.formId == a.weapon.formId) m.rounds = a.rounds;
    const std::string before = a.hasWeapon ? a.weapon.edid : "puños";
    int rounds = -1;
    if (!form) {
        a.hasWeapon = false;
        a.weapon = {};
    } else {
        for (const Combatant::Arm& m : a.arms)
            if (m.w.formId == form) a.weapon = m.w, a.hasWeapon = true, rounds = m.rounds;
        wantWeaponFx(a.weapon);
    }
    const ActorRig* rig = rigOf(a);
    a.anims = animsFor(a, rig ? rig->anim : nullptr);
    if (rig) setupHolster(a, *rig);
    if (rounds >= 0) a.rounds = rounds;
    if (spendsAmmo(a) && a.weapon.usesAmmo()) a.rounds = std::min(a.rounds, actors->itemCount(a.ref, a.weapon.ammo));
    a.burst = 0;
    // Que lo sepa el inventario: es la que se le ve y la que consultan los guiones
    if (form && actors && query && query->isActor(a.ref)) actors->equipItem(a.ref, form, false, true);
    say("  " + a.edid + " cambia de arma: " + before + " -> " + (a.hasWeapon ? a.weapon.edid : "puños"));
}

bool CombatWorld::chooseArm(Combatant& a, float dist, float dt) {
    if ((a.creature && !a.wielder) || a.fixedWeapon) return false;
    if (!a.swapping) {
        a.armTime -= dt;
        // En mitad de un disparo, un golpe o una recarga, no
        if (a.armTime > 0 || a.state == Combatant::kMelee || a.state == Combatant::kBlock || a.state == Combatant::kFlee) return false;
        if ((a.anim.clip == kClipAttack || a.anim.clip == kClipReload || a.anim.clip == kClipEquip) && !a.anim.finished()) return false;
        a.armTime = kRethink;
        refreshArms(a);
        a.nextArm = bestArm(a, dist);
        if (a.nextArm == (a.hasWeapon ? a.weapon.formId : 0)) return false;
        a.swapping = true;
    }
    // Guarda la que tiene, y con la otra ya la sacará drawWeapon
    if (holsterWeapon(a)) return true;
    a.swapping = false;
    wield(a, a.nextArm);
    return false;
}

}  // namespace f3
