#include "world/head_look.h"

#include <algorithm>
#include <cmath>

namespace f3 {
namespace {
constexpr float kPi = 3.14159265f, kDeg = kPi / 180;
// Los topes del juego van en su código, no en los datos: estos son los de un cuello de verdad
constexpr float kMaxYaw = 75 * kDeg, kMaxUp = 40 * kDeg, kMaxDown = 45 * kDeg;
constexpr float kGiveUp = 130 * kDeg;  // detrás de él: deja de mirar en vez de quedarse con el cuello torcido
constexpr float kFade = 0.4f;          // segundos en empezar o dejar de mirar
constexpr float kFollow = 8.0f;        // con qué rapidez sigue a quien se mueve (por segundo)
constexpr float kNeckShare = 0.4f;     // parte del giro que hace el cuello

float wrap(float a) { return std::remainder(a, 2 * kPi); }

// Gira un hueso y todo lo que cuelga de él alrededor de su propio origen
void turn(const NifModel& skel, int bone, float fromYaw, float yaw, float pitch, std::vector<NifXform>& world) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    NifXform rz, rp;
    rz.r[0] = c, rz.r[1] = s, rz.r[3] = -s, rz.r[4] = c;
    // Inclinar: alrededor del eje que queda a su derecha una vez girado
    const float a[3] = {std::cos(fromYaw + yaw), -std::sin(fromYaw + yaw), 0};
    const float cp = std::cos(pitch), sp = std::sin(pitch), k = 1 - cp;
    const float r[9] = {cp + a[0] * a[0] * k, a[0] * a[1] * k,      a[1] * sp,
                        a[0] * a[1] * k,      cp + a[1] * a[1] * k, -a[0] * sp,
                        -a[1] * sp,           a[0] * sp,            cp};
    std::copy(r, r + 9, rp.r);
    NifXform t = rp * rz;
    const float* o = world[size_t(bone)].t;
    float moved[3];
    t.applyDir(o, moved);
    for (int i = 0; i < 3; ++i) t.t[i] = o[i] - moved[i];
    std::vector<char> under(world.size(), 0);
    under[size_t(bone)] = 1;
    for (size_t i = size_t(bone); i < world.size(); ++i) {  // los padres van antes que los hijos
        const int p = skel.nodes[i].parent;
        if (p >= 0 && under[size_t(p)]) under[i] = 1;
        if (under[i]) world[i] = t * world[i];
    }
}
}  // namespace

void boneHeading(const NifXform& bone, float& yaw, float& pitch) {
    const float y[3] = {0, 1, 0};
    float f[3];
    bone.applyDir(y, f);
    yaw = std::atan2(f[0], f[1]);
    pitch = std::atan2(f[2], std::hypot(f[0], f[1]));
}

void HeadLook::apply(uint32_t ref, const float m[16], const NifModel& skel, const float* target, double now,
                     std::vector<NifXform>& world) {
    auto it = looks_.find(ref);
    if (!target && it == looks_.end()) return;
    const int head = skel.findNode("Bip01 Head"), chest = skel.findNode("Bip01 Spine2");
    int neck = skel.findNode("Bip01 Neck");
    if (head < 0 || chest < 0 || world.size() != skel.nodes.size()) return;
    float chestYaw, chestPitch, yaw, pitch;
    boneHeading(world[size_t(chest)], chestYaw, chestPitch);
    boneHeading(world[size_t(head)], yaw, pitch);

    // Dónde queda, visto desde su cabeza
    float wantYaw = 0, wantPitch = 0;
    if (target) {
        const float* h = world[size_t(head)].t;
        const float s2 = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
        float d[3], v[3] = {target[0] - m[12], target[1] - m[13], target[2] - m[14]};
        for (int i = 0; i < 3; ++i)
            d[i] = (s2 > 0 ? (m[i * 4] * v[0] + m[i * 4 + 1] * v[1] + m[i * 4 + 2] * v[2]) / s2 : 0) - h[i];
        wantYaw = wrap(std::atan2(d[0], d[1]) - chestYaw);
        wantPitch = std::clamp(std::atan2(d[2], std::hypot(d[0], d[1])), -kMaxDown, kMaxUp);
        if (std::fabs(wantYaw) > kGiveUp) target = nullptr;
        wantYaw = std::clamp(wantYaw, -kMaxYaw, kMaxYaw);
    }
    if (it == looks_.end()) {
        if (!target) return;
        it = looks_.emplace(ref, Look{0, wantYaw, wantPitch, now}).first;
    }
    Look& l = it->second;
    const float dt = std::clamp(float(now - l.last), 0.0f, 0.1f);
    l.last = now;
    l.weight = std::clamp(l.weight + (target ? dt : -dt) / kFade, 0.0f, 1.0f);
    if (target) {
        const float k = 1 - std::exp(-kFollow * dt);
        l.yaw += (wantYaw - l.yaw) * k;
        l.pitch += (wantPitch - l.pitch) * k;
    } else if (l.weight <= 0) {
        looks_.erase(it);
        return;
    }
    const float w = l.weight * l.weight * (3 - 2 * l.weight);
    // Por delante del pecho, nunca dando la vuelta por la espalda
    const float headRel = wrap(yaw - chestYaw), goalYaw = chestYaw + headRel + (l.yaw - headRel) * w;
    const float goalPitch = pitch + (l.pitch - pitch) * w;
    if (neck >= 0 && neck < head) {
        turn(skel, neck, yaw, wrap(goalYaw - yaw) * kNeckShare, (goalPitch - pitch) * kNeckShare, world);
        boneHeading(world[size_t(head)], yaw, pitch);
    }
    turn(skel, head, yaw, wrap(goalYaw - yaw), goalPitch - pitch, world);
}

}  // namespace f3
