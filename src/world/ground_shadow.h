// Sombras suaves bajo los personajes y las cosas que se apoyan en algo (modo Quality). No son sombras de verdad: una mancha
// oscura pegada al suelo con la forma de lo que tiene encima, como la que queda debajo de una mesa o de unos pies. Fuera, con
// sol, además una alargada hacia el otro lado del sol.
// Sin OpenGL: salen como cuadrados en un FxFrame (android/burst_gl.h, tools/preview.cpp).
#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "data/dds.h"
#include "world/cell.h"
#include "world/fx.h"
#include "world/weather.h"

namespace f3 {

class GroundShadows {
public:
    static constexpr int kMaxObjects = 56, kMaxActors = 16;
    static constexpr float kObjectReach = 1000, kActorReach = 2200;  // hasta dónde se ponen; se aclaran al final
    // Como CollisionWorld::groundHeight
    using Ground = std::function<bool(float x, float y, float zTop, float zBottom, float& z)>;

    // La textura de las manchas: a la izquierda la redonda y a la derecha la de esquinas redondeadas
    static Image atlas();

    // Cada fotograma: begin, add por cada escena que se pinta, blob si hace falta y build.
    // sun: hacia el sol; sunlight: cuánto alumbra (0: dentro, de noche o nublado)
    void begin(const FxView& view, const float* sun = nullptr, float sunlight = 0);
    // La postura de un personaje (rigWorld), cuando cambia. Sin ella, un círculo a sus pies
    void pose(const CellScene& scene, int placement, const NifModel& skeleton, const std::vector<NifXform>& world);
    void add(const CellScene& scene);
    // El cuerpo del jugador
    void blob(const float feet[3], float radius);
    void build(FxFrame& frame, uint32_t texture, const Ground& ground);
    // Con las sombras del sol de verdad (world/sun_shadow.h): cuánto sol da en un punto. Lo que ya sale en su mapa se queda sin la
    // mancha alargada, y lo demás solo la lleva al sol
    std::function<float(const float at[3])> sunAt;
    // Fuera, la altura del terreno solo, sin los objetos. Lo que se apoya en él lleva la mancha pegada a él: buscándole el suelo
    // desde arriba salía la cara de arriba de la propia piedra, y la mancha quedaba en el aire, cortándola
    std::function<bool(float x, float y, float& z)> land;
    std::function<void(const CellScene&, int placement, const float at[3], float a, float b, float high)> trace;  // para las pruebas
    // Antes de soltar una escena: otra nueva podría caer en su misma dirección
    void forget(const CellScene& s) {
        scenes_.erase(&s), casters_.clear();
        for (int i = 0; i < int(s.placements.size()); ++i) shapes_.erase(key(s, i)), poses_.erase(key(s, i));
    }
    void clear() { scenes_.clear(), casters_.clear(), shapes_.clear(), poses_.clear(); }

    int objects = 0, actors = 0, asked = 0;  // las del último build, y cuántas veces se buscó el suelo

private:
    static constexpr int kSide = 4;  // puntos por lado
    struct Pose { float at[3], a[2], b[2], high = 0; int last = 0; };  // en el espacio del modelo: centro (z: lo más bajo), semiejes
    struct Patch {                   // una mancha: su sitio y la altura del suelo en cada punto
        bool ok = false, bare = false;  // bare: pegada al terreno
        float at[3] = {}, z[kSide * kSide] = {}, on[kSide * kSide] = {};
        int asked = -1000;
    };
    struct Shape {
        float was[16] = {};
        bool use = false;
        float at[3] = {}, a[2] = {}, b[2] = {}, high = 0, margin = 0;
        int last = 0, sunAsked = -1000;
        float sunny = -1, sunGoal = 1;  // cuánto sol le da (< 0: aún no se sabe)
        Patch under, away;
    };
    struct Caster { Shape* shape; float dist, alpha; bool actor, mapped = false; };
    struct Near { std::vector<int> objects, actors; int at = -1000; size_t of = 0; };

    static uint64_t key(const CellScene& s, int i) { return uint64_t(reinterpret_cast<uintptr_t>(&s)) * 1099511628211ull + uint64_t(i); }
    static void measure(const CellScene& s, const Placement& p, Shape& out);
    void quad(FxFrame& frame, const Patch& patch, const float at[2], const float a[2], const float b[2], bool box, float edgeA, float edgeB, float alpha);
    void settle(Patch& patch, const float at[3], const float a[2], const float b[2], float up, float down, float edgeA, float edgeB, bool actor, const Ground& ground, const Patch* like = nullptr);

    FxView view_;
    float sun_[3] = {0, 0, 1}, sunlight_ = 0;
    bool outside_ = false;
    int frame_ = 0;
    std::unordered_map<const CellScene*, Near> scenes_;
    std::unordered_map<uint64_t, Pose> poses_;
    std::unordered_map<uint64_t, Shape> shapes_;
    std::vector<Caster> casters_;
};

// Lo que se nota la sombra del sol: según lo que alumbra respecto a la luz de alrededor
inline float shadowSun(const SkyState& s) {
    const float sun = s.sunlightG[0] + s.sunlightG[1] + s.sunlightG[2], all = sun + s.ambientG[0] + s.ambientG[1] + s.ambientG[2];
    return sun < 0.15f || all <= 0 ? 0.0f : sun / all < 0.5f ? 2 * sun / all : 1.0f;
}

}  // namespace f3
