#include "world/player_move.h"

#include <algorithm>

namespace f3 {

void PlayerMoveSettings::read(const std::function<double(const std::string&, double)>& gmst) {
    const PlayerMoveSettings d;
    base = float(gmst("fMoveBaseSpeed", d.base));
    runMult = float(gmst("fMoveRunMult", d.runMult));
    sneakMult = float(gmst("fMoveSneakMult", d.sneakMult));
    oneLeg = float(gmst("fMoveOneCrippledLegSpeedMult", d.oneLeg));
    twoLegs = float(gmst("fMoveTwoCrippledLegsSpeedMult", d.twoLegs));
    weightMin = float(gmst("fMoveWeightMin", d.weightMin));
    weightMax = float(gmst("fMoveWeightMax", d.weightMax));
    drawnDrag = float(gmst("fMoveEncumEffect", d.drawnDrag));
    stowedDrag = float(gmst("fMoveEncumEffectNoWea", d.stowedDrag));
    stowedMult = float(gmst("fMoveNoWeaponMult", d.stowedMult));
}

float PlayerMoveSettings::walkSpeed(float speedMult, int crippledLegs, const MoveLoad& load, float sneak) const {
    float v = base * speedMult / 100;
    if (crippledLegs == 1) v *= oneLeg;
    else if (crippledLegs >= 2) v *= twoLegs;
    // Así lo hace el juego: el mínimo se suma al peso en vez de restarse (de serie es 0 y da igual)
    const float range = weightMax - weightMin;
    const float laden = range > 0 ? (weightMin + std::min(load.weight, weightMax)) / range : 0.0f;
    v *= 1 - laden * (load.weaponOut ? drawnDrag : stowedDrag);
    if (!load.weaponOut) v *= stowedMult;
    v *= 1 + (sneakMult - 1) * sneak;
    return std::max(v, 0.0f);
}

void PlayerMove::stop() {
    running_ = blocked_ = false;
    run_ = legs_ = 0;
}

float PlayerMove::update(const PlayerMoveInput& in) {
    const float stick = std::min(in.stick, 1.0f);
    const float step = in.dt / kBlendSeconds;
    const auto approach = [step](float& v, float to) { v += std::clamp(to - v, -step, step); };
    if (stick <= kDeadZone) {
        // Soltar el stick para en seco (en VR, seguir resbalando marea)
        stop();
        sneak_ = in.sneaking ? 1.0f : 0.0f;
        return 0;
    }
    const bool can = in.run && !in.toddler && !in.swimming;
    blocked_ = can && in.overEncumbered;
    approach(run_, can && !in.overEncumbered ? 1.0f : 0.0f);
    approach(sneak_, in.sneaking ? 1.0f : 0.0f);
    // Veces el paso de andar: andando, hasta 1; corriendo, en proporción al stick y nunca menos que andando
    const float walk = std::min(1.0f, stick / kFullWalk);
    const float pace = walk + (std::max(walk, settings.runMult * stick) - walk) * run_;
    running_ = !in.toddler && !in.swimming && pace >= (running_ ? kRunOff : kRunOn);
    legs_ = in.toddler || in.swimming || settings.runMult <= 1 ? 0.0f
                                                               : std::clamp((pace - 1) / (settings.runMult - 1), 0.0f, 1.0f);
    if (in.toddler) return kToddlerSpeed * stick;
    if (in.swimming) return kSwimSpeed * stick;
    return settings.walkSpeed(in.speedMult, in.crippledLegs, in.load, sneak_) * pace;
}

}  // namespace f3
