// Animaciones de combate de un personaje o una criatura: reposo, andar, correr, atacar, recibir un golpe y morir,
// sacadas de los .kf de la carpeta de su esqueleto (criaturas) o de characters\_male (personas, según el tipo de
// arma: 1hp pistola, 1hm porra, 2hr rifle, h2h puños...). Mezcla suave entre una y otra.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

class GameData;

enum CombatClip {
    kClipIdle,     // reposo (el de la escena) o el de combate con el arma
    kClipWalk,
    kClipRun,
    kClipAttack,   // uno de attacks, al azar
    kClipHit,
    kClipDeath,
    kClipReload,
    kClipRest,     // reposo normal (sin combate)
    kClipCount
};

// Juego de animaciones de un esqueleto y un tipo de arma (compartido entre los que lo usan)
struct CombatAnimSet {
    std::shared_ptr<const KfAnim> idle, aim, walk, run, hit, reload;
    float walkSpeed = 0, runSpeed = 0;  // a la que avanzan walk y run (unidades/s); 0 si no se sabe
    std::vector<std::shared_ptr<const KfAnim>> attacks;
    std::vector<std::shared_ptr<const KfAnim>> deaths;
    std::vector<std::string> loaded, missing;  // diagnóstico: rutas
    bool creature = false;
};

// Velocidad a la que avanza una animación de andar (desplazamiento de la raíz por segundo; en player_body.cpp)
float rootSpeed(const KfAnim& a);

// Carga y guarda los .kf (cada fichero una vez)
class CombatAnimLibrary {
public:
    explicit CombatAnimLibrary(const GameData& data) : data_(data) {}
    std::shared_ptr<const KfAnim> load(const std::string& path);  // ruta normalizada "meshes\..."; nullptr si falta
    // Criatura: carpeta de su esqueleto ("meshes\creatures\radroach\")
    std::shared_ptr<const CombatAnimSet> creatureSet(const std::string& folder, std::shared_ptr<const KfAnim> idle);
    // Persona: tipo de animación del arma (WeaponAnim; -1 sin arma)
    std::shared_ptr<const CombatAnimSet> humanSet(int weaponAnim, std::shared_ptr<const KfAnim> idle);

private:
    const GameData& data_;
    std::map<std::string, std::shared_ptr<const KfAnim>> kf_;
    std::map<std::string, std::shared_ptr<const CombatAnimSet>> sets_;
};

// Lo que está haciendo el esqueleto de uno: animación actual, la anterior (para mezclar) y sus tiempos
struct CombatAnimState {
    std::shared_ptr<const KfAnim> cur, prev;
    int clip = kClipIdle;
    float t = 0, prevT = 0;
    float blend = 1;       // 0: todo prev, 1: todo cur
    float rate = 1;        // velocidad de reproducción de cur
    bool loop = true;
    bool hold = false;     // al acabar se queda en el último fotograma (muerte)
    // Caída de una criatura sin animación de muerte: se da la vuelta (0-1) y se queda patas arriba
    float flip = -1;
    float flipHeight = 10;
    PoseFix deathFix;      // apoyo en el suelo del cuerpo muerto (se calcula una vez)
    bool deathFixed = false;
    float blendSpeed_ = 5;

    void play(std::shared_ptr<const KfAnim> a, int clipId, bool loopIt, float rateIt = 1, float fade = 0.2f);
    void advance(float dt);
    bool finished() const;  // sin bucle: ha llegado al final
    float progress() const; // 0-1 en cur
};

// Pose del esqueleto (un NifXform por nodo, espacio del actor) con la mezcla de cur y prev
void combatPose(const ActorRig& rig, CombatAnimState& st, std::vector<NifXform>& world);

// Mezcla dos poses de los .kf (w: peso de b)
void blendKeys(const std::map<std::string, KfKey>& a, const std::map<std::string, KfKey>& b, float w,
               std::map<std::string, KfKey>& out);

}  // namespace f3
