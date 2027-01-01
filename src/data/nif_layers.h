// Láminas casi pegadas dentro de un mismo modelo: la P de una señal sobre su chapa, la mancha oscura de una esquina, el cristal sobre
// el marco. En muchas hay menos de un milímetro, y la gráfica no distingue cuál va delante: se cambian con cada gesto de la cabeza (en el
// juego original, a 60 imágenes y sin cabeza que se mueva, casi no se notaba). Al cargar el modelo, la de encima se aparta lo justo.
// Solo láminas sueltas y planas, enteras, y lo que va pintado encima (calcas y mezclas): mover la cara de una caja abriría una rendija.
#pragma once
#include <string>

#include "data/nif.h"

namespace f3 {

constexpr float kLayerApart = 0.25f;  // unidades del juego (3,6 mm): se distingue hasta unos 60 m
constexpr float kLayerMost = 1.0f;    // lo más que se mueve una lámina, aunque haya varias apiladas

// Cuántos triángulos ha apartado
int separateLayers(NifModel& m);

// Los carteles de papel (todo calcas, planos): el juego los clava a veces más de un centímetro dentro de la pared, y allí se ven.
// Hacia dónde mira, en el modelo; false si no es un cartel
constexpr float kPosterLift = 1.3f;
bool posterFront(const std::string& key, const NifModel& m, float front[3]);

}  // namespace f3
