// Viajar a la partida de un amigo (cooperativo): quien ha puesto la baliza deja una puerta abierta (un Link de anfitrión); quien
// viaja llama a ella, recibe el mundo del otro y entra con su propio personaje (GameWorld::visitGame). Mientras dura, los dos se
// ven, y el invitado va detrás del anfitrión. Al volver, su partida sigue como la dejó, con lo que lleve encima (friend_items.h). Los menús y los textos, en help_signal.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "net/follow.h"
#include "net/link.h"
#include "world/campaign.h"
#include "world/friend_items.h"

namespace f3 {

class GameWorld;

class FriendVisit {
public:
    static constexpr double kLost = 10;     // s sin saber del otro: se acabó
    static constexpr double kNoAnswer = 6;  // s llamando sin que conteste nadie
    static constexpr double kPatience = 60; // s esperando a que el otro pueda dejar entrar, o a que cargue un sitio
    static constexpr double kFallen = 1.5;  // s desde que cae hasta que se vuelve
    static constexpr double kDown = 5;      // s en el suelo, en una campaña, hasta que lo levantan
    static constexpr double kDownHelp = 20; // y si algún amigo puede levantarlo antes con un estimulante
    static constexpr double kChoosing = 300;  // s para elegir personaje
    static constexpr float kLeash = 8000;   // unidades (unos 115 m): más lejos no se va del anfitrión

    ~FriendVisit() { close(); }
    void setup(const std::string& version, uint32_t data) { version_ = version, data_ = data; }
    void via(f3net::Relay* r) { link_.via(r); }  // también por internet
    // La puerta de otro invitado (seat 1 o 2), que comparte partida con la del primero
    void share(FriendTrades* all, int seat) { all_ = all, seat_ = seat, items_.share(all, seat); }
    void close();                           // sin avisos (se cierra la app). No devuelve a la partida propia

    // Anfitrión: con la baliza puesta, la puerta está abierta
    void openDoor(const std::string& myName);
    void closeDoor();                       // echa al invitado, si lo hay
    uint16_t door() const { return role_ == kHost && !link_.friendId() ? link_.port() : uint16_t(0); }

    // Invitado: door, la dirección del amigo con su puerta
    // own: con el personaje de su partida, que vuelve a ella con lo que gane y gaste. Si no, con el del online (hero)
    void travel(const std::string& friendName, const f3net::Address& door, const std::string& myName, bool own = true, bool look = false, bool party = false);
    // La campaña entre todos (world/campaign.h). El anfitrión, antes de que llegue nadie: la abre para ella. El invitado (party): con un
    // personaje de los de esa partida, que elige al entrar; lo que le pase se guarda allí, y el suyo se queda en casa como estaba
    void forParty(bool on) { party_ = on; }
    bool party() const { return party_ && together(); }
    uint32_t member() const { return member_; }  // cuál lleva
    std::function<bool(const Campaign::Member&)> mayPick;      // el anfitrión: si este invitado puede llevar ese
    std::function<std::string()> owner;                        // y de qué gafas es
    // look: Port Dev acude a un Live Report. Solo mira (FriendItems, CombatHooks), y su personaje vuelve como se fue. El anfitrión, antes de que llegue
    void lookOnly(bool on) { look_ = on; }
    bool looking() const { return look_; }
    void friendIsDev(bool on) { dev_ = on; }
    bool friendIsDev() const { return dev_ && together(); }
                 // lo ha dicho el servidor: lleva la insignia
    bool own() const { return own_; }
    // En una campaña, al caído lo levanta cualquiera con un estimulante (HelpSignal::raise)
    bool fallen() const { return party_ && role_ == kThere && fellAt_ >= 0; }      // uno mismo
    bool guestDown() const { return party_ && met_ && guestDown_; }                // el anfitrión: este invitado
    void raise();                                                                  // el anfitrión, a este
    void askRaise(int other);                                                      // un invitado, a otro
    void tellDown(int other, bool down);                                           // el anfitrión a este: cómo está otro
    std::function<void(bool down)> guestFalls;                                     // el anfitrión
    std::function<void(int other)> wantsRaise;
    std::function<void(int other, bool down)> otherFalls;                          // el invitado
    void goBack() { if (role_ == kThere) back_ = true; }

    bool calling() const { return role_ == kCalling; }
    bool away() const { return role_ == kThere; }            // en la partida del amigo
    bool guestHere() const { return role_ == kHost && met_; }
    bool together() const { return away() || guestHere(); }
    bool busy() const { return role_ != kOff; }              // hace falta la red
    std::string friendName() const { return dev_ ? friend_ + " [PORT DEV]" : friend_; }  // para enseñarlo
    const std::string& plainName() const { return friend_; }
    void callFriend(const std::string& name) { if (role_ == kHost && !name.empty()) alias_ = friend_ = name; }  // se lo ha puesto al llegar
    std::vector<uint8_t> takeLook() { return link_.takeLook(); }
    void sendLook(const std::vector<uint8_t>& look) { link_.post(look); }

    // En cada fotograma. w: nullptr si no hay partida. ready: el sitio del jugador está cargado. mine: su postura, o nullptr
    void update(double now, GameWorld* w, bool ready, const f3net::Pose* mine);
    // El otro, si está a la vista (en el mismo sitio)
    bool friendPose(f3net::Pose& out) const { return seen_ ? (out = pose_, true) : false; }
    // Dónde está el otro, aunque sea en otro sitio o esté cargando (lo último que se supo)
    bool friendPlace(f3net::Pose& out) const { return together() && last_.place ? (out = last_, true) : false; }
    const f3net::Link& link() const { return link_; }
    // Con varios invitados. El anfitrión: heardFrom, lo que llega de este y tienen que ver los otros, y pasarle lo de ellos. El invitado:
    // dónde está cada uno de los otros (who: 0 o 1), si se le ve, y lo que se cuenta de él
    void heardFrom(std::function<void(f3net::Kind, const std::vector<uint8_t>&)> f) { link_.heardFrom = std::move(f); }
    void passOn(const std::vector<uint8_t>& packet, int who) { if (guestHere()) link_.passOn(packet, who); }
    void sendOther(const f3net::Other& o) { if (guestHere()) link_.post(f3net::packOther(o)); }
    std::vector<f3net::Other> takeOther() { return link_.takeOther(); }
    static constexpr int kOthers = f3net::Link::kOthers;
    std::vector<f3net::VoiceFrame> takeOtherVoice(int who) { return link_.takeOtherVoice(who); }
    bool otherPlace(f3net::Pose& out, int who) const { return away() && other_[who].place ? (out = other_[who], true) : false; }
    bool otherPose(f3net::Pose& out, int who) const { return otherSeen_[who] ? (out = other_[who], true) : false; }
    // Que lo de estar juntos lo cuente este
    void leads(bool on) { leads_ = on; }
    std::vector<f3net::Debug> takeDebug() { return link_.takeDebug(); }
    void sendDebug(const f3net::Debug& d) { if (together()) link_.post(f3net::packDebug(d)); }
    std::string takeMeta() { return link_.takeMeta(); }
    void sendMeta(const std::string& name) { if (together()) link_.post(f3net::packMeta(name)); }
    // Chat de voz
    void sendVoiceOn(bool on) { if (together()) link_.post(f3net::packVoiceOn(on)); }
    int friendVoice() const { return link_.voiceOn(); }
    void sendVoice(const std::vector<f3net::VoiceFrame>& frames) { if (together()) link_.sendVoice(frames); }
    std::vector<f3net::VoiceFrame> takeVoice() { return link_.takeVoice(); }
    FriendItems& items() { return items_; }

    enum class News {
        kNoAnswer, kWait, kVersion, kData, kBusy, kFailed,  // no se viaja (kWait: todavía no)
        kBadMoment,                         // why dice por qué
        kArrived, kBack, kEnded, kLostHost, // invitado: ha llegado, ha vuelto, el otro ha terminado, o se ha perdido
        kFell,                              // invitado: lo han tumbado, y ha vuelto
        kNobody, kTaken, kDowned, kRaised, kAgain,   // en una campaña: no ha elegido a nadie, ese ya lo lleva otro, lo han tumbado, lo ha levantado un amigo, y el anfitrión ha cargado
        kGuestHere, kGuestLeft, kGuestLost, kGuestFell
    };
    std::function<void(News, const std::string& why)> tell;
    // La partida propia, para guardarla: justo antes de irse y, si se ha ido con su personaje, cuando cambia algo y al volver.
    // Con el del online vuelve tal cual
    std::function<void(const std::vector<uint8_t>& mine)> keep;
    // El personaje del online, el que va a las partidas de los demás: el que haya (vacío: aún no hay, y se hace al llegar), y el
    // que hay que guardar cuando cambia algo y al volver
    std::function<std::vector<uint8_t>()> hero;
    std::function<void(const std::vector<uint8_t>& hero)> keepHero;
    std::function<void()> loaded;                                    // el mundo ha cambiado entero (se ha ido o ha vuelto)
    std::function<void(const f3net::Pose& host)> beside;             // ponerse al lado del anfitrión
    std::function<bool(const f3net::Pose& host)> takeAboard;         // el anfitrión va en el Vertibird: subirse con él. false: no se puede
    std::function<void(const std::string&)> log;
    std::function<void(const f3net::Actors&)> sawActors;             // para grabarlo (tools/f3internet.cpp)

private:
    enum Role { kOff, kHost, kCalling, kThere } role_ = kOff;
    void stop();
    void host(double now, GameWorld* w);
    void call(double now, GameWorld* w, bool ready);
    void there(double now, GameWorld* w, bool ready);
    void home(GameWorld& w, News why);
    void say(News n, const std::string& why = "") const { if (tell) tell(n, why); }

    std::string version_, friend_, myName_;
    uint32_t data_ = 0, loads_ = 0;
    f3net::Link link_;
    f3net::Follow follow_;
    FriendItems items_;
    double actorsAt_ = 0, fellAt_ = -1, whaleAt_ = 0;
    double health_ = 0;                     // la que tenía al llegar
    void saveHero(GameWorld& w);
    bool own_ = true, look_ = false, dev_ = false;
    std::vector<uint8_t> keptHero_;         // lo último que se ha guardado
    bool making_ = false;                   // aún lo está haciendo
    // La campaña
    bool party_ = false, again_ = false;    // again_: el anfitrión ha cargado otra partida, y se vuelve a entrar
    uint32_t member_ = 0, picked_ = 0;      // el elegido, y el que falta que confirme
    bool asked_ = false;
    double pickedAt_ = 0;
    Campaign campaign_;
    f3net::Pieces heroIn_;
    std::vector<f3net::Party> news_;        // lo que ha pasado allí mientras se entra
    bool choose(double now, GameWorld& w);  // true: ya se sabe con quién
    void mail(double now, GameWorld* w);
    std::string alias_;                     // cómo se llama el personaje del otro: callFriend
    bool guestFell_ = false;
    bool guestDown_ = false, mayHelp_ = false, raised_ = false;  // mayHelp_: el anfitrión sabe que ha caído
    void standUp(GameWorld& w);
    std::vector<uint8_t> home_, world_;     // la partida propia, y la del amigo recién llegada
    f3net::Pose pose_, last_, other_[kOthers];
    bool otherSeen_[kOthers] = {}, leads_ = true;
    FriendTrades* all_ = nullptr;
    int seat_ = 0;
    bool heard_ = false, seen_ = false, met_ = false, back_ = false, told_ = false;
    static constexpr double kBoard = 4;     // s para sentarlo desde que llega: el aparato se sabe un poco después que la postura, y puede no estar listo
    bool fresh_ = false;                    // recién llegado: si el anfitrión va en el Vertibird, aunque esté posado, entra sentado
    double boardAt_ = -1;                   // desde cuándo se intenta
    double since_ = -1, stuck_ = -1, farAt_ = -100;
    double backAt_ = -1, keptAt_ = -100;
    double cutAt_ = -100;  // último corte: al volver llega de golpe lo atrasado, también una despedida que no es querida
};

}  // namespace f3
