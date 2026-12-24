// La baliza de ayuda en la partida (cooperativo): las dos líneas de la pausa, lo que se le dice al jugador y pasar a la
// partida las balizas encontradas (marca en el mapa y emisora, GameWorld::setFriends). La red, en net/beacons.h.
// Lo mismo en las gafas (android/main.cpp) y en el PC (f3info red baliza).
#pragma once
#include <functional>
#include <map>
#include <string>

#include "net/beacons.h"

namespace f3 {

class CharacterSystem;
class GameWorld;

// Todos los textos de la baliza, aquí para cambiarlos fácil. SEND, REMOVE y DETECT son propuestas: falta que Trasto los elija
namespace help_text {
constexpr const char* kSend = "SEND HELP BEACON";
constexpr const char* kRemove = "REMOVE HELP BEACON";
constexpr const char* kDetect = "DETECT FRIEND BEACONS";
constexpr const char* kSearching = "SEARCHING";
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
}  // namespace help_text

class HelpSignal {
public:
    // Pone las dos líneas en la pausa
    void attach(CharacterSystem& cs);
    void setup(const f3net::Beacons::Config& c) { data_ = c.data, net_.setup(c); }

    void toggle();       // lanza la baliza, o la quita
    void detect();       // busca las de los amigos
    // En cada fotograma, también con la pausa o el Pip-Boy abiertos. w: nullptr mientras no hay partida (cargando): la
    // baliza sigue donde estaba, y lo encontrado se le da a la partida nueva
    void update(double now, GameWorld* w);
    void close() { net_.close(); friends_ = 0; }
    bool busy() const { return net_.busy(); }
    const f3net::Beacons& net() const { return net_; }

    std::function<void(const std::string&)> tell;  // aviso al jugador
    std::function<void()> changed;                 // hay que repintar el Pip-Boy (como mucho, cada segundo)
    std::function<void(const std::string&)> log;

private:
    bool mine(GameWorld& w, f3net::Beacon& out) const;
    void say(const std::string& s) const { if (tell) tell(s); }

    f3net::Beacons net_;
    GameWorld* world_ = nullptr;
    double now_ = 0, drawnAt_ = 0;
    size_t friends_ = 0;
    std::map<uint32_t, uint32_t> place_;  // baliza -> dónde estaba al mirar si sale en el mapa
    std::map<uint32_t, bool> onMap_;
    uint32_t mapOf_ = 0;
    uint32_t data_ = 0;
};

}  // namespace f3
