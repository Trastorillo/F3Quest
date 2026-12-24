#include "net/link.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
using SockLen = int;
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SockLen = socklen_t;
#endif

namespace f3net {
namespace {

constexpr double kHelloEvery = 1, kAnswerEvery = 0.2, kReopenEvery = 2, kRefusedShown = 5, kRefuseEvery = 1;
constexpr int kMaxPerUpdate = 64;  // paquetes por fotograma: una avalancha no para el juego

#ifdef _WIN32
int lastError() { return WSAGetLastError(); }
bool nothingYet(int e) { return e == WSAEWOULDBLOCK; }
// De un envío anterior al que nadie escuchaba, o demasiado grande: el enlace sigue valiendo
bool harmless(int e) { return e == WSAECONNRESET || e == WSAENETRESET || e == WSAEMSGSIZE; }
void closeHandle(intptr_t s) { closesocket(SOCKET(s)); }
void startNet() { static const int once = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d); }(); (void)once; }
#else
int lastError() { return errno; }
bool nothingYet(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == EINTR; }
bool harmless(int e) { return e == ECONNREFUSED || e == EMSGSIZE; }
void closeHandle(intptr_t s) { ::close(int(s)); }
void startNet() {}
#endif

struct Net { uint32_t ip, broadcast; };  // en orden de red

// Redes IPv4 encendidas que no son la del propio aparato
std::vector<Net> nets() {
    std::vector<Net> out;
#ifdef _WIN32
    startNet();
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return out;
    INTERFACE_INFO info[32];
    DWORD bytes = 0;
    if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, nullptr, 0, info, sizeof info, &bytes, nullptr, nullptr) == 0)
        for (DWORD i = 0; i < bytes / sizeof(INTERFACE_INFO); ++i) {
            if (!(info[i].iiFlags & IFF_UP) || (info[i].iiFlags & IFF_LOOPBACK)) continue;
            const uint32_t ip = info[i].iiAddress.AddressIn.sin_addr.s_addr, mask = info[i].iiNetmask.AddressIn.sin_addr.s_addr;
            out.push_back({ip, ip | ~mask});
        }
    closesocket(s);
#else
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) != 0) return out;
    for (ifaddrs* a = all; a; a = a->ifa_next) {
        if (!a->ifa_addr || !a->ifa_netmask || a->ifa_addr->sa_family != AF_INET) continue;
        if (!(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK)) continue;
        const uint32_t ip = reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr;
        const uint32_t mask = reinterpret_cast<sockaddr_in*>(a->ifa_netmask)->sin_addr.s_addr;
        out.push_back({ip, ip | ~mask});
    }
    freeifaddrs(all);
#endif
    return out;
}

uint32_t clockMs(double now) { return uint32_t(uint64_t(now * 1000)); }

}  // namespace

std::string Link::text(const Address& a, bool port) {
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&a.ip);
    char s[32];
    std::snprintf(s, sizeof s, port ? "%u.%u.%u.%u:%u" : "%u.%u.%u.%u", b[0], b[1], b[2], b[3], unsigned(a.port));
    return s;
}

bool Link::openSocket(std::string* error) {
    startNet();
    const auto s = socket(AF_INET, SOCK_DGRAM, 0);
#ifdef _WIN32
    if (s == INVALID_SOCKET) {
#else
    if (s < 0) {
#endif
        if (error) *error = "no se puede abrir la red (" + std::to_string(lastError()) + ")";
        return false;
    }
    socket_ = intptr_t(s);
    const int on = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(cfg_.port);
    if (bind(s, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0) {
        at.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0) {
            if (error) *error = "no hay ningún puerto libre (" + std::to_string(lastError()) + ")";
            closeSocket();
            return false;
        }
    }
    SockLen n = sizeof at;
    getsockname(s, reinterpret_cast<sockaddr*>(&at), &n);
    bound_ = ntohs(at.sin_port);
#ifdef _WIN32
    u_long nb = 1;
    const bool ok = ioctlsocket(s, FIONBIO, &nb) == 0;
#else
    const bool ok = fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK) == 0;
#endif
    if (!ok) {  // esperando a la red se pararían las gafas
        if (error) *error = "la red no admite no esperar";
        closeSocket();
        return false;
    }
    return true;
}

void Link::closeSocket() {
    if (socket_ != kNone) closeHandle(socket_);
    socket_ = kNone;
    bound_ = 0;
}

bool Link::open(const Config& c, std::string* error) {
    close();
    cfg_ = c;
    manual_ = {};
    if (!c.address.empty()) {
        std::string host = c.address;
        host.erase(std::remove(host.begin(), host.end(), ' '), host.end());
        long port = kPort;
        if (const size_t colon = host.find(':'); colon != std::string::npos) {
            port = std::strtol(host.c_str() + colon + 1, nullptr, 10);
            host.resize(colon);
        }
        in_addr a{};
        startNet();
        if (port <= 0 || port > 65535 || inet_pton(AF_INET, host.c_str(), &a) != 1) {
            if (error) *error = "dirección mal escrita: " + c.address;
            return false;
        }
        manual_ = {a.s_addr, uint16_t(port)};
    }
    std::random_device rd;
    do id_ = uint32_t(rd()); while (!id_);
    wanted_ = true;
    helloAt_ = answerAt_ = poseAt_ = reopenAt_ = refuseAt_ = 0, refusedAt_ = -100;
    seq_ = 0, stats_ = {};
    if (!openSocket(error)) return false;
    state_ = State::kSearching;
    return true;
}

void Link::close() {
    if (socket_ != kNone && peer_)
        for (int i = 0; i < 3; ++i) send(peerAt_, packBye(id_));  // alguno llegará
    drop();
    closeSocket();
    wanted_ = false;
    state_ = State::kOff;
}

void Link::drop() {
    peer_ = 0;
    peerAt_ = {};
    track_.clear();
    version_.clear();
    theirTime_ = 0, rtt_ = -1;
}

void Link::send(const Address& to, const std::vector<uint8_t>& data) {
    if (socket_ == kNone || !to.ip) return;
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = to.ip;
    at.sin_port = htons(to.port);
    // Si no sale (sin wifi, cola llena) se pierde, como cualquier otro: el siguiente va enseguida
#ifdef _WIN32
    const int n = sendto(SOCKET(socket_), reinterpret_cast<const char*>(data.data()), int(data.size()), 0, reinterpret_cast<sockaddr*>(&at), sizeof at);
#else
    const auto n = sendto(int(socket_), data.data(), data.size(), 0, reinterpret_cast<sockaddr*>(&at), sizeof at);
#endif
    if (n > 0) ++stats_.sent, stats_.sentBytes += uint64_t(n);
}

Hello Link::about() const {
    Hello h;
    h.role = cfg_.role, h.data = cfg_.data, h.heard = peer_, h.version = cfg_.version;
    return h;
}

// No se entra con ese: se apunta por qué y se le contesta, para que él también lo sepa
void Link::refuse(State why, const Address& to, double now) {
    if (!peer_) {
        static const char* const names[] = {"", "", "", "", "con otra versión del cooperativo", "con otros datos del juego", "con el mismo papel", "ya con otro"};
        if (now - refusedAt_ > kRefusedShown || refused_ != why) say("alguien en " + text(to, false) + " " + names[int(why)]);
        refused_ = why;
        refusedAt_ = now;
    }
    if (now < refuseAt_) return;
    refuseAt_ = now + kRefuseEvery;
    send(to, packHello(id_, about()));
}

void Link::hello(double now) {
    Hello h = about();
    // Si no se le oye ya no se está con él: que otro, o él mismo si ha vuelto a entrar, pueda unirse
    if (now - heard_ > PoseTrack::kLost) h.heard = 0;
    h.time = std::max(1u, clockMs(now));
    if (theirTime_) h.echo = theirTime_, h.held = uint16_t(std::clamp((now - theirTimeAt_) * 1000, 0.0, 65535.0));
    const std::vector<uint8_t> data = packHello(id_, h);
    if (peer_) send(peerAt_, data);
    // Sin amigo, o callado (puede haber vuelto con otra dirección): a todos
    if (!peer_ || now - heard_ > PoseTrack::kLost) {
        if (manual_.ip) send(manual_, data);
        if (cfg_.broadcast)
            for (const Net& n : nets()) send({n.broadcast, kPort}, data);
    }
}

void Link::take(const Packet& k, const Address& from, double now) {
    if (k.from == id_) return;  // el aviso propio, de vuelta
    if (k.kind == Kind::kHello) {
        if (k.from != peer_) {
            if (k.protocol != kProtocol) return refuse(State::kVersion, from, now);
            if (k.hello.role == cfg_.role) return refuse(State::kSameRole, from, now);
            if (k.hello.data && cfg_.data && k.hello.data != cfg_.data) return refuse(State::kData, from, now);
            if (peer_ && now - heard_ <= PoseTrack::kLost) return refuse(State::kBusy, from, now);  // ya se está con otro
            if (k.hello.heard && k.hello.heard != id_) return refuse(State::kBusy, from, now);      // lo está él
            drop();
            peer_ = k.from;
            say((cfg_.role == Role::kHost ? "invitado en " : "anfitrión en ") + text(from, true) + ", F3Quest " + k.hello.version);
            refusedAt_ = -100;
        } else if (k.hello.heard && k.hello.heard != id_) {
            drop();  // en un corte se ha unido a otro
            return refuse(State::kBusy, from, now);
        }
        peerAt_ = from;
        heard_ = now;
        version_ = k.hello.version;
        if (k.hello.time) theirTime_ = k.hello.time, theirTimeAt_ = now;
        if (k.hello.echo) {
            const int32_t ms = int32_t(clockMs(now) - k.hello.echo - k.hello.held);
            if (ms >= 0 && ms < 5000) rtt_ = float(ms);
        }
        if (k.hello.heard != id_ && now >= answerAt_) answerAt_ = now + kAnswerEvery, hello(now);  // aún no sabe que se le oye
        return;
    }
    if (k.from != peer_ || !(from == peerAt_)) return;
    if (k.kind == Kind::kBye) {
        say("el amigo se ha ido");
        drop();
        return;
    }
    heard_ = now;
    track_.add(k.seq, k.pose, now);
}

void Link::receive(double now) {
    for (int i = 0; i < kMaxPerUpdate; ++i) {
        uint8_t buf[kMaxPacket + 1];
        sockaddr_in at{};
        SockLen len = sizeof at;
#ifdef _WIN32
        const int n = recvfrom(SOCKET(socket_), reinterpret_cast<char*>(buf), int(sizeof buf), 0, reinterpret_cast<sockaddr*>(&at), &len);
#else
        const auto n = recvfrom(int(socket_), buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&at), &len);
#endif
        if (n < 0) {
            const int e = lastError();
            if (nothingYet(e)) return;
            if (harmless(e)) continue;
            say("la red ha fallado (" + std::to_string(e) + "): se abre otra vez");
            closeSocket();
            reopenAt_ = now + kReopenEvery;
            return;
        }
        ++stats_.received, stats_.receivedBytes += uint64_t(n);
        const Packet k = unpack(buf, size_t(n));
        if (k.kind == Kind::kBad) { ++stats_.bad; continue; }
        take(k, {at.sin_addr.s_addr, ntohs(at.sin_port)}, now);
    }
}

void Link::update(double now, const Pose* mine) {
    if (!wanted_) return;
    if (socket_ == kNone) {
        state_ = State::kOff;
        if (now < reopenAt_) return;
        reopenAt_ = now + kReopenEvery;
        if (!openSocket(nullptr)) return;
    }
    receive(now);
    if (socket_ == kNone) return;
    if (now >= helloAt_) helloAt_ = now + kHelloEvery, hello(now);
    if (peer_ && mine && now >= poseAt_) {
        // A ritmo fijo, sin acumular retraso si hubo un parón
        poseAt_ += 1 / double(kPoseHz);
        if (poseAt_ <= now) poseAt_ = now + 1 / double(kPoseHz);
        Pose p = *mine;
        p.time = clockMs(now);
        send(peerAt_, packPose(id_, ++seq_, p));
    }
    if (!peer_) state_ = now - refusedAt_ < kRefusedShown ? refused_ : State::kSearching;
    else if (now - heard_ > PoseTrack::kLost) state_ = State::kSilent;
    else state_ = track_.silence(now) <= PoseTrack::kLost ? State::kLinked : state_ == State::kLinked ? State::kSilent : State::kSearching;
}

std::string Link::myAddress() const {
    const std::vector<Net> all = nets();
    return all.empty() ? "" : text({all[0].ip, bound_}, bound_ != kPort && bound_);
}

std::string Link::friendAddress() const { return peer_ ? text(peerAt_, false) : ""; }

Link::Stats Link::stats() const {
    Stats s = stats_;
    s.poses = track_.received(), s.missed = track_.missed();
    return s;
}

}  // namespace f3net
