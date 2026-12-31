#include "world/vertibird.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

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
    const float r[16] = {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, pos[0], pos[1], pos[2], 1};
    std::memcpy(m, r, sizeof r);
}

void Vertibird::toWorld(const float p[3], float out[3]) const {
    float m[16];
    matrix(m);
    for (int k = 0; k < 3; ++k) out[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
}

bool Vertibird::floorAt(float x, float y, float z, const VertibirdWorld& w, float& floor, float* ceiling) const {
    Vertibird at = *this;
    at.pos[0] = x, at.pos[1] = y, at.pos[2] = z;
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
    at.pos[0] = x, at.pos[1] = y, at.pos[2] = z;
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

void Vertibird::follow(const float at[3], float heading, bool inAir, float props, float engines, float dt) {
    here = true, flying = inAir;
    std::memcpy(pos, at, sizeof pos);
    yaw = heading, power = props, tilt = engines;
    spin = std::fmod(spin + power * power * 38 * dt, 2 * kPi);
}

Vertibird::Note Vertibird::update(const VertibirdInput& in, float dt, const VertibirdWorld& w) {
    if (!here || dt <= 0) return Note::kNone;
    power = toward(power, aboard ? 1.0f : 0.0f, dt / (aboard ? 3.5f : 6.0f));
    spin = std::fmod(spin + power * power * 38 * dt, 2 * kPi);
    if (!flying) {
        vel[0] = vel[1] = vel[2] = turning = 0;
        tilt = toward(tilt, 0, 0.6f * dt);
        if (!aboard || in.lift < 0.3f || power < kReadyPower) return Note::kNone;
        flying = true;
        return Note::kTookOff;
    }
    Note note = Note::kNone;
    // Girar, con su inercia. Contra una pared, la cola tampoco pasa: se prueba y se deshace
    turning += (-in.turn * kTurn - turning) * std::min(1.0f, 2.5f * dt);
    float floor, ceiling;
    const float yawWas = yaw;
    yaw = std::remainder(yaw + turning * dt, 2 * kPi);
    if (!floorAt(pos[0], pos[1], pos[2], w, floor) || floor > pos[2] + 60) yaw = yawWas, turning = 0;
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

// Las lunas de delante son una rendija entre dos paneles oscuros, y desde el asiento casi no se ve por dónde se va: se quita el panel
void openWindscreen(NifModel& cabin) {
    for (NifShape& s : cabin.shapes) {
        std::vector<uint16_t> keep;
        for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
            const float *a = &s.positions[s.indices[t] * 3u], *b = &s.positions[s.indices[t + 1] * 3u], *c = &s.positions[s.indices[t + 2] * 3u];
            const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            const float x = std::fabs(a[0] + b[0] + c[0]) / 3, y = (a[1] + b[1] + c[1]) / 3, z = (a[2] + b[2] + c[2]) / 3;
            const bool frame = y < -186 && x < 92 && z > -76 && std::fabs(n[1]) > 0.5f * len;                  // el panel de las rendijas
            const bool visor = y < -170 && x < 92 && z > -48 && z < -24 && n[2] < 0 && std::fabs(n[0]) < 0.4f * len;  // y la visera de encima
            if (len > 0 && x > 21 && (frame || visor)) continue;
            for (int k = 0; k < 3; ++k) keep.push_back(s.indices[t + size_t(k)]);
        }
        s.indices = std::move(keep);
    }
}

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
constexpr float kCabinAt[3] = {0, -200, 220};

}  // namespace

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
        openWindscreen(cabin);
        NifXform at;
        std::memcpy(at.t, kCabinAt, sizeof at.t);
        for (NifShape& s : cabin.shapes) moveShape(s, at);
        out.part[V::kCabin] = addPiece(sc, std::move(cabin), "vertibird|7");
        // Los asientos, donde los pone la celda de Broken Steel: x, y, z y hacia dónde miran (0: hacia el morro)
        struct Chair { bool pilot; float x, y, z, turn; };
        constexpr Chair kChairs[] = {{true, 44, -106, -94, 0}, {true, -45, -105, -94, 0}, {false, -56, 143, -32, 1}, {false, -64, 62, -32, 1}, {false, 60, 102, -33, -1}, {false, 63, 143, -33, -1}, {false, 71, 63, -33, -1}};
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
    }
    return true;
}

void poseVertibird(VertibirdModel& m, const Vertibird& v, const float eye[3]) {
    using V = VertibirdModel;
    float base[16];
    v.matrix(base);
    const float dx = eye[0] - v.pos[0], dy = eye[1] - v.pos[1], dz = eye[2] - v.pos[2];
    const float a = v.yaw + kPi, x = std::cos(a) * (eye[0] - v.pos[0]) + std::sin(a) * (eye[1] - v.pos[1]), y = std::cos(a) * (eye[1] - v.pos[1]) - std::sin(a) * (eye[0] - v.pos[0]);
    // Desde dentro el casco sobra: solo se le ven trozos del tren de aterrizaje metidos en la cabina
    const bool inside = m.cabin() && std::fabs(x) < 150 && y > -412 && y < 25 && dz > 85 && dz < 295;
    const bool near = dx * dx + dy * dy + dz * dz < 2500.0f * 2500.0f, fast = v.power > 0.45f;
    for (int k = 0; k < V::kParts; ++k) {
        if (m.part[k] < 0) continue;
        Placement& p = m.scene.placements[size_t(m.part[k])];
        const int side = k == V::kRightEngine || k == V::kRightProp || k == V::kRightBlur;
        const bool prop = k == V::kLeftProp || k == V::kRightProp, blur = k == V::kLeftBlur || k == V::kRightBlur;
        p.hidden = !v.here || ((k == V::kCabin || k == V::kSeats) && !near) || (blur && !fast) || (k == V::kHull && inside);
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

const char* vertibirdSeatPose() { return kSeatPose; }

}  // namespace f3
