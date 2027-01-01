// Vertibird que se pilota (primera prueba, un jugador): cómo vuela, dónde se posa y de qué piezas se compone. El casco es
// vehicles\vertibird.nif, con sus motores y hélices sueltos; la cabina y los asientos, los de Broken Steel, que miden lo
// mismo por dentro. Sin Broken Steel no hay cabina que pintar y se ve el mundo sin ella. Lo pinta y lo mueve android/main.cpp.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "world/cell.h"
#include "world/occlusion.h"

namespace f3 {

// Espacio del modelo: el morro hacia -Y, el suelo en z = 0

// Los asientos: el del piloto, el de su lado, donde se ve cada invitado, y dos atrás, uno enfrente del otro. turn: cuánto está girado
struct VertibirdSeat { float eye[3], floor[3], turn; };
constexpr float kRadioWide = 38, kRadioHigh = 23;  // la pantalla de la radio (cabin_radio.h)
constexpr const char* kRadioTexture = "textures\\f3quest\\radio.dds";
constexpr float kRaise = 10;  // los dos de delante, algo más altos que en el juego: así se ve por encima del salpicadero
constexpr VertibirdSeat kVertibirdSeats[4] = {{{44, -316, 179 + kRaise}, {44, -306, 92 + kRaise}, 0}, {{-45, -315, 179 + kRaise}, {-45, -305, 92 + kRaise}, 0}, {{50, -98, 240}, {60, -98, 153}, -1.5707963f},
                                                 {{-54, -138, 241}, {-64, -138, 154}, 1.5707963f}};

struct VertibirdWorld {
    // Lo más alto que se pisa en (x, y) entre top y bottom. false: no hay nada
    std::function<bool(float x, float y, float top, float bottom, float& z)> ground;
    std::function<bool(float x, float y, float top, float& z)> water;
    std::function<float(const float from[3], const float dir[3], float far)> ray;  // distancia hasta un objeto, o < 0
    std::function<bool(float x, float y)> ready;  // ese sitio está cargado
    // El borde del mapa (MapBorder::gap), y si ahí se puede andar y por tanto posarse. Pueden faltar
    std::function<float(float x, float y, float inward[2])> gap;
    std::function<bool(float x, float y)> walked;
};

struct VertibirdInput {
    float forward = 0, side = 0, turn = 0, lift = 0;  // de -1 a 1: adelante, derecha, girar a la derecha, subir
};

// Dónde se ha quedado, para que siga ahí al volver: al salir de un interior, tras un viaje o al cargar la partida (va con ella,
// GameWorld::vertibird). world 0: no hay ninguno
struct ParkedVertibird {
    static constexpr float kNear = 13000;       // a menos, está; si no, solo se recuerda
    uint32_t world = 0;
    float pos[3] = {0, 0, 0}, yaw = 0;
    bool near(uint32_t where, const float at[3]) const;
    bool sane() const;                          // lo leído de una partida
};

// Los que hay aparcados por el Yermo desde el principio. Sitios buscados con f3info vertibird sitios: suelo llano al que se
// llega andando, todos en el mismo mapa abierto, y de los que se sale volando
struct VertibirdSpot { const char* place; float pos[3], yaw; };
constexpr VertibirdSpot kVertibirdSpots[] = {
    {"Super-Duper Mart", {17579, -15201, 11001}, 0.000f},
    {"Fort Independence", {-25702, -47070, 12299}, 1.571f},
    {"Fort Bannister", {-72382, -7380, 14529}, 2.356f},
    {"Fort Constantine", {-67437, 111241, 15603}, 0.000f},
    {"National Guard Depot", {74566, -8969, 12739}, 3.142f},
    {"Rivet City", {74395, -68219, 11051}, 1.571f},
    {"Tenpenny Tower", {-62212, -72444, 14307}, 0.000f},
    {"Canterbury Commons", {74586, 43718, 13924}, -1.571f},
    {"Moonbeam Outdoor Cinema", {-22296, 25293, 12636}, 0.000f},
    {"Dunwich Building", {-102954, -69614, 17182}, 0.000f},
};

// Todos los de una partida: el 0 es el que se pide en los ajustes; los demás, los de kVertibirdSpots. Cada uno está donde se dejó
struct VertibirdFleet {
    static constexpr int kCount = 1 + int(sizeof kVertibirdSpots / sizeof *kVertibirdSpots);
    static constexpr uint32_t kWasteland = 0x3C;
    static constexpr float kSeen = 30000;       // desde aquí se pinta, aunque aún no se pueda subir
    ParkedVertibird moved[kCount];              // world = 0: sin tocar (el 0, sin pedir)
    ParkedVertibird at(int i) const;            // world = 0: no hay
    void leave(int i, uint32_t world, const float pos[3], float yaw);
    // El más cercano a menos de reach, o -1
    int nearest(uint32_t world, const float from[3], float reach, int except = -1) const;
};

class Vertibird {
public:
    static constexpr float kSpeed = 1200, kBack = 450, kSide = 450, kLift = 420;  // unidades/s
    static constexpr float kTurn = 0.7f;        // rad/s
    static constexpr float kCeiling = 5500;     // sobre lo que hay debajo
    static constexpr float kReach = 520;        // desde el centro, a pie, para subir
    enum class Note : uint8_t { kNone, kTookOff, kLanded, kNoRoom, kBlocked, kBorder };

    bool here = false, flying = false, aboard = false;
    float pos[3] = {0, 0, 0};
    float yaw = 0;                 // como playerYaw: adelante = (-sin, cos)
    float vel[3] = {0, 0, 0}, turning = 0;
    float homing = 0;              // en el borde del mapa: da la vuelta solo, hacia este lado (1: a la izquierda). 0: lo lleva el piloto
    float power = 0;               // hélices, de 0 a 1. Hasta kReadyPower no despega
    float spin = 0, tilt = 0;      // giro de las hélices, y motores hacia delante (rad)
    // Se inclina al volar: el morro baja con los motores (tilt), y se ladea hacia donde gira (bank, + a la izquierda). Alrededor de la
    // cabeza de los de delante, y ellos siguen viendo el horizonte recto: se mueve la cabina, no la vista
    float bank = 0;
    static constexpr float kNose = 0.18f, kLean[3] = {0, -316, 189};
    static constexpr float kReadyPower = 0.75f;

    // Busca sitio llano cerca de at, a ser posible delante, y lo deja posado con el morro de lado. false: no cabe
    bool call(const float at[3], float facing, const VertibirdWorld& w);
    void leave() { *this = Vertibird(); }
    void park(const ParkedVertibird& p);  // otra vez donde se dejó, parado
    // En las gafas de un invitado: donde lo lleva el anfitrión
    void follow(const float at[3], float heading, bool inAir, float props, float engines, float dt, int who = 0);  // who: qué amigo lo lleva. Al cambiar de manos, lo que dice el
    // nuevo va un poco por detrás, y se llega a ello poco a poco
    // Cada fotograma, con alguien a bordo o sin nadie. Devuelve lo que acaba de pasar
    Note update(const VertibirdInput& in, float dt, const VertibirdWorld& w);
    // ¿Se puede subir desde ahí, mirando hacia dir (horizontal)?
    bool within(const float feet[3], const float dir[2]) const;
    // La pantalla de la radio, en el mundo: su centro y el centro de sus bordes derecho y de arriba, vista desde los asientos
    void radioScreen(float middle[3], float right[3], float top[3]) const;
    // Dónde pisa el piloto al bajar. false: no hay sitio
    bool exitSpot(const VertibirdWorld& w, float out[3], bool right = false) const;  // right: el que va a su lado
    // Empuja a quien anda contra el casco posado, en horizontal
    void collide(float feet[3]) const;
    // Del espacio del modelo al mundo
    void toWorld(const float local[3], float out[3]) const;
    void matrix(float m[16]) const;

    // Si cabe posado ahí, y a qué altura queda
    bool landable(const VertibirdWorld& w, float x, float y, float z, float& rest) const;

private:
    int led_ = 0;  // quién lo llevaba; -1: estas gafas (update)
    float slip_[3] = {0, 0, 0}, slipYaw_ = 0;
    // Hasta dónde puede bajar en (x, y): lo que tiene debajo el casco, las alas y la cola. ceiling: y subir
    bool floorAt(float x, float y, float z, const VertibirdWorld& w, float& floor, float* ceiling = nullptr) const;
    bool comeBack(VertibirdInput& in, const VertibirdWorld& w);
    void lean(float turn, float ahead, float across, float dt);
};

// Las piezas, en este orden, en CellScene::placements. Las que falten no están (parts[i] < 0)
struct VertibirdModel {
    enum Part { kHull, kLeftEngine, kRightEngine, kLeftProp, kRightProp, kLeftBlur, kRightBlur, kCabin, kSeats, kThings, kScreen, kParts };
    CellScene scene;
    int part[kParts] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    bool cabin() const { return part[kCabin] >= 0; }
    Occluders walls;        // lo que tapa de lo de fuera, visto desde dentro: la cabina y lo que lleva (Occlusion::window)
    float room[2][3] = {};  // entre qué dos esquinas cabe la cabina con lo que lleva dentro
};
bool buildVertibird(const GameData& data, VertibirdModel& out, std::string* error = nullptr);
// Cada pieza donde toca. eye: desde dentro se pinta la cabina, y desde fuera, el casco
void poseVertibird(VertibirdModel& m, const Vertibird& v, const float eye[3]);

// Esa caja, con un palmo de más: lo que va con la cabina en SpaceWarp
inline void vertibirdRoom(const VertibirdModel& m, float lo[3], float hi[3]) {
    for (int k = 0; k < 3; ++k) lo[k] = m.room[0][k] - 12, hi[k] = m.room[1][k] + 12;
}

// La postura del piloto (loadPlayerSeat). Sin Broken Steel no está
const char* vertibirdSeatPose();
// Lo que da radioScreen, ya en metros y con Y arriba -> la matriz del panel para señalarlo (MenuPointer::Panel::model)
void radioPanel(const float middle[3], const float right[3], const float top[3], float model[16]);

}  // namespace f3
