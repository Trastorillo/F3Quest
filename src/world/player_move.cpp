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
    float speed = settings.base * std::max(0.0f, in.speedMult) / 100.0f;
    if (in.crippledLegs == 1) speed *= settings.oneLeg;
    else if (in.crippledLegs >= 2) speed *= settings.twoLegs;
    speed *= 1 + (settings.sneakMult - 1) * sneak_;
    return speed * pace;
}

}  // namespace f3
