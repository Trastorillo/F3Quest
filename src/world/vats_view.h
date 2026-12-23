// V.A.T.S. como el del juego original, en VR: el blanco elegido, sin texturas, flotando delante del jugador, y encima
// menus\vats_menu.xml de su copia (porcentajes por parte, cola de disparos, botones) con lo del visor (hud templates:
// puntos de acción y salud del enemigo). Sin GL: lo pinta android/combat_vr.cpp y en el PC, f3info vats.
//
// Medidas: todo va en "tangentes", metros a 1 m del ojo. Alejarlo o acercarlo no cambia lo grande que se ve.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "world/combat.h"
#include "world/menu_tiles.h"

namespace f3 {

struct VatsVertex {
    float p[3];      // x a la derecha, y arriba, z hacia el jugador (0: el punto más cercano), en tangentes
    float n[3];
    float limb = 0;  // GameLimb a la que pertenece, para resaltar la elegida
};

// La malla del blanco, vista desde donde está el jugador y tal como estaba al parar el mundo
struct VatsModel {
    std::vector<VatsVertex> verts;
    std::vector<uint32_t> indices;
    std::vector<float> parts;  // x, y de cada parte del blanco, en el lienzo
    float depth = 0;           // fondo que ocupa
    // false: sin cuerpo que enseñar
    bool build(const CombatWorld& w, const CombatWorld::VatsTarget& t, const float eye[3]);
};

// Del lienzo (tangentes, z hacia el jugador) al mundo, en columnas. head: la cabeza al entrar; yaw: hacia dónde miraba
// (como el giro del jugador, + a la izquierda), ya con vatsSide; size: 1, el de siempre
void vatsPlace(const float head[3], float yaw, float metres, float size, float out[16]);
// Cuánto girarlo respecto a hacia donde se mira (radianes, + a la izquierda): a la derecha, y si ahí hay una pared tan
// cerca que obligaría a ponerlo pegado a la cara, hacia donde quepa. ray: como TextDepth::ray
float vatsSide(const std::function<float(const float from[3], const float dir[3], float maxDist)>& ray, const float head[3],
               float yaw, float metres, float size);
// Color lineal de un vértice: silueta que brilla en los bordes; la parte elegida, más. pulse: 0 a 1.
// El shader de combat_vr.cpp hace lo mismo
float vatsLight(const float n[3], bool selected, float pulse);
// Velo oscuro detrás de la malla, para que se lea sobre cualquier fondo: triángulos (x, y, z, opacidad) en el lienzo
std::vector<float> vatsVeil(float depth);

struct VatsScreen {
    std::string target;
    float health = 1;                 // 0 a 1
    struct Part { std::string name; float x = 0, y = 0, chance = 0, condition = 1; };
    std::vector<Part> parts;
    int selected = 0;
    std::vector<std::string> queue;
    float points = 0, left = 0, most = 1;  // puntos de acción: los que hay, los que quedan tras la cola y el máximo
    bool canAdd = true;
    // Lo que enseña ahora el combate; m: la malla del blanco elegido
    static VatsScreen of(const CombatWorld& w, const VatsModel& m);
    bool operator==(const VatsScreen& o) const;
};

class VatsView {
public:
    static constexpr int kW = 960, kH = 960;
    static constexpr float kSpan = 0.69f;       // lado del lienzo en tangentes (unos 38 grados)
    static constexpr float kSide = 18;          // grados a la derecha de donde se miraba al entrar
    static constexpr float kMeshX = 390, kMeshY = 420, kMeshW = 560, kMeshH = 620;  // hueco de la malla en el lienzo
    explicit VatsView(const GameData& data);
    bool load(std::string* error = nullptr);
    // Lienzo RGBA con transparencia, fila 0 arriba. rgb: color del visor
    void render(const VatsScreen& s, const float rgb[3], std::vector<uint8_t>& out);

private:
    MenuDoc doc_;
    MenuTile *menu_ = nullptr, *ap_ = nullptr, *enemy_ = nullptr;
};

}  // namespace f3
