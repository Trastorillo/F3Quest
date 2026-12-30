// Armas del juego (WEAP) leídas del ESM del usuario: daño, cargador, cadencia, alcance, munición, sonidos, modelo y
// proyectil (PROJ). Lo usan el jugador (src/world/combat) y los personajes que pelean (src/world/combat_ai).
// Formato medido con "f3info record" sobre Fallout3.esm (DATA de 15 bytes, DNAM de 136, CRDT de 16).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "data/esm.h"

namespace f3 {

class GameData;
struct NifModel;

// El arma que lleva el jugador se ve a un palmo: el juego le cambia las texturas por las de primera persona (el STAT de su
// WNAM, forma a forma). Devuelve cuántas formas cambia; las que no están en los datos se quedan como estaban
int alternateTextures(const EsmFile& esm, const GameData& data, const Record& record, uint32_t field, NifModel& model);
int closeTextures(const EsmFile& esm, const GameData& data, uint32_t weapon, NifModel& model);

// Las nudilleras y los puños de pinchos se ponen como la ropa: sus modelos son los ARMA de la lista de BIPL (vacío en las demás)
std::vector<std::string> bipedModels(const EsmFile& esm, uint32_t weapon);

// Tipo de animación del arma (DNAM, primer u32): dice cómo se coge y qué animaciones usa quien la lleva
enum WeaponAnim : uint32_t {
    kAnimHandToHand = 0,
    kAnimMelee1H = 1,
    kAnimMelee2H = 2,
    kAnimPistolBallistic = 3,
    kAnimPistolEnergy = 4,
    kAnimRifleBallistic = 5,
    kAnimRifleAutomatic = 6,
    kAnimRifleEnergy = 7,
    kAnimHandle = 8,
    kAnimLauncher = 9,
    kAnimGrenadeThrow = 10,
    kAnimLandMine = 11,
    kAnimMineDrop = 12,
};

// Proyectil (PROJ): cómo viaja lo que dispara un arma
struct ProjectileStats {
    uint32_t formId = 0;
    std::string edid;
    bool hitscan = false;       // indicador 0x1: el impacto es inmediato (como un rayo)
    bool explosion = false;     // 0x2
    uint16_t type = 1;          // 1 misil, 2 granada, 4 rayo, 8 llama
    float gravity = 0;          // fracción de la gravedad del juego
    float speed = 10000;        // unidades/s
    float range = 10000;        // unidades
    float muzzleFlashTime = 0.05f;  // s
    uint32_t sound = 0;         // SOUN del vuelo
    uint32_t muzzleLight = 0;   // LIGH del fogonazo
    uint32_t light = 0;         // LIGH que lleva mientras vuela
    float tracerChance = 0;     // 0 a 1: balas que dejan trazadora
    float fadeTime = 0;         // s que tarda en apagarse el rayo
    std::string muzzleFlashModel;  // NAM1: modelo del fogonazo ("Effects\MuzzleFlashes\...")
    std::string model;          // MODL: lo que vuela (granada, misil)
    bool altTrigger = false;    // 0x4: explota por tiempo o por proximidad (granadas, minas)
    float proximity = 0;        // unidades: explota si alguien se acerca tanto (minas)
    float timer = 0;            // s: explota a los tantos segundos (granadas) o tras el aviso (minas)
    uint32_t explosionId = 0;   // EXPL
    uint32_t countdownSound = 0, disableSound = 0;
};

// Explosión (EXPL): daño en área, empujón, modelo y sonido
struct ExplosionStats {
    uint32_t formId = 0;
    std::string edid, model;
    float force = 0, damage = 0, radius = 0;
    uint32_t light = 0, sound = 0, sound2 = 0, impactData = 0, flags = 0;
    uint32_t imageEffect = 0;    // MNAM: IMAD de quien está cerca (0: ninguno)
    float imageRadius = 0;       // hasta dónde llega ese efecto
    float radiation = 0, radiationTime = 0, radiationRadius = 0;
};
bool readExplosion(const EsmFile& esm, uint32_t formId, ExplosionStats& out);

struct WeaponStats {
    uint32_t formId = 0;
    std::string edid, name, model;  // model: MODL tal como viene ("Weapons\1HandPistol\10mmPistol.NIF")
    std::string casing;             // MOD2: su casquillo. Muchas que no lo tiran lo llevan en la ficha: ver CombatWorld::wantCasing
    std::string worldModel;         // MOD4: el de suelo de las que se ponen en la mano (nudilleras, servopuño...)
    // El que se ve colgado del cuerpo: el puesto de las de puño es una malla de la mano
    const std::string& lyingModel() const { return anim == kAnimHandToHand && !worldModel.empty() ? worldModel : model; }
    uint32_t anim = kAnimHandToHand;
    // DATA
    int value = 0, health = 0;
    float weight = 0;
    int damage = 0;
    int clipSize = 0;
    // DNAM
    float animMult = 1, reach = 1;
    uint8_t flags1 = 0;          // 0x02 automática, 0x04 mira telescópica...
    uint8_t ammoUse = 1;         // balas por disparo
    uint8_t reloadAnim = 0;      // animación de recarga: 0 = A (1hpreloada.kf), 1 = B...
    uint8_t attackAnim = 255;    // animación de ataque: 26 left, 32 right, 38 attack3, 44 attack4... 255: la de siempre
    std::string node;            // NNAM: nodo del esqueleto del que sale el tiro, en las incrustadas en el cuerpo
    float minSpread = 0, spread = 0;  // grados
    float sightFov = 0;          // ángulo de visión al apuntar (grados): en las de mira, lo que aumenta
    uint32_t projectileId = 0;
    int numProjectiles = 1;
    float minRange = 0, maxRange = 0;  // para la IA (unidades)
    uint32_t flags2 = 0;
    float attackMult = 1;        // velocidad de la animación de ataque
    float fireRate = 1;          // disparos por segundo (automáticas)
    float attackShotsPerSec = 0;
    float reloadTime = 1.5f;     // s
    float limbDamageMult = 1;
    float semiAutoDelayMin = 0, semiAutoDelayMax = 0;  // s entre disparos de las semiautomáticas
    int vatsChance = 0;          // suma a la probabilidad de acertar en V.A.T.S. (puntos de porcentaje)
    float apCost = 0;            // puntos de acción por disparo en V.A.T.S. (0: el del tipo de arma)
    float rumble[2] = {0, 0};    // vibración al disparar: fuerza de los dos motores del mando (0 a 1)
    float rumbleTime = 0;        // s
    uint32_t skill = 0;          // valor de actor de la habilidad que la gobierna
    // CRDT
    int critDamage = 0;
    float critChanceMult = 1;
    uint32_t critEffect = 0;     // efecto del crítico (desintegrar con las de energía...)
    // Munición (NAM0) y sonidos
    uint32_t ammo = 0;           // AMMO; 0: no gasta (cuerpo a cuerpo)
    std::string ammoName;
    uint32_t soundShoot3D = 0;   // SNAM: lo oyen los demás
    uint32_t soundShoot2D = 0;   // XNAM: el que dispara (el jugador)
    uint32_t soundShootLoop = 0; // NAM7
    uint32_t soundSwingOrEmpty = 0;  // TNAM: golpe al aire (cuerpo a cuerpo) o cargador vacío (de fuego)
    uint32_t soundBlock = 0;     // NAM6
    uint32_t soundEquip = 0, soundUnequip = 0;  // NAM9, NAM8
    uint32_t impactData = 0;     // INAM: IPDS, sonido e impacto según el material
    ProjectileStats projectile;

    // Lo que hace cada perdigón: el daño del arma se reparte entre ellos, y cada uno es un golpe aparte, con su
    // armadura y su crítico (el daño del crítico, ese sí, entero en cada uno)
    float pelletDamage() const { return float(damage) / float(numProjectiles > 1 ? numProjectiles : 1); }
    // Los personajes no gastan munición, salvo con las armas que lo dicen (DNAM: granadas, minas, Fat Man)
    bool npcsUseAmmo() const { return (flags2 & 0x02) != 0; }
    bool playable() const { return (flags1 & 0x80) == 0; }
    bool melee() const { return anim <= kAnimMelee2H; }
    bool automatic() const { return (flags1 & 0x02) != 0; }
    bool embedded() const { return (flags1 & 0x20) != 0; }  // parte del cuerpo de quien la lleva: no se dibuja aparte
    bool usesAmmo() const { return !melee() && ammo != 0; }
    bool thrown() const { return anim == kAnimGrenadeThrow; }
    bool mine() const { return anim == kAnimLandMine || anim == kAnimMineDrop; }
    // Puntos de acción por ataque en V.A.T.S.
    float actionCost() const;
    // Tiempo mínimo entre dos disparos (o golpes) seguidos
    float shotInterval() const;
};

// Lee el arma (WEAP por formID). why: motivo si falla.
bool readWeapon(const EsmFile& esm, uint32_t formId, WeaponStats& out, std::string* why = nullptr);
// El arma con la que se pone esta mina (PROJ); 0 si no es de ninguna
uint32_t mineWeaponOf(const EsmFile& esm, uint32_t projectile);
bool readWeapon(const EsmFile& esm, const std::string& edid, WeaponStats& out, std::string* why = nullptr);

// Impactos (IPDS): el sonido del impacto de un arma según el material de lo que toca
enum ImpactMaterial { kMatStone, kMatDirt, kMatGrass, kMatGlass, kMatMetal, kMatWood, kMatOrganic, kMatCloth,
                      kMatWater, kMatHollowMetal, kMatOrganicBug, kMatOrganicGlow, kMatCount };
// SOUN del impacto (0 si no hay). Lee IPDS -> IPCT -> SNAM.
uint32_t impactSound(const EsmFile& esm, uint32_t impactData, ImpactMaterial m);
// Impacto completo (IPCT): sonido y modelo del efecto ("Effects\ImpactBallisticBlood01.NIF"), vacío si no hay
struct ImpactInfo {
    uint32_t sound = 0;
    std::string model;
    std::string decal;              // textura de la marca que deja (TX00 del TXST de DNAM), vacía si no deja
    float decalW[2] = {8, 16}, decalH[2] = {8, 16};  // ancho y alto mínimos y máximos (DODT)
    float color[3] = {1, 1, 1};     // de la marca, en gamma
    bool fourTiles = true;          // la textura trae cuatro marcas distintas, una por cuarto
    bool noDecal = false;           // no deja marca (DATA)
    float duration = 0;             // s que dura el efecto
    uint32_t orientation = 0;       // hacia dónde sale: 0 la normal, 1 de vuelta por donde vino, 2 rebotado
    float angle = 0;                // grados: por debajo de esto, siempre la normal
    float spacing = 0;              // dos seguidos no salen más cerca que esto
};
ImpactInfo impactInfo(const EsmFile& esm, uint32_t impactData, ImpactMaterial m);
// Material de lo que toca un disparo, por los nombres del modelo y de sus texturas (sin la física de Havok no se sabe
// mejor): metal, madera, cristal, tela, tierra, piedra...
ImpactMaterial guessMaterial(const std::string& model, const std::vector<std::string>& textures);

}  // namespace f3
