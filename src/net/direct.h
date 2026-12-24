// Conexión directa entre dos gafas de casas distintas, para que el servidor de salas (relay.h) solo las presente. Cada una
// pregunta a un servidor STUN (RFC 5389) con qué dirección se la ve desde fuera, se la cuenta a la otra por la sala junto con una
// clave, y las dos se escriben a la vez: así cada router deja pasar lo que llega de la otra. Lo que va directo va cifrado
// (seal.h). Si algún router no lo permite, todo sigue por el servidor. Lo lleva Relay; nada espera.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "net/seal.h"
#include "net/udp.h"

namespace f3net {

// Por donde salen y entran los paquetes: un puerto UDP, o una red de mentira en las pruebas
class Datagrams {
public:
    virtual ~Datagrams() = default;
    virtual bool open() = 0;
    virtual void close() = 0;
    virtual std::vector<Address> mine() = 0;    // en las redes propias, con su puerto
    virtual void send(const Address& to, const std::vector<uint8_t>& data) = 0;
    virtual bool receive(std::vector<uint8_t>& out, Address& from) = 0;
    virtual void lookUp(const std::string& host) = 0;  // sin esperar: el resultado, en found()
    virtual uint32_t found() = 0;               // 0: aún no
};
std::unique_ptr<Datagrams> makeDatagrams();

constexpr const char* kStunHost = "stun.cloudflare.com";
constexpr uint16_t kStunPort = 3478;

class Direct {
public:
    static constexpr double kAlive = 2;     // s sin respuesta: vuelta al servidor, y a intentarlo otra vez
    static constexpr double kHurry = 15;    // s intentándolo deprisa; después, de vez en cuando
    static constexpr size_t kMostPlaces = 8;

    // stun: vacío, solo dentro de la misma red
    void setup(std::unique_ptr<Datagrams> net, const std::string& stun) { net_ = std::move(net), stun_ = stun; }
    void start(bool host);                  // en una sala nueva
    void stop();
    void present(bool here);                // si el amigo está en la sala
    // Lo que se dicen por la sala: dónde está cada uno y su clave
    void takeOffer(const std::vector<uint8_t>& bytes);
    bool nextOffer(std::vector<uint8_t>& out);

    void update(double now, const std::function<void(size_t channel, std::vector<uint8_t> data)>& got);
    bool up() const { return up_; }
    void send(size_t channel, const std::vector<uint8_t>& data);
    std::string where() const { return path_.text(false); }
    bool knowsOutside() const { return outside_.ip != 0; }

private:
    struct Me { uint32_t id = 0; Key key{}; uint64_t sent = 0; } me_;
    struct Peer {
        uint32_t id = 0;
        Key key{};
        uint64_t top = 0;                   // el mayor número recibido, y cuáles de los 64 de antes
        uint64_t seen = 0;
        std::vector<Address> places;
    } peer_;
    void renew();
    void put(const Address& to, uint8_t what, const std::vector<uint8_t>& data = {});
    bool fresh(uint64_t n);
    void take(const std::vector<uint8_t>& m, const Address& from, const std::function<void(size_t, std::vector<uint8_t>)>& got);
    bool takeStun(const std::vector<uint8_t>& m, const Address& from);
    void askStun(double now);
    void hurry() { since_ = now_, pingAt_ = 0; }

    std::unique_ptr<Datagrams> net_;
    std::string stun_;
    bool on_ = false, host_ = false, here_ = false, up_ = false, due_ = false;
    double now_ = 0, since_ = 0, pingAt_ = 0, pongAt_ = -100, offerAt_ = 0, stunAt_ = 0;
    int stunTries_ = 0;
    uint8_t stunId_[12] = {};
    Address outside_, path_;
};

}  // namespace f3net
