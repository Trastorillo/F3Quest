// Un puerto UDP que no espera nunca (PC y gafas), y las redes del aparato. Lo usan el enlace (link.h) y las balizas (beacons.h).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "net/protocol.h"

namespace f3net {

class Relay;

constexpr uint16_t kPort = 28712;

struct Address {
    uint32_t ip = 0;  // en orden de red
    uint16_t port = 0;
    bool operator==(const Address& o) const { return ip == o.ip && port == o.port; }
    std::string text(bool withPort) const;
    // "192.168.1.20" o con ":puerto" (si no, kPort). false: mal escrita
    static bool parse(std::string s, Address& out);
    bool relayed() const;                    // el amigo de internet (relay.h)
    static Address relay(int seat = 0);      // 240.0.0.1, y los demás invitados, 240.0.0.2 y 3: de las que no son de nadie
    int seat() const;                        // cuál de ellas es, o -1
};

struct Net { uint32_t ip, broadcast; };  // en orden de red
std::vector<Net> nets();                 // redes IPv4 encendidas que no son la del propio aparato

class Udp {
public:
    Udp() = default;
    ~Udp() { close(); }
    Udp(const Udp&) = delete;
    Udp& operator=(const Udp&) = delete;
    // Además de la red local, por internet (relay.h): lo que va a Address::relay(), y lo que llega de ella
    // seat: las otras plazas de la sala (Relay::hostSeat), por Address::relay(seat)
    void via(Relay* r, size_t channel, int seat = 0) { relay_[seat] = r, channel_ = channel; }
    bool friendOnline(int seat = 0) const;   // hay alguien al otro lado
    // Si el puerto está cogido, otro cualquiera. false: motivo en error
    bool open(uint16_t port, std::string* error);
    void close();
    bool isOpen() const { return socket_ != kNone; }
    uint16_t port() const { return bound_; }
    // Bytes enviados. 0: no ha salido (sin wifi, cola llena) y se pierde, como cualquier otro
    size_t send(const Address& to, const std::vector<uint8_t>& data, bool sure = false);  // sure: como en Relay
    enum class Got { kPacket, kNothing, kSkip, kBroken };  // kSkip: seguir leyendo; kBroken: cerrar y abrir otra vez
    Got receive(uint8_t* buf, size_t size, size_t& n, Address& from, int* error);

private:
    static constexpr intptr_t kNone = -1;
    intptr_t socket_ = kNone;
    uint16_t bound_ = 0;
    Relay* relay_[kGuests] = {};
    size_t channel_ = 0;
};

}  // namespace f3net
