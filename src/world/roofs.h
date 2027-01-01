#pragma once
// Techos para los edificios de adorno del Yermo. A pie no se nota que son un cascarón abierto por arriba; desde el Vertibird se ve
// el desierto por dentro. Solo llevan techo aquellos en los que no se puede estar. La tabla sale de «f3info techos».
#include <cstddef>
#include <string>
#include <vector>

#include "world/cell.h"

namespace f3 {

struct Roof {
    float z;
    std::vector<float> xy;  // las esquinas, vistas desde arriba en sentido contrario al reloj
};
const std::vector<Roof>& roofs();

// Triángulos (índices de esquina) que cubren el contorno, mirando hacia arriba
std::vector<uint16_t> coverRoof(const std::vector<float>& xy);

// Los techos cuyo centro cae en esas celdas (side x side, desde x, y), todos en una sola pieza
void addRoofs(CellScene& scene, const std::string& world, int x, int y, int side = 1);

// Las paredes de los edificios de la ciudad vienen pintadas por una cara: desde el aire, las del otro lado desaparecen
void paintWallsInside(CellScene& scene, const std::string& world);

}  // namespace f3
