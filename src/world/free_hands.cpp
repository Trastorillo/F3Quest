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
    if (in.menu || in.busy[0] || in.systemGesture[0] || pinch_[0].on) {
        L = Lean();
        return;
    }
    // Un parpadeo de las cámaras no la suelta, y al volver a ver la mano el centro es el mismo
    const bool fist = have && shut > (L.on ? 0.42f : 0.6f) && s.curl[0] > (L.on ? 0.34f : 0.48f);
    if (!fist) {
        if (!L.on || (L.lost += dt) > (have ? 0.1f : 0.35f)) L = Lean();
        if (!L.on || in.still) return;
    } else {
        L.lost = 0;
        float f[3], t[3], n[3];
        axes(in.hand[0], f, t, n);
        const float now[9] = {f[0], t[0], n[0], f[1], t[1], n[1], f[2], t[2], n[2]};
        if (!L.on) {
            L = Lean();
            L.on = true, L.yaw = in.headYaw;
            ++stats.fists[0];
        }
        L.time += dt;
        // Mientras se termina de cerrar, el centro va con la mano
        if (L.time < 0.1f) {
            std::memcpy(L.rest, now, sizeof now), L.yaw = in.headYaw;
            return;
        }
        // Lo girado desde entonces; aparte, lo que ha dado la vuelta con el cuerpo: eso gira también lo que es adelante
        float R[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) R[r * 3 + c] = now[r * 3] * L.rest[c * 3] + now[r * 3 + 1] * L.rest[c * 3 + 1] + now[r * 3 + 2] * L.rest[c * 3 + 2];
        float q[4];  // x, y, z, w
        turnOf(R, q);
        const float l = std::hypot(q[1], q[3]);
        const float ty = l > 1e-4f ? q[1] / l : 0, tw = l > 1e-4f ? q[3] / l : 1, yaw = L.yaw + 2 * std::atan2(ty, tw);
        float v[3] = {q[0] * tw + q[2] * ty, 0, q[2] * tw - q[0] * ty};  // q · giro⁻¹
        const float sine = std::hypot(v[0], v[2]), angle = 2 * std::atan2(sine, l);
        if (sine > 1e-5f) v[0] *= angle / sine, v[2] *= angle / sine;
        // Al inclinarla hacia delante gira alrededor de la izquierda; hacia la derecha, alrededor de adelante
        const float fwd = -(v[0] * std::cos(yaw) - v[2] * std::sin(yaw)), side = -(v[0] * std::sin(yaw) + v[2] * std::cos(yaw));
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
    if (len < kTiltDead) {
        L.run = false;
        return;
    }
    if (in.still) return;
    const float full = y < 0 ? kTiltBack : kTiltFull, much = std::min(1.0f, 0.25f + 0.75f * (len - kTiltDead) / (full - kTiltDead)) / len;
    L.run = y > 0 && len > (L.run ? kTiltWalk : kTiltRun);
    o.move[0] = x * much, o.move[1] = y * much, o.run = L.run;
}

// La derecha, inclinada a los lados: alrededor de hacia donde apunta, así que con el arma no quita la puntería
void HandGestures::roll(const HandGesturesInput& in, const HandShape& s, bool have, float dt, HandGesturesOutput& o) {
    Roll& T = roll_;
    if (in.menu || in.busy[1] || in.systemGesture[1] || pinch_[1].on || (T.on && T.armed != in.armed)) {
        T = Roll();
        return;
    }
    // Sin arma, el puño entero: con el índice estirado se señala o se va a sacar
    const bool shut = have && grab_[1] && (in.armed || s.curl[0] > (T.on ? 0.34f : 0.48f));
    if (!shut) {
        if (!T.on || (T.lost += dt) > (have ? 0.1f : 0.35f)) T = Roll();
        return;
    }
    float f[3], t[3], n[3], up[3], r[3], step[3];
    axes(in.hand[1], f, t, n);
    if (!T.on) T = Roll(), T.on = true, T.armed = in.armed, ++stats.fists[1], std::memcpy(T.pos, in.hand[1].pos[kWrist], sizeof T.pos);
    sub(in.hand[1].pos[kWrist], T.pos, step);
    if (T.lost == 0 && dt > 0 && std::sqrt(dot(step, step)) / dt > kFast) T.still = 0.25f;
    std::memcpy(T.pos, in.hand[1].pos[kWrist], sizeof T.pos);
    T.lost = 0, T.time += dt, T.still -= dt;
    for (int k = 0; k < 3; ++k) up[k] = (k == 1) - f[k] * f[1];
    // Apuntando casi a plomo no hay lados
    if (std::sqrt(dot(up, up)) < 0.4f) return;
    norm(up);
    cross(f, up, r);
    const float now = std::atan2(dot(t, r), dot(t, up));
    if (T.time < 0.12f) {
        T.rest = now, T.at = 0;
        return;
    }
    float d = now - T.rest;
    d = std::atan2(std::sin(d), std::cos(d));
    T.at += (d - T.at) * (1 - std::exp(-dt / 0.045f));
    stats.roll[0] = std::max(stats.roll[0], -T.at), stats.roll[1] = std::max(stats.roll[1], T.at);
    const float dead = in.armed ? kGunDead : kRollDead, full = in.armed ? kGunFull : kRollFull, len = std::fabs(T.at);
    // Quieta, el centro se acomoda poco a poco a como se lleva
    if (len < dead) T.rest += d * (1 - std::exp(-dt / 2.5f));
    if (len < dead || T.still > 0) return;
    const float much = std::min(1.0f, (len - dead) / (full - dead));
    o.turn[0] = (T.at > 0 ? 1.0f : -1.0f) * (0.18f + 0.82f * much * much);
}

// La izquierda abierta y plana, con los dedos hacia delante: bajarla agacha y subirla levanta
void HandGestures::wave(const HandGesturesInput& in, const HandShape& s, bool have, float dt) {
    Wave& W = wave_;
    W.wait -= dt;
    const float open = (s.curl[0] + s.curl[1] + s.curl[2] + s.curl[3]) / 4;
    if (in.menu) W.wait = 0.8f;                                   // al cerrar el Pip-Boy se baja el brazo
    else if (have && open > 0.45f) W.wait = std::max(W.wait, 0.4f);  // y al abrir el puño de andar, a veces también
    int side = 0;
    float y = 0;
    // El aviso del sistema (la palma hacia la cara) no lo impide: con la palma hacia arriba sale siempre
    if (have && !in.menu && !in.still && !in.busy[0] && !pinch_[0].on) {
        float f[3], t[3], n[3];
        axes(in.hand[0], f, t, n);  // n sale por la palma
        y = in.hand[0].pos[kPalm][1];
        // Los dedos, hacia donde caigan mientras no cuelguen: delante del pecho apuntan de lado. Ya empezado, se le perdona más
        const bool on = W.side != 0 && W.time >= kWaveSeen;
        if (open < (on ? 0.36f : 0.22f) && std::fabs(f[1]) < (on ? 0.85f : 0.65f) && std::fabs(n[1]) > (on ? 0.35f : 0.6f)) side = n[1] < 0 ? -1 : 1;
    }
    if (!side && W.side && !in.menu && !in.still && (W.lost += dt) < 0.15f) return;  // un parpadeo no lo corta
    W.lost = 0;
    if (!side || side != W.side) {
        W.side = side, W.time = 0, W.from = y;
        return;
    }
    W.time += dt;
    stats.flat[side > 0] += dt;
    // Desde lo más lejos que ha estado. Ese sitio se va olvidando, y así no cuenta moverla despacio
    if (W.wait > 0 || (y - W.from) * float(side) < 0) W.from = y;  // lo movido durante la espera no cuenta después
    W.from += (y - W.from) * (1 - std::exp(-dt / 0.7f));
    const float off = (y - W.from) * float(side);
    stats.reach[side > 0] = std::max(stats.reach[side > 0], off);
    if (off < kWave || W.time < kWaveSeen) return;
    W.wait = 0.7f, W.from = y, ++stats.waves;
    if (side < 0) { if (!in.crouched) crouch_.hit(); }
    else in.crouched ? crouch_.hit() : jump_.hit();
}

// La derecha abierta y plana, con la palma hacia abajo: una palanca de subir y bajar, con el centro donde se abrió
void HandGestures::hover(const HandGesturesInput& in, const HandShape& s, bool have, float dt, HandGesturesOutput& o) {
    Hover& H = hover_;
    if (!in.canFly || in.menu || in.still || in.busy[1] || in.systemGesture[1] || pinch_[1].on) {
        H = Hover();
        return;
    }
    bool flat = false;
    float y = 0;
    if (have) {
        float f[3], t[3], n[3];
        axes(in.hand[1], f, t, n);  // en la derecha n sale por el dorso
        y = in.hand[1].pos[kPalm][1];
        const float open = (s.curl[0] + s.curl[1] + s.curl[2] + s.curl[3]) / 4;
        // Al levantar o bajar el brazo la muñeca se tuerce: empezado, se le perdona más
        flat = open < (H.on ? 0.36f : 0.22f) && std::fabs(f[1]) < (H.on ? 0.88f : 0.65f) && n[1] > (H.on ? 0.3f : 0.6f);
    }
    if (!flat) {
        // Un parpadeo de las cámaras no corta: sigue como iba
        if (H.on && (H.lost += dt) < (have ? 0.12f : 0.3f)) o.lift = H.lift;
        else H = Hover();
        return;
    }
    if (!H.on) H = Hover(), H.on = true, H.from = y;
    H.lost = 0, H.time += dt;
    if (H.time < kWaveSeen) {
        H.from = y;
        return;
    }
    // En el suelo el centro sigue a la mano poco a poco: despega si se sube con ganas, no por llevarla abierta
    if (!in.flying) H.from = std::min(H.from + (y - H.from) * (1 - std::exp(-dt / 0.7f)), y);
    const float off = y - H.from, dead = in.flying ? kLiftDead : kTakeOff;
    float want = 0;
    if (std::fabs(off) > dead) {
        const float much = std::min(1.0f, (std::fabs(off) - kLiftDead) / (kLiftFull - kLiftDead));
        want = (off > 0 ? 1.0f : -1.0f) * (0.06f + 0.94f * much * much);
    }
    H.lift += (want - H.lift) * (1 - std::exp(-dt / 0.06f));
    if (want == 0 && std::fabs(H.lift) < 0.02f) H.lift = 0;
    o.lift = H.lift;
}

// La mano de pistola: tres dedos cerrados y el índice estirado
void HandGestures::pistol(const HandGesturesInput& in, const HandShape& s, float shut, bool have, float dt, HandGesturesOutput& o) {
    if (!have || in.systemGesture[1]) {
        upTime_ = downTime_ = 0, drawn_ = true, upSeen_ = false;
        return;
    }
    if (shut < 0.45f) upSeen_ = false;
    // Señalar en un menú es la misma mano: al cerrarlo hay que deshacerla para que cuente
    if (in.menu) drawn_ = true, upSeen_ = false, upTime_ = downTime_ = 0;
    else if (shut < 0.45f || s.curl[0] > 0.55f || downTime_ > 0.1f) drawn_ = false;
    if (in.menu || shut < 0.55f || pinch_[1].on) {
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
    upTime_ = up > kThumbUp ? upTime_ + dt : 0;
    downTime_ = up < kThumbDown ? downTime_ + dt : 0;
    if (upTime_ > 0.1f) upSeen_ = true;
    if (!in.armed && !drawn_ && upTime_ > 0.12f) o.draw = drawn_ = true;
    if (in.armed && upSeen_ && downTime_ > 0.25f) o.stow = true, upSeen_ = false;
}

// Mirarse la muñeca como quien mira la hora: el antebrazo cruzado por delante, su dorso hacia la cara y los ojos en él
void HandGestures::wristLook(const HandGesturesInput& in, bool have, const float right[3], float dt, HandGesturesOutput& o) {
    bool looks = false, gone = false;
    if (have && !in.systemGesture[0] && !pinch_[0].on && !(thumb_[0].on && thumb_[0].far > kThumbDead)) {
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
        if (!p.on && gap < kPinch && (points ? index < 0.8f : shut < 0.68f && !grab_[h])) {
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
            if (h == 0) {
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

    for (int h = 0; h < 2; ++h) {
        if (have[h] && !touching_) thumb(h, in, shape[h], closed[h], dt);
        else thumb_[h] = Thumb();
    }
    lean(in, shape[0], closed[0], have[0] && !touching_, dt, o);
    roll(in, shape[1], have[1] && !touching_, dt, o);
    wave(in, shape[0], have[0] && !touching_, dt);
    hover(in, shape[1], have[1] && !touching_, dt, o);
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
    o.use = use_.run(dt), o.back = back_.run(dt), o.jump = jump_.run(dt), o.crouch = crouch_.run(dt), o.pause = pause_.run(dt);
    o.reload = reload_.run(dt);
    if (!in.menu || in.vats) o.fire = trigger_[1] && in.armed, o.vats = trigger_[0];
    o.more = more_.run(dt), o.prevTab = prev_.run(dt), o.nextTab = next_.run(dt);
    return o;
}

}  // namespace f3
