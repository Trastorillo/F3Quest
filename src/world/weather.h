// Clima y hora del día de los exteriores: CLMT (clima del espacio de mundo), WTHR (colores del cielo, la luz y la
// niebla por momento del día, nubes, sonidos) e IMAD (el tinte de la imagen, que da al Yermo su tono amarillento).
// Un reloj de juego (GameHour, TimeScale) y los cambios de tiempo atmosférico. Sin OpenGL: lo usan las gafas y f3info.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "world/cell.h"

namespace f3 {

// Momentos del día de los colores de un WTHR
enum SkyTime : int { kSunrise = 0, kDay = 1, kSunset = 2, kNight = 3, kSkyTimes = 4 };
// Colores de un WTHR (NAM0), en este orden
enum WeatherColor : int {
    kSkyUpper = 0,
    kFogColor,
    kCloudsLower,  // sin uso en Fallout 3
    kAmbientColor,
    kSunlightColor,
    kSunColor,
    kStarsColor,
    kSkyLower,
    kHorizonColor,
    kCloudsUpper,  // sin uso
    kWeatherColors
};

// Ajustes de la imagen (la parte «cinemática» de IMGS e IMAD), en este orden
enum ImageKnob : int { kSaturation = 0, kContrastLum, kContrast, kBrightness, kImageKnobs };

struct WeatherDef {
    uint32_t id = 0;
    std::string editorId;
    float color[kWeatherColors][kSkyTimes][3] = {};  // lineales
    float fogNear[2] = {1000, 1000}, fogFar[2] = {250000, 200000}, fogPower[2] = {1, 1};  // [0] día, [1] noche
    // Capas de nubes (DNAM, CNAM, ANAM, BNAM): textura ("" si es sky\alpha.dds, que no pinta nada), velocidad y
    // color por momento del día
    std::string cloudTex[4];
    float cloudSpeed[4] = {};
    float cloudColor[4][kSkyTimes][3] = {};
    // Imagen por momento del día (de los IMAD). Los ajustes: el valor del mundo (IMGS) por imageMult más imageAdd; sin
    // IMAD, el del mundo tal cual. Y el tinte: rgb y cuánto (0: nada)
    float imageMult[kSkyTimes][kImageKnobs] = {{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}};
    float imageAdd[kSkyTimes][kImageKnobs] = {};
    float tint[kSkyTimes][4] = {};
    bool hasImage[kSkyTimes] = {};
    uint8_t windSpeed = 0;
    uint8_t classification = 0;  // 0x01 agradable, 0x02 nublado, 0x04 lluvioso, 0x08 nieve
    struct Sound {
        uint32_t sound = 0;
        uint32_t type = 0;  // 0 por defecto, 1 precipitación, 2 viento, 3 trueno
    };
    std::vector<Sound> sounds;
};

struct ClimateDef {
    uint32_t id = 0;
    std::string editorId;
    struct Entry {
        uint32_t weather = 0;
        int chance = 0;
        uint32_t global = 0;
    };
    std::vector<Entry> weathers;
    std::string sunTex, glareTex;  // rutas normalizadas ("textures\sky\sun.dds")
    // Horas (0-24) de principio y fin del amanecer y del atardecer
    float sunriseBegin = 5, sunriseEnd = 9, sunsetBegin = 16, sunsetEnd = 20;
    uint8_t volatility = 0;
    // Luna (último byte del TNAM): si sale y cuántos días dura cada una de sus ocho fases. La segunda luna de otros
    // juegos del mismo motor (el bit 0x40) no la usa ningún clima de este
    bool moon = false;
    int phaseDays = 0;
};

// Imagen de una celda o de un mundo (IMGS): la parte «cinemática» del DNAM, que es lo que da a cada sitio su tono (el
// Refugio azulado, Tranquility Lane en blanco y negro...). Lo demás (HDR, bloom) no se hace.
// El DNAM mide 132, 148 o 152 bytes según la versión del editor; el bloque va al final: saturación, luminancia
// media del contraste, contraste, brillo, tinte (r, g, b) y cuánto tinte.
struct ImageSpace {
    float saturation = 1, contrastLum = 0.5f, contrast = 1, brightness = 1;
    float tint[4] = {1, 1, 1, 0};
    // HDR (el principio del DNAM): adaptación del ojo, multiplicador de lo que emite luz, luminosidad objetivo y su
    // techo, brillo. 0 en target: sin datos de HDR
    float eyeAdapt = 0.3f, emissiveMult = 1, targetLum = 0, upperLumClamp = 1, brightScale = 1;
};
bool loadImageSpace(const EsmFile& esm, uint32_t imgs, ImageSpace& out);
// Imagen de un mundo exterior: su INAM, o la del mundo padre si su PNAM lo dice; si no hay, la de fábrica del juego
uint32_t worldImageSpace(const EsmFile& esm, uint32_t worldId);

bool readWeather(const EsmFile& esm, uint32_t id, WeatherDef& out, std::string* error = nullptr);
bool readClimate(const EsmFile& esm, uint32_t id, ClimateDef& out, std::string* error = nullptr);
// Clima de un espacio de mundo (CNAM; si no tiene, el del mundo padre, WNAM). 0 si ninguno.
uint32_t worldClimate(const EsmFile& esm, uint32_t worldId);
// Tiempos atmosféricos de una región (REGN, datos de tipo 3: RDWT)
std::vector<ClimateDef::Entry> regionWeathers(const EsmFile& esm, uint32_t regionId);
// Tiempos de una celda exterior: los de la región con tiempos de más prioridad de su lista (XCLR). Vacío si
// ninguna los trae (entonces valen los del clima).
std::vector<ClimateDef::Entry> cellWeathers(const EsmFile& esm, const Record& cell);
// Valor inicial de una variable global (GLOB) por EditorID
bool globalValue(const EsmFile& esm, const std::string& editorId, float& out);

// Cómo está el cielo en un momento: lo que usan los shaders
struct SkyDome;
struct SkyState {
    const SkyDome* dome = nullptr;  // reparto de colores del modelo del cielo (si se ha cargado)
    float hour = 12;
    uint32_t weather = 0;  // el tiempo al que se va (o el actual si no hay transición)
    float transition = 1;  // 0..1 desde el anterior
    float ambient[3] = {}, sunlight[3] = {}, sunDir[3] = {0, 0, 1};  // lineales
    float ambientG[3] = {}, sunlightG[3] = {};  // los mismos en gamma (la luz se suma así, como en el juego)
    float fogColor[3] = {}, fogNear = 0, fogFar = 0, fogPower = 1;
    float skyUpper[3] = {}, skyLower[3] = {}, horizon[3] = {};
    float sunColor[3] = {}, sunVisible = 0;  // disco del sol (0 de noche)
    float sunPos[3] = {0, 0, 1};             // dirección al sol (aunque esté bajo el horizonte)
    float stars = 0;                         // brillo de las estrellas (0 de día)
    // Luna: un cuadro de cara al ojo, con su textura (la de la fase de esta noche) y su sombra, que tapa las estrellas
    float moon = 0;                          // cuánto se ve (0: no ha salido, o el clima no tiene)
    int moonPhase = 0;                       // 0 llena, 4 nueva
    float moonDir[3] = {0, 0, 1}, moonRight[3] = {1, 0, 0}, moonUp[3] = {0, 1, 0};
    // Imagen: color del tiempo, contraste y brillo (ver skyGrade). rgb: por la luminancia; a: por el color. gradeOff: lo
    // que se suma
    float grade[4] = {0, 0, 0, 1}, gradeOff = 0;
    float image[kImageKnobs] = {1, 0.5f, 1, 1}, tint[4] = {};  // de dónde salen, para mirarlos
    float wind[3] = {};                      // viento, en unidades por segundo (solo lo notan algunas partículas)
    struct Cloud {
        std::string tex;
        float color[3] = {};
        float alpha = 0;   // 0 si la capa no se pinta
        float scroll = 0;  // desplazamiento acumulado
    } clouds[4 * 2];       // capas del tiempo actual y, durante la transición, las del anterior
    uint8_t classification = 0;  // del tiempo dominante
};

// ---- Fórmulas del exterior. Las mismas están en los shaders de android/exterior_gl.cpp: si se cambian aquí, hay
// que cambiarlas allí.

// Tope de la luz sumada (en gamma) antes de pasar a lineal
constexpr float kSkyLightMax = 1.0f;
inline float skyToGamma(float lin) { return std::pow(std::max(lin, 0.0f), 1.0f / 2.2f); }
// Luz de un vértice con normal n: ambiente + sol·max(n·d, 0), sumados en gamma y pasados a lineal
// seen: cuánto sol le llega (world/sun_shadow.h)
inline void skyVertexLight(const SkyState& s, const float n[3], float out[3], float seen = 1) {
    float nd = seen * std::max(0.0f, n[0] * s.sunDir[0] + n[1] * s.sunDir[1] + n[2] * s.sunDir[2]);
    for (int k = 0; k < 3; ++k) out[k] = std::pow(std::min(s.ambientG[k] + s.sunlightG[k] * nd, kSkyLightMax), 2.2f);
}
// Niebla: 1 - ((lejos - d) / (lejos - cerca)) ^ potencia, entre 0 y 1 (el juego le pasa al shader lejos,
// lejos - cerca y la potencia). Con potencia < 1 apenas hay de cerca y se cierra deprisa al final.
inline float skyFog(const SkyState& s, float dist) {
    if (s.fogFar <= s.fogNear) return 0;
    float f = std::min(1.0f, std::max(0.0f, (s.fogFar - dist) / (s.fogFar - s.fogNear)));
    return 1.0f - std::pow(f, s.fogPower);
}
// Ajuste final de la imagen, como el del juego: saturación, tinte hacia la luminancia, brillo y contraste alrededor de
// una luminancia media, todo sobre el color tal como sale por la pantalla (en gamma; aquí, con raíz y cuadrado, que
// en las gafas es lo barato). Las cuatro cosas juntas son «color·a + luminancia·rgb + algo fijo» (packGrade).
inline void skyGrade(const SkyState& s, float c[3]) {
    float g[3], lum = 0;
    for (int k = 0; k < 3; ++k) g[k] = std::sqrt(std::max(0.0f, c[k]));
    lum = 0.299f * g[0] + 0.587f * g[1] + 0.114f * g[2];
    for (int k = 0; k < 3; ++k) {
        const float v = std::max(0.0f, g[k] * s.grade[3] + lum * s.grade[k] + s.gradeOff);
        c[k] = v * v;
    }
}
inline void packGrade(const float image[kImageKnobs], const float tint[4], float grade[4], float& off) {
    const float scale = image[kBrightness] * image[kContrast], keep = 1 - tint[3];
    for (int k = 0; k < 3; ++k) grade[k] = ((1 - image[kSaturation]) * keep + tint[k] * tint[3]) * scale;
    grade[3] = image[kSaturation] * keep * scale;
    off = image[kContrastLum] * (1 - image[kContrast]);
}
// Medio lado del cuadro de la luna, visto desde su centro (tangente). El disco ocupa dos quintos de la textura
constexpr float kMoonHalf = 85.0f / 512.0f;
// Texturas de las fases, en el orden del ciclo
inline const char* moonTexture(int phase) {
    static const char* const k[8] = {"full", "three_wan", "half_wan", "one_wan", "new", "one_wax", "half_wax", "three_wax"};
    static const std::vector<std::string> paths = [] {
        std::vector<std::string> v;
        for (const char* n : k) v.push_back(std::string("textures\\sky\\masser_") + n + ".dds");
        return v;
    }();
    return paths[size_t(phase & 7)].c_str();
}
// Cómo reparte el cielo del juego sus colores con la altura: los colores de los vértices de meshes\sky\atmosphere.nif
// (rojo: niebla, verde: horizonte, azul: arriba; alfa: cuánto tapa al color de abajo), por filas de altura (seno de
// la elevación), de abajo arriba. Se lee de los datos del juego al abrir el cielo; n = 0: sin él
struct SkyDome {
    static constexpr int kMax = 16;
    int n = 0;
    float s[kMax] = {};
    float w[kMax][4] = {};
    // w para una elevación (seno), interpolando entre filas
    void at(float sz, float out[4]) const {
        int i = 0;
        while (i + 1 < n && s[i + 1] < sz) ++i;
        const int j = std::min(i + 1, n - 1);
        const float t = j == i || s[j] <= s[i] ? 0 : std::min(1.0f, std::max(0.0f, (sz - s[i]) / (s[j] - s[i])));
        for (int k = 0; k < 4; ++k) out[k] = w[i][k] + (w[j][k] - w[i][k]) * t;
    }
};
struct NifShape;
// Filas del cielo a partir de la forma del modelo (false si no tiene colores por vértice)
bool buildSkyDome(const NifShape& dome, SkyDome& out);
// Con el reparto del modelo: mezcla de niebla, horizonte y arriba según sus pesos, sobre el color de abajo
inline void skyColorDome(const SkyState& s, const SkyDome& dome, const float d[3], float out[3]) {
    float w[4];
    dome.at(d[2], w);
    const float sum = std::max(1e-3f, w[0] + w[1] + w[2]);
    for (int k = 0; k < 3; ++k) {
        const float c = (s.fogColor[k] * w[0] + s.horizon[k] * w[1] + s.skyUpper[k] * w[2]) / sum;
        out[k] = s.skyLower[k] + (c - s.skyLower[k]) * w[3];
    }
}
// Color del cielo en una dirección (normalizada; z arriba): del color de la niebla en el horizonte al de arriba,
// y por debajo, al de abajo
inline void skyColorAt(const SkyState& s, const float d[3], float out[3]) {
    if (s.dome && s.dome->n > 1) return skyColorDome(s, *s.dome, d, out);
    auto sm = [](float e0, float e1, float x) {
        float t = std::min(1.0f, std::max(0.0f, (x - e0) / (e1 - e0)));
        return t * t * (3 - 2 * t);
    };
    float up = sm(0.0f, 0.5f, d[2]), band = sm(0.0f, 0.08f, std::fabs(d[2])), down = sm(0.0f, -0.3f, d[2]);
    for (int k = 0; k < 3; ++k) {
        float h = s.fogColor[k] + (s.horizon[k] - s.fogColor[k]) * band;
        out[k] = d[2] >= 0 ? h + (s.skyUpper[k] - h) * up : h + (s.skyLower[k] - h) * down;
    }
}

// Reloj, clima y transiciones. Se le llama cada fotograma con los segundos reales.
class SkySystem {
public:
    bool winterLight = false;
    bool open(const EsmFile& esm, uint32_t worldId, std::string* error = nullptr);
    bool valid() const { return !climate_.weathers.empty() || !weathers_.empty(); }
    const ClimateDef& climate() const { return climate_; }

    float timeScale = 30;  // minutos de juego por minuto real (GLOB TimeScale)
    float hour() const { return hour_; }
    double days() const { return days_; }  // días de juego pasados (GLOB GameDaysPassed): de él sale la fase de la luna
    void setHour(float h);
    // Desfase del cielo, en horas (0-24), para ver otra luz: se suma a la hora de la partida, que no cambia. setClock: esa hora, en cada fotograma
    float shift() const { return shift_; }
    void setShift(float h);
    void setClock(float h) { setHour(h + shift_); }
    void setDays(double d) { days_ = d; }
    // Valor de una variable global de la partida (hay tiempos cuya probabilidad la pone una misión: el de Megatón). Sin
    // ella, el valor inicial
    std::function<float(uint32_t)> globalOf;
    // Tiempos posibles aquí (de la región del jugador). Vacío: los del clima.
    // instant: se acaba de llegar de otro sitio (viaje rápido, una puerta), sin transición
    void setRegionWeathers(const std::vector<ClimateDef::Entry>& list, bool instant = false);
    // Cambia ya (con transición) a otro tiempo; 0: vuelve a elegir al azar
    void forceWeather(uint32_t id, bool instant = false);
    void update(float realSeconds);
    const SkyState& state() const { return state_; }
    // Reparto de colores del modelo del cielo (buildSkyDome)
    void setDome(const SkyDome& d) {
        dome_ = d;
        state_.dome = &dome_;
    }
    const WeatherDef* weather(uint32_t id);
    // Copia la luz y la niebla a una escena (para pintar con ellas)
    void apply(CellScene& scene) const;
    // Momento del día como pesos de los cuatro colores (suman 1)
    void timeWeights(float h, float w[kSkyTimes]) const;

private:
    static constexpr float kChange = 40;  // segundos del cambio, como poco
    void pickWeather(bool instant);
    void head(uint32_t id);
    int chanceOf(const ClimateDef::Entry& e) const;
    void moon();
    void compute();

    const EsmFile* esm_ = nullptr;
    ClimateDef climate_;
    ImageSpace base_;          // la del mundo
    std::unordered_map<uint32_t, WeatherDef> weathers_;
    std::vector<ClimateDef::Entry> region_;
    float hour_ = 12, shift_ = 0;
    double days_ = 0;
    uint32_t cur_ = 0, prev_ = 0, next_ = 0;  // next_: el que espera a que acabe el cambio que hay en marcha
    float trans_ = 1;          // 0..1
    float nextChange_ = 0;     // horas de juego hasta el próximo cambio
    float scroll_[4] = {};
    std::mt19937 rng_{20261209};
    SkyState state_;
    SkyDome dome_;
};

}  // namespace f3
