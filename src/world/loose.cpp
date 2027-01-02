#include "world/loose.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {
namespace {

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void cross(const float a[3], const float b[3], float o[3]) {
    const float t[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::memcpy(o, t, sizeof(t));
}
void rotate(const float r[9], const float v[3], float o[3]) {
    const float t[3] = {dot(r, v), dot(r + 3, v), dot(r + 6, v)};
    std::memcpy(o, t, sizeof(t));
}
void unrotate(const float r[9], const float v[3], float o[3]) {
    const float t[3] = {r[0] * v[0] + r[3] * v[1] + r[6] * v[2], r[1] * v[0] + r[4] * v[1] + r[7] * v[2],
                        r[2] * v[0] + r[5] * v[1] + r[8] * v[2]};
    std::memcpy(o, t, sizeof(t));
}
void mul(const float a[9], const float b[9], float o[9]) {
    float t[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) t[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    std::memcpy(o, t, sizeof(t));
}
void transpose(const float a[9], float o[9]) {
    const float t[9] = {a[0], a[3], a[6], a[1], a[4], a[7], a[2], a[5], a[8]};
    std::memcpy(o, t, sizeof(t));
}
void orthonormal(float r[9]) {
    float l = std::sqrt(dot(r, r));
    for (int i = 0; i < 3; ++i) r[i] /= l;
    const float d = dot(r, r + 3);
    for (int i = 0; i < 3; ++i) r[3 + i] -= d * r[i];
    l = std::sqrt(dot(r + 3, r + 3));
    for (int i = 0; i < 3; ++i) r[3 + i] /= l;
    cross(r, r + 3, r + 6);
}
// Gira r el vector de rotación w (mundo)
void turn(float r[9], const float w[3]) {
    const float a = std::sqrt(dot(w, w));
    if (a < 1e-7f) return;
    const float k[3] = {w[0] / a, w[1] / a, w[2] / a}, c = std::cos(a), s = std::sin(a), t = 1 - c;
    const float q[9] = {t * k[0] * k[0] + c,        t * k[0] * k[1] - s * k[2], t * k[0] * k[2] + s * k[1],
                        t * k[0] * k[1] + s * k[2], t * k[1] * k[1] + c,        t * k[1] * k[2] - s * k[0],
                        t * k[0] * k[2] - s * k[1], t * k[1] * k[2] + s * k[0], t * k[2] * k[2] + c};
    mul(q, r, r);
    orthonormal(r);
}
void clampLen(float v[3], float most) {
    const float l = std::sqrt(dot(v, v));
    if (l > most)
        for (int i = 0; i < 3; ++i) v[i] *= most / l;
}
// Punto del triángulo más cercano a p
void closest(const float p[3], const CollisionTri& t, float o[3]) {
    float ab[3], ac[3], ap[3], bp[3], cp[3];
    for (int i = 0; i < 3; ++i) ab[i] = t.b[i] - t.a[i], ac[i] = t.c[i] - t.a[i], ap[i] = p[i] - t.a[i], bp[i] = p[i] - t.b[i], cp[i] = p[i] - t.c[i];
    auto at = [&](float u, float v) { for (int i = 0; i < 3; ++i) o[i] = t.a[i] + ab[i] * u + ac[i] * v; };
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return at(0, 0);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return at(1, 0);
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return at(d1 / (d1 - d3), 0);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return at(0, 1);
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return at(0, d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return at(1 - w, w);
    }
    const float k = va + vb + vc;
    if (std::fabs(k) < 1e-12f) return at(0, 0);
    at(vb / k, vc / k);
}
// ¿El tramo p -> q atraviesa el triángulo? k: en qué parte del tramo
bool crosses(const float p[3], const float q[3], const CollisionTri& t, float& k) {
    float d[3], e1[3], e2[3], h[3], s[3], u[3];
    for (int i = 0; i < 3; ++i) d[i] = q[i] - p[i], e1[i] = t.b[i] - t.a[i], e2[i] = t.c[i] - t.a[i], s[i] = p[i] - t.a[i];
    cross(d, e2, h);
    const float det = dot(e1, h);
    if (std::fabs(det) < 1e-9f) return false;
    const float a = dot(s, h) / det;
    if (a < 0 || a > 1) return false;
    cross(s, e1, u);
    const float b = dot(d, u) / det;
    if (b < 0 || a + b > 1) return false;
    k = dot(e2, u) / det;
    return k >= 0 && k <= 1;
}

constexpr float kSkin = 0.6f;   // los puntos se quedan a esto de la superficie
constexpr float kStep = 1.0f / 240.0f;

}  // namespace

bool LooseBody::create(const NifModel& model, const float m[16], bool fine) {
    const float s = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    if (!(s > 1e-5f)) return false;
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (const NifShape& sh : model.shapes)
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3)
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], sh.positions[i + k] * s), hi[k] = std::max(hi[k], sh.positions[i + k] * s);
    if (lo[0] > hi[0]) return false;
    for (int k = 0; k < 3; ++k) c_[k] = (lo[k] + hi[k]) * 0.5f, half_[k] = std::max(0.5f, (hi[k] - lo[k]) * 0.5f);
    // Los puntos más salientes en 26 direcciones: las esquinas de una caja, la superficie de una pelota
    pts_.clear();
    for (int a = -1; a <= 1; ++a)
        for (int b = -1; b <= 1; ++b)
            for (int c = -1; c <= 1; ++c) {
                if (!a && !b && !c) continue;
                const float l = std::sqrt(float(a * a + b * b + c * c));
                const float d[3] = {a / l, b / l, c / l};
                float best = -1e9f, p[3] = {0, 0, 0};
                for (const NifShape& sh : model.shapes)
                    for (size_t i = 0; i + 2 < sh.positions.size(); i += 3) {
                        const float q[3] = {sh.positions[i] * s - c_[0], sh.positions[i + 1] * s - c_[1], sh.positions[i + 2] * s - c_[2]};
                        const float k = dot(q, d);
                        if (k > best) best = k, std::memcpy(p, q, sizeof(p));
                    }
                bool dup = false;
                for (size_t i = 0; i < pts_.size() && !dup; i += 3)
                    dup = std::fabs(pts_[i] - p[0]) + std::fabs(pts_[i + 1] - p[1]) + std::fabs(pts_[i + 2] - p[2]) < 0.2f;
                if (!dup) pts_.insert(pts_.end(), p, p + 3);
            }
    held_ = pts_.size();
    // Los grandes y desparramados (un esqueleto tirado) se hundirían entre punto y punto: se añade el vértice más alejado de los
    // que ya hay, hasta que ninguno quede a más de kGap
    constexpr float kGap = 9;
    constexpr size_t kMost = 48;
    if (fine && std::max({half_[0], half_[1], half_[2]}) > 30) {
        std::vector<float> all, away;
        for (const NifShape& sh : model.shapes)
            for (size_t i = 0; i + 2 < sh.positions.size(); i += 3)
                for (int k = 0; k < 3; ++k) all.push_back(sh.positions[i + k] * s - c_[k]);
        away.assign(all.size() / 3, 1e18f);
        size_t seen = 0;
        while (true) {
            size_t far = 0;
            for (size_t v = 0; v < away.size(); ++v) {
                for (size_t i = seen; i < pts_.size(); i += 3) {
                    const float d[3] = {all[v * 3] - pts_[i], all[v * 3 + 1] - pts_[i + 1], all[v * 3 + 2] - pts_[i + 2]};
                    away[v] = std::min(away[v], dot(d, d));
                }
                if (away[v] > away[far]) far = v;
            }
            seen = pts_.size();
            if (away[far] < kGap * kGap || seen >= kMost * 3) break;
            pts_.insert(pts_.end(), &all[far * 3], &all[far * 3] + 3);
        }
    }
    radius_ = 0;
    for (size_t i = 0; i < pts_.size(); i += 3) radius_ = std::max(radius_, std::sqrt(dot(&pts_[i], &pts_[i])));
    radius_ = std::max(radius_, 0.5f);
    for (int k = 0; k < 3; ++k) {
        const float a = half_[(k + 1) % 3], b = half_[(k + 2) % 3];
        invI_[k] = 3.0f / (a * a + b * b);  // una caja maciza
    }
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) r_[r * 3 + c] = m[c * 4 + r] / s;
    rotate(r_, c_, x_);
    for (int k = 0; k < 3; ++k) x_[k] += m[12 + k], v_[k] = w_[k] = 0;
    wake();
    return true;
}

void LooseBody::origin(float out[3]) const {
    float o[3];
    rotate(r_, c_, o);
    for (int k = 0; k < 3; ++k) out[k] = x_[k] - o[k];
}

void LooseBody::euler(float out[3]) const {
    // La vuelta de refMatrix (cell.cpp): Rx · Ry · Rz con los ángulos negados
    const float sy = std::clamp(r_[2], -1.0f, 1.0f);
    float x, z;
    const float y = std::asin(sy);
    if (std::fabs(sy) < 0.9999f) x = std::atan2(-r_[5], r_[8]), z = std::atan2(-r_[1], r_[0]);
    else x = 0, z = std::atan2(r_[3], r_[4]);
    out[0] = -x, out[1] = -y, out[2] = -z;
}

float LooseBody::distance(const float p[3]) const {
    float d[3] = {p[0] - x_[0], p[1] - x_[1], p[2] - x_[2]};
    unrotate(r_, d, d);
    for (int k = 0; k < 3; ++k) d[k] = std::max(0.0f, std::fabs(d[k]) - half_[k]);
    return std::sqrt(dot(d, d));
}

float LooseBody::lowest() const {
    float z = 1e9f;
    for (size_t i = 0; i < pts_.size(); i += 3) z = std::min(z, x_[2] + dot(r_ + 6, &pts_[i]));
    return z;
}

void LooseBody::shove(const float dir[2], float speed) {
    wake();
    const float now = v_[0] * dir[0] + v_[1] * dir[1];
    if (now < speed) v_[0] += dir[0] * (speed - now), v_[1] += dir[1] * (speed - now);
}

float LooseBody::speed() const { return std::sqrt(dot(v_, v_)); }

void LooseBody::step(float dt, const GatherFn& gather, const Target* target) {
    if (target) asleep_ = false, still_ = age_ = 0;
    if (asleep_ || !(dt > 0)) return;
    dt = std::min(dt, 0.05f);
    age_ += dt;
    if (target) {
        // Va hacia la mano: la velocidad que lo pone allí en este paso. Al soltarlo la conserva (se lanza)
        float want[3], rt[9], inv[9], d[9];
        rotate(target->rot, c_, want);
        for (int k = 0; k < 3; ++k) want[k] = (want[k] + target->pos[k] - x_[k]) / std::max(dt, 1.0f / 90);
        clampLen(want, kMaxSpeed);
        for (int k = 0; k < 3; ++k) v_[k] += (want[k] - v_[k]) * 0.7f;
        transpose(r_, inv);
        mul(target->rot, inv, d);
        const float tr = std::clamp((d[0] + d[4] + d[8] - 1) * 0.5f, -1.0f, 1.0f), a = std::acos(tr);
        float axis[3] = {d[7] - d[5], d[2] - d[6], d[3] - d[1]};
        const float l = std::sqrt(dot(axis, axis));
        for (int k = 0; k < 3; ++k) rt[k] = l > 1e-5f ? axis[k] / l * a / std::max(dt, 1.0f / 90) : 0;
        clampLen(rt, 25.0f);
        std::memcpy(w_, rt, sizeof(w_));
    }
    const float reach = radius_ + 2 + (std::sqrt(dot(v_, v_)) + kGravity * dt) * dt;
    const float lo[3] = {x_[0] - reach, x_[1] - reach, x_[2] - reach}, hi[3] = {x_[0] + reach, x_[1] + reach, x_[2] + reach};
    std::vector<CollisionTri> tris;
    if (gather) gather(lo, hi, tris);
    const int n = std::max(1, int(std::ceil(dt / kStep)));
    for (int i = 0; i < n; ++i) substep(dt / n, target, tris);
    if (target) return;
    const bool quiet = dot(v_, v_) < 100 && dot(w_, w_) < 1.0f;
    still_ = quiet ? still_ + dt : 0;
    if (still_ > 0.4f || age_ > 15) {
        asleep_ = true;
        for (int k = 0; k < 3; ++k) v_[k] = w_[k] = 0;
    }
}

void LooseBody::substep(float h, const Target* target, const std::vector<CollisionTri>& tris) {
    if (!target) v_[2] -= kGravity * h;
    for (int k = 0; k < 3; ++k) v_[k] *= 1 - 0.1f * h, w_[k] *= 1 - 1.2f * h;
    clampLen(v_, kMaxSpeed);
    clampLen(w_, 30);
    float was[3], rwas[9], move[3], spin[3];
    std::memcpy(was, x_, sizeof(was));
    std::memcpy(rwas, r_, sizeof(rwas));
    for (int k = 0; k < 3; ++k) move[k] = v_[k] * h, spin[k] = w_[k] * h;
    // El centro no atraviesa nada, pase lo que pase con los puntos
    float to[3] = {x_[0] + move[0], x_[1] + move[1], x_[2] + move[2]}, first = 1;
    for (const CollisionTri& t : tris)
        if (float k; crosses(was, to, t, k)) first = std::min(first, std::max(0.0f, k - 0.05f));
    for (int k = 0; k < 3; ++k) x_[k] += move[k] * first;
    turn(r_, spin);

    // Lo que hace falta de cada cara, una vez: su normal hacia el centro del objeto y su caja
    struct Face { const CollisionTri* t; float n[3], lo[3], hi[3]; };
    std::vector<Face> faces;
    const float near = radius_ + kSkin + std::sqrt(dot(move, move));
    for (const CollisionTri& t : tris) {
        Face f;
        f.t = &t;
        bool far = false;
        for (int k = 0; k < 3; ++k) {
            f.lo[k] = std::min({t.a[k], t.b[k], t.c[k]}) - kSkin, f.hi[k] = std::max({t.a[k], t.b[k], t.c[k]}) + kSkin;
            far = far || f.lo[k] > x_[k] + near || f.hi[k] < x_[k] - near;
        }
        if (far) continue;
        float e1[3], e2[3], side[3];
        for (int j = 0; j < 3; ++j) e1[j] = t.b[j] - t.a[j], e2[j] = t.c[j] - t.a[j], side[j] = x_[j] - t.a[j];
        cross(e1, e2, f.n);
        const float l = std::sqrt(dot(f.n, f.n));
        if (l < 1e-6f) continue;
        const float sg = dot(side, f.n) < 0 ? -1.0f : 1.0f;
        for (float& v : f.n) v *= sg / l;
        faces.push_back(f);
    }
    if (faces.empty()) return;

    struct Contact { float r[3], n[3], depth; };
    std::vector<Contact> hits;
    const size_t used = target ? held_ : pts_.size();
    for (size_t i = 0; i < used; i += 3) {
        float a[3], r[3], p[3];
        rotate(rwas, &pts_[i], a);
        rotate(r_, &pts_[i], r);
        for (int k = 0; k < 3; ++k) a[k] += was[k], p[k] = x_[k] + r[k];
        Contact c;
        c.depth = 0;
        float lo[3], hi[3];
        for (int k = 0; k < 3; ++k) lo[k] = std::min({x_[k], a[k], p[k]}), hi[k] = std::max({x_[k], a[k], p[k]});
        for (const Face& f : faces) {
            if (f.lo[0] > hi[0] || f.hi[0] < lo[0] || f.lo[1] > hi[1] || f.hi[1] < lo[1] || f.lo[2] > hi[2] || f.hi[2] < lo[2]) continue;
            const CollisionTri& t = *f.t;
            const float* n = f.n;
            float q[3], depth, k;
            // Al otro lado de la cara (visto desde el centro), o pegado a ella
            if (crosses(x_, p, t, k) || crosses(a, p, t, k)) {
                const float d[3] = {p[0] - t.a[0], p[1] - t.a[1], p[2] - t.a[2]};
                depth = kSkin - dot(d, n);
            } else {
                closest(p, t, q);
                float d[3] = {p[0] - q[0], p[1] - q[1], p[2] - q[2]};
                const float dist = std::sqrt(dot(d, d));
                if (dist >= kSkin || dot(d, n) < 0) continue;
                depth = kSkin - dist;
            }
            if (depth > c.depth) {
                c.depth = depth;
                std::memcpy(c.n, n, sizeof(c.n));
                std::memcpy(c.r, r, sizeof(r));
            }
        }
        if (c.depth > 0) hits.push_back(c);
    }
    if (hits.empty()) return;

    auto invInertia = [&](const float t[3], float o[3]) {
        float l[3];
        unrotate(r_, t, l);
        for (int k = 0; k < 3; ++k) l[k] *= invI_[k];
        rotate(r_, l, o);
    };
    auto massAt = [&](const float r[3], const float n[3]) {
        float rn[3], i[3], b[3];
        cross(r, n, rn);
        invInertia(rn, i);
        cross(i, r, b);
        return 1.0f / (1 + dot(b, n));
    };
    auto velAt = [&](const float r[3], float o[3]) {
        cross(w_, r, o);
        for (int k = 0; k < 3; ++k) o[k] += v_[k];
    };
    auto impulse = [&](const float r[3], const float n[3], float j) {
        float t[3], i[3];
        const float p[3] = {n[0] * j, n[1] * j, n[2] * j};
        cross(r, p, t);
        invInertia(t, i);
        for (int k = 0; k < 3; ++k) v_[k] += p[k], w_[k] += i[k];
    };
    // Rebote: según cómo llega cada punto, una vez
    std::vector<float> bounce(hits.size(), 0.0f), pressed(hits.size(), 0.0f);
    for (size_t i = 0; i < hits.size(); ++i) {
        float u[3];
        velAt(hits[i].r, u);
        const float vn = dot(u, hits[i].n);
        if (!target && vn < -60) bounce[i] = -0.35f * vn;
    }
    for (int it = 0; it < 8; ++it)
        for (size_t i = 0; i < hits.size(); ++i) {
            const Contact& c = hits[i];
            float u[3];
            velAt(c.r, u);
            const float vn = dot(u, c.n);
            const float j = std::max(-pressed[i], (bounce[i] - vn) * massAt(c.r, c.n));
            pressed[i] += j;
            impulse(c.r, c.n, j);
            // Rozamiento
            velAt(c.r, u);
            const float vt = dot(u, c.n);
            float t[3] = {u[0] - c.n[0] * vt, u[1] - c.n[1] * vt, u[2] - c.n[2] * vt};
            const float l = std::sqrt(dot(t, t));
            if (l < 1e-3f) continue;
            for (float& v : t) v /= -l;
            impulse(c.r, t, std::min(l * massAt(c.r, t), 0.5f * std::max(0.0f, j)));
        }
    // Lo que se ha metido, fuera: se corrige el sitio sin tocar la velocidad
    float out[3] = {0, 0, 0};
    for (int it = 0; it < 4; ++it)
        for (const Contact& c : hits) {
            const float left = c.depth - kSkin * 0.5f - dot(out, c.n);
            if (left > 0)
                for (int k = 0; k < 3; ++k) out[k] += c.n[k] * left * 0.5f;
        }
    clampLen(out, 4.0f);
    // Tampoco esto atraviesa nada (una rendija entre dos caras)
    const float back[3] = {x_[0] + out[0], x_[1] + out[1], x_[2] + out[2]};
    for (const CollisionTri& t : tris)
        if (float k; crosses(x_, back, t, k)) return;
    std::memcpy(x_, back, sizeof(x_));
    // Rueda, pero no para siempre
    if (!target)
        for (float& w : w_) w *= 1 - std::min(1.0f, 2.5f * h);
}

// ---------------------------------------------------------------- lo que lleva la mano

bool LooseObjects::grabbable(uint32_t ref) const {
    const NifModel* model = nullptr;
    const float* m = nullptr;
    return ref && place && place(ref, model, m) && model && model->looseMass > 0;
}

uint32_t LooseObjects::nearest(const std::vector<uint32_t>& refs, const Hand& hand) const {
    uint32_t pick = 0;
    float best = kReach;
    for (uint32_t id : refs) {
        const NifModel* model = nullptr;
        const float* m = nullptr;
        if (!hand.valid || !place(id, model, m) || !model || !(model->looseMass > 0)) continue;
        const float d[3] = {m[12] - hand.pos[0], m[13] - hand.pos[1], m[14] - hand.pos[2]};
        if (dot(d, d) > 100 * 100) continue;
        LooseBody b;
        if (!b.create(*model, m)) continue;
        if (const float at = b.distance(hand.pos); at < best) best = at, pick = id;
    }
    return pick;
}

bool LooseObjects::add(uint32_t ref) {
    if (auto it = bodies_.find(ref); it != bodies_.end()) {
        it->second.body.wake();
        return true;
    }
    const NifModel* model = nullptr;
    const float* m = nullptr;
    if (!place || !place(ref, model, m) || !model || !(model->looseMass > 0)) return false;
    Item it;
    if (!it.body.create(*model, m, true)) return false;
    it.body.origin(it.home);
    it.body.euler(it.homeRot);
    it.fromZ = it.home[2];
    if (unsolid) unsolid(ref);
    resting_.erase(ref);
    bodies_.emplace(ref, std::move(it));
    return true;
}

void LooseObjects::dropAbove(uint32_t ref, const std::vector<uint32_t>& refs) {
    const LooseBody& b = bodies_[ref].body;
    for (uint32_t id : refs) {
        const NifModel* model = nullptr;
        const float* m = nullptr;
        if (id == ref || bodies_.count(id) || !place(id, model, m) || !model || !(model->looseMass > 0)) continue;
        LooseBody n;
        if (!n.create(*model, m) || n.center()[2] <= b.center()[2]) continue;
        const float d[3] = {n.center()[0] - b.center()[0], n.center()[1] - b.center()[1], n.center()[2] - b.center()[2]};
        if (std::sqrt(dot(d, d)) < n.radius() + b.radius()) add(id);
    }
}

bool LooseObjects::push(uint32_t ref, const float dir[2], float speed) {
    const NifModel* model = nullptr;
    const float* m = nullptr;
    if (!ref || ref == held_[0] || ref == held_[1] || !pushable || !pushable(ref) || !place(ref, model, m) || !model ||
        !(model->looseMass > 0) || model->heaviest > kHeaviest)
        return false;
    const bool fresh = !bodies_.count(ref);
    if (!add(ref)) return false;
    Item& it = bodies_[ref];
    if (fresh) {
        float o[3];
        it.body.origin(o);
        Push& p = pushes_.try_emplace(ref, Push{{o[0], o[1], o[2]}, 0}).first->second;
        if (std::hypot(o[0] - p.from[0], o[1] - p.from[1]) > 40) std::memcpy(p.from, o, sizeof o), p.times = 0;
        ++p.times;
        if (nearby) dropAbove(ref, nearby());
    }
    it.pushed = true;
    it.body.shove(dir, speed);
    return true;
}

void LooseObjects::walk(float dt, const float from[3], const float pos[3], float dx, float dy) {
    if (!touching || !solid || !(dt > 0)) return;
    const auto stubborn = [&](uint32_t ref) { const auto p = pushes_.find(ref); return p != pushes_.end() && p->second.times >= 3; };
    for (auto it = resting_.begin(); it != resting_.end();) {
        const NifModel* model = nullptr;
        const float* m = nullptr;
        if (bodies_.count(*it) || !place(*it, model, m)) { it = resting_.erase(it); continue; }
        const bool tough = stubborn(*it);
        if (!solid(*it, pos, CollisionWorld::kRadius + (tough ? 40.0f : 1.0f))) { ++it; continue; }
        if (tough) pushes_.erase(*it);
        it = resting_.erase(it);
    }
    const float want = std::sqrt(dx * dx + dy * dy);
    if (want < 1e-3f) { heldFor_ = 0, pace_ = 1; return; }
    const float dir[2] = {dx / want, dy / want}, speed = std::clamp(want / dt, 120.0f, 260.0f);
    // Lo que ya va empujado sigue por delante mientras se ande contra ello
    for (auto& [ref, it] : bodies_) {
        if (!it.pushed || ref == held_[0] || ref == held_[1] || stubborn(ref)) continue;
        const float p[3] = {pos[0] + dir[0] * 6, pos[1] + dir[1] * 6,
                            std::clamp(it.body.center()[2], pos[2] + CollisionWorld::kStepHeight, pos[2] + CollisionWorld::kHeight)};
        if (it.body.distance(p) < CollisionWorld::kRadius) it.body.shove(dir, speed);
    }
    const float got = (pos[0] - from[0]) * dir[0] + (pos[1] - from[1]) * dir[1];
    pace_ += (got / want - pace_) * std::min(1.0f, dt / 0.1f);  // en un rincón tiembla: un fotograma avanza y otro retrocede
    std::vector<uint32_t> hit;
    if (pace_ < 0.5f) {  // solo lo de delante: lo que roza de lado queda justo a un radio
        const float ahead[3] = {pos[0] + dir[0] * 6, pos[1] + dir[1] * 6, pos[2]};
        touching(ahead, CollisionWorld::kRadius - 2, hit);
    }
    heldFor_ = hit.empty() ? std::max(0.0f, heldFor_ - dt) : heldFor_ + dt;
    if (hit.empty() || heldFor_ < kHold) return;
    heldFor_ = 0;
    for (uint32_t ref : hit) push(ref, dir, speed);
}

bool LooseObjects::grab(uint32_t ref, const Hand& hand, const std::vector<uint32_t>& around, int side) {
    if (!hand.valid || held_[side] || !add(ref)) return false;
    const bool passed = held_[1 - side] == ref;  // de una mano a la otra: ni se suelta ni se vuelve a coger
    if (passed) held_[1 - side] = 0;
    held_[side] = ref;
    bodies_[ref].arrived = bodies_[ref].pushed = false;
    const LooseBody& b = bodies_[ref].body;
    // Si la mano lo toca, se queda como está en ella; si se ha cogido de lejos, viene a la palma
    float inv[9], o[3];
    transpose(hand.rot, inv);
    mul(inv, b.rot(), relRot_[side]);
    if (b.distance(hand.pos) < kReach) {
        b.origin(o);
        for (int k = 0; k < 3; ++k) o[k] -= hand.pos[k];
        unrotate(hand.rot, o, relPos_[side]);
    } else {
        b.origin(o);
        for (int k = 0; k < 3; ++k) o[k] -= b.center()[k];
        unrotate(hand.rot, o, relPos_[side]);
    }
    if (passed) return true;
    dropAbove(ref, around);
    if (onGrab) onGrab(ref, true);
    return true;
}

void LooseObjects::release(int side) {
    const uint32_t ref = held_[side];
    if (!ref) return;
    held_[side] = 0;
    if (auto it = bodies_.find(ref); it != bodies_.end()) {
        float o[3];
        it->second.body.origin(o);
        it->second.fromZ = o[2];
    }
    if (onGrab) onGrab(ref, false);
}

void LooseObjects::clear() {
    held_[0] = held_[1] = 0;  // sin avisar: puede ser otra partida
    bodies_.clear();
    pushes_.clear();
    resting_.clear();
    heldFor_ = 0, pace_ = 1;
}

void LooseObjects::update(float dt, const Hand& right, float floor, const Hand* left) {
    static const Hand kNone;
    for (auto it = bodies_.begin(); it != bodies_.end();) {
        const uint32_t ref = it->first;
        LooseBody& b = it->second.body;
        const int side = ref == held_[0] ? 0 : ref == held_[1] ? 1 : -1;
        const Hand& hand = side == 1 ? (left ? *left : kNone) : right;
        const NifModel* model = nullptr;
        const float* m = nullptr;
        if (!place(ref, model, m)) {  // recogido, desactivado o de otra celda
            if (side >= 0) release(side);
            it = bodies_.erase(it);
            continue;
        }
        if (side >= 0 && hand.valid) {
            LooseBody::Target t;
            mul(hand.rot, relRot_[side], t.rot);
            rotate(hand.rot, relPos_[side], t.pos);
            for (int k = 0; k < 3; ++k) t.pos[k] += hand.pos[k];
            t.pos[2] = std::max(t.pos[2], floor + b.radius());
            b.step(dt, it->second.arrived ? gather : LooseBody::GatherFn(), &t);
            float o[3];
            b.origin(o);
            const float d[3] = {t.pos[0] - o[0], t.pos[1] - o[1], t.pos[2] - o[2]};
            const float gap = std::sqrt(dot(d, d));
            if (gap < 5) it->second.arrived = true;
            else if (gap > kLetGo && it->second.arrived) release(side);  // atascado detrás de algo
        } else if (side < 0) {
            b.step(dt, gather);
        }
        float pos[3], rot[3];
        b.origin(pos);
        b.euler(rot);
        if (side < 0 && pos[2] < std::min(it->second.fromZ, it->second.home[2]) - 3000) {
            // Se ha caído del mundo: vuelve a donde estaba
            if (move) move(ref, it->second.home, it->second.homeRot);
            if (onRest) onRest(ref, it->second.home, it->second.homeRot);
            resting_.insert(ref);
            it = bodies_.erase(it);
            continue;
        }
        if (move) move(ref, pos, rot);
        if (side < 0 && b.asleep()) {
            if (onRest) onRest(ref, pos, rot);
            resting_.insert(ref);
            it = bodies_.erase(it);
            continue;
        }
        ++it;
    }
}

}  // namespace f3
