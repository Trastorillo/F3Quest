// Vista previa en el PC: renderizador por software que pinta una celda desde un punto y la guarda en PNG.
// Sirve para comprobar cambios visuales sin las gafas. Imita lo que hace el shader de las gafas.
#pragma once
#include <string>
#include <vector>

#include "data/dds.h"
#include "world/cell.h"

namespace f3 {

struct PreviewCamera {
    float pos[3];    // unidades del juego, Z arriba (posición de los ojos)
    float heading;   // radianes, sentido horario desde +Y (como el juego)
    float pitch = 0; // radianes, positivo hacia arriba
    float fovDeg = 90;
};

// images: una por scene.textures (puede faltar alguna: ancho 0)
bool renderPreview(const CellScene& scene, const std::vector<Image>& images, const PreviewCamera& cam, int width,
                   int height, const std::string& pngPath);

// Exterior: si se da un cielo, la vista previa usa su luz, su niebla, su tinte y su degradado de fondo (como las
// gafas) en vez de la luz de la escena. nullptr: lo de siempre.
struct SkyState;
void setPreviewSky(const SkyState* sky);

bool writePng(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb);

}  // namespace f3
