// Jugar sin mandos, con las manos que ven las cámaras de las gafas (XR_EXT_hand_tracking): de las 26 articulaciones de cada
// mano salen la mano del juego, sus dedos y los gestos que hacen de botones. Solo cuentas, sin GL ni Android: en las gafas
// lo usa android/hand_input.cpp y en el PC lo comprueba f3info libres.
// Medidas en metros y en el espacio de la sala (STAGE): x derecha, y arriba, z hacia atrás.
#pragma once
#include <cstdint>

namespace f3 {

// Las articulaciones, en el orden de OpenXR
enum HandJoint {
    kPalm, kWrist, kThumb0, kThumb1, kThumb2, kThumbTip,  // pulgar: metacarpo, dos falanges y punta
    kIndex0, kIndex1, kIndex2, kIndex3, kIndexTip,         // los demás: metacarpo, tres falanges y punta
    kMiddle0, kMiddle1, kMiddle2, kMiddle3, kMiddleTip,
    kRing0, kRing1, kRing2, kRing3, kRingTip,
    kLittle0, kLittle1, kLittle2, kLittle3, kLittleTip, kHandJoints
};

struct TrackedHand {
    bool valid = false;
    float pos[kHandJoints][3] = {};
    float side[kHandJoints][3] = {};  // eje X de cada articulación: alrededor de él se dobla el dedo
    float radius[kHandJoints] = {};   // lo grueso que es ahí (0: no se sabe)
};

// La misma mano, como la entiende el cuerpo del jugador (BodyPoseInput)
struct HandShape {
    // El agarre que tendría un mando en esa mano: con él, la muñeca y los nudillos del juego caen donde los de verdad
    float pos[3], rot[9];      // rot en filas; columnas X, Y, Z
    // Cada falange (0-3 índice a meñique, 4 pulgar): hacia dónde va y su bisagra, en los ejes de la mano (dedos, lado del
    // pulgar y el producto de los dos)
    float dir[5][3][3], hinge[5][3][3];
    float curl[5];             // lo cerrado que está cada dedo: 0 estirado, 1 en el puño
};
bool handShape(const TrackedHand& in, HandShape& out);

struct HandGesturesInput {
    float dt = 0;
    float head[3] = {0, 0, 0}, headYaw = 0;  // adelante = (-sin, -cos) en x, z
    float look[3] = {0, 0, -1};              // hacia dónde mira, con su inclinación
    TrackedHand hand[2];                      // 0 izquierda, 1 derecha
    bool menuPressed = false;    // el gesto de menú del sistema, con la izquierda
    bool systemGesture[2] = {false, false};  // está llamando al menú de las gafas: no es para el juego
    bool menu = false;           // hay un menú delante: los gestos eligen en él
    bool pointer = false;        // y se maneja con el láser (menu_pointer.h): el pellizco derecho es suyo
    bool pip = false;            // es el Pip-Boy: mirarse otra vez la muñeca lo cierra
    bool pipWrist = false;       // y está en la muñeca: lo cierra bajar el brazo
    bool vats = false;           // es V.A.T.S.: los gatillos siguen valiendo
    bool armed = false;          // lleva un arma en la derecha
    bool map = false;            // y es el mapa: arrastrar con la derecha lo mueve
    bool still = false;          // el juego no le deja andar: se para
    bool busy[2] = {false, false};  // esa mano lleva algo cogido: moverla es para eso
    bool crouched = false;       // va agachado
    bool canFly = false, flying = false;  // el modo de volar está puesto; y va por el aire
};

// Lo que haría cada botón del mando
struct HandGesturesOutput {
    float move[2] = {0, 0}, turn[2] = {0, 0}, pan[2] = {0, 0};  // sticks: derecha y arriba +1
    bool use = false, back = false, jump = false, crouch = false, pause = false, more = false, prevTab = false, nextTab = false;
    bool fire = false, vats = false, reload = false;
    bool run = false;
    bool grab[2] = {false, false};  // mano cerrada
    bool press = false;             // pellizco derecho, para el láser de los menús
    bool draw = false, stow = false;  // sacar y guardar el arma (un solo fotograma)
    bool closePip = false;
    float lift = 0;                 // volando: sube (hasta 1) o baja (hasta -1)
};

// El puño izquierdo cerrado es una palanca: el centro es como está al cerrarlo, e inclinarlo anda hacia ese lado (más, corre).
// Al abrirlo se para. Inclinar la derecha a los lados, cerrada o con el arma, gira la vista. Con el puño cerrado las cámaras
// casi no ven el pulgar, pero la mano entera sí: por eso no va con él. Un toque suyo en el índice recarga (izquierdo) o usa.
// Con la izquierda abierta y plana: bajarla con la palma hacia abajo agacha; subirla con la palma hacia arriba levanta o, de
// pie, salta. También se anda y se gira pellizcando y arrastrando. Usar: además, un pellizco corto con la derecha.
// Con el modo de volar puesto, la derecha abierta y plana, con la palma hacia abajo: su altura al abrirla es el centro, y cuanto más
// se sube o se baja desde ahí, más deprisa se sube o se baja. Cerrarla o girarla deja quieto en el aire.
// Arma: con los otros tres dedos cerrados y el índice estirado, levantar el pulgar la saca y bajarlo la guarda. Ese índice es
// el gatillo; el izquierdo, igual, V.A.T.S. Solo valen si antes se ha visto el índice estirado: cerrar la mano no dispara.
// Pip-Boy: mirarse la muñeca izquierda como un reloj (y bajar el brazo o repetirlo, para cerrarlo), o tocarla con el índice derecho (un rato, la luz).
// Pausa: pellizco con la palma izquierda hacia la cara.
// En los menús elige el láser. El pulgar derecho sube, baja y acepta (toque); el izquierdo vuelve (toque), cambia de pestaña
// (a los lados) y enseña más opciones (adelante). Pellizco corto con la izquierda: volver. En V.A.T.S., sin láser, pellizcar y
// arrastrar con la derecha mueve la selección, un paso cada kStep.
class HandGestures {
public:
    static constexpr float kPinch = 0.017f, kPinchOff = 0.032f;  // entre las yemas del pulgar y el índice
    static constexpr float kDead = 0.015f, kFull = 0.07f, kRun = 0.13f;  // arrastrar: nada, a tope y corriendo
    static constexpr float kStep = 0.028f, kTap = 0.4f, kLost = 0.4f;
    // El pulgar: hueco entre él y el índice para darlo por apoyado y por levantado; recorrido sin efecto, a tope y corriendo
    static constexpr float kOn = 0.007f, kOff = 0.028f, kLift = 0.012f;
    static constexpr float kThumbDead = 0.004f, kFlick = 0.009f;
    // Inclinar, en radianes: nada, a tope y corriendo (hacia atrás la muñeca da menos de sí). La derecha, y con el arma, que
    // al apuntar se tuerce sola
    static constexpr float kTiltDead = 0.105f, kTiltFull = 0.33f, kTiltBack = 0.26f, kTiltRun = 0.49f, kTiltWalk = 0.40f, kTiltFar = 0.80f;
    static constexpr float kRollDead = 0.14f, kRollFull = 0.52f, kGunDead = 0.26f, kGunFull = 0.70f;
    static constexpr float kFast = 1.1f;     // m/s: un golpe, no un giro
    static constexpr float kWave = 0.05f, kWaveSeen = 0.12f;  // lo que baja o sube la mano plana, y cuánto tiene que verse antes así
    static constexpr float kLiftDead = 0.03f, kLiftFull = 0.22f, kTakeOff = 0.08f;  // volar: nada, a tope y lo que hay que subirla en el suelo
    static constexpr float kThumbUp = 0.6f, kThumbDown = 0.4f;  // lo que apunta hacia arriba en la mano de pistola
    static constexpr float kReady = 0.12f, kPull = 0.62f, kRelease = 0.48f, kStraight = 0.42f;  // gatillo, según HandShape::curl
    static constexpr float kReadyLeft = 0.25f;  // el puño izquierdo se cierra a menudo, para andar
    static constexpr float kTouch = 0.045f, kTouchOff = 0.085f, kLight = 0.8f;  // el índice en el Pip-Boy

    HandGesturesOutput update(const HandGesturesInput& in);
    void reset() { *this = HandGestures(); }
    // Para el registro: cuántas veces se ha cerrado cada puño y hasta dónde se ha inclinado
    struct Stats { int fists[2] = {0, 0}, taps[2] = {0, 0}, waves = 0; float tilt[4] = {0, 0, 0, 0}, roll[2] = {0, 0}, flat[2] = {0, 0}, reach[2] = {0, 0}; } stats;  // tilt: adelante, atrás, izquierda y derecha; roll: a cada lado; flat y reach: segundos plana y lo que ha recorrido, palma abajo y arriba

private:
    struct Pinch {
        bool on = false, dead = false;  // dead: ya no cuenta hasta que lo suelte
        bool moved = false, laser = false;  // laser: ha pulsado con él, así que al soltar no usa nada
        float from[3] = {0, 0, 0}, time = 0;
        float stepped[2] = {0, 0};
    };
    struct Pulse {                      // un botón apretado un momento
        float left = 0;
        void hit(float t = 0.08f) { left = t; }
        bool run(float dt) { const bool on = left > 0; left -= dt; return on; }
    };
    struct Thumb {
        bool on = false, dead = false, spent = false;  // spent: el empujón ya ha hecho lo suyo
        float from[3] = {0, 0, 0}, at[3] = {0, 0, 0};  // en los ejes de la mano, desde el nudillo del índice
        float time = 0, far = 0, fist = 0;             // apoyado, lo más lejos que ha ido y cuánto llevaba el puño cerrado
        float again = 0;
    };
    // El pulgar de esa mano como stick. true: está empujando
    void thumb(int h, const HandGesturesInput& in, const HandShape& s, float shut, float dt);
    void lean(const HandGesturesInput& in, const HandShape& s, float shut, bool have, float dt, HandGesturesOutput& o);
    void roll(const HandGesturesInput& in, const HandShape& s, bool have, float dt, HandGesturesOutput& o);
    void wave(const HandGesturesInput& in, const HandShape& s, bool have, float dt);
    void hover(const HandGesturesInput& in, const HandShape& s, bool have, float dt, HandGesturesOutput& o);
    void pistol(const HandGesturesInput& in, const HandShape& s, float shut, bool have, float dt, HandGesturesOutput& o);
    void wristLook(const HandGesturesInput& in, bool have, const float right[3], float dt, HandGesturesOutput& o);
    void step(int dx, int dy);
    Thumb thumb_[2];
    // La palanca izquierda: cómo estaba la mano al cerrarla (columnas) y hacia dónde era adelante
    struct Lean {
        bool on = false, run = false;
        float rest[9] = {}, yaw = 0, at[2] = {0, 0}, time = 0, lost = 0;
    } lean_;
    struct Roll {
        bool on = false, armed = false;
        float rest = 0, at = 0, time = 0, lost = 0, pos[3] = {0, 0, 0}, still = 0;
    } roll_;
    struct Wave { int side = 0; float time = 0, from = 0, wait = 0, lost = 0; } wave_;
    struct Hover { bool on = false; float time = 0, from = 0, lost = 0, lift = 0; } hover_;
    float upTime_ = 0, downTime_ = 0;
    bool drawn_ = true, upSeen_ = false;  // drawn_: el gesto de sacarla ya ha contado, hasta deshacerlo
    float lookTime_ = 0, awayTime_ = 0, goneTime_ = 0;
    bool looked_ = true;
    Pinch pinch_[2];
    bool grab_[2] = {false, false};
    float ready_[2] = {0, 0};           // cuánto lleva el índice estirado con la mano cerrada
    bool trigger_[2] = {false, false};
    Pulse reload_;
    Pulse use_, back_, jump_, crouch_, pause_, more_, prev_, next_;
    float useWait_ = 0, backWait_ = 0, pauseWait_ = 0;
    // Pasos por un menú: el stick hasta el tope un instante y suelto otro
    int queue_[2] = {0, 0};
    float stepTime_ = 0;
    int stepNow_[2] = {0, 0};
    bool menuWas_ = false;
    bool touching_ = false, touchSpent_ = false, touchArmed_ = false;
    float touchTime_ = 0;
    TrackedHand left_;                  // la última buena: la derecha la tapa al tocar la muñeca
    float leftAge_ = 1e9f;
};

}  // namespace f3
