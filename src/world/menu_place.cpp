#include "world/menu_place.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {

float MenuLook::sizeFor(float halfTangent) const {
    return halfTangent > 0 ? std::min(size, std::max(kWidest, halfTangent) * distance / halfTangent) : size;
}

TextPanel MenuLook::fit(TextPanel p) const {
    const float k = sizeFor(std::max(p.halfW, p.halfH)) / distance;
    p.halfW *= k, p.halfH *= k;
    p.dist *= distance;
    return p;
}

void MenuAnchor::place(float yaw, const float head[3]) {
    yaw_ = yaw;
    std::memcpy(pos_, head, sizeof pos_);
    set_ = placed_ = true;
    turning_ = coming_ = false;
    lost_ = 0;
}

void MenuAnchor::update(float dt, float headYaw, const float head[3], bool menu, const MenuLook& look) {
    const auto wrap = [](float a) { return std::remainder(a, 6.28318531f); };
    const float d[3] = {head[0] - pos_[0], head[1] - pos_[1], head[2] - pos_[2]};
    const float away = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    // Quietos, en una conversación cada menú sale donde estaba el anterior, si sigue más o menos delante
    const bool same = look.fixed && fixed_ && std::fabs(wrap(headYaw - yaw_)) < 0.45f && away < 0.3f;
    const bool again = !placed_ || (look.fixed && !fixed_) || (!set_ && !same);
    set_ = true, fixed_ = look.fixed;
    if (again) return place(headYaw, head);
    if (look.fixed && menu) {
        turning_ = coming_ = false;
        // Quieto. Solo si se le da la espalda o se va uno lejos vuelve a ponerse delante: si no, no habría cómo contestar
        lost_ = std::fabs(wrap(headYaw - yaw_)) > kLost || away > kFar ? lost_ + dt : 0;
        if (lost_ > kLostSeconds) place(headYaw, head);
        return;
    }
    lost_ = 0;
    // Siguen a la cabeza con calma: solo giran si se mira a más de 35° de ellos
    const float diff = wrap(headYaw - yaw_);
    if (std::fabs(diff) > 0.6f) turning_ = true;
    if (turning_) {
        yaw_ = wrap(yaw_ + diff * std::min(1.0f, dt * 4.0f));
        if (std::fabs(diff) < 0.05f) turning_ = false;
    }
    // Y con los menús quietos, los subtítulos y avisos tampoco van pegados: solo se mueven si la cabeza se aparta un palmo
    if (away > 0.25f) coming_ = true;
    if (coming_) {
        for (int k = 0; k < 3; ++k) pos_[k] += d[k] * std::min(1.0f, dt * 4.0f);
        if (away < 0.03f) coming_ = false;
    }
}

void MenuAnchor::pin(TextPanel& p, bool menu) const {
    if (!fixed_) return;
    p.own = true, p.still = menu;
    std::memcpy(p.from, pos_, sizeof p.from);
}

void clearOfMenu(const TextPanel& menu, TextPanel& p) {
    constexpr float kGap = 0.015f;
    if (p.y > menu.y) p.y = std::max(p.y, menu.y + menu.halfH + p.halfH + kGap);
    else p.y = std::min(p.y, menu.y - menu.halfH - p.halfH - kGap);
}

}  // namespace f3
