// Iluminación por píxel de una celda interior. La misma fórmula está en el shader de las gafas
// (android/main.cpp, kVs): si se cambia aquí, hay que cambiarla allí.
#pragma once
#include <cmath>

#include "world/cell.h"

namespace f3 {

// Como el juego (Fallout 3 no corrige la gamma): las luces se suman con sus colores tal cual (byte/255, en gamma)
// y el total multiplica a la textura. Aquí las texturas van en lineal, así que la suma se pasa a lineal al final:
// lineal(textura) · suma^2,2 = lineal(textura · suma). Sumarlas en lineal aplana la caída de la luz y el ángulo
// (todo queda igual de iluminado, sin manchas de luz ni rincones oscuros).
// suma = ambiente + direccional·max(n·d, 0) + Σ color·atenuación·max(n·l, 0); atenuación = max(1 - dist²/radio², 0)
// Se calcula en cada píxel (el juego ilumina por píxel; por vértice, las paredes grandes de pocos vértices se
// quedan sin la mancha de luz).
// Tope suave de la luz sumada: hasta 1 tal cual y luego se acerca a kLightMax sin pasarlo. El juego pinta en HDR
// y la imagen de la celda baja la exposición donde hay mucha luz; sin eso, varias luces juntas (la sala del parto)
// dejaban el suelo blanco y sin textura.
constexpr float kLightMax = 1.6f;
inline float lightShoulder(float l) {
    if (l <= 1.0f) return l > 0 ? l : 0;
    return 1.0f + (kLightMax - 1.0f) * (1.0f - std::exp(-(l - 1.0f) / (kLightMax - 1.0f)));
}

// emissive: el color propio del material (NiMaterialProperty), que el juego suma a la luz
// gain: la exposición automática (world/exposure.h), en lineal. Se aplica a la suma antes del tope suave, para que
// lo que ya estaba muy iluminado no se queme
inline void pixelLight(const CellScene& sc, const Placement& p, const float world[3], const float n[3],
                       const float emissive[3], float out[3], float gain = 1) {
    float nd = n[0] * sc.directionalDir[0] + n[1] * sc.directionalDir[1] + n[2] * sc.directionalDir[2];
    nd = nd > 0 ? nd : 0;
    for (int k = 0; k < 3; ++k) out[k] = sc.ambientG[k] + sc.directionalG[k] * nd + emissive[k];
    for (int i = 0; i < p.lightCount; ++i) {
        const PointLight& L = sc.lights[size_t(p.lights[i])];
        float d[3] = {L.pos[0] - world[0], L.pos[1] - world[1], L.pos[2] - world[2]};
        float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        float att = 1.0f - d2 / (L.radius * L.radius);
        if (att <= 0) continue;
        float inv = 1.0f / (std::sqrt(d2) + 1e-4f);
        float nl = (n[0] * d[0] + n[1] * d[1] + n[2] * d[2]) * inv;
        if (nl <= 0) continue;
        for (int k = 0; k < 3; ++k) out[k] += L.colorG[k] * att * nl;
    }
    const float g = gain == 1 ? 1.0f : std::pow(gain, 1.0f / 2.2f);
    for (int k = 0; k < 3; ++k) out[k] = std::pow(lightShoulder(out[k] * g), 2.2f);
}

// Niebla de la celda: 1 - ((lejos - d) / (lejos - cerca)) ^ potencia, entre 0 y 1 (igual que el exterior;
// el juego le pasa al shader lejos, lejos - cerca y la potencia del XCLL). La misma fórmula está en el shader
// de fragmentos de las gafas.
inline float fogFactor(const CellScene& sc, float dist) {
    if (sc.fogFar <= sc.fogNear) return 0;
    float f = (sc.fogFar - dist) / (sc.fogFar - sc.fogNear);
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    return 1.0f - std::pow(f, sc.fogPower);
}

}  // namespace f3
