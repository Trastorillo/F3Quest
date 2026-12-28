// Navegación: mallas NAVM del ESM (triángulos por los que se puede andar, unidos entre celdas por NVEX) y búsqueda de
// caminos A* con embudo (funnel). Se leen del fichero del usuario la primera vez que hacen falta.
//
// NAVM: DATA (celda, nº de vértices, triángulos...), NVVX (vértices), NVTR (3 vértices, 3 vecinos y banderas; si el bit
// i de las banderas está puesto, el vecino i es un índice de NVEX), NVEX (malla y triángulo de otra malla), NVDP
// (puertas: referencia y triángulo). El lado i de un triángulo va del vértice i al i+1.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>

#include "data/esm.h"

namespace f3 {

struct NavMesh {
    struct Tri {
        uint16_t v[3];
        int16_t n[3];  // vecino de cada lado (-1: borde)
        uint32_t flags;
        bool external(int side) const { return (flags >> side) & 1; }
    };
    struct Link { uint32_t mesh; uint16_t tri; };
    struct DoorTri { uint32_t ref; uint16_t tri; };
    uint32_t id = 0, cell = 0;
    uint32_t first = 0;  // número de su primer triángulo entre todas las mallas leídas
    std::vector<float> verts;
    std::vector<Tri> tris;
    std::vector<Link> links;
    std::vector<DoorTri> doors;
    static constexpr float kDry = -1e30f;
    float water = kDry;  // altura del agua de su celda
    const float* vert(int i) const { return &verts[size_t(i) * 3]; }
    void centroid(int t, float out[3]) const;
    // De agua: lo dice el bit 9 de sus banderas; hay hondos sin marcar (todo FFRadioCache07), y esos salen de la altura
    static constexpr uint32_t kWater = 1u << 9;
    bool wet(int t) const;
    float depth(int t) const;  // en su centro; negativa, fuera del agua
    // Altura del triángulo en (x, y); inside: si el punto cae dentro
    bool heightAt(int t, float x, float y, float& z) const;

    // Rejilla para buscar por posición
    static constexpr float kCell = 256;
    float min[2] = {0, 0};
    int nx = 0, ny = 0;
    std::vector<std::vector<uint16_t>> grid;
};

using NavPoint = std::array<float, 3>;

class NavWorld {
public:
    explicit NavWorld(const EsmFile& esm);
    size_t meshCount() const { return cellOf_.size(); }
    const NavMesh* mesh(uint32_t id);
    const std::vector<uint32_t>& ofCell(uint32_t cell) const;

    struct Spot {
        const NavMesh* mesh = nullptr;
        int tri = -1;
        NavPoint p{};       // el punto sobre la malla (el más cercano si el pedido cae fuera)
        float off = 0;      // a qué distancia queda del pedido
        explicit operator bool() const { return mesh != nullptr; }
    };
    // Punto de la malla más cercano a p en esas celdas, a menos de maxOff
    Spot locate(const std::vector<uint32_t>& cells, const float p[3], float maxOff = 300);
    // Un punto al azar (según seed) de la malla a menos de r de p; si no hay, false
    static constexpr float kWholeCell = 1e6f;  // con este radio o más vale cualquier punto de esas celdas
    // deepest: sin meterse en agua más honda, si hay dónde elegir
    bool randomNear(const std::vector<uint32_t>& cells, const float p[3], float r, uint32_t seed, NavPoint& out, float deepest = 1e30f);

    // Camino de a a b: puntos por los que pasar (sin el de salida; el último es b). Si no se llega (o se pasa de
    // maxNodes triángulos), hasta lo más cerca posible y complete = false.
    // penalty: coste de más de un triángulo (puertas cerradas con llave...); puede ser nulo.
    // wade: hasta qué hondura se mete quien anda (0: sabe nadar; negativa: el agua no cuenta). Como el original, por el agua
    // cuesta 4 veces más, y 5 entrar o salir. shore: no se llega porque lo que falta es agua honda.
    bool path(const Spot& a, const Spot& b, std::vector<NavPoint>& out, bool& complete, int maxNodes = 12000,
              const std::function<float(const NavPoint&)>& penalty = nullptr, float wade = -1, bool* shore = nullptr);
    std::function<float(uint32_t cell, const float p[3])> waterOf;  // altura del agua de una celda (NavMesh::kDry: no tiene)
    int lastNodes() const { return lastNodes_; }
    std::set<uint32_t> disabled;  // DisableNavMesh: mallas por las que no se pasa

private:
    const EsmFile& esm_;
    std::unordered_map<uint32_t, std::vector<uint32_t>> byCell_;
    std::unordered_map<uint32_t, uint32_t> cellOf_;  // malla -> celda
    std::unordered_map<uint32_t, std::unique_ptr<NavMesh>> meshes_;
    std::vector<uint32_t> none_;
    uint32_t next_ = 0;
    int lastNodes_ = 0;
};

}  // namespace f3
