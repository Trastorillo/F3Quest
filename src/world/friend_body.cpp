#include "world/friend_body.h"

#include <cmath>
#include <cstring>

namespace f3 {
namespace {

void mul(const float a[9], const float b[9], float out[9]) {
    float m[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    std::memcpy(out, m, sizeof m);
}

// Gira un hueso y todo lo que cuelga de él alrededor de su sitio
void turn(const NifModel& skel, std::vector<NifXform>& world, int bone, const float r[9]) {
    std::vector<bool> under(world.size());
    under[size_t(bone)] = true;
    float at[3];
    std::memcpy(at, world[size_t(bone)].t, sizeof at);
    for (size_t i = 0; i < world.size(); ++i) {
        for (int p = int(i); p >= 0 && !under[i]; p = skel.nodes[size_t(p)].parent) under[i] = p == bone;
        if (!under[i]) continue;
        NifXform& x = world[i];
        const float d[3] = {x.t[0] - at[0], x.t[1] - at[1], x.t[2] - at[2]};
        for (int k = 0; k < 3; ++k) x.t[k] = at[k] + r[k * 3] * d[0] + r[k * 3 + 1] * d[1] + r[k * 3 + 2] * d[2];
        mul(r, x.r, x.r);
    }
}

}  // namespace

f3net::Pose friendPoseOf(const BodyPoseInput& in, const float headRot[9], uint32_t place, bool onGround) {
    f3net::Pose p;
    p.place = place;
    std::memcpy(p.eye, in.eye, sizeof p.eye);
    p.headYaw = in.headYaw;
    f3net::quatOf(headRot, p.head);
    p.feetZ = in.feetZ;
    p.scale = in.scale > 0 ? in.scale : 1;
    for (int h = 0; h < 2; ++h) {
        p.hand[h] = in.hand[h];
        if (!in.hand[h]) continue;
        std::memcpy(p.handPos[h], in.handPos[h], sizeof p.handPos[h]);
        f3net::quatOf(in.handRot[h], p.handRot[h]);
        p.index[h] = in.index[h], p.grip[h] = in.grip[h], p.thumb[h] = in.thumb[h];
        f3net::Fingers& f = p.fingers[h];
        f.real = in.real[h];
        if (f.real) std::memcpy(f.dir, in.realDir[h], sizeof f.dir), std::memcpy(f.hinge, in.realHinge[h], sizeof f.hinge);
    }
    std::memcpy(p.aim, in.aim, sizeof p.aim);
    std::memcpy(p.vel, in.vel, sizeof p.vel);
    p.run = in.run;
    p.armed = in.weaponDrawn;
    p.onGround = onGround && !in.air;
    p.flying = in.air;
    return p;
}

BodyPoseInput bodyInputOf(const f3net::Pose& p) {
    BodyPoseInput in;
    std::memcpy(in.eye, p.eye, sizeof in.eye);
    in.headYaw = p.headYaw;
    in.feetZ = p.feetZ;
    in.scale = p.scale;
    for (int h = 0; h < 2; ++h) {
        in.hand[h] = p.hand[h];
        std::memcpy(in.handPos[h], p.handPos[h], sizeof in.handPos[h]);
        f3net::matrixOf(p.handRot[h], in.handRot[h]);
        in.index[h] = p.index[h], in.grip[h] = p.grip[h], in.thumb[h] = p.thumb[h];
        const f3net::Fingers& f = p.fingers[h];
        in.real[h] = p.hand[h] && f.real;
        if (in.real[h]) std::memcpy(in.realDir[h], f.dir, sizeof f.dir), std::memcpy(in.realHinge[h], f.hinge, sizeof f.hinge);
    }
    std::memcpy(in.aim, p.aim, sizeof in.aim);
    std::memcpy(in.vel, p.vel, sizeof in.vel);
    in.run = p.run;
    in.air = p.flying;  // las piernas cuelgan
    in.weaponDrawn = p.armed && !p.seated;
    in.seated = p.seated, in.seatYaw = p.seatYaw;
    std::memcpy(in.seatPos, p.seatPos, sizeof in.seatPos);
    return in;
}

void poseFriendHead(const PlayerBody& b, const BodyPoseState& st, const f3net::Pose& p, std::vector<NifXform>& world) {
    if (b.head < 0 || size_t(b.head) >= world.size()) return;
    // De la cabeza mirando al frente del cuerpo (así la deja la animación de estar quieto) a la de las gafas
    float h[9];
    f3net::matrixOf(p.head, h);
    // Ejes de las gafas (X derecha, Y arriba, -Z adelante) -> derecha, adelante y arriba
    const float look[9] = {h[0], -h[2], h[1], h[3], -h[5], h[4], h[6], -h[8], h[7]};
    const float c = std::cos(st.yaw), s = std::sin(st.yaw);
    const float backT[9] = {c, s, 0, -s, c, 0, 0, 0, 1};
    float delta[9], part[9], rest[9];
    mul(look, backT, delta);
    // El cuello se lleva una parte
    float q[4];
    f3net::quatOf(delta, q);
    if (q[3] < 0) for (float& v : q) v = -v;
    const float half = std::acos(std::fmin(1.0f, q[3])), k = 0.35f, sn = std::sin(half);
    const int neck = b.rig.skeleton->nodes[size_t(b.head)].parent;
    if (neck >= 0 && sn > 1e-4f) {
        float n[4];
        for (int i = 0; i < 3; ++i) n[i] = q[i] / sn * std::sin(half * k);
        n[3] = std::cos(half * k);
        f3net::matrixOf(n, part);
        turn(*b.rig.skeleton, world, neck, part);
        for (int i = 0; i < 3; ++i) n[i] = q[i] / sn * std::sin(half * (1 - k));
        n[3] = std::cos(half * (1 - k));
        f3net::matrixOf(n, rest);
        turn(*b.rig.skeleton, world, b.head, rest);
    } else {
        turn(*b.rig.skeleton, world, b.head, delta);
    }
}

static void reseat(f3net::Pose& p, const Vertibird& there, const Vertibird& here, const VertibirdSeat& from, const VertibirdSeat& to);

void seatFriend(f3net::Pose& p, const Vertibird& here, int seat) {
    if (!p.ride.on || p.ride.seat == f3net::Ride::kNone || seat < 0 || seat >= int(std::size(kVertibirdSeats))) return;
    Vertibird there;
    std::memcpy(there.pos, p.ride.pos, sizeof there.pos), there.yaw = p.ride.yaw, there.tilt = p.ride.tilt;
    there.bank = here.bank;  // es el mismo aparato: lo que se ladea no viene en el mensaje
    reseat(p, there, here, kVertibirdSeats[p.ride.seat == f3net::Ride::kPilot ? 0 : 1], kVertibirdSeats[seat]);
}

void moveSeat(f3net::Pose& p, const Vertibird& craft, int from, int to) {
    reseat(p, craft, craft, kVertibirdSeats[from], kVertibirdSeats[to]);
    p.seated = false;
}

static void reseat(f3net::Pose& p, const Vertibird& there, const Vertibird& here, const VertibirdSeat& from, const VertibirdSeat& to) {
    float a[3], b[3];
    there.toWorld(from.eye, a), here.toWorld(to.eye, b);
    const float yaw = std::remainder(here.yaw + to.turn - there.yaw - from.turn, 6.2831853f), c = std::cos(yaw), s = std::sin(yaw);
    const float r[9] = {c, -s, 0, s, c, 0, 0, 0, 1};
    const auto move = [&](float* q) {
        const float d[3] = {q[0] - a[0], q[1] - a[1], q[2] - a[2]};
        q[0] = b[0] + c * d[0] - s * d[1], q[1] = b[1] + s * d[0] + c * d[1], q[2] = b[2] + d[2];
    };
    const auto turned = [&](float* q) {
        float m[9];
        f3net::matrixOf(q, m), mul(r, m, m), f3net::quatOf(m, q);
    };
    move(p.eye), turned(p.head), p.headYaw += yaw;
    for (int h = 0; h < 2; ++h) if (p.hand[h]) move(p.handPos[h]), turned(p.handRot[h]);
    p.vel[0] = p.vel[1] = p.run = 0, p.onGround = true, p.flying = false;
    p.seated = true, p.seatYaw = here.yaw + to.turn;
    here.toWorld(to.floor, p.seatPos), p.feetZ = p.seatPos[2];
}

bool stepAside(const std::function<bool(float[3], float, float, float&, float)>& move, const float from[3], float to[3]) {
    float most = 30;  // con menos no merece la pena
    bool found = false;
    for (int i = 0; i < 8; ++i) {
        const float a = float(i) * 0.7853982f, dx = std::cos(a) * 10, dy = std::sin(a) * 10;
        float p[3] = {from[0], from[1], from[2]}, vz = 0;
        bool ground = true;
        for (int k = 0; k < 9 && ground; ++k) ground = move(p, dx, dy, vz, 1.0f / 72);
        const float d = std::hypot(p[0] - from[0], p[1] - from[1]);
        if (!ground || std::fabs(p[2] - from[2]) > 40 || d <= most) continue;
        most = d, found = true;
        std::memcpy(to, p, sizeof p);
    }
    return found;
}

}  // namespace f3
