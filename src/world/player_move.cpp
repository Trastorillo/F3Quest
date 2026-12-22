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
    wants_ = running_ = blocked_ = false;
    run_ = 0;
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
    // Con histéresis: el dedo temblando cerca del umbral no cambia de paso a cada fotograma
    if (stick >= kRunOn) wants_ = true;
    else if (stick < kRunOff) wants_ = false;
    blocked_ = wants_ && in.overEncumbered && !in.toddler && !in.swimming;
    running_ = wants_ && !in.overEncumbered && !in.toddler && !in.swimming;
    approach(run_, running_ ? 1.0f : 0.0f);
    approach(sneak_, in.sneaking ? 1.0f : 0.0f);
    if (in.toddler) return kToddlerSpeed * stick;
    if (in.swimming) return kSwimSpeed * stick;
    float speed = settings.base * std::max(0.0f, in.speedMult) / 100.0f;
    if (in.crippledLegs == 1) speed *= settings.oneLeg;
    else if (in.crippledLegs >= 2) speed *= settings.twoLegs;
    speed *= 1 + (settings.sneakMult - 1) * sneak_;
    speed *= 1 + (settings.runMult - 1) * run_;
    return speed * std::min(1.0f, stick / kFullWalk);
}

}  // namespace f3
