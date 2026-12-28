// Objetos sueltos que se cogen con la mano: los juguetes de CG01, un bote, una taza... Los que en el juego original se
// agarran (tecla Z) son los que traen un cuerpo con masa que se mueve (NifModel::looseMass); los demás no.
// Al soltarlos caen, ruedan y se paran. Solo hay física para el que se lleva y los que aún se mueven; no chocan entre sí.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "data/nif.h"
#include "world/collision.h"

namespace f3 {

// Un cuerpo rígido: los puntos más salientes de su malla contra los triángulos del escenario
class LooseBody {
public:
    using GatherFn = std::function<void(const float lo[3], const float hi[3], std::vector<CollisionTri>& out)>;
    static constexpr float kGravity = 900.0f;    // como la caída de los muertos (Ragdoll)
    static constexpr float kMaxSpeed = 900.0f;   // unidades/s (~13 m/s)

    // m: su colocación (columnas, con la escala). false si el modelo no tiene malla
    // fine: con más puntos en los objetos grandes, para el que se va a mover (cuesta más: no para tantear cuál está cerca)
    bool create(const NifModel& model, const float m[16], bool fine = false);
    // Avanza dt segundos. target: a dónde tiene que ir el origen y con qué giro (la mano); nullptr: suelto
    struct Target { float pos[3]; float rot[9]; };
    void step(float dt, const GatherFn& gather, const Target* target = nullptr);
    void wake() { asleep_ = false, still_ = age_ = 0; }
    bool asleep() const { return asleep_; }

    void origin(float out[3]) const;             // sitio de la referencia
    const float* rot() const { return r_; }      // por filas
    void euler(float out[3]) const;              // giro de la referencia (movePlacement)
    const float* center() const { return x_; }
    float radius() const { return radius_; }
    float distance(const float p[3]) const;      // de un punto a su superficie, más o menos (0: dentro)
    float lowest() const;
    float speed() const;

private:
    void substep(float h, const Target* target, const std::vector<CollisionTri>& tris);
    std::vector<float> pts_;                     // puntos salientes, desde el centro, ya con la escala
    size_t held_ = 0;                            // los primeros, que bastan en la mano (con más tropieza con todo)
    float c_[3] = {0, 0, 0};                     // centro desde el origen (ejes del modelo, con la escala)
    float invI_[3] = {1, 1, 1};                  // inversa de la inercia por unidad de masa
    float half_[3] = {1, 1, 1}, radius_ = 1;
    float x_[3] = {0, 0, 0}, v_[3] = {0, 0, 0}, w_[3] = {0, 0, 0};
    float r_[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool asleep_ = false;
    float still_ = 0, age_ = 0;
};

// Lo que lleva la mano y lo que aún se mueve
class LooseObjects {
public:
    static constexpr float kReach = 14.0f;       // a esto de la mano (~20 cm) se coge directamente
    static constexpr float kLetGo = 90.0f;       // si se queda atrás (al otro lado de una pared), se suelta

    // ---- Los pone quien lo usa
    // Su modelo y su colocación ahora. false: no se ve, está desactivado o ya no está aquí
    std::function<bool(uint32_t ref, const NifModel*& model, const float*& m)> place;
    std::function<void(uint32_t ref, const float pos[3], const float rot[3])> move;
    std::function<void(uint32_t ref)> unsolid;   // deja de chocar (se mueve: su malla quieta estorbaría)
    std::function<void(uint32_t ref, bool grabbed)> onGrab;  // cogido / soltado
    std::function<void(uint32_t ref, const float pos[3], const float rot[3])> onRest;  // se ha parado: aquí se queda
    LooseBody::GatherFn gather;

    struct Hand { bool valid = false; float pos[3] = {0, 0, 0}; float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; };

    bool grabbable(uint32_t ref) const;
    // El más cercano a la mano, a menos de kReach (0: ninguno)
    uint32_t nearest(const std::vector<uint32_t>& refs, const Hand& hand) const;
    // side: con cuál (0 la derecha, 1 la izquierda). Lo que lleva una mano lo puede coger la otra
    bool grab(uint32_t ref, const Hand& hand, const std::vector<uint32_t>& around = {}, int side = 0);
    void release(int side = 0);
    // floor: por debajo no baja lo que se lleva (los pies del jugador: de bebé, la mano real queda bajo el suelo)
    void update(float dt, const Hand& hand, float floor, const Hand* left = nullptr);
    void clear();                                // se cambia de sitio
    uint32_t held(int side = 0) const { return held_[side]; }
    bool moving(uint32_t ref) const { return bodies_.count(ref) != 0; }
    size_t movingCount() const { return bodies_.size(); }

private:
    struct Item {
        LooseBody body;
        bool arrived = false;  // ya está en la mano: hasta entonces viene sin chocar (no se engancha en la caja de juguetes)
        float home[3], homeRot[3], fromZ = 0;  // dónde estaba quieto, y desde qué altura se ha soltado
    };
    bool add(uint32_t ref);
    std::map<uint32_t, Item> bodies_;
    uint32_t held_[2] = {0, 0};
    float relRot_[2][9], relPos_[2][3];          // el objeto respecto a cada mano
};

}  // namespace f3
