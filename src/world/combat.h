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
#include <utility>
#include <vector>

#include "data/esm.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat_anim.h"
#include "world/combat_body.h"
#include "world/destruction.h"
#include "world/hooks.h"
#include "world/ragdoll.h"
#include "world/fx_burst.h"
#include "world/weapon.h"
#include "net/protocol.h"

namespace f3 {

class CollisionWorld;

enum BodyPart { kPartTorso, kPartHead, kPartLeftArm, kPartRightArm, kPartLeftLeg, kPartRightLeg, kPartCount };
const char* bodyPartName(int part);
float partMult(int part);  // cuánto se multiplica el daño en cada parte

// Luz pequeña que parpadea en las minas (la pinta la vista: android/combat_vr). Los fogonazos, impactos, explosiones y
// marcas van con los modelos del juego en CombatWorld::bursts() y marks().
struct CombatEffect {
    float pos[3] = {0, 0, 0};
    float age = 0, life = 0.06f;
    float size = 6;            // unidades
    float color[3] = {1, 0.2f, 0.1f};
};

// Arma que lleva un personaje, para pintarla: modelo del WEAP y dónde está (en la mano o en la funda). También lo
// demás que el combate pinta con un modelo del juego: granadas y misiles en vuelo, minas que pone el jugador,
// muñones de los miembros cortados y montones de ceniza.
struct IdleObject;
struct HeldWeapon {
    const CellScene* scene = nullptr;
    std::string model;         // MODL del arma ("Weapons\1HandPistol\10mmPistol.NIF")
    float m[16];               // modelo -> mundo (columnas, como Placement::m)
    uint32_t owner = 0;        // quién la lleva (0: va suelta)
};

// Lee el modelo de un HeldWeapon (ruta normalizada, "meshes\\...") como lo pintan las gafas y f3info. Con "#mochila"
// detrás, solo la mochila del arma; sin eso, el arma sin ella. Con "#forma:0", esa forma respecto a su nodo. Con "#sacada:1hm", desplegada como la deja 1hmequip.kf
// (unfoldWeapon): la porra de policía y la navaja automática vienen plegadas.
bool loadHeldModel(const GameData& data, const std::string& key, NifModel& out, std::string* why = nullptr);

// Lo que hace el jugador en este fotograma (las gafas o la simulación de f3info)
// Tiro de mano en VR. look es la dirección horizontal de la cabeza, aim el eje del arma.
void grenadeVelocity(float velocity[3], const float look[2], const float aim[3], float maxSpeed);

struct PlayerCombatInput {
    float feet[3] = {0, 0, 0};
    float eye[3] = {0, 0, 0};
    bool weaponPose = false;        // se sabe dónde está el arma en la mano
    float muzzle[3] = {0, 0, 0};    // boca del cañón (mundo)
    float aim[3] = {0, 1, 0};       // hacia donde apunta el cañón (unitario)
    float grip[3] = {0, 0, 0};      // empuñadura y punta del arma (cuerpo a cuerpo)
    float tip[3] = {0, 0, 0};
    // El cañón tal como se pinta, con el gesto del retroceso o la recarga (muzzle y aim van sin él: de ahí sale el tiro).
    // Aquí van el fogonazo y las llamas
    bool seen = false;
    float seenMuzzle[3] = {0, 0, 0}, seenAim[3] = {0, 1, 0};
    bool running = false;           // corre: se le nota más, también agachado
    float trigger = 0;              // gatillo derecho 0-1
    bool triggerBlocked = false;    // el gatillo está activando algo (puerta, objeto): no dispara
    bool reload = false;            // X
    bool vats = false;              // botón de V.A.T.S. (gatillo izquierdo)
    float stick[2] = {0, 0};        // stick derecho (en V.A.T.S. elige blanco y parte)
    // V.A.T.S. como el original (vatsClassic): stick izquierdo, A, B y hacia dónde mira la cabeza (en planta; 0: nada)
    float leftStick[2] = {0, 0};
    bool accept = false, back = false;
    float look[2] = {0, 0};
    bool grab = false;              // agarra con la mano derecha (mueve a los muertos)
    bool handPose = false;          // se sabe dónde está la mano derecha
    float hand[3] = {0, 0, 0};
    bool fight = true;              // puede pelear (DisablePlayerControls lo quita; de niño, sin arma de fuego, tampoco)
    // Las manos vacías, izquierda y derecha: sin arma pegan las dos, cada una con su gatillo apretado
    bool fistPose[2] = {false, false};
    float fist[2][3] = {};
    bool fistShut[2] = {false, false};  // sin mandos no hay gatillo: el puño cerrado de verdad
};

// Un personaje o criatura de la celda del jugador, con lo que el combate sabe de él
struct Combatant {
    // Solo para la copia del visitante. Nunca se escribe en la partida.
    float remotePos[3] = {}, remoteYaw = 0, remoteLeft = 0, remoteAt = -1, remoteAlive = 0;
    int remoteAction = -1;
    uint32_t remoteWeapon = 0;
    uint8_t beat = 0;                // la misma acción, otra vez (net/protocol.h). En el anfitrión, con beatT
    float beatT = 0;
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
    float aggroRadius = 0;           // AIDT, si está activado: a los neutrales y enemigos que entren en él, los avisa y ataca
    // A quién está avisando (0: a nadie), cuántos avisos lleva, segundos desde el último y hasta volver a mirar. No se guarda
    uint32_t warnAt = 0;
    int warnings = 0;
    float warnTime = 0, warnScan = 0;
    float speedMult = 1;             // SpeedMult de su ficha (ACBS), 1 = 100
    float armorWeight = 0;           // lo que pesa la ropa que lleva puesta
    int combatSkill = 50;
    std::vector<uint32_t> factions;  // de la base (y su plantilla)
    // Ataque: arma (personas) o daño de la criatura
    bool hasWeapon = false;
    WeaponStats weapon;
    int unarmedDamage = 2;
    // Las armas que lleva encima y con cuál pelea (combat_arms.cpp)
    struct Arm {
        WeaponStats w;
        float blastDamage = 0, blastRadius = 0;  // de la explosión de su proyectil
        float condition = 1;
        bool hasAmmo = true;
        int rounds = -1;                         // lo que quedó en el cargador al guardarla (-1: lleno)
    };
    std::vector<Arm> arms;
    enum : uint16_t { kIgnoreSelf = 0x20, kIgnoreGroup = 0x40, kIgnoreSpectators = 0x80 };
    uint16_t style = kIgnoreGroup | kIgnoreSpectators;  // CSTY: a quién no le importa alcanzar con una explosión
    int weaponRule = 0;              // CSTY: 0 cualquiera, 1 solo cuerpo a cuerpo, 2 solo a distancia
    float rangeMult = 1;             // CSTY: multiplica el alcance de las armas
    // Criaturas que usan armas (supermutantes, robots, torretas...). Las demás pelean como siempre, con lo suyo
    bool wielder = false;            // sabe pelear con alguna arma de las que lleva, o con las de los supermutantes
    bool bites = false;              // tiene golpes propios, sin arma
    bool immobile = false;           // ACBS: no se mueve del sitio (torretas)
    bool swims = true, flies = false;  // ACBS (combat_water.cpp)
    bool swimming = false;           // va nadando
    bool held = false;               // lo sostiene el agua: la altura de sus pies no es la del suelo
    float wetAt[3] = {1e30f, 0, 0};  // dónde se miró
    std::string animDir;             // carpeta de su esqueleto ("meshes\\creatures\\smspinebreaker\\")
    std::vector<std::string> specialAnims;  // KFFZ, en minúsculas
    std::vector<std::string> pieces;        // NIFZ: las piezas de su cuerpo; el arma incrustada puede venir en una
    NifXform nodeLocal;              // la boca de esa arma respecto a weaponNode (en su sitio si el nodo es del esqueleto)
    float shotDir[3] = {0, 1, 0};    // hacia dónde ha disparado: el fogonazo de las armas incrustadas en el cuerpo
    float eyeUp = kNoEye;            // altura del cañón sobre los pies de las que no se mueven (las del techo, negativa)
    static constexpr float kNoEye = 1e9f;
    float chestUp() const { return eyeUp < kNoEye ? eyeUp : height * 0.72f; }  // de dónde salen los tiros sin arma a la vista
    // Hasta dónde llega con un golpe, sin contar lo que abultan los dos
    float meleeReach() const { return creature && !hasWeapon ? 30.0f : 50.0f * (hasWeapon ? weapon.reach : 1.0f); }
    bool fixedWeapon = false;        // puesta a mano (setActorWeapon): no la cambia
    bool swapping = false;           // guardando una para sacar otra
    uint32_t nextArm = 0;
    float armTime = 0;               // segundos hasta volver a pensárselo
    uint32_t impactData = 0;         // IPDS de sus zarpazos o mordiscos (CREA)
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
    int gripNode = -1;               // hueso del que cuelga sacada (CombatAnimSet::grip; -1: el nodo Weapon tal cual)
    int holsterNode = -1;            // y guardada (CombatAnimSet::holster: pelvis, espalda con las largas...)
    bool servoArmor = false;         // lleva servoarmadura: guarda las armas largas más atrás
    float unfoldAt = -1, foldAt = -1;  // segundo de equip y de unequip en que el arma se despliega y se pliega; -1: no se pliega
    bool unfolded() const;           // ahora mismo está desplegada
    bool weaponShown = false;        // weaponM vale (se ha posado este personaje)
    float weaponM[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::string glove;               // las que se ponen en la mano (nudilleras): su modelo (gloveModel)...
    int gloveNode = -1;              // ...y el hueso del que cuelga (-1: no es de esas)
    int backpackNode = -1;           // hueso de la mochila de las armas pesadas (-1: el arma no tiene)
    float backpackM[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    int rounds = 0;                  // balas en el cargador (personajes con arma de fuego)
    // Lo que hizo este fotograma (para elegir la animación)
    float yawBefore = 0;
    float moveDir[2] = {0, 0};
    float strafeTime = 0, strafeSide = 1;
    // Cubrirse, según su CSTY: hasta dónde busca, con qué probabilidad (0-1), cuánto espera y cuánto dispara (s)
    float coverRadius = 2048, coverChance = 1, coverWait[2] = {2, 2}, fireFor[2] = {2, 2};
    float fireTime = -1, waitTime = 0;  // lo que le queda disparando; lo que espera a cubierto
    // Con los suyos (combat_group.cpp)
    float groupTime = 0, groupLast[3] = {0, 0, 0};
    int groupLevel = 0, searches = 0;   // cuánto saben del jugador; sitios donde ya ha mirado
    bool searching = false, scared = false;
    float lookAround = 0;               // segundos hasta mirar otra vez
    float pushOn = 0;                   // segundos en los que sigue el camino aunque roce un mueble (con preciseMoves, solo muebles)
    // Con preciseMoves, no avanza (runTo): dónde estaba y cuánto lleva sin alejarse de ahí; por qué lado rodea y cuánto le queda; cuántas
    // veces seguidas lo ha intentado; y cuánto falta para volver a probar un paso que no se podía dar
    float anchor[2] = {1e30f, 0}, blockedFor = 0;
    float detourTime = 0, detourSide = 1, blockedWait = 0;
    float way[2] = {0, 0}, wayAge = 1;  // hacia dónde fue el último paso y hace cuánto: contra una pared no va y viene en el sitio
    bool undoes(float dx, float dy, float mx, float my) const {
        // Un paso atrás solo vale si es hacia donde quiere ir
        return wayAge < 0.3f && mx * way[0] + my * way[1] < -0.3f && dx * way[0] + dy * way[1] > -0.5f;
    }
    int detours = 0;
    // Lo sólido que tiene cerca (movePrecise): se vuelve a buscar si sale de la zona, sube o baja, o si algo cambia
    std::vector<CollisionTri> close;
    float closeAt[3] = {0, 0, 0}, closeReach = -1;
    uint64_t closeKey = 0;
    bool running = false;               // lo mueve runTo: solo entonces rodea o pasa por los muebles, no al dar un paso de lado
    bool squeeze = false;               // cerca de un punto del camino, que va pegado a las esquinas: encogido, para llegar
    float goalTime = 0, stuckTime = 0;  // segundos para llegar a goal; los que lleva sin poder moverse
    float threatTime = 0, fleeWait = 0; // cuándo repasa si huir; cuánto lleva escondido
    // Granadas y curas (combat_items.cpp)
    enum Flush : uint8_t { kFlushNo, kFlushReady, kFlushDone } flush = kFlushNo;  // una por cada vez que se esconde
    bool inSight = true, seenOnce = false, throwing = false, thrown = false;
    float hidden = 0, lookTime = 0, flushTime = 0;  // segundos sin verlo; hasta volver a mirar; hasta repasar la granada
    uint32_t sightOf = 0;            // seesTarget: a quién miró, qué vio y cuánto falta para volver a mirar
    bool sight = false;
    float sightTime = 0;
    uint32_t watching = 0;           // de quién son inSight, hidden y seenAt
    float seenAt[3] = {0, 0, 0}, throwAt[3] = {0, 0, 0};
    uint32_t aiding = 0;             // ALCH que se está poniendo
    float aidTime = 0;               // segundos hasta poder tomarse otra cosa
    float blockTime = 0;             // se cubre con el arma
    float aimPitch = 0;              // inclina la columna hacia el blanco (rad, + arriba)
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
    float senseTime = 0;             // desde la última vez que miró si nota al jugador (detection.cpp)
    float walk = 0;                  // anda por su cuenta (paquetes de IA) a esta velocidad
    bool off = false;                // desactivado (Disable) o escondido: ni pelea ni se le da
    float modelHeight = 120;         // alto del modelo sin escalar (para la vuelta de las criaturas)
    float scale = 1;
    // Partes del cuerpo (BPTD): tullidas (limb[] a 0), cortadas o reventadas
    std::shared_ptr<const BodyPartData> bodyParts;
    uint32_t limbsGone = 0;          // un bit por GameLimb
    int lastHitLimb = -1, killLimb = -1;
    float lastDamage = 0;
    uint32_t lastWeapon = 0;
    bool lastCrit = false, lastExplosive = false;
    uint8_t crippledSaid = 0;        // partes tullidas ya contadas en el registro
    bool vatsTarget = true;          // SetVATSTarget
    float push[2] = {0, 0};          // empujón (PushActorAway, explosiones): unidades/s, se frena solo
    float pushTime = 0;
    bool ashed = false;              // hecho ceniza o baba (no se pinta su cuerpo)
    std::string ashModel;
    std::vector<HeldWeapon> props;   // lo que tiene en la mano mientras hace un gesto (IdlePlayer::objects)
    std::vector<HeldWeapon> gore;    // muñones (se colocan al posarlo)
    std::shared_ptr<Ragdoll> ragdoll;  // muerto que cae con física (o que ya cayó: congelada, guarda su postura)
    bool crippled(int part) const { return limb[part] <= 0; }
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
    // Altura del terreno en (x, y). En el exterior el terreno no está en la colisión de las celdas (es un campo de
    // alturas): sin esto, en campo abierto nadie tiene suelo y no puede dar un paso.
    std::function<bool(float x, float y, float& z)> terrain;
    // Ajuste Solid NPCs in Combat. false: un solo rayo delante, como siempre. true: el cuerpo entero (movePrecise)
    static inline bool solidByDefault = true;  // las pruebas del PC pueden pedir el otro (F3_SOLIDOS=0)
    bool preciseMoves = solidByDefault;
    // Reloj de las animaciones de la escena (el de main.cpp) para las poses de reposo
    void setAnimTime(float t) { animTime_ = t; }
    // Antes de tick, cada fotograma
    void playerInput(const PlayerCombatInput& in);

    // --- CombatHooks
    void walking(uint32_t actor, float speed) override;
    // El agua (combat_water.cpp)
    float wade(uint32_t actor) override {
        const Combatant* c = combatant(actor);
        return !c || c->swims || c->flies ? 0 : floatDepth(*c) * 0.9f;  // un poco menos: que no se quede a medio paso de lo hondo
    }
    bool sinks(uint32_t actor, const float pos[3]) override;
    float waterLine(uint32_t actor, const float pos[3]) override;
    void tick(float dt) override;
    void collectActors(int seat, const float* eye, f3net::Actors& frame) override;
    void applyActors(const f3net::Actors& frame) override;
    void visitFight(int seat, const f3net::Pose* peer, bool guest, bool busy, std::vector<f3net::Fight>& events) override;
    void resetVisitFight(int seat) override;
    void visitLook(bool only) override { lookOnly_ = only; }
    bool visitorArmed() const override { return frozen_ && !lookOnly_ && guests_[0].place && !fell_ && !busy_ && !guests_[0].away; }
    bool visitorFell() const override { return fell_; }
    void visitorUp() override { fell_ = false; }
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
    int vatsMode() override { return vatsMode_; }
    void setVatsTarget(uint32_t ref, bool on) override;
    bool isLimbGone(uint32_t ref, int limb) override;
    int hitLocation(uint32_t ref) override;
    int killingBlowLimb(uint32_t ref) override;
    void pushActorAway(uint32_t ref, uint32_t from, float force) override;
    void attachAshPile(uint32_t ref, uint32_t base) override;
    void disableAllMines(uint32_t ref) override;
    void explode(uint32_t expl, const float pos[3], uint32_t owner) override;
    void objectStage(uint32_t ref, const float pos[3], int stage, uint32_t explosion, uint32_t owner) override;  // combat_objects.cpp
    // Lo que una animación (PlayGroup) ha movido cada forma de una colocación, o nullptr: el fuego de un helicóptero va con él
    std::function<const std::vector<NifXform>*(const CellScene* scene, int placement)> objectDeltas;
    int detectionLevel(uint32_t actor, uint32_t target) override;  // detection.cpp
    int knockedState(uint32_t ref) override;
    std::string animFolder(uint32_t ref) override;
    bool alerted(uint32_t ref) override;
    bool cowering(uint32_t ref) override;
    bool taunt(uint32_t ref, const std::string& kf) override;
    int friendHits(uint32_t ref) override { auto it = friendHits_.find(ref); return it == friendHits_.end() ? 0 : it->second; }
    bool attacked(uint32_t ref) override { return attacked_.count(ref) != 0; }
    int playerAction(bool* active) override {
        if (active) *active = lastAction_ && clock_ - actionTime_ < 0.6f;
        return lastAction_;
    }
    void notePlayerAction(int action) override { lastAction_ = action, actionTime_ = clock_; }
    bool facingUp(uint32_t ref) override;
    bool leftUp(uint32_t ref) override;
    void screenBlood(int amount) override { flash_ = std::max(flash_, std::min(1.0f, 0.25f + amount / 40.0f)); }
    void rumble(float amplitude, float seconds) override { if (onHaptic) onHaptic(amplitude, seconds); }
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
    int thrownLeft() const;                   // granadas o minas de las que lleva en la mano: son objetos, no munición
    void addAmmo(uint32_t ammo, int count);   // sin ActorHooks (f3info)
    bool reloading() const { return reloadLeft_ > 0; }
    float playerHealth() const;
    float playerMaxHealth() const;
    void damagePlayer(float amount, uint32_t attacker, uint32_t weapon);
    bool playerSheltered = false;      // dentro del Vertibird: ahí no le dan
    float byPlayer = 1, toPlayer = 1;  // dificultad: por cuánto va el daño que hace y el que le hacen los demás
    // Destello rojo de la pantalla al recibir daño (0-1, baja solo)
    float damageFlash() const { return flash_; }  // borde de la vista al recibir un golpe (0 a 1)
    bool playerDead() const { return playerDead_; }
    // Vuelve a la vida (SEGUIR AQUÍ en el menú de la muerte): puede volver a morir
    void revivePlayer();

    // --- Detección y sigilo (detection.cpp). Niveles como GetDetectionLevel: 0 no lo ve, 1 lo nota, 2 lo ha
    // perdido, 3 lo ve.
    enum { kUnseen = 0, kNoticed = 1, kLost = 2, kSeen = 3 };
    // El indicador del jugador agachado, como los cuatro del juego: DETECTED es que le ve quien no le es hostil (un robo tendría
    // testigo); CAUTION, que un enemigo lo nota o lo busca; DANGER, que lo ve
    enum Stealth { kHidden = 0, kDetected = 1, kCaution = 2, kDanger = 3 };
    int playerDetection() const { return playerDetect_; }
    float playerLight() const { return playerLight_; }       // 0-1.5, la luz donde está el jugador
    void overrideLight(float l) { lightOverride_ = l; }
    // Pruebas: pone a un personaje en un sitio y mirando hacia yaw (también su colocación en la escena)
    void placeActor(uint32_t ref, const float pos[3], float yaw) {
        if (Combatant* c = combatant(ref)) c->pos[0] = pos[0], c->pos[1] = pos[1], c->pos[2] = pos[2], c->yaw = yaw, writePlacement(*c);
    }      // pruebas (f3info sigilo); < 0: la de la escena
    // Un ruido del jugador (disparo, explosión): loudness como el medidor (100 lo oye seguro), range unidades
    void makeNoise(const float pos[3], float loudness, float range);
    // Dónde lo vio u oyó por última vez (lo busca allí)
    bool lastKnown(uint32_t actor, float out[3]) const;
    static const char* detectionName(int level);
    // Cuánto lo nota ahora, como el medidor
    float detectScore(const Combatant& a, bool& sight, bool& heard) const;
    void seed(uint32_t s) { rng_ = s ? s : 1; }  // para repetir una prueba con otro azar
    // A quién nota el jugador (la brújula), del más cercano al más lejano. Se repasa a uno por fotograma
    struct Sensed { uint32_t ref = 0; float pos[3] = {0, 0, 0}; float dist = 0; bool hostile = false; };
    std::vector<Sensed> sensed() const;
    // De qué enemigo enseñar la salud (world/compass.h): al que apunta el arma; si no, al que se mira; y un rato más, el
    // último al que se ha apuntado o herido. look: hacia dónde mira la cabeza (unitario). false: a ninguno
    struct Watched { uint32_t ref = 0; std::string name; float health = 0; bool hostile = false; };  // health: 0 a 1
    bool watchedFoe(float dt, const float eye[3], const float look[3], Watched& out);

    // --- Para pintar
    // Pose del esqueleto (espacio del actor) de una colocación que lleva el combate. false: la de siempre.
    bool actorPose(const CellScene* scene, int placement, std::vector<NifXform>& world);
    // La pose con la que se ha pintado (la de actorPose o la de reposo de la escena): con ella se coloca el arma
    // objects: lo que lleva en la mano por el gesto que está haciendo, si es que hace alguno
    void notePose(const CellScene* scene, int placement, const std::vector<NifXform>& world, const std::vector<IdleObject>* objects = nullptr);
    // El nodo Weapon de un personaje con esa pose (espacio del actor): en la mano, en la funda o cambiando de una a otra
    // Cuándo se despliega y se pliega (-1: nunca) un arma de cuerpo a cuerpo con esas animaciones
    std::pair<float, float> foldTimes(const std::string& model, const CombatAnimSet& s);
    const std::string& backpackBone(const std::string& model);
    std::map<std::string, std::string> backpacks_;
    std::map<std::string, std::pair<float, float>> folds_;  // foldTimes por modelo
    NifXform weaponPlace(const Combatant& c, const std::vector<NifXform>& world) const;
    // Armas de los personajes que se ven (las que se han posado con notePose), en la mano o en la funda
    std::string nameOfClip(const Combatant& c) const { return c.anim.cur ? anims_.nameOf(c.anim.cur.get()) : "reposo"; }  // diagnóstico
    void heldWeapons(std::vector<HeldWeapon>& out) const;
    const std::vector<CombatEffect>& effects() const { return effects_; }
    // Disparos, impactos, explosiones y sangre, con los modelos del juego (combat_fx.cpp)
    BurstFx& bursts() { return bursts_; }
    BurstMarks& marks() { return marks_; }
    void cutLimb(uint32_t ref, int limb);  // para f3info
    const CellScene* lightScene() const { return areas_.empty() ? nullptr : areas_.front().scene; }
    // Gesto del arma del jugador (para la mano en VR): retroceso 0-1 (baja solo) y recarga 0-1 (-1: no recarga)
    float playerRecoil() const { return recoil_; }
    float playerReloadProgress() const;
    // Punto rojo: dónde daría ahora un tiro del jugador, con la misma cuenta que el disparo (el centro de la dispersión).
    // false: no lleva un arma de fuego lista (recargando, en V.A.T.S., sin poder pelear) o no daría en nada
    struct AimDot {
        float pos[3] = {0, 0, 0};
        uint32_t ref = 0;          // el personaje en el que da (0: pared, objeto o tierra)
        int part = 0;
    };
    bool playerAimDot(AimDot& out);
    // El jugador está dando un golpe con un arma de cuerpo a cuerpo (los que pelean con porra se cubren)
    bool playerSwinging() const { return swingLeft_ > 0; }

    // --- V.A.T.S. (combat_vats.cpp). Con el botón se entra (el mundo se para: timeScale 0), se elige blanco y parte
    // apuntando o con el stick, el gatillo pone disparos en la cola (cuestan puntos de acción) y el botón otra vez
    // los dispara a cámara lenta. Sin cola, el botón sale.
    struct VatsPart {
        int limb = 0;           // GameLimb
        std::string name;
        float chance = 0;       // 0-1
        float pos[3] = {0, 0, 0};
        float base = 0;         // sin lo que suma Concentrated Fire por los que ya hay en la cola
    };
    struct VatsTarget {
        uint32_t ref = 0;
        std::string name;
        float dist = 0;
        std::vector<VatsPart> parts;
    };
    struct VatsShot {
        uint32_t ref = 0;
        int limb = 0;
        float chance = 0, cost = 0;
    };
    // Como en el original: se elige en el blanco que flota delante (world/vats_view.h). Stick derecho, blanco; izquierdo,
    // parte; gatillo, disparo a la cola; A, disparar; B, quitar el último o salir.
    bool vatsClassic = false;
    void vatsTurn(int dir);             // al blanco de al lado, a la derecha (1) o a la izquierda (-1)
    void vatsStep(float x, float y);    // a la parte que queda hacia ahí, vista desde el jugador
    bool vatsCanAdd() const;            // llegan los puntos y la parte elegida se puede acertar
    void vatsUndo();                    // quita el último de la cola; sin cola, sale
    // El cuerpo de un blanco tal como se ve
    struct VatsBody {
        const NifModel* model = nullptr;
        const ActorRig* rig = nullptr;
        const BodyPartData* parts = nullptr;
        const float* place = nullptr;   // actor -> mundo, en columnas
        float center[3] = {0, 0, 0};
        std::vector<NifXform> world;    // huesos, en el espacio del actor
    };
    bool vatsBody(uint32_t ref, VatsBody& out) const;
    bool vatsEnter();                   // false (y lo dice el registro): sin arma, sin blancos o sin puntos
    void vatsCancel();
    void vatsSelect(int dTarget, int dPart);
    bool vatsAddShot();                 // al blanco y parte elegidos; false si no llegan los puntos
    void vatsExecute();
    const std::vector<VatsTarget>& vatsTargets() const { return vatsTargets_; }
    int vatsTargetIndex() const { return vatsT_; }
    int vatsPartIndex() const { return vatsP_; }
    const std::vector<VatsShot>& vatsShots() const { return vatsShots_; }
    float actionPoints() const;
    float maxActionPoints() const;
    float vatsPointsLeft() const;       // puntos menos los de la cola
    // Velocidad del mundo: 1 normal, 0 eligiendo en V.A.T.S., 0.3 disparando (main.cpp multiplica dt)
    // (0 también mientras la cámara sigue una bala)
    static constexpr float kFireScale = 0.3f;
    float timeScale() const {
        if (vatsMode_ == 2) return bullet_.phase == BulletFlight::kLeave || bullet_.phase == BulletFlight::kFly ? 0.0f : kFireScale;
        return vatsMode_ == 1 ? 0.0f : 1.0f;
    }

    // Cámara que sigue la bala (combat_bullet.cpp)
    int bulletCamera = 0;               // 0 no, 1 solo el tiro que mata (y los misiles), 2 todos
    struct BulletView {
        bool on = false;                // se pinta desde pos y no desde el jugador
        int shot = 0;                   // cambia con cada bala: la sala se vuelve a encarar hacia dir
        float pos[3] = {0, 0, 0}, dir[3] = {0, 1, 0};
        float bullet[3] = {0, 0, 0};
        float tunnel = 0;               // bordes a oscuras, 0 a 1: mientras se mueve
        float fade = 0;                 // negro, 0 a 1 (también justo antes y después)
    };
    const BulletView& bulletView() const { return bulletView_; }
    // Dónde queda la sala (su suelo y su giro, como los del jugador) para que la cabeza (metros, STAGE) caiga en pos
    // mirando hacia dir. Solo se gira en horizontal
    static void bulletRoom(const BulletView& v, const float head[3], float headYaw, float floor[3], float& yaw);
    bool bulletFlying() const { return bullet_.phase == BulletFlight::kFly; }
    bool bulletBusy() const { return bullet_.phase != BulletFlight::kNone; }
    // Fuera la cámara ya mismo y la vista al jugador. land: la bala que iba volando da (ya se ha disparado); si no, se pierde
    void bulletStop(bool land);
    void playerArrived();  // aparece en otro sitio: fuera V.A.T.S. y su cámara
    void bulletTick(float dt);          // cada fotograma, con tiempo de verdad (0 con un menú delante)

    // --- Explosivos (combat_explosive.cpp)
    struct Mine {
        CellScene* scene = nullptr;
        int placement = -1;              // la del mundo; -1: la ha puesto el jugador (la pinta el combate)
        uint32_t ref = 0, owner = 0;     // ref: la del mundo (0: no la lleva); owner visitorRef: de un invitado
        float power = 1;                 // y por cuánto multiplica el daño
        WeaponStats weapon;
        float pos[3] = {0, 0, 0};
        float armTime = 0;               // segundos hasta que se arma (las que pone el jugador)
        float alarm = -1;                // >= 0: pita y explota cuando llega a 0
        float blink = 0;
        bool off = false;                // desactivada (DisableAllMines o recogida)
    };
    const std::vector<Mine>& mines() const { return mines_; }
    int explosions() const { return explosionCount_; }

    // --- Salida (sonidos, vibración, que el mundo sepa que alguien se movió)
    std::function<void(uint32_t soun, const float* pos)> onSound;    // pos nullptr: 2D
    std::function<void(float amplitude, float seconds)> onHaptic;    // mando derecho
    std::function<void(float amplitude, float seconds)> onLeftHaptic;
    std::function<void(float amplitude, float seconds)> onShake;     // golpe o explosión: los dos mandos (la cámara, nunca)
    std::function<void(uint32_t imad, float strength)> onImageEffect;  // explosión cerca: su efecto de imagen, 0 a 1
    std::function<void(uint32_t ref, const float pos[3], float yaw)> onActorMoved;
    std::function<void()> onPlayerDeath;

    // --- Caída con física de los muertos (combat_ragdoll.cpp). Límites para que gaste poco: solo cerca del jugador,
    // pocos a la vez, y cada uno se congela en cuanto se para. Los demás caen con la animación de siempre.
    struct RagdollLimits {
        bool on = true;
        int maxActive = 3;            // cayendo a la vez
        float maxDistance = 1500;     // del jugador, unidades (~21 m)
    };
    RagdollLimits ragdollLimits;
    struct RagdollStats {
        int active = 0;               // moviéndose ahora
        double lastUs = 0, worstUs = 0, totalUs = 0;  // coste por fotograma con alguno moviéndose (microsegundos)
        int frames = 0;
        int started = 0, animated = 0;  // muertos con física y con la animación
    };
    const RagdollStats& ragdollStats() const { return ragdollStats_; }
    bool grabbingBody() const { return grabbed_ != 0; }

    // --- Diagnóstico (f3info combate)
    const float* lastShot() const { return shotEnd_; }  // dónde acabó el último tiro
    bool steadyShots = false;                            // pruebas: los del jugador salen sin dispersión
    const std::vector<Combatant>& combatants() const { return actors_; }
    Combatant* combatant(uint32_t ref);
    const Combatant* combatant(uint32_t ref) const { return const_cast<CombatWorld*>(this)->combatant(ref); }
    const std::vector<std::string>& animReport() const { return animReport_; }

    // ------- Lo que usa la IA (combat_ai.cpp) -------
    struct Target {
        uint32_t ref = 0;
        float pos[3] = {0, 0, 0};   // pies
        float eye[3] = {0, 0, 0};
        float radius = 18;
        bool valid = false;
    };
    // Solo se usa al apuntar. El objetivo persistente sigue siendo el grupo del jugador.
    static constexpr uint32_t kVisitor = 0xFFFFFFFEu;  // el primer invitado, y el segundo, el número de antes
    static constexpr int kGuests = f3net::kGuests;
    static constexpr uint32_t visitorRef(int seat) { return kVisitor - uint32_t(seat); }
    static constexpr bool isVisitor(uint32_t ref) { return ref <= kVisitor && ref > kVisitor - uint32_t(kGuests); }
    static constexpr uint32_t groupOf(uint32_t ref) { return isVisitor(ref) ? 0x14u : ref; }  // para los demás son del grupo del jugador
    Target targetOf(uint32_t ref) const;
    uint32_t preferVisitor(const Combatant& a);  // a cuál de ellos antes que al jugador; 0: a ninguno
    // Una torreta de agresividad 0 no es pacífica: vigila lo que tiene cerca (RobCo, el Capitolio, las de 768 y 384)
    // Radio de agresión (AIDT): los pacíficos (agresividad 0) avisan al neutral o enemigo que entra en él y, si no se va o se
    // acerca a la mitad, lo atacan (combat_ai.cpp, warnThink). Los agresivos (1), igual con los neutrales: las cucarachas del
    // Refugio 101 y las patrullas de los Outcasts; a sus enemigos los atacan nada más verlos. Los de más, a todos
    static bool guards(const Combatant& a) { return a.aggression <= 1 && a.aggroRadius > 0; }
    bool wary(const Combatant& a, uint32_t other) const;  // la brújula lo pinta hostil
    bool trespassed(const Combatant& a, uint32_t other) const;  // y además lo tiene dentro del radio
    uint32_t warningAt(uint32_t ref) override;
    bool wouldAttack(const Combatant& a, uint32_t other) const;  // por el trato y su agresividad, sin mirar la distancia
    bool hostileTo(const Combatant& a, uint32_t other) const;  // lo atacaría por sí mismo (o por rencor)
    int reaction(const Combatant& a, uint32_t other) const;    // 0 neutral, 1 enemigo, 2 aliado, 3 amigo
    bool canSee(const Combatant& a, const float eye[3]) const;
    // Lo mismo contra su blanco, mirando unas diez veces por segundo en vez de en cada fotograma
    bool seesTarget(Combatant& a, const Target& t, float dt);
    // El terreno del exterior (combat_terrain.cpp): dónde da un rayo en él, y si tapa la recta entre dos puntos
    bool rayTerrain(const float o[3], const float dir[3], float maxDist, CollisionWorld::RayHit& hit) const;
    // Los triángulos del terreno que hay en una caja: no están en la colisión de las celdas
    void terrainIn(const float lo[3], const float hi[3], std::vector<CollisionTri>& out) const;
    bool terrainBetween(const float a[3], const float b[3]) const;
    void eyeOf(const Combatant& a, float out[3]) const;
    // Mueve hacia (dx, dy) normalizado a speed: esquiva paredes, sigue el suelo, no se mete en otros
    bool moveActor(Combatant& a, float dx, float dy, float speed, float dt);
    // Elige arma para esa distancia de vez en cuando. true mientras guarda la que lleva para cambiar
    bool chooseArm(Combatant& a, float dist, float dt);
    float armScore(const Combatant& a, const Combatant::Arm& m) const;  // daño por segundo estimado
    uint32_t bestArm(const Combatant& a, float dist) const;             // 0: los puños. dist < 0: sin objetivo
    float runSpeed(const Combatant& a) const;          // unidades/s corriendo (combat_speed.cpp)
    void faceTowards(Combatant& a, const float p[3], float dt);
    void meleeStrike(Combatant& a, uint32_t target);   // en el fotograma del golpe
    void rangedShot(Combatant& a, uint32_t target);
    void shoot(Combatant& a, const WeaponStats& w, uint32_t target, const float aimAt[3]);
    void playClip(Combatant& a, int clip, bool loop, float rate = 1, float fade = 0.2f, bool restart = false);
    // Capa de abajo (moverse) mientras arriba sigue una acción (recargar, disparar...); clip < 0 la apaga
    void playBase(Combatant& a, int clip, float rate = 1);
    // Personas con arma: la saca (animación) si no la tiene en la mano. true mientras dura la animación.
    bool drawWeapon(Combatant& a);
    // La guarda (animación); true mientras dura
    bool holsterWeapon(Combatant& a);
    // Recarga de un personaje con arma de fuego (animación y cargador lleno al acabar)
    void reloadActor(Combatant& a);
    // Lo que hacen juntos (combat_group.cpp)
    int groupDetection(Combatant& a, float last[3]);    // cuánto saben del jugador entre todos, y dónde estaba
    bool searchSpot(Combatant& a, const float around[3]);
    float strengthOf(uint32_t ref) const;
    float threatRatio(const Combatant& a, uint32_t target) const;
    bool wantsToFlee(Combatant& a, uint32_t target);
    bool fleeSpot(Combatant& a, const Target& t);
    bool coverSpot(Combatant& a, const Target& t);
    bool launchSafe(const Combatant& a, const float at[3], uint32_t target) const;  // su arma no explota encima de nadie
    // Lo que gastan (combat_items.cpp)
    bool hasRounds(const Combatant& a) const;           // le queda munición para recargar
    void spendRounds(Combatant& a);                     // las de un disparo
    bool grenadeThink(Combatant& a, const Target& t, float dt);  // true: está lanzando una
    bool aidThink(Combatant& a, float dt);              // true: se está poniendo un estimulante
    int grenadesThrown() const { return grenadesThrown_; }
    int aidsTaken() const { return aidsTaken_; }
    // Hacia dónde andar para llegar a 'to' (navegación del mundo): dirección en dx, dy. Si no hay camino, recto.
    bool steer(const Combatant& a, const float to[3], float& dx, float& dy);  // true: por un camino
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
    // Pelear juntos, de visita (combat_visit.cpp). El anfitrión tiene hasta dos invitados; para un invitado, guests_[0] es el anfitrión
    struct Guest {
        Target at;
        uint32_t place = 0;            // 0: no están en el mismo sitio
        float nextShot = 0;
        bool away = false, told = false;
        std::vector<f3net::Fight> out, later;
        std::vector<f3net::SeenShot> seen;
    } guests_[kGuests];
    int acting_ = 0;                   // de cuál es lo que se resuelve ahora (visitorActs_)
    bool visited() const { return guests_[0].place || guests_[1].place; }
    bool guestNear() const { return guests_[0].at.valid || guests_[1].at.valid; }
    void act(int seat, float power) { acting_ = seat, visitorPower_ = power, visitorActs_ = true; }
    bool busy_ = false, fell_ = false;
    bool lookOnly_ = false;            // el invitado es Port Dev, que solo mira
    bool visitorActs_ = false;         // lo que se resuelve ahora lo ha hecho el invitado
    float visitorPower_ = 1;
    bool visitorCrit_ = false, quietBlast_ = false;
    uint32_t shotRef_ = 0;             // a quién le ha dado el último tiro del invitado en su copia
    std::map<uint32_t, float> shown_, askedFor_;
    void visitTick(float dt);
    void sendVisit(f3net::Fight e, int only = -1, int except = -1);  // a los dos, a uno, o a todos menos uno
    void takeGuest(const f3net::Fight& e);
    void takeHost(const f3net::Fight& e);
    void receiveShot(const f3net::Fight& e);
    void receiveSwing(const f3net::Fight& e);
    bool guestMayAct(const WeaponStats& w, const float from[3]);
    bool visitorMayHurt(const Combatant& c);
    float visitPower(const WeaponStats& w, float damage, uint32_t target, bool& critical);
    void guestShot(const WeaponStats& w, const float from[3], const float dir[3], float spread);
    void guestSwing(const WeaponStats& w, const Combatant& c, int part, float k, const float at[3]);
    void hitVisitor(uint32_t visitor, uint32_t attacker, uint32_t weapon, float damage, bool melee);
    void visitorDeath(Combatant& a, const f3net::ActorState& s, bool live);
    void noteShot(uint32_t who, const WeaponStats& w, const float from[3], const float to[3], int except = -1);
    const WeaponStats* weaponOf(uint32_t form);
    struct Projectile {
        int seat = 0;                // de cuál de los invitados
        bool visitor = false;        // del invitado. En su copia, del anfitrión o de los enemigos: solo se ve
        bool crit = false;
        float power = 1;             // del invitado: por cuánto multiplica el daño
        float pos[3], vel[3];
        float life;
        float gravity;
        uint32_t owner, weapon, impactData;
        float damage, critDamage, critChance, limbMult;
        uint32_t explosion = 0;      // EXPL al tocar algo (misiles) o al acabarse el tiempo (granadas)
        bool bounce = false;         // granada: rebota y explota por tiempo
        std::string model;           // se pinta (granadas, misiles)
        float spin = 0;
        BurstFx::Handle burst = 0;   // lo que vuela, con su estela y su brillo
    };
    void noteThrow(const Projectile& p);
    void projectileBlast(const Projectile& p, const float at[3]);
    struct StatsCache;
    void loadStats(Combatant& c, const Record& base);
    // Armas de los personajes (combat_arms.cpp)
    bool npcCanUse(const WeaponStats& w) const;
    void addArm(const Combatant& a, std::vector<Combatant::Arm>& to, uint32_t form);  // si sabe usarla
    bool canWield(const Combatant& a, const WeaponStats& w);
    // Las animaciones que le tocan con lo que tiene en la mano
    std::shared_ptr<const CombatAnimSet> animsFor(const Combatant& a, std::shared_ptr<const KfAnim> idle);
    void refreshArms(Combatant& a);
    void wield(Combatant& a, uint32_t form);  // 0: a puñetazos
    bool spendsAmmo(const Combatant& a) const;
    bool sameSide(const Combatant& a, uint32_t other) const;
    bool blastSafe(const Combatant& a, float radius, const float at[3], uint32_t target) const;
    bool throwArc(const float from[3], const float to[3], const WeaponStats& w, float vel[3]) const;
    void throwFrom(const Combatant& a, float out[3]) const;
    const Combatant::Arm* grenadeOf(const Combatant& a) const;
    bool canThrowAt(const Combatant& a, const Combatant::Arm& m, const float at[3], uint32_t target) const;
    void throwGrenade(Combatant& a);
    struct Aid { float heals = 0; uint32_t sound = 0; };
    const Aid& aidOf(uint32_t form);
    void takeAid(Combatant& a, uint32_t form);
    std::map<uint32_t, Aid> aids_;
    int grenadesThrown_ = 0, aidsTaken_ = 0;
    const ActorRig* rigOf(const Combatant& c) const;
    void registerScene(CellScene* scene, CollisionWorld* cw);
    // Contra todas las escenas
    // Lo que para un disparo: los objetos y, en el exterior, el terreno (scene se queda en nullptr si da en la tierra)
    bool rayWorld(const float o[3], const float dir[3], float maxDist, CollisionWorld::RayHit& hit,
                  const CellScene** scene = nullptr) const;
    // Solo los objetos: para andar, que una cuesta no es una pared
    bool rayObjects(const float o[3], const float dir[3], float maxDist, CollisionWorld::RayHit& hit,
                  const CellScene** scene = nullptr) const;
    void lieOnSlope(const Combatant& c, const ActorRig& rig, CombatAnimState& st) const;
    bool groundAt(float x, float y, float zTop, float zBottom, float& z) const;
    // Moverse sin atravesar nada (movePrecise): el hueco entre el eje del cuerpo, de pie en (x, y, z), y lo sólido más cercano
    // (como mucho reach); si yendo hasta ahí en línea recta cruza una pared; y el suelo de un paso
    bool movePrecise(Combatant& a, float dx, float dy, float speed, float dt);
    static void bodySpan(const Combatant& a, float& lo, float& hi);
    float bodyGap(const Combatant& a, float x, float y, float z, float reach, float near[2]) const;
    bool crossesWall(const Combatant& a, float x, float y) const;
    bool stepGround(const Combatant& a, float x, float y, float& z) const;
    bool clearLine(const float a[3], const float b[3]) const;
    static float floatDepth(const Combatant& a);  // lo que quedan sus pies bajo la superficie al nadar
    bool waterAt(float x, float y, float zTop, float& z) const;
    void noteWater(Combatant& a);
    // Un paso a (x, y), con el suelo en z (ground: lo hay): deja en z la altura de sus pies. false: no puede entrar ahí
    bool waterStep(const Combatant& a, float x, float y, float dt, float& z, bool& ground) const;
    void riseAfloat(Combatant& a, float dt);
    void syncFromScene(Combatant& c);
    void writePlacement(Combatant& c);
    void updatePlayerWeapon(float dt);
    void fireOnce(const float from[3], const float dir[3]);
    void fireRounds(const WeaponStats& w, const float from[3], const float dir[3], float spread, bool visitor);
    // Ayuda al apuntar: true si ha torcido dir
    bool autoAim(const float from[3], float dir[3]) const;
    // Lo primero que toca un disparo: pared o personaje
    struct ShotHit {
        float t = 0;                  // distancia (sin tocar nada, la máxima)
        float dir[3] = {0, 1, 0};     // hacia donde ha ido, con la ayuda
        bool wall = false;
        CollisionWorld::RayHit wh;    // la pared
        const CellScene* scene = nullptr;
        int actor = -1;               // en actors_; -1: nadie
        int part = kPartTorso;
    };
    ShotHit rayShot(const float from[3], const float dir[3], float maxDist, uint32_t owner, float radiusScale = 1, bool deadToo = true) const;
    ShotHit aimShot(const float from[3], const float dir[3], float maxDist, uint32_t owner) const;  // con la ayuda, si es del jugador
    void shotStart(float from[3]) const;  // de dónde sale el tiro del jugador
    static bool instantShot(const WeaponStats& w);  // llega al momento; si no, vuela
    bool bodySurface(const Combatant& c, const float o[3], const float d[3], float maxDist, float& t) const;
    // Rayo del jugador (o de un proyectil): pared o personaje más cercano. true si tocó algo.
    bool traceShot(const float from[3], const float dir[3], float maxDist, uint32_t owner, uint32_t weapon,
                   float damage, float critDamage, float critChance, float limbMult, uint32_t impactData, bool visitor = false);
    // Rayo contra los huesos de un personaje: distancia y parte
    bool hitBones(const Combatant& c, const float o[3], const float d[3], float maxDist, float radiusScale,
                  float& t, int& part) const;
    void updateMelee(float dt);
    void updateFists(float dt);
    // El jugador da en alguien cuerpo a cuerpo: at, donde da; d, hacia dónde va el golpe; k, lo fuerte que es
    void meleeHit(const WeaponStats& w, Combatant& c, int part, const float at[3], const float d[3], float k);
    const WeaponStats& inHand() const { return playerWeapon_.formId ? playerWeapon_ : fists_; }
    void applyDamage(Combatant& v, float dmg, int part, uint32_t attacker, uint32_t weapon, float limbMult);
    void die(Combatant& v, uint32_t killer);
    // Con ActorHooks la salud de todos es su valor de actor (guiones, medicinas, veneno); sin ellos, la de aquí
    void readHealth(Combatant& c);
    // Daño de un golpe con habilidades, estado del arma, críticos y armadura. limb entra y sale.
    float strike(uint32_t attacker, uint32_t target, uint32_t weapon, bool melee, float damage, float critDamage,
                 float critChance, float& limb);
    void assistFriends(const Combatant& victim, uint32_t attacker);
    // ---- Lo que se ve de un disparo (combat_fx.cpp)
    // Sonido, efecto y marca del impacto en una pared o un objeto (según su material) o en un personaje (según su
    // sangre). dir: hacia donde iba el disparo
    void wallImpact(const float p[3], const float n[3], const float dir[3], uint32_t impactData, const CellScene* scene, int placement);
    void bodyImpact(const float p[3], const float back[3], uint32_t impactData, const Combatant& c);
    const ImpactInfo& impact(uint32_t impactData, ImpactMaterial m);
    ImpactMaterial bodyMaterial(const Combatant& c);
    void leaveMark(const ImpactInfo& info, const float p[3], const float n[3]);
    float blastOut_[3] = {0, 0, 0};  // un misil explota justo en la superficie: hacia dónde queda el lado de fuera
    // Fogonazo en la boca del arma, con su luz. owner: lo lleva pegado mientras dura
    void muzzleFlash(const WeaponStats& w, const float from[3], const float dir[3], uint32_t owner);
    // Lo que se ve entre la boca y el punto donde ha dado: trazadora, rayo, llamarada o bola de plasma
    void shotTrail(const WeaponStats& w, const float from[3], const float to[3], uint32_t owner);
    void showProjectile(Projectile& p);  // lo que vuela por su cuenta: misiles, plasma
    void showBlast(const ExplosionStats& x, const float pos[3], bool harm);
    // Chorro de sangre del miembro cortado, pegado al hueso
    void spout(const Combatant& c, const BodyPartDef& part, uint32_t impactData);
    // Pide los modelos de lo que puede salir con esta arma o de este cuerpo, para tenerlos antes del primer disparo
    void wantWeaponFx(const WeaponStats& w);
    void wantImpactFx(uint32_t impactData);
    void wantBlastFx(uint32_t expl);
    void wantBodyFx(const Combatant& c);
    void updateBursts(float dt);
    // Lo que se rompe (combat_objects.cpp)
    struct ObjectFire {
        uint32_t ref = 0;
        int stage = 0;
        std::vector<uint32_t> bursts;
    };
    struct QueuedBlast {
        uint32_t explosion = 0, owner = 0, source = 0;
        float pos[3] = {0, 0, 0}, top = 0;  // top: altura desde la que se mira a quién alcanza (por encima de la chapa)
    };
    struct ObjectHit {
        uint32_t ref = 0, base = 0, owner = 0;
        float damage = 0, wait = 0;
    };
    std::vector<ObjectHit> objectHits_;   // de una explosión: llegan un instante después, y la cadena va de uno en uno
    std::vector<ObjectFire> objectFires_;
    std::vector<QueuedBlast> queued_;
    float fireTimer_ = 0;
    std::map<uint32_t, Destruction> breakable_;  // por objeto base; salud -1: no se rompe
    std::set<uint32_t> brokenFx_;  // bases con sus efectos ya pedidos
    void updateObjects(float dt);
    void blastObjects(const float pos[3], float radius, float damage, uint32_t owner, uint32_t source);
    const Placement* objectPlacement(uint32_t ref, const CellScene** scene, int* index) const;
    void spotAt(const CellScene& scene, int index, const NifStageSpot& spot, float m[16]) const;
    // Lleva to hasta donde se puede llegar desde from: con una pared o la tierra en medio, se queda justo antes. Así nadie
    // dispara desde el otro lado con el cañón metido. true: algo lo ha parado
    bool stayOut(const float from[3], float to[3]) const;
    // Boca del cañón de un personaje (nodo ProjectileNode de su arma)
    bool gunMuzzle(const Combatant& a, float pos[3], float dir[3]);
    const PointLight* lightInfo(uint32_t ligh);
    ImpactMaterial materialAt(const CellScene* scene, int placement);
    Combatant* byPlacement(const CellScene* scene, int placement);
    void rebuildIndex();
    void setupHolster(Combatant& c, const ActorRig& rig);
    void restWorld(const Combatant& c, std::vector<NifXform>& world);
    // Pose actual de un personaje (mundo del actor) y su esqueleto; false si no tiene
    bool poseOf(const Combatant& c, std::vector<NifXform>& world, const ActorRig** rig) const;
    // Posición en el mundo de un hueso del personaje (por nombre)
    bool bonePos(const Combatant& c, const std::string& node, float out[3]) const;
    // Quita del dibujo los miembros cortados (escala 0 desde su hueso) o todo el cuerpo (ceniza)
    void hideGone(const Combatant& c, const ActorRig& rig, std::vector<NifXform>& world) const;
    // Pose de quien lleva el combate: la de su caída con física o la de sus animaciones
    void drivenPose(const Combatant& c, const ActorRig& rig, CombatAnimState& st, std::vector<NifXform>& world) const;
    void dropAnimated(Combatant& v);  // la caída sin física
    // Muerto que empieza a caer. false: que use la animación (lejos, demasiados a la vez o sin datos)
    bool startRagdoll(Combatant& c, const float* velocity);
    // Vuelve a moverse uno ya congelado. false si no puede (demasiados a la vez)
    bool wakeRagdoll(Combatant& c);
    bool placeCorpse(Combatant& c);      // cadáver colocado en los datos: donde y como lo dejaron (XRGD)
    void restoreRagdoll(Combatant& c);   // muerto de otra visita o de la partida guardada
    void keepRagdoll(const Combatant& c);
    // Momento del golpe que lo mata o que recibe ya muerto
    void bodyHit(Combatant& c, const float at[3], const float dir[3], float damage);
    void updateRagdolls(float dt);
    void updateGrab();
    void followBody(Combatant& c);       // su colocación va con el cuerpo
    // Partes que se cortan o revientan al morir (según el último golpe)
    void dismember(Combatant& v);
    void loseLimb(Combatant& v, const BodyPartDef& part, bool exploded);
    // Empujón desde src (explosión, PushActorAway): sale despedido y, si está vivo, cae y se levanta
    void pushFrom(Combatant& c, const float src[3], float force);
    // Detección
    float lightAt(const float p[3]) const;
    void updateDetection(float dt);
    // V.A.T.S.
    void vatsInput(const PlayerCombatInput& in);
    void vatsClassicInput(const PlayerCombatInput& in, bool pull);
    void vatsSound(const char* edid);
    void vatsBuild();
    void vatsTick(float dt);
    void vatsConcentrate();             // Concentrated Fire: cada disparo a la misma parte sube la probabilidad del siguiente
    void vatsPalm(Combatant& c);        // Paralyzing Palm
    bool vatsStranger(float dt);        // Mysterious Stranger; true mientras está
    void vatsFire(const VatsShot& s);
    // Un disparo de la cola, ya decidido: si acierta, por dónde va y, si se ha mirado, el daño que hará
    struct VatsPlan {
        VatsShot shot;
        uint32_t weapon = 0;
        bool hit = false, missile = false, rolled = false;
        float from[3] = {0, 0, 0}, dir[3] = {0, 1, 0}, end[3] = {0, 0, 0};
        float damage = 0;
    };
    void vatsRoll(VatsPlan& p);
    void vatsShoot(const VatsPlan& p, bool trail);  // sale: ruido, fogonazo y munición
    void vatsLand(VatsPlan& p);                     // llega
    struct BulletFlight {
        enum Phase { kNone, kLeave, kFly, kWatch } phase = kNone;
        VatsPlan plan;
        WeaponStats weapon;  // con la que se ha disparado: puede romperse con ese tiro
        float camFrom[3], camTo[3], from[3], to[3];
        float time = 0, stops = 1, lasts = 1;  // s; cuándo se para la cámara y cuándo llega la bala
        bool big = false;
        BurstFx::Handle burst = 0;
    };
    static std::string bulletModel(const WeaponStats& w);
    bool bulletFollows(VatsPlan& p);
    void bulletStart(const VatsPlan& p);
    void bulletLaunch();
    void bulletPlace();
    void bulletHome();
    void bulletCancel();
    float vatsChance(const Combatant& c, const BodyPartDef& part, float dist) const;
    void spendActionPoints(float n);
    // Explosivos
    void registerMines(CellScene* scene);
    void shootMine(uint32_t ref);  // un tiro la hace saltar
    std::unordered_map<uint32_t, uint32_t> mineWeapon_;  // PROJ -> WEAP
    void updateExplosives(float dt);
    // harm false: solo se ve y se oye (los restos de un miembro que revienta)
    void explodeAt(uint32_t expl, const float pos[3], uint32_t owner, uint32_t weapon, bool harm = true,
                   float top = -1e9f, uint32_t source = 0);  // source: el objeto que estalla; top: ver QueuedBlast
    // Casquillo que sale del arma del jugador
    void ejectCasing(const float from[3], const float aim[3]);
    void wantCasing(const WeaponStats& w);  // al empuñarla: qué casquillo tira, si es que tira alguno
    void playerThrow(float dt);
    void dropMine();
    // Avanza un proyectil; true si hay que quitarlo
    bool flyProjectile(Projectile& p, float dt);
    const ExplosionStats* explosionStats(uint32_t id);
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
    BurstFx bursts_;
    BurstMarks marks_;
    std::map<std::pair<uint32_t, int>, ImpactInfo> impacts_;
    std::map<uint32_t, PointLight> lightCache_;
    std::set<uint32_t> wantedFx_;        // armas, impactos, explosiones y cuerpos cuyos modelos ya se han pedido
    struct GunPoints { bool known = false, has = false; float muzzle[3] = {0, 0, 0}, axis[3] = {0, 1, 0}; };
    std::map<std::string, GunPoints> gunPoints_;
    struct Spout { BurstFx::Handle burst = 0; uint32_t ref = 0; std::string node; const ImpactInfo* info = nullptr; const float* offset; float drip = 0; };
    std::vector<Spout> spouts_;
    std::vector<NifXform> spoutPose_;
    std::map<uint32_t, ImpactMaterial> bodyMaterials_;  // por BPTD
    uint32_t fistImpact_ = 0;            // IPDS de los puños
    WeaponStats fists_;                  // el arma "Fists" del juego
    float shotEnd_[3] = {0, 0, 0};       // donde acabó el último traceShot
    std::vector<std::string> animReport_;
    PlayerCombatInput input_;
    bool haveInput_ = false;
    bool remount_ = false;  // se ha cargado una partida con las escenas puestas: hay que volver a registrar a los personajes
    float animTime_ = 0, clock_ = 0;
    uint32_t rng_ = 0x2545F491u;
    // Jugador
    WeaponStats playerWeapon_;
    int clip_ = 0;
    std::map<uint32_t, int> clips_;   // lo que quedaba en el cargador de las que ha soltado (guardarla y sacarla no la recarga)
    std::map<uint32_t, int> ammo_;      // munición propia (sin ActorHooks)
    float shotCd_ = 0, reloadLeft_ = 0;
    bool triggerWas_ = false;
    float ownHealth_ = -1, ownMaxHealth_ = 200;
    float flash_ = 0, healthTimer_ = 0;
    float flashTime_ = 0.4f;  // s que dura: la del IMAD GetHit
    void shotHaptic(const WeaponStats& w);
    std::map<uint32_t, WeaponStats> shotWeapons_;  // armas que dispara un guion
    bool playerDead_ = false;
    float prevTip_[3] = {0, 0, 0};
    bool havePrevTip_ = false;
    float swingLeft_ = 0, swingCd_ = 0;
    bool swingHit_ = false;
    float swingSpeed_ = 0;
    struct Fist {
        float was[3] = {0, 0, 0}, left = 0, cd = 0, speed = 0;
        bool have = false, hit = false;
    } fist_[2];
    float fistEye_[3] = {0, 0, 0};    // los ojos, el fotograma anterior: andar no es pegar
    bool leftTap_ = false;            // gatillo izquierdo apretado sin arma y sin haber pegado con él: al soltarlo, V.A.T.S.
    float leftHeld_ = 0;
    float recoil_ = 0;
    // Detección
    struct Awareness {
        float meter = 0;       // sospecha 0-140 (25 lo nota, 100 lo ve)
        int level = 0;
        float since = 0;       // segundos desde que lo perdió
        float last[3] = {0, 0, 0};
        bool hasLast = false;
    };
    std::map<uint32_t, Awareness> aware_;
    struct Noise { float pos[3]; float loud = 0, range = 0, age = 0; };
    std::vector<Noise> noises_;
    float playerLight_ = 0.5f, playerSpeed_ = 0, detectTimer_ = 0, lightOverride_ = -1;
    float prevFeet_[3] = {0, 0, 0};
    bool havePrevFeet_ = false, exterior_ = false;
    int playerDetect_ = 0;
    std::set<uint32_t> sensed_;
    size_t senseNext_ = 0;
    bool playerSenses(const Combatant& a) const;
    bool redToPlayer(const Combatant& a) const;  // le es hostil: en la brújula sale en rojo
    uint32_t underRay(const float from[3], const float dir[3], float slack) const;
    uint32_t watched_ = 0;
    float watchLeft_ = 0, watchWait_ = 0;
    static constexpr float kWatchHold = 3;       // segundos que se queda al dejar de apuntarle o tras herirlo
    // Para los guiones (GetFriendHit, GetAttacked, GetLastPlayerAction, IsFacingUp/IsLeftUp)
    std::map<uint32_t, int> friendHits_;
    std::set<uint32_t> attacked_;
    int lastAction_ = 0;
    float actionTime_ = -10;
    // Caída con física
    struct Fallen {                       // postura en la que quedó (se guarda en la partida)
        float pos[3] = {0, 0, 0}, yaw = 0;
        std::vector<float> bodies;
    };
    std::map<uint32_t, Fallen> fallen_;
    RagdollStats ragdollStats_;
    float hitAt_[3] = {0, 0, 0}, hitDir_[3] = {0, 0, 0};  // el golpe que se está aplicando (applyDamage -> die)
    bool haveHit_ = false;
    uint32_t grabbed_ = 0;                // muerto que lleva agarrado el jugador
    bool grabWas_ = false;
    std::map<uint32_t, uint8_t> lying_;    // muertos: bit 0 boca arriba, bit 1 costado izquierdo arriba
    // V.A.T.S.
    int vatsMode_ = 0;
    std::vector<VatsTarget> vatsTargets_;
    int vatsT_ = 0, vatsP_ = 0;
    std::vector<VatsShot> vatsShots_;
    BulletFlight bullet_;
    BulletView bulletView_;
    float vatsTimer_ = 0;
    bool vatsWas_ = false, vatsTrigWas_ = false;
    float stickWas_[2] = {0, 0};
    bool leftWas_ = false, acceptWas_ = false, backWas_ = false;
    int pointedT_ = -1, pointedP_ = -1;    // lo último que se señaló con el arma
    float ownAp_ = -1;                     // sin ActorHooks (f3info)
    bool vatsKill_ = false;                // ha matado a alguien en este V.A.T.S. (Grim Reaper's Sprint)
    struct { bool tried = false; uint32_t ref = 0, target = 0; int step = 0; float time = 0; } stranger_;
    uint32_t vatsLast_ = 0;                // a quien ha ido el último disparo
    bool quietRun_ = false;                // Silent Running
    std::set<uint32_t> noVats_;
    // Explosivos y cuerpos
    std::vector<Mine> mines_;
    std::map<uint32_t, ExplosionStats> explosionCache_;
    std::map<uint32_t, std::shared_ptr<const BodyPartData>> bodyCache_;
    int explosionCount_ = 0;
    bool explosiveHit_ = false;            // el daño que se aplica ahora viene de una explosión
    bool holdThrow_ = false;
    float gripHist_[4][3] = {};
    float swingVelocity_[3] = {}, swingAge_ = 1;
    float gripDt_[4] = {};
    int gripN_ = 0;
    int ownThrown_ = -1;  // granadas o minas propias sin ActorHooks (f3info): -1 sin límite
    struct Casing {
        float pos[3], vel[3];
        float life, spin, half;
        std::string model;
        bool rest = false;
    };
    std::vector<Casing> casings_;
    std::string casing_;       // el del arma del jugador (vacío: ninguno)
    float casingHalf_ = 0.5f;  // lo que baja su modelo desde su centro, tumbado
    // Sonidos de las marcas de texto de las animaciones ("Sound: WPNPistol10mmReloadOut")
    std::map<std::string, uint32_t> soundIds_;
    std::shared_ptr<const KfAnim> playerReloadKf_;  // la recarga del arma del jugador (sus sonidos)
    uint32_t soundNamed(const std::string& edid);
    // Suenan las marcas "Sound:" de k que caen en (t0, t1] (con la vuelta si t1 < t0)
    void keySounds(const KfAnim& k, float t0, float t1, const float* pos);
};

}  // namespace f3
