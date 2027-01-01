// Lo que tapan las paredes y las puertas cerradas en un interior no se pinta. En cada fotograma y para cada ojo se dibujan
// en un mapa pequeño de profundidad los triángulos grandes y opacos de lo que hay cerca, y lo que queda entero detrás se
// descarta. Con la vista de ese mismo instante: nada aparece tarde al girar la cabeza. Ante la duda, se pinta.
// El mapa es basto y por sus píxeles se cuelan rendijas más finas que ellos: en cada llamada se desplaza una fracción de
// píxel, y lo que se ha visto se sigue pintando un rato (en los dos ojos), así que una rendija ni se pierde ni parpadea.
#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "world/cell.h"

namespace f3 {

struct TerrainChunk;

// Lo que tapa de una escena, y cuándo se vio cada cosa suya. Al aire libre cada celda llega aparte, con la suya. Se prepara
// en el hilo de carga; lo demás, en el de pintar.
struct Occluders {
    struct Model {
        std::vector<float> tris;  // xyz de los tres vértices, seguidos
        std::vector<uint8_t> twoSided;
        float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
        bool any = false;  // tiene formas (y por tanto caja)
    };
    std::vector<Model> models;
    std::vector<float> land;     // el terreno, en el mundo: basto y siempre por debajo del de verdad
    float landLo[3] = {0, 0, 0}, landHi[3] = {0, 0, 0};
    std::vector<uint32_t> seen;  // por colocación: en qué llamada se vio
    const void* owner = nullptr;  // de quien pone la escena
    // minArea: los triángulos más pequeños no tapan casi nada. solids = false: solo las cajas (el LOD, que lleva huecos)
    void build(const CellScene& scene, float minArea, bool solids = true);
    void addLand(const TerrainChunk& t);
};

// Caja de un cuadrante del terreno (0 SO, 1 SE, 2 NO, 3 NE), sin el faldón
void terrainBox(const TerrainChunk& t, int quad, float lo[3], float hi[3]);

class Occlusion {
public:
    static constexpr int kSize = 256;         // píxeles por lado
    static constexpr int kMaxTriangles = 12000;  // por ojo
    static constexpr uint32_t kPhases = 16;   // desplazamientos distintos del mapa
    static constexpr uint32_t kKeep = 72;     // llamadas a begin (dos por fotograma) que se sigue pintando lo que se vio

    // Qué triángulos de cada modelo tapan. Al montar la celda (en el hilo de carga).
    void build(const CellScene& scene);
    void clear();
    bool built() const { return !own_.models.empty(); }

    // Empieza un ojo. vp: mundo -> recorte, en columnas. solid(i): la colocación i está como en su modelo (ni puerta
    // abierta, ni piezas que se mueven solas).
    void begin(const CellScene& scene, const float vp[16], const float eye[3], const std::function<bool(int)>& solid);
    void end() { on_ = false; }

    // Lo mismo con varias escenas: start, add con cada una, finish, y luego hides
    using Solid = std::function<bool(const Occluders&, int)>;
    enum class Pick { Nearest, Largest, Cheapest };
    void start(const float vp[16], const float eye[3], int maxTriangles = kMaxTriangles, Pick pick = Pick::Nearest);
    void add(Occluders& s, const CellScene& scene);
    void finish(const Solid& solid);
    // Desde dentro de un vehículo cerrado (la cabina del vertibird): todo lo de fuera está detrás de ella, a la distancia que
    // sea, y solo se ve por las ventanas. s y scene, lo que se ve desde el asiento; luego, hides con lo de fuera
    void window(Occluders& s, const CellScene& scene, const float vp[16], const float eye[3]);
    const std::vector<float>& map() const { return near_; }  // 0: por ahí se ve
    float opened() const;  // qué parte de la vista dejan libre, de 0 a 1
    bool hides(Occluders& s, const CellScene& scene, int i, bool moves);
    bool hidesBox(uint32_t& seen, const float lo[3], const float hi[3]);  // seen: lo guarda quien llama, empieza en 0
    bool on() const { return on_; }

    // Si la colocación i de la escena con la que se empezó está tapada. moves: se mueve por dentro; vale su esfera.
    bool hides(const CellScene& scene, int i, bool moves);
    // Lo de otra escena: por su esfera. ref: su referencia
    bool hidesSphere(uint32_t ref, const float center[3], float radius);
    int triangles() const { return used_; }

private:
    void triangle(const float (&v)[3][4], bool twoSided);
    void flat(const float* a, const float* b, const float* c, bool twoSided);
    void shrink();
    bool covered(const float (*corners)[3], int n) const;
    bool sphereCovered(const float center[3], float radius) const;
    bool unseen(uint32_t& last, bool now) const;

    Occluders own_;  // la escena de begin()
    std::vector<float> raw_ = std::vector<float>(kSize * kSize);   // 1 / distancia; 0: nada
    std::vector<float> near_ = std::vector<float>(kSize * kSize);  // la más lejana de cada píxel y sus vecinos
    std::vector<float> tiles_ = std::vector<float>((kSize / 8) * (kSize / 8));
    struct Near {
        float key;
        const Occluders* set;
        const CellScene* scene;
        int placement;
    };
    std::vector<Near> order_;
    float eye_[3] = {0, 0, 0};
    float vp_[16] = {};
    bool on_ = false, shell_ = false;  // shell: window()
    int used_ = 0, most_ = kMaxTriangles;
    Pick pick_ = Pick::Nearest;
    uint32_t call_ = kKeep + 1;               // cuántas veces se ha llamado a begin
    std::unordered_map<uint32_t, uint32_t> seenRefs_;
};

}  // namespace f3
