// Lo que se dicen los dos juegos cuando el invitado abre una puerta o usa un ordenador de la partida del anfitrión (después de la 2.6.4).
// Manda el anfitrión: el invitado pide, y lo que cambie (la puerta, las torretas) cambia en su mundo. La ganzúa y el pirateo los
// hace el invitado en sus gafas, con lo suyo. Van como recados (Link::post). Una versión que no los conoce los tira.
// Qué se puede hacer y cómo, en world/friend_use.
#pragma once
#include <cstdint>
#include <vector>

namespace f3net {

struct Use {
    enum class What : uint8_t {
        // Del invitado
        kDoor = 1,       // ref, value: la ha abierto (1) o cerrado (0)
        kOpen = 2,       // ref: una puerta cerrada con llave, o un ordenador
        kUnlocked = 3,   // ref: le ha abierto la cerradura. value: 1 con su llave, 0 con la ganzúa
        kHacked = 4,     // ref: lo ha pirateado, o sabe la contraseña
        kChoose = 5,     // ref, form: el menú que ve. value: la opción, desde 0, o kBack, kAgain o kExit
        // Del anfitrión
        kScreen = 6,     // ref, form: el menú, y options: cuáles de sus opciones se ven. Lo que se lee, en view
        kNo = 7,         // ref, why. value: la dificultad, si es kLocked
        kEnd = 8,        // ref: se acabó, a cerrar la pantalla
        kLock = 9,       // ref: la que tiene la cerradura. value: 1 cerrada, más la dificultad << 8
        kTell = 10       // ref, form: el mensaje (MESG) que saca su guion
    } what = What::kOpen;
    enum class Why : uint8_t { kNone = 0, kLocked = 1, kBusy = 2, kNotAllowed = 3 } why = Why::kNone;
    // En kScreen. El texto sale de los datos de cada uno: aquí solo va cuál es (la opción line del menú from)
    enum class View : uint8_t {
        kMenu = 0,       // el del menú
        kResult = 1,     // el menú, con lo que contesta esa opción
        kNote = 2,       // una página con la nota de esa opción
        kPage = 3        // una página con lo que contesta
    } view = View::kMenu;
    static constexpr uint32_t kBack = 0x100, kAgain = 0x101, kExit = 0x102;
    uint32_t ref = 0, form = 0, value = 0, from = 0;
    uint8_t line = 0;
    bool deeper = false;                 // se viene de otro menú: se puede volver
    std::vector<uint8_t> options;
};
constexpr uint8_t kUseTag = 0xF8;
constexpr size_t kMaxOptions = 100;
std::vector<uint8_t> packUse(const Use& u);
// false si no es uno de estos, está cortado, sobra algo o trae algo imposible
bool unpackUse(const std::vector<uint8_t>& bytes, Use& out);

}  // namespace f3net
