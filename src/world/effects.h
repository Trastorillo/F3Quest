// Efectos del ESM: magia (MGEF, SPEL, ENCH, ALCH), ventajas (PERK) y etapas de radiación (RADS). Aquí solo se leen;
// los aplica el personaje (src/world/character_effects.cpp). Formatos medidos sobre Fallout3.esm.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "world/quest.h"

namespace f3 {

// Lo que hace un efecto (MGEF DATA, en 64): un valor de actor, un guion, curar con Medicina...
enum class EffectKind { Value = 0, Script = 1, Invisibility = 12, Light = 13, Paralysis = 24, CureAddiction = 31,
                        Concussion = 33, Stimpak = 34 };

struct Effect {
    uint32_t mgef = 0;
    std::string name;             // FULL del MGEF (UTF-8), puede ir vacío
    EffectKind kind = EffectKind::Value;
    int av = -1;
    float magnitude = 0;
    int duration = 0;             // segundos; 0: al momento (o siempre, si es una habilidad puesta)
    int target = 0;               // 0 uno mismo, 1 a quien toca
    bool detrimental = false;     // resta
    bool recover = false;         // al acabar vuelve a como estaba
    int resist = -1;              // valor de actor que lo reduce
    uint32_t script = 0;          // SCPT (efecto de guion)
    std::vector<Condition> conditions;
};

struct EffectSource {
    uint32_t form = 0;
    std::string name;
    int spellType = -1;           // SPIT: 0 efecto, 1 enfermedad, 4 habilidad, 5 veneno, 10 adicción
    bool medicine = false;        // ALCH ENIT 0x4: lo mejora la habilidad de Medicina
    uint32_t withdrawal = 0;      // ALCH ENIT: SPEL de la abstinencia
    float addiction = 0;          // probabilidad (0-1) de engancharse
    std::vector<Effect> effects;
};

// Puntos del juego que cambia una ventaja (PERK, efecto de tipo 2)
namespace entry {
enum : int { WeaponDamage = 0, CritChance = 1, CritDamage = 2, MineExplodes = 4, LimbDamage = 6, HitChance = 8, Experience = 9,
             SkillPoints = 10, BookSkill = 11, HealthRecovered = 12, BuyPrice = 17, RetryTerminal = 20, DeathItems = 21,
             MaxCarry = 22, AddictionChance = 23, ChemDuration = 25, DrinkRadiation = 26, HackBonus = 30,
             Stranger = 28, ParalyzingPalm = 29, SilentRunning = 31, RetryLock = 32, ConcentratedFire = 33, GunSpread = 34,
             ActionPoints = 35, EnemyCritChance = 36 };
}

// Lo que devuelve GetWeaponAnimType con el tipo de animación de un arma (WEAP DNAM): 1 puños, 2 y 3 cuerpo a cuerpo a una y a
// dos manos, 4 pistola, 5 rifle, 6 automática, 7 pesada, 8 lanzador, 9 lo que se tira, 10 minas. Las de energía, con las suyas
inline int weaponAnimGroup(uint32_t anim) {
    constexpr int kGroup[13] = {1, 2, 3, 4, 4, 5, 6, 5, 7, 8, 9, 10, 10};
    return anim < 13 ? kGroup[anim] : 0;
}

struct PerkEffect {
    int kind = 0;                 // 0 etapa de misión, 1 habilidad (SPEL), 2 punto del juego
    int rank = 0;
    int priority = 0;             // las de más prioridad se aplican antes
    uint32_t form = 0;            // QUST o SPEL
    int stage = 0;
    int point = 0, function = 0;  // función: 1 pone, 2 suma, 3 multiplica
    float value = 0;
    uint32_t list = 0;            // LVLI que da, en vez de un número
    std::vector<std::pair<int, std::vector<Condition>>> conditions;  // pestaña (0 quien la tiene, 1 arma, 2 objetivo...)
};

struct Perk {
    uint32_t form = 0;
    std::string edid, name, text;
    bool trait = false, playable = false, hidden = false;
    int minLevel = 0, ranks = 1;
    std::vector<Condition> conditions;
    std::vector<PerkEffect> effects;
};

class EffectDb {
public:
    explicit EffectDb(const EsmFile& esm) : esm_(esm) {}
    const EffectSource* source(uint32_t form);          // SPEL, ENCH o ALCH; nullptr si no lo es
    const Perk* perk(uint32_t form);
    const std::vector<uint32_t>& playablePerks();       // por orden alfabético
    const std::vector<std::pair<int, uint32_t>>& radiationStages();  // (rads, SPEL), de menos a más
    uint32_t enchantment(uint32_t item);                // EITM de un arma o una ropa
    const std::vector<uint32_t>& actorSpells(uint32_t base);  // SPLO de la base (y de su raza)

private:
    const EsmFile& esm_;
    std::unordered_map<uint32_t, EffectSource> sources_;
    std::unordered_map<uint32_t, Perk> perks_;
    std::unordered_map<uint32_t, uint32_t> ench_;
    std::unordered_map<uint32_t, std::vector<uint32_t>> actorSpells_;
    std::vector<uint32_t> playable_;
    std::vector<std::pair<int, uint32_t>> rads_;
    bool listed_ = false;
    void list();
    void readMgef(Effect& e);
};

}  // namespace f3
