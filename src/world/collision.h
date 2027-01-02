// Colisiones del jugador con la celda, a partir de la geometría que se pinta (sin la física de Havok todavía).
// Unidades del juego, Z arriba. El jugador es un cilindro: pies en pos, radio y altura fijos.
#pragma once
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "world/cell.h"

namespace f3 {

// Apoya a los personajes en el suelo (la Z del ESM no siempre es exacta) y les pone su cilindro de colisión.
// Llamar después de build().
class CollisionWorld;
void placeActorsOnGround(CellScene& scene, CollisionWorld& cw);

// Material del suelo para los pasos (las carpetas de sound\fx\fst\). El juego lo saca del material de Havok de
// la colisión, que aquí no se lee: se adivina por el nombre de la textura de lo que se pisa.
enum class Surface : uint8_t {
    ConcSolid, ConcBroken, Dirt, Grass, Gravel, MetalSolid, MetalSheet, MetalHollow, Wood, Water, Count
};
Surface surfaceFromTexture(const std::string& texture);
const char* surfaceFolder(Surface s);  // "conc_solid", "dirt"...

// Nadar. Con el agua por encima de kSwimDepth sobre los pies, el jugador flota con los ojos fuera; andando hacia
// donde mira con la cabeza inclinada, bucea o sube. Sin moverse bajo el agua, sube despacio.
struct SwimState {
    static constexpr float kSwimDepth = 92.0f;  // pies bajo la superficie al flotar (los ojos, ~20 por encima)
    static constexpr float kEyes = 112.0f;      // ojos sobre los pies
    bool swimming = false;   // flota o bucea (no anda)
    bool wading = false;     // pies en el agua
    bool underwater = false; // los ojos bajo el agua
    float breath = 0;        // segundos que lleva sin respirar
};
// Un paso. walk: el movimiento de siempre (choques en horizontal y gravedad; devuelve si pisa suelo); ground: el
// suelo en (x, y) entre zTop y zBottom. vel: hacia dónde quiere ir (unidades/s; en z, lo que sube o baja).
// waterZ: la superficie (sin agua, -1e30). Devuelve true si nada (pos y velZ ya quedan hechos); false si anda.
using WalkFn = std::function<bool(float* pos, float dx, float dy, float& velZ, float dt)>;
using GroundFn = std::function<bool(float x, float y, float zTop, float zBottom, float& z)>;
bool swimStep(SwimState& s, float pos[3], const float vel[3], float waterZ, float& velZ, float dt, const WalkFn& walk,
              const GroundFn& ground);

// Vuelo de emergencia y Port Dev. B sube, A baja en el aire; al soltarlo se queda en el aire. vel: lo pedido, en unidades por segundo; hacia
// abajo o arriba, si se mira hacia allí andando. lift: con la mano, sin botones, de -1 (bajar) a 1, y va más deprisa. Choca como andando, y al tocar el suelo se acaba. false: no vuela, y pos no se toca
struct FlyState {
    static constexpr float kRise = 240, kLift = 700;
    bool flying = false;
    float vz = 0;
};
bool flyStep(FlyState& s, float pos[3], const float vel[3], bool up, bool down, float dt, const WalkFn& walk, float lift = 0);

// Triángulo del escenario que choca (mundo)
struct CollisionTri {
    float a[3], b[3], c[3];
    bool land = false;  // del terreno: un campo de alturas, solo tiene cara de arriba
};

// Hueco en horizontal entre el eje de un cuerpo que está en (x, y) y lo que tenga el triángulo entre las alturas zLo y zHi: 0
// si lo atraviesa. Si es menor que best, lo cambia, con el punto más cercano (en planta) en near, y devuelve true
bool bodyGapTo(const CollisionTri& t, float x, float y, float zLo, float zHi, float& best, float near[2]);

// Altura a la que se pinta un personaje que la partida tiene en pos: la del suelo de verdad, entre `up` por encima y
// `down` por debajo (la malla de navegación no lo sigue del todo). En un mueble, la del mueble: lo que hay debajo es la
// colisión del propio asiento, y pegado a ella se le veía sentado en el aire o encima de la silla. Para todas las vistas
// (la celda, los que llegan de otra y el exterior). ground(x, y, zTop, zBottom, z): como CollisionWorld::groundHeight.
// Primero, lo que haya a la altura de la malla: si se coge sin más lo más alto, al pasar junto a una mesa o por una puerta
// automática se subía a ella. Y ground no cuenta los asientos (groundHeight con seats = false): nadie anda por encima de una silla.
template <class Ground>
float actorFloor(const float pos[3], bool inFurniture, float up, float down, const Ground& ground) {
    constexpr float kOver = 16, kUnder = 24;
    float z;
    if (inFurniture) return pos[2];
    if (ground(pos[0], pos[1], pos[2] + kOver, pos[2] - kUnder, z)) return z;
    return ground(pos[0], pos[1], pos[2] + up, pos[2] - down, z) ? z : pos[2];
}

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
    // Puerta abierta: deja pasar (una hoja abierta que chocase estrechaba el paso), pero sostiene donde no hay otro suelo.
    // La pared secreta del Refugio baja y se cruza por encima de su canto
    void setOpened(int placement);
    // Las formas de una colocación se han movido (un PlayGroup abre el portón de Megatón): sus triángulos van donde se
    // pintan. deltas: desplazamiento de cada forma respecto a su pose guardada (DoorAnimator::shapeDeltas).
    void poseShapes(const CellScene& scene, int placement, const std::vector<NifXform>& deltas);
    // Lo suelto (NifModel::looseMass) que frena a un cuerpo con los pies en pos, a menos de reach de su eje
    void looseNear(const float pos[3], float reach, std::vector<int>& out) const;
    // Algo suelto se ha parado en otro sitio: vuelve a chocar donde se pinta ahora. false: todavía no, porque quedaría a menos
    // de room del jugador (que se vería encerrado) o encima de un personaje
    bool settle(const CellScene& scene, int placement, const float player[3], float room);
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
    // seats: false, sin sillas, mesas ni camas (para los personajes: actorFloor)
    bool groundHeight(float x, float y, float zTop, float zBottom, float& z, bool seats = true) const;

    // Donde bajo (x, y) no hay nada: lo que sostiene el cuerpo, que tiene su ancho. Lo que se pinta deja rendijas entre
    // piezas y cuestas de escombros demasiado empinadas para ser suelo; la colisión del juego las tapa. Lo más alto entre
    // zBottom y zTop de lo empinado que haya justo debajo y del suelo a menos de kRadius. false: vacío de verdad.
    bool supportHeight(float x, float y, float zTop, float zBottom, float& z) const;

    // Suelo que en el original aguanta y que no se pinta (NifModel::floor), para no caer donde no se ve nada debajo de los pies
    bool hiddenFloor(float x, float y, float zTop, float zBottom, float& z) const;

    // Material de lo que se pisa en (x, y) (lo más alto entre zBottom y zTop). false si no hay nada.
    bool groundSurface(float x, float y, float zTop, float zBottom, Surface& s) const;

    // Agua: el plano de la celda (CellScene::hasWater, dentro de waterArea) y las superficies de los modelos con
    // WaterShaderProperty (estanques, charcos, el agua de los interiores), que no chocan. La superficie más alta
    // en (x, y) por debajo de zTop. type: el WATR de la celda. deep: el plano de la celda, por muy arriba que quede
    bool waterAt(float x, float y, float zTop, float& z, bool deep = false) const;
    uint32_t waterType() const { return waterType_; }

    // Techo: lo más bajo (no pared) sobre (x, y) entre zBottom y zTop. Devuelve false si no hay nada.
    bool ceilingHeight(float x, float y, float zBottom, float zTop, float& z) const;

    // Mueve al jugador (pies en pos) con el desplazamiento horizontal (dx, dy) y la gravedad.
    // velZ: velocidad vertical (se actualiza; > 0 al saltar). dt en segundos. Devuelve true si está pisando suelo.
    bool move(float pos[3], float dx, float dy, float& velZ, float dt) const;
    // ¿Desde ahí se puede dar un paso largo hacia algún lado, o se está encajado?
    bool roomToWalk(const float pos[3]) const;
    // ¿Metido dentro de una roca? Las que rodean ese punto: por encima y a casi todos los lados
    // se ve la cara de detrás, la que no se pinta. Solo rocas: un túnel también rodea, y por sus paredes no se sale
    void enclosing(const float p[3], std::vector<int>& out) const;
    // Solo empuja fuera de los personajes (para los de las celdas vecinas en el exterior)
    bool pushOutActors(float pos[3]) const;
    // Empuja al jugador (pies en pos) fuera de las paredes cercanas, solo en horizontal. Los exteriores lo usan con
    // la celda del jugador y sus vecinas.
    // skip: colocaciones que no empujan (de las que está saliendo desde dentro, enclosing)
    void pushOut(float pos[3], const std::vector<int>* skip = nullptr) const;

    // --- Consultas de rayo y cilindros que se mueven (combate, src/world/combat.*) ---
    struct RayHit {
        float t = 0;                 // distancia desde el origen
        float n[3] = {0, 0, 1};      // normal de lo tocado (hacia el rayo)
        bool behind = false;         // le ha dado por detrás (la cara que no se pinta): se sale de dentro de algo
        int placement = -1;          // colocación tocada
    };
    // Rayo (dir unitario) contra la geometría que choca: el primer impacto a menos de maxDist
    // rocks: solo las rocas. walls: solo lo que frena al que anda (NifModel::soft)
    bool raycast(const float o[3], const float dir[3], float maxDist, RayHit& hit, bool rocks = false, bool walls = false) const;
    // Rayo contra los cilindros de los personajes (sin contar ignorePlacement): el más cercano
    bool raycastActors(const float o[3], const float dir[3], float maxDist, RayHit& hit, int ignorePlacement = -1) const;
    // Añade los triángulos que tocan una caja (la caída con física, world/ragdoll.*; los pasos de los personajes)
    enum Which : uint8_t {
        kEverything,  // también los de las puertas abiertas
        kClosed,      // sin las puertas abiertas
        kBuilding,    // y sin muebles ni trastos: paredes, puertas, rocas
        kFixed        // sin las puertas abiertas ni lo suelto que se aparta de un empujón (carritos, cajas con masa)
    };
    void trianglesIn(const float lo[3], const float hi[3], std::vector<CollisionTri>& out, Which which = kEverything) const;
    // ¿Se ve b desde a? (sin geometría en medio)
    bool lineOfSight(const float a[3], const float b[3]) const;
    // bodyGapTo con todo lo de la celda: el hueco, como mucho reach. Las puertas abiertas no cuentan. placement: de qué
    // colocación es lo más cercano (-1: no hay nada a menos de reach)
    float bodyGap(float x, float y, float zLo, float zHi, float reach, float near[2], int& placement) const;
    // Cambia cuando algo deja de chocar, se abre o se mueve, y no lo repite ninguna otra celda: vale para guardarse trianglesIn
    uint32_t version() const { return version_; }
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
        bool ladder = false;  // peldaños del tramo empinado del barco
        bool gone = false;    // de una pieza escondida por su animación (hideShapes): no está en la rejilla, y los rayos se la saltan
        bool unseen = false;  // pared invisible (Placement::wall): para a los cuerpos, no a los rayos
        bool wall;  // casi vertical: frena el paso
        uint16_t shape = 0;  // forma del modelo (poseShapes)
        int placement;
        Surface surface = Surface::ConcSolid;
    };
    // Superficie de apoyo de los tramos con peldaños separados. No tapa huecos bajo el tramo.
    struct Stair { int placement; float x, y, z, fx, fy, scale; };
    std::vector<Stair> stairs_;
    struct Sheet { float a[3], b[3], c[3]; int placement; };
    std::vector<Sheet> sheets_;  // NifModel::floor
    std::unordered_map<uint64_t, std::vector<uint32_t>> sheetGrid_;
    std::vector<Tri> water_;  // superficies de agua de los modelos
    bool hasWaterPlane_ = false;
    float waterPlane_ = 0, waterArea_[4] = {0, 0, 0, 0};
    uint32_t waterType_ = 0;
    struct Actor {
        float x, y, z, radius, height;
        int placement;
        bool solid = true;
    };
    std::vector<int> nonSolid_;  // colocaciones que no estorban (personajes muertos)
    std::vector<Actor> actors_;
    enum : uint8_t { kSolid = 0, kOff = 1, kOpened = 2 };
    std::vector<uint8_t> off_;  // por colocación: si choca (kSolid), no está (kOff) o es una puerta abierta (kOpened)
    uint32_t version_ = 0;
    void changed();
    bool rocks_ = false;  // hay alguna
    std::vector<uint8_t> building_;  // por colocación: del edificio o del terreno, no un mueble (por la carpeta de su modelo)
    std::vector<uint8_t> seat_;  // por colocación: un asiento u otro mueble (por la carpeta de su modelo)
    std::vector<uint8_t> loose_;  // por colocación: su cuerpo tiene masa y se mueve (NifModel::looseMass)
    std::unordered_map<int, NifXform> looseAt_;  // de lo suelto: dónde están sus triángulos (settle)
    std::vector<uint8_t> soft_;  // por colocación: no frena a nadie (NifModel::soft)
    std::vector<uint8_t> moved_;  // por colocación: alguna de sus formas no está donde la puso el nivel (poseShapes)
    std::vector<uint8_t> rock_;  // por colocación: es una roca (por el nombre de su modelo)
    std::vector<uint32_t> first_;  // por colocación: su primer triángulo en tris_ (van seguidos)
    struct Posed { NifXform at; bool gone = false; };
    std::unordered_map<uint64_t, Posed> posed_;  // (colocación, forma) -> desplazamiento que ya llevan sus triángulos, y si están quitados
    static constexpr float kCell = 128.0f;
    std::vector<Tri> tris_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid_;
    mutable std::vector<uint32_t> stamp_;
    mutable uint32_t stampValue_ = 0;

    // Para los rayos: un árbol de cajas, cada una con las dos en que se parte. Las casillas son columnas de arriba abajo, y en un
    // sitio con pisos y mucha madera (el bar de Moriarty) cada rayo miraba miles de triángulos: 0,4 ms en un PC, y las gafas, que
    // lanzan decenas por fotograma, no llegaban a tiempo al mirar hacia lo más lleno. Así son unas decenas
    struct Box {
        float lo[3], hi[3];
        uint32_t first = 0;  // hoja: su primer triángulo en order_; si no, la segunda de sus cajas (la primera va detrás de ella)
        uint32_t count = 0;  // hoja: cuántos; si no, 0
    };
    std::vector<Box> tree_;
    std::vector<uint32_t> order_, leaf_, parent_;  // order_: triángulos por hojas. leaf_: la de cada triángulo. parent_: de cada caja
    void plant();
    void fit(uint32_t box);  // sus límites, por lo que tiene dentro
    // Los triángulos que puede tocar el rayo, de cerca a lejos. f(índice, far): puede acortar far; true: basta
    template <typename F> void alongRay(const float o[3], const float dir[3], float far, F&& f) const;

    static uint64_t key(int gx, int gy) { return (uint64_t(uint32_t(gx)) << 32) | uint32_t(gy); }
    void toGrid(uint32_t tri, bool add);
    void shift(uint32_t tri, const NifXform& x);  // lo cambia de sitio; fuera de la rejilla
    void refit(std::vector<uint32_t>& leaves);    // los límites del árbol, desde las hojas tocadas hacia arriba
    void addWall(const Placement& p, int placement);
    bool bridge(const float pos[3], float down, float& z) const;
    bool backToFloor(const float from[3], float pos[3], float& z) const;
    // Lo que ocupan los triángulos en planta (en casillas): los rayos que no pasan por aquí no miran nada. En el
    // exterior cada línea de vista se prueba contra 25 celdas y solo cruza unas pocas
    int lo_[2] = {1 << 30, 1 << 30}, hi_[2] = {-(1 << 30), -(1 << 30)};
    // opened: también las puertas abiertas
    template <typename F> void forNear(float x0, float y0, float x1, float y1, F&& f, bool opened = false) const;
    // El suelo de (x, y): el triángulo que se pisa, o nullptr
    const Tri* floorAt(float x, float y, float zTop, float zBottom, float& z, bool seats = true) const;

};

// Radio y alto de un personaje colocado, ya con su escala (aunque esté desactivado)
void actorSize(const CellScene& scene, const Placement& p, float& radius, float& height);

}  // namespace f3
