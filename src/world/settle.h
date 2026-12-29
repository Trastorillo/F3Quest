// Los papeles de las calles (streetlitter*.nif) y las manchas sueltas son mallas planas marcadas como decal. En los datos
// están unas 3 unidades (4 cm) por encima de la acera, para que su profundidad no se pelee con la de debajo; los papeles
// que no son decal están a 0,3. En un monitor no se nota; en las gafas, con dos ojos, se ven flotar. Aquí se posan sobre
// lo que se pinta debajo, vértice a vértice (`f3info papeles` lo mide).
#pragma once
#include <functional>
#include <memory>
#include <vector>

#include "world/cell.h"

namespace f3 {

struct SettleStats {
    int found = 0, moved = 0, bare = 0;  // decals sueltos y tumbados, los que se han bajado y los que siguen con hojas sin suelo
    double ms = 0;
};

// land: altura del terreno que se pinta (false: no hay). around: se llama una vez, y solo si algún papel no encuentra suelo
// en su escena; devuelve los objetos de las celdas de al lado que caen en esa zona (x0, y0, x1, y1), o nulo.
using SettleLand = std::function<bool(float x, float y, float& z)>;
using SettleAround = std::function<std::unique_ptr<CellScene>(const float box[4])>;
SettleStats settleDecals(CellScene& scene, const SettleLand& land = nullptr, const SettleAround& around = nullptr);

// Las herramientas de PC lo apagan para comparar
extern bool settleOn;

}  // namespace f3
