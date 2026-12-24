#include "world/eye_height.h"

#include <algorithm>
#include <cmath>

namespace f3 {

float EyeHeight::update(float y, float dt, bool seated, float target) {
    if (pending_) {
        pending_ = false;
        base_ = still_ = y;
        stillTime_ = 0;
        fresh_ = 5;
        return offset_ = target - y * kUnitsPerMeter;
    }
    // Quieta: a menos de 3 cm de still_
    if (std::fabs(y - still_) > 0.03f) still_ = y, stillTime_ = 0;
    else stillTime_ += dt;
    const float up = still_ - base_;
    bool measure = false;
    if (fresh_ > 0) {
        fresh_ -= dt;
        measure = std::fabs(up) > 0.03f && stillTime_ > 0.5f;
    }
    // Más alto que erguido no se está: se había medido sentado, encogido o con las gafas a medio poner
    if (up > 0.05f && stillTime_ > 0.6f) measure = true;
    // Estaba de pie y se ha sentado. Solo si se juega sentado: de pie, bajar tanto es agacharse de verdad. Desde el sofá,
    // echarse hacia delante no cuenta (la altura medida ya era la de alguien sentado)
    if (seated && base_ > kStanding && up < -kSitDrop && stillTime_ > 1.0f) measure = true;
    // Se ha ido escurriendo en el asiento, o ha cambiado el peso de pierna
    if (up < -0.05f && up > -0.20f && stillTime_ > 10.0f) measure = true;
    if (measure) base_ = y;
    const float goal = target - base_ * kUnitsPerMeter;
    offset_ += (goal - offset_) * std::min(1.0f, dt * 4.0f);
    // Mientras se levanta, la vista no pasa de la altura del personaje: no crece ni se despega del cuerpo
    offset_ = std::min(offset_, target + kRise * kUnitsPerMeter - y * kUnitsPerMeter);
    return offset_;
}

}  // namespace f3
