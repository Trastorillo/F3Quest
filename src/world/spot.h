// Focos: la luz del Pip-Boy, que apunta con la mano izquierda, y las lámparas del juego que ya pintan su haz (sceneSpots).
// La misma fórmula está en los shaders de las gafas (android/spot_gl.h): si se cambia aquí, hay que cambiarla allí.
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "world/cell.h"

namespace f3 {

class CollisionWorld;

// De las lámparas, además de sus luces normales; la del Pip-Boy va aparte. Casi ninguna pieza pasa de ahí (f3info focos)
constexpr int kSpotsPerObject = 8;
constexpr float kSpotEndFade = 40.0f;   // unidades en las que se apaga al pasar del suelo, para no alumbrar el piso de abajo

// Cuánto llega a un punto. d: del punto al foco. l: esa dirección, normalizada
inline float spotLevel(const SpotLight& s, const float d[3], float l[3]) {
    const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 1e-4f;
    for (int k = 0; k < 3; ++k) l[k] = d[k] / dist;
    const float att = std::max(1 - dist * dist / (s.radius * s.radius), 0.0f);
    const float c = -(l[0] * s.dir[0] + l[1] * s.dir[1] + l[2] * s.dir[2]);
    float cone = std::clamp((c - s.cosOut) * s.edge, 0.0f, 1.0f);
    cone = cone * cone * (3 - 2 * cone) * std::clamp((s.end - c * dist) / kSpotEndFade, 0.0f, 1.0f);
    return std::max(cone, s.spill * att) * att;
}

// Lo que suma un foco (en gamma, como las demás luces) a un punto de normal n
inline void addSpot(const SpotLight& s, const float world[3], const float n[3], float level, float out[3]) {
    const float d[3] = {s.pos[0] - world[0], s.pos[1] - world[1], s.pos[2] - world[2]};
    float l[3];
    const float reach = spotLevel(s, d, l);  // antes que nada: rellena l
    const float k = reach * std::max(n[0] * l[0] + n[1] * l[1] + n[2] * l[2], 0.0f) * level;
    for (int c = 0; c < 3; ++c) out[c] += s.colorG[c] * k;
}

// ¿Alumbra algo de una esfera?
bool spotReaches(const SpotLight& s, const float center[3], float radius);
// Con cuánta fuerza está ahora: las de una lámpara que parpadea van con ella
float spotPulse(const CellScene& scene, const SpotLight& s, double seconds);

// Los de la escena, sin los de una lámpara escondida
std::vector<const SpotLight*> spotsOn(const CellScene& scene);
// Los que tocan una esfera, los más fuertes primero (kSpotsPerObject como mucho)
int spotsNear(const std::vector<const SpotLight*>& from, const float center[3], float radius, const SpotLight* out[kSpotsPerObject]);

// La luz del Pip-Boy como linterna. base: su LIGH (PipboyLight640), que en el original alumbra en redondo: se queda su color, y
// un resto de ese resplandor para no ir a ciegas fuera del haz
SpotLight pipBoySpot(const PointLight& base, const float pos[3], const float dir[3]);

// Un foco por cada haz de luz de la celda (los modelos fxlightbeam*, que el juego cuelga de sus lámparas): desde donde nace, con
// su abertura y su color, hasta el suelo. Los que salen juntos de la misma lámpara hacen uno. Los que dejan entrar la luz de
// fuera no llevan: su color cambia con la hora.
void sceneSpots(CellScene& scene, const CollisionWorld& cw);

// Fuera: los haces que el juego enciende al anochecer (los de Megatón, casi todos), los resplandores que pone detrás de los
// letreros, las ventanas con luz y los letreros que no tienen lámpara. heightAt: el terreno de la celda.
void exteriorSpots(const EsmFile& esm, CellScene& scene, const CollisionWorld& cw, const std::function<float(float, float)>& heightAt);
// Los pone como a esta hora. region: como SceneFx::RegionColor
void exteriorSpotsAt(CellScene& scene, float hour, const std::function<void(uint32_t, float[3])>& region);

}  // namespace f3
