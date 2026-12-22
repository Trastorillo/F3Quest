// A qué velocidad va el jugador con el stick: anda con el stick a medias y corre con él a tope, como en la consola
// (Fallout 3 no tiene botón de correr). Los valores son los GMST del ESM; el cálculo es el del juego: base ·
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
    static constexpr float kRunOn = 0.85f, kRunOff = 0.70f;  // el stick echa a correr / vuelve a andar
    static constexpr float kFullWalk = 0.5f;                 // desde aquí se anda al paso entero
    static constexpr float kBlendSeconds = 0.2f;             // lo que tarda en pasar de andar a correr
    static constexpr float kToddlerSpeed = 63, kSwimSpeed = 140;

    PlayerMoveSettings settings;
    // Velocidad (unidades/s) hacia donde va el stick; 0 si no se mueve
    float update(const PlayerMoveInput& in);
    bool running() const { return running_; }  // corre (IsRunning, pasos, sigilo): lo que quiere el stick, sin suavizar
    float runBlend() const { return run_; }    // 0 andando, 1 corriendo (suavizado): las piernas
    bool blockedByWeight() const { return blocked_; }  // querría correr, pero lleva demasiado peso
    void stop();

private:
    bool wants_ = false, running_ = false, blocked_ = false;
    float run_ = 0, sneak_ = 0;
};

}  // namespace f3
