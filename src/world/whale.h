// La ballena de origami: solo en cooperativo. La primera vez que los dos amigos beben alcohol juntos y salen al Yermo antes de que
// se les pase (4 minutos), cruza el horizonte en línea recta, enorme y despacio, y se pierde en la bruma del otro lado. Lleva una cifra pintada a
// brocha, distinta para cada uno: con las dos, Trastorillo (world/wanderer.h) dice dónde está el museo. No es del juego, es de
// F3Quest. La figura es la de world/origami.h. Lo que hace en la partida, en GameWorld; cómo se pinta, en android/exterior_gl.cpp.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace f3 {
namespace audio { struct Pcm; }

struct WhaleFlight {
    static constexpr float kSeconds = 180;    // lo que tarda en cruzar
    static constexpr float kReach = 126000;   // unidades de cada lado del punto más cercano (1,8 km)
    static constexpr float kAside = 45000;    // lo cerca que pasa (640 m)
    static constexpr float kUp = 12500;       // sobre los ojos del anfitrión (180 m)
    static constexpr float kLength = 14000;   // unidades de largo (200 m)
    static constexpr float kSeen = 105;       // s: a partir de aquí cuenta como vista (ya ha pasado por delante)

    bool on = false;
    float near[3] = {0, 0, 0};  // el punto más cercano de su camino
    float heading = 0;          // hacia dónde nada: radianes desde +Y, en el sentido del reloj
    float t = 0;                // s desde que asoma
    int digit = 0;              // la cifra que ve este jugador

    // yaw: hacia dónde mira el anfitrión; left: cruza de derecha a izquierda
    void begin(const float eye[3], float yaw, bool left, int number);
    void advance(float dt) { if (on && (t += dt) >= kSeconds) on = false; }
    void place(float pos[3]) const;
    // Del fichero de la figura (largo 1, la cabeza hacia +X) al mundo
    void matrix(float m[16]) const;
    float haze() const;         // cuánto se ve: 0 dentro de la bruma, 1 delante
};

// Cómo se mueve el papel: la cola y las aletas, despacio. Lo mismo está escrito en el shader (exterior_gl.cpp).
// p: vértice del fichero; t: s desde que asoma
void whaleSwim(const float p[3], float t, float out[3]);
// Dónde cae un punto del costado en el dibujo de la cifra (0 a 1; fuera, sin pintura). side: +1 el lado de +Y, -1 el otro
void whalePaint(const float p[3], int side, float uv[2]);

// Las diez cifras a brocha, una debajo de otra (assets/whale_numbers.r8, de tools/origami/cifras.py): 0 papel, 255 pintura
constexpr int kNumberWide = 320, kNumberHigh = 448;
bool loadWhaleNumbers(std::vector<uint8_t> bytes);  // false si no mide lo que debe
const uint8_t* whaleNumber(int digit);              // nullptr si no están

// Lo que se sabe de ella en una partida (sección WHAL)
struct WhaleSecret {
    static constexpr int kNone = 0, kSeen = 1, kFound = 2;
    int stage = kNone;
    int mine = 0, theirs = 0;   // la cifra que vio este jugador y la de su amigo
};

constexpr uint32_t kWasteland = 0x0000003C;
constexpr float kMuseum[3] = {-115840, 61952, 14224};  // el llano del monorraíl, al oeste de Shalebridge

// Su canto, hecho aquí
std::shared_ptr<const audio::Pcm> whaleSong();

}  // namespace f3
