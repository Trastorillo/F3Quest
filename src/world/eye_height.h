// Altura de los ojos del jugador: lleva la de sus ojos de verdad (metros sobre el suelo de la habitación) a la de los ojos
// del personaje de pie. El personaje mide siempre lo mismo; lo que cambia es cuánto se sube o se baja la vista. Se mide al
// empezar, al centrar la vista y al cambiar de postura, y se corrige sola cuando el jugador se levanta del sofá o se
// vuelve a sentar. No depende de las gafas (f3info altura lo prueba).
#pragma once

namespace f3 {

class EyeHeight {
public:
    static constexpr float kUnitsPerMeter = 70.0f;
    static constexpr float kRise = 0.10f;      // m: lo más que los ojos pasan de la altura del personaje (de puntillas)
    static constexpr float kSitDrop = 0.25f;   // m: lo que bajan por lo menos los ojos al sentarse
    static constexpr float kStanding = 1.40f;  // m: por encima, los ojos medidos eran los de alguien de pie

    // Ahora mismo (el menú de centrar la vista, el ajuste de postura, al empezar): esta altura es la de estar erguido.
    // Durante unos segundos se sigue ajustando: al ponerse las gafas la primera medida suele ser mala.
    void recenter() { pending_ = true; }
    // y: altura de los ojos de verdad (m). seated: se juega sentado. target: la de los ojos del personaje de pie (unidades).
    // Devuelve lo que hay que sumar a la vista (unidades).
    float update(float y, float dt, bool seated, float target);
    float offset() const { return offset_; }
    float base() const { return base_; }  // la altura de verdad que se da por erguida (m)

private:
    bool pending_ = true;
    float base_ = 0, offset_ = 0;
    float still_ = 0, stillTime_ = 0;  // alrededor de qué altura está quieta la cabeza, y desde cuándo
    float fresh_ = 0;                  // s que quedan de ajuste tras medir
};

}  // namespace f3
