// Efectos de una escena en marcha: partículas (polvo, chorros, humo, chispas), nodos que miran a la cámara, piezas que
// se mueven solas (buitres, ventiladores), texturas que se desplazan y brillos que cambian. Lee lo que trae cada nif
// (src/data/nif_fx.h) y lo mueve una vez por fotograma, con la cabeza como punto de vista: los dos ojos ven lo mismo.
// Sin OpenGL: lo pintan las gafas (android/fx_gl.h) y la vista previa del PC (tools/preview.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "data/nif_fx.h"
#include "world/cell.h"

namespace f3 {

constexpr float kFxRange = 7000;        // a partir de aquí (~100 m) las partículas se paran y no se pintan
constexpr int kFxMaxParticles = 3000;   // vivas a la vez en toda la escena; las más lejanas se quedan sin turno
constexpr int kFxMaxQuads = 6000;       // las tiras gastan un cuadrado por tramo

struct FxView {
    float eye[3] = {0, 0, 0};           // entre los dos ojos, en el mundo del juego
    float fwd[3] = {0, 1, 0};
    float side[3] = {0, 0, 0};          // la derecha de la cabeza; solo hace falta al mirar recto arriba o abajo
    double time = 0;
    float dt = 0;
    float wind[3] = {0, 0, 0};          // el del tiempo que hace (SkyState::wind); en los interiores no hay
};

// Cómo está ahora una forma con efectos
struct FxShapeState {
    bool hidden = false, moved = false;
    NifXform delta;                     // desplazamiento respecto a su pose guardada (como DoorAnimator)
    float uvU[3] = {1, 0, 0}, uvV[3] = {0, 1, 0};  // u' = u·[0] + v·[1] + [2]. El desplazamiento, entre 0 y 1
    float alpha = 1;                    // sustituye al alfa del material
    bool colored = false;
    float color[3] = {1, 1, 1};         // en gamma. Sin luz: multiplica; con luz: es su luz propia
};

struct FxVertex {
    float pos[3];                       // respecto a FxFrame::origin (con las coordenadas del mundo temblaría)
    float uv[2];
    uint8_t color[4];                   // en gamma
};
struct FxBatch {
    uint32_t texture = 0;
    uint8_t src = 6, dst = 7;           // factores de NiAlphaProperty
    uint32_t firstQuad = 0, quads = 0;
};

class SceneFx;
// Todas las partículas que se ven en este fotograma, en lotes por textura y mezcla. Cuatro vértices por cuadrado
// (triángulos 0 1 2 y 0 2 3).
class FxFrame {
public:
    float origin[3] = {0, 0, 0};
    std::vector<FxVertex> vertices;
    std::vector<FxBatch> batches;
    int particles = 0, systems = 0;     // las que se pintan
    int budget = kFxMaxParticles;       // las que quedan por mover en este fotograma
    int warmups = 2;                    // sistemas que aún se pueden poner al día en este fotograma

    void begin(const FxView& view);
    void finish();                      // ordena los sistemas y monta los cuadrados
private:
    friend class SceneFx;
    struct Draw {
        const SceneFx* scene;
        uint32_t item, system, texture;
        float dist2;
        uint8_t src, dst;
    };
    FxView view_;
    std::vector<Draw> draws_;
};

class SceneFx {
public:
    using TextureOf = std::function<uint32_t(int texture)>;   // índice en CellScene::textures -> la de quien pinta (0: ninguna)
    using RegionColor = std::function<void(uint32_t region, float out[3])>;
    // Cada fotograma, antes de pintar. Añade a frame lo que se ve.
    void update(const CellScene& scene, const FxView& view, FxFrame& frame, const TextureOf& texture,
                const RegionColor& region);
    // Criaturas: la postura de sus huesos en este fotograma (rigWorld), antes de update. No hace nada si no trae efectos.
    void setBones(const CellScene& scene, int placement, const std::vector<NifXform>& world);
    // nullptr: esta colocación no tiene efectos en sus formas
    const std::vector<FxShapeState>* shapes(int placement) const {
        if (placement < 0 || size_t(placement) >= itemOf_.size() || itemOf_[size_t(placement)] < 0) return nullptr;
        const Item& it = items_[size_t(itemOf_[size_t(placement)])];
        return it.shapes.empty() ? nullptr : &it.shapes;
    }
    void clear() { items_.clear(), itemOf_.clear(), seen_ = 0; }
    int alive() const;

    // ---- Efectos que aparecen de golpe (world/fx_burst.h). Con once, cada colocación lleva su propio reloj, que empieza
    // en launch(): no se adelanta nada, se mueve aunque no se esté mirando, y lo que ya ha soltado se queda en el mundo
    // si la colocación se mueve (el humo que deja un misil).
    void setOnce(bool on) { once_ = on; }
    void launch(const CellScene& scene, int placement, double time);
    void setAlpha(int placement, float alpha);  // 0..1, encima de lo que diga el modelo
    void stop(int placement);                   // no echa nada más y esconde sus formas; las partículas acaban
    int alive(int placement) const;             // partículas vivas de esa colocación

private:
    friend class FxFrame;
    struct Particle {
        float p[3], v[3];
        float age, life, radius, angle, spin;
        uint8_t color[4];
        uint8_t frame, generation, trail;   // trail: puntos que lleva dejados
        uint16_t slot;                      // su sitio en System::trails
        float trailWait;
    };
    struct System {
        std::vector<Particle> live;
        std::vector<float> trails;          // maxParticles · stripPoints · 3
        std::vector<uint16_t> freeSlots;
        float carry = 0;
        bool warm = false;
        double clock = 0;                   // su propio reloj: se para cuando no se ve
    };
    struct Item {
        int placement = 0;
        const NifModel* model = nullptr;
        std::shared_ptr<const NifFx> fx;
        std::vector<NifXform> world;        // nodos animados, en el espacio del modelo
        std::vector<NifXform> carried;      // criaturas: espacio de la pieza -> espacio del actor, por nodo
        std::vector<char> hidden;
        std::vector<FxShapeState> shapes;
        std::vector<System> systems;
        float dist2 = 0;
        bool visible = false;
        double start = 0, now = 0;          // once: cuándo se lanzó y su hora; si no, now es la hora del mundo
        float alpha = 1;
        float was[16] = {};                 // once: dónde estaba en el fotograma anterior
        bool hasWas = false, stopped = false;
    };
    void build(const CellScene& scene);
    void pose(const Placement& p, Item& it, const FxView& view, const RegionColor& region);
    void step(const Placement& p, Item& it, size_t s, float dt);
    void keepInWorld(const Placement& p, Item& it);
    void emit(const Item& it, const FxSystem& d, System& s, const FxEmitter& e, float back);
    bool add(const FxSystem& d, System& s, const Particle& p);
    void quads(uint32_t item, uint32_t system, const FxView& view, FxFrame& frame) const;
    float rnd() {                           // 0..1
        seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
        return float(seed_ >> 8) * (1.0f / 16777216.0f);
    }
    float sym() { return rnd() * 2 - 1; }

    std::vector<Item> items_;
    std::vector<int> itemOf_;               // por colocación: su índice en items_ o -1
    std::vector<int> order_;
    std::vector<float> placeM_;             // matrices de este fotograma, por item (16)
    size_t seen_ = 0;
    bool once_ = false;
    float wind_[3] = {0, 0, 0};
    uint32_t seed_ = 0x9E3779B9u;
};

// Agranda la caja (espacio del modelo) con lo que se mueve y lo que sueltan sus emisores
void fxBounds(const NifModel& model, const NifFx& fx, float lo[3], float hi[3]);

// Color de una región para lo que brilla con «emitancia externa» (XEMI): la luz del sol de su tiempo a esa hora, en
// gamma. Lo usan las ventanas y los haces por los que entra la luz de fuera.
class RegionLight {
public:
    void color(const EsmFile& esm, uint32_t region, float hour, float out[3]);
private:
    struct Entry { bool ok = false; float sun[4][3] = {}; };
    std::unordered_map<uint32_t, Entry> cache_;
};

// Opacidad de una superficie sin luz según el coseno del ángulo con que se mira (NifShape::falloff). La misma
// fórmula está en los shaders de android/main.cpp y android/exterior_gl.cpp.
inline float fxFalloff(const float f[4], float cosine) {
    const float d = f[1] - f[0];
    float t = d > 1e-4f || d < -1e-4f ? (std::fabs(cosine) - f[0]) / d : 0.0f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    t = t * t * (3 - 2 * t);
    return f[2] + (f[3] - f[2]) * t;
}
// El juego mezcla los colores en gamma y aquí en lineal: un velo claro al 10 % saldría el triple de fuerte y uno
// oscuro, más flojo. Alfa corregido según lo claro que es el color (lineal): exacto con negro (las sombras pintadas) y
// aproximado con lo claro sobre tonos oscuros. Igual en los shaders.
inline float fxAlpha(float alpha, const float c[3], bool additive) {
    if (alpha <= 0) return 0;
    const float lum = std::sqrt(std::min(1.0f, 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]));
    const float a = std::min(alpha, 1.0f), light = std::pow(a, 1.45f);
    if (additive) return light;
    const float dark = 1 - std::pow(1 - a, 2.2f);
    return dark + (light - dark) * lum;
}

}  // namespace f3
