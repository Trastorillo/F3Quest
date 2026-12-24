#include "net/direct.h"

#include <algorithm>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include "net/relay.h"
#include "net/wire.h"

namespace f3net {
namespace {

constexpr uint8_t kOurs = 0xF3, kPing = 0xF0, kPong = 0xF1;  // kPing, kPong: en el sitio del canal
constexpr uint32_t kCookie = 0x2112A442;
constexpr size_t kHead = 9;                                  // kOurs y el número de paquete
constexpr int kMaxPerUpdate = 400;

Nonce nonceOf(uint64_t n) {
    Nonce x{};
    for (size_t i = 0; i < 8; ++i) x[4 + i] = uint8_t(n >> (8 * i));
    return x;
}
// A dónde se puede escribir a quien dice estar ahí: ni a uno mismo ni a muchos a la vez
bool fair(const Address& a) {
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&a.ip);
    return a.port && b[0] && b[0] != 127 && b[0] < 224;
}

class UdpDatagrams : public Datagrams {
public:
    bool open() override { return udp_.isOpen() || udp_.open(0, nullptr); }
    void close() override { udp_.close(); }
    std::vector<Address> mine() override {
        std::vector<Address> out;
        for (const Net& n : nets()) out.push_back({n.ip, udp_.port()});
        return out;
    }
    void send(const Address& to, const std::vector<uint8_t>& data) override { udp_.send(to, data); }
    bool receive(std::vector<uint8_t>& out, Address& from) override {
        out.resize(1500);
        for (int i = 0; i < 50; ++i) {
            size_t n = 0;
            int e = 0;
            const Udp::Got got = udp_.receive(out.data(), out.size(), n, from, &e);
            if (got == Udp::Got::kPacket) return out.resize(n), true;
            if (got == Udp::Got::kSkip) continue;
            if (got == Udp::Got::kBroken) udp_.close(), udp_.open(0, nullptr);
            break;
        }
        return false;
    }
    void lookUp(const std::string& host) override {
        nets();  // que la red esté arrancada (Windows)
        std::thread([to = found_, host] {  // preguntar un nombre espera a la red
            addrinfo want{}, *all = nullptr;
            want.ai_family = AF_INET, want.ai_socktype = SOCK_DGRAM;
            if (getaddrinfo(host.c_str(), nullptr, &want, &all) != 0) return;
            if (all) *to = uint32_t(reinterpret_cast<sockaddr_in*>(all->ai_addr)->sin_addr.s_addr);
            freeaddrinfo(all);
        }).detach();
    }
    uint32_t found() override { return *found_; }

private:
    Udp udp_;
    std::shared_ptr<std::atomic<uint32_t>> found_ = std::make_shared<std::atomic<uint32_t>>(0u);
};

}  // namespace

std::unique_ptr<Datagrams> makeDatagrams() { return std::make_unique<UdpDatagrams>(); }

void Direct::renew() {
    me_ = {};
    while (!me_.id) randomBytes(reinterpret_cast<uint8_t*>(&me_.id), 4);
    randomBytes(me_.key.data(), me_.key.size());
}

void Direct::start(bool host) {
    stop();
    if (!net_ || !net_->open()) return;
    on_ = true, host_ = host;
    renew();
}

void Direct::stop() {
    if (on_) net_->close();
    on_ = here_ = up_ = due_ = false;
    me_ = {}, peer_ = {};
    outside_ = path_ = {};
    since_ = pingAt_ = offerAt_ = stunAt_ = 0, pongAt_ = -100;
    stunTries_ = 0;
}

void Direct::present(bool here) {
    if (!on_ || here == here_) return;
    here_ = here;
    if (here) due_ = true, offerAt_ = 0, stunTries_ = 0, stunAt_ = 0, hurry();
}

bool Direct::nextOffer(std::vector<uint8_t>& out) {
    if (!on_ || !here_ || !me_.id) return false;
    // Se repite mientras no haya camino: puede que la primera se dijera sin nadie, o que haya cambiado la red
    if (!(due_ && now_ >= offerAt_ + 0.3) && !(!up_ && now_ >= offerAt_ + (now_ - since_ < kHurry ? 5 : 60))) return false;
    due_ = false, offerAt_ = now_;
    std::vector<Address> all = net_->mine();
    if (outside_.ip) all.insert(all.begin(), outside_);
    if (all.size() > kMostPlaces) all.resize(kMostPlaces);
    Writer w;
    w.u8(1), w.u32(me_.id), w.u32(peer_.id);
    for (const uint8_t b : me_.key) w.u8(b);
    w.u8(uint32_t(all.size()));
    for (const Address& a : all) w.u32(a.ip), w.u16(a.port);  // ip: ya en orden de red en los dos lados
    out = std::move(w.out);
    return true;
}

void Direct::takeOffer(const std::vector<uint8_t>& bytes) {
    if (!on_) return;
    Reader r{bytes.data(), bytes.size()};
    if (r.u8() != 1) return;
    Peer p;
    p.id = r.u32();
    const uint32_t knows = r.u32();
    for (uint8_t& b : p.key) b = uint8_t(r.u8());
    const size_t n = r.u8();
    for (size_t i = 0; i < n && r.ok; ++i) {
        Address a;
        a.ip = r.u32(), a.port = uint16_t(r.u16());
        if (r.ok && fair(a) && p.places.size() < kMostPlaces) p.places.push_back(a);
    }
    if (!r.ok || r.left || !p.id || p.id == me_.id) return;
    if (p.id != peer_.id) {
        // Otro amigo, o el mismo desde el principio: el que abre la sala no repite la clave que tuvo con el de antes
        if (host_ && peer_.id) renew();
        up_ = false, path_ = {};
        peer_ = std::move(p);
        due_ = true;
        hurry();
        return;
    }
    if (p.key != peer_.key) return;
    if (p.places != peer_.places) {
        peer_.places = std::move(p.places);
        if (!up_) hurry();
    }
    if (knows != me_.id) due_ = true;
}

void Direct::put(const Address& to, uint8_t what, const std::vector<uint8_t>& data) {
    if (!peer_.id) return;
    std::vector<uint8_t> head(kHead), plain;
    const uint64_t n = ++me_.sent;
    head[0] = kOurs;
    for (size_t i = 0; i < 8; ++i) head[1 + i] = uint8_t(n >> (8 * i));
    plain.reserve(data.size() + 1);
    plain.push_back(what);
    plain.insert(plain.end(), data.begin(), data.end());
    const std::vector<uint8_t> body = seal(me_.key, nonceOf(n), head, plain);
    head.insert(head.end(), body.begin(), body.end());
    net_->send(to, head);
}

void Direct::send(size_t channel, const std::vector<uint8_t>& data) {
    if (up_ && channel < kPing) put(path_, uint8_t(channel), data);
}

// Cada número, una vez: quien copie un paquete por el camino no lo puede repetir
bool Direct::fresh(uint64_t n) {
    if (n > peer_.top) {
        const uint64_t step = n - peer_.top;
        peer_.seen = step >= 64 ? 0 : peer_.seen << step;
        if (step <= 64 && peer_.top) peer_.seen |= uint64_t(1) << (step - 1);
        peer_.top = n;
        return true;
    }
    const uint64_t back = peer_.top - n;
    if (!back || back > 64) return false;
    const uint64_t bit = uint64_t(1) << (back - 1);
    if (peer_.seen & bit) return false;
    peer_.seen |= bit;
    return true;
}

void Direct::take(const std::vector<uint8_t>& m, const Address& from, const std::function<void(size_t, std::vector<uint8_t>)>& got) {
    if (m.size() < kHead + kSealTag + 1 || m[0] != kOurs || !peer_.id) return;
    uint64_t n = 0;
    for (size_t i = 0; i < 8; ++i) n |= uint64_t(m[1 + i]) << (8 * i);
    std::vector<uint8_t> plain;
    if (!n || !unseal(peer_.key, nonceOf(n), {m.begin(), m.begin() + kHead}, m.data() + kHead, m.size() - kHead, plain) || !fresh(n)) return;
    const uint8_t what = plain[0];
    if (what == kPing) {
        // Su router puede haberle puesto otro puerto del que dijo: vale el que se ve
        if (std::find(peer_.places.begin(), peer_.places.end(), from) == peer_.places.end()) {
            if (peer_.places.size() >= 2 * kMostPlaces) peer_.places.erase(peer_.places.begin() + kMostPlaces);
            peer_.places.push_back(from);
            if (!up_) pingAt_ = 0;
        }
        return put(from, kPong);
    }
    if (what == kPong) {  // va y vuelve
        if (!up_) path_ = from, up_ = true;
        if (from == path_) pongAt_ = now_;
        return;
    }
    plain.erase(plain.begin());
    got(what, std::move(plain));
}

void Direct::askStun(double now) {
    if (stun_.empty() || outside_.ip || now < stunAt_ || stunTries_ > 12) return;
    stunAt_ = now + (stunTries_ < 6 ? 0.5 : 3);
    ++stunTries_;
    if (!net_->found()) {
        if (stunTries_ % 6 == 1) net_->lookUp(stun_);
        return;
    }
    if (stunTries_ <= 6 || !stunId_[0]) randomBytes(stunId_, sizeof stunId_), stunId_[0] |= 1;
    std::vector<uint8_t> m = {0, 1, 0, 0, uint8_t(kCookie >> 24), uint8_t(kCookie >> 16 & 255), uint8_t(kCookie >> 8 & 255), uint8_t(kCookie & 255)};
    m.insert(m.end(), stunId_, stunId_ + 12);
    net_->send({net_->found(), kStunPort}, m);
}

bool Direct::takeStun(const std::vector<uint8_t>& m, const Address& from) {
    if (m.size() < 20 || m[0] != 1 || m[1] != 1 || !(from == Address{net_->found(), kStunPort}) || !std::equal(stunId_, stunId_ + 12, m.begin() + 8)) return false;
    const size_t end = std::min(m.size(), size_t(20) + (size_t(m[2]) << 8 | m[3]));
    for (size_t at = 20; at + 4 <= end;) {
        const size_t kind = size_t(m[at]) << 8 | m[at + 1], n = size_t(m[at + 2]) << 8 | m[at + 3];
        const uint8_t* v = m.data() + at + 4;
        if (at + 4 + n > end) break;
        if ((kind == 0x0020 || kind == 0x0001) && n >= 8 && v[1] == 1) {  // XOR-MAPPED-ADDRESS o MAPPED-ADDRESS, de IPv4
            const bool x = kind == 0x0020;
            uint8_t ip[4];
            for (size_t i = 0; i < 4; ++i) ip[i] = uint8_t(v[4 + i] ^ (x ? kCookie >> (24 - 8 * i) & 255 : 0));
            Address a;
            std::memcpy(&a.ip, ip, 4);
            a.port = uint16_t((v[2] << 8 | v[3]) ^ (x ? kCookie >> 16 : 0));
            if (fair(a)) outside_ = a, due_ = true;
            if (x) break;
        }
        at += 4 + (n + 3) / 4 * 4;
    }
    return true;
}

void Direct::update(double now, const std::function<void(size_t, std::vector<uint8_t>)>& got) {
    if (!on_) return;
    now_ = now;
    std::vector<uint8_t> m;
    Address from;
    for (int i = 0; i < kMaxPerUpdate && net_->receive(m, from); ++i)
        if (!takeStun(m, from)) take(m, from, got);
    if (up_ && now - pongAt_ > kAlive) {  // la red ha cambiado, o el router ha cerrado el paso
        up_ = false, path_ = {}, outside_ = {};
        stunTries_ = 0, stunAt_ = 0;
        due_ = true;
        hurry();
    }
    if (!up_ && !here_) return;
    askStun(now);
    if (!peer_.id || now < pingAt_) return;
    if (up_) {
        pingAt_ = now + 0.4;
        return put(path_, kPing);
    }
    pingAt_ = now + (now - since_ < kHurry ? 0.2 : 5);
    const std::vector<Address> all = peer_.places;
    for (const Address& a : all) put(a, kPing);
}

}  // namespace f3net
