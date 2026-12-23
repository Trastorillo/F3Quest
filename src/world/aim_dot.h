// El punto rojo de la puntería: un cuadrado de cara al ojo, siempre del mismo tamaño a la vista. La misma cuenta en las
// gafas (android/combat_vr) y en la vista previa del PC (f3info punteria).
#pragma once
#include <algorithm>
#include <cmath>

namespace f3 {

constexpr float kAimDotRadius = 0.0045f;  // radio entre distancia: medio grado de ancho
constexpr float kAimDotLift = 4;          // radios que se acerca al ojo para no pelearse con la superficie en la que está

// Las cuatro esquinas, en el mundo. Se acerca por la línea de cada ojo: en la imagen no se mueve, así que se sigue viendo
// a la distancia de la superficie. false: pegado al ojo, no se pinta
inline bool aimDotQuad(const float pos[3], const float eye[3], float out[4][3]) {
    float to[3] = {eye[0] - pos[0], eye[1] - pos[1], eye[2] - pos[2]};
    const float l = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
    if (l < 8) return false;
    for (float& v : to) v /= l;
    float side[3] = {-to[1], to[0], 0};
    const float sl = std::sqrt(side[0] * side[0] + side[1] * side[1]);
    if (sl < 1e-3f) side[0] = 1, side[1] = 0;
    else side[0] /= sl, side[1] /= sl;
    const float up[3] = {to[1] * side[2] - to[2] * side[1], to[2] * side[0] - to[0] * side[2], to[0] * side[1] - to[1] * side[0]};
    const float lift = std::max(l * kAimDotRadius * kAimDotLift, 0.5f), r = (l - lift) * kAimDotRadius;
    static const float k[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int i = 0; i < 4; ++i)
        for (int c = 0; c < 3; ++c) out[i][c] = pos[c] + to[c] * lift + (side[c] * k[i][0] + up[c] * k[i][1]) * r;
    return true;
}

}  // namespace f3
