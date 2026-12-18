// Combate de la infancia en el Refugio 101 (CG02: la escopeta de aire comprimido y la cucaracha; CG04: cucarachas,
// guardias, porra y pistola). Implementa CombatHooks (src/world/hooks.h): StartCombat, GetDead, Kill...
//   - Armas del jugador: dispara con el gatillo hacia donde apunta el arma (rayo o proyectil según el PROJ),
//     recarga, golpea moviendo el mando con la porra o el bate.
//   - Daño por huesos del esqueleto posado (cabeza, tronco, brazos, piernas), muerte con animación o cuerpo tendido
//     que se queda, inconsciente en vez de muerto si es esencial.
//   - Daño al jugador: vibración y destello rojo.
//   - IA (src/world/combat_ai.cpp): acercarse y morder, acercarse y disparar o golpear, cubrirse, huir. Usa
//     facciones, agresión, confianza y asistencia del ESM.
// No pinta ni suena: deja efectos (fogonazos, impactos) y pide sonidos y vibraciones con funciones.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/esm.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat_anim.h"
#include "world/hooks.h"
#include "world/weapon.h"

namespace f3 {

class CollisionWorld;

enum BodyPart { kPartTorso, kPartHead, kPartLeftArm, kPartRightArm, kPartLeftLeg, kPartRightLeg, kPartCount };
const char* bodyPartName(int part);

// Efecto visible de corta vida (lo pinta la vista: android/combat_vr)
struct CombatEffect {
    enum Kind { kMuzzleFlash, kImpact, kBlood, kTracer } kind = kImpact;
    float pos[3] = {0, 0, 0};
    float dir[3] = {0, 0, 1};  // fogonazo: hacia donde dispara; impacto: normal
    float end[3] = {0, 0, 0};  // trazadora: punto final
    float age = 0, life = 0.06f;
    float size = 6;            // unidades
    // Modelo del juego para el efecto (NAM1 del proyectil para el fogonazo, MODL del IPCT para el impacto); vacío:
    // la vista pinta una mancha
    std::string model;
    bool bug = false;          // sangre de bicho (otra textura de respaldo)
};

// Arma que lleva un personaje, para pintarla: modelo del WEAP y dónde está (en la mano o en la funda)
struct HeldWeapon {
    const CellScene* scene = nullptr;
    std::string model;         // MODL del arma ("Weapons\1HandPistol\10mmPistol.NIF")
    float m[16];               // modelo -> mundo (columnas, como Placement::m)
};

// Lo que hace el jugador en este fotograma (las gafas o la simulación de f3info)
struct PlayerCombatInput {
    float feet[3] = {0, 0, 0};
    float eye[3] = {0, 0, 0};
    bool weaponPose = false;        // se sabe dónde está el arma en la mano
    float muzzle[3] = {0, 0, 0};    // boca del cañón (mundo)
    float aim[3] = {0, 1, 0};       // hacia donde apunta el cañón (unitario)
    float grip[3] = {0, 0, 0};      // empuñadura y punta del arma (cuerpo a cuerpo)
    float tip[3] = {0, 0, 0};
    float trigger = 0;              // gatillo derecho 0-1
    bool triggerBlocked = false;    // el gatillo está activando algo (puerta, objeto): no dispara
    bool reload = false;            // X
};

// Un personaje o criatura de la celda del jugador, con lo que el combate sabe de él
struct Combatant {
    uint32_t ref = 0, base = 0;
    int placement = -1;
    CellScene* scene = nullptr;      // dónde está su colocación y con qué choca
    CollisionWorld* cw = nullptr;
    bool creature = false, essential = false;
    std::string name, edid;
    // Salud y partes del cuerpo (100 cada una; a 0, tullida)
    float maxHealth = 50, health = 50;
    float limb[kPartCount] = {100, 100, 100, 100, 100, 100};
    // IA del ESM (AIDT): agresión 0-3, confianza 0-4, asistencia 0-2
    int aggression = 0, confidence = 2, assistance = 0;
    float aggroRadius = 0;
    float speedMult = 1;
    int combatSkill = 50;
    std::vector<uint32_t> factions;  // de la base (y su plantilla)
    // Ataque: arma (personas) o daño de la criatura
    bool hasWeapon = false;
    WeaponStats weapon;
    int unarmedDamage = 2;
    uint32_t soundAttack = 0, soundHit = 0, soundDeath = 0, soundAware = 0;
    // Cuerpo
    float radius = 20, height = 120;
    float pos[3] = {0, 0, 0};
    float yaw = 0;
    std::shared_ptr<const CombatAnimSet> anims;
    CombatAnimState anim;
    bool driven = false;             // el combate lleva su esqueleto (si no, el reposo de la escena)
    // Arma en la mano o en la funda
    bool weaponOut = false;          // sacada (o saliendo)
    int weaponNode = -1;             // nodo Weapon del esqueleto
    int holsterNode = -1;            // hueso del que cuelga la funda (pelvis, o espalda con armas largas)
    NifXform holster;                // arma respecto a ese hueso cuando está guardada (último fotograma de guardarla)
    bool weaponShown = false;        // weaponM vale (se ha posado este personaje)
    float weaponM[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    int rounds = 0;                  // balas en el cargador (personajes con arma de fuego)
    // Lo que hizo este fotograma (para elegir la animación)
    float yawBefore = 0;
    float moveDir[2] = {0, 0};
    float strafeTime = 0, strafeSide = 1;
    float blockTime = 0;             // se cubre con el arma
    // Estado
    enum State { kIdle, kChase, kMelee, kShoot, kCover, kFlee, kDown, kDead, kBlock } state = kIdle;
    float stateTime = 0, think = 0, attackCd = 0, hitStun = 0;
    bool attackHitDone = false;
    int burst = 0;
    float goal[3] = {0, 0, 0};
    bool restrained = false, alert = false;
    uint32_t lastAttacker = 0;
    std::set<uint32_t> grudges;      // le han pegado: los ataca aunque no sean enemigos
    float downTime = 0;              // inconsciente (esencial)
    float moveSpeed = 0;             // de este fotograma (para la animación)
    float walk = 0;                  // anda por su cuenta (paquetes de IA) a esta velocidad
    bool off = false;                // desactivado (Disable) o escondido: ni pelea ni se le da
    float modelHeight = 120;         // alto del modelo sin escalar (para la vuelta de las criaturas)
    float scale = 1;
};

class CombatWorld : public CombatHooks {
public:
    CombatWorld(const EsmFile& esm, const GameData& data);
    ~CombatWorld() override;

    // Celda nueva del jugador (o nullptr al salir): registra sus personajes. La escena y la colisión siguen siendo
    // de quien las creó; el combate mueve las colocaciones de los suyos y sus cilindros.
    void setScene(CellScene* scene, CollisionWorld* cw);
    // Exterior: varias celdas a la vez. Se quita cada una antes de soltarla.
    void addArea(CellScene* scene, CollisionWorld* cw);
    void removeArea(const CellScene* scene);
    // Reloj de las animaciones de la escena (el de main.cpp) para las poses de reposo
    void setAnimTime(float t) { animTime_ = t; }
    // Antes de tick, cada fotograma
    void playerInput(const PlayerCombatInput& in);

    // --- CombatHooks
    void walking(uint32_t actor, float speed) override;
    void tick(float dt) override;
    void startCombat(uint32_t actor, uint32_t target) override;
    void stopCombat(uint32_t actor) override;
    void kill(uint32_t ref, uint32_t killer) override;
    void resurrect(uint32_t ref) override;
    void setEnemy(uint32_t factionA, uint32_t factionB);  // sin WorldQuery (f3info); con él manda GameWorld
    void setAlly(uint32_t factionA, uint32_t factionB);
    void setAlert(uint32_t actor, bool alert) override;
    void playerFired(uint32_t weapon, const float from[3], const float dir[3]) override;
    void setRestrained(uint32_t actor, bool on) override;
    bool isRestrained(uint32_t actor) override;
    void fireWeapon(uint32_t actor, uint32_t weapon, uint32_t target) override;
    void playerDies() override;
    void save(SaveWriter& w) override;  // src/world/savegame.cpp
    bool load(SaveReader& r) override;

    // --- Más para los guiones (si GameWorld quiere): GetHealthPercentage y la salud de un personaje
    float healthPercentage(uint32_t ref) const;  // 0-1 (-1 si no lo conoce)
    float health(uint32_t ref) const;
    void setHealth(uint32_t ref, float h);
    void addToFaction(uint32_t ref, uint32_t faction, int rank);  // sin WorldQuery (f3info)
    // Cambia el arma de un personaje (sus animaciones, la funda y el cargador van con ella). false si no puede.
    bool setActorWeapon(uint32_t ref, uint32_t weapon);

    // --- Jugador
    bool equipPlayerWeapon(uint32_t weap);  // false si no es un arma
    void unequipPlayerWeapon();
    const WeaponStats* playerWeapon() const { return playerWeapon_.formId ? &playerWeapon_ : nullptr; }
    int clip() const { return clip_; }
    int reserve() const;                      // munición fuera del cargador
    void addAmmo(uint32_t ammo, int count);   // sin ActorHooks (f3info)
    bool reloading() const { return reloadLeft_ > 0; }
    float playerHealth() const;
    float playerMaxHealth() const;
    void damagePlayer(float amount, uint32_t attacker, uint32_t weapon);
    // Destello rojo de la pantalla al recibir daño (0-1, baja solo)
    float damageFlash() const { return flash_; }
    bool playerDead() const { return playerDead_; }

    // --- Para pintar
    // Pose del esqueleto (espacio del actor) de una colocación que lleva el combate. false: la de siempre.
    bool actorPose(const CellScene* scene, int placement, std::vector<NifXform>& world);
    // La pose con la que se ha pintado (la de actorPose o la de reposo de la escena): con ella se coloca el arma
    void notePose(const CellScene* scene, int placement, const std::vector<NifXform>& world);
    // Armas de los personajes que se ven (las que se han posado con notePose), en la mano o en la funda
    void heldWeapons(std::vector<HeldWeapon>& out) const;
    const std::vector<CombatEffect>& effects() const { return effects_; }
    // Gesto del arma del jugador (para la mano en VR): retroceso 0-1 (baja solo) y recarga 0-1 (-1: no recarga)
    float playerRecoil() const { return recoil_; }
    float playerReloadProgress() const;
    // El jugador está dando un golpe con un arma de cuerpo a cuerpo (los que pelean con porra se cubren)
    bool playerSwinging() const { return swingLeft_ > 0; }

    // --- Salida (sonidos, vibración, que el mundo sepa que alguien se movió)
    std::function<void(uint32_t soun, const float* pos)> onSound;    // pos nullptr: 2D
    std::function<void(float amplitude, float seconds)> onHaptic;    // mando derecho
    std::function<void(uint32_t ref, const float pos[3], float yaw)> onActorMoved;
    std::function<void()> onPlayerDeath;

    // --- Diagnóstico (f3info combate)
    const std::vector<Combatant>& combatants() const { return actors_; }
    Combatant* combatant(uint32_t ref);
    const std::vector<std::string>& animReport() const { return animReport_; }

    // ------- Lo que usa la IA (combat_ai.cpp) -------
    struct Target {
        uint32_t ref = 0;
        float pos[3] = {0, 0, 0};   // pies
        float eye[3] = {0, 0, 0};
        float radius = 18;
        bool valid = false;
    };
    Target targetOf(uint32_t ref) const;
    bool hostileTo(const Combatant& a, uint32_t other) const;  // lo atacaría por sí mismo (o por rencor)
    int reaction(const Combatant& a, uint32_t other) const;    // 0 neutral, 1 enemigo, 2 aliado, 3 amigo
    bool canSee(const Combatant& a, const float eye[3]) const;
    void eyeOf(const Combatant& a, float out[3]) const;
    // Mueve hacia (dx, dy) normalizado a speed: esquiva paredes, sigue el suelo, no se mete en otros
    bool moveActor(Combatant& a, float dx, float dy, float speed, float dt);
    void faceTowards(Combatant& a, const float p[3], float dt);
    void meleeStrike(Combatant& a, uint32_t target);   // en el fotograma del golpe
    void rangedShot(Combatant& a, uint32_t target);
    void shoot(Combatant& a, const WeaponStats& w, uint32_t target, const float aimAt[3]);
    void playClip(Combatant& a, int clip, bool loop, float rate = 1, float fade = 0.2f, bool restart = false);
    // Personas con arma: la saca (animación) si no la tiene en la mano. true mientras dura la animación.
    bool drawWeapon(Combatant& a);
    // La guarda (animación); true mientras dura
    bool holsterWeapon(Combatant& a);
    // Recarga de un personaje con arma de fuego (animación y cargador lleno al acabar)
    void reloadActor(Combatant& a);
    // Hacia dónde andar para llegar a 'to' (navegación del mundo): dirección en dx, dy. Si no hay camino, recto.
    void steer(const Combatant& a, const float to[3], float& dx, float& dy);
    void sound(uint32_t soun, const float* pos) { if (soun && onSound) onSound(soun, pos); }
    float rnd();                                      // 0-1
    const std::vector<Combatant>& all() const { return actors_; }
    std::vector<Combatant>& all() { return actors_; }
    float playerPos(int i) const { return input_.feet[i]; }
    void say(const std::string& s) { if (log) log(s); }
    // Diagnóstico de animaciones (f3info combate --animaciones): cada animación que empieza un personaje
    std::function<void(const Combatant& a, int clip, const std::string& file)> onClip;
    void beginCombat(Combatant& a, uint32_t target);    // como startCombat, sin buscar
    float clockSeconds() const { return clock_; }

private:
    struct Projectile {
        float pos[3], vel[3];
        float life;
        float gravity;
        uint32_t owner, weapon, impactData;
        float damage, critDamage, critChance, limbMult;
    };
    struct StatsCache;
    void loadStats(Combatant& c, const Record& base);
    void registerScene(CellScene* scene, CollisionWorld* cw);
    // Contra todas las escenas
    bool rayWorld(const float o[3], const float dir[3], float maxDist, CollisionWorld::RayHit& hit,
                  const CellScene** scene = nullptr) const;
    bool groundAt(float x, float y, float zTop, float zBottom, float& z) const;
    bool clearLine(const float a[3], const float b[3]) const;
    void syncFromScene(Combatant& c);
    void writePlacement(Combatant& c);
    void updatePlayerWeapon(float dt);
    void fireOnce(const float from[3], const float dir[3]);
    // Rayo del jugador (o de un proyectil): pared o personaje más cercano. true si tocó algo.
    bool traceShot(const float from[3], const float dir[3], float maxDist, uint32_t owner, uint32_t weapon,
                   float damage, float critDamage, float critChance, float limbMult, uint32_t impactData);
    // Rayo contra los huesos de un personaje: distancia y parte
    bool hitBones(const Combatant& c, const float o[3], const float d[3], float maxDist, float radiusScale,
                  float& t, int& part);
    void updateMelee(float dt);
    void applyDamage(Combatant& v, float dmg, int part, uint32_t attacker, uint32_t weapon, float limbMult);
    void die(Combatant& v, uint32_t killer);
    // Con ActorHooks la salud de todos es su valor de actor (guiones, medicinas, veneno); sin ellos, la de aquí
    void readHealth(Combatant& c);
    // Daño de un golpe con habilidades, estado del arma, críticos y armadura. limb entra y sale.
    float strike(uint32_t attacker, uint32_t target, uint32_t weapon, bool melee, float damage, float critDamage,
                 float critChance, float& limb);
    void assistFriends(const Combatant& victim, uint32_t attacker);
    CombatEffect& effect(CombatEffect::Kind k, const float p[3], const float d[3], float life, float size);
    // Sonido y efecto del impacto en una pared o un objeto (según su material) o en un personaje
    void wallImpact(const float p[3], const float n[3], uint32_t impactData, const CellScene* scene, int placement);
    void bodyImpact(const float p[3], const float back[3], uint32_t impactData, const Combatant& c);
    ImpactMaterial materialAt(const CellScene* scene, int placement);
    Combatant* byPlacement(const CellScene* scene, int placement);
    void rebuildIndex();
    void setupHolster(Combatant& c, const ActorRig& rig);
    void restWorld(const Combatant& c, std::vector<NifXform>& world);
    int playerAmmoCount() const;
    void useAmmo(int n);

    const EsmFile& esm_;
    const GameData& data_;
    CombatAnimLibrary anims_;
    struct Area { CellScene* scene; CollisionWorld* cw; };
    std::vector<Area> areas_;
    std::vector<Combatant> actors_;
    std::map<std::pair<const CellScene*, int>, size_t> index_;     // colocación -> actors_
    std::map<std::pair<const CellScene*, int>, int> materials_;    // modelo -> ImpactMaterial
    std::map<uint32_t, std::map<uint32_t, int>> relOverride_;  // facción -> otra -> reacción (SetEnemy/SetAlly)
    std::map<uint32_t, std::map<uint32_t, int>> extraFactions_; // AddToFaction sin WorldQuery
    std::set<uint32_t> restrained_;
    std::map<uint32_t, float> healthKeep_;  // salud de los que se quedan en otras celdas
    std::vector<Projectile> projectiles_;
    std::vector<CombatEffect> effects_;
    std::vector<std::string> animReport_;
    PlayerCombatInput input_;
    bool haveInput_ = false;
    float animTime_ = 0, clock_ = 0;
    uint32_t rng_ = 0x2545F491u;
    // Jugador
    WeaponStats playerWeapon_;
    int clip_ = 0;
    std::map<uint32_t, int> ammo_;      // munición propia (sin ActorHooks)
    float shotCd_ = 0, reloadLeft_ = 0;
    bool triggerWas_ = false;
    float ownHealth_ = -1, ownMaxHealth_ = 200;
    float flash_ = 0, healthTimer_ = 0;
    std::map<uint32_t, WeaponStats> shotWeapons_;  // armas que dispara un guion
    bool playerDead_ = false;
    float prevTip_[3] = {0, 0, 0};
    bool havePrevTip_ = false;
    float swingLeft_ = 0, swingCd_ = 0;
    bool swingHit_ = false;
    float swingSpeed_ = 0;
    float recoil_ = 0;
};

}  // namespace f3
