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
// Y los colores también (con su gamma): el exterior ya lo hacía. Una de 1024 ocupa menos que una de 512 descomprimida
inline bool colorBlocks = false;

// Descomprime una textura de una escena. Los relieves, marcados para subirse sin gamma. false: no se entiende
inline bool decodeSceneTexture(const std::string& path, const std::vector<uint8_t>& bytes, Image& out, int maxSize) {
    const bool relief = isReliefPath(path);
    // Un color sin sus niveles pequeños parpadearía de lejos: ese se descomprime, y los niveles los hace la gráfica
    const bool ok = ((relief ? reliefBlocks : colorBlocks) && ddsBlocks(bytes.data(), bytes.size(), out, maxSize) &&
                     (relief || out.mipSizes.size() > 2)) ||
                    decodeDds(bytes.data(), bytes.size(), out, maxSize);
    out.linear = relief;
    // Sin alfa no dice dónde brilla: sale todo a 1 y los escombros, el hormigón o la madera parecían de metal
    if (relief && ok && (out.noAlpha = !ddsHasAlpha(bytes.data(), bytes.size())))
        for (size_t i = 3; i < out.rgba.size(); i += 4) out.rgba[i] = 0;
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
    // fine: el grano (detailImage), ya con su fuerza
    ReliefPoint(const float normal[3], const float tangent[3], float side, const float map[4], float amount, const float* fine = nullptr) {
        std::copy(normal, normal + 3, n);
        float t[3];
        const float along = n[0] * tangent[0] + n[1] * tangent[1] + n[2] * tangent[2];
        for (int k = 0; k < 3; ++k) t[k] = tangent[k] - n[k] * along;
        const float tl = 1 / std::sqrt(std::max(t[0] * t[0] + t[1] * t[1] + t[2] * t[2], 1e-4f));
        for (float& v : t) v *= tl;
        const float s = side < 0 ? -1.0f : 1.0f;
        const float b[3] = {(n[1] * t[2] - n[2] * t[1]) * s, (n[2] * t[0] - n[0] * t[2]) * s, (n[0] * t[1] - n[1] * t[0]) * s};
        const float x = (map[0] * 2 - 1) * amount + (fine ? fine[1] : 0), y = (map[1] * 2 - 1) * amount + (fine ? fine[2] : 0), z = std::max(map[2] * 2 - 1, 0.1f);
        float len = 0;
        for (int k = 0; k < 3; ++k) bump[k] = t[k] * x + b[k] * y + n[k] * z, len += bump[k] * bump[k];
        len = std::sqrt(len) + 1e-6f;
        for (float& v : bump) v /= len;
        shine = map[3] * amount;
    }
};

// Grano fino para lo que se mira de cerca: las texturas del juego, casi todas de 256, a un palmo son una mancha. Una textura
// hecha aquí, sin nada del juego, que se repite sobre la suya y al alejarse desaparece sola (su media es neutra).
// r: más claro o más oscuro; g y b: hacia dónde se inclina
constexpr float kDetailFar = 420.0f;      // unidades (6 m)
constexpr float kDetailTexels = 40.0f;    // cada cuántos puntos del relieve se repite
constexpr float kDetailColor = 0.5f, kDetailSlope = 0.17f;
inline float detailAmount(float dist) { return std::clamp((kDetailFar - dist) / kDetailFar * 2, 0.0f, 1.0f); }
inline Image detailImage() {
    constexpr int n = 128;
    auto dice = [](uint32_t x, uint32_t y, uint32_t s) {
        uint32_t h = x * 374761393u + y * 668265263u + s * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return float((h ^ (h >> 16)) & 0xffff) / 65535.0f - 0.5f;
    };
    std::vector<float> high(size_t(n) * n);
    const struct { int cells; float much; } kOctaves[] = {{10, 0.45f}, {24, 0.8f}, {52, 0.9f}, {128, 0.45f}};
    float mean = 0, spread = 0;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            float v = 0;
            for (const auto& o : kOctaves) {
                const float fx = float(x) * float(o.cells) / n, fy = float(y) * float(o.cells) / n;
                const int ix = int(fx), iy = int(fy);
                const float ax = fx - float(ix), ay = fy - float(iy), sx = ax * ax * (3 - 2 * ax), sy = ay * ay * (3 - 2 * ay);
                auto at = [&](int i, int j) { return dice(uint32_t((ix + i) % o.cells), uint32_t((iy + j) % o.cells), uint32_t(o.cells)); };
                v += o.much * ((at(0, 0) * (1 - sx) + at(1, 0) * sx) * (1 - sy) + (at(0, 1) * (1 - sx) + at(1, 1) * sx) * sy);
            }
            high[size_t(y) * n + size_t(x)] = v, mean += v / (n * n);
        }
    for (float& v : high) v -= mean, spread += v * v / (n * n);
    spread = std::sqrt(spread);
    Image im;
    im.width = im.height = n, im.linear = true;
    im.rgba.assign(size_t(n) * n * 4, 255);
    auto put = [](float v) { return uint8_t(std::lround(std::clamp(v * 0.5f + 0.5f, 0.0f, 1.0f) * 255)); };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            auto h = [&](int i, int j) { return high[size_t((y + j + n) % n) * n + size_t((x + i + n) % n)] / spread; };
            uint8_t* o = &im.rgba[(size_t(y) * n + size_t(x)) * 4];
            o[0] = put(h(0, 0) * 0.36f), o[1] = put((h(-1, 0) - h(1, 0)) * 0.4f), o[2] = put((h(0, -1) - h(0, 1)) * 0.4f);
        }
    return im;
}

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

// Cuánto de metal pelado tiene un punto, por su color (lineal): el gris brilla entero y el óxido y la pintura, casi nada. Lo claro,
// más que lo oscuro, que así el rayado de la textura sale en el reflejo como en la Magnum
constexpr float kSteelRust = 2.2f, kSteelLight = 2.6f;
// Y de color propio, menos: el metal se ve por lo que refleja
constexpr float kSteelDim = 2.0f, kSatinDim = 0.45f;
// Lo que refleja: casi todo oscuro, con una franja clara y estrecha por encima del horizonte y otra floja por debajo, en gris. La Magnum lleva esos degradados pintados
// en su textura; con el cubo del juego (casi negro y verdoso), un robot o una puerta quedaban planos. up: cuánto mira arriba el reflejo
inline float steelSky(float up, bool satin = false) {
    auto step = [](float a, float b, float x) { x = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return x * x * (3 - 2 * x); };
    if (satin) return 0.26f + 0.85f * step(-0.15f, 0.5f, up) * (1 - 0.45f * step(0.6f, 0.95f, up));  // del suelo al cielo, sin cortes
    return 0.02f + 1.6f * step(0.2f, 0.45f, up) * (1 - 0.88f * step(0.48f, 0.75f, up)) + 0.18f * step(0.1f, 0.4f, -up) * (1 - 0.8f * step(0.4f, 0.8f, -up));
}
inline float steelBare(const float c[3]) {
    const float r = std::sqrt(std::max(c[0], 0.0f)), g = std::sqrt(std::max(c[1], 0.0f)), b = std::sqrt(std::max(c[2], 0.0f));
    const float hi = std::max({r, g, b, 0.02f}), lo = std::min({r, g, b});
    return std::clamp(1.3f - (hi - lo) / hi * kSteelRust, 0.1f, 1.0f) * std::min(hi * kSteelLight, 1.6f);
}

// El reflejo del entorno de los metales y los cristales: un cubo del juego con un entorno cualquiera, no el de verdad.
// lit: la luz que le llega (lineal), que a oscuras no puede brillar. mask: cuánto refleja ese punto. Se suma con addShine
constexpr float kMirror = 1.5f;       // cuánto del reflejo del juego: el suyo, con sus máscaras, casi no se nota en las gafas
constexpr float kMirrorLight = 1.6f;  // con qué poca luz refleja ya entero
// El reflejo se suma a lo pintado: donde la máscara llega a 1 (el metal pelado de las alas y la hélice de Megatón) tapaba la
// textura y parecía tener luz propia. Cuanto más fuerte, más se frena: lo flojo queda casi igual y nada pasa de scale / kMirrorSoft
constexpr float kMirrorSoft = 2.5f;
struct Cube { Image face[6]; };
inline void cubeAt(const Cube& c, const float d[3], float out[3]) {
    const float ax = std::fabs(d[0]), ay = std::fabs(d[1]), az = std::fabs(d[2]);
    const int f = ax >= ay && ax >= az ? (d[0] > 0 ? 0 : 1) : ay >= az ? (d[1] > 0 ? 2 : 3) : (d[2] > 0 ? 4 : 5);
    const float m = std::max({ax, ay, az, 1e-6f});
    const float u = f == 0 ? -d[2] : f == 1 ? d[2] : f == 5 ? -d[0] : d[0], v = f == 2 ? d[2] : f == 3 ? -d[2] : -d[1];
    const Image& im = c.face[f];
    const float x = (u / m + 1) * 0.5f * float(im.width) - 0.5f, y = (v / m + 1) * 0.5f * float(im.height) - 0.5f;
    out[0] = out[1] = out[2] = 0;
    for (int j = 0; j < 4; ++j) {
        const float fx = std::floor(x), fy = std::floor(y), k = (j & 1 ? x - fx : 1 - x + fx) * (j >> 1 ? y - fy : 1 - y + fy);
        const int px = std::clamp(int(fx) + (j & 1), 0, im.width - 1), py = std::clamp(int(fy) + (j >> 1), 0, im.height - 1);
        for (int q = 0; q < 3; ++q) out[q] += k * float(im.rgba[size_t(py * im.width + px) * 4 + size_t(q)]) / 255.0f;
    }
}
inline void mirrorLight(const Cube& c, const float bump[3], const float toEye[3], float mask, float scale, const float lit[3], float out[3], bool steel = false, bool satin = false) {
    const float along = 2 * (bump[0] * toEye[0] + bump[1] * toEye[1] + bump[2] * toEye[2]);
    const float d[3] = {bump[0] * along - toEye[0], bump[1] * along - toEye[1], bump[2] * along - toEye[2]};
    if (steel) out[0] = out[1] = out[2] = steelSky(d[2], satin);
    else cubeAt(c, d, out);
    for (int k = 0; k < 3; ++k) out[k] *= mask * kMirror * std::min(kMirrorLight * std::sqrt(std::max(lit[k], 0.0f)), 1.0f), out[k] = std::min(out[k] * scale / (1 + out[k] * kMirrorSoft), 1.0f);
}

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
