// Gestos con las manos y el cuerpo, propios de las gafas (en el original no hay nada parecido): las armas en la cadera y a
// la espalda, el estimulante en el pecho y sujetar el arma con las dos manos.
// Solo cuentas, sin GL ni Android: en las gafas lo usa main.cpp y en el PC lo comprueba f3info manos.
// Medidas en unidades del juego (70 por metro), en el mundo del juego.
#pragma once
#include <cstdint>
#include <functional>
#include <string>

#include "data/nif.h"

namespace f3 {

struct VrHandsInput {
    float dt = 0;
    bool enabled = false;         // sin menús delante, sin V.A.T.S. y pudiendo pelear
    float head[3] = {0, 0, 0};    // entre los dos ojos
    float bodyYaw = 0;            // hacia dónde mira el cuerpo: adelante = (-sin, cos)
    float scale = 1;              // tamaño del jugador
    struct Hand {
        bool valid = false, grip = false, busy = false;  // busy: ya lleva un objeto suelto
        float pos[3] = {0, 0, 0};
        float elbow[3] = {0, 0, 0}, wrist[3] = {0, 0, 0};  // su antebrazo, tal como se pinta
    } hand[2];                    // 0 izquierda, 1 derecha
    uint32_t weapon = 0;          // la que lleva en la mano (0: ninguna)
    bool locked = false;          // un guion no le deja soltarla
    bool weaponLong = false;      // de dos manos (weaponIsLong)
    // Del arma larga: por dónde se la puede agarrar con la izquierda, desde la empuñadura hasta la punta
    float grip[3] = {0, 0, 0}, tip[3] = {0, 0, 0};
    // Las pesadas no se cogen por el cañón: dónde pone la izquierda la animación del juego, y lo que le falta a la mano para
    // tocar el modelo de la empuñadura hacia delante (0: dentro)
    bool hasFore = false;
    float fore[3] = {0, 0, 0}, gap = 1e9f;
    float closer = 1;             // cuánto de lo normal hay que acercarse para agarrarla (sin mandos, menos aire)
    bool draw = false, stow = false;  // el gesto de sacar o guardar el arma, sin ir a la funda
    // El agarre derecho lejos del cuerpo y sin nada que coger: la que lleva, al inventario sin ocupar un sitio; sin arma, la última
    bool toggle = false;
    bool holsters = true, chest = true, twoHands = true;  // las opciones
    // De quién lleva qué
    std::function<bool(uint32_t weapon)> has;     // la sigue llevando encima
    std::function<bool(uint32_t weapon)> isLong;  // va a la espalda
    // Devuelve true solo si se ha administrado la dosis a un aliado.
    std::function<bool(uint32_t, const float*)> helpCompanion;
    std::function<uint32_t()> stimpak;            // el que va a usar (0: no le queda ninguno)
};

struct VrHandsOutput {
    // equip: qué poner en la mano; con change y 0, guardar la que lleva
    bool change = false;
    uint32_t equip = 0;
    uint32_t inject = 0;          // el estimulante que se acaba de clavar
    bool taken[2] = {false, false};  // el agarre que tiene apretado ya ha hecho algo: hasta que lo suelte, no coge nada más
    float buzz[2] = {0, 0};       // vibración de cada mando (0: ninguna)
};

// Las armas que se llevan encima y lo que hacen las manos con ellas
class VrHands {
public:
    enum Slot { kRightHip, kLeftHip, kRightShoulder, kLeftShoulder, kSlots };
    // Con el agarre apretado este rato (s) sin moverse del sitio, lo que había en él se queda en el inventario: con todos los
    // sitios llenos no había forma de cambiar un arma por otra y quedarse con las manos libres
    static constexpr float kBagHold = 0.7f;
    static constexpr float kHipReach = 13, kShoulderReach = 16, kChestReach = 11;  // radio de cada sitio

    VrHandsOutput update(const VrHandsInput& in);
    // Otra partida: las armas de antes no son de esta
    void reset();
    uint32_t slot(int i) const { return slots_[i]; }
    void setSlot(int i, uint32_t weapon) { slots_[i] = weapon; }
    // La cabeza sin contar su inclinación: mirarse la cadera adelanta y baja los ojos, y la cadera no se mueve. rot: el giro
    // de la cabeza (en filas; las columnas son su derecha, su arriba y su atrás)
    static void levelHead(const float eye[3], const float rot[9], float yaw, float scale, float out[3]);
    // Centro de cada sitio
    static void place(int slot, const float head[3], float yaw, float scale, float out[3]);
    static void chest(const float head[3], float yaw, float scale, float out[3]);
    static bool shoulder(int slot) { return slot >= kRightShoulder; }

    // Estimulante en la mano: cuál y en cuál (-1: ninguna)
    int stimHand() const { return stimHand_; }
    uint32_t stim() const { return stimHand_ < 0 ? 0 : stim_; }

    // La izquierda sujeta el arma
    bool twoHanded() const { return two_; }
    // Con las dos manos en el arma manda la línea que las une: gira el mando derecho lo justo para ir por ella y pega la
    // izquierda al arma. No toca nada si no la sujeta
    void steady(float dt, const float rightPos[3], float rightRot[9], float leftPos[3], float leftRot[9]);

    std::function<void(const std::string&)> log;

private:
    void sync(const VrHandsInput& in);
    void stow(uint32_t weapon, const VrHandsInput& in);
    bool quick(const VrHandsInput& in, VrHandsOutput& out);
    void say(const std::string& s) { if (log) log(s); }
    uint32_t slots_[kSlots] = {0, 0, 0, 0};
    uint32_t seen_ = 0;           // el arma que llevaba en la mano
    uint32_t last_ = 0;           // la última que tuvo en ella
    bool synced_ = false;
    bool gripWas_[2] = {false, false}, taken_[2] = {false, false};
    int zoneWas_[2] = {-1, -1};
    int swapAt_ = -1;             // el sitio del que acaba de sacar un arma sin soltar el agarre
    float swapTime_ = 0;
    float buzzWait_[2] = {0, 0};
    int stimHand_ = -1;
    uint32_t stim_ = 0;
    bool stimAway_ = false;       // ya se ha separado del pecho: volver a él es clavárselo
    float stimTime_ = 0;
    bool two_ = false, twoFresh_ = false;
    float twoAt_[3] = {0, 0, 0}, twoRot_[9], twoLine_[3] = {0, 0, 0};  // la izquierda respecto a la derecha al agarrar
};

// De dos manos: rifles, escopetas, pesadas y las de cuerpo a cuerpo grandes
bool weaponIsLong(uint32_t anim);

// Colocación de un arma guardada (modelo -> mundo, en columnas): la empuñadura en su sitio y el cañón hacia abajo
struct HolsterFit {
    float grip[3] = {0, 0, 0}, along[3] = {0, 1, 0}, up[3] = {0, 0, 1};  // en el modelo: empuñadura, hacia la punta y arriba
};
HolsterFit holsterFit(const NifModel& weapon);
void holsterPlace(const HolsterFit& f, int slot, const float head[3], float yaw, float scale, float out[16]);

// La mira de un arma, en el espacio de su modelo: el centro de su lente de atrás y su radio
struct ScopeFit {
    bool ok = false;
    float lens[3] = {0, 0, 0}, radius = 0;
};
ScopeFit scopeFit(const NifModel& weapon);
// Lo que aumenta: el ángulo de visión normal del juego (75°) entre el de apuntar de esa arma. 1: nada
float scopeZoom(float sightFov);
// Lo que se ve por ella: ángulo (radianes) de la imagen que llena una lente de ese radio
constexpr float kScopeEye = 12;      // a esto del ojo (17 cm) el aumento es el del juego
float scopeLens(float radius);       // radio con el que se pinta: algo más que el del modelo
float scopeFov(float lens, float zoom);
// ¿Hay un ojo puesto en ella? was: ya lo estaba (cuesta algo más dejarla)
bool atScope(const float eye[2][3], const float lens[3], const float dir[3], float scale, bool was);

}  // namespace f3
