// Jugar sin mandos, con las manos que ven las cámaras de las gafas (XR_EXT_hand_tracking): de las 26 articulaciones de cada
// mano salen la mano del juego, sus dedos y los gestos que hacen de botones. Solo cuentas, sin GL ni Android: en las gafas
// lo usa android/hand_input.cpp y en el PC lo comprueba f3info libres.
// Medidas en metros y en el espacio de la sala (STAGE): x derecha, y arriba, z hacia atrás.
#pragma once
#include <algorithm>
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

// La postura de descanso, en radianes: con las manos así ni anda ni gira. De fábrica, el puño izquierdo vertical y la palma derecha
// horizontal, según los miden los nudillos (grados tomados jugando); se puede calibrar (HandCalibration)
struct HandRest {
    float ahead = -0.087f, right = 0.105f;  // hacia dónde se inclina el puño: adelante y a la derecha
    float palm = 0.157f;                    // lo que se ladea la palma: el pulgar más alto que el meñique
};

struct HandGesturesInput {
    HandRest rest;
    float dt = 0;
    float head[3] = {0, 0, 0}, headYaw = 0;  // adelante = (-sin, -cos) en x, z
    float look[3] = {0, 0, -1};              // hacia dónde mira, con su inclinación
    TrackedHand hand[2];                      // 0 izquierda, 1 derecha
    bool menuPressed = false;    // el gesto de menú del sistema, con la izquierda
    bool systemGesture[2] = {false, false};  // está llamando al menú de las gafas: no es para el juego
    bool menu = false;           // hay un menú delante: los gestos eligen en él
    bool pointer = false;        // y se maneja con el láser (menu_pointer.h): el pellizco derecho es suyo. Sin menu, la pantalla de radio del Vertibird: la izquierda sigue pilotando
    bool pip = false;            // es el Pip-Boy: mirarse otra vez la muñeca lo cierra
    bool pipWrist = false;       // y está en la muñeca: lo cierra bajar el brazo
    bool vats = false;           // es V.A.T.S.: los gatillos siguen valiendo
    bool armed = false;          // lleva un arma en la derecha
    bool map = false;            // y es el mapa: arrastrar con la derecha lo mueve
    bool still = false;          // el juego no le deja andar: se para
    bool busy[2] = {false, false};  // esa mano lleva algo cogido: moverla es para eso
    float squat = 0;             // lo agachado que va: 0 de pie, 1 en cuclillas
    bool near = false;           // la derecha tiene al lado algo que coger: bajarla es ir a por ello
    bool seated = false;         // en una silla: subir la palma levanta de ella, y no se agacha
    bool support = false;        // la izquierda sujeta el arma: hasta que la suelte no anda ni hace nada más
    bool mayFly = false, flying = false;  // el ajuste de volar está encendido; y va por el aire
    bool craft = false;          // y es pilotando el Vertibird, con las piernas debajo de la mano
};

// Lo que haría cada botón del mando
struct HandGesturesOutput {
    float move[2] = {0, 0}, turn[2] = {0, 0}, pan[2] = {0, 0};  // sticks: derecha y arriba +1
    bool use = false, back = false, jump = false, pause = false, more = false, prevTab = false, nextTab = false;
    bool fire = false, vats = false, reload = false;
    bool run = false;
    bool grab[2] = {false, false};  // mano cerrada
    bool press = false;             // pellizco derecho, para el láser de los menús
    bool draw = false, stow = false;  // sacar y guardar el arma (un solo fotograma)
    bool closePip = false;
    bool takeOff = false, land = false;  // las dos palmas arriba: subiéndolas, despegar; bajándolas, al suelo (un solo fotograma)
    float squat = -1;               // lo agachado que tiene que ir (-1: como esté)
    bool palm = false;              // la derecha, abierta con la palma hacia abajo, está mandando
    float lift = 0;                 // volando: sube (hasta 1) o baja (hasta -1)
};

// El puño izquierdo cerrado es una palanca con el centro siempre en el mismo sitio (HandRest): el puño vertical, con el pulgar arriba.
// Inclinarlo anda hacia ese lado, más deprisa cuanto más, y muy inclinado corre. Si se cierra torcido no hace nada hasta ponerlo recto.
// Al abrirlo se para. Con el puño cerrado las cámaras casi no ven el pulgar, pero la mano entera sí: por eso no va con él. Un
// toque suyo en el índice recarga (izquierdo) o usa. También se anda pellizcando y arrastrando. Usar: además, un pellizco corto
// con la derecha.
// La derecha abierta y plana, con la palma hacia abajo, lleva la cámara y el cuerpo. El centro es siempre la palma horizontal, y
// hasta que no pasa por ahí no manda: ladearla gira; bajarla agacha tanto como se
// baje y subirla levanta, y al cerrarla se queda a esa altura. Cerrada, con un arma o cogiendo
// algo no hace nada de eso. Cuenta desde que la mano se para así: llevarla hasta ahí no es un gesto.
// Saltar: con el puño izquierdo cerrado, un tirón suyo hacia arriba.
// Volar, si está encendido: las dos manos abiertas con las palmas hacia arriba, y levantarlas, despega un poco (HandFlight); bajarlas así
// lleva al suelo. En el aire se anda y se gira igual, y cuanto más se sube o se baja la derecha desde donde se paró, más deprisa se
// sube o se baja. Cerrarla deja quieto en el aire.
// Arma: con los otros tres dedos cerrados y el índice estirado, levantar el pulgar la saca y bajarlo la guarda. Ese índice es
// el gatillo; el izquierdo, igual, V.A.T.S. Recién guardada tarda en poder salir: la mano pasa por ahí al relajarse. Solo valen si antes se ha visto el índice estirado: cerrar la mano no dispara.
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
    // Inclinar el puño desde su descanso, en radianes: hasta dónde vale para empezar, nada, al paso entero, corriendo y corriendo a tope
    static constexpr float kFistNear = 0.42f, kTiltDead = 0.227f, kTiltFull = 0.49f, kTiltBack = 0.45f, kTiltRun = 0.58f, kTiltWalk = 0.51f, kTiltSprint = 0.80f;
    static constexpr float kWalkFrom = 0.17f, kWalkFull = 0.5f;  // el stick: echar a andar y el paso entero (PlayerMove)
    static constexpr float kSpeedUp = 1.2f, kSlowDown = 6;       // lo que cambia por segundo, al acelerar y al frenar
    // Ladear la palma desde el suyo: hasta dónde vale para empezar, nada y a tope; hacia la izquierda la muñeca da menos
    static constexpr float kPalmNear = 0.384f;
    static constexpr float kRollDead = 0.262f, kRollFull = 0.70f, kRollFullLeft = 0.52f;
    static constexpr float kTurnUp = 1.6f, kTurnDown = 8;
    static constexpr float kLiftUp = 1.6f, kLiftDown = 5;
    static constexpr float kSettle = 0.25f, kSettled = 0.12f;  // m/s y segundos: la mano ya está quieta en su sitio
    static constexpr float kDip = 0.035f, kSquat = 0.22f;      // lo que hay que bajarla para empezar, y de pie a en cuclillas
    static constexpr float kFast = 1.1f;                       // m/s: gesticular, no girar
    static constexpr float kFall = 1.0f;                       // m/s: el brazo que se deja caer no agacha
    static constexpr float kJump = 0.07f, kJumpLag = 0.15f;    // el tirón hacia arriba: lo que deja atrás a una referencia que la sigue en esos segundos
    static constexpr float kLiftDead = 0.04f, kLiftFull = 0.28f;  // volar: nada y a tope
    // Pilotando: bajar pide mucho menos, y por debajo de kLap (metros bajo los ojos) la mano está en las piernas, no en su sitio
    static constexpr float kCraftDown = 0.12f, kLap = 0.50f;
    static constexpr float kPalmsUp = 0.15f, kPalmsMove = 0.10f;  // las dos palmas arriba: segundos antes de contar y metros que hay que moverlas
    static constexpr float kStowed = 1.0f, kWary = 3.0f;       // tras guardar el arma: lo que no puede salir, y lo que cuesta algo más
    static constexpr float kThumbUp = 0.6f, kThumbDown = 0.4f;  // lo que apunta hacia arriba en la mano de pistola
    static constexpr float kReady = 0.12f, kPull = 0.62f, kRelease = 0.48f, kStraight = 0.42f;  // gatillo, según HandShape::curl
    static constexpr float kReadyLeft = 0.25f;  // el puño izquierdo se cierra a menudo, para andar
    static constexpr float kTouch = 0.045f, kTouchOff = 0.085f, kLight = 0.8f;  // el índice en el Pip-Boy

    HandGesturesOutput update(const HandGesturesInput& in);
    void reset() { *this = HandGestures(); }
    // Para el registro: cuántas veces se ha cerrado el puño y hasta dónde se han inclinado las manos
    struct Stats { int fists = 0, taps[2] = {0, 0}, jumps = 0; float tilt[4] = {0, 0, 0, 0}, roll[2] = {0, 0}, palm = 0, squat = 0; } stats;  // tilt: adelante, atrás, izquierda y derecha; roll: a cada lado; palm: segundos con la palma mandando; squat: lo más agachado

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
    void palm(const HandGesturesInput& in, const HandShape& s, bool have, float dt, HandGesturesOutput& o);
    void pistol(const HandGesturesInput& in, const HandShape& s, float shut, bool have, float dt, HandGesturesOutput& o);
    void wristLook(const HandGesturesInput& in, bool have, const float right[3], float dt, HandGesturesOutput& o);
    void step(int dx, int dy);
    Thumb thumb_[2];
    // La palanca izquierda: cómo estaba la mano al cerrarla (columnas), hacia dónde era adelante, su inclinación y el stick que da
    struct Lean {
        bool on = false, run = false, set = false;  // set: ya ha estado recto
        float rest[9] = {}, yaw = 0, at[2] = {0, 0}, out[2] = {0, 0}, time = 0, lost = 0;
        float up = 0, was = 0, calm = 0;       // la altura respecto a la cabeza y lo que lleva quieto en ella: levantar el brazo no es un tirón
    } lean_;
    bool leanSpent_ = false;            // ese puño se cerró para otra cosa: hasta abrirlo no anda
    struct Palm {
        bool on = false, set = false, drag = false, flew = false;  // set: ya quieta, manda; drag: está cambiando la altura
        float at[3] = {0, 0, 0}, v = 0, speed = 0, time = 0, lost = 0;
        float tilt = 0, turn = 0;
        float from = 0, base = 0, calm = 0, old[4] = {}, oldTime = 0;  // la altura de la mano y lo agachado que iba al empezar
        float up = 0, stand = 0, lift = 0;
    } palm_;
    float jumpWait_ = 0, stowed_ = 1e9f, away_ = 0;  // stowed_: desde que se guardó el arma; away_: sin ver la izquierda
    bool armedWas_ = false;
    float upTime_ = 0, downTime_ = 0;
    bool drawn_ = true, upSeen_ = false;  // drawn_: el gesto de sacarla ya ha contado, hasta deshacerlo
    float lookTime_ = 0, awayTime_ = 0, goneTime_ = 0;
    bool looked_ = true;
    Pinch pinch_[2];
    bool grab_[2] = {false, false};
    float ready_[2] = {0, 0};           // cuánto lleva el índice estirado con la mano cerrada
    bool trigger_[2] = {false, false};
    Pulse reload_;
    Pulse use_, back_, jump_, pause_, more_, prev_, next_;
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
    // Las dos palmas arriba: cuánto llevan, lo más bajo y lo más alto de cada una, y si ya han hecho lo suyo
    float palmsUp_ = 0, palmsGone_ = 0, palmsLow_[2] = {0, 0}, palmsHigh_[2] = {0, 0};
    bool palmsSpent_ = false;
    float airTop_ = 0, airTime_ = 1e9f;  // la derecha al despegar, y desde cuándo: volver de ahí a su sitio no baja
};

// El despegue y el aterrizaje sin botones: sube a unos 40 cm y ahí se queda, o baja despacio hasta el suelo. Mover la palma manda más
struct HandFlight {
    static constexpr float kHover = 28;  // unidades del juego
    int way = 0;                         // 1 subiendo, -1 bajando
    float to = 0, time = 0;
    void rise(float z) { way = 1, to = z + kHover, time = 0; }
    void sink() { way = -1, time = 0; }
    // Lo que sube o baja (de -1 a 1, como la palma) estando a la altura z
    float update(float z, float palm, float dt) {
        if (palm != 0) way = 0;
        if (way == 0) return palm;
        time += dt;
        if (way < 0) return -std::min(0.35f, 0.08f + 0.1f * time);
        if (z >= to - 0.5f || time > 4) return way = 0, 0.0f;  // ya está, o hay un techo
        return std::clamp((to - z) * 0.003f, 0.006f, 0.045f);
    }
};

// Medir la postura de descanso: el puño izquierdo cerrado y la mano derecha abierta, con la palma hacia abajo, quietos donde a uno le
// resulte cómodo
class HandCalibration {
public:
    enum Step { kOff, kReady, kHold, kDone, kFail };  // el mismo orden que en los ajustes (GameOptions::restStep)
    static constexpr float kSettle = 1.0f, kNeed = 1.5f, kLimit = 15, kShown = 3;  // segundos: lo de antes de mirar, quietas, lo que espera y lo que se ve el resultado
    void start() { *this = HandCalibration(), step_ = kReady; }
    void fail() { step_ = kFail, time_ = 0; }
    void cancel() { *this = HandCalibration(); }
    bool busy() const { return step_ == kReady || step_ == kHold; }
    Step step() const { return step_; }
    // true: acaba de medirla, en out
    bool update(const HandGesturesInput& in, HandRest& out);
    // Cada fotograma, haya manos o no
    void tick(float dt);

private:
    Step step_ = kOff;
    float time_ = 0, still_ = 0, sum_[3] = {0, 0, 0}, from_[3] = {0, 0, 0};
    int count_ = 0;
};

}  // namespace f3
