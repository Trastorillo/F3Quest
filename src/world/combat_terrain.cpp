// El terreno del exterior corta la vista y los disparos.
// Es un campo de alturas y no está en la colisión de las celdas, así que los rayos se cruzan aquí con él. Entre dos cortes
// seguidos con la rejilla de vértices (líneas en x, en y, y las dos diagonales, que se alternan) el terreno es un solo triángulo:
// basta mirar la altura en esos cortes para no saltarse ninguna loma, sin tantear a pasos fijos.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "world/combat.h"
#include "world/exterior.h"

namespace f3 {

namespace {
constexpr float kLift = 4.0f;      // un extremo de la mirada a ras de suelo se sube esto
constexpr float kSunken = 60.0f;   // hundido hasta esto es un pie o un cuerpo en cuesta; más, algo bajo tierra
}  // namespace

// Solo cuenta entrar en la tierra desde arriba: lo que empieza por debajo (una boca de metro, un cañón que roza la
// ladera) sale sin chocar.
bool CombatWorld::rayTerrain(const float o[3], const float dir[3], float maxDist, CollisionWorld::RayHit& hit) const {
    if (!terrain || !exterior_ || maxDist <= 0) return false;
    float h;
    bool known = terrain(o[0], o[1], h);
    float gap = known ? o[2] - h : 0, t = 0;
    // Próximo corte con cada familia de líneas y cuánto hay entre dos cortes
    const float inf = std::numeric_limits<float>::infinity();
    const float at[4] = {o[0], o[1], o[0] - o[1], o[0] + o[1]}, speed[4] = {dir[0], dir[1], dir[0] - dir[1], dir[0] + dir[1]};
    float next[4], every[4];
    for (int k = 0; k < 4; ++k) {
        if (std::fabs(speed[k]) < 1e-5f) { next[k] = every[k] = inf; continue; }
        const float cell = std::floor(at[k] / kLandSpacing);
        const float line = (speed[k] > 0 ? cell + 1 : cell) * kLandSpacing;
        next[k] = (line - at[k]) / speed[k];
        every[k] = kLandSpacing / std::fabs(speed[k]);
    }
    while (t < maxDist) {
        const float to = std::min({next[0], next[1], next[2], next[3], maxDist});
        for (int k = 0; k < 4; ++k)
            if (next[k] <= to) next[k] += every[k];
        const float x = o[0] + dir[0] * to, y = o[1] + dir[1] * to;
        const bool here = terrain(x, y, h);
        const float g = here ? o[2] + dir[2] * to - h : 0;
        if (known && here && gap > 0 && g <= 0) {
            hit.t = t + (to - t) * gap / (gap - g);
            hit.placement = -1;
            // Inclinación del suelo donde ha dado
            const float px = o[0] + dir[0] * hit.t, py = o[1] + dir[1] * hit.t;
            float a, b, c, d, n[3] = {0, 0, 1};
            if (terrain(px - 8, py, a) && terrain(px + 8, py, b) && terrain(px, py - 8, c) && terrain(px, py + 8, d))
                n[0] = (a - b) / 16, n[1] = (c - d) / 16;
            const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + 1);
            for (int k = 0; k < 3; ++k) hit.n[k] = n[k] / l;
            return true;
        }
        known = here, gap = g, t = to;
    }
    return false;
}

void CombatWorld::terrainIn(const float lo[3], const float hi[3], std::vector<CollisionTri>& out) const {
    if (!terrain || !exterior_) return;
    const float g = kLandSpacing;
    for (int y = int(std::floor(lo[1] / g)); float(y) * g <= hi[1]; ++y)
        for (int x = int(std::floor(lo[0] / g)); float(x) * g <= hi[0]; ++x) {
            float p[4][3];
            bool known = true;
            for (int k = 0; k < 4 && known; ++k) {
                p[k][0] = float(x + (k == 1 || k == 2)) * g, p[k][1] = float(y + (k > 1)) * g;
                known = terrain(p[k][0], p[k][1], p[k][2]);
            }
            if (!known) continue;
            // Cortado como lo corta TerrainChunk::heightAt
            const int from = landSplitsOther(y, x) ? 1 : 0;
            for (int k = 1; k < 3; ++k) {
                CollisionTri t;
                std::memcpy(t.a, p[from], sizeof(t.a)), std::memcpy(t.b, p[from + k], sizeof(t.b)), std::memcpy(t.c, p[(from + k + 1) % 4], sizeof(t.c));
                t.land = true;
                if (std::max({t.a[2], t.b[2], t.c[2]}) >= lo[2]) out.push_back(t);
            }
        }
}

bool CombatWorld::terrainBetween(const float a0[3], const float b0[3]) const {
    if (!terrain || !exterior_) return false;
    float a[3] = {a0[0], a0[1], a0[2]}, b[3] = {b0[0], b0[1], b0[2]};
    auto depth = [&](float p[3]) {
        float h;
        if (!terrain(p[0], p[1], h)) return 0.0f;
        const float under = h + kLift - p[2];
        if (under > 0 && under < kSunken) p[2] = h + kLift;
        return h - p[2];
    };
    // Se mira desde el extremo que está al aire, para que dé igual en qué sentido se pregunte
    const float da = depth(a), db = depth(b);
    if (da > 0 && db > 0) return false;  // los dos bajo tierra: lo decide la colisión de las celdas
    if (da > 0) std::swap(a, b);
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1) return false;
    for (float& v : d) v /= l;
    CollisionWorld::RayHit h;
    return rayTerrain(a, d, l, h);
}

}  // namespace f3
