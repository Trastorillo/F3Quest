#include "world/spot.h"

#include <cstring>

#include "world/collision.h"
#include "world/light_flicker.h"

namespace f3 {

namespace {

constexpr float kRad = 3.14159265f / 180;
constexpr float kStrength = 0.4f, kStrengthBright = 0.55f;  // de la luz de su lámpara; los "brt" son los haces fuertes del juego
constexpr float kMinPool = 18;       // el círculo del suelo más pequeño que se pinta (unos 25 cm)
constexpr float kSameLamp = 110;      // haces que nacen a menos de esto son de la misma lámpara

void aperture(SpotLight& s, float half) {
    s.cosOut = std::cos(half);
    s.edge = 1 / std::max(std::cos(half * 0.45f) - s.cosOut, 1e-3f);
}

// El cono de un modelo: nace en su origen y baja por su -Z
bool coneOf(const NifModel& m, float& length, float& wide) {
    length = wide = 0;
    for (const NifShape& s : m.shapes)
        for (size_t i = 0; i + 2 < s.positions.size(); i += 3) {
            const float r = std::hypot(s.positions[i], s.positions[i + 1]);
            if (s.positions[i + 2] < 0 && r > wide) wide = r, length = -s.positions[i + 2];
        }
    return length > 1 && wide > 1;
}

}  // namespace

bool spotReaches(const SpotLight& s, const float center[3], float radius) {
    const float d[3] = {center[0] - s.pos[0], center[1] - s.pos[1], center[2] - s.pos[2]};
    const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], reach = s.radius + radius;
    if (d2 > reach * reach) return false;
    if (s.spill > 0) return true;
    // La esfera contra el cono y contra su final
    const float along = d[0] * s.dir[0] + d[1] * s.dir[1] + d[2] * s.dir[2];
    if (along < -radius || along > s.end + radius) return false;
    const float side = std::sqrt(std::max(d2 - along * along, 0.0f)), sinOut = std::sqrt(1 - s.cosOut * s.cosOut);
    return side * s.cosOut - along * sinOut <= radius;
}

float spotPulse(const CellScene& scene, const SpotLight& s, double seconds) {
    return s.pulse >= 0 && size_t(s.pulse) < scene.lights.size() ? lightLevel(scene.lights[size_t(s.pulse)], seconds) : 1.0f;
}

std::vector<const SpotLight*> spotsOn(const CellScene& scene) {
    std::vector<const SpotLight*> on;
    for (const SpotLight& s : scene.spots)
        if (s.source < 0 || !scene.placements[size_t(s.source)].hidden) on.push_back(&s);
    return on;
}

int spotsNear(const std::vector<const SpotLight*>& from, const float center[3], float radius, const SpotLight* out[kSpotsPerObject]) {
    float weight[kSpotsPerObject] = {};
    int n = 0;
    for (const SpotLight* one : from) {
        const SpotLight& s = *one;
        if (!spotReaches(s, center, radius)) continue;
        // Lo fuerte que es y lo cerca que pasa su haz del centro
        float d[3] = {center[0] - s.pos[0], center[1] - s.pos[1], center[2] - s.pos[2]};
        const float along = std::clamp(d[0] * s.dir[0] + d[1] * s.dir[1] + d[2] * s.dir[2], 0.0f, std::min(s.end, s.radius));
        for (int k = 0; k < 3; ++k) d[k] -= s.dir[k] * along;
        const float w = (s.colorG[0] + s.colorG[1] + s.colorG[2]) / (1 + std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / s.radius);
        int at = n < kSpotsPerObject ? n++ : kSpotsPerObject;
        while (at > 0 && weight[at - 1] < w) {
            if (at < kSpotsPerObject) weight[at] = weight[at - 1], out[at] = out[at - 1];
            --at;
        }
        if (at < kSpotsPerObject) weight[at] = w, out[at] = &s;
    }
    return n;
}

SpotLight pipBoySpot(const PointLight& base, const float pos[3], const float dir[3]) {
    SpotLight s;
    std::memcpy(s.pos, pos, sizeof s.pos), std::memcpy(s.dir, dir, sizeof s.dir);
    for (int k = 0; k < 3; ++k) s.colorG[k] = base.colorG[k] * 1.25f;  // la misma luz, junta en un haz
    s.radius = base.radius * 1.75f;
    s.spill = 0.14f;
    aperture(s, 27 * kRad);
    return s;
}

void sceneSpots(CellScene& scene, const CollisionWorld& cw) {
    scene.spots.clear();
    std::vector<float> half;
    for (size_t i = 0; i < scene.placements.size(); ++i) {
        const Placement& p = scene.placements[i];
        if (p.model < 0 || size_t(p.model) >= scene.modelKeys.size() || (p.emits && p.emitRegion)) continue;
        const std::string& key = scene.modelKeys[size_t(p.model)];
        if (key.find("fxlightbeam") == std::string::npos || key.find("vaultwidow") != std::string::npos) continue;
        float length, wide;
        if (!coneOf(scene.models[size_t(p.model)], length, wide)) continue;
        SpotLight s;
        const float scale = std::sqrt(p.m[8] * p.m[8] + p.m[9] * p.m[9] + p.m[10] * p.m[10]);
        if (scale < 1e-4f) continue;
        for (int k = 0; k < 3; ++k) s.pos[k] = p.m[12 + k], s.dir[k] = -p.m[8 + k] / scale;
        length *= scale, wide *= scale;
        // Hasta lo primero que toca. Lo de muy cerca es la propia lámpara
        float from = std::max(8.0f, length * 0.1f);
        s.end = length * 1.5f;
        for (int tries = 0; tries < 3; ++tries) {
            const float o[3] = {s.pos[0] + s.dir[0] * from, s.pos[1] + s.dir[1] * from, s.pos[2] + s.dir[2] * from};
            CollisionWorld::RayHit hit;
            if (!cw.raycast(o, s.dir, length * 3 + 200, hit)) break;
            s.end = from + hit.t;
            if (s.end > length * 0.3f) break;
            from = s.end + 4;
        }
        const float open = std::clamp(std::atan2(wide, length) * 1.15f, 10 * kRad, 58 * kRad);
        if (std::tan(open) * s.end < kMinPool) continue;
        s.radius = std::max(s.end * 1.6f, length * 1.3f);
        s.end += 25;  // lo que tiene de grueso un suelo
        aperture(s, open);
        // El color: el de la LIGH que le pone el juego; si no dice cuál, el de la más cercana
        const PointLight* close = nullptr;
        float best = 400 * 400;
        for (const PointLight& L : scene.lights) {
            const float d[3] = {L.pos[0] - s.pos[0], L.pos[1] - s.pos[1], L.pos[2] - s.pos[2]}, d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (d2 < best) best = d2, close = &L;
        }
        if (!p.emits && !close) continue;
        const float* color = p.emits ? p.emitColor : close->colorG;
        const float top = std::max({color[0], color[1], color[2], 1e-3f});
        const float k = (key.find("beambrt") != std::string::npos ? kStrengthBright : kStrength) * std::min(1.0f, 1 / top);
        for (int c = 0; c < 3; ++c) s.colorG[c] = color[c] * k;
        s.source = int(i);
        if (close && close->flags & kLightVaries) s.pulse = int(close - scene.lights.data());  // si su lámpara parpadea, él también
        // De la misma lámpara: se queda el más abierto
        bool joined = false;
        for (size_t j = 0; j < scene.spots.size() && !joined; ++j) {
            SpotLight& o = scene.spots[j];
            const float d[3] = {o.pos[0] - s.pos[0], o.pos[1] - s.pos[1], o.pos[2] - s.pos[2]};
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kSameLamp * kSameLamp || o.dir[0] * s.dir[0] + o.dir[1] * s.dir[1] + o.dir[2] * s.dir[2] < 0.9f) continue;
            if (open > half[j]) o = s, half[j] = open;
            joined = true;
        }
        if (!joined) scene.spots.push_back(s), half.push_back(open);
    }
}

}  // namespace f3
