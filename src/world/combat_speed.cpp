// A qué velocidad corren los personajes en combate (CombatWorld::runSpeed).
//   - Personas: la misma cuenta que el jugador (player_move.h: fMoveBaseSpeed, SpeedMult, piernas tullidas y
//     fMoveRunMult), menos lo que frena el peso de lo que llevan puesto y del arma. Con el arma guardada frena menos y
//     se va algo más deprisa.
//   - Criaturas: lo que avanza su propia animación de correr, por SpeedMult.
#include <algorithm>

#include "world/combat.h"
#include "world/player_move.h"
#include "world/player_stats.h"

namespace f3 {

namespace {
// Estos GMST no vienen en Fallout3.esm: son los valores que el programa trae de serie (documentación del GECK)
constexpr float kWeightRange = 150;   // fMoveWeightMax - fMoveWeightMin
constexpr float kEncumDrawn = 0.4f;   // fMoveEncumEffect
constexpr float kEncumStowed = 0.3f;  // fMoveEncumEffectNoWea
constexpr float kStowedMult = 1.1f;   // fMoveNoWeaponMult
}  // namespace

float CombatWorld::runSpeed(const Combatant& a) const {
    PlayerMoveSettings g;
    if (query) g.read([this](const std::string& n, double d) { return query->gameSetting(n, d); });
    const int legs = int(a.crippled(kPartLeftLeg)) + int(a.crippled(kPartRightLeg));
    float mult = a.speedMult * (legs == 0 ? 1.0f : legs == 1 ? g.oneLeg : g.twoLegs);
    // SpeedMult de los guiones y los efectos (100 si nadie lo toca; el de la ficha ya está en speedMult)
    if (query && query->isActor(a.ref)) mult *= std::clamp(float(query->actorValue(a.ref, av::SpeedMult)) / 100, 0.0f, 5.0f);
    if (a.creature) {
        const float own = a.anims ? std::max(a.anims->runSpeed, a.anims->walkSpeed) : 0;
        return (own > 10 ? own : 240.0f) * mult * a.scale;
    }
    const float weight = a.armorWeight + (a.hasWeapon ? a.weapon.weight : 0);
    const float drag = 1 - std::min(weight / kWeightRange, 1.0f) * (a.weaponOut ? kEncumDrawn : kEncumStowed);
    return g.base * g.runMult * mult * drag * (a.weaponOut ? 1.0f : kStowedMult) * a.scale;
}

}  // namespace f3
