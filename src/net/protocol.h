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

#include "net/voice.h"

namespace f3net {

constexpr uint8_t kProtocol = 7;     // 2: anfitrión e invitado, y place es el formID; 3: nombres, y viajar a la partida del
                                     // amigo; 4: objetos (deal.h); 5: cogerlos con permiso; 6: combate de visita;
                                     // 7: golpes, granadas, minas y explosivos del visitante, lo que se ve disparar y los que aparecen
constexpr int kGuests = 3;                   // los que caben a la vez en una partida, además del anfitrión
constexpr size_t kMaxPacket = 1200;
constexpr float kPoseHz = 30, kFingersHz = 15;

// Los dedos de una mano que ven las cámaras (sin mandos): de cada falange, hacia dónde va y su bisagra, en los ejes de la mano, como
// BodyPoseInput::realDir y realHinge. Unitarios
struct Fingers {
    bool real = false;
    float dir[5][3][3] = {}, hinge[5][3][3] = {};
};

// Postura de un jugador en el mundo del juego (unidades, Z arriba). Los giros son cuaterniones (x, y, z, w) de los ejes de
// OpenXR (X derecha, Y arriba, -Z adelante) llevados al mundo
// El Vertibird que pilota el anfitrión (world/vertibird.h), en las gafas de quien envía la postura y en ese mismo momento: quien la
// recibe tiene el suyo un poco antes o después, y con los dos sabe en qué sitio de la cabina va cada uno (seatFriend)
struct Ride {
    enum Seat : uint8_t { kNone = 0, kPilot = 1, kPassenger = 2 };
    bool on = false;                   // lo hay
    bool flying = false;
    uint8_t seat = kNone;
    float pos[3] = {0, 0, 0}, yaw = 0, power = 0, tilt = 0;
};

// La emisora de internet que suena en el Vertibird (world/cabin_radio.h): su número en el directorio, nunca una dirección, y cuántas
// se han elegido ya: gana la última. Todo ceros: apagada
struct Radio {
    uint32_t stamp = 0;  // 0: nadie ha tocado la radio
    uint8_t uuid[16] = {};
    bool on() const;
    bool set(const std::string& id);  // "b1201e74-2979-44d8-866e-02f74347a8d0", o vacío. false: no es un número de esos
    std::string id() const;           // vacío: apagada
    bool newer(const Radio& than) const;
};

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
    bool flying = false;               // con la mochila: va en run (packPose), que volando no hace falta
    Ride ride;                         // y este en el suyo (kRide)
    Radio radio;                       // y esta (kRadio), de tarde en tarde
    bool seated = false;               // no se envían: el asiento que le toca en las gafas de quien lo ve
    float seatPos[3] = {0, 0, 0}, seatYaw = 0;
    Fingers fingers[2];                // van en su propio paquete (kHands). Sin ellos valen index, grip y thumb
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
    bool campaign = false;             // es una campaña entre todos (world/campaign.h). Las versiones de antes de la 4.0 no ven estas balizas
};
constexpr size_t kMaxName = 40;        // bytes
// Un nombre que se puede enseñar: sin controles, marcas de los textos del juego ni letras cortadas, y sin pasarse de largo
// Y que no se haga pasar por Port Dev: esa insignia la da el servidor (relay.h, friendDev)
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
                            kMail = 9, kMailGot = 10, kActors = 11, kVoice = 12, kHands = 13, kOther = 14, kRide = 15, kRadio = 16, kOther2 = 17 };  // kVoice: desde la 1.8, y kHands, de la 3.2; las de antes los tiran

// kOther: con dos invitados, el anfitrión le pasa a cada uno la postura, los dedos y la voz del otro, tal como le llegan (Packet::inner).
// Una versión de antes lo tira, y a él no lo ve. kOther2: los del segundo de los otros, con tres invitados (desde la 4.0); quien no lo conoce
// solo ve al primero. En unpack() los dos son kOther, y other dice cuál

// Estado absoluto: el siguiente paquete corrige las pérdidas sin retrasar las posturas ni los objetos.
constexpr size_t kMaxActors = 36, kMaxSeen = 7;
constexpr float kNear = 12500;       // unidades desde Actors::origin que caben
struct ActorState {
    uint32_t ref = 0, weapon = 0;      // weapon: la que lleva (0: ninguna)
    float pos[3] = {}, yaw = 0, health = 0, maximum = 0;
    enum Action : uint8_t { Rest, Aim, Walk, Run, Attack, Hit, Down, Dead, Gone } action = Rest;  // Gone: ya no está
    uint8_t beat = 0;                  // 0 a 7: cambia cada vez que empieza otra vez la misma acción (otro ataque)
    bool armed = false;
    bool ash = false, goo = false;     // no queda cuerpo: ceniza, o baba
    uint16_t limbs = 0;                // las partes que ha perdido
};
// Un disparo de los del anfitrión, solo para verlo y oírlo
struct SeenShot {
    uint32_t who = 0, weapon = 0;      // who 0x14: el propio anfitrión
    float from[3] = {}, to[3] = {};
};
// Recados fiables y ordenados. Del invitado: lo que hace, y a quién le ha dado en su copia (attacker) con el sitio donde lo
// veía (seen); si vale o no, lo decide el anfitrión.
struct Fight {
    enum Type : uint8_t {
        Shot = 1,   // I: weapon dispara de from hacia dir. amount: por cuánto se multiplica el daño del arma
        Hurt,       // A: attacker (0: nadie) quita amount al invitado, antes de su armadura
        Away, Here, // los dos: con un menú delante no se le toca, o ya se puede
        Swing,      // I: golpe con weapon a attacker, en part, en el punto from
        Throw,      // los dos: algo que vuela y explota. dir: velocidad
        Mine,       // los dos: una mina en from
        Blast,      // A: la explosión weapon en from, para verla
        Kill,       // A: ha caído attacker, y cuenta para los dos
        Fell,       // I: lo han tumbado, y se vuelve a su partida
        Ask,        // I: no tiene a attacker
        Spawn       // A: es weapon (su base) y está en from, girado amount
    } type = Shot;
    uint32_t place = 0, weapon = 0, attacker = 0;
    float from[3] = {}, dir[3] = {}, amount = 0;
    bool melee = false, critical = false;
    float seen[3] = {};
    uint8_t part = 0;
};
constexpr uint8_t kFightTag = 0xF3;
// El nombre de Meta que alguien ha querido enseñar, para que el otro lo siga y se hablen con el chat de las gafas. Solo sale si su
// dueño lo pide. Una versión que no lo conoce lo tira
constexpr uint8_t kMetaTag = 0xF4;
constexpr size_t kMaxMeta = 32;
std::string cleanMeta(const std::string& s);   // letras, números, punto, guion y guion bajo; vacío si no puede ser uno
std::vector<uint8_t> packMeta(const std::string& name);
bool unpackMeta(const std::vector<uint8_t>& bytes, std::string& name);
// Si se tiene puesto el chat de voz: hasta que los dos lo tengan no se envía nada
constexpr uint8_t kVoiceTag = 0xF5;
std::vector<uint8_t> packVoiceOn(bool on);
bool unpackVoiceOn(const std::vector<uint8_t>& bytes, bool& on);
// Del anfitrión a un invitado: lo que tiene que saber del otro. Una versión que no lo conoce lo tira
constexpr uint8_t kOtherTag = 0xF9;
struct Other {
    enum What : uint8_t {
        Here = 1,  // está en la partida. bytes: su nombre
        Gone,      // se ha ido
        Look,      // cómo es. bytes: packLook
        Voice      // su chat de voz. bytes: un 0 o un 1
    } what = Here;
    std::vector<uint8_t> bytes;
    int who = 0;       // de cuál de los otros dos
};
std::vector<uint8_t> packOther(const Other& o);
bool unpackOther(const std::vector<uint8_t>& bytes, Other& o);
// Con Port Dev de visita por un Live Report: lo que se le cuenta para corregir el fallo. Una versión que no lo conoce lo tira
constexpr uint8_t kDebugTag = 0xF7;
constexpr size_t kMaxDebugText = 900, kMaxLogParts = 40;
struct Debug {
    enum What : uint8_t {
        Ask = 1,   // él: cómo está ref en la partida del jugador. number: la marca
        State,     // el jugador: number y ref, y en text cómo está
        About,     // el jugador: versión y modo de imagen
        Log        // el jugador: el final de su registro, el trozo number (desde 0) de parts
    } what = Ask;
    uint32_t number = 0, ref = 0;
    uint8_t parts = 0;
    std::string text;
};
std::vector<uint8_t> packDebug(const Debug& d);
bool unpackDebug(const std::vector<uint8_t>& bytes, Debug& d);
std::vector<uint8_t> packFight(const Fight& event);
bool unpackFight(const std::vector<uint8_t>& bytes, Fight& event);

struct Actors {
    uint32_t place = 0;
    float origin[3] = {};              // los ojos del anfitrión
    std::vector<ActorState> all;
    std::vector<SeenShot> shots;
};
std::vector<uint8_t> packActors(uint32_t from, uint32_t seq, const Actors& actors);

struct Packet {
    Actors actors;
    Kind kind = Kind::kBad;
    uint8_t protocol = 0;              // se lee aunque no sea el nuestro, para poder decirlo
    uint32_t from = 0;
    uint32_t seq = 0;                  // kPose
    Hello hello;
    Pose pose;                         // en kHands, solo time y fingers; en kRide, time y ride; en kRadio, radio
    Beacon beacon;
    WorldPart world;
    Mail mail;
    std::vector<VoiceFrame> voice;
    std::vector<uint8_t> inner;        // kOther: el paquete del otro, entero
    int other = 0;                     // y cuál de los otros dos es
};

std::vector<uint8_t> packHello(uint32_t from, const Hello& h);
std::vector<uint8_t> packPose(uint32_t from, uint32_t seq, const Pose& p);
// Los dedos de p, con su reloj (time). Vacío si no hay ninguna mano sin mando
std::vector<uint8_t> packHands(uint32_t from, const Pose& p);
// El Vertibird, con el reloj de p. Vacío si no lo hay
std::vector<uint8_t> packRadio(uint32_t from, const Pose& p);  // vacío si nadie la ha tocado
std::vector<uint8_t> packRide(uint32_t from, const Pose& p);
std::vector<uint8_t> packBye(uint32_t from);
std::vector<uint8_t> packSeek(uint32_t from);
std::vector<uint8_t> packBeacon(uint32_t from, const Beacon& b);
std::vector<uint8_t> packWant(uint32_t from, uint32_t id, const std::vector<uint16_t>& pieces);
std::vector<uint8_t> packWorld(uint32_t from, uint32_t id, uint32_t size);
std::vector<uint8_t> packPiece(uint32_t from, uint32_t id, uint16_t index, const uint8_t* data, size_t size);
std::vector<uint8_t> packMail(uint32_t from, uint32_t box, uint32_t seq, const std::vector<uint8_t>& bytes);
std::vector<uint8_t> packVoice(uint32_t from, const std::vector<VoiceFrame>& frames);  // seguidos, hasta kVoicePacket
std::vector<uint8_t> packFromOther(uint32_t from, const std::vector<uint8_t>& packet, int other = 0);
std::vector<uint8_t> packMailGot(uint32_t from, uint32_t box, uint32_t seq);
// Kind::kBad si no es nuestro, está cortado, sobra algo o trae números imposibles. Con otra versión del protocolo da
// kHello con solo protocol y from
Packet unpack(const uint8_t* data, size_t size);

// Giros: matriz en filas (R(i, j) = r[i*3+j]) <-> cuaternión unitario
void quatOf(const float r[9], float q[4]);
void matrixOf(const float q[4], float r[9]);

}  // namespace f3net
