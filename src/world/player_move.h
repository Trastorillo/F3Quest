// A qué velocidad va el jugador con el stick: anda, o corre si está encendido correr (como "correr siempre" en el PC),
// más o menos deprisa según lo que se empuje. Los valores son los GMST del ESM; el cálculo es el del juego: base ·
// SpeedMult · piernas · agachado, y por fMoveRunMult al correr. No depende de las gafas (f3info correr lo prueba).
#pragma once
#include <functional>
#include <string>

namespace f3 {

struct PlayerMoveSettings {
    // De reserva, los mismos que trae Fallout3.esm
    float base = 77;          // fMoveBaseSpeed: andar (unidades/s)
    float runMult = 4;        // fMoveRunMult
    float sneakMult = 0.57f;  // fMoveSneakMult
    float oneLeg = 0.85f;     // fMoveOneCrippledLegSpeedMult
    float twoLegs = 0.75f;    // fMoveTwoCrippledLegsSpeedMult
    void read(const std::function<double(const std::string&, double)>& gmst);
};

// Cómo está el jugador en este fotograma
struct PlayerMoveInput {
    float stick = 0;             // cuánto se empuja el stick (0-1)
    bool run = false;            // correr encendido (stick derecho pulsado)
    bool sneaking = false;
    bool toddler = false;        // bebé (CG01): gatea a su paso y no corre
    bool swimming = false;       // en el agua, la velocidad de nadar de siempre
    bool overEncumbered = false; // con demasiado peso no se puede correr
    int crippledLegs = 0;        // 0 a 2
    float speedMult = 100;       // valor de actor SpeedMult
    float dt = 0;
};

class PlayerMove {
public:
    static constexpr float kDeadZone = 0.15f;
    static constexpr float kFullWalk = 0.5f;      // desde aquí se anda al paso entero
    static constexpr float kBlendSeconds = 0.2f;  // lo que tarda en pasar de andar a correr
    // Cuenta como correr (IsRunning, pasos, sigilo) desde estas veces el paso de andar, y deja de contar por debajo de
    // las otras. Con el stick a medias se va más despacio, y despacio no se corre
    static constexpr float kRunOn = 2.0f, kRunOff = 1.8f;
    static constexpr float kToddlerSpeed = 63, kSwimSpeed = 140;

    PlayerMoveSettings settings;
    // Velocidad (unidades/s) hacia donde va el stick; 0 si no se mueve
    float update(const PlayerMoveInput& in);
    bool running() const { return running_; }  // corre de verdad (IsRunning, pasos, sigilo)
    float runBlend() const { return legs_; }   // 0 andando, 1 corriendo a tope, según lo que se avanza: las piernas
    bool blockedByWeight() const { return blocked_; }  // querría correr, pero lleva demasiado peso
    void stop();

private:
    bool running_ = false, blocked_ = false;
    float run_ = 0, sneak_ = 0, legs_ = 0;
};

}  // namespace f3
