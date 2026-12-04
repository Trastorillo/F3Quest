// Iluminación por vértice de una celda interior. La misma fórmula está en el shader de las gafas
// (android/main.cpp, kVs): si se cambia aquí, hay que cambiarla allí.
#pragma once
#include <cmath>

#include "world/cell.h"

namespace f3 {

// luz = ambiente + direccional·max(n·d, 0) + Σ color·atenuación·max(n·l, 0)
// atenuación = max(1 - dist²/radio², 0)
inline void vertexLight(const CellScene& sc, const Placement& p, const float world[3], const float n[3], float out[3]) {
    float nd = n[0] * sc.directionalDir[0] + n[1] * sc.directionalDir[1] + n[2] * sc.directionalDir[2];
    nd = nd > 0 ? nd : 0;
    for (int k = 0; k < 3; ++k) out[k] = sc.ambient[k] + sc.directional[k] * nd;
    for (int i = 0; i < p.lightCount; ++i) {
        const PointLight& L = sc.lights[size_t(p.lights[i])];
        float d[3] = {L.pos[0] - world[0], L.pos[1] - world[1], L.pos[2] - world[2]};
        float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        float att = 1.0f - d2 / (L.radius * L.radius);
        if (att <= 0) continue;
        float inv = 1.0f / (std::sqrt(d2) + 1e-4f);
        float nl = (n[0] * d[0] + n[1] * d[1] + n[2] * d[2]) * inv;
        if (nl <= 0) continue;
        for (int k = 0; k < 3; ++k) out[k] += L.color[k] * att * nl;
    }
}

// Niebla lineal de la celda: 0 hasta fogNear, 1 desde fogFar (distancia al ojo, unidades del juego).
// La misma fórmula está en el shader de fragmentos de las gafas.
inline float fogFactor(const CellScene& sc, float dist) {
    if (sc.fogFar <= sc.fogNear) return 0;
    float f = (dist - sc.fogNear) / (sc.fogFar - sc.fogNear);
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

}  // namespace f3
