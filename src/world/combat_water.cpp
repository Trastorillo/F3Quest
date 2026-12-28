// Los personajes y el agua. Como el original: nadan las personas y las criaturas que lo dicen en su ficha (ACBS: 0x10 nada,
// 0x20 vuela, 0x01 bípeda), con los pies al 70 % de su altura bajo la superficie, que es donde deja de hacer pie. Las demás no
// entran en agua honda: sus caminos no pasan por los triángulos de agua (navmesh.h) y aquí no dan ese paso.
#include <algorithm>
#include <cmath>

#include "world/collision.h"
#include "world/combat.h"

namespace f3 {

namespace {
constexpr float kAfloat = 0.7f;     // parte del cuerpo que queda bajo el agua al flotar
constexpr float kSeabed = 5000;     // hasta dónde se busca el fondo
constexpr float kRise = 150;        // unidades/s al salir a flote desde el fondo
}  // namespace

float CombatWorld::floatDepth(const Combatant& a) { return a.height * kAfloat; }

bool CombatWorld::waterAt(float x, float y, float zTop, float& z) const {
    bool any = false;
    float h;
    for (const Area& a : areas_)
        if (a.cw && a.cw->waterAt(x, y, zTop, h, exterior_) && (!any || h > z)) z = h, any = true;
    return any;
}

// Al cambiar de sitio: si va nadando (o flotando sobre el agua, los que vuelan)
void CombatWorld::noteWater(Combatant& a) {
    if (a.pos[0] == a.wetAt[0] && a.pos[1] == a.wetAt[1] && a.pos[2] == a.wetAt[2]) return;
    for (int i = 0; i < 3; ++i) a.wetAt[i] = a.pos[i];
    a.swimming = a.held = false;
    float w;
    if ((!a.swims && !a.flies) || a.state == Combatant::kDead || !waterAt(a.pos[0], a.pos[1], a.pos[2] + 400, w)) return;
    if (a.flies) a.held = std::fabs(a.pos[2] - w) < 3;
    else a.swimming = a.held = w - a.pos[2] > floatDepth(a) - 2;
}

bool CombatWorld::waterStep(const Combatant& a, float x, float y, float dt, float& z, bool& ground) const {
    float w;
    if (!waterAt(x, y, a.pos[2] + 400, w)) return true;
    // Más allá de lo que se busca al andar, el fondo: si no, un nadador se quedaba clavado donde el río cae a plomo
    if (!ground) {
        if (!(a.swims || a.flies) || w < a.pos[2] - CollisionWorld::kStepHeight * 2) return true;
        ground = groundAt(x, y, std::max(w, a.pos[2]) + CollisionWorld::kStepHeight, w - kSeabed, z);
        if (!ground) return true;
    }
    const float deep = w - z, most = floatDepth(a);
    if (a.flies) z = std::max(z, w);
    else if (a.swims && deep > most) z = std::max(z, std::min(w - most, a.pos[2] + kRise * dt));
    else if (!a.swims && deep > most && w - a.pos[2] <= most) return false;  // no hace pie, y no sabe nadar. Si ya estaba dentro, que salga
    return true;
}

void CombatWorld::riseAfloat(Combatant& a, float dt) {
    float w;
    if (!a.swimming || !waterAt(a.pos[0], a.pos[1], a.pos[2] + 400, w)) return;
    const float to = w - floatDepth(a);
    if (a.pos[2] < to) a.pos[2] = std::min(to, a.pos[2] + kRise * dt);
}

bool CombatWorld::sinks(uint32_t ref, const float pos[3]) {
    const Combatant* a = combatant(ref);
    if (!a || a->swims || a->flies) return false;
    float w, g;
    if (!waterAt(pos[0], pos[1], a->pos[2] + 400, w)) return false;
    if (!groundAt(pos[0], pos[1], a->pos[2] + CollisionWorld::kStepHeight, w - kSeabed, g)) return false;
    return w - g > floatDepth(*a) && w - a->pos[2] <= floatDepth(*a);
}

// Andando por su cuenta: el camino va de orilla a orilla en línea recta, y donde el fondo queda lejos iban por el aire, sobre
// el agua. pos: donde lo pone el camino
float CombatWorld::waterLine(uint32_t ref, const float pos[3]) {
    Combatant* a = combatant(ref);
    if (!a || a->state == Combatant::kDead || a->state == Combatant::kDown) return pos[2];
    a->held = a->swimming = false;
    float w, g;
    if (!waterAt(pos[0], pos[1], pos[2] + 400, w)) return pos[2];
    if (groundAt(pos[0], pos[1], pos[2] + CollisionWorld::kStepHeight, pos[2] - 60, g) && g >= w) return pos[2];  // un puente, la orilla
    if (!groundAt(pos[0], pos[1], w, w - kSeabed, g)) return pos[2];
    const float most = floatDepth(*a);
    float z = g;
    if (a->flies) z = w;
    else if (a->swims && w - g > most) {
        z = w - most;
        // Desde el fondo sube poco a poco
        if (std::hypot(pos[0] - a->pos[0], pos[1] - a->pos[1]) < 64 && a->pos[2] < z) z = std::max(g, std::min(z, a->pos[2] + kRise / 72));
        a->swimming = true;
    }
    a->held = true;
    for (int i = 0; i < 2; ++i) a->wetAt[i] = pos[i];
    a->wetAt[2] = z;
    return z;
}

}  // namespace f3
