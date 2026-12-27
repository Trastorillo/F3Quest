// Andar por el exterior: las paredes y el suelo de la celda del jugador y sus vecinas, y el terreno (un campo de alturas).
// Sin GL ni Android: en las gafas lo usa ExteriorView::move y en el PC lo comprueba f3info rocas.
#pragma once
#include <functional>
#include <vector>

#include "world/collision.h"

namespace f3 {

class ExteriorWalk {
public:
    static constexpr float kStep = 56.0f;  // ~80 cm: lo que se sube andando en el exterior (objetos)
    static constexpr float kUnstuckSeconds = 1.5f, kUnstuckClimb = 600.0f;
    struct Near {
        const CollisionWorld* cw;
        bool shown = true;  // ya se ve: también hace de suelo
    };
    // Alrededor: la celda y sus 8 vecinas (un objeto es de la celda donde está su origen, pero puede asomar a la de al lado).
    // own: la del jugador. terrain: la altura del terreno; false donde no hay
    std::vector<Near> near;
    const CollisionWorld* own = nullptr;
    std::function<bool(float x, float y, float& h)> terrain;
    mutable int held[4] = {0, 0, 0, 0};  // diagnóstico: pasos sin dar, caídas paradas, subidas sin dar y veces desatascado
    bool guard = true;  // false: como antes, sin mirar si se atraviesa algo ni salvar rendijas (f3info rocas, para comparar)

    // Mueve al jugador (pies en pos). velZ: velocidad vertical. Devuelve true si pisa suelo
    bool move(float pos[3], float dx, float dy, float& velZ, float dt);
    bool ground(float x, float y, float zTop, float zBottom, float& z) const;

private:
    // Un paso en horizontal, con los empujones de todo lo de alrededor y sin cruzar rocas
    void slide(float pos[3], float dx, float dy) const;
    // ¿De a a b se atraviesa una roca por la cara que se ve? Solo rocas: la chatarra de Megaton se solapa consigo misma, y en
    // esos sitios no dejaría moverse. Mira a la altura de las piernas, del pecho y de la cabeza
    bool crosses(const float a[3], const float b[3], float* t = nullptr, bool legs = false) const;
    void findInside(const float pos[3]);
    bool wedged(const float pos[3]) const;
    std::vector<std::vector<int>> in_;  // por celda: lo que lo tiene encerrado. Eso no lo para: así puede salir
    bool inside_ = false;
    float stuck_ = 0;  // tiempo intentando andar sin avanzar
};

}  // namespace f3
