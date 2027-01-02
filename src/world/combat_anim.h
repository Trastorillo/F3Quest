// Animaciones de combate de un personaje o una criatura: reposo, andar, correr, atacar o disparar, recargar, sacar y
// guardar el arma, girar, paso lateral y atrás, bloquear, recibir un golpe (según la parte del cuerpo) y morir,
// sacadas de los .kf de la carpeta de su esqueleto (criaturas) o de characters\_male (personas, según el tipo de
// arma: 1hp pistola, 1hm porra, 2hr rifle, h2h puños...). Mezcla suave entre una y otra.
#pragma once
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

class GameData;
struct WeaponStats;

enum CombatClip {
    kClipIdle,     // reposo (el de la escena) o el de combate con el arma
    kClipWalk,
    kClipRun,
    kClipAttack,   // uno de attacks, al azar
    kClipHit,
    kClipDeath,
    kClipReload,
    kClipRest,     // reposo normal (sin combate)
    kClipEquip,    // saca el arma de la funda
    kClipUnequip,  // la guarda
    kClipTurnLeft, kClipTurnRight,
    kClipLeft, kClipRight, kClipBack,  // paso lateral y hacia atrás (corriendo)
    kClipBlock,    // se cubre con el arma (bucle)
    kClipBlockHit, // le dan mientras se cubre
    kClipWalkRest, kClipRunRest,       // andar y correr con el arma guardada (fuera de combate)
    kClipGetUp,    // se levanta del suelo (inconsciente que vuelve en sí)
    kClipAid,      // se pone un estimulante
    kClipTaunt,    // un gesto en plena pelea: amenazar, encogerse de miedo (sale del árbol IDLE)
    kClipCount
};

// De qué hueso cuelga el nodo Weapon y dónde. El esqueleto lo trae colgado de la mano derecha, pero el juego lo cambia de
// padre: cada .kf de sacar, guardar o llevar guardada el arma dice el hueso en su marca "prn:" (Bip01 Spine2 las
// largas, Bip01 Pelvis las cortas...) y desde entonces su pista de Weapon va respecto a ese hueso, no a la mano.
struct WeaponHold {
    std::string bone;  // "" si no se sabe
    NifXform local;    // el nodo Weapon respecto a ese hueso
};

// El arma en la mano según su animación de sacarla (*equip.kf). false si el fichero no lo dice.
bool readWeaponHold(const KfAnim& equip, WeaponHold& out);
// Piezas de un arma que se despliegan al sacarla (nodos "##..."): la porra de policía es extensible y la navaja automática
// guarda la hoja en las cachas. El modelo las trae plegadas y es *equip.kf quien las saca (y *unequip.kf quien las mete).
// unfoldWeapon deja el modelo como acaba esa animación; false si no despliega nada.
bool unfoldWeapon(const KfAnim& equip, NifModel& weapon);
// Segundo de esa animación (equip o unequip) en que sus piezas van por la mitad del recorrido; -1 si no se mueven
float unfoldTime(const KfAnim& a, const NifModel& weapon);
// Lo de sacarla, para las de cuerpo a cuerpo ("meshes\\characters\\_male\\1hmequip.kf"...)
std::string weaponEquipPath(const std::string& prefix);
// Prefijo de las animaciones de ese tipo de arma (WeaponAnim): "1hp", "2hm"... "h2h" si no es ninguno
const char* weaponAnimPrefix(int weaponAnim);

// Juego de animaciones de un esqueleto y un tipo de arma (compartido entre los que lo usan)
struct CombatAnimSet {
    std::shared_ptr<const KfAnim> idle, aim, walk, run, hit;
    std::shared_ptr<const KfAnim> equip, unequip, turnLeft, turnRight, left, right, back, block, blockHit;
    std::shared_ptr<const KfAnim> walkRest, runRest;
    std::shared_ptr<const KfAnim> aid;     // se pone un estimulante (IDLE ActStimpakSource)
    WeaponHold grip, holster;            // el arma en la mano (al acabar *equip.kf) y guardada (*holster.kf)
    // Nadando (swim*.kf): solo las personas, los perros, los mirelurks y los supermutantes las tienen
    std::shared_ptr<const KfAnim> swimIdle, swim, swimFast, swimBack, swimLeft, swimRight, swimTurnLeft, swimTurnRight;
    float swimSpeed = 0, swimFastSpeed = 0;
    const std::shared_ptr<const KfAnim>& swimClip(int clip) const;  // la que toca en vez de clip; nullptr si esa no cambia
    float releaseTime = 0;               // marca Release de lanzar una granada
    float attachTime = 0, detachTime = 0;  // marcas Attach de equip y Detach de unequip: ahí cambia de hueso
    // Golpe recibido por parte del cuerpo (mismo orden que BodyPart de combat.h: tronco, cabeza, brazo izq., brazo
    // der., pierna izq., pierna der.); la que falte usa hit
    std::shared_ptr<const KfAnim> hitPart[6];
    // Recargas A, B, C... (WeaponStats::reloadAnim); las que falten, la primera que haya
    std::vector<std::shared_ptr<const KfAnim>> reloads;
    float walkSpeed = 0, runSpeed = 0;  // a la que avanzan walk y run (unidades/s); 0 si no se sabe
    float walkRestSpeed = 0, runRestSpeed = 0;
    std::vector<std::shared_ptr<const KfAnim>> attacks;
    std::vector<std::shared_ptr<const KfAnim>> deaths;
    // Por cada una de deaths: se reproduce al revés. Las personas no tienen animación de morir: las de caer al suelo
    // (mt_knockdownface*) empiezan tumbadas y acaban de pie, así que al revés son una caída. Hacia delante, levantarse.
    std::vector<bool> deathReverse;
    // Criatura sin animación de muerte: la de levantarse, al revés (empieza tendida). La cucaracha.
    std::shared_ptr<const KfAnim> getUp;
    std::vector<std::string> loaded, missing;  // diagnóstico: rutas
    bool creature = false;
    // Criaturas con un arma (creatureArmed)
    bool layered = false;    // andan y corren con las de siempre (mt*), y encima va aim: apunta de cintura para arriba
    bool keepsInHand = false;  // las pesadas: guardadas, siguen en la mano
    float attackFrom = 0;    // segundo de attacks en que sale el tiro: las que giran antes de disparar (marca Fire)
    std::map<const KfAnim*, float> hitTimes;  // segundo en que da cada golpe (marca Hit)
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
    // La misma, de una criatura que usa armas: con esa en la mano o en el cuerpo, o con las manos vacías (nullptr). special:
    // las animaciones que pide su ficha (KFFZ), en specialanims\. Sin ataques: con esa arma no sabe pelear.
    std::shared_ptr<const CombatAnimSet> creatureArmed(const std::string& folder, std::shared_ptr<const KfAnim> idle,
                                                       const WeaponStats* weapon, const std::vector<std::string>& special);
    // Persona: tipo de animación del arma (WeaponAnim; -1 sin arma). servo: con servoarmadura, que abulta más y tiene
    // sus propias animaciones de sacar, guardar y llevar guardadas las armas largas (pa2hrequip.kf...)
    std::shared_ptr<const CombatAnimSet> humanSet(int weaponAnim, std::shared_ptr<const KfAnim> idle, bool servo = false);
    // Ruta de una animación cargada (diagnóstico); "" si no es de aquí (el reposo de la escena)
    std::string nameOf(const KfAnim* a) const;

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
    bool reverse = false;  // cur se reproduce al revés (la muerte de la cucaracha: levantarse hacia atrás)
    // Caída de una criatura sin animación de muerte: se da la vuelta (0-1) y se queda patas arriba. Si va
    // erguida (un necrófago, un supermutante), cae de espaldas: con la vuelta quedaría cabeza abajo
    float flip = -1;
    float flipHeight = 10;
    PoseFix deathFix;      // apoyo en el suelo del cuerpo muerto (se calcula una vez)
    bool deathFixed = false;
    bool sloped = false;   // ya se ha mirado la cuesta en la que cae (CombatWorld::lieOnSlope)
    float slope[2] = {0, 0}, slopeAt[2] = {0, 0}, lift = 0;  // lo que sube el suelo por unidad, y lo que se levanta el cuerpo
    float blendSpeed_ = 5;
    bool prevReverse_ = false, prevHold_ = false;
    // Capa de abajo: la de moverse (andar, correr, de lado...) mientras cur es una acción (recargar, disparar, sacar
    // el arma, un golpe). Cada hueso se queda con la pista de más prioridad de las dos, como en el juego: los .kf de
    // acción llevan el tronco y los brazos con prioridad alta y las piernas baja, así que las piernas siguen andando.
    std::shared_ptr<const KfAnim> base;
    float baseT = 0, baseRate = 1;
    float baseW = 0, baseTarget = 0;  // peso de la capa de abajo (entra y sale poco a poco)

    // Capa de encima: apuntar con el arma mientras cur o base son las de moverse, que no saben de armas (criaturas)
    std::shared_ptr<const KfAnim> over;
    bool steady = false;     // la que acaba se mezcla desde su último fotograma, no desde el primero
    float overT = 0, overW = 0, overTarget = 0;

    void setOver(std::shared_ptr<const KfAnim> a);  // nullptr: se va apagando
    // nullptr: la capa de abajo se va apagando
    void setBase(std::shared_ptr<const KfAnim> a, float rateIt = 1);

    // restart: vuelve a empezar aunque sea la misma y no haya acabado (cada disparo)
    void play(std::shared_ptr<const KfAnim> a, int clipId, bool loopIt, float rateIt = 1, float fade = 0.2f,
              bool restart = false);
    float sampleTime() const { return reverse && cur ? std::max(0.0f, cur->duration - t) : t; }
    void advance(float dt);
    bool finished() const;  // sin bucle: ha llegado al final
    float progress() const; // 0-1 en cur
};

// Pista del nodo Weapon de una animación en el instante t, respecto al hueso del que cuelga entonces; false si no la trae
bool weaponTrack(const KfAnim& a, float t, NifXform& local);

// Pose del esqueleto (un NifXform por nodo, espacio del actor) con la mezcla de cur y prev
void combatPose(const ActorRig& rig, CombatAnimState& st, std::vector<NifXform>& world);

// Animación por capas: cada hueso toma las pistas de más prioridad de las capas que lo mueven; si sus pesos no llegan
// a 1, el resto lo ponen las de prioridad más baja. Las de la misma prioridad se mezclan según su peso.
struct AnimLayer {
    const KfAnim* anim = nullptr;
    float t = 0;   // segundos desde el principio
    float w = 1;   // peso (0-1)
};
void layeredKeys(const std::vector<AnimLayer>& layers, std::map<std::string, KfKey>& out);

// Mezcla dos poses de los .kf (w: peso de b)
void blendKeys(const std::map<std::string, KfKey>& a, const std::map<std::string, KfKey>& b, float w,
               std::map<std::string, KfKey>& out);

}  // namespace f3
