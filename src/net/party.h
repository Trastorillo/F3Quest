// La campaña entre todos (world/campaign.cpp, desde la 4.0): qué personaje de la partida del anfitrión lleva cada invitado, y lo que
// hace en ella como si fuera su protagonista. Manda el anfitrión. Van como recados (Link::post); una versión que no los conoce los tira.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace f3net {

struct Party {
    enum class What : uint8_t {
        // Del invitado
        kPick = 1,       // a: el personaje que elige, o uno nuevo con ese número
        kHero = 2,       // a trozos (Pieces): cómo está ahora su personaje
        kAct = 3,        // a: lo que activa (le habla, lo pulsa, lo coge)
        kDoor = 4,       // a: la puerta a otro sitio que quiere cruzar
        kPress = 5,      // a: el menú que ve, b: qué botón
        // Del anfitrión
        kPicked = 6,     // a: el personaje. b: 1, es suyo; 0, ya lo lleva otro
        kMenu = 7,       // a trozos, a: su número. Lo que pregunta la partida (packMenu)
        kMenuGone = 8,   // a: ya está contestado
        kQuest = 9,      // a: la misión, y cómo va (packQuest)
        kXp = 10,        // a: experiencia, b: karma (con signo). De una misión: para todos
        kNote = 11,      // a: una nota
        kShop = 12,      // a: con quien hablaba le abre la tienda
        kReload = 13,    // el anfitrión ha cargado otra partida: se pide el mundo otra vez
        kNo = 14,        // a: 0, está ocupado; 1, ahora no quiere ir
        // Los dos, desde la 4.1. Quien no los conoce los tira
        kDown = 15,      // a: 1, ha caído; 2, ya está en pie. Del invitado, él, y el anfitrión se lo repite: sabe que pueden levantarlo.
                         // Del anfitrión con b: el otro invitado b - 1
        kRaise = 16      // un estimulante. Al anfitrión, a: para el otro invitado a - 1. Al invitado: es para él
    } what = What::kPick;
    uint32_t a = 0, b = 0, c = 0;
    std::vector<uint8_t> bytes{};
};
constexpr uint8_t kPartyTag = 0xFB;
constexpr size_t kPartyPiece = 900;
constexpr size_t kMaxHero = 512 * 1024, kMaxMenu = 64 * 1024;
std::vector<uint8_t> packParty(const Party& p);
bool unpackParty(const std::vector<uint8_t>& bytes, Party& out);  // false si no es uno de estos, o no puede ser

// Algo más largo que un recado: b, desde qué byte, y c, cuántos son en total. Llegan en orden
std::vector<Party> cut(Party::What what, uint32_t a, const std::vector<uint8_t>& all);
struct Pieces {
    uint32_t a = 0;
    std::vector<uint8_t> bytes;
    bool add(const Party& p, size_t most);  // true: ya está entero
};

struct PartyMenu {
    bool dialogue = false;
    std::string title, text;
    std::vector<std::string> buttons;
};
std::vector<uint8_t> packMenu(const PartyMenu& m);
bool unpackMenu(const std::vector<uint8_t>& bytes, PartyMenu& out);

struct PartyQuest {
    bool running = false, completed = false;
    int stage = -1;
    std::vector<uint16_t> done, shown, met;  // etapas hechas, y objetivos enseñados y cumplidos
};
std::vector<uint8_t> packQuest(const PartyQuest& q);  // vacío: no cabe
bool unpackQuest(const std::vector<uint8_t>& bytes, PartyQuest& out);

}  // namespace f3net
