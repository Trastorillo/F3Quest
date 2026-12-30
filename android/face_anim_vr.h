// Gestos de la cara en las gafas: cada fotograma, los personajes cercanos parpadean, miran y, si hablan, mueven
// los labios con su voz (f3::FaceAnimator). Se cambian las posiciones de los vértices de la cabeza, la boca, la
// barba... en su VBO (solo los 12 primeros bytes de cada vértice, que son la posición).
#pragma once
#include <GLES3/gl3.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "gpu_shape.h"

namespace f3 { struct CellScene; }

// eye: dónde está el jugador (unidades del juego). Solo los personajes a menos de ~10 m, los más cercanos.
void faceAnimReset();  // al cerrar: lo subido era de esta sesión
void faceAnimFrame(const f3::CellScene& scene, const std::vector<std::vector<GpuShape>>& models, const float eye[3],
                   float dt);

// Lo mismo con personajes que no están en una celda de interior: el mundo de fuera (ExteriorView::animateFaces)
struct FaceNear {
    float d2 = 0;                 // distancia al jugador, al cuadrado
    uint32_t ref = 0;
    bool talks = false;
    const void* model = nullptr;  // el que se comparte: dos personajes iguales tienen la misma cara en la GPU
    const std::string* key = nullptr;                // su clave en FaceRigs
    std::vector<std::pair<int, GLuint>> shapes;      // formas con piel en la GPU y su VBO
};
bool faceIsNear(uint32_t ref, const float at[3], const float eye[3], FaceNear& out);
void faceAnimNear(std::vector<FaceNear>& near, float dt);
