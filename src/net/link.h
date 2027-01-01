// Cooperativo, fase 1: enlace directo entre dos gafas de la misma wifi, por UDP y sin servidor. Cada una avisa de que está
// a toda la red local; en cuanto una oye a la otra le contesta solo a ella, y empiezan a enviarse la postura. Todo en el
// hilo que llama a update(): los envíos son de unos 100 bytes y nada espera.
// Para viajar a la partida del amigo (world/friend_visit.h), además, el invitado pide el mundo del anfitrión y le llega a trozos.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "net/party.h"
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

    void via(Relay* r) { udp_.via(r, 1); }  // también por internet, si la dirección del amigo es Address::relay()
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
    bool friendRelayed() const { return peer_ && peerAt_.relayed(); }  // por internet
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
    void newWorld() { forgetWorld(); }  // el anfitrión: el que dio ya no vale
    std::vector<Party> takeParty() { return std::exchange(partyIn_, {}); }  // net/party.h
    bool toldToWait() const { return waiting_; }
    float worldProgress() const { return pieces_.empty() ? 0.0f : 1 - float(missing_) / float(pieces_.size()); }
    bool takeWorld(std::vector<uint8_t>& out);

    // Recados (deal.h): llegan todos, una vez y en orden, aunque se pierdan paquetes, mientras se siga con el mismo amigo
    void sendActors(const Actors& actors);
    std::vector<Fight> takeFight() { return std::move(fightIn_); }
    std::string takeMeta() { return std::exchange(metaIn_, {}); }  // el nombre de Meta que ha enseñado; vacío: nada nuevo
    std::vector<Debug> takeDebug() { return std::exchange(debugIn_, {}); }  // de o para Port Dev; quien lo recoge mira si toca
    std::vector<uint8_t> takeLook() { return std::exchange(lookIn_, {}); }  // cómo es el otro (look.h); vacío: nada nuevo
    // Chat de voz (voice.h): va suelto, como la postura. voiceOn: si el otro lo tiene puesto; -1: no lo ha dicho (una versión de antes)
    void sendVoice(const std::vector<VoiceFrame>& frames);
    std::vector<VoiceFrame> takeVoice() { return std::exchange(voiceIn_, {}); }
    int voiceOn() const { return voiceOn_; }
    // Con varios invitados. El anfitrión: heardFrom, cada paquete de este que tienen que ver los otros (postura, dedos, voz), y pasarle los
    // de ellos. El invitado: dónde está cada uno de los otros (who: 0 o 1), su voz, y lo que se cuenta de él
    std::function<void(Kind, const std::vector<uint8_t>&)> heardFrom;
    void passOn(const std::vector<uint8_t>& packet, int who = 0);
    static constexpr int kOthers = kGuests - 1;
    static constexpr double kRadioEvery = 0.5;  // s entre una vez y otra de decir qué emisora suena
    bool otherPose(double now, Pose& out, int who = 0) const { return peer_ && others_[who].track.at(now, out); }
    std::vector<VoiceFrame> takeOtherVoice(int who = 0) { return std::exchange(others_[who].voice, {}); }
    std::vector<Other> takeOther() { return std::exchange(otherIn_, {}); }
    Actors takeActors() { Actors result; std::swap(result, latest_); return result; }
    void post(std::vector<uint8_t> bytes);
    bool allHeard() const { return mailOut_.empty(); }      // no queda ninguno sin respuesta
    std::vector<std::vector<uint8_t>> takeMail() { return std::move(mailIn_); }  // los que han llegado, también si se acaba de ir
    std::vector<std::vector<uint8_t>> takeUnheard() { return std::move(unheard_); }  // los que se quedaron sin llegar al irse

private:
    void send(const Address& to, const std::vector<uint8_t>& data);
    void hello(double now);
    void receive(double now);
    void throwAway();
    void take(const Packet& k, const Address& from, double now);
    void drop();
    void takeOtherPacket(const std::vector<uint8_t>& inner, int who, double now);
    void refuse(State why, const Address& to, double now);
    void takeWorldPart(const Packet& k, double now);
    void wantWorld(double now);
    void forgetWorld();
    void takeMailPart(const Packet& k, double now);
    void sendMail(double now);
    Hello about() const;
    void say(const std::string& s) const { if (log) log(s); }

    Config cfg_;
    bool wanted_ = false;
    Udp udp_;
    uint32_t id_ = 0, peer_ = 0, seq_ = 0;
    Address peerAt_, manual_;
    PoseTrack track_;
    struct OtherGuest { PoseTrack track; uint32_t id = 0; std::vector<VoiceFrame> voice; } others_[kOthers];
    std::vector<Other> otherIn_;
    State state_ = State::kOff;
    std::string version_, name_;
    double now_ = -1, heard_ = 0, helloAt_ = 0, answerAt_ = 0, poseAt_ = 0, fingersAt_ = 0, reopenAt_ = 0, refusedAt_ = -100, refuseAt_ = 0;
    double radioAt_ = 0;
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
    // Recados: los que salen (el primero es el outSeq_ + 1) y los que llegan
    std::deque<std::vector<uint8_t>> mailOut_;
    std::vector<uint8_t> lookIn_;
    std::vector<std::vector<uint8_t>> mailIn_, unheard_;
    std::map<uint32_t, std::vector<uint8_t>> early_;  // han llegado antes que los que van delante
    uint32_t outBox_ = 0, outSeq_ = 0, inBox_ = 0, inSeq_ = 0;
    size_t mailSent_ = 0;                // de los que salen, los ya enviados y sin respuesta
    double mailAt_ = 0;
    Actors latest_;
    std::vector<Fight> fightIn_;
    std::string metaIn_;
    std::vector<Debug> debugIn_;
    std::vector<Party> partyIn_;
    std::vector<VoiceFrame> voiceIn_;
    int voiceOn_ = -1;
    uint32_t actorsSent_ = 0, actorsSeen_ = 0;
};

}  // namespace f3net
