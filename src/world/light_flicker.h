// Luces que parpadean o laten (las que lo piden en su LIGH: unas 440 de las 12 000 colocadas). Como en el juego: las que parpadean
// oscilan sin repetirse entre la mitad larga de su fuerza y toda ella; las que laten bajan hasta un cuarto y vuelven, en
// línea recta. Las lentas, a la mitad de ritmo. Cuánto duran de verdad no se sabe: las dos van a ojo.
//
// Sin estado: la fuerza sale de la hora y del sitio de la luz, así que vale la misma para los dos ojos y para quien la mire.
#pragma once
#include <cmath>
#include <cstdint>

#include "world/cell.h"

namespace f3 {

constexpr uint32_t kLightFlickers = 0x8, kLightFlickersSlow = 0x40, kLightPulses = 0x80, kLightPulsesSlow = 0x100;
constexpr uint32_t kLightVaries = kLightFlickers | kLightFlickersSlow | kLightPulses | kLightPulsesSlow;

// Por cuánto se multiplica su color en ese segundo
inline float lightLevel(const PointLight& L, double seconds) {
    if (!(L.flags & kLightVaries)) return 1;
    if (!(L.flags & (kLightFlickers | kLightFlickersSlow))) {
        const double leg = 0.75 / (L.flags & kLightPulsesSlow ? 0.05 : 0.1);  // lo que tarda en bajar
        const double at = std::fmod(seconds, 2 * leg) / leg;                    // 0 a 2
        return float(1 - 0.75 * (at < 1 ? at : 2 - at));
    }
    // Cada una por su cuenta: dos velas juntas no van a la vez
    const double seed = std::fmod(std::fabs(double(L.pos[0]) * 0.137 + double(L.pos[1]) * 0.311 + double(L.pos[2]) * 0.173), 100.0);
    const double t = (L.flags & kLightFlickersSlow ? 0.5 : 1.0) * seconds + seed;
    const double wave = 0.5 * std::sin(5.3 * t) + 0.3 * std::sin(8.7 * t + 1.3) + 0.2 * std::sin(13.1 * t + 0.7);  // -1 a 1
    return float(0.775 + 0.225 * wave);
}

}  // namespace f3
