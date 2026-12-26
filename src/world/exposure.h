// Exposición automática de los interiores. El juego pinta en HDR y al final divide la imagen por la luminosidad
// media de la escena, adaptada poco a poco (como el ojo en la penumbra), con un suelo y un techo; los datos salen
// de la imagen de la celda (IMGS). Aquí no hay imagen HDR que medir: se estima la luminosidad media lanzando unos
// pocos rayos por delante de los ojos y calculando la luz de la celda (pixelLight) donde chocan. Barato, igual
// para los dos ojos y lo mismo en el PC que en las gafas.
#pragma once

#include "world/cell.h"
#include "world/collision.h"

namespace f3 {

// Luminosidad media (lineal) de lo que se ve: luz de la celda en los puntos que tocan los rayos por el albedo medio
// de una pared del Refugio. < 0 si ningún rayo choca con nada.
// lamp: una luz más, la del Pip-Boy. Los focos de las lámparas (CellScene::spots) no cuentan: el juego no los tiene, y la imagen
// se le oscurecería al acercarse a uno
float sceneLuminance(const CellScene& scene, const CollisionWorld& cw, const float eye[3], float yaw, const SpotLight* lamp = nullptr);

constexpr float kMaxExposure = 3.0f;  // como mucho triplica (que una sala a oscuras no se vea de día)

struct AutoExposure {
    float adapted = -1;  // luminosidad adaptada; < 0: aún sin medir (al entrar en una celda se toma de golpe)
    float gain = 1;      // lo que multiplica a la imagen
    void reset() { adapted = -1, gain = 1; }
    // lum: la medida de ahora; target: la luminosidad que el juego quiere ver (IMGS); speed: adaptación (IMGS);
    // maxGain: tope (como mucho aclara eso)
    float update(float lum, float dt, float target, float speed, float maxGain);
};

}  // namespace f3
