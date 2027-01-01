#include "world/vr_hands.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/weapon.h"

namespace f3 {
namespace {

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void sub(const float a[3], const float b[3], float o[3]) { for (int k = 0; k < 3; ++k) o[k] = a[k] - b[k]; }
float dist(const float a[3], const float b[3]) {
    float d[3];
    sub(a, b, d);
    return std::sqrt(dot(d, d));
}
bool unit(float v[3]) {
    const float l = std::sqrt(dot(v, v));
    if (!(l > 1e-5f)) return false;
    for (int k = 0; k < 3; ++k) v[k] /= l;
    return true;
}
void cross(const float a[3], const float b[3], float o[3]) {
    const float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::memcpy(o, r, sizeof(r));
}
// Matrices en filas: R(i, j) = r[i*3+j]
void apply(const float r[9], const float v[3], float o[3]) {
    const float t[3] = {dot(r, v), dot(r + 3, v), dot(r + 6, v)};
    std::memcpy(o, t, sizeof(t));
}
void applyT(const float r[9], const float v[3], float o[3]) {
    float t[3];
    for (int k = 0; k < 3; ++k) t[k] = r[k] * v[0] + r[3 + k] * v[1] + r[6 + k] * v[2];
    std::memcpy(o, t, sizeof(t));
}
void mul(const float a[9], const float b[9], float o[9]) {
    float t[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) t[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    std::memcpy(o, t, sizeof(t));
}
// El giro más corto que lleva a a b (unitarios)
void shortest(const float a[3], const float b[3], float o[9]) {
    float k[3];
    cross(a, b, k);
    const float c = dot(a, b), f = 1 / std::max(1 + c, 1e-3f);
    const float r[9] = {k[0] * k[0] * f + c,    k[0] * k[1] * f - k[2], k[0] * k[2] * f + k[1],
                        k[1] * k[0] * f + k[2], k[1] * k[1] * f + c,    k[1] * k[2] * f - k[0],
                        k[2] * k[0] * f - k[1], k[2] * k[1] * f + k[0], k[2] * k[2] * f + c};
    std::memcpy(o, r, sizeof(r));
}
// De un punto a un tramo; at: a qué altura del tramo (0 a 1)
float toSegment(const float p[3], const float a[3], const float b[3], float& at) {
    float d[3], v[3], q[3];
    sub(b, a, d), sub(p, a, v);
    const float l = dot(d, d);
    at = l > 1e-6f ? std::clamp(dot(v, d) / l, 0.0f, 1.0f) : 0;
    for (int k = 0; k < 3; ++k) q[k] = a[k] + d[k] * at;
    return dist(p, q);
}
// Punto a un lado, delante y arriba de la cabeza, según mire el cuerpo
void around(const float head[3], float yaw, float scale, float right, float ahead, float up, float out[3]) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    out[0] = head[0] + (c * right - s * ahead) * scale;
    out[1] = head[1] + (s * right + c * ahead) * scale;
    out[2] = head[2] + up * scale;
}

constexpr float kStimReach = 7;      // a esto del antebrazo o del pecho, se clava
constexpr float kStimAway = 9;       // lo que hay que separarlo antes de que el pecho cuente
constexpr float kBarrelReach = 10;   // a esto del arma larga, la izquierda la agarra
constexpr float kSkinReach = 5;      // o a esto de su modelo, que en las pesadas es mucho más ancho que el cañón
constexpr float kBuzzEvery = 1.5f;   // s, para que no vibre a cada braceo al andar

}  // namespace

bool weaponIsLong(uint32_t anim) { return anim == kAnimMelee2H || (anim >= kAnimRifleBallistic && anim <= kAnimLauncher); }

void VrHands::levelHead(const float eye[3], const float rot[9], float yaw, float scale, float out[3]) {
    // Del ojo al cuello con el giro de la cabeza, y de vuelta con ella derecha
    constexpr float kDown = 7, kBack = 6;
    const float ahead[3] = {-std::sin(yaw), std::cos(yaw), 0};
    for (int k = 0; k < 3; ++k)
        out[k] = eye[k] + scale * (-rot[k * 3 + 1] * kDown + rot[k * 3 + 2] * kBack + ahead[k] * kBack + (k == 2 ? kDown : 0.0f));
}

void VrHands::place(int slot, const float head[3], float yaw, float scale, float out[3]) {
    const float side = slot == kRightHip || slot == kRightShoulder ? 1.0f : -1.0f;
    if (shoulder(slot)) around(head, yaw, scale, side * 13, -9, -7, out);  // por encima del hombro, a la altura de la nuca
    else around(head, yaw, scale, side * 14, 0, -46, out);                 // la cadera, unos 65 cm por debajo de los ojos
}

void VrHands::chest(const float head[3], float yaw, float scale, float out[3]) { around(head, yaw, scale, 0, 8, -24, out); }

void VrHands::reset() {
    const auto keep = std::move(log);
    *this = VrHands();
    log = keep;
}

// Guarda un arma en el primer sitio libre de los suyos; sin sitio, se queda en el inventario y no quita ninguna de las que lleva
void VrHands::stow(uint32_t weapon, const VrHandsInput& in) {
    if (!weapon || !in.has || !in.has(weapon)) return;
    for (uint32_t s : slots_)
        if (s == weapon) return;
    const int first = in.isLong && in.isLong(weapon) ? kRightShoulder : kRightHip;
    for (int s : {first, first + 1})
        if (!slots_[s]) {
            slots_[s] = weapon;
            return;
        }
}

// Lo que ha cambiado por su cuenta: el Pip-Boy, un guion, algo vendido o soltado
void VrHands::sync(const VrHandsInput& in) {
    if (in.has)
        for (uint32_t& s : slots_)
            if (s && !in.has(s)) s = 0;
    if (synced_ && in.weapon != seen_) stow(seen_, in);
    if (in.weapon)
        for (uint32_t& s : slots_)
            if (s == in.weapon) s = 0;
    seen_ = in.weapon, synced_ = true;
    if (in.weapon) last_ = in.weapon;
}

// Sacar la última que tuvo en la mano (o la primera que lleve en el cuerpo), o guardar la que tiene
bool VrHands::quick(const VrHandsInput& in, VrHandsOutput& out) {
    uint32_t next = 0;
    if ((in.draw || in.toggle) && !in.weapon && !in.hand[1].busy) {
        if (last_ && in.has && in.has(last_)) next = last_;
        for (int s = 0; s < kSlots && !next; ++s) next = slots_[s];
        if (!next) say("manos: gesto de sacar el arma, y no lleva ninguna");
        if (!next) return false;
        for (uint32_t& s : slots_)
            if (s == next) s = 0;
    } else if ((in.stow || in.toggle) && in.weapon && !in.locked) {
        if (in.stow) stow(in.weapon, in);
    } else {
        return false;
    }
    out.change = true, out.equip = next, out.buzz[1] = 0.5f;
    seen_ = next, swapAt_ = -1, taken_[1] = gripWas_[1];
    say(next ? "manos: saca el arma sin ir a la funda" : "manos: guarda el arma sin ir a la funda");
    return true;
}

VrHandsOutput VrHands::update(const VrHandsInput& in) {
    VrHandsOutput out;
    sync(in);
    bool press[2];
    for (int h = 0; h < 2; ++h) {
        const bool grip = in.hand[h].valid && in.hand[h].grip;
        press[h] = grip && !gripWas_[h] && in.enabled;
        if (!grip) taken_[h] = false;
        gripWas_[h] = grip;  // también con un menú delante: lo que se apretó allí no cuenta aquí
        buzzWait_[h] = std::max(0.0f, buzzWait_[h] - in.dt);
    }
    // Las dos manos en el arma
    if (two_ && (!in.enabled || !in.twoHands || !in.weapon || !in.weaponLong || !gripWas_[0] || !in.hand[1].valid)) two_ = false;
    if (two_ && std::fabs(dist(in.hand[0].pos, in.hand[1].pos) - std::sqrt(dot(twoAt_, twoAt_))) > 22 * in.scale) two_ = false;  // se ha ido
    if (!in.enabled) {
        stimHand_ = swapAt_ = -1;
        zoneWas_[0] = zoneWas_[1] = -1;
        out.taken[0] = taken_[0], out.taken[1] = taken_[1];
        return out;
    }
    if (quick(in, out)) {
        out.taken[0] = taken_[0], out.taken[1] = taken_[1];
        return out;
    }
    if (press[0] && in.twoHands && in.weapon && in.weaponLong && in.hand[1].valid && !in.hand[0].busy && stimHand_ != 0) {
        float at;
        const float reach = in.closer * in.scale;
        const bool near = toSegment(in.hand[0].pos, in.grip, in.tip, at) < kBarrelReach * reach || in.gap < kSkinReach * reach ||
                          (in.hasFore && dist(in.hand[0].pos, in.fore) < kBarrelReach * reach);
        if (near && dist(in.hand[0].pos, in.hand[1].pos) > 9 * in.scale) {
            two_ = twoFresh_ = true;
            press[0] = false, taken_[0] = true, out.buzz[0] = 0.3f;
        }
    }
    // El estimulante
    float at[3];
    chest(in.head, in.bodyYaw, in.scale, at);
    if (stimHand_ >= 0 && !in.chest) stimHand_ = -1;
    if (stimHand_ >= 0) {
        const auto& me = in.hand[stimHand_];
        const auto& other = in.hand[1 - stimHand_];
        stimTime_ += in.dt;
        float t;
        const float toChest = dist(me.pos, at);
        if (toChest > (kChestReach + kStimAway) * in.scale) stimAway_ = true;
        const bool arm = other.valid && stimTime_ > 0.25f && toSegment(me.pos, other.elbow, other.wrist, t) < kStimReach * in.scale;
        if (!gripWas_[stimHand_] || !me.valid) {
            stimHand_ = -1;  // la suelta sin clavarla: no se gasta
        } else if (arm || (stimAway_ && toChest < kStimReach * 1.3f * in.scale)) {
            out.inject = stim_;
            out.buzz[stimHand_] = 0.8f;
            if (arm) out.buzz[1 - stimHand_] = 0.5f;
            say(std::string("manos: estimulante en ") + (arm ? "el brazo" : "el pecho"));
            stimHand_ = -1;
        } else if (stimAway_ && stimTime_ > 0.25f && in.helpCompanion && in.helpCompanion(stim_, me.pos)) {
            out.buzz[stimHand_] = 0.8f;
            say("manos: estimulante a un compañero");
            stimHand_ = -1;
        }
    }
    for (int h = 0; h < 2; ++h) {
        const auto& me = in.hand[h];
        if (!me.valid || me.busy || (h == 0 && two_) || stimHand_ == h) {
            zoneWas_[h] = -1;
            if (h == 1) swapAt_ = -1;
            continue;
        }
        // Dónde está: el sitio más cercano de los que ahora sirven para algo. Al salir, un poco más de margen
        int zone = -1;
        float best = 1;
        const auto near = [&](int z, const float c[3], float reach) {
            const float d = dist(me.pos, c) / (reach * in.scale * (zoneWas_[h] == z ? 1.2f : 1.0f));
            if (d < best) best = d, zone = z;
        };
        if (h == 1 && in.holsters && !in.locked)
            for (int s = 0; s < kSlots; ++s) {
                if (!in.weapon && !slots_[s]) continue;
                float c[3];
                place(s, in.head, in.bodyYaw, in.scale, c);
                near(s, c, shoulder(s) ? kShoulderReach : kHipReach);
            }
        if (in.chest && !(h == 1 && in.weapon)) near(kSlots, at, kChestReach);
        if (zone >= 0 && zone != zoneWas_[h] && buzzWait_[h] <= 0) out.buzz[h] = std::max(out.buzz[h], 0.2f);
        zoneWas_[h] = zone;
        if (h == 1 && swapAt_ >= 0) {
            if (!gripWas_[1] || zone != swapAt_ || !in.weapon) swapAt_ = -1;
            else if ((swapTime_ += in.dt) >= kBagHold) {
                swapAt_ = -1;
                out.change = true, out.equip = 0;
                out.buzz[1] = 0.8f;
                seen_ = 0;  // al inventario, no a otro sitio del cuerpo
                say("manos: lo que había en el sitio " + std::to_string(zone) + ", al inventario");
                continue;
            }
        }
        if (zone >= 0) buzzWait_[h] = kBuzzEvery;  // vuelve a avisar cuando lleve un rato fuera
        if (!press[h] || zone < 0) continue;
        taken_[h] = true;
        if (zone == kSlots) {
            stim_ = in.stimpak ? in.stimpak() : 0;
            out.buzz[h] = stim_ ? 0.5f : 0.8f;
            if (stim_) stimHand_ = h, stimAway_ = false, stimTime_ = 0;
            else say("manos: no le quedan estimulantes");
            continue;
        }
        // Lo que hay en la mano y lo que hay en el sitio se cambian
        const uint32_t draw = slots_[zone];
        slots_[zone] = in.weapon;
        out.change = true, out.equip = draw;
        out.buzz[h] = 0.5f;
        seen_ = draw;  // ya está guardada: sync no tiene que hacer nada
        swapAt_ = draw ? zone : -1, swapTime_ = 0;
        say("manos: sitio " + std::to_string(zone) + (draw ? ", saca un arma" : ", guarda el arma"));
    }
    out.taken[0] = taken_[0], out.taken[1] = taken_[1];
    return out;
}

void VrHands::steady(float dt, const float rightPos[3], float rightRot[9], float leftPos[3], float leftRot[9]) {
    if (!two_) return;
    float line[3];
    sub(leftPos, rightPos, line);
    if (twoFresh_) {
        twoFresh_ = false;
        applyT(rightRot, line, twoAt_);
        float inv[9];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) inv[i * 3 + j] = rightRot[j * 3 + i];
        mul(inv, leftRot, twoRot_);
        std::memcpy(twoLine_, line, sizeof(line));
        if (!unit(twoLine_)) two_ = false;
        return;
    }
    if (!unit(line)) return;
    // Un poco de suavizado: el temblor de las dos manos, no el gesto
    const float k = 1 - std::exp(-std::max(dt, 0.0f) * 35);
    for (int i = 0; i < 3; ++i) twoLine_[i] += (line[i] - twoLine_[i]) * k;
    if (!unit(twoLine_)) std::memcpy(twoLine_, line, sizeof(line));
    float now[3], turn[9];
    apply(rightRot, twoAt_, now);
    if (!unit(now) || dot(now, twoLine_) < -0.5f) return;
    shortest(now, twoLine_, turn);
    mul(turn, rightRot, rightRot);
    mul(rightRot, twoRot_, leftRot);
    apply(rightRot, twoAt_, now);
    for (int i = 0; i < 3; ++i) leftPos[i] = rightPos[i] + now[i];
}

// Su centro y su eje más largo
static HolsterFit handFit(const NifModel& m) {
    HolsterFit f;
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (const NifShape& sh : m.shapes)
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3)
            for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], sh.positions[i + k]), hi[k] = std::max(hi[k], sh.positions[i + k]);
    if (lo[0] > hi[0]) return f;
    int longest = 0;
    for (int k = 0; k < 3; ++k) {
        f.grip[k] = (lo[k] + hi[k]) * 0.5f, f.along[k] = f.up[k] = 0;
        if (hi[k] - lo[k] > hi[longest] - lo[longest]) longest = k;
    }
    f.along[longest] = 1, f.up[(longest + 1) % 3] = 1;
    return f;
}

HolsterFit holsterFit(const NifModel& w) {
    HolsterFit f;
    // Las que en el juego son una malla de la mano (puños de pinchos, nudilleras) no tienen la empuñadura en el origen
    float near = 1e9f;
    for (const NifShape& sh : w.shapes)
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3) near = std::min(near, dot(&sh.positions[i], &sh.positions[i]));
    if (near < 1e8f && near > 12 * 12) return handFit(w);
    // La punta: la boca del cañón o, sin ella, lo más lejano de la empuñadura (el origen del modelo)
    float m[3] = {0, 20, 0}, far = 0;
    if (const int pn = w.findNode("ProjectileNode"); pn >= 0) {
        std::memcpy(m, w.nodes[size_t(pn)].world.t, sizeof(m));
    } else {
        for (const NifShape& sh : w.shapes)
            for (size_t i = 0; i + 2 < sh.positions.size(); i += 3)
                if (const float d = dot(&sh.positions[i], &sh.positions[i]); d > far) far = d, std::memcpy(m, &sh.positions[i], sizeof(m));
    }
    const auto axis = [](const float v[3], float o[3]) {
        int k = 0;
        for (int i = 1; i < 3; ++i)
            if (std::fabs(v[i]) > std::fabs(v[k])) k = i;
        o[0] = o[1] = o[2] = 0;
        o[k] = v[k] < 0 ? -1.0f : 1.0f;
    };
    axis(m, f.along);
    // Arriba: hacia donde se aparta el cañón de la empuñadura (como en loadPlayerWeapon)
    float off[3];
    const float d = dot(m, f.along);
    for (int k = 0; k < 3; ++k) off[k] = m[k] - f.along[k] * d;
    if (dot(off, off) > 0.25f) axis(off, f.up);
    else {
        const float z[3] = {0, 0, 1}, y[3] = {0, 1, 0};
        std::memcpy(f.up, std::fabs(f.along[2]) > 0.5f ? y : z, sizeof(f.up));
    }
    return f;
}

void holsterPlace(const HolsterFit& f, int slot, const float head[3], float yaw, float scale, float out[16]) {
    float at[3], along[3], up[3];
    const float side = slot == VrHands::kRightHip || slot == VrHands::kRightShoulder ? 1.0f : -1.0f;
    const float c = std::cos(yaw), s = std::sin(yaw);
    const auto dir = [&](float right, float ahead, float z, float o[3]) {
        o[0] = c * right - s * ahead, o[1] = s * right + c * ahead, o[2] = z;
        unit(o);
    };
    if (VrHands::shoulder(slot)) {
        // Cruzada en la espalda, con la culata asomando por el hombro
        around(head, yaw, scale, side * 9, -12, -24, at);
        dir(-side * 0.45f, -0.05f, -1, along);
        dir(0, -1, 0.05f, up);
    } else {
        around(head, yaw, scale, side * 13, 1, -46, at);
        dir(0, -0.25f, -1, along);
        dir(0, 1, -0.25f, up);
    }
    // Base del modelo (punta, arriba, lado) a base del mundo
    float lm[3], lw[3];
    cross(f.along, f.up, lm);
    float u[3];
    const float bias = dot(up, along);
    for (int k = 0; k < 3; ++k) u[k] = up[k] - along[k] * bias;
    unit(u);
    cross(along, u, lw);
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row)
            out[col * 4 + row] = scale * (along[row] * f.along[col] + u[row] * f.up[col] + lw[row] * lm[col]);
    out[3] = out[7] = out[11] = 0, out[15] = 1;
    for (int row = 0; row < 3; ++row)
        out[12 + row] = at[row] - (out[row] * f.grip[0] + out[4 + row] * f.grip[1] + out[8 + row] * f.grip[2]);
}

ScopeFit scopeFit(const NifModel& w) {
    ScopeFit s;
    const HolsterFit f = holsterFit(w);
    float side[3];
    cross(f.along, f.up, side);
    const auto lens = [](const NifShape& sh) {
        std::string n = sh.name;
        for (char& c : n) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
        return n.find("lens") != std::string::npos;
    };
    bool named = false;
    float top = -1e9f;
    for (const NifShape& sh : w.shapes) {
        named = named || lens(sh);
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3) top = std::max(top, dot(&sh.positions[i], f.up));
    }
    // Sin cristales aparte, la mira es lo que queda más arriba del arma
    const auto each = [&](const auto& fn) {
        for (const NifShape& sh : w.shapes)
            if (!named || lens(sh))
                for (size_t i = 0; i + 2 < sh.positions.size(); i += 3)
                    if (const float* p = &sh.positions[i]; named || dot(p, f.up) > top - 3.2f) fn(p);
    };
    float rear = 1e9f;
    each([&](const float* p) { rear = std::min(rear, dot(p, f.along)); });
    if (rear > 1e8f) return s;
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    each([&](const float* p) {
        if (dot(p, f.along) > rear + 1.5f) return;
        const float at[2] = {dot(p, f.up), dot(p, side)};
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], at[k]), hi[k] = std::max(hi[k], at[k]);
    });
    // Sin cristales, de la parte de abajo del tubo falta lo que queda por debajo del corte: su radio sale del ancho
    if (!named) lo[0] = hi[0] - (hi[1] - lo[1]);
    const float u = (lo[0] + hi[0]) * 0.5f, r = (lo[1] + hi[1]) * 0.5f;
    for (int k = 0; k < 3; ++k) s.lens[k] = f.along[k] * (rear - 0.4f) + f.up[k] * u + side[k] * r;
    s.radius = std::max(hi[0] - lo[0], hi[1] - lo[1]) * 0.5f;
    s.ok = s.radius > 0.2f && s.radius < 6;
    return s;
}

float scopeZoom(float sightFov) {
    constexpr float kHalf = 3.14159265f / 360;
    if (sightFov < 5 || sightFov > 60) return 1;
    return std::tan(75 * kHalf) / std::tan(sightFov * kHalf);
}

float scopeLens(float radius) { return std::clamp(radius * 1.5f, 2.2f, 3.0f); }
float scopeFov(float lens, float zoom) { return 2 * std::atan(lens / kScopeEye / std::max(zoom, 1.0f)); }

bool atScope(const float eye[2][3], const float lens[3], const float dir[3], float scale, bool was) {
    for (int e = 0; e < 2; ++e) {
        float to[3];
        sub(lens, eye[e], to);
        const float d = std::sqrt(dot(to, to));
        if (d < (was ? 32.0f : 26.0f) * scale && unit(to) && dot(to, dir) > (was ? 0.82f : 0.90f)) return true;
    }
    return false;
}

}  // namespace f3
