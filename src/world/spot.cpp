#include "world/spot.h"

#include <cstring>
#include <map>

#include "world/collision.h"
#include "world/fx.h"
#include "world/light_flicker.h"

namespace f3 {

namespace {

constexpr float kRad = 3.14159265f / 180;
constexpr float kStrength = 0.4f, kStrengthBright = 0.55f;  // de la luz de su lámpara; los "brt" son los haces fuertes del juego
constexpr float kOutside = 2.9f, kOutsideWide = 1.7f;  // fuera, de noche y con todo lo demás a oscuras: más fuerte y más abierto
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
    if (s.spill > 0 || s.cosOut < -1) return true;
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
        if ((s.source < 0 || !scene.placements[size_t(s.source)].hidden) && s.colorG[0] + s.colorG[1] + s.colorG[2] > 0.03f) on.push_back(&s);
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

// Los de los haces. night: dice si una región es de las que alumbran de noche (nullptr: ninguna)
static void beamSpots(CellScene& scene, const CollisionWorld& cw, const std::function<bool(uint32_t, float[3])>& night) {
    std::vector<float> half;
    for (size_t i = 0; i < scene.placements.size(); ++i) {
        const Placement& p = scene.placements[i];
        if (p.model < 0 || size_t(p.model) >= scene.modelKeys.size()) continue;
        const std::string& key = scene.modelKeys[size_t(p.model)];
        if (key.find("fxlightbeam") == std::string::npos || key.find("vaultwidow") != std::string::npos) continue;
        float glow[3];
        const bool region = p.emits && p.emitRegion;
        if (region && (!night || !night(p.emitRegion, glow))) continue;
        float length, wide;
        if (!coneOf(scene.models[size_t(p.model)], length, wide)) continue;
        SpotLight s;
        const float scale = std::sqrt(p.m[8] * p.m[8] + p.m[9] * p.m[9] + p.m[10] * p.m[10]);
        if (scale < 1e-4f) continue;
        for (int k = 0; k < 3; ++k) s.pos[k] = p.m[12 + k], s.dir[k] = -p.m[8 + k] / scale;
        length *= scale, wide *= scale;
        // Hasta lo primero que toca. Lo de muy cerca es la propia lámpara
        float from = std::max(8.0f, length * 0.1f);
        s.end = night ? length * 3 + 200 : length * 1.5f;
        for (int tries = 0; tries < 3; ++tries) {
            const float o[3] = {s.pos[0] + s.dir[0] * from, s.pos[1] + s.dir[1] * from, s.pos[2] + s.dir[2] * from};
            CollisionWorld::RayHit hit;
            if (!cw.raycast(o, s.dir, length * 3 + 200, hit)) break;
            s.end = from + hit.t;
            if (s.end > length * 0.3f) break;
            from = s.end + 4;
        }
        const float open = std::clamp(std::atan2(wide, length) * (night ? kOutsideWide : 1.15f), 10 * kRad, 58 * kRad);
        if (std::tan(open) * s.end < kMinPool) continue;
        s.radius = std::max(s.end * 1.6f, length * 1.3f);
        if (night) s.radius = std::min(s.radius, 3000.0f);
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
        const float* color = region ? glow : p.emits ? p.emitColor : close->colorG;
        const float top = std::max({color[0], color[1], color[2], 1e-3f});
        const float k = (key.find("beambrt") != std::string::npos ? kStrengthBright : kStrength) * std::min(1.0f, 1 / top) * (night ? kOutside : 1.0f);
        for (int c = 0; c < 3; ++c) s.colorG[c] = color[c] * k;
        if (night && s.radius < 1200) s.spill = 0.28f;  // algo de resplandor junto a la lámpara
        s.source = int(i);
        s.region = region ? p.emitRegion : 0;
        if (!night && close && close->flags & kLightVaries) s.pulse = int(close - scene.lights.data());  // si su lámpara parpadea, él también
        // De la misma lámpara: se queda el más abierto
        bool joined = false;
        for (size_t j = 0; j < scene.spots.size() && !joined; ++j) {
            SpotLight& o = scene.spots[j];
            const float d[3] = {o.pos[0] - s.pos[0], o.pos[1] - s.pos[1], o.pos[2] - s.pos[2]};
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kSameLamp * kSameLamp || o.dir[0] * s.dir[0] + o.dir[1] * s.dir[1] + o.dir[2] * s.dir[2] < 0.9f) continue;
            if (open > half[j]) o = s, half[j] = open;
            joined = true;
        }
        if (joined) continue;
        scene.spots.push_back(s), half.push_back(open);
        if (night && s.radius >= 1200) {  // los reflectores: el resplandor, aparte, para que no llegue tan lejos como el haz
            s.cosOut = -2, s.edge = 1, s.end = 1e9f, s.radius = 1000;
            for (float& c : s.colorG) c *= 0.7f;
            scene.spots.push_back(s), half.push_back(0);
        }
    }
}

void sceneSpots(CellScene& scene, const CollisionWorld& cw) {
    scene.spots.clear();
    beamSpots(scene, cw, nullptr);
}

namespace {

float top3(const float c[3]) { return std::max({c[0], c[1], c[2]}); }

}  // namespace

void exteriorSpots(const EsmFile& esm, CellScene& scene, const CollisionWorld& cw, const std::function<float(float, float)>& heightAt) {
    scene.spots.clear();
    // Las regiones «al revés» del juego dan más luz de noche que de día: son las de las lámparas
    RegionLight light;
    struct Night { bool lamps; float dark[3], noon; };
    std::map<uint32_t, Night> known;
    auto night = [&](uint32_t region, float out[3]) {
        auto [it, fresh] = known.try_emplace(region);
        if (fresh) {
            float dark[3] = {0, 0, 0}, noon[3] = {0, 0, 0};
            light.color(esm, region, 0, dark), light.color(esm, region, 12, noon);
            it->second = {top3(dark) > 0.15f && top3(dark) > top3(noon) * 1.5f, {dark[0], dark[1], dark[2]}, top3(noon)};
        }
        std::memcpy(out, it->second.dark, 12);
        return it->second.lamps;
    };
    beamSpots(scene, cw, night);
    // En redondo o en un haz muy abierto: los resplandores y las ventanas
    for (size_t i = 0; i < scene.placements.size(); ++i) {
        const Placement& p = scene.placements[i];
        if (p.model < 0 || size_t(p.model) >= scene.modelKeys.size() || !p.emits) continue;
        const std::string& key = scene.modelKeys[size_t(p.model)];
        const bool glow = key.find("fxglowsimplefill") != std::string::npos, window = key.find("windowlight") != std::string::npos;
        if ((!glow && !window) || key.find("skyline") != std::string::npos) continue;  // «skyline»: la claridad del pueblo visto de lejos
        float color[3];
        std::memcpy(color, p.emitColor, sizeof color);
        if (p.emitRegion && !night(p.emitRegion, color)) continue;
        float wide = 0;
        for (const NifShape& sh : scene.models[size_t(p.model)].shapes)
            for (float v : sh.positions) wide = std::max(wide, std::fabs(v));
        const float scale = std::sqrt(p.m[4] * p.m[4] + p.m[5] * p.m[5] + p.m[6] * p.m[6]);
        if (wide <= 0 || scale < 1e-4f) continue;
        SpotLight s;
        std::memcpy(s.pos, &p.m[12], 12);
        if (window) {  // sale por su -Y, y cae
            for (int k = 0; k < 3; ++k) s.dir[k] = -p.m[4 + k] / scale;
            s.dir[2] -= 0.35f;
            const float l = std::sqrt(s.dir[0] * s.dir[0] + s.dir[1] * s.dir[1] + s.dir[2] * s.dir[2]);
            for (float& v : s.dir) v /= l;
            aperture(s, 62 * kRad);
            s.radius = std::clamp(wide * scale * 4.0f, 150.0f, 500.0f);
        } else {
            s.cosOut = -2, s.edge = 1;
            s.radius = std::clamp(wide * scale * 1.3f, 120.0f, 1100.0f);
        }
        const float k = (window ? 0.8f : 1.0f) / std::max(top3(color), 1.0f);
        for (int c = 0; c < 3; ++c) s.colorG[c] = color[c] * k;
        s.source = int(i), s.region = p.emitRegion;
        // Los resplandores que se tocan son de la misma luz: queda el más grande
        bool joined = false;
        for (SpotLight& o : scene.spots) {
            if (window || o.cosOut >= -1 || joined) continue;
            const float d[3] = {o.pos[0] - s.pos[0], o.pos[1] - s.pos[1], o.pos[2] - s.pos[2]}, near = std::max(o.radius, s.radius) * 0.5f;
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > near * near) continue;
            if (s.radius > o.radius) o = s;
            joined = true;
        }
        if (!joined) scene.spots.push_back(s);
    }
    // Los letreros del saloon de Moriarty y el de la clínica, que en el juego van sin lámpara: un foco delante, un poco por encima
    struct Sign { const char* model; float at[3], off[3], open, reach; };
    static const Sign kSigns[] = {
        {"megatonmoriartyssaloon.nif", {445, -100, 820}, {230, 0, 110}, 52, 620},
        {"megatonmoriartyssaloon.nif", {485, 0, 302}, {120, 0, 80}, 50, 380},
        {"megatonmoriartyssaloongobsign.nif", {496, -190, 320}, {105, 0, 70}, 48, 330},
        {"pfallssignclinic01.nif", {0, -2, 0}, {0, -70, 45}, 50, 190},
    };
    for (size_t i = 0; i < scene.placements.size(); ++i) {
        const Placement& p = scene.placements[i];
        if (p.model < 0 || size_t(p.model) >= scene.modelKeys.size()) continue;
        const std::string& key = scene.modelKeys[size_t(p.model)];
        for (const Sign& sign : kSigns) {
            if (key.size() < std::strlen(sign.model) || key.compare(key.size() - std::strlen(sign.model), std::string::npos, sign.model) != 0) continue;
            SpotLight s;
            const float l = std::sqrt(sign.off[0] * sign.off[0] + sign.off[1] * sign.off[1] + sign.off[2] * sign.off[2]);
            const float scale = std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]);
            for (int k = 0; k < 3; ++k) {
                s.pos[k] = p.m[12 + k], s.dir[k] = 0;
                for (int c = 0; c < 3; ++c) s.pos[k] += p.m[c * 4 + k] * (sign.at[c] + sign.off[c]), s.dir[k] -= p.m[c * 4 + k] * sign.off[c] / (l * scale);
            }
            aperture(s, sign.open * kRad);
            s.radius = sign.reach * scale;
            const float warm[3] = {1.25f, 1.05f, 0.62f};
            std::memcpy(s.colorG, warm, sizeof warm);
            s.source = int(i);
            for (const Placement& o : scene.placements)  // a la hora de las lámparas de al lado
                if (float c[3]; o.emits && o.emitRegion && night(o.emitRegion, c)) { s.region = o.emitRegion; break; }
            scene.spots.push_back(s);
        }
    }
    for (SpotLight& s : scene.spots) {
        s.outside = true;
        std::memcpy(s.tint, s.colorG, sizeof s.tint);
        float c[3];
        if (s.region && night(s.region, c)) s.peak = top3(c), s.noon = known[s.region].noon;
        const float reach = std::min(s.end, s.radius * 0.6f);
        const float at[2] = {s.pos[0] + s.dir[0] * reach, s.pos[1] + s.dir[1] * reach};
        s.ground = s.pos[2] + s.dir[2] * reach - heightAt(at[0], at[1]) < 120 || (s.cosOut < -1 && s.pos[2] - heightAt(s.pos[0], s.pos[1]) < s.radius);
    }
}

void exteriorSpotsAt(CellScene& scene, float hour, const std::function<void(uint32_t, float[3])>& region) {
    for (SpotLight& s : scene.spots) {
        if (!s.outside) continue;
        float level = std::clamp(std::max(6.5f - hour, hour - 18.5f), 0.0f, 1.0f);
        if (s.region && region) {
            float c[3] = {0, 0, 0};
            region(s.region, c);
            level = std::clamp((top3(c) - s.noon) / (s.peak - s.noon) * 1.1f - 0.05f, 0.0f, 1.0f);
        }
        for (int k = 0; k < 3; ++k) s.colorG[k] = s.tint[k] * level;
    }
}

}  // namespace f3
