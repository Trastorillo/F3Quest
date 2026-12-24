// Cooperativo, fase 1 (COOPERATIVO.md): lo que se envían las dos gafas. Solo números de la postura; nunca datos del juego.
// Todo lo que llega de la red se comprueba aquí: un paquete raro se tira entero.
//
// Paquete: "F3Q" + versión, tipo, quién lo envía (número al azar de cada sesión) y, según el tipo, lo demás. Enteros con
// el byte bajo delante.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace f3net {

constexpr uint8_t kProtocol = 2;     // 2: anfitrión e invitado, y place es el formID
constexpr size_t kMaxPacket = 256;
constexpr float kPoseHz = 30;

// Postura de un jugador en el mundo del juego (unidades, Z arriba). Los giros son cuaterniones (x, y, z, w) de los ejes de
// OpenXR (X derecha, Y arriba, -Z adelante) llevados al mundo
struct Pose {
    uint32_t time = 0;                 // reloj de quien la envía (ms)
    uint32_t place = 0;                // formID de la celda interior o del mundo exterior (0: en ninguna aún)
    float eye[3] = {0, 0, 0};          // punto medio de los ojos
    float headYaw = 0;                 // como BodyPoseInput::headYaw
    float head[4] = {0, 0, 0, 1};
    float feetZ = 0;
    float scale = 1;
    bool hand[2] = {false, false};
    float handPos[2][3] = {};          // agarre de cada mando
    float handRot[2][4] = {{0, 0, 0, 1}, {0, 0, 0, 1}};
    float index[2] = {0, 0}, grip[2] = {0, 0}, thumb[2] = {0, 0};
    float aim[3] = {-0.122f, -0.702f, -0.702f};  // BodyPoseInput::aim
    float vel[2] = {0, 0}, run = 0;
    bool armed = false, onGround = true;
};

// Manda el anfitrión: el invitado va a su celda. Solo se unen uno de cada
enum class Role : uint8_t { kHost = 1, kGuest = 2 };

struct Hello {
    Role role = Role::kHost;
    uint32_t data = 0;                 // huella de los datos (plugins y registros): si no casa, no se entra. 0: cualquiera (f3info)
    uint32_t heard = 0;                // número de aquel con quien se está (0: con nadie)
    // Para medir la ida y vuelta: reloj propio, el último que llegó del otro (0: ninguno) y cuánto se ha tenido (ms)
    uint32_t time = 0, echo = 0;
    uint16_t held = 0;
    std::string version;               // versión de F3Quest
};

// Baliza de ayuda (beacons.h): quién la ha puesto y dónde está en su partida
struct Beacon {
    uint32_t data = 0;                 // como Hello::data
    uint32_t place = 0;                // como Pose::place
    float pos[3] = {0, 0, 0};
    std::string name;                  // del jugador, UTF-8 (cleanName)
};
constexpr size_t kMaxName = 40;        // bytes
// Un nombre que se puede enseñar: sin controles, marcas de los textos del juego ni letras cortadas, y sin pasarse de largo
std::string cleanName(const std::string& s);

// kSeek: alguien busca balizas, o sigue la que ha encontrado
enum class Kind : uint8_t { kBad = 0, kHello = 1, kPose = 2, kBye = 3, kSeek = 4, kBeacon = 5 };

struct Packet {
    Kind kind = Kind::kBad;
    uint8_t protocol = 0;              // se lee aunque no sea el nuestro, para poder decirlo
    uint32_t from = 0;
    uint32_t seq = 0;                  // kPose
    Hello hello;
    Pose pose;
    Beacon beacon;
};

std::vector<uint8_t> packHello(uint32_t from, const Hello& h);
std::vector<uint8_t> packPose(uint32_t from, uint32_t seq, const Pose& p);
std::vector<uint8_t> packBye(uint32_t from);
std::vector<uint8_t> packSeek(uint32_t from);
std::vector<uint8_t> packBeacon(uint32_t from, const Beacon& b);
// Kind::kBad si no es nuestro, está cortado, sobra algo o trae números imposibles. Con otra versión del protocolo da
// kHello con solo protocol y from
Packet unpack(const uint8_t* data, size_t size);

// Giros: matriz en filas (R(i, j) = r[i*3+j]) <-> cuaternión unitario
void quatOf(const float r[9], float q[4]);
void matrixOf(const float q[4], float r[9]);

}  // namespace f3net
