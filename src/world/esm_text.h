// Textos de los subregistros del ESM: cadenas terminadas en cero, en la página de códigos del juego (data/charset.h).
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "data/charset.h"
#include "data/esm.h"

namespace f3 {

inline std::string zstring(const SubRecord& s) {
    const char* p = reinterpret_cast<const char*>(s.data);
    size_t n = 0;
    while (n < s.size && p[n]) ++n;
    return std::string(p, n);
}

// WRLD ONAM: cómo cae un mundo sobre el dibujo del mapa. Encoge o crece alrededor de su propio centro (el de NAM0 y NAM9),
// y luego se corre: en el mapa, p * scale + (x, y)
struct MapFit { float scale = 1, x = 0, y = 0; };
inline MapFit mapFit(const std::vector<SubRecord>& world) {
    float on[3] = {1, 0, 0}, lo[2] = {0, 0}, hi[2] = {0, 0};
    for (const SubRecord& s : world) {
        if (s.type == fourcc("ONAM") && s.size >= 12) std::memcpy(on, s.data, sizeof on);
        else if (s.type == fourcc("NAM0") && s.size >= 8) std::memcpy(lo, s.data, sizeof lo);
        else if (s.type == fourcc("NAM9") && s.size >= 8) std::memcpy(hi, s.data, sizeof hi);
    }
    MapFit f;
    f.scale = on[0] > 0 ? on[0] : 1, f.x = on[1], f.y = on[2];
    if (f.scale != 1 && lo[0] <= hi[0] && lo[1] <= hi[1]) f.x += (lo[0] + hi[0]) / 2 * (1 - f.scale), f.y += (lo[1] + hi[1]) / 2 * (1 - f.scale);
    return f;
}

}  // namespace f3
