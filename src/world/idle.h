// Animaciones sueltas de los personajes (registros IDLE): las que piden los paquetes (al empezar, al acabar, mientras
// duran), los guiones (PlayIdle) y las frases. También la del jugador al nacer (CG00): su esqueleto lleva la cámara.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

class EsmFile;
class GameData;

// Pose del esqueleto tal cual la trae la animación (sin el ajuste al suelo de rigWorld): espacio del actor
// anchor: qué hacer con el movimiento de la raíz "Bip01" (andar, girar). -1: se quita (el actor ya está en su sitio);
// 0: cuenta desde el principio (levantarse: sale del asiento); 1: cuenta hasta el final (sentarse: acaba en él).
// match: con anchor, la postura en la que tiene que empezar o acabar (la de estar sentado): se gira y se mueve la
// animación para que "Bip01 NonAccum" coincida con la suya en ese momento.
void poseIdle(const NifModel& skeleton, const KfAnim& anim, float t, std::vector<NifXform>& world, int anchor = -1,
              const KfAnim* match = nullptr);

class IdlePlayer {
public:
    void init(const EsmFile* esm, const GameData* data) { esm_ = esm; data_ = data; }
    void clear() { playing_.clear(); base_.clear(); }
    // Empieza una animación (EditorID del IDLE, o la ruta de un .kf). Vacía: la quita. Se repite lo que diga el IDLE
    // (DATA: veces, 255 = hasta que se quite). Pedir la que ya está en marcha no la reinicia. Devuelve cuánto dura una
    // vuelta, o < 0 si no se puede.
    float play(uint32_t ref, const std::string& idle, double now, int anchor = -1, const std::string& match = "");
    bool playing(uint32_t ref) const { return playing_.count(ref) != 0; }
    bool active(uint32_t ref) const { return playing_.count(ref) != 0 || base_.count(ref) != 0; }
    // Postura de fondo (sentado): lo que hace cuando no hay otra cosa. Vacía: la de siempre.
    void setBase(uint32_t ref, const std::string& kf, double now);  // now: desde cuándo (tras la de sentarse)
    void forget(uint32_t ref) { playing_.erase(ref); base_.erase(ref); }
    // Esqueleto del personaje en este instante, mezclado con el reposo (o lo que hubiera en world) al entrar y salir.
    // false: no tiene ninguna, world se queda como estaba.
    bool pose(uint32_t ref, const NifModel& skeleton, double now, std::vector<NifXform>& world);

private:
    struct Clip {
        std::shared_ptr<const KfAnim> anim;
        int loops = 1;  // < 0: siempre
        int anchor = -1;  // ver poseIdle
        std::shared_ptr<const KfAnim> match;
        float length() const;          // < 0: no acaba
        float time(float t) const;     // segundo de la animación a los t de empezar
    };
    struct Play {
        Clip clip, from;  // from: la anterior, para enlazarlas; clip sin animación: está saliendo
        double start = 0, fromStart = 0;
    };
    Clip load(const std::string& idle);
    const EsmFile* esm_ = nullptr;
    const GameData* data_ = nullptr;
    std::map<std::string, Clip> cache_;
    std::map<uint32_t, Play> playing_;
    struct Base { Clip clip; double start = 0; };
    std::map<uint32_t, Base> base_;
};

// Sitio de un mueble (FURN) para quien se sienta en él. pos/rot: entran los del mueble y salen los del personaje.
// kf: la postura. false: no es un asiento (camas) o su modelo no trae marcas.
// seat: cuál de los sitios del mueble (los bancos y las mesas de cafetería tienen varios).
bool furnitureSeat(const EsmFile& esm, const GameData& data, uint32_t furniture, uint32_t npc, float pos[3], float rot[3],
                   std::string& kf, int seat = 0, std::string* enter = nullptr, std::string* exit = nullptr);

// Efecto de imagen (IMAD): de momento el color que tapa la vista (fundidos a negro o a blanco, pantalla en negro)
struct ImageEffect {
    bool animated = false;
    float duration = 0;
    std::vector<float> fade;  // claves: tiempo (0 a 1), rojo, verde, azul, cuánto tapa
    std::vector<float> tint;  // claves iguales: hacia qué color se tiñe la imagen y cuánto
    // false: ha terminado. out: color y cuánto tapa
    bool at(float t, float out[4]) const { return sample(fade, t, out); }
    bool tintAt(float t, float out[4]) const { return sample(tint, t, out); }
private:
    bool sample(const std::vector<float>& keys, float t, float out[4]) const;
};
bool loadImageEffect(const EsmFile& esm, uint32_t imad, ImageEffect& out);

}  // namespace f3
