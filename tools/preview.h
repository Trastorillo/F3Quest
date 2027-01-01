// Vista previa en el PC: renderizador por software que pinta una celda desde un punto y la guarda en PNG.
// Sirve para comprobar cambios visuales sin las gafas. Imita lo que hace el shader de las gafas.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "data/png.h"
#include "data/dds.h"
#include "world/cell.h"
#include "world/relief.h"
#include "world/water.h"

namespace f3 {

struct PreviewCamera {
    float pos[3];    // unidades del juego, Z arriba (posición de los ojos)
    float heading;   // radianes, sentido horario desde +Y (como el juego)
    float pitch = 0; // radianes, positivo hacia arriba
    float fovDeg = 90;
    float exposure = 1;      // exposición automática (world/exposure.h): multiplica la imagen
    float emissiveMult = 1;  // lo que emite luz, por el multiplicador de la imagen de la celda
};

// images: una por scene.textures (puede faltar alguna: ancho 0)
bool renderPreview(const CellScene& scene, const std::vector<Image>& images, const PreviewCamera& cam, int width,
                   int height, const std::string& pngPath);

// Exterior: si se da un cielo, la vista previa usa su luz, su niebla, su tinte y su degradado de fondo (como las
// gafas) en vez de la luz de la escena. nullptr: lo de siempre.
struct SkyState;
void setPreviewSky(const SkyState* sky);
// Con cielo: las sombras del sol (world/sun_shadow.h), o nullptr
class SunDepth;
void setPreviewSun(const SunDepth* sun, const SunDepth* people = nullptr);  // people: otro encima, de lo que se mueve

// Agua del exterior (con cielo): se pinta con su fórmula en vez de como una forma más. waves: una por superficie.
struct PreviewWater {
    std::vector<WaterSurface> surfaces;
    std::vector<WaterWaves> waves;
    double time = 0;
    const Skyline* bank = nullptr;  // nullptr: solo refleja el cielo (como hasta la 2.2.4)
    float hole[4] = {1, 1, 0, 0};  // donde está el agua de verdad: ahí no se pinta la lejana
};
void setPreviewWater(const PreviewWater* water);

// Efectos: cómo están las formas y las partículas (world/fx.h). simulateFx los deja como tras unos segundos mirando.
class SceneFx;
class FxFrame;
struct PreviewFx {
    const SceneFx* scene = nullptr;
    const FxFrame* frame = nullptr;
    // Los que aparecen de golpe (world/fx_burst.h): su escena, y las marcas que dejan. Sus texturas se cuentan detrás de
    // las de la escena principal, también en los lotes de frame y marks
    const CellScene* burst = nullptr;
    const SceneFx* burstFx = nullptr;
    const std::vector<Image>* burstImages = nullptr;
    const FxFrame* marks = nullptr;
    bool shared = false;            // las texturas de burst son las de la escena principal
};
// Para pintar muchos fotogramas de lo mismo (f3cine.cpp): las texturas se preparan una vez, con sus niveles de lejos, y cada hilo
// deja su imagen, a la mitad de tamaño y suavizada, en out (RGB). nullptr: a un PNG, como siempre
void movieTextures(const std::vector<Image>& images);
void movieInto(std::vector<uint8_t>* out);
void setPreviewFx(const PreviewFx* fx);
// Carteles pintados encima de todo, sin profundidad, como en las gafas: centro y medios lados en el mundo
struct PreviewQuad {
    float center[3], right[3], up[3];
    int w = 0, h = 0;
    const std::vector<uint8_t>* rgba = nullptr;  // fila 0 arriba
};
void setPreviewQuads(const std::vector<PreviewQuad>* quads);
// Lo que reflejan los metales (modo Quality): los cubos y las máscaras, por su ruta
struct PreviewMirrors {
    std::map<std::string, Cube> cubes;
    std::map<std::string, Image> masks;
    void load(const GameData& data, const std::vector<NifModel>& models);
};
void setPreviewMirrors(const PreviewMirrors* m);
void setPreviewOldHair(bool on);  // el pelo como un transparente más, sin escribir profundidad (para comparar)
void setPreviewGlow(bool on);  // mapas de brillo (de serie, sí)
// Sombras del suelo (world/ground_shadow.h) como en el modo Quality, en marks. Añade su textura a images. sky: fuera
void simulateShadows(const CellScene& scene, const PreviewCamera& cam, const SkyState* sky, std::vector<Image>& images, FxFrame& marks,
                     const std::function<bool(float x, float y, float& z)>& land = nullptr);
// Lo mismo con los resplandores (world/halo.h), detrás de lo que haya en frame. scene.halos ya tiene que estar
class SceneFx;
void simulateHalos(const CellScene& scene, const PreviewCamera& cam, const SkyState* sky, const SceneFx& fx, std::vector<Image>& images, FxFrame& frame);
// step: duración de cada fotograma. Devuelve los ms de CPU por fotograma (media) ya en marcha
double simulateFx(const CellScene& scene, const PreviewCamera& cam, double seconds, const EsmFile* esm, float hour, SceneFx& fx,
                  FxFrame& frame, double* maxMs = nullptr);

}  // namespace f3
