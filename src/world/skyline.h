// Lo que el agua refleja además del cielo: orillas, colinas y edificios. No se vuelve a pintar el mundo del revés (costaría
// casi un segundo fotograma): se guarda, por cada rumbo, hasta qué altura llega lo que hay detrás del agua visto desde el ojo
// reflejado en ella, y el shader mira ahí. Para agua plana esa silueta es la exacta; las olas la rompen. No depende de OpenGL.
#pragma once
#include <cstdint>
#include <vector>

namespace f3 {

struct ExteriorCell;
struct WaterSurface;
struct SkyState;

constexpr int kTopSide = 32;  // cuadros por lado de una celda (kLandSpacing cada uno)

// Lo que aporta una celda, por cuadros del mundo (cuadro = coordenada / kLandSpacing)
struct CellTops {
    int x0 = 0, y0 = 0, w = 0, h = 0;  // los objetos pueden salirse de la celda
    std::vector<float> top;            // lo más alto de los objetos en cada cuadro (kNone: nada)
    std::vector<float> water;          // kTopSide², altura del agua que se pinta (kNone: seco)
    static constexpr float kNone = -1e9f;
};
// En el hilo de carga, después de colocar los objetos y buildWater
void buildTops(ExteriorCell& c);

class Skyline {
public:
    static constexpr int kDirs = 256;  // rumbos: el 0 mira al este (+x) y crecen hacia el norte
    // Por rumbo: tangente de la altura del borde, distancia hasta la orilla (lo primero que asoma tras el agua), si el
    // borde es más alto que el ojo (1: no deja ver agua detrás) y su niebla
    static constexpr float kFar = 60000;  // cabe en 16 bits
    struct Dir { float tan = -10, dist = kFar, tall = 0, fog = 0; };

    // Celdas cargadas alrededor de la del jugador. Hay que repetirlo si entra o sale alguna
    void begin(int cx, int cy);
    void add(const ExteriorCell& c);
    // Recalcula count rumbos seguidos desde el ojo; entre varios fotogramas se dan todos. dt: segundos desde la vez anterior (0:
    // todos y sin fundido, como al llegar a un sitio)
    void march(const float eye[3], const SkyState& sky, int count, float dt);
    const Dir* dirs() const { return shown_; }
    // Rumbo de la dirección (x, y), con lo de los dos rumbos vecinos mezclado, como la textura
    Dir at(float x, float y) const;

private:
    static constexpr int kCells = 7, kSide = kCells * kTopSide;
    int x0_ = 0, y0_ = 0, next_ = 0;
    std::vector<float> ground_, top_, water_;
    float eye_[3] = {1e30f, 1e30f, 0};
    Dir dirs_[kDirs], shown_[kDirs];  // lo calculado y lo que se enseña
};

// Color de la silueta antes de la luz (lineal). ESTIMADO: entre la tierra seca del Yermo y el hormigón sucio
constexpr float kBankColor[3] = {0.215f, 0.183f, 0.14f};
// El reflejo solo se ve cerca de la orilla: entero hasta kShoreNear de ella, y nada desde kShoreFar (3,5 y 24 m)
constexpr float kShoreNear = 250, kShoreFar = 1700;
// Luz con la que se ve: la del ambiente y una parte de la del sol
void bankLight(const SkyState& s, float out[3]);

}  // namespace f3
