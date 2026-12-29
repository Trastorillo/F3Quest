// Caída con física de un muerto: unos pocos cuerpos rígidos (cápsulas) unidos por articulaciones con topes, que
// chocan con el escenario y se quedan fijos en cuanto se paran. Los cuerpos y los topes salen del esqueleto del
// jugador (NifRagdoll); los pequeños (manos, pies, cuello, dedos...) van pegados al de al lado para gastar menos.
// Método: dinámica por posiciones con subpasos (XPBD). No choca un muerto con otro ni con los vivos.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "data/nif.h"
#include "world/collision.h"

namespace f3 {

class Ragdoll {
public:
    static constexpr int kMaxBodies = 12;       // por cuerpo (las personas se quedan en 11)
    static constexpr float kGravity = 900.0f;   // unidades/s² (algo más que la real, 686: la caída no parece flotar)
    // Triángulos del escenario que tocan una caja (mundo)
    using GatherFn = std::function<void(const float lo[3], const float hi[3], std::vector<CollisionTri>& out)>;

    // world: pose del esqueleto al empezar (espacio del actor); m: su colocación en el mundo. nullptr si el esqueleto
    // no trae cuerpos con articulaciones.
    static std::shared_ptr<Ragdoll> create(const NifModel& skel, const std::vector<NifXform>& world, const float m[16]);

    // Avanza dt segundos. Se congela sola al pararse. No hace nada congelada.
    void step(float dt, const GatherFn& gather);
    bool frozen() const { return frozen_; }
    void freeze();
    void wake();

    void translate(const float d[3]) { for (int i = 0; i < 3; ++i) origin_[i] += d[i]; }

    // Todos los cuerpos a la misma velocidad (la que llevaba andando, el empujón de una explosión)
    void addVelocity(const float v[3]);
    // Golpe en un punto del mundo: momento = masa · unidades/s, sobre el cuerpo que lleva ese hueso (-1: el más cercano)
    void hit(const float at[3], const float momentum[3], int node = -1);
    // Agarrar: el punto del cuerpo más cercano a 'at' (a menos de maxDist) sigue a la mano hasta soltarlo
    bool grab(const float at[3], float maxDist);
    void moveGrab(const float to[3]);
    void release();
    bool grabbed() const { return grabBody_ >= 0; }

    // Pose de todos los huesos en el espacio de una colocación
    void pose(const float m[16], std::vector<NifXform>& out) const;
    // Centro de la cadera y lo más bajo del cuerpo (mundo)
    void rootPos(float out[3]) const;
    float lowest() const;
    bool upright() const;   // sigue en pie
    // Boca arriba / con el costado izquierdo arriba (para los guiones)
    bool faceUp() const;
    bool leftUp() const;

    // Partida guardada: 7 números (sitio y giro, respecto a origin) por cada hueso del esqueleto que trae cuerpo,
    // también los que aquí van pegados a otro: así manos y pies vuelven a quedar como estaban
    void save(const NifModel& skel, const float origin[3], std::vector<float>& out) const;
    // Congelada en esa postura; si se guardó a medio caer (un número más: lo alta que era de pie), sigue cayendo.
    // world: una postura cualquiera, para los huesos sin cuerpo (dedos, cara)
    static std::shared_ptr<Ragdoll> restore(const NifModel& skel, std::vector<NifXform> world, const float m[16],
                                            const float origin[3], const std::vector<float>& in);

    // --- Medidas y pruebas
    struct Capsule { float a[3], b[3], r; int body; };
    void capsules(std::vector<Capsule>& out) const;      // mundo
    float tall() const { return tall_; }
    float mass() const { return totalMass_; }
    size_t bodyCount() const { return bodies_.size(); }
    size_t jointCount() const { return joints_.size(); }
    float age() const { return age_; }                   // segundos simulados desde que empezó o despertó
    float maxSpeed() const;                              // unidades/s
    float jointGap() const;                              // lo que se separa la peor articulación (unidades)
    float limitError() const;                            // lo que se pasa del tope la peor (radianes)
    float penetration(const GatherFn& gather) const;     // lo que se mete en el escenario la peor (unidades)
    struct Cost { double total = 0, worst = 0; int steps = 0; size_t tris = 0; };  // microsegundos
    const Cost& cost() const { return cost_; }

private:
    struct V { float x = 0, y = 0, z = 0; };
    struct Q { float x = 0, y = 0, z = 0, w = 1; };
    struct Body {
        V x, px, v, w;          // centro de masas (respecto a origin_), velocidad y giro
        Q q, pq;
        float im = 1;           // 1 / masa
        float iPerp = 1, iAxis = 1;  // inversas de la inercia, a través del eje largo y a lo largo
        V sx;                   // dónde estaba en la última foto (para saber si se ha parado)
        Q sq;
        float stuck = 0, ghost = 0;  // atascado al otro lado de algo; mientras ghost > 0 no choca
        V axis;                 // eje largo, en el cuerpo
        std::vector<NifCapsule> caps;  // en el cuerpo
    };
    struct Joint {
        int c = 0, p = 0;
        bool hinge = false;
        V rc, rp;               // punto de unión en cada cuerpo
        V mc, mp, sc, sp;       // ejes (main y side) en cada cuerpo
        float lo = 0, hi = 0, cone = 0, planeLo = 0, planeHi = 0;
        float cosCone = 1, sinLo = 0, sinHi = 0;  // de cone y planeLo/Hi: casi siempre se está dentro y basta comparar
    };
    struct Sphere { int body; V at; float r; V prev; };  // puntos de choque de las cápsulas
    struct Contact { int sphere; V n, q; bool pressed = false; };
    struct Tri { V a, b, c, lo, hi; bool land = false; V n; };

    static V add(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    static V sub(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    static V mul(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
    static float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
    static float len(V a);
    static V norm(V a);
    static V rot(const Q& q, V v);
    static V unrot(const Q& q, V v);
    static Q qmul(const Q& a, const Q& b);
    static void turn(Q& q, V r);            // gira q un vector de rotación pequeño (mundo)
    static V closest(V p, const Tri& t);
    static bool overLand(V p, const Tri& t, float& height);

    V invInertia(const Body& b, V t) const;
    float invMassAt(const Body& b, V r, V n) const;
    void push(Body& b, V r, V p, float sign);
    void solvePoint(Joint& j);
    void turnPair(Body& c, Body& p, V axis, float angle, float k);
    void solveLimits(Joint& j);
    void collect(float dt, const GatherFn& gather);
    void keepOut();
    void solveContacts(float h);
    void calmContacts();
    bool kneels() const;
    void nudge();
    void bounds(V& lo, V& hi, float margin) const;

    float origin_[3] = {0, 0, 0};
    float scale_ = 1;
    std::vector<Body> bodies_;
    std::vector<Joint> joints_;
    std::vector<Sphere> spheres_;
    std::vector<Contact> contacts_;
    std::vector<Tri> tris_;
    std::vector<int> nodeBody_;       // cuerpo que lleva cada hueso
    std::vector<NifXform> nodeRel_;   // hueso respecto a su cuerpo
    V front_, left_;                  // hacia delante y a la izquierda del actor, en el cuerpo del tronco
    int chest_ = 0;
    float totalMass_ = 1;
    bool frozen_ = false, touching_ = false;
    float age_ = 0, still_ = 0;
    float tall_ = 0;                  // altura de la cadera al empezar (de pie)
    float nextNudge_ = 0, grip_ = 1;  // cuándo toca el siguiente; rozamiento (menos si se resiste a caer)
    int nudges_ = 0;                  // empujoncitos dados a uno que se queda de pie o de rodillas
    bool seated_ = false;             // la cadera se apoya en algo
    V up_;                            // hacia arriba al empezar, en el cuerpo del tronco
    int grabBody_ = -1;
    V grabAt_, grabTo_;
    Cost cost_;
};

}  // namespace f3
