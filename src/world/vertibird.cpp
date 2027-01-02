#include "world/vertibird.h"

#include <utility>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <cstring>
#include <string_view>

#include "world/relief.h"

namespace f3 {
namespace {

constexpr float kPi = 3.14159265f;
constexpr const char* kSeatPose = "meshes\\characters\\_male\\idleanims\\dlc03vertibirdleftpilotidlea.kf";

// Un punto de debajo del aparato, y a qué altura del suelo queda esa parte
struct Under { float x, y, clear; };
constexpr Under kUnder[] = {
    {0, -430, 60},  {-90, -330, 0}, {90, -330, 0},  {-140, -220, 0}, {0, -220, 0},   {140, -220, 0},  {-140, -100, 0}, {0, -100, 0},   {140, -100, 0},
    {-90, 20, 0},   {90, 20, 0},    {0, 60, 0},     {0, 180, 0},     {0, 300, 110},  {0, 430, 150},
    {-368, -149, 130}, {368, -149, 130}, {-368, -360, 390}, {368, -360, 390}, {-368, 70, 390}, {368, 70, 390}, {-590, -149, 390}, {590, -149, 390}, {-250, -149, 200}, {250, -149, 200},
};
constexpr Under kWheels[] = {{0, -370, 0}, {150, -147, 0}, {-208, -139, 0}, {5, 182, 0}};
constexpr float kTop = 400;     // lo alto del casco: lo que quede por encima no estorba para bajar

float toward(float v, float to, float step) { return v < to ? std::min(v + step, to) : std::max(v - step, to); }

}  // namespace

void Vertibird::matrix(float m[16]) const {
    const float a = yaw + kPi, c = std::cos(a), s = std::sin(a);
    const float p = kNose * tilt, cp = std::cos(p), sp = std::sin(p), cb = std::cos(bank), sb = std::sin(bank);
    const float in[3][3] = {{cb, sp * sb, -cp * sb}, {0, cp, sp}, {sb, -sp * cb, cp * cb}};  // por columnas
    float off[3];
    for (int k = 0; k < 3; ++k) off[k] = kLean[k] - (in[0][k] * kLean[0] + in[1][k] * kLean[1] + in[2][k] * kLean[2]);
    const auto put = [&](float* o, const float* v, float w) { o[0] = c * v[0] - s * v[1], o[1] = s * v[0] + c * v[1], o[2] = v[2], o[3] = w; };
    for (int i = 0; i < 3; ++i) put(m + 4 * i, in[i], 0);
    put(m + 12, off, 1);
    for (int k = 0; k < 3; ++k) m[12 + k] += pos[k];
}

void Vertibird::toWorld(const float p[3], float out[3]) const {
    float m[16];
    matrix(m);
    for (int k = 0; k < 3; ++k) out[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
}

void Vertibird::lean(float turn, float ahead, float across, float dt) {
    // Parado en el aire se ladea poco; en marcha, como en una curva
    const float t = std::clamp(turn / kTurn, -1.0f, 1.0f), fast = std::clamp(ahead / kSpeed, 0.0f, 1.0f);
    // De lado, solo si va despacio y sin girar: en una curva lo que queda de la marcha de antes la ladearía hacia fuera
    const float want = t * (0.05f + 0.15f * fast) - 0.10f * std::clamp(across / kSide, -1.0f, 1.0f) * (1 - std::fabs(t)) * (1 - fast) * (1 - fast);
    bank += (want - bank) * (1 - std::exp(-1.8f * dt));
}

bool Vertibird::floorAt(float x, float y, float z, const VertibirdWorld& w, float& floor, float* ceiling) const {
    Vertibird at = *this;
    at.pos[0] = x, at.pos[1] = y, at.pos[2] = z, at.tilt = at.bank = 0;
    bool any = false;
    floor = -1e9f;
    if (ceiling) *ceiling = 1e9f;
    for (const Under& u : kUnder) {
        const float local[3] = {u.x, u.y, 0};
        float p[3], h;
        at.toWorld(local, p);
        if (!w.ground(p[0], p[1], z + kTop, z - 30000, h)) {
            if (&u == &kUnder[4]) return false;  // ni suelo bajo el centro: fuera del mapa
            continue;
        }
        any = true;
        if (float water; w.water && w.water(p[0], p[1], z + kTop, water)) h = std::max(h, water + 40);
        floor = std::max(floor, h - u.clear);
    }
    // Por arriba, un rayo desde el lomo y otro desde cada hélice
    if (ceiling)
        for (const float x0 : {0.0f, 368.0f, -368.0f}) {
            const float local[3] = {x0, -149, x0 == 0 ? 330.0f : 430.0f}, up[3] = {0, 0, 1};
            float p[3];
            at.toWorld(local, p);
            if (const float hit = w.ray(p, up, 600); hit >= 0) *ceiling = std::min(*ceiling, z + hit - 50);
        }
    return any;
}

bool Vertibird::landable(const VertibirdWorld& w, float x, float y, float z, float& rest) const {
    Vertibird at = *this;
    at.pos[0] = x, at.pos[1] = y, at.pos[2] = z, at.tilt = at.bank = 0;
    if (w.walked && !w.walked(x, y)) return false;
    float lo = 1e9f, hi = -1e9f;
    for (const Under& u : kWheels) {
        const float local[3] = {u.x, u.y, 0};
        float p[3], h, water;
        at.toWorld(local, p);
        if (!w.ground(p[0], p[1], z + 120, z - 400, h)) return false;
        if (w.water && w.water(p[0], p[1], h + 200, water) && water > h + 10) return false;
        lo = std::min(lo, h), hi = std::max(hi, h);
    }
    float floor;
    // Las ruedas no se doblan: en una cuesta fuerte quedaría una en el aire. Y nada que levante el casco
    if (hi - lo > 80 || !floorAt(x, y, z, w, floor) || floor > hi + 55) return false;
    rest = hi - 0.4f * (hi - lo);
    return true;
}

bool ParkedVertibird::near(uint32_t where, const float at[3]) const {
    return world && where == world && std::hypot(pos[0] - at[0], pos[1] - at[1]) < kNear;
}
bool ParkedVertibird::sane() const {
    bool ok = std::isfinite(yaw) && std::fabs(yaw) < 100;
    for (float x : pos) ok = ok && std::isfinite(x) && std::fabs(x) < 1e6f;
    return ok;
}
ParkedVertibird VertibirdFleet::at(int i) const {
    if (i < 0 || i >= kCount) return {};
    if (i == 0 || moved[i].world) return moved[i];
    ParkedVertibird p;
    p.world = kWasteland, p.yaw = kVertibirdSpots[i - 1].yaw;
    std::memcpy(p.pos, kVertibirdSpots[i - 1].pos, sizeof p.pos);
    return p;
}
void VertibirdFleet::leave(int i, uint32_t world, const float pos[3], float yaw) {
    if (i < 0 || i >= kCount) return;
    if (const ParkedVertibird p = at(i); p.world == world && p.yaw == yaw && !std::memcmp(p.pos, pos, sizeof p.pos)) return;
    moved[i].world = world, moved[i].yaw = yaw;
    std::memcpy(moved[i].pos, pos, sizeof moved[i].pos);
}
int VertibirdFleet::nearest(uint32_t world, const float from[3], float reach, int except) const {
    int best = -1;
    for (int i = 0; i < kCount; ++i) {
        const ParkedVertibird p = at(i);
        const float far = std::hypot(p.pos[0] - from[0], p.pos[1] - from[1]);
        if (i != except && p.world && p.world == world && far < reach) best = i, reach = far;
    }
    return best;
}

void Vertibird::park(const ParkedVertibird& p) {
    *this = Vertibird();
    here = true, yaw = p.yaw;
    std::memcpy(pos, p.pos, sizeof pos);
}

bool Vertibird::call(const float at[3], float facing, const VertibirdWorld& w) {
    Vertibird v;
    float best = 1e9f;
    for (const float far : {760.0f, 950.0f, 1250.0f, 1600.0f})
        for (int k = 0; k < 16; ++k) {
            // Delante primero, y luego hacia los lados
            const float off = float((k + 1) / 2) * (k & 1 ? 1.0f : -1.0f) * kPi / 8;
            const float a = facing + off, x = at[0] - std::sin(a) * far, y = at[1] + std::cos(a) * far;
            if (!w.ready(x, y)) continue;
            Vertibird t;
            t.yaw = a + kPi / 2;
            float ground, rest;
            if (!w.ground(x, y, at[2] + 400, at[2] - 900, ground)) continue;
            const float score = far + std::fabs(off) * 300 + std::fabs(ground - at[2]);
            if (score >= best || !t.landable(w, x, y, ground, rest)) continue;
            // Sin nada encima ni a los lados: que las hélices quepan
            const float mid[3] = {x, y, rest + 250};
            bool clear = true;
            for (int d = 0; d < 8 && clear; ++d) {
                const float dir[3] = {std::cos(float(d) * kPi / 4), std::sin(float(d) * kPi / 4), 0};
                const float hit = w.ray(mid, dir, 680);
                clear = hit < 0 || hit > 660;
            }
            const float up[3] = {0, 0, 1}, sky = w.ray(mid, up, 3000);
            if (!clear || sky >= 0) continue;
            best = score;
            v = t, v.here = true;
            v.pos[0] = x, v.pos[1] = y, v.pos[2] = rest;
        }
    if (!v.here) return false;
    *this = v;
    return true;
}

bool Vertibird::within(const float feet[3], const float dir[2]) const {
    if (!here || flying || aboard) return false;
    const float mid[3] = {0, -180, 0};
    float c[3];
    toWorld(mid, c);
    const float dx = c[0] - feet[0], dy = c[1] - feet[1], far = std::hypot(dx, dy);
    return far < kReach && std::fabs(feet[2] - pos[2]) < 150 && dx * dir[0] + dy * dir[1] > 0.7f * far;
}

bool Vertibird::exitSpot(const VertibirdWorld& w, float out[3], bool right) const {
    // A la izquierda del piloto, que es por donde se sienta; si no, donde quepa
    constexpr float kSpots[][2] = {{270, -330}, {270, -40}, {-290, -330}, {-290, -40}, {230, 180}, {-230, 180}, {0, -580}, {0, 560}};
    for (const auto& s : kSpots) {
        const float local[3] = {right ? -s[0] : s[0], s[1], 0}, mid[3] = {0, s[1] < -400 || s[1] > 400 ? 0 : s[1], 90};
        float p[3], from[3], h;
        toWorld(local, p), toWorld(mid, from);
        if (w.gap && w.gap(p[0], p[1], nullptr) < 0) continue;  // fuera del mapa, no
        if (!w.ground(p[0], p[1], pos[2] + 110, pos[2] - 160, h)) continue;
        if (float water; w.water && w.water(p[0], p[1], h + 200, water) && water > h + 60) continue;
        float dir[3] = {p[0] - from[0], p[1] - from[1], 0};
        const float far = std::hypot(dir[0], dir[1]);
        dir[0] /= far, dir[1] /= far;
        from[2] = std::max(from[2], h + 60);
        if (const float hit = w.ray(from, dir, far + 40); hit >= 0) continue;
        out[0] = p[0], out[1] = p[1], out[2] = h;
        return true;
    }
    return false;
}

void Vertibird::collide(float feet[3]) const {
    if (!here || aboard || flying || feet[2] > pos[2] + 330 || feet[2] < pos[2] - 130) return;
    const float a = yaw + kPi, c = std::cos(a), s = std::sin(a);
    const float dx = feet[0] - pos[0], dy = feet[1] - pos[1];
    float x = c * dx + s * dy, y = -s * dx + c * dy;
    // El casco es una línea del morro a la cola, más ancha por el vientre
    const float at = std::clamp(y, -310.0f, 130.0f);
    const float wide = 20 + (at < -220 ? 140.0f : at < 0 ? 165.0f : 165 - 70 * at / 130), far = std::hypot(x, y - at);
    if (far >= wide) return;
    if (far < 1) x = wide;
    else x *= wide / far, y = at + (y - at) * wide / far;
    feet[0] = pos[0] + c * x - s * y, feet[1] = pos[1] + s * x + c * y;
}

void Vertibird::follow(const float where[3], float facing, bool inAir, float props, float engines, float dt, int who) {
    if (std::exchange(led_, who) != who && here) {
        for (int k = 0; k < 3; ++k) slip_[k] = pos[k] - where[k];
        slipYaw_ = std::remainder(yaw - facing, 2 * kPi);
        if (std::hypot(slip_[0], slip_[1], slip_[2]) > 1500) slip_[0] = slip_[1] = slip_[2] = slipYaw_ = 0;
    }
    const float keep = std::exp(-dt * 2.5f);
    for (float& v : slip_) v *= keep;
    slipYaw_ *= keep;
    const float at[3] = {where[0] + slip_[0], where[1] + slip_[1], where[2] + slip_[2]}, heading = facing + slipYaw_;
    // Por si le toca llevarlo a este: sigue a lo que iba
    if (here && dt > 0) {
        const float ease = std::min(1.0f, dt * 6);
        const bool jumped = std::hypot(at[0] - pos[0], at[1] - pos[1]) > 300;
        for (int k = 0; k < 3; ++k) vel[k] += ((jumped ? 0 : (at[k] - pos[k]) / dt) - vel[k]) * ease;
        turning += ((jumped ? 0 : std::remainder(heading - yaw, 2 * kPi) / dt) - turning) * ease;
    }
    // Lo que se ladea no viene en el mensaje: sale de cómo se mueve
    if (const float d[2] = {at[0] - pos[0], at[1] - pos[1]}; here && inAir && dt > 0 && std::hypot(d[0], d[1]) < 300) {
        const float fx = -std::sin(heading), fy = std::cos(heading);
        lean(std::remainder(heading - yaw, 2 * kPi) / dt, (d[0] * fx + d[1] * fy) / dt, (d[0] * fy - d[1] * fx) / dt, dt);
    } else {
        lean(0, 0, 0, dt);
    }
    here = true, flying = inAir;
    std::memcpy(pos, at, sizeof pos);
    yaw = heading, power = props, tilt = engines;
    spin = std::fmod(spin + power * power * 38 * dt, 2 * kPi);
}

// Al llegar al borde del mapa coge los mandos hasta que vuelve a mirar hacia dentro. true: los lleva él
bool Vertibird::comeBack(VertibirdInput& in, const VertibirdWorld& w) {
    if (!w.gap) return false;
    float back[2];
    const float gap = w.gap(pos[0], pos[1], back), out = -(vel[0] * back[0] + vel[1] * back[1]);
    const float off = std::remainder(std::atan2(-back[0], back[1]) - yaw, 2 * kPi);
    // Gira a tiempo de no alejarse del último suelo: a toda marcha, a unos 15 metros antes del borde ya ha empezado
    if (homing == 0 && (gap < 0 || (out > 60 && gap < 0.9f * out))) homing = std::fabs(off) > 2.6f && std::fabs(turning) > 0.1f ? (turning > 0 ? 1.0f : -1.0f) : off >= 0 ? 1.0f : -1.0f;
    if (homing == 0) return false;
    if (std::fabs(off) < 0.3f && gap > 150 && out < -150) return homing = 0, false;
    const float left = std::fabs(off) > 2.6f ? 1.0f : std::clamp(std::fabs(off) * 1.8f, 0.0f, 1.0f);
    in.turn = -left * (std::fabs(off) > 2.6f ? homing : off > 0 ? 1.0f : -1.0f);
    in.forward = std::fabs(off) < 1.2f ? 1.0f : 0.45f, in.side = 0, in.lift = std::max(in.lift, 0.0f);
    return true;
}

Vertibird::Note Vertibird::update(const VertibirdInput& pilot, float dt, const VertibirdWorld& w) {
    VertibirdInput in = pilot;
    led_ = -1;
    if (!here || dt <= 0) return Note::kNone;
    power = toward(power, aboard ? 1.0f : 0.0f, dt / (aboard ? 3.5f : 6.0f));
    spin = std::fmod(spin + power * power * 38 * dt, 2 * kPi);
    if (!flying) {
        vel[0] = vel[1] = vel[2] = turning = homing = 0;
        tilt = toward(tilt, 0, 0.6f * dt);
        lean(0, 0, 0, dt);
        if (!aboard || in.lift < 0.3f || power < kReadyPower) return Note::kNone;
        flying = true;
        return Note::kTookOff;
    }
    Note note = comeBack(in, w) ? Note::kBorder : Note::kNone;
    // Girar, con su inercia. Contra una pared, la cola tampoco pasa: se prueba y se deshace
    turning += (-in.turn * kTurn - turning) * std::min(1.0f, 2.5f * dt);
    float floor, ceiling;
    const float yawWas = yaw;
    yaw = std::remainder(yaw + turning * dt, 2 * kPi);
    if (!floorAt(pos[0], pos[1], pos[2], w, floor) || floor > pos[2] + 60) yaw = yawWas, turning = 0;
    // La marcha gira en buena parte con él: si no, en las curvas derrapa
    if (const float a = 0.75f * std::remainder(yaw - yawWas, 2 * kPi); a != 0) {
        const float c = std::cos(a), s = std::sin(a), x = vel[0];
        vel[0] = c * x - s * vel[1], vel[1] = s * x + c * vel[1];
    }
    // Hacia dónde: acelera despacio y frena algo más deprisa
    const float fx = -std::sin(yaw), fy = std::cos(yaw), rx = fy, ry = -fx;
    const float ahead = in.forward * (in.forward > 0 ? kSpeed : kBack), across = in.side * kSide;
    float want[2] = {fx * ahead + rx * across, fy * ahead + ry * across};
    // Lo que tiene delante, según hacia dónde va: frena a tiempo
    float speed = std::hypot(vel[0], vel[1]);
    float go[3] = {speed > 20 ? vel[0] / speed : want[0], speed > 20 ? vel[1] / speed : want[1], 0};
    const float gone = std::hypot(go[0], go[1]);
    float most = 1e9f;
    if (gone > 1e-3f) {
        go[0] /= gone, go[1] /= gone;
        const float along = std::fabs(go[0] * fx + go[1] * fy), beside = std::fabs(go[0] * rx + go[1] * ry);
        const float body = along * 480 + beside * 620, look = body + 1100;
        const float side[2] = {-go[1], go[0]}, wide = along * 590 + beside * 420;
        for (const float at : {0.0f, 0.5f, -0.5f, 1.0f, -1.0f})
            for (const float up : {130.0f, 330.0f}) {
                if (std::fabs(at) > 0.4f && up < 200) continue;  // por debajo de las alas no hay nada
                const float from[3] = {pos[0] + side[0] * wide * at, pos[1] + side[1] * wide * at, pos[2] + up};
                const float hit = w.ray(from, go, look);
                if (hit >= 0) most = std::min(most, std::sqrt(2 * 700 * std::max(0.0f, hit - body - 20)));
            }
        // El terreno que sube: se pasa por encima solo, y si no da tiempo, más despacio
        for (const float t : {0.35f, 0.7f, 1.1f, 1.6f}) {
            const float reach = body * 0.8f + speed * t;
            float h;
            if (!w.ready(pos[0] + go[0] * reach, pos[1] + go[1] * reach) || !w.ground(pos[0] + go[0] * reach, pos[1] + go[1] * reach, pos[2] + 1500, pos[2] - 30000, h)) {
                most = std::min(most, std::sqrt(2 * 700 * std::max(0.0f, speed * t - 100)));
                continue;
            }
            const float need = h + 130 - pos[2];
            if (need > 0 && speed > 20) most = std::min(most, std::max(150.0f, speed * t * kLift / need)), vel[2] = std::max(vel[2], std::min(kLift, need / t));
        }
        if (most < 40) note = Note::kBlocked;
    }
    const float rate = (std::hypot(want[0], want[1]) < speed ? 520.0f : 420.0f) * dt;
    const float dx = want[0] - vel[0], dy = want[1] - vel[1], d = std::hypot(dx, dy);
    if (d > 0) vel[0] += dx * std::min(1.0f, rate / d), vel[1] += dy * std::min(1.0f, rate / d);
    speed = std::hypot(vel[0], vel[1]);
    if (speed > most) vel[0] *= most / speed, vel[1] *= most / speed, speed = most;
    vel[2] = toward(vel[2], in.lift * kLift, 420 * dt);
    // Un paso. Donde no hay sitio, se queda
    const float to[2] = {pos[0] + vel[0] * dt, pos[1] + vel[1] * dt};
    if (w.ready(to[0], to[1]) && floorAt(to[0], to[1], pos[2], w, floor) && floor <= pos[2] + 60) pos[0] = to[0], pos[1] = to[1];
    else vel[0] = vel[1] = 0, note = Note::kBlocked;
    if (!floorAt(pos[0], pos[1], pos[2], w, floor, &ceiling)) floor = pos[2], ceiling = 1e9f;
    if (vel[2] > 0 && pos[2] + vel[2] * dt > std::min(ceiling, floor + kCeiling)) vel[2] = 0;
    pos[2] += vel[2] * dt;
    // Cerca del suelo baja más despacio
    if (vel[2] < 0) vel[2] = std::max(vel[2], -std::max(70.0f, 1.3f * (pos[2] - floor)));
    if (pos[2] <= floor + 3) {
        float rest;
        if (in.lift < -0.2f && speed < 160) {
            if (landable(w, pos[0], pos[1], pos[2], rest)) {
                pos[2] = rest;
                flying = false;
                vel[0] = vel[1] = vel[2] = turning = 0;
                return Note::kLanded;
            }
            note = Note::kNoRoom;
        }
        pos[2] += std::min(floor + 3 - pos[2], 500 * dt), vel[2] = std::max(vel[2], 0.0f);
    }
    // Los motores se echan hacia donde va
    const float along = (vel[0] * fx + vel[1] * fy) / kSpeed;
    tilt += (0.95f * along - tilt) * std::min(1.0f, 1.5f * dt);
    lean(turning, along * kSpeed, vel[0] * rx + vel[1] * ry, dt);
    return note;
}

// ---------------------------------------------------------------- las piezas

namespace {

int addPiece(CellScene& sc, NifModel&& m, const std::string& key) {
    const auto texture = [&](std::string path) {
        path = BsaArchive::normalize(path);
        if (path.rfind("textures\\", 0) != 0) path = "textures\\" + path;
        const auto it = std::find(sc.textures.begin(), sc.textures.end(), path);
        if (it != sc.textures.end()) return int(it - sc.textures.begin());
        sc.textures.push_back(path);
        return int(sc.textures.size()) - 1;
    };
    std::vector<int> st;
    for (const NifShape& s : m.shapes) {
        if (!s.glow.empty()) texture(s.glow);
        if (!s.relief.empty()) texture(s.relief);
        st.push_back(s.diffuse.empty() ? -1 : texture(s.diffuse));
    }
    m.fx.reset();
    Placement p{};
    p.model = int(sc.models.size());
    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
    p.ghost = true;
    p.hidden = true;
    sc.models.push_back(std::move(m)), sc.modelKeys.push_back(key), sc.shapeTexture.push_back(std::move(st));
    sc.fxTexture.emplace_back(), sc.modelRig.push_back(-1);
    sc.placements.push_back(p);
    return int(sc.placements.size()) - 1;
}

NifModel only(const NifModel& all, const char* name, bool inverted = false) {
    NifModel m = all;
    m.shapes.erase(std::remove_if(m.shapes.begin(), m.shapes.end(), [&](const NifShape& s) {
        bool in = false;
        for (std::string_view n = name; !n.empty();) {
            const size_t bar = n.find('|');
            in = in || s.name.compare(0, std::min(bar, n.size()), n.substr(0, bar)) == 0;
            n = bar == n.npos ? std::string_view() : n.substr(bar + 1);
        }
        return in == inverted;
    }), m.shapes.end());
    return m;
}

const NifNode* nodeOf(const NifModel& m, const char* name) {
    for (const NifNode& n : m.nodes)
        if (n.name == name) return &n;
    return nullptr;
}

void moveShape(NifShape& s, const NifXform& x) {
    for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
        float o[3];
        x.apply(&s.positions[v], o), std::memcpy(&s.positions[v], o, sizeof o);
        if (v + 2 < s.normals.size()) x.applyDir(&s.normals[v], o), std::memcpy(&s.normals[v], o, sizeof o);
    }
}

// ---- La parte de delante de la cabina. La del juego tiene por ventana una rendija entre el salpicadero y el techo, y desde el asiento casi
// no se ve por dónde se va. Se quita todo lo que hay por delante del arco de los pilotos y por encima del salpicadero, este baja un
// poco, y en su lugar van unas costillas del mismo metal. Medidas en las de la cabina

constexpr float kArch = -109.5f, kSill = -70, kWallSill = -78, kDrop = 8;  // el arco; el borde del salpicadero y el de las paredes

struct Corner { float p[3], n[3], uv[2], tan[4] = {127, 0, 0, 127}, color[4] = {255, 255, 255, 255}; };

Corner between(const Corner& a, const Corner& b, float k) {
    Corner o;
    for (int i = 0; i < 3; ++i) o.p[i] = a.p[i] + (b.p[i] - a.p[i]) * k, o.n[i] = a.n[i] + (b.n[i] - a.n[i]) * k;
    for (int i = 0; i < 2; ++i) o.uv[i] = a.uv[i] + (b.uv[i] - a.uv[i]) * k;
    for (int i = 0; i < 4; ++i) o.color[i] = a.color[i] + (b.color[i] - a.color[i]) * k, o.tan[i] = i == 3 ? a.tan[i] : a.tan[i] + (b.tan[i] - a.tan[i]) * k;
    return o;
}

// Parte un polígono por el plano p[axis] = at
void split(const std::vector<Corner>& in, int axis, float at, std::vector<Corner>& below, std::vector<Corner>& above) {
    below.clear(), above.clear();
    for (size_t i = 0; i < in.size(); ++i) {
        const Corner &a = in[i], &b = in[(i + 1) % in.size()];
        const float da = a.p[axis] - at, db = b.p[axis] - at;
        if (da <= 0) below.push_back(a);
        if (da >= 0) above.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
            const Corner m = between(a, b, da / (da - db));
            below.push_back(m), above.push_back(m);
        }
    }
}


void rebuild(NifShape& s, const std::vector<std::vector<Corner>>& polygons) {
    const bool tan = !s.tangents.empty(), color = !s.colors.empty();
    s.positions.clear(), s.normals.clear(), s.uvs.clear(), s.indices.clear(), s.tangents.clear(), s.colors.clear();
    for (const auto& g : polygons) {
        const size_t first = s.positions.size() / 3;
        for (const Corner& c : g) {
            s.positions.insert(s.positions.end(), c.p, c.p + 3), s.normals.insert(s.normals.end(), c.n, c.n + 3), s.uvs.insert(s.uvs.end(), c.uv, c.uv + 2);
            for (int k = 0; k < 4 && tan; ++k) s.tangents.push_back(int8_t(std::lround(c.tan[k])));
            for (int k = 0; k < 4 && color; ++k) s.colors.push_back(uint8_t(std::lround(c.color[k])));
        }
        for (size_t k = 1; k + 1 < g.size(); ++k) for (const size_t v : {first, first + k, first + k + 1}) s.indices.push_back(uint16_t(v));
    }
}

// Una costilla de sección cuadrada que pasa por esos puntos. La textura, un trozo de la viga gris del arco
void rib(std::vector<std::vector<Corner>>& out, const std::vector<std::array<float, 3>>& at, float half) {
    for (size_t i = 0; i + 1 < at.size(); ++i) {
        float f[3], len = 0;
        for (size_t k = 0; k < 3; ++k) f[k] = at[i + 1][k] - at[i][k], len += f[k] * f[k];
        len = std::sqrt(len);
        for (float& x : f) x /= len;
        // Dos lados cualesquiera, a escuadra con la costilla
        const float ref[3] = {std::fabs(f[0]) > 0.8f ? 0.0f : 1.0f, std::fabs(f[0]) > 0.8f ? 1.0f : 0.0f, 0};
        float u[3] = {f[1] * ref[2] - f[2] * ref[1], f[2] * ref[0] - f[0] * ref[2], f[0] * ref[1] - f[1] * ref[0]};
        const float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        for (float& x : u) x /= ul;
        const float w[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]};
        const float more = half * 0.6f;  // los tramos se meten uno en otro: sin huecos en los codos
        for (int side = 0; side < 4; ++side) {
            const float *n = side % 2 ? w : u, *e = side % 2 ? u : w, sign = side < 2 ? 1.0f : -1.0f;
            std::vector<Corner> g;
            for (const auto& [along, across] : {std::pair<int, float>{0, -1.0f}, {0, 1.0f}, {1, 1.0f}, {1, -1.0f}}) {
                Corner c;
                for (size_t k = 0; k < 3; ++k) {
                    c.p[k] = at[i + size_t(along)][k] + f[k] * (along ? more : -more) + n[k] * sign * half + e[k] * across * half;
                    c.n[k] = n[k] * sign;
                }
                c.uv[0] = 0.875f + 0.03f * across, c.uv[1] = 0.55f + (along ? std::min(0.35f, len * 0.004f) : 0.0f);
                g.push_back(c);
            }
            // Que mire hacia fuera
            const float *a = g[0].p, *b = g[1].p, *d = g[2].p;
            const float x[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, y[3] = {d[0] - a[0], d[1] - a[1], d[2] - a[2]};
            const float face = (x[1] * y[2] - x[2] * y[1]) * g[0].n[0] + (x[2] * y[0] - x[0] * y[2]) * g[0].n[1] + (x[0] * y[1] - x[1] * y[0]) * g[0].n[2];
            if (face < 0) std::reverse(g.begin(), g.end());
            out.push_back(std::move(g));
        }
    }
}

// Los dos óvalos de las paredes, entre los de delante y los de atrás, traen su marco y un panel en medio. El panel se quita y queda una
// ventana, con el canto de la pared alrededor. Del marco, el borde de dentro: y, z, para el lado +X
constexpr float kPane[][2] = {{-60.4f, -47.2f}, {-60.4f, -18.6f}, {-59.4f, -10.7f}, {-56.4f, -3.3f}, {-51.1f, 1.9f}, {-44.1f, 4.8f}, {-36.4f, 4.8f}, {-29.4f, 1.9f}, {-24.2f, -3.3f}, {-21.1f, -10.8f},
                              {-20.1f, -18.6f}, {-20.1f, -47.2f}, {-21.1f, -55.0f}, {-24.2f, -62.4f}, {-29.4f, -67.6f}, {-36.4f, -70.5f}, {-44.1f, -70.5f}, {-51.1f, -67.6f}, {-56.4f, -62.4f}, {-59.4f, -55.0f}};
constexpr float kPaneIn = 147.4f, kPaneOut = 156;  // entre qué dos planos va el canto
constexpr float kCream[2] = {0.78f, 0.70f};        // un trozo liso de la chapa clara de las paredes, en su textura

bool inPane(const std::vector<Corner>& g) {
    return std::all_of(g.begin(), g.end(), [](const Corner& c) {
        if (std::fabs(c.p[0]) < kPaneIn - 0.3f) return false;
        bool in = false;
        constexpr size_t n = std::size(kPane);
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            const float *a = kPane[i], *b = kPane[j];
            if (std::hypot(c.p[1] - a[0], c.p[2] - a[1]) < 0.6f) return true;  // en el mismo borde
            if ((a[1] > c.p[2]) != (b[1] > c.p[2]) && c.p[1] < (b[0] - a[0]) * (c.p[2] - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
        }
        return in;
    });
}

// Un polígono plano, que se ve desde el lado al que apunta n
void plate(std::vector<std::vector<Corner>>& out, std::vector<Corner> g, std::array<float, 3> n) {
    const float *a = g[0].p, *b = g[1].p, *d = g[2].p;
    const float x[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, y[3] = {d[0] - a[0], d[1] - a[1], d[2] - a[2]};
    const float face = (x[1] * y[2] - x[2] * y[1]) * n[0] + (x[2] * y[0] - x[0] * y[2]) * n[1] + (x[0] * y[1] - x[1] * y[0]) * n[2];
    for (Corner& c : g) std::copy(n.begin(), n.end(), c.n);
    if (face < 0) std::reverse(g.begin(), g.end());
    out.push_back(std::move(g));
}

void openCockpit(NifModel& cabin) {
    const auto soft = [](float a, float b, float x) { x = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return x * x * (3 - 2 * x); };
    for (size_t si = 0; si < cabin.shapes.size(); ++si) {
        NifShape& s = cabin.shapes[si];
        const size_t nv = s.positions.size() / 3;
        if (s.normals.size() != nv * 3 || s.uvs.size() != nv * 2 || (!s.tangents.empty() && s.tangents.size() != nv * 4) || (!s.colors.empty() && s.colors.size() != nv * 4)) continue;
        for (size_t v = 0; v + 2 < s.positions.size(); v += 3) s.positions[v + 2] -= kDrop * soft(-109, -128, s.positions[v + 1]) * soft(-112, -76, s.positions[v + 2]);
        std::vector<std::vector<Corner>> keep;
        std::vector<Corner> low, high, front, back;
        for (size_t i = 0; i + 2 < s.indices.size(); i += 3) {
            std::vector<Corner> g(3);
            float mid[3] = {0, 0, 0};
            for (size_t k = 0; k < 3; ++k) {
                const size_t v = s.indices[i + k];
                std::memcpy(g[k].p, &s.positions[v * 3], sizeof g[k].p), std::memcpy(g[k].n, &s.normals[v * 3], sizeof g[k].n), std::memcpy(g[k].uv, &s.uvs[v * 2], sizeof g[k].uv);
                for (size_t q = 0; q < 4; ++q) {
                    if (!s.tangents.empty()) g[k].tan[q] = s.tangents[v * 4 + q];
                    if (!s.colors.empty()) g[k].color[q] = s.colors[v * 4 + q];
                }
                for (int q = 0; q < 3; ++q) mid[q] += g[k].p[q] / 3;
            }
            if (!si && inPane(g)) continue;
            if (g[0].p[1] > kArch && g[1].p[1] > kArch && g[2].p[1] > kArch) { keep.push_back(g); continue; }
            split(g, 2, si ? kSill : kWallSill, low, high);
            if (low.size() > 2) keep.push_back(low);
            if (high.size() < 3) continue;
            split(high, 1, kArch, front, back);
            if (back.size() > 2) keep.push_back(back);
        }
        if (si == 0) {
            const auto cream = [](float x, float y, float z, float u, float v) { return Corner{{x, y, z}, {0, 0, 0}, {kCream[0] + u, kCream[1] + v}}; };
            for (const float side : {1.0f, -1.0f})
                for (size_t i = 0; i < std::size(kPane); ++i) {  // el canto de cada ventana
                    const float *a = kPane[i], *b = kPane[(i + 1) % std::size(kPane)];
                    const float ny = -(a[0] + b[0]) / 2 - 40.3f, nz = -(a[1] + b[1]) / 2 - 32.9f, l = std::hypot(ny, nz * 0.5f);
                    plate(keep, {cream(side * kPaneIn, a[0], a[1], 0, 0), cream(side * kPaneIn, b[0], b[1], 0.01f, 0), cream(side * kPaneOut, b[0], b[1], 0.01f, 0.02f), cream(side * kPaneOut, a[0], a[1], 0, 0.02f)},
                          {0, ny / l, nz * 0.5f / l});
                }
            // La repisa, que no llegaba al arco: entre ella y la pared se veía el suelo
            for (const float side : {1.0f, -1.0f})
                plate(keep, {cream(side * 87, kArch, kWallSill - 0.4f, 0, 0), cream(side * 91, kArch, kWallSill - 0.4f, 0.003f, 0), cream(side * 105, -124, kWallSill - 0.4f, 0.012f, 0.01f), cream(side * 112, -140, kWallSill - 0.4f, 0.015f, 0.02f), cream(side * 87, -145, kWallSill - 0.4f, 0, 0.02f)}, {0, 0, 1});
            // El mamparo del arco: cierra, visto desde los mandos, lo que quedó al aire entre el arco y las paredes de atrás
            for (const float side : {1.0f, -1.0f})
                plate(keep, {cream(side * 88, kArch, -92, 0, -0.03f), cream(side * 128, kArch, -92, 0.02f, -0.03f), cream(side * 128, kArch, 26, 0.02f, 0.03f), cream(side * 88, kArch, 26, 0, 0.03f)}, {0, -1, 0});
            plate(keep, {cream(-88, kArch, -19, 0, 0), cream(88, kArch, -19, 0.02f, 0), cream(88, kArch, 32, 0.02f, 0.03f), cream(-88, kArch, 32, 0, 0.03f)}, {0, -1, 0});
        }
        if (si == 1) {
            // El marco del arco, por donde acaba la pared, y el del alféizar, que sigue el borde de la repisa hasta el salpicadero
            rib(keep, {{89, -110, -80}, {89, -110, -21}, {83, -110, -16}, {-83, -110, -16}, {-89, -110, -21}, {-89, -110, -80}}, 3.2f);
            for (const float x : {1.0f, -1.0f})
                rib(keep, {{x * 90, -111, -78}, {x * 97, -117, -78}, {x * 104, -123, -78}, {x * 112, -140, -78}, {x * 112, -157, -78}, {x * 105.5f, -169, -78}, {x * 97, -179, -77}, {x * 87, -187, -74}}, 2.4f);
            rib(keep, {{0, -204, -62}, {0, -197, -36}, {0, -178, -15}, {0, -148, -4}, {0, -109, 0}}, 1.8f);
            for (const float x : {1.0f, -1.0f}) rib(keep, {{x * 88, -189, -70}, {x * 86, -178, -38}, {x * 80, -160, -14}, {x * 73, -136, -4}, {x * 66, -108, -1}}, 1.8f);
            rib(keep, {{111, -150, -77}, {103, -152, -44}, {82, -157, -13}, {40, -159, -7}, {0, -160, -6}, {-40, -159, -7}, {-82, -157, -13}, {-103, -152, -44}, {-111, -150, -77}}, 1.8f);
            // Lo que queda del cajón de las pantallas, entre los dos asientos, se tapa: encima va el monitor de la radio
            std::vector<Corner> lid;
            for (const auto& q : {std::pair<float, float>{-22, -207}, {22, -207}, {22, -193}, {-22, -193}})
                lid.push_back({{q.first, q.second, kSill}, {0, 0, 1}, {0.875f + q.first * 0.001f, 0.6f + (q.second + 200) * 0.003f}});
            keep.push_back(lid);
            // Detrás de la pared del fondo, que tiene rendijas entre las costillas y se veía el cielo
            constexpr float kBack[3][2] = {{197, -72}, {227, -8}, {227, 68}};  // y, z
            for (int k = 0; k < 2; ++k) {
                std::vector<Corner> wall;
                for (const auto& [x, up] : {std::pair<float, int>{-100, k + 1}, {100, k + 1}, {100, k}, {-100, k}})
                    wall.push_back({{x, kBack[up][0], kBack[up][1]}, {0, -1, 0}, {0.875f + x * 0.0003f, 0.6f + float(up) * 0.05f}});
                keep.push_back(wall);
            }
        }
        rebuild(s, keep);
    }
}

// Lo que lleva a bordo, todo del juego. En las medidas de la cabina; turn, en cuartos de vuelta
constexpr float kCabinAt[3] = {0, -200, 220};  // la cabina, en las medidas de la nave
struct Thing { const char* model; float x, y, z, turn; };
constexpr Thing kThings[] = {
    {"clutter\\footlocker\\footlocker01", -26, 172, -67, 1},
    {"clutter\\junk\\toolbox01", 42, 174, -52, 1},
    {"clutter\\hamradio\\hamradio", -90, 176, -1, 1},
    {"clutter\\office\\clipboard01", 88, 150, -8, 0.3f},
    {"clutter\\fireextinguisher\\fireextinguisher01", 113, 13, -22, 2},
    {"clutter\\health\\firstaidkit01", -98, 19, -12, 2},
    {"clutter\\consoles\\intercom01", 113, 22, 28, 2},
    {"dungeons\\vault\\lights\\vemergencylightsconce01", 0, 75, 57.5f, 0},
    {"dungeons\\vault\\lights\\vemergencylightsconce01", 0, -4, 66.5f, 0},
};

// El monitor de la radio: el tubo de un televisor del juego, sin su mueble, mirando a los asientos. La imagen va pegada al cristal, que es
// algo abombado. En las medidas del televisor: lo que ocupa de ancho, el centro del cristal y a qué altura empieza el tubo
constexpr float kRadioAt[3] = {0, -186, -54};
constexpr float kTvHalf = 13.7f, kTvMid = 25.7f, kTvGlass = -3.6f, kTvFoot = 11.1f, kTvScale = kRadioWide / 2 / kTvHalf;

// Un punto del televisor, en la cabina
std::array<float, 3> fromTv(float x, float y, float z) { return {kRadioAt[0] - x * kTvScale + kCabinAt[0], kRadioAt[1] - (y - kTvGlass) * kTvScale + kCabinAt[1], kRadioAt[2] + (z - kTvMid) * kTvScale + kCabinAt[2]}; }

// Parte el televisor: case_, lo que se queda de él, y glass, el cristal con la imagen de la radio encima
bool radioMonitor(const NifShape& tv, NifShape& case_, NifShape& glass) {
    if (tv.uvs.size() / 2 != tv.positions.size() / 3) return false;
    const auto at = [&](size_t i) { return &tv.positions[size_t(tv.indices[i]) * 3]; };
    std::vector<uint16_t> rest;
    std::vector<size_t> front;
    for (size_t t = 0; t + 2 < tv.indices.size(); t += 3) {
        bool foot = true, pane = true;
        for (size_t k = t; k < t + 3; ++k) {
            const float *p = at(k), *uv = &tv.uvs[size_t(tv.indices[k]) * 2];
            foot = foot && p[2] < kTvFoot, pane = pane && p[1] < -2.4f && p[2] > 12.9f && uv[0] < 0.44f && uv[1] < 0.35f;
        }
        if (pane) front.push_back(t);
        else if (!foot) rest.insert(rest.end(), {tv.indices[t], tv.indices[t + 1], tv.indices[t + 2]});
    }
    if (front.empty()) return false;
    case_ = tv, case_.indices = std::move(rest);
    for (size_t v = 0; v + 2 < case_.positions.size(); v += 3) {
        const auto p = fromTv(case_.positions[v], case_.positions[v + 1], case_.positions[v + 2]);
        std::copy(p.begin(), p.end(), &case_.positions[v]);
        if (v + 2 < case_.normals.size()) case_.normals[v] *= -1, case_.normals[v + 1] *= -1;
    }
    glass = NifShape();
    const auto add = [&](const std::array<float, 3>& p, float u, float v) {
        glass.positions.insert(glass.positions.end(), p.begin(), p.end());
        glass.normals.insert(glass.normals.end(), {0.0f, 1.0f, 0.0f}), glass.uvs.insert(glass.uvs.end(), {u, v});
        return uint16_t(glass.positions.size() / 3 - 1);
    };
    for (const size_t t : front)  // el cristal entero, del color del fondo de la pantalla
        for (size_t k = t; k < t + 3; ++k) glass.indices.push_back(add(fromTv(at(k)[0], at(k)[1], at(k)[2]), 0.004f, 0.004f));
    // Y delante la imagen, a la distancia del cristal en cada punto
    const auto depth = [&](float x, float z) {
        for (const size_t t : front) {
            const float *a = at(t), *b = at(t + 1), *c = at(t + 2);
            const float d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
            if (std::fabs(d) < 1e-6f) continue;
            const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d, v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
            if (u > -0.001f && v > -0.001f && u + v < 1.001f) return u * a[1] + v * b[1] + (1 - u - v) * c[1];
        }
        return kTvGlass;
    };
    constexpr int kAcross = 10, kDown = 8;
    const float halfHigh = kTvHalf * kRadioHigh / kRadioWide;
    const uint16_t first = uint16_t(glass.positions.size() / 3);
    for (int j = 0; j <= kDown; ++j)
        for (int i = 0; i <= kAcross; ++i) {
            const float u = float(i) / kAcross, v = float(j) / kDown, x = (u * 2 - 1) * kTvHalf, z = kTvMid + (1 - v * 2) * halfHigh;
            add(fromTv(x, depth(x, z) - 0.25f, z), u, v);
        }
    for (int j = 0; j < kDown; ++j)
        for (int i = 0; i < kAcross; ++i) {
            const int a = first + j * (kAcross + 1) + i, c = a + kAcross + 1;
            for (const int v : {a, c, c + 1, a, c + 1, a + 1}) glass.indices.push_back(uint16_t(v));
        }
    glass.unlit = true, glass.name = "Radio", glass.diffuse = kRadioTexture;
    for (float& e : glass.emissive) e = 1;
    return true;
}

// Sus luces: la de atrás, la del paso y el resplandor de los mandos
struct Glow { float x, y, z, r, g, b, radius; };
constexpr Glow kGlows[] = {{0, 80, 40, 0.60f, 0.40f, 0.20f, 300}, {0, -10, 50, 0.42f, 0.28f, 0.14f, 230}, {0, -160, -52, 0.34f, 0.22f, 0.10f, 130}};

using M4 = float[16];
void mul(const float a[16], const float b[16], float o[16]) {
    float r[16];
    for (int c = 0; c < 4; ++c)
        for (int k = 0; k < 4; ++k) r[c * 4 + k] = a[k] * b[c * 4] + a[4 + k] * b[c * 4 + 1] + a[8 + k] * b[c * 4 + 2] + a[12 + k] * b[c * 4 + 3];
    std::memcpy(o, r, sizeof r);
}
// Giro alrededor de un punto: axis 0 (X) o 2 (Z)
void around(const float at[3], int axis, float angle, float m[16]) {
    const float c = std::cos(angle), s = std::sin(angle);
    const float x[16] = {1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1}, z[16] = {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::memcpy(m, axis == 0 ? x : z, sizeof x);
    for (int k = 0; k < 3; ++k) m[12 + k] = at[k] - (m[k] * at[0] + m[4 + k] * at[1] + m[8 + k] * at[2]);
}

constexpr float kWing[2][3] = {{148, -149, 267}, {-148, -149, 267}}, kHub[2][3] = {{367, -149, 434}, {-368, -149, 434}};
}  // namespace

// Si el triángulo que empieza en el índice t no tiene ningún agujero en su textura
static bool solidThere(const NifShape& s, size_t t, const Image& im) {
    if (s.uvs.size() / 2 < s.positions.size() / 3 || im.rgba.size() < size_t(im.width) * size_t(im.height) * 4 || !im.width) return false;
    const float* uv[3];
    for (size_t k = 0; k < 3; ++k) uv[k] = &s.uvs[size_t(s.indices[t + k]) * 2];
    float span = 0;
    for (int k = 0; k < 3; ++k) span = std::max(span, std::hypot((uv[k][0] - uv[(k + 1) % 3][0]) * float(im.width), (uv[k][1] - uv[(k + 1) % 3][1]) * float(im.height)));
    const int n = std::clamp(int(span / 2), 2, 200);  // cada par de puntos de la textura
    for (int a = 0; a <= n; ++a)
        for (int b = 0; a + b <= n; ++b) {
            const float u = float(a) / float(n), v = float(b) / float(n), w = 1 - u - v;
            const float x = uv[0][0] * w + uv[1][0] * u + uv[2][0] * v, y = uv[0][1] * w + uv[1][1] * u + uv[2][1] * v;
            const int i = std::min(im.width - 1, int((x - std::floor(x)) * float(im.width))), j = std::min(im.height - 1, int((y - std::floor(y)) * float(im.height)));
            if (im.rgba[(size_t(j) * size_t(im.width) + size_t(i)) * 4 + 3] < s.alphaRef) return false;
        }
    return true;
}

bool buildVertibird(const GameData& data, VertibirdModel& out, std::string* error) {
    const auto load = [&](const char* path, NifModel& m) {
        std::vector<uint8_t> bytes;
        return data.read(path, bytes) && loadNif(bytes.data(), bytes.size(), m) && !m.shapes.empty();
    };
    out = VertibirdModel();
    NifModel all;
    if (!load("meshes\\vehicles\\vertibird.nif", all)) {
        if (error) *error = "falta vehicles\\vertibird.nif";
        return false;
    }
    using V = VertibirdModel;
    CellScene& sc = out.scene;
    // LGleft01, un brazo del tren de aterrizaje, solo se vería dentro de la cabina, atravesando un asiento de atrás
    out.part[V::kHull] = addPiece(sc, only(all, "LeftProp|RightProp|LeftWing|RightWing|LGleft01", true), "vertibird");
    out.part[V::kLeftEngine] = addPiece(sc, only(all, "LeftWing"), "vertibird|1");
    out.part[V::kRightEngine] = addPiece(sc, only(all, "RightWing"), "vertibird|2");
    out.part[V::kLeftProp] = addPiece(sc, only(all, "LeftProp"), "vertibird|3");
    out.part[V::kRightProp] = addPiece(sc, only(all, "RightProp"), "vertibird|4");
    // El disco que se ve al girar solo viene en los que vuelan en el juego, con las hélices en otra postura
    if (NifModel other; load("meshes\\vehicles\\vertibirdencount01.nif", other)) {
        const char* const kNames[2][2] = {{"PropBlurLeft", "LeftProp"}, {"PropBlurRight", "RightProp"}};
        for (int k = 0; k < 2; ++k) {
            NifModel blur = only(other, kNames[k][0]);
            const NifNode *from = nodeOf(other, kNames[k][1]), *to = nodeOf(all, kNames[k][1]);
            if (blur.shapes.empty() || !from || !to) continue;
            for (NifShape& s : blur.shapes) moveShape(s, to->world * from->world.inverse());
            out.part[V::kLeftBlur + k] = addPiece(sc, std::move(blur), k ? "vertibird|6" : "vertibird|5");
        }
    }
    NifModel cabin, seat;
    if (load("meshes\\dlc03\\vehicles\\vertibirdinterior\\dlc03vertibirdinterior01.nif", cabin)) {
        openCockpit(cabin);
        NifXform at;
        std::memcpy(at.t, kCabinAt, sizeof at.t);
        for (NifShape& s : cabin.shapes) moveShape(s, at);
        out.part[V::kCabin] = addPiece(sc, std::move(cabin), "vertibird|7");
        // Los asientos, donde los pone la celda de Broken Steel: x, y, z y hacia dónde miran (0: hacia el morro)
        struct Chair { bool pilot; float x, y, z, turn; };
        constexpr Chair kChairs[] = {{true, 44, -106, -94 + kRaise, 0}, {true, -45, -105, -94 + kRaise, 0}, {false, -56, 143, -32, 1}, {false, -64, 62, -32, 1}, {false, 60, 102, -33, -1}, {false, 63, 143, -33, -1}, {false, 71, 63, -33, -1}};
        NifModel seats;
        for (const Chair& c : kChairs) {
            if (!load(c.pilot ? "meshes\\dlc03\\furniture\\dlc03chairvertibird02.nif" : "meshes\\dlc03\\furniture\\dlc03chairvertibird01.nif", seat)) break;
            const float a = kPi + c.turn * kPi / 2;
            NifXform x;
            const float r[9] = {std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a), 0, 0, 0, 1};
            std::memcpy(x.r, r, sizeof r);
            x.t[0] = c.x + kCabinAt[0], x.t[1] = c.y + kCabinAt[1], x.t[2] = c.z + kCabinAt[2];
            for (NifShape& s : seat.shapes) moveShape(s, x), seats.shapes.push_back(std::move(s));
        }
        if (!seats.shapes.empty()) out.part[V::kSeats] = addPiece(sc, std::move(seats), "vertibird|8");
        NifModel things;
        for (const Thing& g : kThings) {
            NifModel one;
            if (!load((std::string("meshes\\") + g.model + ".nif").c_str(), one)) continue;
            const float a = g.turn * kPi / 2;
            NifXform x;
            const float r[9] = {std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a), 0, 0, 0, 1};
            std::memcpy(x.r, r, sizeof r);
            x.t[0] = g.x + kCabinAt[0], x.t[1] = g.y + kCabinAt[1], x.t[2] = g.z + kCabinAt[2];
            for (NifShape& s : one.shapes) moveShape(s, x), things.shapes.push_back(std::move(s));
        }
        // La radio. La imagen de la pantalla la pone quien la pinta
        NifModel tv, radio;
        if (load("meshes\\furniture\\suburban\\tvset.nif", tv))
            for (const NifShape& s : tv.shapes)
                if (NifShape body, glass; radio.shapes.empty() && radioMonitor(s, body, glass)) things.shapes.push_back(std::move(body)), radio.shapes.push_back(std::move(glass));
        if (!things.shapes.empty()) out.part[V::kThings] = addPiece(sc, std::move(things), "vertibird|9");
        if (!radio.shapes.empty()) out.part[V::kScreen] = addPiece(sc, std::move(radio), "vertibird|10");
        for (const Glow& g : kGlows) {
            PointLight l{};
            l.colorG[0] = g.r, l.colorG[1] = g.g, l.colorG[2] = g.b, l.radius = g.radius;
            for (int k = 0; k < 3; ++k) l.color[k] = std::pow(l.colorG[k], 2.2f);
            sc.lights.push_back(l);
        }
        for (const int k : {V::kCabin, V::kSeats, V::kThings}) {
            if (out.part[k] < 0) continue;
            Placement& p = sc.placements[size_t(out.part[k])];
            for (size_t i = 0; i < sc.lights.size(); ++i) p.lights[p.lightCount++] = int(i);
        }
        for (int k = 0; k < 3; ++k) out.room[0][k] = 1e9f, out.room[1][k] = -1e9f;
        for (const int part : {V::kCabin, V::kSeats, V::kThings, V::kScreen})
            if (out.part[part] >= 0)
                for (const NifShape& s : sc.models[size_t(sc.placements[size_t(out.part[part])].model)].shapes)
                    for (size_t i = 0; i < s.positions.size(); ++i)
                        out.room[0][i % 3] = std::min(out.room[0][i % 3], s.positions[i]), out.room[1][i % 3] = std::max(out.room[1][i % 3], s.positions[i]);
        // Lo que tapa: casi toda la cabina va con recorte, aunque donde no es rejilla su textura es maciza. Lo de fuera no cuenta
        CellScene solid;
        solid.models.resize(sc.models.size()), solid.modelRig.assign(sc.models.size(), -1);
        std::map<std::string, Image> images;
        for (const int part : {V::kCabin, V::kSeats, V::kThings, V::kScreen}) {
            if (out.part[part] < 0) continue;
            const size_t mi = size_t(sc.placements[size_t(out.part[part])].model);
            for (const NifShape& s : sc.models[mi].shapes) {
                NifShape w;
                w.positions = s.positions, w.doubleSided = s.doubleSided;
                if (s.alphaBlend || s.materialAlpha < 1) continue;
                if (s.alphaTest) {
                    Image& im = images[s.diffuse];
                    std::vector<uint8_t> bytes;
                    if (!im.width && (!data.read(s.diffuse, bytes) || !decodeSceneTexture(s.diffuse, bytes, im, 1024))) continue;
                    for (size_t t = 0; t + 2 < s.indices.size(); t += 3)
                        if (solidThere(s, t, im)) w.indices.insert(w.indices.end(), s.indices.begin() + long(t), s.indices.begin() + long(t) + 3);
                } else {
                    w.indices = s.indices;
                }
                solid.models[mi].shapes.push_back(std::move(w));
            }
        }
        out.walls.build(solid, 4);
    }
    return true;
}

void poseVertibird(VertibirdModel& m, const Vertibird& v, const float eye[3]) {
    using V = VertibirdModel;
    float base[16];
    v.matrix(base);
    const float dz = eye[2] - v.pos[2];
    const float a = v.yaw + kPi, x = std::cos(a) * (eye[0] - v.pos[0]) + std::sin(a) * (eye[1] - v.pos[1]), y = std::cos(a) * (eye[1] - v.pos[1]) - std::sin(a) * (eye[0] - v.pos[0]);
    // Desde dentro el casco sobra: solo se le ven trozos del tren de aterrizaje metidos en la cabina. Y desde fuera sobra la cabina: el
    // casco no tiene por dónde verla, y las paredes y los marcos asomaban por la chapa
    const bool inside = m.cabin() && std::fabs(x) < 150 && std::hypot(x, std::min(0.0f, y + 310)) < 155 && y > -412 && y < 25 && dz > 85 && dz < 295;
    const bool fast = v.power > 0.45f;
    for (size_t i = 0; i < m.scene.lights.size() && i < std::size(kGlows); ++i) {
        const float at[3] = {kGlows[i].x + kCabinAt[0], kGlows[i].y + kCabinAt[1], kGlows[i].z + kCabinAt[2]};
        v.toWorld(at, m.scene.lights[i].pos);
    }
    for (int k = 0; k < V::kParts; ++k) {
        if (m.part[k] < 0) continue;
        Placement& p = m.scene.placements[size_t(m.part[k])];
        const int side = k == V::kRightEngine || k == V::kRightProp || k == V::kRightBlur;
        const bool prop = k == V::kLeftProp || k == V::kRightProp, blur = k == V::kLeftBlur || k == V::kRightBlur;
        p.hidden = !v.here || ((k == V::kCabin || k == V::kSeats || k == V::kThings || k == V::kScreen) && !inside) || (blur && !fast) || (k == V::kHull && inside);
        if (p.hidden) continue;
        std::memcpy(p.m, base, sizeof base);
        float t[16];
        if (k == V::kLeftEngine || k == V::kRightEngine || prop || blur) around(kWing[side], 0, v.tilt, t), mul(p.m, t, p.m);
        if (prop || blur) around(kHub[side], 2, side ? -v.spin : v.spin, t), mul(p.m, t, p.m);
        // Su esfera, una vez con el modelo quieto: aquí basta con el aparato entero
        const float mid[3] = {0, 0, 230};
        v.toWorld(mid, p.center);
        p.radius = 720;
    }
}

void Vertibird::radioScreen(float middle[3], float right[3], float top[3]) const {
    const float a[3] = {kRadioAt[0] + kCabinAt[0], kRadioAt[1] + kCabinAt[1], kRadioAt[2] + kCabinAt[2]}, b[3] = {a[0] - kRadioWide / 2, a[1], a[2]}, c[3] = {a[0], a[1], a[2] + kRadioHigh / 2};
    toWorld(a, middle), toWorld(b, right), toWorld(c, top);
}

void radioPanel(const float a[3], const float b[3], const float c[3], float model[16]) {
    float x[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, y[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    for (float* v : {x, y}) {
        const float l = std::max(1e-4f, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        for (int k = 0; k < 3; ++k) v[k] /= l;
    }
    const float m[16] = {x[0], x[1], x[2], 0, y[0], y[1], y[2], 0, x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0], 0, a[0], a[1], a[2], 1};
    std::memcpy(model, m, sizeof m);
}

const char* vertibirdSeatPose() { return kSeatPose; }

}  // namespace f3
