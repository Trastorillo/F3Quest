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
class CollisionWorld;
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
// El tipo de un agua colocada: el agua colocable (PWAT) lo dice en el DNAM, detrás de los indicadores; lo demás, el de la celda
uint32_t placedWater(const EsmFile& esm, uint32_t base, uint32_t cell);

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
// Desde el aire: a esta altura sobre el agua empieza a cambiar, y a esta otra ya ha cambiado del todo (21 y 64 m). Las olas de cerca no
// se distinguen y el agua quedaba lisa, así que se ve un oleaje más, muy ancho, que no se alisa. Y el reflejo de las orillas, que está
// pensado para mirar a ras de agua, se quita
constexpr float kHighFrom = 1500, kHighTo = 4500, kHighTall = 0.45f;
constexpr float kHighSize[2] = {0.23f, 0.41f};  // tamaño de sus dos capas, por el del oleaje ancho
inline float waterHigh(float above) {
    const float t = std::min(1.0f, std::max(0.0f, (above - kHighFrom) / (kHighTo - kHighFrom)));
    return t * t * (3 - 2 * t);
}
// Desplazamiento de esas dos capas a los t segundos, entre 0 y 1
void waterHighScroll(const WaterLook& w, double t, float out[4]);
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

// Desde la 2.3 las olas no salen de la textura del juego, que es pequeña y de cerca se ve borrosa, sino de una hecha aquí:
// muchas ondas de cresta afilada que casan en los bordes, dos dibujos (RG y BA). Una sola para todas las aguas; cada una pone
// su altura (waterSteepness), su tamaño (uvScale) y su viento. Se hace una vez (la primera, en el hilo de carga)
const WaterWaves& waterPattern();
// Lo que multiplica a la pendiente de waterPattern
inline float waterSteepness(const WaterLook& w) {
    const float a = (w.amplitude[w.layer[0]] + w.amplitude[w.layer[1]]) * w.noiseScale;
    return std::min(0.26f, std::max(0.05f, a * 0.015f));
}
// Dónde cae el punto (x, y) en la capa i: la segunda va girada y algo más pequeña, para que no se vea repetir
inline void waterLayerUv(const WaterLook& w, int i, float x, float y, float out[2]) {
    const float s = 1 / w.uvScale;
    if (i == 0) out[0] = x * s, out[1] = y * s;
    else out[0] = (x * 0.88f + y * 0.475f) * s * 1.37f, out[1] = (y * 0.88f - x * 0.475f) * s * 1.37f;
}

// Ondulación de verdad: la superficie sube y baja (la malla tiene un vértice cada 128 unidades, 1,8 m). Tres ondas: rumbo,
// largo, alto y velocidad. En la orilla (poca profundidad) y de lejos se queda quieta
constexpr int kHeaves = 3;
struct Heave { float dir, length, tall, speed; };
constexpr Heave kHeave[kHeaves] = {{0.5f, 1300, 4.5f, 95}, {1.9f, 760, 2.8f, 72}, {-0.6f, 540, 1.9f, 60}};
constexpr float kHeaveDepth = 160, kHeaveFar = 7000, kHeaveShade = 2.0f;  // shade: cuánto se nota en el reflejo
// (x, y) de la onda i por unidad, y su fase a los t segundos, entre 0 y 2 pi
inline void waterHeave(int i, double t, float out[3]) {
    const double k = 6.283185307179586 / double(kHeave[i].length), p = t * double(kHeave[i].speed) * k;
    out[0] = float(std::cos(double(kHeave[i].dir)) * k), out[1] = float(std::sin(double(kHeave[i].dir)) * k);
    out[2] = float(std::fmod(p, 6.283185307179586));
}
// Cuánto sube la superficie en un punto, y su pendiente. away: distancia al ojo
inline float waterRise(const float waves[kHeaves][3], float x, float y, float depth, float away, float slope[2]) {
    auto sat = [](float v) { return std::min(1.0f, std::max(0.0f, v)); };
    const float k = sat(depth / kHeaveDepth) * (1 - sat(away / kHeaveFar));
    float z = 0;
    slope[0] = slope[1] = 0;
    for (int i = 0; i < kHeaves; ++i) {
        const float a = waves[i][0] * x + waves[i][1] * y - waves[i][2], c = std::cos(a) * kHeave[i].tall * k;
        z += std::sin(a) * kHeave[i].tall * k;
        slope[0] += waves[i][0] * c, slope[1] += waves[i][1] * c;
    }
    return z;
}

// Una superficie de agua en coordenadas del mundo
struct WaterSurface {
    const WaterLook* look = nullptr;
    int placement = -1;           // la colocación de la que sale, o -1 (el plano de la celda)
    float center[3] = {0, 0, 0};
    float radius = 0;
    std::vector<float> vertices;  // x, y, z, profundidad (negativa bajo tierra: la orilla cae en el 0 exacto)
    std::vector<uint32_t> indices;
    // Solo dentro. Las luces de la celda que le llegan
    int lights[kMaxLightsPerObject] = {}, lightCount = 0;
    // Turbia: a un palmo ya no se ve el fondo. Escribe profundidad y tapa lo que se pinta después (vapor, personajes, piernas); en la
    // clara, eso tiene que verse a través
    bool murky = false;
    // De un bloque lejano (buildFarWater): su forma la trae el propio bloque. Sin fondo debajo: tapa del todo, y no se pinta donde ya
    // están las celdas de verdad
    bool far = false;
};
// Las de una celda exterior: el plano de la celda y los modelos con WaterShaderProperty
void buildWater(const EsmFile& esm, ExteriorCell& cell);
// La de un bloque de terreno lejano: las formas sin textura del modelo. Sin ella el río se cortaba a cuatro celdas del jugador, y desde
// el Vertibird se veía el hueco
void buildFarWater(const std::vector<NifShape>& shapes, const WaterLook& look, ExteriorCell& block);
// Las de una celda interior, en el hilo de carga: las colocadas (PWAT) y el plano de la celda (XCLW), que casi ninguna tiene. La
// profundidad se mira cada 64 unidades o más, con el suelo que haya debajo. Del plano, solo los trozos con suelo debajo
void buildIndoorWater(const EsmFile& esm, const CellScene& scene, const CollisionWorld& ground, std::vector<WaterSurface>& out);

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
// slope: pendiente de cada capa de olas (dos y dos), del oleaje ancho, de la ondulación y de lo que se ve desde el aire; bank: lo que se ve en el agua por el rumbo del
// reflejo (nullptr: solo cielo, como hasta la 2.2.4, sin oleaje ancho ni destellos); toEye: del agua al ojo, sin normalizar. Da el color ya multiplicado por
// su opacidad (lineal, con niebla y sin tinte) y cuánto se ve de lo que hay detrás (through).
inline void shadeWater(const WaterLook& w, const SkyState& s, const float sky[kWaterSky][3], const float slope[10],
                       float steep, float depth, const float toEye[3], const Skyline* bank, float rgb[3], float& through) {
    auto sat = [](float v) { return std::min(1.0f, std::max(0.0f, v)); };
    const float dist = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]) + 1e-4f;
    const float v[3] = {toEye[0] / dist, toEye[1] / dist, std::fabs(toEye[2] / dist)};
    const float flat = 1 - sat(dist / kWaterFlatDistance);
    const float path = std::max(depth, 0.0f) / std::max(v[2], 0.25f);  // agua que atraviesa la mirada
    const float murk = sat((path - w.fogNear) / std::max(w.fogFar - w.fogNear, 1e-3f));
    const float edge = sat((path / std::max(w.fogFar, 1e-3f) - w.edgeStart) / std::max(w.edgeEnd - w.edgeStart, 1e-3f));
    // La normal de la ola se suma a la vertical (como en el juego): por muy alta que sea la ola, inclina 45° como
    // mucho, y en la orilla el agua queda plana
    const float high = bank ? waterHigh(toEye[2]) : 0.0f;
    const float swell = bank ? kWaterSwellTall * (1 - sat(dist / (4 * kWaterFlatDistance * (1 + 3 * high)))) : 0.0f;
    const float sx = (slope[0] + slope[2]) * flat + slope[4] * swell + slope[6] * kHeaveShade + slope[8] * high * kHighTall;
    const float sy = (slope[1] + slope[3]) * flat + slope[5] * swell + slope[7] * kHeaveShade + slope[9] * high * kHighTall;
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
        const float in = (1 - smooth(b.tan - 0.08f, b.tan + 0.08f, rt)) * std::max(b.tall, sat((b.dist * 1.1f - away) / (b.dist * 0.2f))) *
                         (1 - smooth(kShoreNear, kShoreFar, b.dist - away)) * (1 - high);
        bankLight(s, bankLit);
        const float shade = 0.45f + 0.8f * sat(rt / std::max(b.tan, 0.01f));  // más oscuro al pie, donde toca el agua
        for (int k = 0; k < 3; ++k) {
            const float own = kBankColor[k] * bankLit[k] * shade;
            up[k] += (own + (s.fogColor[k] - own) * b.fog - up[k]) * in;
        }
        const float a = sat((slope[0] * s.sunPos[0] + slope[1] * s.sunPos[1]) * -0.35f / steep);
        const float c = sat((slope[2] * s.sunPos[0] + slope[3] * s.sunPos[1]) * -0.35f / steep);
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


// Dentro no hay cielo ni sol: el agua recibe la luz de la celda, como una pared (pixelLight), y refleja las lámparas y lo que la
// rodea, que se supone una pared en penumbra con la luz ambiente de la celda. No sube ni baja: son charcos y túneles, no el río.
constexpr float kIndoorWall = 0.16f;   // cuánta luz devuelve lo que se refleja
constexpr float kIndoorLamp = 10;      // cuánto brilla el reflejo de una lámpara: mirarla deslumbra más que lo que alumbra
// La misma fórmula que el shader de android/indoor_water.h. slope: las dos capas y el oleaje ancho, ya con su altura. gain: la exposición
// (world/exposure.h). Da lo mismo que shadeWater
void shadeIndoorWater(const CellScene& scene, const WaterSurface& s, const float world[3], const float slope[6], float depth, const float toEye[3],
                      float gain, float rgb[3], float& through);

}  // namespace f3
