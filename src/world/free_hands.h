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
    TrackedHand hand[2];                      // 0 izquierda, 1 derecha
    // Gestos del pulgar que ya reconoce el sistema (XR_META_hand_tracking_microgestures): verdadero un instante al acabarlos
    struct Thumb { bool left = false, right = false, forward = false, back = false, tap = false; } thumb[2];
    bool menuPressed = false;    // el gesto de menú del sistema, con la izquierda
    bool systemGesture[2] = {false, false};  // está llamando al menú de las gafas: no es para el juego
    bool menu = false;           // hay un menú delante: los gestos eligen en él
    bool vats = false;           // es V.A.T.S.: los gatillos siguen valiendo
    bool armed = false;          // lleva un arma en la derecha
    bool map = false;            // y es el mapa: arrastrar con la derecha lo mueve
    bool still = false;          // el juego no le deja andar: se para
};

// Lo que haría cada botón del mando
struct HandGesturesOutput {
    float move[2] = {0, 0}, turn[2] = {0, 0}, pan[2] = {0, 0};  // sticks: derecha y arriba +1
    bool use = false, back = false, jump = false, crouch = false, pause = false, more = false, prevTab = false, nextTab = false;
    bool fire = false, vats = false, reload = false;
    bool run = false;
    bool grab[2] = {false, false};  // mano cerrada
};

// Andar: el pulgar izquierdo desliza hacia delante (otra vez, corre) y un toque o hacia atrás para. O un pellizco con la
// izquierda y arrastrar, como un stick. Girar: el pulgar derecho a los lados, o pellizco y arrastrar. Usar: un toque del
// pulgar derecho o un pellizco corto. Pip-Boy: el índice derecho en la muñeca izquierda (un rato, la luz). Pausa: pellizco
// con la palma izquierda hacia la cara.
// Gatillos: con los otros tres dedos cerrados, doblar el índice. El derecho dispara el arma que lleve; el izquierdo, V.A.T.S.
// Solo valen si antes se ha visto ese índice estirado: cerrar la mano de golpe no dispara. Recargar: un toque del pulgar
// izquierdo sin estar andando.
// En los menús: el pulgar derecho mueve la selección y elige; el izquierdo vuelve (toque), cambia de pestaña (a los lados)
// y enseña más opciones (adelante). Pellizcar y arrastrar también mueve la selección, un paso cada kStep.
class HandGestures {
public:
    static constexpr float kPinch = 0.017f, kPinchOff = 0.032f;  // entre las yemas del pulgar y el índice
    static constexpr float kDead = 0.015f, kFull = 0.07f, kRun = 0.13f;  // arrastrar: nada, a tope y corriendo
    static constexpr float kStep = 0.028f, kTap = 0.4f, kLost = 0.4f;
    static constexpr float kReady = 0.12f, kPull = 0.62f, kRelease = 0.48f, kStraight = 0.42f;  // gatillo, según HandShape::curl
    static constexpr float kTouch = 0.045f, kTouchOff = 0.085f, kLight = 0.8f;  // el índice en el Pip-Boy

    HandGesturesOutput update(const HandGesturesInput& in);
    void reset() { *this = HandGestures(); }
    bool walking() const { return walk_ != 0; }

private:
    struct Pinch {
        bool on = false, dead = false;  // dead: ya no cuenta hasta que lo suelte
        bool moved = false;
        float from[3] = {0, 0, 0}, time = 0;
        float stepped[2] = {0, 0};
    };
    struct Pulse {                      // un botón apretado un momento
        float left = 0;
        void hit(float t = 0.08f) { left = t; }
        bool run(float dt) { const bool on = left > 0; left -= dt; return on; }
    };
    void step(int dx, int dy);
    Pinch pinch_[2];
    bool grab_[2] = {false, false};
    float ready_[2] = {0, 0};           // cuánto lleva el índice estirado con la mano cerrada
    bool trigger_[2] = {false, false};
    Pulse reload_;
    Pulse use_, back_, jump_, crouch_, pause_, more_, prev_, next_;
    float useWait_ = 0, backWait_ = 0, pauseWait_ = 0;
    int walk_ = 0;                      // 0 parado, 1 andando, 2 corriendo
    float nudge_[2] = {0, 0}, nudgeLeft_ = 0;  // un paso atrás o al lado
    float turn_ = 0, turnLeft_ = 0;
    // Pasos por un menú: el stick hasta el tope un instante y suelto otro
    int queue_[2] = {0, 0};
    float stepTime_ = 0;
    int stepNow_[2] = {0, 0};
    bool menuWas_ = false;
    bool touching_ = false, touchSpent_ = false, touchArmed_ = false;
    float touchTime_ = 0;
    float lost_ = 0;
    TrackedHand left_;                  // la última buena: la derecha la tapa al tocar la muñeca
    float leftAge_ = 1e9f;
};

}  // namespace f3
