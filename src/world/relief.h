// Modo Quality: relieve y brillo de las superficies, con los mapas "_n.dds" del juego. La misma fórmula está en los shaders de
// las gafas (android/relief_gl.h): si se cambia aquí, hay que cambiarla allí.
//
// El mapa dice, en cada punto, hacia dónde se inclina la superficie (rgb) y cuánto brilla (alfa). La inclinación va respecto a
// la textura, así que hacen falta las tangentes del modelo. El juego suma un brillo por luz; aquí, uno solo, el de todas las
// luces juntas según lo que pesa cada una: con ocho luces el del juego no cabe en las gafas.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "data/dds.h"
#include "data/nif.h"
#include "world/lighting.h"
#include "world/spot.h"

namespace f3 {

// La gráfica lee bloques DXT tal cual: los relieves se quedan comprimidos, que son cuatro veces menos memoria. Se pone al arrancar
inline bool reliefBlocks = false;

// Descomprime una textura de una escena. Los relieves, marcados para subirse sin gamma. false: no se entiende
inline bool decodeSceneTexture(const std::string& path, const std::vector<uint8_t>& bytes, Image& out, int maxSize) {
    const bool relief = isReliefPath(path);
    const bool ok = (relief && reliefBlocks && ddsBlocks(bytes.data(), bytes.size(), out, maxSize)) ||
                    decodeDds(bytes.data(), bytes.size(), out, maxSize);
    out.linear = relief;
    return ok;
}

constexpr float kShine = 0.8f;               // cuánto del brillo del juego
constexpr float kReliefFar = 3500.0f;        // unidades (50 m): más allá no se nota y no se pinta
constexpr float kReliefFade = 1000.0f;       // y en las últimas se va apagando
inline float reliefAmount(float dist) { return std::clamp((kReliefFar - dist) / kReliefFade, 0.0f, 1.0f); }

// Un punto con relieve. map: el del mapa, de 0 a 1. amount: reliefAmount
struct ReliefPoint {
    float n[3];        // la normal lisa, normalizada
    float bump[3];     // la del relieve
    float shine = 0;   // alfa del mapa por lo que se ve
    ReliefPoint(const float normal[3], const float tangent[3], float side, const float map[4], float amount) {
        std::copy(normal, normal + 3, n);
        float t[3];
        const float along = n[0] * tangent[0] + n[1] * tangent[1] + n[2] * tangent[2];
        for (int k = 0; k < 3; ++k) t[k] = tangent[k] - n[k] * along;
        const float tl = 1 / std::sqrt(std::max(t[0] * t[0] + t[1] * t[1] + t[2] * t[2], 1e-4f));
        for (float& v : t) v *= tl;
        const float s = side < 0 ? -1.0f : 1.0f;
        const float b[3] = {(n[1] * t[2] - n[2] * t[1]) * s, (n[2] * t[0] - n[0] * t[2]) * s, (n[0] * t[1] - n[1] * t[0]) * s};
        const float x = (map[0] * 2 - 1) * amount, y = (map[1] * 2 - 1) * amount, z = std::max(map[2] * 2 - 1, 0.1f);
        float len = 0;
        for (int k = 0; k < 3; ++k) bump[k] = t[k] * x + b[k] * y + n[k] * z, len += bump[k] * bump[k];
        len = std::sqrt(len) + 1e-6f;
        for (float& v : bump) v /= len;
        shine = map[3] * amount;
    }
};

// Las luces de un punto, para su brillo: de dónde vienen y de qué color, según lo que pesa cada una
struct ShineSum {
    float dir[3] = {0, 0, 0}, color[3] = {0, 0, 0}, weight = 0;
    void add(const float n[3], const float l[3], const float c[3], float att) {
        const float facing = std::clamp((n[0] * l[0] + n[1] * l[1] + n[2] * l[2]) * 4, 0.0f, 1.0f) * att;  // no en las caras de atrás
        const float w = (c[0] + c[1] + c[2]) * facing;
        for (int k = 0; k < 3; ++k) dir[k] += l[k] * w, color[k] += c[k] * facing;
        weight += w;
    }
    // Lo que brilla, en gamma. toEye: normalizado
    void shine(const ReliefPoint& p, const float toEye[3], float gloss, float out[3]) const {
        out[0] = out[1] = out[2] = 0;
        const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len < 1e-3f || gloss <= 0) return;
        float h[3], hl = 0, nh = 0;
        for (int k = 0; k < 3; ++k) h[k] = dir[k] / len + toEye[k], hl += h[k] * h[k];
        hl = std::sqrt(hl) + 1e-3f;
        for (int k = 0; k < 3; ++k) nh += p.bump[k] * h[k] / hl;
        const float s = std::pow(std::max(nh, 0.0f), gloss) * p.shine * kShine * len / weight;
        for (int k = 0; k < 3; ++k) out[k] = std::min(color[k] * s, 1.0f);
    }
};
// Suma el brillo (en gamma, como el juego) a un color lineal: (√c + s)², que es casi la gamma
inline float addShine(float linear, float s) { return linear + s * (s + 2 * std::sqrt(std::max(linear, 0.0f))); }

// Interiores: pixelLight con relieve. shine: lo que hay que sumar con addShine
inline void reliefLight(const CellScene& sc, const Placement& p, const float world[3], const ReliefPoint& r, const float toEye[3], float gloss,
                        const float emissive[3], float out[3], float shine[3], float gain = 1, const SpotLight* const* spots = nullptr, int spotCount = 0) {
    ShineSum sum;
    const float nd = std::max(r.bump[0] * sc.directionalDir[0] + r.bump[1] * sc.directionalDir[1] + r.bump[2] * sc.directionalDir[2], 0.0f);
    for (int k = 0; k < 3; ++k) out[k] = sc.ambientG[k] + sc.directionalG[k] * nd + emissive[k];
    sum.add(r.n, sc.directionalDir, sc.directionalG, 1);
    for (int i = 0; i < p.lightCount; ++i) {
        const PointLight& L = sc.lights[size_t(p.lights[i])];
        float d[3] = {L.pos[0] - world[0], L.pos[1] - world[1], L.pos[2] - world[2]};
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], att = 1.0f - d2 / (L.radius * L.radius);
        if (att <= 0) continue;
        const float inv = 1.0f / (std::sqrt(d2) + 1e-4f);
        for (float& v : d) v *= inv;
        const float nl = std::max(r.bump[0] * d[0] + r.bump[1] * d[1] + r.bump[2] * d[2], 0.0f);
        for (int k = 0; k < 3; ++k) out[k] += L.colorG[k] * att * nl;
        sum.add(r.n, d, L.colorG, att);
    }
    for (int i = 0; i < spotCount; ++i) {
        const SpotLight& s = *spots[i];
        const float d[3] = {s.pos[0] - world[0], s.pos[1] - world[1], s.pos[2] - world[2]};
        float l[3];
        const float level = spotLevel(s, d, l);
        if (level <= 0) continue;
        const float nl = std::max(r.bump[0] * l[0] + r.bump[1] * l[1] + r.bump[2] * l[2], 0.0f);
        for (int k = 0; k < 3; ++k) out[k] += s.colorG[k] * level * nl;
        sum.add(r.n, l, s.colorG, level);
    }
    const float g = gain == 1 ? 1.0f : std::pow(gain, 1.0f / 2.2f);
    for (int k = 0; k < 3; ++k) out[k] = std::pow(lightShoulder(out[k] * g), 2.2f);
    sum.shine(r, toEye, gloss, shine);
    for (int k = 0; k < 3; ++k) shine[k] = std::min(shine[k] * g, 1.0f);
}

}  // namespace f3
