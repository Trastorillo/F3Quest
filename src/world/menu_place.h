// Dónde van los menús y los textos que se ven delante del jugador, según el menú Ajustes: si siguen a la cabeza o se quedan
// quietos donde se abrieron, lo grandes que son y a qué distancia. Es cosa de las gafas: en el original no hay nada parecido.
// Sin GL ni Android: en las gafas lo usan game_vr, title_menu_vr, pipboy y race_menu, y en el PC lo comprueba f3info ajustes.
#pragma once
#include "world/text_depth.h"

namespace f3 {

struct MenuLook {
    bool fixed = false;  // quietos
    float size = 1, distance = 1;  // veces lo de siempre
    // Lo más que se abre medio cuadro desde el centro (tangente): más allá, los bordes no se ven sin girar la cabeza
    static constexpr float kWidest = 0.85f;
    // El tamaño que le toca a un cuadro cuyo medio ancho o alto, tal como es, se ve con esa tangente
    float sizeFor(float halfTangent) const;
    // El mismo cartel con otro tamaño y a otra distancia, hacia el mismo lado
    TextPanel fit(TextPanel p) const;
    bool usual() const { return size == 1 && distance == 1; }
    bool operator==(const MenuLook& o) const { return fixed == o.fixed && size == o.size && distance == o.distance; }
};

// El sitio de los carteles de la partida (subtítulos, avisos, conversaciones, mensajes y terminales), en STAGE
class MenuAnchor {
public:
    static constexpr float kLost = 1.2f, kFar = 1.0f, kLostSeconds = 1.5f;  // quieto: fuera de la vista o a más de 1 m, y cuánto rato
    // Se vuelve a poner delante de donde se mire
    void reset() { set_ = false; }
    void recentered() { placed_ = false; }  // el jugador ha centrado la vista
    void keep() { set_ = true; }  // el menú siguiente, en el sitio del anterior
    void update(float dt, float headYaw, const float head[3], bool menu, const MenuLook& look);
    bool placed() const { return placed_; }
    float yaw() const { return yaw_; }
    const float* pos() const { return pos_; }
    // Lo deja en su sitio en vez de colgado de la cabeza. menu: además, no se aleja mientras está puesto
    void pin(TextPanel& p, bool menu) const;

private:
    void place(float yaw, const float head[3]);
    bool set_ = false, placed_ = false, turning_ = false, coming_ = false, fixed_ = false;
    float yaw_ = 0, pos_[3] = {0, 0, 0}, lost_ = 0;
};

// Con otro tamaño, los avisos y los subtítulos se apartan para que el menú no los tape
void clearOfMenu(const TextPanel& menu, TextPanel& p);

}  // namespace f3
