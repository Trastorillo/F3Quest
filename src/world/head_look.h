// La cabeza que sigue a alguien (función de guion Look, hasta StopLook). El cuerpo no se mueve: gira el cuello y la
// cabeza, con el tope de una persona, encima de la animación que tenga puesta (aplaudir, estar sentado...).
#pragma once
#include <cstdint>
#include <map>
#include <vector>

#include "data/nif.h"

namespace f3 {

class HeadLook {
public:
    void clear() { looks_.clear(); }
    // Gira la cabeza de la pose world (espacio del actor; m: su matriz en el mundo, por columnas) hacia target, un
    // punto del mundo. target nulo: ya no mira a nadie y vuelve poco a poco a su animación.
    void apply(uint32_t ref, const float m[16], const NifModel& skeleton, const float* target, double now,
               std::vector<NifXform>& world);

private:
    struct Look {
        float weight = 0;          // cuánto manda sobre la animación
        float yaw = 0, pitch = 0;  // hacia dónde mira, respecto al pecho
        double last = 0;
    };
    std::map<uint32_t, Look> looks_;
};

// Hacia dónde apunta un hueso (su eje Y, el "adelante" de la cabeza y del pecho): rumbo horario desde +Y e inclinación
void boneHeading(const NifXform& bone, float& yaw, float& pitch);

}  // namespace f3
