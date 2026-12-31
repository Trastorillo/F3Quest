#include "net/pose_track.h"

#include <algorithm>
#include <cmath>

namespace f3net {
namespace {

float mix(float a, float b, float k) { return a + (b - a) * k; }

void slerp(const float a[4], const float b[4], float k, float out[4]) {
    float d = 0, n = 0;
    for (int i = 0; i < 4; ++i) d += a[i] * b[i];
    const float s = d < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < 4; ++i) out[i] = mix(a[i], s * b[i], k), n += out[i] * out[i];
    n = std::sqrt(n);
    for (int i = 0; i < 4; ++i) out[i] = n > 1e-4f ? out[i] / n : b[i];
}

// De una dirección a otra
void swing(const float a[3], const float b[3], float k, float out[3]) {
    float v[3], n = 0;
    for (int i = 0; i < 3; ++i) v[i] = mix(a[i], b[i], k), n += v[i] * v[i];
    n = std::sqrt(n);
    for (int i = 0; i < 3; ++i) out[i] = n > 1e-3f ? v[i] / n : b[i];
}
Fingers blend(const Fingers& a, const Fingers& b, float k) {
    if (!a.real || !b.real) return k < 0.5f ? a : b;
    Fingers o = b;
    for (int f = 0; f < 5; ++f)
        for (int s = 0; s < 3; ++s) swing(a.dir[f][s], b.dir[f][s], k, o.dir[f][s]), swing(a.hinge[f][s], b.hinge[f][s], k, o.hinge[f][s]);
    return o;
}

float distance(const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

}  // namespace

Pose blend(const Pose& a, const Pose& b, float k, double gap) {
    if (a.place != b.place || distance(a.eye, b.eye) > PoseTrack::jump(gap)) return k < 1 ? a : b;  // puerta: no cruza la sala
    Pose o = k < 0.5f ? a : b;
    for (int i = 0; i < 3; ++i) o.eye[i] = mix(a.eye[i], b.eye[i], k), o.aim[i] = mix(a.aim[i], b.aim[i], k);
    o.headYaw = a.headYaw + std::remainder(b.headYaw - a.headYaw, 6.2831853f) * k;
    slerp(a.head, b.head, k, o.head);
    o.feetZ = mix(a.feetZ, b.feetZ, k);
    o.scale = mix(a.scale, b.scale, k);
    for (int i = 0; i < 2; ++i) o.vel[i] = mix(a.vel[i], b.vel[i], k);
    o.run = mix(a.run, b.run, k);
    for (int h = 0; h < 2; ++h) {
        if (!a.hand[h] || !b.hand[h]) continue;
        for (int i = 0; i < 3; ++i) o.handPos[h][i] = mix(a.handPos[h][i], b.handPos[h][i], k);
        slerp(a.handRot[h], b.handRot[h], k, o.handRot[h]);
        o.index[h] = mix(a.index[h], b.index[h], k);
        o.grip[h] = mix(a.grip[h], b.grip[h], k);
        o.thumb[h] = mix(a.thumb[h], b.thumb[h], k);
        o.fingers[h] = blend(a.fingers[h], b.fingers[h], k);
    }
    return o;
}

void PoseTrack::clear() { *this = PoseTrack(); }

bool PoseTrack::add(uint32_t seq, const Pose& p, double now) {
    if (!any_) base_ = p.time;
    const double t = double(int32_t(p.time - base_)) / 1000;  // sin problema cuando el contador da la vuelta
    // Tras un corte largo el otro puede haber parado su reloj (gafas en reposo): se empieza de cero
    if (any_ && now - last_ > kLost) samples_.clear(), fingers_.clear(), rides_.clear(), radio_ = {}, offset_ = now - t;
    if (any_ && (seq == newest_ || (!samples_.empty() && int32_t(seq - samples_.front().seq) <= 0))) return false;
    auto it = samples_.end();
    while (it != samples_.begin() && int32_t(std::prev(it)->seq - seq) > 0) --it;
    if (it != samples_.begin() && std::prev(it)->seq == seq) return false;
    if ((it != samples_.begin() && std::prev(it)->t >= t) || (it != samples_.end() && it->t <= t)) return false;
    if (!any_) offset_ = now - t, first_ = newest_ = seq;
    any_ = true;
    // El retraso menor visto es el de la red en calma. Sube muy despacio, por si los relojes no van igual
    offset_ = std::min(offset_ + 0.002 * std::max(0.0, now - last_) * (last_ > 0), now - t);
    last_ = std::max(last_, now);
    if (int32_t(seq - newest_) > 0) newest_ = seq;
    if (int32_t(seq - first_) < 0) first_ = seq;
    ++received_;
    samples_.insert(it, Sample{seq, t, p});
    while (samples_.size() > 32) samples_.pop_front();
    return true;
}

void PoseTrack::addFingers(uint32_t time, const Fingers f[2]) {
    if (!any_) return;
    const double t = double(int32_t(time - base_)) / 1000;
    if (std::fabs(t - samples_.back().t) > kLost) return;           // de antes de un corte, o un reloj que no es el suyo
    if (!fingers_.empty() && t <= fingers_.back().t) return;         // llega tarde: ya hay otros
    fingers_.push_back({t, {f[0], f[1]}});
    while (fingers_.size() > 16) fingers_.pop_front();
}

void PoseTrack::addRide(uint32_t time, const Ride& r) {
    if (!any_) return;
    const double t = double(int32_t(time - base_)) / 1000;
    if (std::fabs(t - samples_.back().t) > kLost || (!rides_.empty() && t <= rides_.back().t)) return;
    rides_.push_back({t, r});
    while (rides_.size() > 32) rides_.pop_front();
}

// Nunca más allá de la última postura, que las dos cosas van juntas
void PoseTrack::rideAt(double t, Pose& out) const {
    out.ride = {};
    if (rides_.empty()) return;
    t = std::min(t, samples_.back().t);
    if (t - rides_.back().t > kRide) return;
    size_t i = 0;
    while (i < rides_.size() && rides_[i].t < t) ++i;
    if (i == rides_.size()) { out.ride = rides_.back().r; return; }
    if (!i) { if (rides_[0].t - t < kRide) out.ride = rides_[0].r; return; }
    const Trip &a = rides_[i - 1], &b = rides_[i];
    const float k = float((t - a.t) / (b.t - a.t));
    out.ride = b.r;
    if (distance(a.r.pos, b.r.pos) > jump(b.t - a.t)) { if (k < 1) out.ride = a.r; return; }
    for (int q = 0; q < 3; ++q) out.ride.pos[q] = mix(a.r.pos[q], b.r.pos[q], k);
    out.ride.yaw = a.r.yaw + std::remainder(b.r.yaw - a.r.yaw, 6.2831853f) * k;
    out.ride.power = mix(a.r.power, b.r.power, k), out.ride.tilt = mix(a.r.tilt, b.r.tilt, k);
}

void PoseTrack::fingersAt(double t, Pose& out) const {
    out.fingers[0].real = out.fingers[1].real = false;
    if (fingers_.empty()) return;
    size_t i = 0;
    while (i < fingers_.size() && fingers_[i].t < t) ++i;
    if (i == fingers_.size()) {
        if (t - fingers_.back().t > kFingers) return;
        for (int h = 0; h < 2; ++h) out.fingers[h] = fingers_.back().f[h];
    } else {
        const Touch &b = fingers_[i], &a = i ? fingers_[i - 1] : b;
        if (b.t - t > kFingers) return;
        // Con un hueco largo entre los dos, los nuevos empiezan cuando llegan
        const float k = b.t - a.t > kFingers || b.t <= a.t ? 1.0f : float((t - a.t) / (b.t - a.t));
        for (int h = 0; h < 2; ++h) out.fingers[h] = blend(a.f[h], b.f[h], k);
    }
    for (int h = 0; h < 2; ++h) out.fingers[h].real = out.fingers[h].real && out.hand[h];
}

bool PoseTrack::at(double now, Pose& out) const {
    if (samples_.empty() || silence(now) > kGone) return false;
    const double t = now - offset_ - kDelay;
    const Trip* last = rides_.empty() ? nullptr : &rides_.back();
    if (!last || last->r.seat == Ride::kNone || t <= last->t || t - last->t > kRide) return poseAt(t, out);
    // En el Vertibird, y lo último de él aún no ha llegado: los dos como estaban, y juntos siguen un momento por donde iban
    poseAt(last->t, out);
    if (rides_.size() < 2 || !last->r.flying) return true;
    const Trip& before = rides_[rides_.size() - 2];
    if (distance(before.r.pos, last->r.pos) > jump(last->t - before.t)) return true;
    const double ahead = std::min(t - last->t, kAhead) / (last->t - before.t);
    for (int i = 0; i < 3; ++i) {
        const float d = float((last->r.pos[i] - before.r.pos[i]) * ahead);
        out.ride.pos[i] += d, out.eye[i] += d;
        for (auto& h : out.handPos) h[i] += d;
    }
    out.feetZ += float((last->r.pos[2] - before.r.pos[2]) * ahead);
    return true;
}

bool PoseTrack::poseAt(double t, Pose& out) const {
    struct Hands { const PoseTrack& me; double t; Pose& out; ~Hands() { me.fingersAt(t, out), me.rideAt(t, out), out.radio = me.radio_; } } hands{*this, t, out};  // se salga por donde se salga
    const Sample& last = samples_.back();
    if (t >= last.t) {
        out = last.p;
        // Un hueco: sigue andando un momento, y luego se para
        const double ahead = std::min(t - last.t, kAhead);
        for (int i = 0; i < 2; ++i) {
            const float d = float(last.p.vel[i] * ahead);
            out.eye[i] += d;
            for (auto& h : out.handPos) h[i] += d;
        }
        if (t - last.t > kAhead) out.vel[0] = out.vel[1] = 0;
        return true;
    }
    size_t i = samples_.size() - 1;
    while (i > 0 && samples_[i - 1].t > t) --i;
    if (i == 0) {
        out = samples_[0].p;
        return true;
    }
    const Sample &a = samples_[i - 1], &b = samples_[i];
    out = blend(a.p, b.p, float((t - a.t) / (b.t - a.t)), b.t - a.t);
    return true;
}

}  // namespace f3net
