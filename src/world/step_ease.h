// El jugador sube y baja escalones, bordillos y tablones de golpe: los pies saltan en un fotograma y la vista con ellos. Aquí
// la vista (y el cuerpo que cuelga de ella) va detrás de los pies un momento, y una escalera se sube como una rampa. Los
// choques siguen con los pies de verdad. El original hace algo parecido con la cápsula del personaje (Havok), que no salta.
#pragma once
#include <algorithm>
#include <cmath>

namespace f3 {

class StepEase {
public:
    static constexpr float kRate = 16.0f;  // por segundo (muelle sin rebote): un escalón se reparte en un cuarto de segundo
    static constexpr float kGrade = 6.0f;  // lo que tarda en darse cuenta de que es una cuesta y no un bordillo
    static constexpr float kMost = 48.0f;  // lo más que se separa la vista de los pies (~70 cm), corriendo por una escalera empinada

    // La altura de los pies de verdad. shown: la que se enseña; si no es la que se dejó, alguien lo ha movido de sitio (puerta,
    // guion, partida cargada) y no hay nada que alisar
    float feet(float shown) {
        if (shown != shown_) lag_ = vel_ = grade_ = 0;
        return shown + lag_;
    }
    // Después de andar, de before a after. onFoot: pisaba y pisa suelo; en el aire, la caída ya es suave. slope: la cuesta del
    // suelo que se pisa (subida por unidad avanzada) y moved, lo avanzado: en una rampa larga la vista no se queda atrás, pero
    // un bordillo biselado es un escalón más. Devuelve la altura que se enseña
    float update(float before, float after, bool onFoot, float slope, float moved, float dt) {
        if (!onFoot) grade_ = 0;
        else {
            grade_ += (slope - grade_) * (1 - std::exp(-kGrade * std::max(dt, 0.0f)));
            // Al acabarse la cuesta manda la de ahora: la vista no sigue subiendo sola
            const float known = slope * grade_ <= 0 ? 0.0f : std::fabs(slope) < std::fabs(grade_) ? slope : grade_;
            lag_ += after - before - known * moved;
        }
        // Amortiguado justo, resuelto exacto: da lo mismo a 72 que a 36 imágenes por segundo, y nunca se pasa de largo
        dt = std::max(dt, 0.0f);
        const float k = std::exp(-kRate * dt), push = (vel_ + kRate * lag_) * dt;
        vel_ = (vel_ - kRate * push) * k;
        lag_ = (lag_ + push) * k;
        if (std::fabs(lag_) > kMost) lag_ = std::copysign(kMost, lag_), vel_ = 0;
        if (std::fabs(lag_) < 0.02f && std::fabs(vel_) < 0.5f) lag_ = vel_ = 0;
        return shown_ = after - lag_;
    }
    float lag() const { return lag_; }

private:
    float lag_ = 0, vel_ = 0, grade_ = 0, shown_ = 1e30f;
};

}  // namespace f3
