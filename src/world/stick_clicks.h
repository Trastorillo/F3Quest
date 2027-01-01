// Los clics de los dos sticks: el izquierdo (L3) agacha y levanta, el derecho (R3) enciende y apaga correr, y los dos
// a la vez durante 3 s, el puntero láser de depuración. Al juntarse los dos se deshace lo que hubiera cambiado cada
// uno, y hasta soltar ambos no cuenta ninguno. No depende de las gafas (f3info correr lo prueba).
#pragma once

namespace f3 {

struct StickClicks {
    static constexpr float kHoldSeconds = 3;
    bool crouched = false;
    bool run = false;  // correr encendido: se queda como está también parado

    struct Events {
        bool run = false;    // R3 acaba de encender o apagar correr
        bool laser = false;  // los dos llevan 3 s pulsados
    };
    // left, right: pulsados ahora. canRun: R3 cuenta (sin menús delante). canLaser: la combinación cuenta
    Events update(bool left, bool right, bool canRun, bool canLaser, float dt) {
        Events e;
        if (left && right) {
            if (!both_) {
                if (leftChanged_) crouched = !crouched;
                if (rightChanged_) run = !run;
                leftChanged_ = rightChanged_ = false;
                both_ = true, spent_ = false, held_ = 0;
            }
            if (!canLaser) spent_ = true;  // con un menú delante no vale: hay que soltar y volver a pulsar
            held_ += dt;
            if (!spent_ && held_ >= kHoldSeconds) spent_ = e.laser = true;
        } else if (both_) {
            held_ = 0;
            if (!left && !right) both_ = false;
        } else {
            if (left && !left_) crouched = !crouched, leftChanged_ = true;
            if (right && !right_ && canRun) run = !run, rightChanged_ = e.run = true;
            if (!left) leftChanged_ = false;
            if (!right) rightChanged_ = false;
        }
        left_ = left, right_ = right;
        return e;
    }
    // Partida nueva o cargada: se empieza como se dejó la última vez (GameOptions::running)
    void start(bool running) { run = running, rightChanged_ = false; }

private:
    bool left_ = false, right_ = false;
    bool leftChanged_ = false, rightChanged_ = false;  // lo ha cambiado la pulsación que aún sigue
    bool both_ = false, spent_ = false;
    float held_ = 0;
};

}  // namespace f3
