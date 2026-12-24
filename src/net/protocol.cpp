#include "net/protocol.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3net {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kFar = 4.0e6f;       // más lejos que cualquier punto de los mundos del juego
constexpr float kReach = 500;        // la mano, respecto a los ojos
constexpr float kFeet = 1000;        // los pies, por debajo de los ojos
constexpr float kFast = 4000;        // unidades/s

struct Writer {
    std::vector<uint8_t> out;
    void u8(uint32_t v) { out.push_back(uint8_t(v)); }
    void u16(uint32_t v) { u8(v), u8(v >> 8); }
    void u32(uint32_t v) { u16(v), u16(v >> 16); }
    void f32(float v) { uint32_t u; std::memcpy(&u, &v, 4), u32(u); }
    // v entre -range y range, en 16 bits
    void part(float v, float range) { u16(uint16_t(int16_t(std::lround(std::clamp(std::isfinite(v) ? v / range : 0.0f, -1.0f, 1.0f) * 32767)))); }
    void unit(float v) { u8(uint32_t(std::lround(std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f) * 255))); }
    void quat(const float q[4]) { for (int i = 0; i < 4; ++i) part(q[i], 1); }
};

struct Reader {
    const uint8_t* p;
    size_t left;
    bool ok = true;
    uint32_t u8() {
        if (!left) { ok = false; return 0; }
        --left;
        return *p++;
    }
    uint32_t u16() { const uint32_t a = u8(); return a | u8() << 8; }
    uint32_t u32() { const uint32_t a = u16(); return a | u16() << 16; }
    float f32(float range) {
        const uint32_t u = u32();
        float v;
        std::memcpy(&v, &u, 4);
        if (!std::isfinite(v) || std::fabs(v) > range) { ok = false; return 0; }
        return v;
    }
    float part(float range) { return float(int16_t(uint16_t(u16()))) / 32767 * range; }
    float unit() { return float(u8()) / 255; }
    void quat(float q[4]) {
        float n = 0;
        for (int i = 0; i < 4; ++i) q[i] = part(1), n += q[i] * q[i];
        if (n < 0.8f || n > 1.2f) { ok = false; return; }
        n = std::sqrt(n);
        for (int i = 0; i < 4; ++i) q[i] /= n;
    }
};

Writer start(Kind k, uint32_t from) {
    Writer w;
    w.u8('F'), w.u8('3'), w.u8('Q'), w.u8(kProtocol), w.u8(uint32_t(k)), w.u32(from);
    return w;
}

}  // namespace

std::vector<uint8_t> packHello(uint32_t from, const Hello& h) {
    Writer w = start(Kind::kHello, from);
    w.u8(uint32_t(h.role)), w.u32(h.data), w.u32(h.heard), w.u32(h.time), w.u32(h.echo), w.u16(h.held);
    const size_t n = std::min<size_t>(h.version.size(), 24);
    w.u8(uint32_t(n));
    for (size_t i = 0; i < n; ++i) w.u8(uint8_t(h.version[i]));
    const std::string name = cleanName(h.name);
    w.u8(uint32_t(name.size()));
    for (char c : name) w.u8(uint8_t(c));
    return w.out;
}

std::vector<uint8_t> packBye(uint32_t from) { return start(Kind::kBye, from).out; }
std::vector<uint8_t> packSeek(uint32_t from) { return start(Kind::kSeek, from).out; }

std::vector<uint8_t> packBeacon(uint32_t from, const Beacon& b) {
    Writer w = start(Kind::kBeacon, from);
    w.u32(b.data), w.u32(b.place);
    for (float v : b.pos) w.f32(v);
    w.u16(b.door);
    const std::string name = cleanName(b.name);
    w.u8(uint32_t(name.size()));
    for (char c : name) w.u8(uint8_t(c));
    return w.out;
}

std::vector<uint8_t> packWant(uint32_t from, uint32_t id, const std::vector<uint16_t>& pieces) {
    Writer w = start(Kind::kWant, from);
    const size_t n = std::min(pieces.size(), kMaxWant);
    w.u32(id), w.u8(uint32_t(n));
    for (size_t i = 0; i < n; ++i) w.u16(pieces[i]);
    return w.out;
}

std::vector<uint8_t> packWorld(uint32_t from, uint32_t id, uint32_t size) {
    Writer w = start(Kind::kWorld, from);
    w.u32(id), w.u32(size);
    return w.out;
}

std::vector<uint8_t> packPiece(uint32_t from, uint32_t id, uint16_t index, const uint8_t* data, size_t size) {
    Writer w = start(Kind::kPiece, from);
    w.u32(id), w.u16(index);
    w.out.insert(w.out.end(), data, data + std::min(size, kPiece));
    return w.out;
}

std::string cleanName(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = uint8_t(s[i]);
        size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        for (size_t k = 1; k < n; ++k)
            if (i + k >= s.size() || (uint8_t(s[i + k]) & 0xC0) != 0x80) n = 0;
        if (!n) { ++i; continue; }
        if (out.size() + n > kMaxName) break;
        // Fuera los controles, y '&' y '<', que en los textos del juego son marcas
        const bool control = c < 32 || c == 127 || (c == 0xC2 && uint8_t(s[i + 1]) < 0xA0);
        if (!control && c != '&' && c != '<' && c != '>') out.append(s, i, n);
        i += n;
    }
    const size_t a = out.find_first_not_of(' '), b = out.find_last_not_of(' ');
    return a == std::string::npos ? std::string() : out.substr(a, b - a + 1);
}

std::vector<uint8_t> packPose(uint32_t from, uint32_t seq, const Pose& p) {
    Writer w = start(Kind::kPose, from);
    w.u32(seq), w.u32(p.time), w.u32(p.place);
    for (float v : p.eye) w.f32(v);
    w.part(std::remainder(p.headYaw, 2 * kPi), kPi);
    w.quat(p.head);
    w.part(p.eye[2] - p.feetZ, kFeet);
    w.part(p.scale, 4);
    w.u8((p.hand[0] ? 1 : 0) | (p.hand[1] ? 2 : 0) | (p.armed ? 4 : 0) | (p.onGround ? 8 : 0));
    for (int h = 0; h < 2; ++h) {
        if (!p.hand[h]) continue;
        for (int i = 0; i < 3; ++i) w.part(p.handPos[h][i] - p.eye[i], kReach);
        w.quat(p.handRot[h]);
        w.unit(p.index[h]), w.unit(p.grip[h]), w.unit(p.thumb[h]);
    }
    for (float v : p.aim) w.part(v, 1);
    for (float v : p.vel) w.part(v, kFast);
    w.unit(p.run);
    return w.out;
}

Packet unpack(const uint8_t* data, size_t size) {
    Packet k, bad;
    if (size > kMaxPacket) return bad;
    Reader r{data, size};
    if (r.u8() != 'F' || r.u8() != '3' || r.u8() != 'Q') return bad;
    k.protocol = uint8_t(r.u8());
    const uint32_t kind = r.u8();
    k.from = r.u32();
    if (!r.ok || !k.from) return bad;
    if (k.protocol != kProtocol) {
        k.kind = Kind::kHello;
        return k;
    }
    switch (kind) {
        case uint32_t(Kind::kHello): {
            k.kind = Kind::kHello;
            const uint32_t role = r.u8();
            if (role != uint32_t(Role::kHost) && role != uint32_t(Role::kGuest)) return bad;
            k.hello.role = Role(role);
            k.hello.data = r.u32(), k.hello.heard = r.u32(), k.hello.time = r.u32(), k.hello.echo = r.u32();
            k.hello.held = uint16_t(r.u16());
            const uint32_t n = r.u8();
            if (n > 24) return bad;
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t c = r.u8();
                k.hello.version += c >= 32 && c < 127 ? char(c) : '?';
            }
            const uint32_t m = r.u8();
            if (m > kMaxName) return bad;
            for (uint32_t i = 0; i < m; ++i) k.hello.name += char(r.u8());
            if (cleanName(k.hello.name) != k.hello.name) return bad;
            break;
        }
        case uint32_t(Kind::kPose): {
            k.kind = Kind::kPose;
            Pose& p = k.pose;
            k.seq = r.u32(), p.time = r.u32(), p.place = r.u32();
            for (float& v : p.eye) v = r.f32(kFar);
            p.headYaw = r.part(kPi);
            r.quat(p.head);
            p.feetZ = p.eye[2] - r.part(kFeet);
            p.scale = r.part(4);
            if (p.scale < 0.2f || p.scale > 2.0f) return bad;
            const uint32_t flags = r.u8();
            if (flags > 15) return bad;
            p.hand[0] = flags & 1, p.hand[1] = flags & 2, p.armed = flags & 4, p.onGround = flags & 8;
            for (int h = 0; h < 2; ++h) {
                if (!p.hand[h]) continue;
                for (int i = 0; i < 3; ++i) p.handPos[h][i] = p.eye[i] + r.part(kReach);
                r.quat(p.handRot[h]);
                p.index[h] = r.unit(), p.grip[h] = r.unit(), p.thumb[h] = r.unit();
            }
            float n = 0;
            for (float& v : p.aim) v = r.part(1), n += v * v;
            if (n < 0.5f || n > 1.5f) return bad;
            for (float& v : p.vel) v = r.part(kFast);
            p.run = r.unit();
            break;
        }
        case uint32_t(Kind::kBye): k.kind = Kind::kBye; break;
        case uint32_t(Kind::kSeek): k.kind = Kind::kSeek; break;
        case uint32_t(Kind::kBeacon): {
            k.kind = Kind::kBeacon;
            k.beacon.data = r.u32(), k.beacon.place = r.u32();
            for (float& v : k.beacon.pos) v = r.f32(kFar);
            k.beacon.door = uint16_t(r.u16());
            const uint32_t n = r.u8();
            if (!n || n > kMaxName) return bad;
            for (uint32_t i = 0; i < n; ++i) k.beacon.name += char(r.u8());
            if (cleanName(k.beacon.name) != k.beacon.name) return bad;
            break;
        }
        case uint32_t(Kind::kWant): {
            k.kind = Kind::kWant;
            k.world.id = r.u32();
            const uint32_t n = r.u8();
            if (n > kMaxWant) return bad;
            for (uint32_t i = 0; i < n; ++i) k.world.want.push_back(uint16_t(r.u16()));
            break;
        }
        case uint32_t(Kind::kWorld):
            k.kind = Kind::kWorld;
            k.world.id = r.u32(), k.world.size = r.u32();
            if (k.world.id ? !k.world.size || k.world.size > kMaxWorld : k.world.size != 0) return bad;
            break;
        case uint32_t(Kind::kPiece):
            k.kind = Kind::kPiece;
            k.world.id = r.u32(), k.world.index = uint16_t(r.u16());
            if (!r.ok || !r.left || r.left > kPiece) return bad;
            k.world.bytes.reserve(r.left);
            while (r.left) k.world.bytes.push_back(uint8_t(r.u8()));
            break;
        default: return bad;
    }
    return r.ok && !r.left ? k : bad;
}

void quatOf(const float r[9], float q[4]) {
    const float tr = r[0] + r[4] + r[8];
    if (tr > 0) {
        const float s = std::sqrt(tr + 1) * 2;
        q[3] = s / 4, q[0] = (r[7] - r[5]) / s, q[1] = (r[2] - r[6]) / s, q[2] = (r[3] - r[1]) / s;
    } else {
        const int i = r[0] > r[4] && r[0] > r[8] ? 0 : r[4] > r[8] ? 1 : 2, j = (i + 1) % 3, k = (i + 2) % 3;
        const float s = std::sqrt(std::max(1e-9f, 1 + r[i * 4] - r[j * 4] - r[k * 4])) * 2;
        q[i] = s / 4;
        q[3] = (r[k * 3 + j] - r[j * 3 + k]) / s;
        q[j] = (r[j * 3 + i] + r[i * 3 + j]) / s;
        q[k] = (r[k * 3 + i] + r[i * 3 + k]) / s;
    }
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; ++i) q[i] /= n > 0 ? n : 1;
}

void matrixOf(const float q[4], float r[9]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float m[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - w * z),     2 * (x * z + w * y),
                        2 * (x * y + w * z),     1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
                        2 * (x * z - w * y),     2 * (y * z + w * x),     1 - 2 * (x * x + y * y)};
    std::memcpy(r, m, sizeof m);
}

}  // namespace f3net
