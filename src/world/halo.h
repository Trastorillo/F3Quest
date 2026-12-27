// Resplandor alrededor de lo que da luz: neones, bombillas, pantallas (modo Quality). Un halo que mira siempre al ojo, del color
// de lo que brilla, que se va si algo lo tapa y si la luz se apaga.
// sceneHalos los busca al leer la celda (en el hilo de carga); Halos los monta como cuadrados en un FxFrame.
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "data/dds.h"
#include "world/cell.h"
#include "world/fx.h"
#include "world/weather.h"

namespace f3 {

class GameData;

// Mira qué parte de cada forma emite luz (su mapa de brillo, o entera) y deja en scene.halos dónde y de qué color
void sceneHalos(const GameData& data, CellScene& scene);
inline bool haloShare = true;  // reparte la luz entre los que se ven juntos. false: como antes, para comparar (f3info halos)

class Halos {
public:
    static constexpr int kMax = 64;
    static constexpr float kReach = 4500;
    // Distancia hasta lo primero que hay desde from hacia dir (unitario), o < 0 si no hay nada antes de maxDist
    using Ray = std::function<float(const float from[3], const float dir[3], float maxDist)>;
    static Image texture();
    void begin(const FxView& view);
    // De día, fuera, casi no se nota
    static float daylight(const SkyState& s) { return 1 - 0.8f * std::min(1.0f, (s.sunlightG[0] + s.sunlightG[1] + s.sunlightG[2]) / 1.5f); }
    // fx: cómo están sus formas ahora (color, apagada). gain: lo que multiplica la celda a lo que emite luz
    void add(const CellScene& scene, const SceneFx& fx, float gain = 1);
    void build(FxFrame& frame, uint32_t texture, const Ray& ray);
    void forget(const CellScene& s) { for (size_t i = 0; i < s.halos.size(); ++i) seen_.erase(key(s, i)); }  // antes de soltar una escena
    void clear() { seen_.clear(), all_.clear(); }
    int shown = 0, found = 0;

private:
    struct Seen { float level = 0; bool clear = false; int asked = -1000, last = 0; };
    struct One { uint64_t key; float at[3], color[3], radius, dist, weight, share = 1; };
    void share(size_t n);
    static uint64_t key(const CellScene& s, size_t i) { return uint64_t(reinterpret_cast<uintptr_t>(&s)) * 1099511628211ull + i; }
    FxView view_;
    int frame_ = 0;
    std::unordered_map<uint64_t, Seen> seen_;
    std::vector<One> all_;
};

}  // namespace f3
