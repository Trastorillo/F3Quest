// La baliza de ayuda en la partida (cooperativo): las dos líneas de la pausa, lo que se le dice al jugador y pasar a la
// partida las balizas encontradas (marca en el mapa y emisora, GameWorld::setFriends). La red, en net/beacons.h. Desde el mapa se
// viaja a la partida del amigo, y desde la pausa se vuelve (friend_visit.h).
// Por internet es la misma baliza: además de la red local, se abre una sala con un código (net/relay.h), que se ve en la pausa;
// el amigo lo escribe, y desde ahí todo va igual.
// Lo mismo en las gafas (android/main.cpp) y en el PC (f3info red baliza).
#pragma once
#include <functional>
#include <map>
#include <string>

#include "net/beacons.h"
#include "net/relay.h"
#include "world/friend_visit.h"

namespace f3 {

class CharacterSystem;
class GameWorld;

// Todos los textos de la baliza, aquí para cambiarlos fácil. SEND, REMOVE y DETECT, confirmados por Trasto
namespace help_text {
constexpr const char* kSend = "SEND HELP BEACON";
constexpr const char* kRemove = "REMOVE HELP BEACON";
constexpr const char* kDetect = "DETECT FRIEND BEACONS";
constexpr const char* kSearching = "SEARCHING";
constexpr const char* kEnter = "ENTER FRIEND CODE";
constexpr const char* kConnecting = "CONNECTING";
constexpr const char* kSent = "Help beacon sent. Friends on this Wi-Fi can detect it.";
constexpr const char* kTakenBack = "Help beacon removed.";
constexpr const char* kLooking = "Searching for friend beacons...";
constexpr const char* kNone = "No friend beacons detected.";
constexpr const char* kNoNetwork = "No network. Turn on the Wi-Fi.";
constexpr const char* kNotYet = "You cannot do that yet";
constexpr const char* kVersion = "Another headset was detected, but it has a different version of F3Quest. Update both.";
constexpr const char* kData = "A friend beacon was detected, but it has different game data. Both need the same DLC.";
inline std::string station(const std::string& name) { return name + " Emergency Frequency"; }  // como las del juego
inline std::string sos(const std::string& name) { return "SOS. This is " + name + ". Requesting help."; }
inline std::string mark(const std::string& name) { return name + "'s help beacon"; }
inline std::string found(const std::string& name) { return "Friend beacon detected: " + name + ". Added to your map and radio."; }
inline std::string away(const std::string& name) { return "Friend beacon detected: " + name + ". Added to your radio, but it is not on your map."; }
inline std::string moved(const std::string& name, bool onMap) { return name + (onMap ? "'s help beacon is back on your map." : "'s help beacon is no longer on your map."); }
inline std::string removed(const std::string& name) { return name + " has removed the help beacon."; }
inline std::string lost(const std::string& name) { return "Signal lost: " + name + "'s help beacon."; }
// Por internet
constexpr const char* kCodeTitle = "FRIEND CODE";  // el del teclado
constexpr const char* kCalling = "Connecting to your friend...";
constexpr const char* kNoServer = "No internet connection. Only friends on this Wi-Fi can detect your help beacon.";
constexpr const char* kNoInternet = "No internet connection. Try again later.";
inline std::string code(const std::string& c) { return "Your friend code is " + c + ". Friends elsewhere can enter it from the pause menu."; }
inline std::string nobody(const std::string& c) { return "No help beacon with the code " + c + "."; }
inline std::string codeFull() { return "Your friend already has company."; }
// Viajar a su partida. kBack es de Trasto
constexpr const char* kBack = "BACK TO MY OWN BUSINESS";
constexpr const char* kHome = "Back to your own business.";
constexpr const char* kNotNow = "You cannot travel to your friend right now";
constexpr const char* kVisitVersion = "Your friend has a different version of F3Quest. Update both.";
constexpr const char* kVisitData = "Your friend has different game data. Both need the same DLC.";
constexpr const char* kFailed = "You could not travel to your friend.";
constexpr const char* kDoor = "Your friend has to go through this door first. You will follow.";
// Coger y dejar cosas allí (friend_items.h)
constexpr const char* kStays = "This has to stay in your friend's game.";
constexpr const char* kNotHere = "You cannot leave this in your friend's game.";
inline std::string elsewhere(const std::string& name) { return mark(name) + " (not on this map)"; }
inline std::string traveling(const std::string& name) { return "Traveling to " + name + "..."; }
inline std::string waiting(const std::string& name) { return name + " is busy. You will travel as soon as possible."; }
inline std::string noAnswer(const std::string& name) { return name + " is not responding."; }
inline std::string full(const std::string& name) { return name + " already has company."; }
inline std::string closed(const std::string& name) { return "You cannot travel to " + name + " right now"; }
inline std::string arrived(const std::string& name) { return "You are now in " + name + "'s game."; }
inline std::string ended(const std::string& name) { return name + " has ended the visit. You are back in your own game."; }
inline std::string cut(const std::string& name) { return "Connection to " + name + " lost. You are back in your own game."; }
inline std::string here(const std::string& name) { return name + " has come to help you."; }
inline std::string left(const std::string& name) { return name + " has left your game."; }
inline std::string dropped(const std::string& name) { return "Connection lost: " + name + " has left your game."; }
}  // namespace help_text

class HelpSignal {
public:
    // Pone las dos líneas en la pausa
    void attach(CharacterSystem& cs);
    void setup(const f3net::Beacons::Config& c, const std::string& version = "") { data_ = c.data, net_.setup(c), visit_.setup(version, c.data); }

    // Por internet. server: "wss://...", o vacío: solo la red local, y en la pausa no sale nada de esto. Antes que attach()
    // net: para hablarse sin pasar por él cuando los routers dejan; nullptr, siempre por él
    void online(std::unique_ptr<f3net::Pipe> pipe, const std::string& server, std::unique_ptr<f3net::Datagrams> net = nullptr, const std::string& stun = f3net::kStunHost) {
        relay_.setup(std::move(pipe), server), relay_.direct(std::move(net), stun);
    }
    const f3net::Relay& relay() const { return relay_; }
    void enterCode();                            // pide el código con el teclado
    void joinCode(const std::string& typed);     // busca la baliza de ese código
    std::function<void(std::function<void(const std::string&)> done)> askCode;  // el teclado. No llama si se cancela

    void toggle();       // lanza la baliza, o la quita
    void detect();       // busca las de los amigos
    // En cada fotograma, también con la pausa o el Pip-Boy abiertos. w: nullptr mientras no hay partida (cargando): la
    // baliza sigue donde estaba, y lo encontrado se le da a la partida nueva
    // ready y mine, como en FriendVisit::update
    void update(double now, GameWorld* w, bool ready = true, const f3net::Pose* mine = nullptr);
    void close() { visit_.close(); net_.close(); relay_.leave(); friends_ = 0; }
    bool busy() const { return net_.busy() || visit_.busy() || relay_.active(); }
    void travelTo(uint32_t id);  // a la partida de ese amigo (FriendMark::id)
    void goBack();               // cada uno a lo suyo: el invitado vuelve, o el anfitrión se queda solo
    FriendVisit& visit() { return visit_; }
    const FriendVisit& visit() const { return visit_; }
    const f3net::Beacons& net() const { return net_; }

    std::function<void(const std::string&)> tell;  // aviso al jugador
    std::function<void()> changed;                 // hay que repintar el Pip-Boy (como mucho, cada segundo)
    std::function<void(const std::string&)> log;

private:
    bool mine(GameWorld& w, f3net::Beacon& out) const;
    void say(const std::string& s) const { if (tell) tell(s); }
    void news(FriendVisit::News n, const std::string& why);

    void updateOnline(double now);

    f3net::Relay relay_;  // antes que quien lo usa: se cierra después
    f3net::Beacons net_;
    FriendVisit visit_;
    std::string typed_;
    double usedAt_ = 0;   // la última vez que hizo falta la sala del amigo
    GameWorld* world_ = nullptr;
    double now_ = 0, drawnAt_ = 0;
    size_t friends_ = 0;
    std::map<uint32_t, uint32_t> place_;  // baliza -> dónde estaba al mirar si sale en el mapa
    std::map<uint32_t, bool> onMap_;
    uint32_t mapOf_ = 0;
    uint32_t data_ = 0;
};

}  // namespace f3
