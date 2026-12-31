// Efectos que tiñen, encienden o se comen a un personaje o a un objeto (EFSH): los pone un guion con PlayMagicShaderVisuals y los
// quita con StopMagicShaderVisuals. Los soldados de la simulación de Anchorage que se deshacen en azul, los teletransportes de
// Zeta, los necrófagos que se desvanecen, lo que se congela... Las partículas que llevan algunos no se pintan.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>

namespace f3 {
class EsmFile;

// Cómo sube y baja una de sus dos capas: el relleno (toda la superficie) y el borde (lo que se ve de lado)
struct MagicLayer {
    float color[3] = {0, 0, 0};  // en gamma, 0..1
    float in = 0, full = 0, out = 0, rest = 0, pulse = 0, rate = 0, most = 1;
    float at(float age, float stopped) const;  // opacidad a esa edad. stopped: segundos desde que se quitó, < 0 si sigue
};
struct MagicShader {
    MagicLayer fill, edge;
    bool membrane = true;   // false: solo partículas
    bool additive = true;   // suma luz; si no, tapa
    float falloff = 1, speed[2] = {0, 0};
    float holeIn = 0, holeOut = 0, holeFrom = 1, holeTo = 1;  // hasta qué alfa de holeMap se ve, y cómo cambia con el tiempo
    std::string fillMap, holeMap;                             // vacías: color liso, sin agujeros
    float lingers() const { return fill.out > edge.out ? fill.out : edge.out; }  // lo que tarda en irse cuando se quita
};
bool loadMagicShader(const EsmFile& esm, uint32_t id, MagicShader& out);

struct MagicLook {
    const MagicShader* shader = nullptr;
    float fill = 0, edge = 0, shift[2] = {0, 0};
    float hole = 2;  // se ve lo que en holeMap tenga menos alfa; desde 1, todo
};

class MagicShaders {
public:
    void play(const EsmFile& esm, uint32_t ref, uint32_t shader, float seconds);  // seconds <= 0: hasta que lo quiten
    void stop(uint32_t ref, uint32_t shader);
    void update(float dt);
    void clear() { on_.clear(); }
    bool any() const { return !on_.empty(); }
    bool look(uint32_t ref, MagicLook& out) const;  // false: como siempre
private:
    struct Playing { uint32_t shader = 0; float age = 0, ends = -1, stopped = -1; };
    std::unordered_map<uint32_t, Playing> on_;           // el último que le han puesto a cada uno
    std::unordered_map<uint32_t, MagicShader> shaders_;  // no se quitan: MagicLook apunta aquí
};
}  // namespace f3
