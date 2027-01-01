#include "net/udp.h"

#include "net/relay.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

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

}  // namespace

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

std::string Address::text(bool withPort) const {
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&ip);
    char s[32];
    std::snprintf(s, sizeof s, withPort ? "%u.%u.%u.%u:%u" : "%u.%u.%u.%u", b[0], b[1], b[2], b[3], unsigned(port));
    return s;
}

bool Address::parse(std::string host, Address& out) {
    host.erase(std::remove(host.begin(), host.end(), ' '), host.end());
    long port = kPort;
    if (const size_t colon = host.find(':'); colon != std::string::npos) {
        port = std::strtol(host.c_str() + colon + 1, nullptr, 10);
        host.resize(colon);
    }
    in_addr a{};
    startNet();
    if (port <= 0 || port > 65535 || inet_pton(AF_INET, host.c_str(), &a) != 1) return false;
    out = {uint32_t(a.s_addr), uint16_t(port)};
    return true;
}

Address Address::relay(int seat) {
    static const std::array<Address, kGuests> at = [] {
        std::array<Address, kGuests> a;
        for (int i = 0; i < kGuests; ++i) parse("240.0.0." + std::to_string(1 + i), a[size_t(i)]);
        return a;
    }();
    return at[size_t(seat)];
}
int Address::seat() const {
    for (int i = 0; i < kGuests; ++i)
        if (ip == relay(i).ip) return i;
    return -1;
}
bool Address::relayed() const { return seat() >= 0; }

bool Udp::friendOnline(int seat) const { return relay_[seat] && relay_[seat]->friendHere(); }

bool Udp::open(uint16_t port, std::string* error) {
    close();
    for (Relay* r : relay_)
        if (r) r->clear(channel_);  // lo que quedara de otra vez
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
    at.sin_port = htons(port);
    if (bind(s, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0) {
        at.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0) {
            if (error) *error = "no hay ningún puerto libre (" + std::to_string(lastError()) + ")";
            close();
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
        close();
        return false;
    }
    return true;
}

void Udp::close() {
    if (socket_ != kNone) closeHandle(socket_);
    socket_ = kNone;
    bound_ = 0;
}

size_t Udp::send(const Address& to, const std::vector<uint8_t>& data, bool sure) {
    if (socket_ == kNone || !to.ip) return 0;
    if (to.relayed()) {
        Relay* r = relay_[to.seat()];
        return r ? r->send(channel_, data, sure) : 0;
    }
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = to.ip;
    at.sin_port = htons(to.port);
#ifdef _WIN32
    const int n = sendto(SOCKET(socket_), reinterpret_cast<const char*>(data.data()), int(data.size()), 0, reinterpret_cast<sockaddr*>(&at), sizeof at);
#else
    const auto n = sendto(int(socket_), data.data(), data.size(), 0, reinterpret_cast<sockaddr*>(&at), sizeof at);
#endif
    return n > 0 ? size_t(n) : 0;
}

Udp::Got Udp::receive(uint8_t* buf, size_t size, size_t& got, Address& from, int* error) {
    if (socket_ == kNone) return Got::kNothing;
    for (int seat = 0; seat < kGuests; ++seat) {
        std::vector<uint8_t> m;
        if (!relay_[seat] || !relay_[seat]->receive(channel_, m)) continue;
        if (m.size() > size) return Got::kSkip;
        std::copy(m.begin(), m.end(), buf);
        got = m.size();
        from = Address::relay(seat);
        return Got::kPacket;
    }
    sockaddr_in at{};
    SockLen len = sizeof at;
#ifdef _WIN32
    const int n = recvfrom(SOCKET(socket_), reinterpret_cast<char*>(buf), int(size), 0, reinterpret_cast<sockaddr*>(&at), &len);
#else
    const auto n = recvfrom(int(socket_), buf, size, 0, reinterpret_cast<sockaddr*>(&at), &len);
#endif
    if (n < 0) {
        const int e = lastError();
        if (nothingYet(e)) return Got::kNothing;
        if (harmless(e)) return Got::kSkip;
        if (error) *error = e;
        return Got::kBroken;
    }
    got = size_t(n);
    from = {uint32_t(at.sin_addr.s_addr), ntohs(at.sin_port)};
    if (from.relayed()) return Got::kSkip;
    return Got::kPacket;
}

}  // namespace f3net
