// El borde del mapa: la región de borde del juego (REGN con el bit 0x40), que solo tienen el Yermo y Point Lookout. El jugador
// no pasa de ahí a pie, nadando ni volando, y el Vertibird da la vuelta. No depende de OpenGL.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

class EsmFile;

class MapBorder {
public:
    bool load(const EsmFile& esm, uint32_t world);  // false: ese mundo no la tiene
    void box(float x0, float y0, float x1, float y1);  // un rectángulo, para los que no la tienen
    bool any() const { return points_.size() >= 6; }
    bool inside(float x, float y) const;
    // Lo que falta para el borde (negativo: fuera), y hacia dónde queda dentro
    float gap(float x, float y, float inward[2] = nullptr) const;
    // Un paso de from a to: si se sale, se queda en el borde y resbala por él. Quien ya está fuera solo puede volver. true: lo ha parado
    bool hold(const float from[2], float to[2]) const;
    const std::vector<float>& points() const { return points_; }

private:
    std::vector<float> points_;  // xy, en orden
};

// Lo que dice el juego al llegar (sPlayerLeavingBorderRegion, en el idioma del usuario)
std::string borderMessage(const EsmFile& esm);

}  // namespace f3
