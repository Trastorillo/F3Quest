// Cooperativo, fase 1: enlace directo entre dos gafas de la misma wifi, por UDP y sin servidor. Cada una avisa de que está
// a toda la red local; en cuanto una oye a la otra le contesta solo a ella, y empiezan a enviarse la postura. Todo en el
// hilo que llama a update(): los envíos son de unos 100 bytes y nada espera.
#pragma once
#include <cstdint>
#include <functional>
#include <string>

#include "net/pose_track.h"
#include "net/protocol.h"

namespace f3net {

class Link {
public:
    static constexpr uint16_t kPort = 28712;
    struct Config {
        Role role = Role::kHost;
        std::string version;     // de F3Quest: solo para decirla
        uint32_t data = 0;       // huella de los datos
        std::string address;     // del amigo, si no se le encuentra ("192.168.1.20" o con ":puerto"); vacía: avisar a todos
        uint16_t port = kPort;   // si está cogido, otro cualquiera (el amigo responde al que sea)
        bool broadcast = true;
    };
    enum class State {
        kOff,        // sin red, o sin abrir
        kSearching,  // nadie aún
        kLinked,     // se reciben posturas
        kSilent,     // había amigo y no llega nada (PoseTrack::kLost)
        kVersion,    // ha contestado alguien con otra versión del cooperativo
        kData,       // o con otros datos del juego
        kSameRole,   // o con el mismo papel: dos anfitriones o dos invitados
        kBusy        // o ya está con otro
    };

    Link() = default;
    ~Link() { close(); }
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    // false: motivo en error. Si la red falla más tarde se reintenta solo
    bool open(const Config& c, std::string* error = nullptr);
    void close();                 // se despide del otro
    // En cada fotograma. now: reloj propio (s). mine: la postura de ahora (time lo pone el enlace), o nullptr si no hay
    void update(double now, const Pose* mine);

    State state() const { return state_; }
    // El amigo, para pintarlo. false: no está
    bool friendPose(double now, Pose& out) const { return peer_ && track_.at(now, out); }
    bool isOpen() const { return socket_ != kNone; }
    uint16_t port() const { return bound_; }
    std::string myAddress() const;       // en la red local, "192.168.1.20"; vacía si no hay
    std::string friendAddress() const;   // vacía si no hay
    std::string friendVersion() const { return version_; }
    // Número del amigo (0: ninguno). Cambia si cierra la app y vuelve a entrar; con un corte de la wifi, no
    uint32_t friendId() const { return peer_; }
    Role role() const { return cfg_.role; }
    float rttMs() const { return rtt_; }  // ida y vuelta de la última medida; -1: ninguna
    struct Stats { uint64_t sent = 0, received = 0, sentBytes = 0, receivedBytes = 0, bad = 0; uint32_t poses = 0, missed = 0; };
    Stats stats() const;
    std::function<void(const std::string&)> log;

private:
    static constexpr intptr_t kNone = -1;
    struct Address { uint32_t ip = 0; uint16_t port = 0; bool operator==(const Address& o) const { return ip == o.ip && port == o.port; } };
    bool openSocket(std::string* error);
    void closeSocket();
    void send(const Address& to, const std::vector<uint8_t>& data);
    void hello(double now);
    void receive(double now);
    void take(const Packet& k, const Address& from, double now);
    void drop();
    void refuse(State why, const Address& to, double now);
    Hello about() const;
    void say(const std::string& s) const { if (log) log(s); }
    static std::string text(const Address& a, bool port);

    Config cfg_;
    bool wanted_ = false;
    intptr_t socket_ = kNone;
    uint16_t bound_ = 0;
    uint32_t id_ = 0, peer_ = 0, seq_ = 0;
    Address peerAt_, manual_;
    PoseTrack track_;
    State state_ = State::kOff;
    std::string version_;
    double heard_ = 0, helloAt_ = 0, answerAt_ = 0, poseAt_ = 0, reopenAt_ = 0, refusedAt_ = -100, refuseAt_ = 0;
    State refused_ = State::kSearching;
    uint32_t theirTime_ = 0;
    double theirTimeAt_ = 0;
    float rtt_ = -1;
    Stats stats_;
};

}  // namespace f3net
