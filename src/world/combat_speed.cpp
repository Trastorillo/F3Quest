// A qué velocidad corren los personajes en combate (CombatWorld::runSpeed).
//   - Personas: la misma cuenta que el jugador (PlayerMoveSettings::walkSpeed), también con lo que frena el peso de lo
//     que llevan puesto y del arma.
//   - Criaturas: lo que avanza su propia animación de correr, por SpeedMult.
#include <algorithm>

#include "world/combat.h"
#include "world/player_move.h"
#include "world/player_stats.h"

namespace f3 {

float CombatWorld::runSpeed(const Combatant& a) const {
    // Nadando, lo mismo que pierde el jugador (swimMove)
    const float wet = a.swimming ? 0.75f : 1.0f;
    PlayerMoveSettings g;
    if (query) g.read([this](const std::string& n, double d) { return query->gameSetting(n, d); });
    const bool real = query && query->isActor(a.ref);
    int legs = int(a.crippled(kPartLeftLeg)) + int(a.crippled(kPartRightLeg));
    if (real && query->actorValue(a.ref, av::IgnoreCrippledLimbs) > 0) legs = 0;
    float mult = a.speedMult;
    // SpeedMult de los guiones y los efectos (100 si nadie lo toca; el de la ficha ya está en speedMult)
    if (real) mult *= std::clamp(float(query->actorValue(a.ref, av::SpeedMult)) / 100, 0.0f, 5.0f);
    if (a.creature) {
        const float own = a.anims ? std::max(a.anims->runSpeed, a.anims->walkSpeed) : 0;
        return (own > 10 ? own : 240.0f) * mult * (legs == 0 ? 1.0f : legs == 1 ? g.oneLeg : g.twoLegs) * a.scale * wet;
    }
    // Cuentan todas las armas iguales que lleve, como en Inventory::equippedWeight
    const int copies = a.hasWeapon && !a.weapon.thrown() && actors ? std::max(1, actors->itemCount(a.ref, a.weapon.formId)) : 1;
    const MoveLoad load{a.armorWeight + (a.hasWeapon ? a.weapon.weight * float(copies) : 0), a.weaponOut};
    return g.runSpeed(mult * 100, legs, load, 0) * a.scale * wet;
}

}  // namespace f3
