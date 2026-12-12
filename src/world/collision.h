// Colisiones del jugador con la celda, a partir de la geometría que se pinta (sin la física de Havok todavía).
// Unidades del juego, Z arriba. El jugador es un cilindro: pies en pos, radio y altura fijos.
#pragma once
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "world/cell.h"

namespace f3 {

// Apoya a los personajes en el suelo (la Z del ESM no siempre es exacta) y les pone su cilindro de colisión.
// Llamar después de build().
class CollisionWorld;
void placeActorsOnGround(CellScene& scene, CollisionWorld& cw);

class CollisionWorld {
public:
    static constexpr float kRadius = 18.0f;      // ~26 cm
    static constexpr float kHeight = 120.0f;     // ~1,7 m
    static constexpr float kStepHeight = 28.0f;  // escalón que se sube sin saltar (~40 cm)
    static constexpr float kActorRadius = 20.0f; // cilindro de un personaje sin geometría (~28 cm), por su escala
    static constexpr float kActorHeight = 128.0f;
    static constexpr float kGravity = 1400.0f;   // unidades/s² (~20 m/s², la del juego es más fuerte que la real)
    // Altura del salto: fJumpHeightMin no viene en Fallout3.esm (su valor por defecto, 64, está en el programa)
    static constexpr float kJumpHeight = 64.0f;  // ~0,9 m
    static float jumpVelocity() { return std::sqrt(2.0f * kGravity * kJumpHeight); }  // ≈ 423 u/s

    void build(const CellScene& scene);
    size_t triangleCount() const { return tris_.size(); }
    // Quita o pone los triángulos de una colocación (puertas que se abren)
    void setEnabled(int placement, bool on);
    // Cilindros de los personajes, con su posición actual (pies) y su escala
    void setActors(const CellScene& scene);
    size_t actorCount() const { return actors_.size(); }
    // Diagnóstico: cilindro del personaje i (colocación, radio y altura)
    void actorCylinder(size_t i, int& placement, float& radius, float& height) const {
        placement = actors_[i].placement;
        radius = actors_[i].radius;
        height = actors_[i].height;
    }

    // Altura del suelo bajo (x, y) entre zBottom y zTop. Devuelve false si no hay nada.
    bool groundHeight(float x, float y, float zTop, float zBottom, float& z) const;

    // Techo: lo más bajo (no pared) sobre (x, y) entre zBottom y zTop. Devuelve false si no hay nada.
    bool ceilingHeight(float x, float y, float zBottom, float zTop, float& z) const;

    // Mueve al jugador (pies en pos) con el desplazamiento horizontal (dx, dy) y la gravedad.
    // velZ: velocidad vertical (se actualiza; > 0 al saltar). dt en segundos. Devuelve true si está pisando suelo.
    bool move(float pos[3], float dx, float dy, float& velZ, float dt) const;
    // Solo empuja fuera de los personajes (para los de las celdas vecinas en el exterior)
    bool pushOutActors(float pos[3]) const;
    // Empuja al jugador (pies en pos) fuera de las paredes cercanas, solo en horizontal. Los exteriores lo usan con
    // la celda del jugador y sus vecinas.
    void pushOut(float pos[3]) const;

    // --- Consultas de rayo y cilindros que se mueven (combate, src/world/combat.*) ---
    struct RayHit {
        float t = 0;                 // distancia desde el origen
        float n[3] = {0, 0, 1};      // normal de lo tocado (hacia el rayo)
        int placement = -1;          // colocación tocada
    };
    // Rayo (dir unitario) contra la geometría que choca: el primer impacto a menos de maxDist
    bool raycast(const float o[3], const float dir[3], float maxDist, RayHit& hit) const;
    // Rayo contra los cilindros de los personajes (sin contar ignorePlacement): el más cercano
    bool raycastActors(const float o[3], const float dir[3], float maxDist, RayHit& hit, int ignorePlacement = -1) const;
    // ¿Se ve b desde a? (sin geometría en medio)
    bool lineOfSight(const float a[3], const float b[3]) const;
    // Un personaje se mueve (sin volver a medir su modelo) o deja de estorbar (muerto). Lo recuerda aunque se
    // vuelva a llamar a setActors.
    void updateActor(int placement, const float pos[3]);
    void setActorSolid(int placement, bool solid);
    // Cilindro de la colocación de un personaje; false si no lo tiene
    bool actorCylinderOf(int placement, float pos[3], float& radius, float& height) const;

private:
    struct Tri {
        float a[3], b[3], c[3];
        float n[3];
        bool wall;  // casi vertical: frena el paso
        int placement;
    };
    struct Actor {
        float x, y, z, radius, height;
        int placement;
        bool solid = true;
    };
    std::vector<int> nonSolid_;  // colocaciones que no estorban (personajes muertos)
    std::vector<Actor> actors_;
    std::vector<uint8_t> off_;  // por colocación: 1 si está desactivada
    static constexpr float kCell = 128.0f;
    std::vector<Tri> tris_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid_;
    mutable std::vector<uint32_t> stamp_;
    mutable uint32_t stampValue_ = 0;

    static uint64_t key(int gx, int gy) { return (uint64_t(uint32_t(gx)) << 32) | uint32_t(gy); }
    template <typename F> void forNear(float x0, float y0, float x1, float y1, F&& f) const;

};

}  // namespace f3
