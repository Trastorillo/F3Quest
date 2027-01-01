#include "net/protocol.h"

#include "net/wire.h"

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
    if (b.campaign) w.u8(1);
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

namespace {

// Qué lleva cada recado de pelea
enum : uint32_t { kWho = 1, kThing = 2, kFrom = 4, kDir = 8, kVel = 16, kAmount = 32, kFlags = 64, kSeen = 128, kPart = 256, kNobody = 512 };
constexpr uint32_t kFightParts[] = {
    0,
    kThing | kFrom | kDir | kAmount | kFlags | kWho | kNobody | kSeen,  // Shot
    kWho | kNobody | kThing | kAmount | kFlags,                         // Hurt
    0, 0,                                                               // Away, Here
    kWho | kThing | kFrom | kAmount | kFlags | kSeen | kPart,           // Swing
    kThing | kFrom | kVel | kAmount,                                    // Throw
    kThing | kFrom | kAmount,                                           // Mine
    kThing | kFrom,                                                     // Blast
    kWho, 0, kWho,                                                      // Kill, Fell, Ask
    kWho | kThing | kFrom | kAmount,                                    // Spawn
};
constexpr float kMostAmount = 100000, kMostSpeed = 20000;
constexpr size_t kActorSize = 28, kSeenSize = 20;

}  // namespace

std::vector<uint8_t> packFight(const Fight& e) {
    Writer w;
    if (e.type < Fight::Shot || e.type > Fight::Spawn) return {};
    const uint32_t has = kFightParts[e.type];
    w.u8(kFightTag), w.u8(e.type), w.u32(e.place);
    if (has & kWho) w.u32(e.attacker);
    if (has & kThing) w.u32(e.weapon);
    if (has & kFrom) for (float v : e.from) w.f32(v);
    if (has & kDir) for (float v : e.dir) w.part(v, 1);
    if (has & kVel) for (float v : e.dir) w.part(v, kMostSpeed);
    if (has & kAmount) w.f32(e.amount);
    if (has & kFlags) w.u8((e.melee ? 1 : 0) | (e.critical ? 2 : 0));
    if (has & kSeen) for (float v : e.seen) w.f32(v);
    if (has & kPart) w.u8(e.part);
    return w.out;
}

bool unpackFight(const std::vector<uint8_t>& bytes, Fight& e) {
    Reader r{bytes.data(), bytes.size()};
    e = {};
    if (r.u8() != kFightTag) return false;
    const uint32_t type = r.u8();
    if (type < Fight::Shot || type > Fight::Spawn) return false;
    e.type = Fight::Type(type);
    const uint32_t has = kFightParts[type];
    e.place = r.u32();
    if (!e.place) return false;
    if (has & kWho) {
        e.attacker = r.u32();
        if (e.attacker == 0x14 || (!e.attacker && !(has & kNobody))) return false;
    }
    if (has & kThing) {
        e.weapon = r.u32();
        if (!e.weapon && e.type != Fight::Hurt) return false;  // a puñetazos, o a mordiscos
    }
    if (has & kFrom) for (float& v : e.from) v = r.f32(kFar);
    if (has & kDir) {
        float len = 0;
        for (float& v : e.dir) v = r.part(1), len += v * v;
        if (std::abs(len - 1.f) > 0.002f) return false;
        for (float& v : e.dir) v /= std::sqrt(len);
    }
    if (has & kVel) for (float& v : e.dir) v = r.part(kMostSpeed);
    if (has & kAmount) {
        e.amount = r.f32(kMostAmount);
        if (e.type != Fight::Spawn && e.amount <= 0) return false;
    }
    if (has & kFlags) {
        const uint32_t f = r.u8();
        if (f > 3) return false;
        e.melee = f & 1, e.critical = f & 2;
    }
    if (has & kSeen) for (float& v : e.seen) v = r.f32(kFar);
    if (has & kPart) e.part = uint8_t(r.u8());
    return r.ok && !r.left;
}

std::string cleanMeta(const std::string& s) {
    std::string out;
    for (const char c : s.substr(!s.empty() && s[0] == '@' ? 1 : 0)) {
        const char low = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
        if (!((low >= 'a' && low <= 'z') || (low >= '0' && low <= '9') || low == '.' || low == '_' || low == '-')) return "";
        out += low;
    }
    return out.size() < 2 || out.size() > kMaxMeta ? "" : out;
}

std::vector<uint8_t> packMeta(const std::string& name) {
    const std::string s = cleanMeta(name);
    if (s.empty()) return {};
    std::vector<uint8_t> out{kMetaTag};
    out.insert(out.end(), s.begin(), s.end());
    return out;
}

bool unpackMeta(const std::vector<uint8_t>& bytes, std::string& name) {
    if (bytes.empty() || bytes[0] != kMetaTag || bytes.size() > kMaxMeta + 1) return false;
    name = cleanMeta({bytes.begin() + 1, bytes.end()});
    return !name.empty();
}

std::vector<uint8_t> packVoiceOn(bool on) { return {kVoiceTag, uint8_t(on)}; }

bool unpackVoiceOn(const std::vector<uint8_t>& bytes, bool& on) {
    if (bytes.size() != 2 || bytes[0] != kVoiceTag || bytes[1] > 1) return false;
    on = bytes[1];
    return true;
}

std::vector<uint8_t> packOther(const Other& o) {
    std::vector<uint8_t> out{kOtherTag, uint8_t(o.what + 4 * o.who)};  // las versiones de antes tiran los del segundo
    out.insert(out.end(), o.bytes.begin(), o.bytes.end());
    return out;
}

bool unpackOther(const std::vector<uint8_t>& b, Other& o) {
    if (b.size() < 2 || b[0] != kOtherTag || b[1] < Other::Here || b[1] > Other::Voice + 4 * (kGuests - 2)) return false;
    o.who = (b[1] - 1) / 4, o.what = Other::What((b[1] - 1) % 4 + 1);
    o.bytes.assign(b.begin() + 2, b.end());
    return o.what != Other::Voice || (o.bytes.size() == 1 && o.bytes[0] <= 1);
}

std::vector<uint8_t> packFromOther(uint32_t from, const std::vector<uint8_t>& packet, int other) {
    Writer w = start(other ? Kind::kOther2 : Kind::kOther, from);
    if (packet.empty() || packet.size() + w.out.size() > kMaxPacket) return {};
    w.out.insert(w.out.end(), packet.begin(), packet.end());
    return w.out;
}

std::vector<uint8_t> packDebug(const Debug& d) {
    std::vector<uint8_t> out{kDebugTag, uint8_t(d.what)};
    for (const uint32_t v : {d.number, d.ref})
        for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i)));
    out.push_back(d.parts);
    const std::string text = d.text.substr(0, kMaxDebugText);
    out.insert(out.end(), text.begin(), text.end());
    return out;
}

bool unpackDebug(const std::vector<uint8_t>& b, Debug& d) {
    if (b.size() < 11 || b.size() > 11 + kMaxDebugText || b[0] != kDebugTag || b[1] < Debug::Ask || b[1] > Debug::Log) return false;
    auto u32 = [&](size_t at) { return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24; };
    d.what = Debug::What(b[1]), d.number = u32(2), d.ref = u32(6), d.parts = b[10];
    if (d.what == Debug::Log && (!d.parts || d.parts > kMaxLogParts || d.number >= d.parts)) return false;
    d.text.assign(b.begin() + 11, b.end());
    for (char& c : d.text)
        if (uint8_t(c) < 32 && c != '\n') c = ' ';
    return true;
}

std::vector<uint8_t> packVoice(uint32_t from, const std::vector<VoiceFrame>& frames) {
    if (frames.empty() || frames.size() > kVoicePacket) return {};
    Writer w = start(Kind::kVoice, from);
    w.u8(uint32_t(frames.size()));
    for (const VoiceFrame& f : frames) {
        w.u32(f.seq), w.u16(uint16_t(f.first)), w.u8(f.step);
        for (const uint8_t b : f.bits) w.u8(b);
    }
    return w.out;
}

std::vector<uint8_t> packActors(uint32_t from, uint32_t seq, const Actors& a) {
    if (!a.place || (a.all.empty() && a.shots.empty()) || a.all.size() > kMaxActors || a.shots.size() > kMaxSeen) return {};
    Writer w = start(Kind::kActors, from);
    auto near = [&](const float p[3]) { for (int i = 0; i < 3; ++i) w.part(p[i] - a.origin[i], kNear); };
    w.u32(seq), w.u32(a.place), w.u8(uint32_t(a.all.size())), w.u8(uint32_t(a.shots.size()));
    for (float v : a.origin) w.f32(v);
    for (const ActorState& s : a.all) {
        w.u32(s.ref), near(s.pos);
        w.part(std::remainder(s.yaw, 2 * kPi), kPi);
        w.f32(s.health), w.f32(s.maximum);
        w.u8(uint32_t(s.action) | (s.armed ? 16 : 0) | (s.ash ? 32 : 0) | (s.goo ? 64 : 0)), w.u8(s.beat & 7);
        w.u32(s.weapon), w.u16(s.limbs);
    }
    for (const SeenShot& s : a.shots) {
        // Lo que se aleja más de lo que cabe se acorta, sin torcerlo
        float k = 1, to[3];
        for (int i = 0; i < 3; ++i) {
            const float room = kNear - std::fabs(s.from[i] - a.origin[i]), d = std::fabs(s.to[i] - s.from[i]);
            if (d > room) k = std::min(k, std::max(room, 0.0f) / d);
        }
        for (int i = 0; i < 3; ++i) to[i] = s.from[i] + (s.to[i] - s.from[i]) * k;
        w.u32(s.who), w.u32(s.weapon), near(s.from), near(to);
    }
    return w.out;
}

std::vector<uint8_t> packMail(uint32_t from, uint32_t box, uint32_t seq, const std::vector<uint8_t>& bytes) {
    Writer w = start(Kind::kMail, from);
    w.u32(box), w.u32(seq);
    w.out.insert(w.out.end(), bytes.begin(), bytes.begin() + long(std::min(bytes.size(), kPiece)));
    return w.out;
}

std::vector<uint8_t> packMailGot(uint32_t from, uint32_t box, uint32_t seq) {
    Writer w = start(Kind::kMailGot, from);
    w.u32(box), w.u32(seq);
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
    out = a == std::string::npos ? std::string() : out.substr(a, b - a + 1);
    std::string plain;
    for (const char c : out) {
        const char l = c == '0' ? 'o' : c == '3' ? 'e' : c >= 'A' && c <= 'Z' ? char(c + 32) : c;
        if (l >= 'a' && l <= 'z') plain += l;
    }
    return plain.find("portdev") != std::string::npos ? "Player" : out;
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
    // Volando, run va a tope sin pisar el suelo, y en un salto nunca llega. Así no cambia el paquete y las versiones de antes lo entienden
    w.unit(p.onGround ? p.run : p.flying ? 1.0f : std::min(p.run, 0.97f));
    return w.out;
}

namespace {

// Una dirección en dos bytes: el octaedro desplegado en un cuadrado. Se aparta como mucho un grado
void putDir(Writer& w, const float v[3]) {
    const float n = std::fabs(v[0]) + std::fabs(v[1]) + std::fabs(v[2]);
    float x = 1, y = 0;
    if (std::isfinite(n) && n > 1e-6f) {
        x = v[0] / n, y = v[1] / n;
        if (v[2] < 0) {
            const float a = (1 - std::fabs(y)) * (x < 0 ? -1.0f : 1.0f);
            y = (1 - std::fabs(x)) * (y < 0 ? -1.0f : 1.0f), x = a;
        }
    }
    w.u8(uint32_t(std::lround(x * 127) + 128)), w.u8(uint32_t(std::lround(y * 127) + 128));
}
void getDir(Reader& r, float v[3]) {
    float x = std::max(-1.0f, (float(r.u8()) - 128) / 127), y = std::max(-1.0f, (float(r.u8()) - 128) / 127);
    v[2] = 1 - std::fabs(x) - std::fabs(y);
    if (v[2] < 0) {
        const float a = (1 - std::fabs(y)) * (x < 0 ? -1.0f : 1.0f);
        y = (1 - std::fabs(x)) * (y < 0 ? -1.0f : 1.0f), x = a;
    }
    const float n = std::sqrt(x * x + y * y + v[2] * v[2]);
    v[0] = x / n, v[1] = y / n, v[2] /= n;
}
constexpr size_t kFingerBytes = 5 * 3 * 2 * 2;

}  // namespace

std::vector<uint8_t> packHands(uint32_t from, const Pose& p) {
    const uint32_t which = (p.hand[0] && p.fingers[0].real ? 1 : 0) | (p.hand[1] && p.fingers[1].real ? 2 : 0);
    if (!which) return {};
    Writer w = start(Kind::kHands, from);
    w.u32(p.time), w.u8(which);
    for (int h = 0; h < 2; ++h)
        for (int f = 0; f < 5 && (which >> h & 1); ++f)
            for (int s = 0; s < 3; ++s) putDir(w, p.fingers[h].dir[f][s]), putDir(w, p.fingers[h].hinge[f][s]);
    return w.out;
}

bool Radio::on() const {
    for (uint8_t b : uuid) if (b) return true;
    return false;
}

bool Radio::set(const std::string& id) {
    uint8_t out[16] = {};
    if (!id.empty()) {
        if (id.size() != 36) return false;
        size_t n = 0;
        for (size_t i = 0; i < id.size(); ++i) {
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (id[i] != '-') return false;
                continue;
            }
            const char c = id[i];
            const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (v < 0) return false;
            out[n / 2] = uint8_t(out[n / 2] << 4 | v), ++n;
        }
    }
    std::memcpy(uuid, out, sizeof uuid);
    return true;
}

std::string Radio::id() const {
    if (!on()) return {};
    std::string s;
    for (size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
        s += "0123456789abcdef"[uuid[i] >> 4], s += "0123456789abcdef"[uuid[i] & 15];
    }
    return s;
}

// Con el mismo número de elección (dos a la vez), una cualquiera, pero la misma en todas las gafas
bool Radio::newer(const Radio& o) const {
    return stamp != o.stamp ? stamp > o.stamp : std::memcmp(uuid, o.uuid, sizeof uuid) > 0;
}

std::vector<uint8_t> packRadio(uint32_t from, const Pose& p) {
    if (!p.radio.stamp) return {};
    Writer w = start(Kind::kRadio, from);
    w.u32(p.radio.stamp);
    w.out.insert(w.out.end(), p.radio.uuid, p.radio.uuid + 16);
    return w.out;
}

std::vector<uint8_t> packRide(uint32_t from, const Pose& p) {
    if (!p.ride.on) return {};
    Writer w = start(Kind::kRide, from);
    w.u32(p.time), w.u8((p.ride.flying ? 1 : 0) | uint32_t(p.ride.seat) << 1);
    for (float v : p.ride.pos) w.f32(v);
    w.part(std::remainder(p.ride.yaw, 2 * kPi), kPi), w.unit(p.ride.power), w.part(p.ride.tilt, 2);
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
        case uint32_t(Kind::kActors): {
            k.kind = Kind::kActors;
            k.seq = r.u32(), k.actors.place = r.u32();
            const uint32_t n = r.u8(), shots = r.u8();
            Actors& all = k.actors;
            for (float& v : all.origin) v = r.f32(kFar);
            if (!r.ok || !all.place || n + shots == 0 || n > kMaxActors || shots > kMaxSeen || r.left != n * kActorSize + shots * kSeenSize) return bad;
            auto near = [&](float p[3]) { for (int i = 0; i < 3; ++i) p[i] = all.origin[i] + r.part(kNear); };
            all.all.resize(n), all.shots.resize(shots);
            for (ActorState& a : all.all) {
                a.ref = r.u32(), near(a.pos);
                a.yaw = r.part(kPi);
                a.health = r.f32(1e7f), a.maximum = r.f32(1e7f);
                const uint32_t bits = r.u8(), beat = r.u8();
                a.action = ActorState::Action(bits & 15), a.armed = bits & 16, a.ash = bits & 32, a.goo = bits & 64, a.beat = uint8_t(beat);
                a.weapon = r.u32(), a.limbs = uint16_t(r.u16());
                if (!r.ok || !a.ref || a.ref == 0x14 || bits > 127 || beat > 7 || a.action > ActorState::Gone || a.maximum <= 0 ||
                    a.health < 0 || a.health > a.maximum || (a.action == ActorState::Dead && a.health != 0)) return bad;
            }
            for (SeenShot& s : all.shots) {
                s.who = r.u32(), s.weapon = r.u32(), near(s.from), near(s.to);
                if (!r.ok || !s.who || !s.weapon) return bad;
            }
            break;
        }
        case uint32_t(Kind::kOther):
        case uint32_t(Kind::kOther2):
            k.other = kind == uint32_t(Kind::kOther2);
            k.kind = Kind::kOther;
            if (!r.left) return bad;
            k.inner.assign(r.p, r.p + r.left);
            r.left = 0;
            break;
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
            p.flying = !p.onGround && p.run > 0.99f;
            break;
        }
        case uint32_t(Kind::kHands): {
            k.kind = Kind::kHands;
            k.pose.time = r.u32();
            const uint32_t which = r.u8();
            if (!r.ok || !which || which > 3 || r.left != kFingerBytes * (which == 3 ? 2 : 1)) return bad;
            for (int h = 0; h < 2; ++h) {
                if (!(which >> h & 1)) continue;
                k.pose.fingers[h].real = true;
                for (int f = 0; f < 5; ++f)
                    for (int s = 0; s < 3; ++s) getDir(r, k.pose.fingers[h].dir[f][s]), getDir(r, k.pose.fingers[h].hinge[f][s]);
            }
            break;
        }
        case uint32_t(Kind::kRadio): {
            k.kind = Kind::kRadio;
            k.pose.radio.stamp = r.u32();
            for (uint8_t& b : k.pose.radio.uuid) b = uint8_t(r.u8());
            // Una vuelta entera a la cuenta no se da eligiendo emisoras: es de alguien que quiere que no se pueda cambiar
            if (!k.pose.radio.stamp || k.pose.radio.stamp > 1000000) return bad;
            break;
        }
        case uint32_t(Kind::kRide): {
            k.kind = Kind::kRide;
            Ride& q = k.pose.ride;
            k.pose.time = r.u32();
            const uint32_t flags = r.u8();
            if (flags > 5) return bad;
            q.on = true, q.flying = flags & 1, q.seat = uint8_t(flags >> 1);
            for (float& v : q.pos) v = r.f32(kFar);
            q.yaw = r.part(kPi), q.power = r.unit(), q.tilt = r.part(2);
            break;
        }
        case uint32_t(Kind::kVoice): {
            k.kind = Kind::kVoice;
            const uint32_t n = r.u8();
            if (!r.ok || !n || n > kVoicePacket || r.left != n * (7 + kVoiceSamples / 2)) return bad;
            k.voice.resize(n);
            for (VoiceFrame& f : k.voice) {
                f.seq = r.u32(), f.first = int16_t(uint16_t(r.u16())), f.step = uint8_t(r.u8());
                if (f.step > 88) return bad;
                for (uint8_t& b : f.bits) b = uint8_t(r.u8());
            }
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
            if (r.left && !(k.beacon.campaign = r.u8() == 1)) return bad;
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
        case uint32_t(Kind::kMail):
        case uint32_t(Kind::kMailGot):
            k.kind = Kind(kind);
            k.mail.box = r.u32(), k.mail.seq = r.u32();
            if (!r.ok || !k.mail.box) return bad;
            if (k.kind == Kind::kMailGot) break;
            if (!k.mail.seq || !r.left || r.left > kPiece) return bad;
            while (r.left) k.mail.bytes.push_back(uint8_t(r.u8()));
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
