#include "world/ammo_label.h"

#include <algorithm>
#include <cmath>

#include "world/combat.h"
#include "world/player_body.h"

namespace f3 {
namespace {
constexpr float kReach = 8;       // del arma cuenta lo que hay así de cerca de la mano: con un fusil no se va a la punta
constexpr float kBase = 60;       // renglón de esa letra en el lienzo: sus cifras suben 46 y, con el brillo, bajan 12
constexpr float kGap = 1.2f;      // aire entre el arma y el número (unidades: unos 2 cm)
constexpr float kFar[2] = {12, 10};  // y de la mano no se aleja más: la minigun abulta tanto que lo sacaría de la vista
constexpr float kTall = 0.075f;   // alto del lienzo entre su distancia al ojo: se lee igual con el brazo estirado
}  // namespace

std::string ammoText(const CombatWorld& w) {
    const WeaponStats* s = w.playerWeapon();
    if (!s) return {};
    if (s->thrown() || s->mine()) return std::to_string(std::max(0, w.thrownLeft()));
    if (!s->usesAmmo()) return {};
    return std::to_string(w.clip()) + "/" + std::to_string(w.reserve());
}

AmmoLabel::AmmoLabel(const GameData& data) : doc_(data, kW, kH, GameOptions::color(0), false) { doc_.setTransparent(true); }

void AmmoLabel::render(const std::string& text, const float rgb[3], std::vector<uint8_t>& out) {
    out.assign(size_t(kW) * size_t(kH) * 4, 0);
    // Transparente, pero ya del color del texto: al suavizar la textura no salen bordes negros
    for (size_t i = 0; i < out.size(); i += 4)
        for (size_t k = 0; k < 3; ++k) out[i + k] = uint8_t(std::clamp(rgb[k], 0.0f, 255.0f));
    doc_.setColor(rgb);
    doc_.drawText(out, kFont, 0, kBase, text);
}

void AmmoLabel::place(const PlayerBody& b, const NifXform& weapon, const float head[3], float yaw, float out[16]) {
    if (measured_ != b.weaponName) {
        measured_ = b.weaponName;
        bool any = false;
        for (const NifShape& s : b.weapon.shapes)
            for (size_t i = 0; i + 2 < s.positions.size(); i += 3) {
                const float* p = &s.positions[i];
                const float along = (p[0] - b.weaponGrip[0]) * b.barrel[0] + (p[1] - b.weaponGrip[1]) * b.barrel[1] + (p[2] - b.weaponGrip[2]) * b.barrel[2];
                if (std::fabs(along) > kReach) continue;
                for (int k = 0; k < 3; ++k) lo_[k] = any ? std::min(lo_[k], p[k]) : p[k], hi_[k] = any ? std::max(hi_[k], p[k]) : p[k];
                any = true;
            }
        if (!any)
            for (int k = 0; k < 3; ++k) lo_[k] = hi_[k] = 0;
    }
    const float mid[3] = {(lo_[0] + hi_[0]) / 2, (lo_[1] + hi_[1]) / 2, (lo_[2] + hi_[2]) / 2};
    float c[3];
    weapon.apply(mid, c);
    // De cara a los ojos. La derecha sale de hacia dónde se mira: mirando el arma desde arriba no da vueltas
    float to[3] = {head[0] - c[0], head[1] - c[1], head[2] - c[2]};
    const float dist = std::max(1.0f, std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]));
    for (float& v : to) v /= dist;
    float right[3] = {std::cos(yaw), std::sin(yaw), 0};
    const float over = right[0] * to[0] + right[1] * to[1];
    for (int k = 0; k < 3; ++k) right[k] -= over * to[k];
    const float l = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (l > 0.05f) {
        for (float& v : right) v /= l;
    } else {  // el arma justo a un lado de la cabeza: no se está viendo
        right[0] = -to[1], right[1] = to[0], right[2] = 0;
    }
    const float up[3] = {to[1] * right[2] - to[2] * right[1], to[2] * right[0] - to[0] * right[2], to[0] * right[1] - to[1] * right[0]};
    // Lo que ocupa el arma vista desde los ojos
    float r = 0, u = 0;
    for (int i = 0; i < 8; ++i) {
        const float p[3] = {i & 1 ? hi_[0] : lo_[0], i & 2 ? hi_[1] : lo_[1], i & 4 ? hi_[2] : lo_[2]};
        float w[3];
        weapon.apply(p, w);
        float x = 0, y = 0;
        for (int k = 0; k < 3; ++k) x += (w[k] - c[k]) * right[k], y += (w[k] - c[k]) * up[k];
        r = std::max(r, x), u = std::max(u, y);
    }
    float hand[3], hx = 0, hy = 0;
    weapon.apply(b.weaponGrip, hand);
    for (int k = 0; k < 3; ++k) hx += (hand[k] - c[k]) * right[k], hy += (hand[k] - c[k]) * up[k];
    r = std::min(r, hx + kFar[0]), u = std::min(u, hy + kFar[1]);
    const float h = std::clamp(dist, 18.0f, 70.0f) * kTall, w = h * float(kW) / float(kH);
    for (int k = 0; k < 3; ++k) {
        out[k] = right[k] * w, out[4 + k] = up[k] * h, out[8 + k] = to[k];
        out[12 + k] = c[k] + right[k] * (r + kGap + w / 2) + up[k] * (u + kGap);
    }
    out[3] = out[7] = out[11] = 0, out[15] = 1;
}

}  // namespace f3
