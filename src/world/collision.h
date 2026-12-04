// Colisiones del jugador con la celda, a partir de la geometría que se pinta (sin la física de Havok todavía).
// Unidades del juego, Z arriba. El jugador es un cilindro: pies en pos, radio y altura fijos.
#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "world/cell.h"

namespace f3 {

// Apoya a los personajes en el suelo (la Z del ESM no siempre es exacta). Llamar después de build().
class CollisionWorld;
void placeActorsOnGround(CellScene& scene, const CollisionWorld& cw);

class CollisionWorld {
public:
    static constexpr float kRadius = 18.0f;      // ~26 cm
    static constexpr float kHeight = 120.0f;     // ~1,7 m
    static constexpr float kStepHeight = 28.0f;  // escalón que se sube sin saltar (~40 cm)

    void build(const CellScene& scene);
    size_t triangleCount() const { return tris_.size(); }
    // Quita o pone los triángulos de una colocación (puertas que se abren)
    void setEnabled(int placement, bool on);

    // Altura del suelo bajo (x, y) entre zBottom y zTop. Devuelve false si no hay nada.
    bool groundHeight(float x, float y, float zTop, float zBottom, float& z) const;

    // Mueve al jugador (pies en pos) con el desplazamiento horizontal (dx, dy) y la gravedad.
    // velZ: velocidad vertical (se actualiza). dt en segundos. Devuelve true si está pisando suelo.
    bool move(float pos[3], float dx, float dy, float& velZ, float dt) const;

private:
    struct Tri {
        float a[3], b[3], c[3];
        float n[3];
        bool wall;  // casi vertical: frena el paso
        int placement;
    };
    std::vector<uint8_t> off_;  // por colocación: 1 si está desactivada
    static constexpr float kCell = 128.0f;
    std::vector<Tri> tris_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid_;
    mutable std::vector<uint32_t> stamp_;
    mutable uint32_t stampValue_ = 0;

    static uint64_t key(int gx, int gy) { return (uint64_t(uint32_t(gx)) << 32) | uint32_t(gy); }
    template <typename F> void forNear(float x0, float y0, float x1, float y1, F&& f) const;
    void pushOut(float pos[3]) const;
};

}  // namespace f3
