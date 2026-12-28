// Agua que se ve (ríos y charcos): cómo es según su WATR, su malla con la profundidad en cada vértice y la fórmula
// con la que se pinta. No depende de OpenGL: lo usan las gafas y la vista previa del PC.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "data/dds.h"
#include "world/skyline.h"
#include "world/weather.h"

namespace f3 {

class EsmFile;
struct ExteriorCell;
struct NifShape;
// Forma de agua de un modelo (WaterShaderProperty): no se pinta como un objeto, sino con su WaterSurface
bool isWaterShape(const NifShape& s);

// Aspecto de un tipo de agua (WATR: DNAM, o DATA en los antiguos). Colores en gamma, como en los datos.
struct WaterLook {
    std::string noise;               // NNAM: alturas de las olas, una capa por canal
    float sunPower = 100;            // dureza del brillo del sol
    float reflectivity = 0.5f;       // cuánto del reflejo es el cielo y cuánto el color de reflejo
    float fresnel = 0.1f;            // reflejo mínimo, mirando de frente
    float fogNear = 0, fogFar = 100; // unidades de agua hasta empezar a taparse y hasta taparse del todo
    float shallow[3] = {}, deep[3] = {}, reflection[3] = {};
    float edgeStart = 0, edgeEnd = 0;  // orilla: fracción de fogFar en la que aparece el reflejo
    float noiseScale = 1;            // altura de las olas
    float uvScale = 500;             // unidades que ocupa la textura de olas
    float windDir[3] = {}, windSpeed[3] = {}, amplitude[3] = {0.5f, 0.5f, 0.25f};
    int layer[2] = {0, 1};           // las dos capas de más amplitud (las que se pintan; la otra apenas se nota)
};
const WaterLook& waterLook(const EsmFile& esm, uint32_t watr);

// El WATR no dice en qué unidad va la velocidad del viento. Es un desplazamiento de textura, pero tomado como
// texturas por segundo un charco correría a 3,4 m/s. ESTIMADO: una décima parte (0,34 m/s en el charco).
constexpr float kWaterWind = 0.1f;
// Las olas se alisan con la distancia, hasta quedar plana aquí
constexpr float kWaterFlatDistance = 4096.0f;
// Desplazamiento de la capa pintada i (0 o 1) a los t segundos, entre 0 y 1
void waterScroll(const WaterLook& w, int i, double t, float out[2]);
// El oleaje ancho: la primera capa otra vez, kWaterSwell veces más grande, girada y sin alisarse hasta cuatro veces más
// lejos. Sin él el agua de lejos es un espejo liso y de cerca se nota que la textura se repite
constexpr float kWaterSwell = 0.17f, kWaterSwellTall = 0.55f;
void waterSwell(const WaterLook& w, double t, float out[2]);
// Dónde cae en esa textura el punto (x, y) del mundo, sin el desplazamiento
inline void waterSwellUv(const WaterLook& w, float x, float y, float out[2]) {
    out[0] = (x * 0.8f - y * 0.6f) / w.uvScale * kWaterSwell;
    out[1] = (x * 0.6f + y * 0.8f) / w.uvScale * kWaterSwell;
}
// Destellos: donde las dos capas se inclinan a la vez hacia la luz (la idea del mar de los juegos de GameCube: dos capas que
// se cruzan y solo brilla lo que coincide). Cuánto suman, del sol y del cielo
constexpr float kWaterGlintSun = 0.10f, kWaterGlintSky = 0.22f;

// Pendiente de las dos capas de olas, lista para subir: RG = la primera, BA = la segunda; valor = (px - 128) / 127 ·
// range. Promediar pendientes en los mips es correcto (de lejos el agua se alisa sola).
struct WaterWaves {
    int size[2] = {0, 0};
    float range = 1;
    std::vector<uint8_t> rgba;
};
bool waterWaves(const Image& noise, const WaterLook& w, WaterWaves& out);

// Una superficie de agua en coordenadas del mundo
struct WaterSurface {
    const WaterLook* look = nullptr;
    int placement = -1;           // la colocación de la que sale, o -1 (el plano de la celda)
    float center[3] = {0, 0, 0};
    float radius = 0;
    std::vector<float> vertices;  // x, y, z, profundidad (negativa bajo tierra: la orilla cae en el 0 exacto)
    std::vector<uint32_t> indices;
};
// Las de una celda exterior: el plano de la celda y los modelos con WaterShaderProperty
void buildWater(const EsmFile& esm, ExteriorCell& cell);

// Color del cielo a unas pocas alturas, para el reflejo (skyColorAt sin repetirlo por píxel)
constexpr int kWaterSky = 5;
constexpr float kWaterSkyZ[kWaterSky] = {0.0f, 0.1f, 0.25f, 0.5f, 1.0f};
inline void waterSky(const SkyState& s, float out[kWaterSky][3]) {
    for (int i = 0; i < kWaterSky; ++i) {
        const float z = kWaterSkyZ[i], d[3] = {std::sqrt(1 - z * z), 0, z};
        skyColorAt(s, d, out[i]);
    }
}

// La fórmula del agua, la misma que el shader kWaterFs de android/exterior_gl.cpp (si se cambia aquí, también allí).
// slope: pendiente de cada capa de olas (dos y dos) y del oleaje ancho; bank: lo que se ve en el agua por el rumbo del
// reflejo (nullptr: solo cielo, como hasta la 2.2.4, sin oleaje ancho ni destellos); toEye: del agua al ojo, sin normalizar. Da el color ya multiplicado por
// su opacidad (lineal, con niebla y sin tinte) y cuánto se ve de lo que hay detrás (through).
inline void shadeWater(const WaterLook& w, const SkyState& s, const float sky[kWaterSky][3], const float slope[6],
                       float range, float depth, const float toEye[3], const Skyline* bank, float rgb[3], float& through) {
    auto sat = [](float v) { return std::min(1.0f, std::max(0.0f, v)); };
    const float dist = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]) + 1e-4f;
    const float v[3] = {toEye[0] / dist, toEye[1] / dist, std::fabs(toEye[2] / dist)};
    const float flat = 1 - sat(dist / kWaterFlatDistance);
    const float path = std::max(depth, 0.0f) / std::max(v[2], 0.25f);  // agua que atraviesa la mirada
    const float murk = sat((path - w.fogNear) / std::max(w.fogFar - w.fogNear, 1e-3f));
    const float edge = sat((path / std::max(w.fogFar, 1e-3f) - w.edgeStart) / std::max(w.edgeEnd - w.edgeStart, 1e-3f));
    // La normal de la ola se suma a la vertical (como en el juego): por muy alta que sea la ola, inclina 45° como
    // mucho, y en la orilla el agua queda plana
    const float swell = bank ? kWaterSwellTall * (1 - sat(dist / (4 * kWaterFlatDistance))) : 0.0f;
    const float sx = (slope[0] + slope[2]) * flat + slope[4] * swell, sy = (slope[1] + slope[3]) * flat + slope[5] * swell;
    const float sl = edge / std::sqrt(sx * sx + sy * sy + 1);
    float n[3] = {-sx * sl, -sy * sl, sl + 1};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (float& c : n) c /= nl;
    const float nv = n[0] * v[0] + n[1] * v[1] + n[2] * v[2];
    const float g = 1 - sat(nv);
    const float f = (w.fresnel + (1 - w.fresnel) * g * g * g * g * g) * edge;
    float r[3];
    for (int k = 0; k < 3; ++k) r[k] = 2 * nv * n[k] - v[k];
    const float rz = sat(r[2]);
    int i = 0;
    while (i + 2 < kWaterSky && kWaterSkyZ[i + 1] < rz) ++i;
    const float t = sat((rz - kWaterSkyZ[i]) / (kWaterSkyZ[i + 1] - kWaterSkyZ[i]));
    float light[3], up[3], bankLit[3];
    skyVertexLight(s, n, light);
    for (int k = 0; k < 3; ++k) up[k] = sky[i][k] + (sky[i + 1][k] - sky[i][k]) * t;
    float glint = 0;
    if (bank) {
        const float flatLen = std::sqrt(r[0] * r[0] + r[1] * r[1]) + 1e-4f, rt = std::max(r[2], 0.0f) / flatLen;
        const Skyline::Dir b = bank->at(r[0], r[1]);
        const float away = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1]);
        auto smooth = [&](float lo, float hi, float x) { const float q = sat((x - lo) / (hi - lo)); return q * q * (3 - 2 * q); };
        const float in = (1 - smooth(b.tan - 0.08f, b.tan + 0.08f, rt)) * sat((b.dist * 1.1f - away) / (b.dist * 0.2f));
        bankLight(s, bankLit);
        const float shade = 0.7f + 0.3f * sat(rt / std::max(b.tan, 0.01f));  // más oscuro al pie, donde toca el agua
        for (int k = 0; k < 3; ++k) {
            const float own = (kBankGround[k] + (kBankObject[k] - kBankGround[k]) * b.object) * bankLit[k] * shade;
            up[k] += (own + (s.fogColor[k] - own) * b.fog - up[k]) * in;
        }
        const float a = sat((slope[0] * s.sunPos[0] + slope[1] * s.sunPos[1]) * -2.6f / range);
        const float c = sat((slope[2] * s.sunPos[0] + slope[3] * s.sunPos[1]) * -2.6f / range);
        glint = smooth(0.10f, 0.35f, a * c) * edge * flat;
    }
    const float rs = sat(r[0] * s.sunPos[0] + r[1] * s.sunPos[1] + r[2] * s.sunPos[2]);
    const float sun = std::pow(std::max(rs, 1e-4f), w.sunPower) * s.sunVisible * edge;
    const float fog = skyFog(s, dist);
    through = (1 - murk) * (1 - f);
    for (int k = 0; k < 3; ++k) {
        const float body = std::pow(w.shallow[k] + (w.deep[k] - w.shallow[k]) * murk, 2.2f) * light[k];
        const float tint = std::pow(w.reflection[k], 2.2f) * light[k];
        const float mirror = tint + (up[k] - tint) * w.reflectivity;
        const float c = body * murk * (1 - f) + mirror * f + s.sunColor[k] * sun +
                        (s.sunColor[k] * s.sunVisible * kWaterGlintSun + sky[1][k] * kWaterGlintSky) * glint;
        rgb[k] = c * (1 - fog) + s.fogColor[k] * fog * (1 - through);  // lo de detrás ya trae su niebla
    }
}

}  // namespace f3
