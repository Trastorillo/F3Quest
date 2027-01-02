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
#include "world/furniture.h"

namespace f3 {

class EsmFile;
class GameData;

// Pose del esqueleto tal cual la trae la animación (sin el ajuste al suelo de rigWorld): espacio del actor
// anchor: qué hacer con el movimiento de la raíz "Bip01" (andar, girar). -1: se quita (el actor ya está en su sitio);
// 0: cuenta desde el principio (levantarse: sale del asiento); 1: cuenta hasta el final (sentarse: acaba en él).
// match: con anchor, la postura en la que tiene que empezar o acabar (la de estar sentado): se gira y se mueve la
// animación para que "Bip01 NonAccum" coincida con la suya en ese momento.
// under: la postura de fondo (sentado) en underT. Cada hueso, de la que tenga más prioridad en su .kf, como en el
// original: la de sentado lleva 45, los gestos hechos para sentados 50 en el tronco y los de estar de pie 40 o menos.
void poseIdle(const NifModel& skeleton, const KfAnim& anim, float t, std::vector<NifXform>& world, int anchor = -1,
              const KfAnim* match = nullptr, const KfAnim* under = nullptr, float underT = 0);

// Lo que un personaje tiene en la mano mientras hace un gesto (registros ANIO): el vaso y el trapo del camarero, la escoba,
// la botella. Va por formas, que la animación puede mover cada pieza del objeto
struct IdleObject {
    std::string model;  // como el de HeldWeapon: "AnimObjects\\aoBroom.NIF#forma:0"
    NifXform at;        // en el espacio del actor
};

class IdlePlayer {
public:
    void init(const EsmFile* esm, const GameData* data) { esm_ = esm; data_ = data; }
    void clear() { playing_.clear(); base_.clear(); }
    // Empieza una animación (EditorID del IDLE, o la ruta de un .kf). Vacía: la quita. Se repite lo que diga el IDLE
    // (DATA: veces, 255 = hasta que se quite). Pedir la que ya está en marcha no la reinicia. Devuelve cuánto dura una
    // vuelta, o < 0 si no se puede.
    float play(uint32_t ref, const std::string& idle, double now, int anchor = -1, const std::string& match = "");
    bool playing(uint32_t ref) const { return playing_.count(ref) != 0; }
    void since(uint32_t ref, float seconds);  // la que acaba de empezar iba ya por ahí
    void hold(float dt);  // el mundo ha estado parado dt: todas siguen donde estaban
    float length(uint32_t ref) const;  // lo que dura la que está haciendo; < 0 si no se acaba, 0 si no hace ninguna
    bool active(uint32_t ref) const { return playing_.count(ref) != 0 || base_.count(ref) != 0; }
    // Postura de fondo (sentado): lo que hace cuando no hay otra cosa. Vacía: la de siempre.
    void setBase(uint32_t ref, const std::string& kf, double now);  // now: desde cuándo (tras la de sentarse)
    // Sentarse (acaba en la postura), estar ya sentado, levantarse (sale de ella) o soltar el asiento. El que se sienta
    // se pone antes en su asiento; el que se levanta, en su marca al acabar (kNone). Devuelve lo que dura; 0 si no hay.
    float sit(uint32_t ref, SitPhase phase, const SeatClips& clips, double now);
    void forget(uint32_t ref) { playing_.erase(ref); base_.erase(ref); }
    // Esqueleto del personaje en este instante, mezclado con el reposo (o lo que hubiera en world) al entrar y salir.
    // false: no tiene ninguna, world se queda como estaba.
    // phase: el desfase de su reposo (Placement::animPhase), que las criaturas llevan debajo del gesto
    bool pose(uint32_t ref, const ActorRig& rig, double now, float phase, std::vector<NifXform>& world) {
        return pose(ref, *rig.skeleton, now, world, rig.creature ? &rig : nullptr, float(now) + phase);
    }
    bool pose(uint32_t ref, const NifModel& skeleton, double now, std::vector<NifXform>& world, const ActorRig* creature = nullptr, float rest = 0);
    // Los objetos del gesto que está haciendo, con esa pose. Cada uno cuelga del hueso que dice su modelo ("Prn")
    void objects(uint32_t ref, const NifModel& skeleton, double now, const std::vector<NifXform>& world, std::vector<IdleObject>& out);

private:
    struct Clip {
        std::shared_ptr<const KfAnim> anim;
        uint32_t idle = 0;  // su IDLE, si no es un .kf suelto
        int loops = 1;  // < 0: siempre
        int least = 1, most = 1;  // las veces que se repite: entre estas dos, al azar cada vez
        int anchor = -1;  // ver poseIdle
        std::shared_ptr<const KfAnim> match;
        bool hold = false;  // al acabar se queda en el último instante (levantarse, hasta que se suelta el asiento; un robot que se apaga)
        float length() const;          // < 0: no acaba
        float time(float t) const;     // segundo de la animación a los t de empezar
    };
    struct Play {
        Clip clip, from;  // from: la anterior, para enlazarlas; clip sin animación: está saliendo
        double start = 0, fromStart = 0;
        Clip seat;  // al levantarse: la postura de sentado, debajo de from hasta que acaba de enlazar
        double seatStart = 0;
        double shown = -1;  // desde cuándo se ve: al que llega andando, hasta que acaba el paso lo lleva la marcha
        // Cortada a medio enlazar, la siguiente sale de la pose que se veía, no de la que llevaba debajo
        std::vector<NifXform> last, cut;
        double lastAt = -1;
    };
    Clip load(const std::string& idle);
    struct Prop { std::string model; NifModel nif; };
    const std::vector<Prop>& propsOf(uint32_t idle);
    std::map<uint32_t, std::vector<std::string>> propModels_;  // IDLE -> modelos de sus ANIO
    bool propsIndexed_ = false;
    std::map<uint32_t, std::vector<Prop>> props_;
    const EsmFile* esm_ = nullptr;
    const GameData* data_ = nullptr;
    std::map<std::string, Clip> cache_;
    std::map<uint32_t, Play> playing_;
    struct Base { Clip clip; double start = 0; };
    std::map<uint32_t, Base> base_;
};

// La cámara del jugador mientras lo lleva una animación suya: al nacer, en el rayo, la mesa y los paseos de Mothership Zeta.
// El nodo Camera1st dice dónde van los ojos respecto a base. Para las gafas (android/main.cpp) y f3info sonda.
struct PlayerCamera {
    float base[3] = {0, 0, 0}, yaw = 0;  // sitio en el que empieza, y su giro (horario desde +Y)
    // La cámara está o ha estado tumbada, caída o de lado en esta animación: el cuerpo no se pinta. Se pone de pie bajo los
    // ojos, y en la mesa de la sonda (ojos a 50 unidades del suelo) quedaba hundido en él hasta el pecho.
    bool lying = false;
    // marker: el último sitio en el que lo puso el mundo (MoveTo). Si sigue en él, desde ahí; si ha andado, desde donde está:
    // contar siempre desde el marcador se lo llevaba a la puerta por la que entró.
    void begin(const float marker[3], float markerYaw, const float feet[3], float facing);
    void eye(const NifXform& camera, float out[3]);
    // Dónde poner al jugador (z) para que los ojos queden en eyeZ. units: la altura de los ojos ahora (la de verdad, más lo que
    // se sube la vista jugando sentado, menos lo que se agacha). Lo que se mueva la cabeza desde el principio se nota; al
    // levantarse o sentarse de verdad, la corrige EyeHeight como siempre. Nunca con los ojos en el suelo.
    float stand(float eyeZ, float units);

private:
    float zero_ = 0;
    bool measured_ = false;
};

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
