// Cooperativo, fase 1: enlace directo entre dos gafas de la misma wifi, por UDP y sin servidor. Cada una avisa de que está
// a toda la red local; en cuanto una oye a la otra le contesta solo a ella, y empiezan a enviarse la postura. Todo en el
// hilo que llama a update(): los envíos son de unos 100 bytes y nada espera.
// Para viajar a la partida del amigo (world/friend_visit.h), además, el invitado pide el mundo del anfitrión y le llega a trozos.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "net/pose_track.h"
#include "net/protocol.h"
#include "net/udp.h"

namespace f3net {

class Link {
public:
    struct Config {
        Role role = Role::kHost;
        std::string version;     // de F3Quest: solo para decirla
        std::string name;        // del jugador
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
    bool isOpen() const { return udp_.isOpen(); }
    uint16_t port() const { return udp_.port(); }
    std::string myAddress() const;       // en la red local, "192.168.1.20"; vacía si no hay
    std::string friendAddress() const;   // vacía si no hay
    std::string friendVersion() const { return version_; }
    std::string friendName() const { return name_; }
    double silence(double now) const { return peer_ ? now - heard_ : 0; }  // s sin saber nada de él
    // Número del amigo (0: ninguno). Cambia si cierra la app y vuelve a entrar; con un corte de la wifi, no
    uint32_t friendId() const { return peer_; }
    Role role() const { return cfg_.role; }
    float rttMs() const { return rtt_; }  // ida y vuelta de la última medida; -1: ninguna
    struct Stats { uint64_t sent = 0, received = 0, sentBytes = 0, receivedBytes = 0, bad = 0; uint32_t poses = 0, missed = 0; };
    Stats stats() const;
    std::function<void(const std::string&)> log;

    // El mundo del anfitrión. Él: si se lo han pedido y aún no lo ha dado, y darlo. Vale mientras dure ese invitado
    bool worldAsked() const { return peer_ && asked_ && worldOut_.empty(); }
    void giveWorld(std::vector<uint8_t> bytes);
    // El invitado: pedirlo, si le han dicho que espere, cuánto ha llegado (0-1) y recogerlo entero (una vez)
    void askWorld() { asking_ = true; }
    bool toldToWait() const { return waiting_; }
    float worldProgress() const { return pieces_.empty() ? 0.0f : 1 - float(missing_) / float(pieces_.size()); }
    bool takeWorld(std::vector<uint8_t>& out);

private:
    void send(const Address& to, const std::vector<uint8_t>& data);
    void hello(double now);
    void receive(double now);
    void take(const Packet& k, const Address& from, double now);
    void drop();
    void refuse(State why, const Address& to, double now);
    void takeWorldPart(const Packet& k, double now);
    void wantWorld(double now);
    void forgetWorld();
    Hello about() const;
    void say(const std::string& s) const { if (log) log(s); }

    Config cfg_;
    bool wanted_ = false;
    Udp udp_;
    uint32_t id_ = 0, peer_ = 0, seq_ = 0;
    Address peerAt_, manual_;
    PoseTrack track_;
    State state_ = State::kOff;
    std::string version_, name_;
    double heard_ = 0, helloAt_ = 0, answerAt_ = 0, poseAt_ = 0, reopenAt_ = 0, refusedAt_ = -100, refuseAt_ = 0;
    State refused_ = State::kSearching;
    uint32_t theirTime_ = 0;
    double theirTimeAt_ = 0;
    float rtt_ = -1;
    Stats stats_;
    // El mundo que se da (anfitrión) y el que llega (invitado)
    bool asked_ = false, asking_ = false, waiting_ = false;
    std::vector<uint8_t> worldOut_, worldIn_;
    uint32_t outId_ = 0, inId_ = 0;
    std::vector<bool> pieces_;           // los que han llegado
    size_t missing_ = 0;
    std::vector<uint16_t> batchOf_;      // los de la última petición
    double wantAt_ = 0;
};

}  // namespace f3net
