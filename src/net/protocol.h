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

constexpr uint8_t kProtocol = 6;     // 2: anfitrión e invitado, y place es el formID; 3: nombres, y viajar a la partida del
                                     // amigo; 4: objetos (deal.h); 5: cogerlos con permiso; 6: combate de visita
constexpr size_t kMaxPacket = 1200;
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
    std::string name;                  // del jugador (cleanName); vacío en la sala de prueba
};

// Baliza de ayuda (beacons.h): quién la ha puesto y dónde está en su partida
struct Beacon {
    uint32_t data = 0;                 // como Hello::data
    uint32_t place = 0;                // como Pose::place
    float pos[3] = {0, 0, 0};
    uint16_t door = 0;                 // puerto por el que se entra en su partida (0: ahora no se puede)
    std::string name;                  // del jugador, UTF-8 (cleanName)
};
constexpr size_t kMaxName = 40;        // bytes
// Un nombre que se puede enseñar: sin controles, marcas de los textos del juego ni letras cortadas, y sin pasarse de largo
std::string cleanName(const std::string& s);

// El mundo del anfitrión (sus cambios, como en una partida guardada) para el invitado que llega: más grande que un paquete,
// así que va a trozos, y es el invitado quien pide los que le faltan
constexpr size_t kPiece = 1000;              // bytes de cada trozo
constexpr uint32_t kMaxWorld = 8u << 20;
constexpr size_t kMaxWant = 32;              // trozos por petición
struct WorldPart {
    uint32_t id = 0;                   // cuál (al azar). kWant: 0, uno nuevo; kWorld: 0, todavía no puede ser
    uint32_t size = 0;                 // kWorld: bytes en total
    uint16_t index = 0;                // kPiece
    std::vector<uint8_t> bytes;        // kPiece
    std::vector<uint16_t> want;        // kWant
};

// Un recado que tiene que llegar, una sola vez y en su orden (deal.h): se repite hasta que el otro dice que lo tiene
struct Mail {
    uint32_t box = 0;                  // de quién sale, al azar cada vez que se une: con otro, la cuenta empieza de nuevo
    uint32_t seq = 0;                  // 1, 2, 3... En kMailGot, el último que ha llegado (0: ninguno)
    std::vector<uint8_t> bytes;        // hasta kPiece
};

// kSeek: alguien busca balizas, o sigue la que ha encontrado
enum class Kind : uint8_t { kBad = 0, kHello = 1, kPose = 2, kBye = 3, kSeek = 4, kBeacon = 5, kWant = 6, kWorld = 7, kPiece = 8,
                            kMail = 9, kMailGot = 10, kActors = 11 };

// Estado absoluto: el siguiente paquete corrige las pérdidas sin retrasar las posturas ni los objetos.
constexpr size_t kMaxActors = 36;
struct ActorState {
    uint32_t ref = 0;
    float pos[3] = {}, yaw = 0, health = 0, maximum = 0;
    enum Action : uint8_t { Rest, Aim, Walk, Run, Attack, Hit, Down, Dead } action = Rest;
    bool armed = false;
};
// Recados fiables y ordenados. El invitado solo propone una trayectoria, nunca el blanco ni el daño.
struct Fight {
    enum Type : uint8_t { Shot = 1, Hurt, Down, Up } type = Shot;
    uint32_t place = 0, weapon = 0, attacker = 0;
    float from[3] = {}, dir[3] = {}, amount = 0;
    bool melee = false;
};
constexpr uint8_t kFightTag = 0xF3;
std::vector<uint8_t> packFight(const Fight& event);
bool unpackFight(const std::vector<uint8_t>& bytes, Fight& event);

struct Actors {
    uint32_t place = 0;
    std::vector<ActorState> all;
};
std::vector<uint8_t> packActors(uint32_t from, uint32_t seq, const Actors& actors);

struct Packet {
    Actors actors;
    Kind kind = Kind::kBad;
    uint8_t protocol = 0;              // se lee aunque no sea el nuestro, para poder decirlo
    uint32_t from = 0;
    uint32_t seq = 0;                  // kPose
    Hello hello;
    Pose pose;
    Beacon beacon;
    WorldPart world;
    Mail mail;
};

std::vector<uint8_t> packHello(uint32_t from, const Hello& h);
std::vector<uint8_t> packPose(uint32_t from, uint32_t seq, const Pose& p);
std::vector<uint8_t> packBye(uint32_t from);
std::vector<uint8_t> packSeek(uint32_t from);
std::vector<uint8_t> packBeacon(uint32_t from, const Beacon& b);
std::vector<uint8_t> packWant(uint32_t from, uint32_t id, const std::vector<uint16_t>& pieces);
std::vector<uint8_t> packWorld(uint32_t from, uint32_t id, uint32_t size);
std::vector<uint8_t> packPiece(uint32_t from, uint32_t id, uint16_t index, const uint8_t* data, size_t size);
std::vector<uint8_t> packMail(uint32_t from, uint32_t box, uint32_t seq, const std::vector<uint8_t>& bytes);
std::vector<uint8_t> packMailGot(uint32_t from, uint32_t box, uint32_t seq);
// Kind::kBad si no es nuestro, está cortado, sobra algo o trae números imposibles. Con otra versión del protocolo da
// kHello con solo protocol y from
Packet unpack(const uint8_t* data, size_t size);

// Giros: matriz en filas (R(i, j) = r[i*3+j]) <-> cuaternión unitario
void quatOf(const float r[9], float q[4]);
void matrixOf(const float q[4], float r[9]);

}  // namespace f3net
