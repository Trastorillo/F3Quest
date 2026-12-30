#include "world/free_hands.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {

namespace {

float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void sub(const float* a, const float* b, float* o) { for (int k = 0; k < 3; ++k) o[k] = a[k] - b[k]; }
void cross(const float* a, const float* b, float* o) {
    const float t[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::memcpy(o, t, sizeof t);
}
bool norm(float* a) {
    const float l = std::sqrt(dot(a, a));
    if (!(l > 1e-6f)) return false;
    for (int k = 0; k < 3; ++k) a[k] /= l;
    return true;
}
float dist(const float* a, const float* b) {
    float d[3];
    sub(a, b, d);
    return std::sqrt(dot(d, d));
}

// Ejes de la mano, como los mide buildPlayerBody en el esqueleto: de la muñeca a la base del corazón, y del meñique al índice
bool axes(const TrackedHand& h, float f[3], float t[3], float n[3]) {
    sub(h.pos[kMiddle1], h.pos[kWrist], f);
    sub(h.pos[kIndex1], h.pos[kLittle1], t);
    if (!norm(f)) return false;
    const float along = dot(t, f);
    for (int k = 0; k < 3; ++k) t[k] -= f[k] * along;
    if (!norm(t)) return false;
    cross(f, t, n);
    return true;
}

}  // namespace

bool handShape(const TrackedHand& in, HandShape& out) {
    float f[3], t[3], n[3];
    if (!in.valid || !axes(in, f, t, n)) return false;
    // En el mando los dedos van kHandPitch por debajo de su -Z (buildPlayerBody): el agarre que los deja aquí
    constexpr float kHandPitch = 0.6f;
    const float s = std::sin(kHandPitch), c = std::cos(kHandPitch);
    // agarre = [f t n] · [F T F×T]ᵀ, con F = (0, -s, -c), T = (0, c, -s) y F×T = (1, 0, 0)
    for (int i = 0; i < 3; ++i) {
        out.rot[i * 3] = n[i];
        out.rot[i * 3 + 1] = -s * f[i] + c * t[i];
        out.rot[i * 3 + 2] = -c * f[i] - s * t[i];
        out.pos[i] = (in.pos[kWrist][i] + in.pos[kMiddle1][i]) * 0.5f;
    }
    const auto local = [&](const float* w, float* o) { o[0] = dot(w, f), o[1] = dot(w, t), o[2] = dot(w, n); };
    for (int d = 0; d < 5; ++d) {
        const int first = d == 4 ? kThumb0 : kIndex1 + d * 5;
        float bend = 0, was[3] = {1, 0, 0};
        for (int seg = 0; seg < 3; ++seg) {
            float v[3];
            sub(in.pos[first + seg + 1], in.pos[first + seg], v);
            if (!norm(v)) return false;
            local(v, out.dir[d][seg]);
            float k[3] = {-in.side[first + seg][0], -in.side[first + seg][1], -in.side[first + seg][2]};
            local(k, out.hinge[d][seg]);
            if (d < 4 || seg > 0) bend += std::acos(std::clamp(dot(was, out.dir[d][seg]), -1.0f, 1.0f));
            std::memcpy(was, out.dir[d][seg], sizeof was);
        }
        // Estirado suma unos 25° entre los tres nudillos; en el puño, más de 220. El pulgar dobla mucho menos
        out.curl[d] = d < 4 ? std::clamp((bend - 0.5f) / 3.1f, 0.0f, 1.0f) : std::clamp((bend - 0.25f) / 1.2f, 0.0f, 1.0f);
    }
    return true;
}

void HandGestures::step(int dx, int dy) {
    queue_[0] = std::clamp(queue_[0] + dx, -4, 4);
    queue_[1] = std::clamp(queue_[1] + dy, -4, 4);
}

HandGesturesOutput HandGestures::update(const HandGesturesInput& in) {
    HandGesturesOutput o;
    const float dt = std::clamp(in.dt, 0.0f, 0.1f);
    const float right[3] = {std::cos(in.headYaw), 0, -std::sin(in.headYaw)}, ahead[3] = {-std::sin(in.headYaw), 0, -std::cos(in.headYaw)};
    useWait_ -= dt, backWait_ -= dt, pauseWait_ -= dt;
    // Un toque del pulgar y un pellizco se parecen: el sistema puede avisar de los dos por el mismo gesto
    const auto use = [&] { if (useWait_ <= 0) use_.hit(), useWait_ = 0.25f; };
    const auto back = [&] { if (backWait_ <= 0) back_.hit(), backWait_ = 0.25f; };
    const auto pause = [&] { if (pauseWait_ <= 0) pause_.hit(), pauseWait_ = 0.6f; };

    if (in.menu != menuWas_) {
        // Se ha abierto o cerrado un menú: lo que esté a medias no es para lo de ahora
        menuWas_ = in.menu;
        for (Pinch& p : pinch_) p.dead = p.on;
        queue_[0] = queue_[1] = 0;
        nudgeLeft_ = turnLeft_ = 0;
        walk_ = 0;
    }
    if (in.still) walk_ = 0, nudgeLeft_ = 0;
    // Sin ver la izquierda un rato no hay forma de pararlo
    lost_ = in.hand[0].valid ? 0 : lost_ + dt;
    if (lost_ > kLost) walk_ = 0;

    HandShape shape[2];
    bool have[2], facing[2] = {false, false};
    for (int h = 0; h < 2; ++h) {
        have[h] = handShape(in.hand[h], shape[h]);
        Pinch& p = pinch_[h];
        if (!have[h]) {
            // Mano perdida: suelta todo, y no cuenta como un toque
            p = Pinch();
            grab_[h] = trigger_[h] = false;
            ready_[h] = 0;
            continue;
        }
        const TrackedHand& H = in.hand[h];
        float f[3], t[3], n[3], eye[3];
        axes(H, f, t, n);
        sub(in.head, shape[h].pos, eye);
        norm(eye);
        // n sale por el dorso en la derecha y por la palma en la izquierda
        facing[h] = dot(n, eye) * (h ? -1.0f : 1.0f) > 0.65f;
        const float shut = (shape[h].curl[1] + shape[h].curl[2] + shape[h].curl[3]) / 3;
        if (!grab_[h] && shut > 0.68f && !p.on) grab_[h] = true;
        else if (grab_[h] && shut < 0.45f) grab_[h] = false;
        o.grab[h] = grab_[h];
        const float index = shape[h].curl[0];
        if (!grab_[h]) ready_[h] = 0, trigger_[h] = false;
        else if (index < kStraight) ready_[h] += dt, trigger_[h] = false;
        else if (trigger_[h]) trigger_[h] = index > kRelease;
        else if (index > kPull && ready_[h] >= kReady) trigger_[h] = true;

        const float gap = dist(H.pos[kThumbTip], H.pos[kIndexTip]);
        if (!p.on && gap < kPinch && shut < 0.68f && !grab_[h]) {
            p = Pinch();
            p.on = true;
            for (int k = 0; k < 3; ++k) p.from[k] = (H.pos[kThumbTip][k] + H.pos[kIndexTip][k]) * 0.5f;
            // Con la palma hacia la cara, la izquierda pide la pausa y la derecha es el menú de las gafas
            if (facing[h] || in.systemGesture[h]) {
                p.dead = true;
                if (h == 0) pause();
            }
        }
        if (in.systemGesture[h]) p.dead = true;
        if (!p.on) continue;
        p.time += dt;
        const bool open = gap > kPinchOff;
        float at[3], d[3];
        for (int k = 0; k < 3; ++k) at[k] = (H.pos[kThumbTip][k] + H.pos[kIndexTip][k]) * 0.5f;
        sub(at, p.from, d);
        const float drag[2] = {dot(d, right), in.menu ? d[1] : dot(d, ahead)};
        const float len = std::sqrt(drag[0] * drag[0] + drag[1] * drag[1]);
        if (open) {
            if (!p.dead && !p.moved && p.time < kTap) h ? use() : in.menu ? back() : void();
            p = Pinch();
            continue;
        }
        if (len > kDead) p.moved = true;
        if (p.dead) continue;
        if (in.menu && in.map && h == 1) {
            if (len > kDead) for (int k = 0; k < 2; ++k) o.pan[k] = std::clamp(drag[k] / kFull, -1.0f, 1.0f);
        } else if (in.menu) {
            for (int k = 0; k < 2; ++k)
                for (; std::fabs(drag[k] - p.stepped[k]) >= kStep; p.stepped[k] += drag[k] > p.stepped[k] ? kStep : -kStep)
                    drag[k] > p.stepped[k] ? step(k == 0, k == 1) : step(-(k == 0), -(k == 1));
        } else if (len > kDead) {
            const float much = std::min(1.0f, (len - kDead) / (kFull - kDead)) / len;
            if (h == 0) {
                walk_ = 0;
                if (!in.still) o.move[0] = drag[0] * much, o.move[1] = drag[1] * much, o.run = len > kRun;
            } else if (std::fabs(drag[0]) > kDead) {
                o.turn[0] = std::clamp((drag[0] > 0 ? drag[0] - kDead : drag[0] + kDead) / (kFull - kDead), -1.0f, 1.0f);
            }
            // El centro sigue a la mano si se va lejos: volver un poco ya frena
            const float far = 0.17f;
            if (len > far) for (int k = 0; k < 3; ++k) p.from[k] += d[k] * (1 - far / len);
        }
    }

    // El índice derecho en el Pip-Boy: del reverso de la muñeca a medio antebrazo
    if (in.hand[0].valid) left_ = in.hand[0], leftAge_ = 0;
    else leftAge_ += dt;
    HandShape ls;
    if (have[1] && leftAge_ < kLost && handShape(left_, ls)) {
        float f[3], t[3], n[3], best = 1e9f;
        axes(left_, f, t, n);  // en la izquierda n sale por la palma: el Pip-Boy, al otro lado
        const float* tip = in.hand[1].pos[kIndexTip];
        for (float up : {0.0f, 0.03f, 0.06f, 0.09f}) {
            float at[3];
            for (int k = 0; k < 3; ++k) at[k] = left_.pos[kWrist][k] - f[k] * up - n[k] * 0.02f;
            best = std::min(best, dist(tip, at));
        }
        // Señalando: con la mano cerrada o abierta es cruzarse de brazos
        const bool points = shape[1].curl[0] < 0.45f && shape[1].curl[2] > shape[1].curl[0] + 0.1f;
        if (best > kTouchOff && !touching_) touchArmed_ = true;
        if (!touching_ && touchArmed_ && best < kTouch && points) touching_ = true, touchArmed_ = touchSpent_ = false, touchTime_ = 0;
        if (touching_) {
            pinch_[1].dead = pinch_[1].on;
            touchTime_ += dt;
            if (in.menu && !touchSpent_) back(), touchSpent_ = true;
            if (!in.menu && !touchSpent_ && touchTime_ >= kLight) more_.hit(0.6f), touchSpent_ = true;  // mantenido, la luz
            if (best > kTouch * 1.3f) {
                touching_ = false;
                if (!touchSpent_) more_.hit();
            }
        }
    } else {
        touching_ = false;
    }

    // El pulgar sobre el lado del índice
    for (int h = 0; h < 2; ++h) {
        const HandGesturesInput::Thumb& g = in.thumb[h];
        if (in.systemGesture[h] || touching_) continue;
        if (in.menu) {
            if (h == 1) step(g.right - g.left, g.forward - g.back);
            if (h == 1 && g.tap) use();
            if (h == 0 && g.tap) back();
            if (h == 0 && g.left) prev_.hit();
            if (h == 0 && g.right) next_.hit();
            if (h == 0 && g.forward) more_.hit();
        } else if (h == 0) {
            if (g.forward && !in.still) walk_ = std::min(walk_ + 1, 2);
            else if (g.tap && !walk_) reload_.hit();
            else if (g.tap) walk_ = 0;
            else if (g.back && walk_) walk_ = 0;
            else if ((g.back || g.left || g.right) && !in.still) {
                nudge_[0] = float(g.right - g.left), nudge_[1] = g.back ? -1.0f : 0.0f;
                nudgeLeft_ = 0.5f;
            }
        } else {
            if (g.left || g.right) turn_ = g.right ? 1.0f : -1.0f, turnLeft_ = 0.35f;
            if (g.tap) use();
            if (g.forward) jump_.hit();
            if (g.back) crouch_.hit();
        }
    }
    if (in.menuPressed) pause();

    if (!in.menu) {
        if (walk_ && !pinch_[0].on) o.move[1] = 1, o.run = walk_ == 2;
        if (nudgeLeft_ > 0) {
            nudgeLeft_ -= dt;
            if (!pinch_[0].on) for (int k = 0; k < 2; ++k) o.move[k] = std::clamp(o.move[k] + nudge_[k], -1.0f, 1.0f);
        }
        if (turnLeft_ > 0) turnLeft_ -= dt, o.turn[0] = turn_;
    } else {
        stepTime_ -= dt;
        if (stepTime_ <= 0) {
            const bool was = stepNow_[0] || stepNow_[1];
            stepNow_[0] = stepNow_[1] = 0;
            if (!was) {
                const int k = std::abs(queue_[1]) >= std::abs(queue_[0]) ? 1 : 0;
                if (queue_[k]) stepNow_[k] = queue_[k] > 0 ? 1 : -1, queue_[k] -= stepNow_[k];
            }
            stepTime_ = 0.045f;
        }
        o.move[0] = float(stepNow_[0]), o.move[1] = float(stepNow_[1]);
    }
    o.use = use_.run(dt), o.back = back_.run(dt), o.jump = jump_.run(dt), o.crouch = crouch_.run(dt), o.pause = pause_.run(dt);
    o.reload = reload_.run(dt);
    if (!in.menu || in.vats) o.fire = trigger_[1] && in.armed, o.vats = trigger_[0];
    o.more = more_.run(dt), o.prevTab = prev_.run(dt), o.nextTab = next_.run(dt);
    return o;
}

}  // namespace f3
