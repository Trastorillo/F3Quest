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

// Lo que se ladea una mano abierta con la palma hacia abajo, respecto a la horizontal: positivo, el pulgar arriba (la derecha)
bool palmRoll(const float f[3], const float t[3], float& roll) {
    float up[3], r[3];
    for (int i = 0; i < 3; ++i) up[i] = (i == 1) - f[i] * f[1];
    if (!norm(up)) return false;
    cross(f, up, r);
    roll = std::remainder(std::atan2(dot(t, r), dot(t, up)) + 1.5707963f, 6.2831853f);
    return true;
}

// Hacia dónde se inclinan los nudillos del puño desde la vertical (adelante y a la derecha de yaw), en radianes
void fistTilt(const float t[3], float yaw, float& ahead, float& right) {
    const float flat = std::hypot(t[0], t[2]), much = flat > 1e-4f ? std::atan2(flat, t[1]) / flat : 0;
    ahead = -(t[0] * std::sin(yaw) + t[2] * std::cos(yaw)) * much, right = (t[0] * std::cos(yaw) - t[2] * std::sin(yaw)) * much;
}

// Lo mismo, desde una postura de descanso: se gira el conjunto hasta que esa queda vertical
void tiltFrom(const HandRest& rest, float& ahead, float& right) {
    const auto dir = [](float a, float r, float v[3]) {  // derecha, arriba y adelante
        const float angle = std::hypot(a, r), k = angle > 1e-5f ? std::sin(angle) / angle : 1;
        v[0] = r * k, v[1] = std::cos(angle), v[2] = a * k;
    };
    float v[3], u[3];
    dir(ahead, right, v), dir(rest.ahead, rest.right, u);
    // El giro más corto que lleva u a (0, 1, 0)
    const float axis[3] = {-u[2], 0, u[0]}, c = u[1], k = dot(axis, v) / std::max(1 + c, 1e-3f);
    float x[3], o[3];
    cross(axis, v, x);
    for (int i = 0; i < 3; ++i) o[i] = v[i] * c + x[i] + axis[i] * k;
    const float flat = std::hypot(o[0], o[2]), much = flat > 1e-5f ? std::atan2(flat, o[1]) / flat : 0;
    ahead = o[2] * much, right = o[0] * much;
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

// De un punto a un tramo; k: a qué altura de él
float toSegment(const float* p, const float* a, const float* b, float& k) {
    float d[3], v[3], q[3];
    sub(b, a, d), sub(p, a, v);
    const float l = dot(d, d);
    k = l > 1e-9f ? std::clamp(dot(v, d) / l, 0.0f, 1.0f) : 0;
    for (int i = 0; i < 3; ++i) q[i] = a[i] + d[i] * k;
    return dist(p, q);
}

// Aire entre la yema del pulgar y el índice
float thumbGap(const TrackedHand& h) {
    const auto r = [&](int j) { return h.radius[j] > 0.003f && h.radius[j] < 0.02f ? h.radius[j] : 0.008f; };
    float best = 1;
    for (int j = kIndex1; j < kIndexTip; ++j) {
        float k;
        const float d = toSegment(h.pos[kThumbTip], h.pos[j], h.pos[j + 1], k);
        best = std::min(best, d - r(j) * (1 - k) - r(j + 1) * k);
    }
    return best - r(kThumbTip);
}

// De una matriz de giro (en filas) a un cuaternión x, y, z, w con w >= 0
void turnOf(const float* m, float q[4]) {
    const float tr = m[0] + m[4] + m[8];
    if (tr > 0) {
        const float k = std::sqrt(tr + 1) * 2;
        q[3] = k / 4, q[0] = (m[7] - m[5]) / k, q[1] = (m[2] - m[6]) / k, q[2] = (m[3] - m[1]) / k;
    } else {
        const int i = m[0] > m[4] && m[0] > m[8] ? 0 : m[4] > m[8] ? 1 : 2, j = (i + 1) % 3, l = (i + 2) % 3;
        const float k = std::sqrt(std::max(1 + m[i * 4] - m[j * 4] - m[l * 4], 1e-8f)) * 2;
        q[i] = k / 4, q[j] = (m[j * 3 + i] + m[i * 3 + j]) / k, q[l] = (m[l * 3 + i] + m[i * 3 + l]) / k, q[3] = (m[l * 3 + j] - m[j * 3 + l]) / k;
    }
    if (q[3] < 0) for (int k = 0; k < 4; ++k) q[k] = -q[k];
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

void HandGestures::thumb(int h, const HandGesturesInput& in, const HandShape& s, float shut, float dt) {
    Thumb& T = thumb_[h];
    const TrackedHand& H = in.hand[h];
    // Puño: con el índice estirado, el pulgar es para el arma
    const bool fist = shut > (T.fist > 0 ? 0.45f : 0.55f) && s.curl[0] > (T.fist > 0 ? 0.34f : HandGestures::kStraight) && !pinch_[h].on;
    if (!fist || in.systemGesture[h] || (h == 1 && in.armed && ready_[1] > 0)) {
        T = Thumb();
        return;
    }
    T.fist += dt;
    float f[3], t[3], n[3], v[3];
    axes(H, f, t, n);
    sub(H.pos[kThumbTip], H.pos[kIndex1], v);
    const float now[3] = {dot(v, f), dot(v, t), dot(v, n)}, gap = thumbGap(H);
    if (!T.on) {
        if (gap > kOn) return;
        const float held = T.fist;
        T = Thumb();
        T.on = true, T.fist = held;
        std::memcpy(T.from, now, sizeof now), std::memcpy(T.at, now, sizeof now);
        // Cerrar el puño ya deja el pulgar encima: eso no es un toque
        if (held < 0.15f) T.time = 1;
        return;
    }
    T.time += dt;
    const float k = 1 - std::exp(-dt / 0.02f);
    float d[3];
    for (int i = 0; i < 3; ++i) T.at[i] += (now[i] - T.at[i]) * k, d[i] = T.at[i] - T.from[i];
    if (gap > kOff || now[1] - T.from[1] > kLift) {
        const bool tap = !T.dead && T.time < 0.3f && T.far < kThumbDead;
        const float held = T.fist;
        T = Thumb();
        T.fist = held;
        if (tap) {
            ++stats.taps[h];
            if (h == 1) { if (useWait_ <= 0) use_.hit(), useWait_ = 0.25f; }
            else if (!in.menu) { if (std::hypot(lean_.at[0], lean_.at[1]) < kTiltDead) reload_.hit(); }
            else if (backWait_ <= 0) back_.hit(), backWait_ = 0.25f;
        }
        return;
    }
    // Como el stick de un mando cogido así: adelante es hacia donde va la mano, y los lados, en horizontal aunque esté girada
    float side[3] = {-f[2], 0, f[0]};
    if (std::sqrt(side[0] * side[0] + side[2] * side[2]) < 0.35f) side[0] = std::cos(in.headYaw), side[2] = -std::sin(in.headYaw);
    norm(side);
    float w[3];
    for (int i = 0; i < 3; ++i) w[i] = f[i] * d[0] + t[i] * d[1] + n[i] * d[2];
    const float x = dot(w, side), y = d[0], len = std::sqrt(x * x + y * y);
    T.far = std::max(T.far, len);
    // Quieto cerca del centro, el centro se va con él (nadie deja el pulgar clavado); y si se pasa de largo, lo sigue: volver ya frena
    const float drift = len < kThumbDead ? 1 - std::exp(-dt / 1.5f) : len > 0.024f ? 1 - 0.024f / len : 0;
    for (int i = 0; i < 3; ++i) T.from[i] += d[i] * drift;
    // Deslizarlo solo cuenta en los menús sin láser
    if (T.dead || !in.menu || in.pointer) return;
    const bool ahead = std::fabs(y) > std::fabs(x) * 1.2f;
    if (len < kFlick * 0.6f) T.spent = false, T.again = 0;
    if (len < kFlick) return;
    T.again -= dt;
    if (h == 1 && T.again <= 0) step(ahead ? 0 : x > 0 ? 1 : -1, !ahead ? 0 : y > 0 ? 1 : -1), T.again = T.spent ? 0.16f : 0.4f;
    if (h == 0 && !T.spent) ahead ? (y > 0 ? more_.hit() : void()) : x > 0 ? next_.hit() : prev_.hit();
    T.spent = true;
}

// El puño izquierdo, como una palanca
void HandGestures::lean(const HandGesturesInput& in, const HandShape& s, float shut, bool have, float dt, HandGesturesOutput& o) {
    Lean& L = lean_;
    // El puño cerrado para coger algo o sujetar el arma no es el de andar, tampoco al soltarla: antes hay que abrirlo
    if (have && shut < 0.42f) leanSpent_ = false;
    if (in.busy[0] || in.support) leanSpent_ = true;
    if (in.menu || leanSpent_ || in.systemGesture[0] || pinch_[0].on) {
        L = Lean();
        return;
    }
    // Un parpadeo de las cámaras no la suelta, y al volver a ver la mano el centro es el mismo
    const bool fist = have && shut > (L.on ? 0.42f : 0.6f) && s.curl[0] > (L.on ? 0.34f : 0.48f);
    if (!fist) {
        if (!L.on || (L.lost += dt) > (have ? 0.1f : 0.35f)) L = Lean();
        if (!L.on) return;
    } else {
        L.lost = 0;
        float f[3], t[3], n[3];
        axes(in.hand[0], f, t, n);
        const float now[9] = {f[0], t[0], n[0], f[1], t[1], n[1], f[2], t[2], n[2]};
        if (!L.on) {
            L = Lean();
            L.on = true, L.yaw = in.headYaw;
            ++stats.fists;
        }
        L.time += dt;
        // Hasta que el puño esté casi recto no anda; adelante es hacia donde se mira en ese momento
        if (!L.set) std::memcpy(L.rest, now, sizeof now), L.yaw = in.headYaw;
        if (L.time < 0.1f) return;
        // Lo girado desde entonces; aparte, lo que ha dado la vuelta con el cuerpo: eso gira también lo que es adelante
        float R[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) R[r * 3 + c] = now[r * 3] * L.rest[c * 3] + now[r * 3 + 1] * L.rest[c * 3 + 1] + now[r * 3 + 2] * L.rest[c * 3 + 2];
        float q[4];  // x, y, z, w
        turnOf(R, q);
        const float l = std::hypot(q[1], q[3]);
        const float ty = l > 1e-4f ? q[1] / l : 0, tw = l > 1e-4f ? q[3] / l : 1, yaw = L.yaw + 2 * std::atan2(ty, tw);
        // La palanca son los nudillos, del meñique al índice: lo que se apartan de la vertical, y hacia dónde
        float fwd, side;
        fistTilt(t, yaw, fwd, side);
        tiltFrom(in.rest, fwd, side);
        if (!L.set) {
            if (std::hypot(fwd, side) > kFistNear) return;
            L.set = true;
        }
        // El tirón hacia arriba salta
        const float y = in.hand[0].pos[kWrist][1] - in.head[1];
        if (L.calm < kSettled) {
            L.calm = L.calm > 0 && std::fabs(y - L.was) < kSettle * dt ? L.calm + dt : 1e-6f;
            L.up = y;
        }
        L.was = y;
        L.up = std::min(y, L.up + (y - L.up) * (1 - std::exp(-dt / kJumpLag)));
        if (jumpWait_ > 0) L.up = y;
        if (y - L.up > kJump && !in.still && !in.flying) jump_.hit(), jumpWait_ = 0.7f, L.up = y, ++stats.jumps;
        const float k = 1 - std::exp(-dt / 0.035f);
        L.at[0] += (side - L.at[0]) * k, L.at[1] += (fwd - L.at[1]) * k;
        stats.tilt[0] = std::max(stats.tilt[0], L.at[1]), stats.tilt[1] = std::max(stats.tilt[1], -L.at[1]);
        stats.tilt[2] = std::max(stats.tilt[2], -L.at[0]), stats.tilt[3] = std::max(stats.tilt[3], L.at[0]);
    }
    float x = L.at[0], y = L.at[1];
    // Casi recto es recto: nadie inclina la mano justo hacia delante
    if (std::fabs(x) < std::fabs(y) * 0.45f) x = 0;
    else if (std::fabs(y) < std::fabs(x) * 0.45f) y = 0;
    const float len = std::hypot(x, y);
    float want[2] = {0, 0};
    if (len < kTiltDead || in.still) {
        L.run = false;
    } else {
        // Del paso más corto al entero y, corriendo, del entero a toda velocidad: siempre según lo inclinado que esté
        L.run = y > std::fabs(x) * 0.5f && len > (L.run ? kTiltWalk : kTiltRun);
        const float full = y < 0 ? kTiltBack : kTiltFull;
        const float much = L.run ? kWalkFull + (1 - kWalkFull) * std::min(1.0f, (len - kTiltWalk) / (kTiltSprint - kTiltWalk))
                                 : kWalkFrom + (kWalkFull - kWalkFrom) * std::min(1.0f, (len - kTiltDead) / (full - kTiltDead));
        want[0] = x / len * much, want[1] = y / len * much;
        // Echa a andar al momento, pero despacio
        if (L.out[0] == 0 && L.out[1] == 0) L.out[0] = x / len * kWalkFrom, L.out[1] = y / len * kWalkFrom;
    }
    const float d[2] = {want[0] - L.out[0], want[1] - L.out[1]}, gap = std::hypot(d[0], d[1]);
    const float most = (d[0] * L.out[0] + d[1] * L.out[1] < 0 ? kSlowDown : kSpeedUp) * dt, k = gap > most ? most / gap : 1;
    for (int i = 0; i < 2; ++i) L.out[i] += d[i] * k, o.move[i] = L.out[i];
    o.run = L.run;
}

// La derecha abierta, con la palma hacia abajo: ladearla gira, bajarla agacha, subirla levanta; volando, sube y baja
void HandGestures::palm(const HandGesturesInput& in, const HandShape& s, bool have, float dt, HandGesturesOutput& o) {
    Palm& P = palm_;
    jumpWait_ -= dt;
    // Al cerrar la mano o dejar caer el brazo, la palma aún se mueve un poco: vale la altura de justo antes
    const auto end = [&] {
        if (P.drag) o.squat = P.old[3];
        P = Palm();
    };
    if (in.menu || in.busy[1] || in.systemGesture[1] || pinch_[1].on) return end();
    bool flat = false;
    float f[3], t[3], n[3], d = 0;  // d: lo que se ladea desde el descanso
    if (have) {
        axes(in.hand[1], f, t, n);  // en la derecha n sale por el dorso
        const float open = (s.curl[0] + s.curl[1] + s.curl[2] + s.curl[3]) / 4;
        // Al mover el brazo la muñeca se tuerce: empezado, se le perdona más
        flat = palmRoll(f, t, d) && open < (P.on ? 0.36f : 0.22f) && std::fabs(f[1]) < (P.on ? 0.80f : 0.65f);
        d = std::remainder(d - in.rest.palm, 6.2831853f);
        flat = flat && std::cos(d) * std::sqrt(1 - f[1] * f[1]) > (P.on ? 0.25f : 0.6f);
    }
    if (!flat) {
        if (!P.on || (P.lost += dt) > (have ? 0.12f : 0.3f)) return end();
        if (P.set) o.palm = true, o.lift = P.lift, o.turn[0] = have ? 0 : P.turn;  // un parpadeo de las cámaras no corta
        return;
    }
    const float* at = in.hand[1].pos[kWrist];  // la muñeca: al ladear la mano, la palma sube y baja
    const float y = at[1];
    if (!P.on) P = Palm(), P.on = true, P.flew = in.flying, P.speed = 1, std::memcpy(P.at, at, sizeof P.at);
    const float step = y - P.at[1], k = 1 - std::exp(-dt / 0.05f);
    if (P.lost == 0 && dt > 0) P.v += (step / dt - P.v) * k, P.speed += (dist(at, P.at) / dt - P.speed) * k;
    P.lost = 0;
    std::memcpy(P.at, at, sizeof P.at);
    if (!P.set) {
        const bool soon = in.flying;  // en el aire no hay que esperar a que se pare
        P.time = (soon || P.speed < kSettle) && std::fabs(d) < kPalmNear ? P.time + dt : 0;
        P.from = P.up = y;
        P.set = P.time >= (soon ? 0.03f : kSettled);
        return;
    }
    o.palm = true;
    stats.palm += dt;

    // Girar
    P.tilt += (d - P.tilt) * (1 - std::exp(-dt / 0.045f));
    stats.roll[0] = std::max(stats.roll[0], -P.tilt), stats.roll[1] = std::max(stats.roll[1], P.tilt);
    const float full = P.tilt < 0 ? kRollFullLeft : kRollFull, len = std::fabs(P.tilt);
    // Una cosa cada vez: agachándose de verdad no gira, y girando no se agacha. Si solo ha bajado un poco, era para girar
    const bool moving = P.drag && P.calm == 0 && P.turn == 0 && std::fabs(in.squat - P.base) > 0.2f;
    if (P.drag && len > kRollDead && !moving && P.turn == 0) {
        if (P.calm == 0) o.squat = P.base;
        P.drag = false, P.from = y;
    }
    float turn = 0;
    if (len > kRollDead && !moving && P.speed < kFast) {
        const float much = std::min(1.0f, (len - kRollDead) / (full - kRollDead)), way = P.tilt > 0 ? 1.0f : -1.0f;
        turn = way * (0.18f + 0.82f * much * much);
        if (P.turn * way < 0.18f) P.turn = way * 0.18f;  // empieza despacio y acelera poco a poco
    }
    const float most = (std::fabs(turn) < std::fabs(P.turn) ? kTurnDown : kTurnUp) * dt;
    P.turn = turn == 0 && std::fabs(P.turn) < 0.18f + most ? 0 : P.turn + std::clamp(turn - P.turn, -most, most);
    o.turn[0] = P.turn;

    // La altura
    if (P.flew != in.flying) {
        P.flew = in.flying;
        P.from = P.up = y, P.lift = 0;  // al aterrizar, a partir de aquí agacharse; al despegar, subir
    }
    if (in.still) {
        P.from += step, P.up = y, P.lift = 0;
        return;
    }
    const bool hold = P.turn != 0 || in.near || P.v < -kFall;
    if (!in.flying) {
        float squat = in.squat;
        if (hold) {
            P.from += step;
        } else if (in.seated) {
            P.from = y, P.drag = false;
        } else if (!P.drag) {
            P.from += (y - P.from) * (1 - std::exp(-dt / (y > P.from ? 5.0f : 1.5f)));
            const float off = y - P.from;
            if (std::max(len, std::fabs(d)) < kRollDead * 0.7f && (off < -kDip || (off > kDip && squat > 0))) {
                P.drag = true, P.base = squat, P.from = y, P.calm = P.oldTime = 0;
                for (float& v : P.old) v = squat;
            }
        }
        if (P.drag) {
            o.squat = squat = std::clamp(P.base - (y - P.from) / kSquat, 0.0f, 1.0f);
            if (squat >= 1) P.base = 1, P.from = y;  // abajo del todo, subirla levanta desde donde esté
            stats.squat = std::max(stats.squat, squat);
            if ((P.oldTime += dt) > 0.05f) {
                P.oldTime = 0;
                for (int i = 3; i > 0; --i) P.old[i] = P.old[i - 1];
                P.old[0] = squat;
            }
            P.calm = std::fabs(P.v) < 0.04f ? P.calm + dt : 0;
            if (P.calm > 0.4f) {
                P.from = squat <= 0 ? std::min(y, P.from + P.base * kSquat) : y;  // lo que se pase por arriba no agacha al volver
                P.drag = false;
            }
        }
        P.stand = squat > 0 && !in.seated ? 0 : P.stand + dt;
        // De una silla, subirla con ganas levanta. El centro sigue a la mano: poco a poco no cuenta
        P.up = std::min(y, P.up + (y - P.up) * (1 - std::exp(-dt / 0.3f)));
        if (hold || P.stand < 0.35f || jumpWait_ > 0 || !in.seated) P.up = y;
        if (in.seated && y - P.up > kJump) jump_.hit(), jumpWait_ = 0.7f, P.up = y, ++stats.jumps;
        P.lift = 0;
        return;
    }
    if (airTime_ < 3) {
        // Recién despegado las manos están en alto: hasta que esta vuelve a su sitio y se para, su altura no cuenta
        P.calm = P.speed < kSettle && y < airTop_ - 0.08f ? P.calm + dt : 0;
        P.up = y;
        if (P.calm > 0.25f) airTime_ = 3;
    }
    if (P.turn != 0 && P.lift == 0) P.up += step;  // girar no sube ni baja
    if (in.craft) {
        // Levantarla de las piernas a su sitio no sube. Y el centro nunca queda lejos: volver un poco ya frena
        if (y < in.head[1] - kLap) P.up = std::max(P.up, y);
        P.up = std::clamp(P.up, y - kLiftFull, y + kCraftDown);
        if (P.lift == 0 && std::fabs(y - P.up) < kLiftDead) P.up += (y - P.up) * (1 - std::exp(-dt / 1.5f));  // el brazo que se cansa no baja
    }
    const float off = y - P.up;
    float want = 0;
    if (in.craft && off < -kLiftDead) {
        want = -0.25f - 0.75f * std::clamp((-off - kLiftDead) / (kCraftDown - kLiftDead), 0.0f, 1.0f);
    } else if (std::fabs(off) > kLiftDead) {
        const float much = std::clamp((std::fabs(off) - kLiftDead) / (kLiftFull - kLiftDead), 0.0f, 1.0f);
        want = (off > 0 ? 1.0f : -1.0f) * (0.1f + 0.9f * much * std::sqrt(much));
    }
    const float change = (want * P.lift < 0 || std::fabs(want) < std::fabs(P.lift) ? kLiftDown : kLiftUp) * dt;
    P.lift += std::clamp(want - P.lift, -change, change);
    if (want == 0 && std::fabs(P.lift) < 0.02f) P.lift = 0;
    o.lift = P.lift;
}

// La mano de pistola: tres dedos cerrados y el índice estirado
void HandGestures::pistol(const HandGesturesInput& in, const HandShape& s, float shut, bool have, float dt, HandGesturesOutput& o) {
    stowed_ += dt;
    if (armedWas_ && !in.armed) stowed_ = std::min(stowed_, 0.0f);
    armedWas_ = in.armed;
    if (!have || in.systemGesture[1]) {
        upTime_ = downTime_ = 0, drawn_ = true, upSeen_ = false;
        return;
    }
    if (shut < 0.45f) upSeen_ = false;
    // Señalar en un menú es la misma mano: al cerrarlo hay que deshacerla para que cuente
    if (in.menu || in.pointer) drawn_ = true, upSeen_ = false, upTime_ = downTime_ = 0;
    else if (shut < 0.45f || s.curl[0] > 0.55f || downTime_ > 0.1f) drawn_ = false;
    if (in.menu || in.pointer || shut < 0.55f || pinch_[1].on) {
        upTime_ = downTime_ = 0;
        return;
    }
    const TrackedHand& H = in.hand[1];
    float f[3], t[3], n[3], v[3];
    axes(H, f, t, n);
    sub(H.pos[kThumbTip], H.pos[kThumb1], v);
    norm(v);
    const float up = dot(v, t);
    if (s.curl[0] > kStraight) {
        if (up < kThumbDown) upSeen_ = false;  // lo ha bajado disparando: es sujetarla, no guardarla
        upTime_ = downTime_ = 0;
        return;
    }
    // Recién guardada, la mano se relaja pasando por este gesto: si llega con el pulgar levantado hay que deshacerlo. Con el
    // brazo colgando no sale nunca
    if (!in.armed && stowed_ < kStowed && up > kThumbUp) drawn_ = true;
    upTime_ = up > kThumbUp && (in.armed || f[1] > -0.75f) ? upTime_ + dt : 0;
    downTime_ = up < kThumbDown ? downTime_ + dt : 0;
    if (upTime_ > 0.1f) upSeen_ = true;
    if (!in.armed && !drawn_ && stowed_ >= kStowed && upTime_ > (stowed_ < kWary ? 0.3f : 0.12f)) o.draw = drawn_ = true;
    if (in.armed && upSeen_ && downTime_ > 0.25f) o.stow = true, upSeen_ = false, stowed_ = 0;
}

// Mirarse la muñeca como quien mira la hora: el antebrazo cruzado por delante, su dorso hacia la cara y los ojos en él
void HandGestures::wristLook(const HandGesturesInput& in, bool have, const float right[3], float dt, HandGesturesOutput& o) {
    bool looks = false, gone = false;
    if (have && !in.support && !in.systemGesture[0] && !pinch_[0].on && !(thumb_[0].on && thumb_[0].far > kThumbDead)) {
        float f[3], t[3], n[3], to[3];
        axes(in.hand[0], f, t, n);  // en la izquierda n sale por la palma
        sub(in.hand[0].pos[kWrist], in.head, to);
        const float away = std::sqrt(dot(to, to));
        norm(to);
        gone = away > 0.7f || dot(to, in.look) < 0.6f;
        const float ease = looked_ ? 0.15f : 0;  // para deshacerlo hay que apartarla de verdad
        looks = away > 0.12f && away < 0.65f && dot(to, in.look) > 0.87f - ease && dot(n, to) > 0.5f - ease && dot(f, right) > 0.45f - ease;
    }
    awayTime_ = looks ? 0 : awayTime_ + dt;
    lookTime_ = looks ? lookTime_ + dt : 0;
    if (awayTime_ > 0.25f) looked_ = false;
    goneTime_ = gone && in.menu && in.pip && in.pipWrist ? goneTime_ + dt : 0;
    if (goneTime_ > 0.5f) o.closePip = true, goneTime_ = 0;
    if (looked_ || lookTime_ < 0.3f) return;
    looked_ = true;
    if (!in.menu) more_.hit();
    else if (in.pip && !in.pipWrist) o.closePip = true;
}

HandGesturesOutput HandGestures::update(const HandGesturesInput& in) {
    HandGesturesOutput o;
    const float dt = std::clamp(in.dt, 0.0f, 0.1f);
    const float right[3] = {std::cos(in.headYaw), 0, -std::sin(in.headYaw)}, ahead[3] = {-std::sin(in.headYaw), 0, -std::cos(in.headYaw)};
    useWait_ -= dt, backWait_ -= dt, pauseWait_ -= dt;
    // Un toque del pulgar y un pellizco se parecen: un gesto no cuenta por los dos
    const auto use = [&] { if (useWait_ <= 0) use_.hit(), useWait_ = 0.25f; };
    const auto back = [&] { if (backWait_ <= 0) back_.hit(), backWait_ = 0.25f; };
    const auto pause = [&] { if (pauseWait_ <= 0) pause_.hit(), pauseWait_ = 0.6f; };

    if (in.menu != menuWas_) {
        // Se ha abierto o cerrado un menú: lo que esté a medias no es para lo de ahora
        menuWas_ = in.menu;
        for (Pinch& p : pinch_) p.dead = p.on;
        for (Thumb& t : thumb_) t.dead = t.on;
        queue_[0] = queue_[1] = 0;
    }

    HandShape shape[2];
    bool have[2], facing[2] = {false, false};
    float closed[2] = {0, 0};
    for (int h = 0; h < 2; ++h) {
        have[h] = handShape(in.hand[h], shape[h]);
        Pinch& p = pinch_[h];
        if (!have[h]) {
            // Mano perdida: suelta todo, y no cuenta como un toque
            p = Pinch();
            thumb_[h] = Thumb();
            trigger_[h] = false;
            ready_[h] = 0;
            // Sujetando el arma, una mano tapa a la otra a menudo: no la suelta por eso
            if (h == 0 && in.support && (away_ += dt) < kLost) o.grab[h] = grab_[h];
            else grab_[h] = false;
            continue;
        }
        if (h == 0) away_ = 0;
        const TrackedHand& H = in.hand[h];
        float f[3], t[3], n[3], eye[3];
        axes(H, f, t, n);
        sub(in.head, shape[h].pos, eye);
        norm(eye);
        // n sale por el dorso en la derecha y por la palma en la izquierda
        facing[h] = dot(n, eye) * (h ? -1.0f : 1.0f) > 0.65f;
        const float shut = closed[h] = (shape[h].curl[1] + shape[h].curl[2] + shape[h].curl[3]) / 3;
        if (!grab_[h] && shut > 0.68f && !p.on) grab_[h] = true;
        else if (grab_[h] && shut < 0.45f) grab_[h] = false;
        o.grab[h] = grab_[h];
        const float index = shape[h].curl[0];
        if (!grab_[h]) ready_[h] = 0, trigger_[h] = false;
        else if (index < kStraight) ready_[h] += dt, trigger_[h] = false;
        else if (trigger_[h]) trigger_[h] = index > kRelease;
        else if (index > kPull && ready_[h] >= (h ? kReady : kReadyLeft)) trigger_[h] = true;

        const float gap = dist(H.pos[kThumbTip], H.pos[kIndexTip]);
        const bool points = in.pointer && h == 1;  // señalando se pellizca con los demás dedos cerrados
        const bool holds = h == 0 && in.support;
        if (holds) ready_[h] = 0, trigger_[h] = false, p = Pinch();
        if (!holds && !p.on && gap < kPinch && (points ? index < 0.8f : shut < 0.68f && !grab_[h])) {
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
            if (!p.dead && !p.moved && p.time < kTap && !points && !p.laser) h ? use() : in.menu ? back() : void();
            p = Pinch();
            continue;
        }
        if (len > kDead) p.moved = true;
        if (p.dead) continue;
        if (points) {
            o.press = p.laser = true;
        } else if (in.menu && in.map && h == 1) {
            if (len > kDead) for (int k = 0; k < 2; ++k) o.pan[k] = std::clamp(drag[k] / kFull, -1.0f, 1.0f);
        } else if (in.menu) {
            for (int k = 0; k < 2; ++k)
                for (; std::fabs(drag[k] - p.stepped[k]) >= kStep; p.stepped[k] += drag[k] > p.stepped[k] ? kStep : -kStep)
                    drag[k] > p.stepped[k] ? step(k == 0, k == 1) : step(-(k == 0), -(k == 1));
        } else if (len > kDead) {
            const float much = std::min(1.0f, (len - kDead) / (kFull - kDead)) / len;
            if (h == 0 && !in.still) o.move[0] = drag[0] * much, o.move[1] = drag[1] * much, o.run = len > kRun;
            // El centro sigue a la mano si se va lejos: volver un poco ya frena
            const float far = 0.17f;
            if (len > far) for (int k = 0; k < 3; ++k) p.from[k] += d[k] * (1 - far / len);
        }
    }

    // El índice derecho en el Pip-Boy: del reverso de la muñeca a medio antebrazo
    if (in.hand[0].valid) left_ = in.hand[0], leftAge_ = 0;
    else leftAge_ += dt;
    HandShape ls;
    if (have[1] && !in.support && leftAge_ < kLost && handShape(left_, ls)) {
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
        if (!touching_ && touchArmed_ && !in.pointer && best < kTouch && points) touching_ = true, touchArmed_ = touchSpent_ = false, touchTime_ = 0;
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

    // Las dos palmas hacia arriba: levantarlas despega y bajarlas aterriza. Empezado, se perdona más que se tuerzan
    airTime_ += dt;
    bool palms = in.mayFly && !in.menu && !in.still && !in.busy[0] && !in.busy[1] && !in.support && !in.seated && have[0] && have[1] && !pinch_[0].on && !pinch_[1].on;
    for (int h = 0; h < 2 && palms; ++h) {
        float f[3], t[3], n[3];
        axes(in.hand[h], f, t, n);  // n sale por el dorso en la derecha y por la palma en la izquierda
        const float open = (shape[h].curl[0] + shape[h].curl[1] + shape[h].curl[2] + shape[h].curl[3]) / 4;
        palms = open < (palmsUp_ > 0 ? 0.5f : 0.4f) && (h ? -n[1] : n[1]) > (palmsUp_ > 0 ? 0.5f : 0.7f);
    }
    palmsGone_ = palms ? 0 : palmsGone_ + dt;
    if (palmsGone_ > 0.15f) palmsUp_ = 0;
    if (palmsGone_ > 0.3f) palmsSpent_ = false;
    if (palms) {
        bool up = true, down = true;
        for (int h = 0; h < 2; ++h) {
            const float y = in.hand[h].pos[kWrist][1], k = 1 - std::exp(-dt / 1.5f);  // muy poco a poco no cuenta
            if (palmsUp_ < kPalmsUp) palmsLow_[h] = palmsHigh_[h] = y;
            palmsLow_[h] = std::min(y, palmsLow_[h] + (y - palmsLow_[h]) * k), palmsHigh_[h] = std::max(y, palmsHigh_[h] + (y - palmsHigh_[h]) * k);
            up = up && y - palmsLow_[h] > kPalmsMove, down = down && palmsHigh_[h] - y > kPalmsMove;
        }
        palmsUp_ += dt;
        if (!palmsSpent_ && up && !in.flying) o.takeOff = palmsSpent_ = true, airTime_ = 0;
        if (!palmsSpent_ && down && in.flying) o.land = palmsSpent_ = true;
        if (airTime_ < 3) airTop_ = in.hand[1].pos[kWrist][1];
    }

    for (int h = 0; h < 2; ++h) {
        if (have[h] && !touching_ && !(h == 0 && in.support)) thumb(h, in, shape[h], closed[h], dt);
        else thumb_[h] = Thumb();
    }
    lean(in, shape[0], closed[0], have[0] && !touching_, dt, o);
    palm(in, shape[1], have[1] && !touching_, dt, o);
    pistol(in, shape[1], closed[1], have[1] && !touching_, dt, o);
    wristLook(in, have[0], right, dt, o);
    if (in.menuPressed) pause();

    if (in.menu) {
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
    o.use = use_.run(dt), o.back = back_.run(dt), o.jump = jump_.run(dt), o.pause = pause_.run(dt);
    o.reload = reload_.run(dt);
    if (!in.menu || in.vats) o.fire = trigger_[1] && in.armed, o.vats = trigger_[0];
    o.more = more_.run(dt), o.prevTab = prev_.run(dt), o.nextTab = next_.run(dt);
    return o;
}

void HandCalibration::tick(float dt) {
    if (step_ == kOff) return;
    time_ += dt;
    if (busy() && time_ > kLimit) fail();
    if (!busy() && time_ > kShown) *this = HandCalibration();
}

bool HandCalibration::update(const HandGesturesInput& in, HandRest& out) {
    if (!busy() || time_ < kSettle) return false;
    HandShape s[2];
    const auto again = [&] { step_ = kReady, still_ = 0, count_ = 0; return false; };
    if (!handShape(in.hand[0], s[0]) || !handShape(in.hand[1], s[1])) return again();
    const float shut = (s[0].curl[1] + s[0].curl[2] + s[0].curl[3]) / 3, open = (s[1].curl[0] + s[1].curl[1] + s[1].curl[2] + s[1].curl[3]) / 4;
    float f[3], t[3], n[3], now[3];
    axes(in.hand[0], f, t, n);
    fistTilt(t, in.headYaw, now[0], now[1]);
    axes(in.hand[1], f, t, n);
    if (shut < 0.6f || open > 0.36f || std::fabs(f[1]) > 0.65f || !palmRoll(f, t, now[2])) return again();
    // Más torcidas no son de estar quieto: no quedaría hacia dónde inclinarlas
    if (std::hypot(now[0], now[1]) > 1.05f || now[2] < -0.6f || now[2] > 1.1f) return again();
    if (!count_) std::memcpy(from_, now, sizeof from_), sum_[0] = sum_[1] = sum_[2] = 0;
    for (int i = 0; i < 3; ++i)
        if (std::fabs(now[i] - from_[i]) > 0.12f) return again();
    step_ = kHold;
    for (int i = 0; i < 3; ++i) sum_[i] += now[i];
    ++count_;
    if ((still_ += in.dt) < kNeed) return false;
    out.ahead = sum_[0] / float(count_), out.right = sum_[1] / float(count_), out.palm = sum_[2] / float(count_);
    step_ = kDone, time_ = 0;
    return true;
}

}  // namespace f3
