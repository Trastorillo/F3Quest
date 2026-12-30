// Cristales: las caras de detrás antes que las de delante, y los trozos sueltos (NifShape::parts: los tubos de una gradilla, los globos
// de un ramo) de lejos a cerca. Lo transparente no escribe profundidad: si lo de detrás va después, se ve a través de lo de delante
#pragma once
#include <GLES3/gl3.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "data/nif.h"

namespace fxgl {

// Una vez por forma, con todo lo demás ya puesto. model: su matriz (por columnas). bothFaces: cristal con luz, que enseña las dos caras.
// Devuelve las llamadas de dibujo que ha hecho
inline int drawGlass(GLsizei count, bool bothFaces, const std::vector<f3::NifShape::Part>& parts, const float model[16], const float eye[3]) {
    auto piece = [&](GLsizei first, GLsizei n) {
        const void* from = reinterpret_cast<const void*>(size_t(first) * 2);
        if (bothFaces) {
            glCullFace(GL_FRONT);
            glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_SHORT, from);
            glCullFace(GL_BACK);
        }
        glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_SHORT, from);
    };
    if (parts.empty()) return piece(0, count), bothFaces ? 2 : 1;
    std::pair<float, size_t> order[f3::kMostGlassParts];
    const size_t n = std::min(parts.size(), size_t(f3::kMostGlassParts));
    for (size_t i = 0; i < n; ++i) order[i] = {-f3::glassFar2(parts[i], model, eye), i};
    std::sort(order, order + n);
    for (size_t i = 0; i < n; ++i) piece(GLsizei(parts[order[i].second].first), GLsizei(parts[order[i].second].count));
    return int(n) * (bothFaces ? 2 : 1);
}

}  // namespace fxgl
