// Gestos de la cara en las gafas: cada fotograma, los personajes cercanos parpadean, miran y, si hablan, mueven
// los labios con su voz (f3::FaceAnimator). Se cambian las posiciones de los vértices de la cabeza, la boca, la
// barba... en su VBO (solo los 12 primeros bytes de cada vértice, que son la posición).
#pragma once
#include <vector>

#include "gpu_shape.h"

namespace f3 { struct CellScene; }

// eye: dónde está el jugador (unidades del juego). Solo los personajes a menos de ~10 m, los más cercanos.
void faceAnimReset();  // al cerrar: lo subido era de esta sesión
void faceAnimFrame(const f3::CellScene& scene, const std::vector<std::vector<GpuShape>>& models, const float eye[3],
                   float dt);
