// De un ojo al otro sin volver a multiplicar por el mundo (android/stereo.h). Sin GL: lo comprueba f3info ojos.
#pragma once
#include <cmath>
#include <cstring>

namespace f3 {

// En Quest 3 se vio imagen doble en movimiento con MSAA y SpaceWarp juntos.
// Mantener la preferencia del usuario para los fotogramas sin SpaceWarp.
constexpr int eyeSamples(bool warp, int requested, int limit, bool explicitDepth = false) {
    return warp && !explicitDepth ? 1 : (requested < limit ? requested : limit);
}

// La profundidad de la muestra más cercana, a partir de lo que deja la gráfica al juntar dos: la media de la cercanía
// (1 - profundidad) y la de su cuadrado. Si solo se queda con una de las dos, sale esa. Igual que en space_warp.cpp
inline float nearestDepth(float mean, float square) {
    const float v = square - mean * mean;
    const float e = v > mean * mean * 1e-6f ? mean + std::sqrt(v) : mean;  // menos que eso es redondeo
    return 1.0f - (e < 1.0f ? e : 1.0f);
}

inline void mulD(const double* a, const double* b, double* out) {  // out = a * b, en columnas
    double r[16];
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 4; ++i) {
            double v = 0;
            for (int k = 0; k < 4; ++k) v += a[k * 4 + i] * b[c * 4 + k];
            r[c * 4 + i] = v;
        }
    std::memcpy(out, r, sizeof r);
}

// (x, y, 1, w) del recorte del primer ojo -> recorte del otro. Vale para lo que viene de un punto con w = 1.
// proj: en perspectiva, con m[11] = -1. view: rígida
inline void eyeToEye(const float proj0[16], const float view0[16], const float proj1[16], const float view1[16], double out[16]) {
    // Del recorte a la vista del primero: la distancia es w, y con ella salen x e y
    const double sx = 1.0 / double(proj0[0]), sy = 1.0 / double(proj0[5]);
    const double back[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 0, 1, double(proj0[8]) * sx, double(proj0[9]) * sy, -1, 0};
    // De su vista al espacio común: la inversa de una rígida
    double inv[16] = {0}, p1[16], v1[16];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) inv[c * 4 + r] = double(view0[r * 4 + c]);
        for (int k = 0; k < 3; ++k) inv[12 + r] -= double(view0[r * 4 + k]) * double(view0[12 + k]);
    }
    inv[15] = 1;
    for (int i = 0; i < 16; ++i) p1[i] = double(proj1[i]), v1[i] = double(view1[i]);
    mulD(inv, back, out);
    mulD(v1, out, out);
    mulD(p1, out, out);
}

// La matriz entera: lleva puntos con w = 1 al recorte del primer ojo; out, al del otro
inline void eyeMatrix(const double fix[16], const float first[16], float out[16]) {
    float r[16];
    for (int c = 0; c < 4; ++c) {
        const double v[4] = {double(first[c * 4]), double(first[c * 4 + 1]), c == 3 ? 1.0 : 0.0, double(first[c * 4 + 3])};
        for (int i = 0; i < 4; ++i) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += fix[k * 4 + i] * v[k];
            r[c * 4 + i] = float(s);
        }
    }
    std::memcpy(out, r, sizeof r);
}

}  // namespace f3
