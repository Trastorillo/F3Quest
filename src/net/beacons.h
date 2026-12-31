// Balizas de ayuda en la misma wifi, sin emparejar antes. Quien pide ayuda avisa a toda la red de dónde está; quien busca
// pregunta un rato, se queda con las que contestan y las sigue hasta que se quitan o se pierden. Cada uno en su partida:
// aquí no se une nadie (eso es Link). Todo en el hilo que llama a update(), y nada espera.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "net/protocol.h"
#include "net/udp.h"

namespace f3net {

class Beacons {
public:
    static constexpr double kScan = 4;    // s que se busca
    static constexpr double kLost = 10;   // s sin oírla para darla por perdida: aguanta un corte corto de la wifi
    static constexpr double kEvery = 0.5; // s entre posiciones, a quien la sigue
    static constexpr size_t kMost = 4;    // balizas a la vez, y también quienes siguen la propia
    struct Config {
        uint32_t data = 0;        // huella de los datos (Hello::data)
        std::string address;      // del amigo, si la wifi no deja oír los avisos; vacía: solo avisar a todos
        uint16_t port = kPort;
        bool broadcast = true;
    };
    struct Found {
        uint32_t id = 0;
        Beacon beacon;
        Address at;
        double heard = 0;
    };
    // Lo que ha pasado desde la última vez (takeEvents)
    struct Event {
        enum What { kFound, kRemoved, kLost, kNone, kVersion, kData, kNoNetwork } what;
        std::string name;         // kFound, kRemoved, kLost
        uint32_t id = 0;
    };

    Beacons() = default;
    ~Beacons() { close(); }
    void setup(const Config& c) { cfg_ = c; }
    void via(Relay* r, Relay* second = nullptr) { udp_.via(r, 0, second); }  // también por internet
    void close();                 // quita la propia y deja de seguir a las demás

    // La baliza propia. false: no hay red, y no se pone
    bool raise(const Beacon& mine, bool onlineOnly = false);  // onlineOnly: que no se entere la red local
    void lower();
    bool raised() const { return raised_; }
    void move(const Beacon& mine) { if (raised_) mine_ = mine; }
    // Con sitio para dos, cada uno entra por su puerta: las de quien viene por internet, según su plaza. Beacon::door es la de la red local
    void doors(uint16_t first, uint16_t second) { online_[0] = first, online_[1] = second; }

    // Buscar: el resultado llega en takeEvents(), kFound por cada una y, si al acabar no hay ninguna, el porqué
    void scan(double now);
    bool scanning() const { return scanUntil_ > 0; }
    const std::vector<Found>& found() const { return found_; }
    void forgetOnline();          // las de internet, sin decir nada: se ha salido de esa sala
    std::vector<Event> takeEvents();

    void update(double now);
    bool busy() const { return raised_ || scanning() || !found_.empty(); }  // hace falta la red
    uint16_t port() const { return udp_.port(); }
    std::function<void(const std::string&)> log;

private:
    bool start();
    bool reachable() const;       // hay a quién avisar
    void toAll(const std::vector<uint8_t>& data);
    void toNearby(const std::vector<uint8_t>& data);  // a la red local
    std::vector<uint8_t> mineFor(const Address& to) const;
    void take(const Packet& k, const Address& from, double now);
    void say(const std::string& s) const { if (log) log(s); }
    struct Follower { uint32_t id; Address at; double heard; };

    Config cfg_;
    Udp udp_;
    Address manual_;
    uint32_t id_ = 0;
    bool raised_ = false, onlineOnly_ = false;
    Beacon mine_;
    uint16_t online_[2] = {};
    std::vector<Follower> followers_;
    std::vector<Found> found_;
    std::vector<uint32_t> told_;   // las que ya se han dicho en esta búsqueda
    std::vector<Event> events_;
    double scanUntil_ = 0, seekAt_ = 0, shoutAt_ = 0, tellAt_ = 0, reopenAt_ = 0;
    bool otherVersion_ = false, otherData_ = false;
};

}  // namespace f3net
